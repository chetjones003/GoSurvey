#include "GoSurvey/PointCloud/CacheStorage.hpp"


#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <utility>

namespace pointcloudcache {

namespace {

namespace fs = std::filesystem;

constexpr char kMagic[8] = {'G', 'S', 'C', 'L', 'O', 'U', 'D', '1'};
/// Version 2 adds one class byte to the end of each point's record. A scan without classes is still written as 1.
constexpr std::uint32_t kVersionPlain = 1;
constexpr std::uint32_t kVersionClasses = 2;
constexpr char kClassMagic[8] = {'G', 'S', 'C', 'L', 'A', 'S', 'S', '1'};
constexpr std::int64_t kClassHeaderSize = 8 /*magic*/ + 8 /*srcSize*/ + 8 /*srcMtime*/ + 8 /*count*/;
constexpr std::int64_t kLeafPointThreshold = 50'000;  // matches pointcloudoctree.hpp's default
constexpr int kMaxDepth = 16;
constexpr std::int64_t kStreamChunkPoints = 1'000'000;

// A default file stream buffer is a few KB, so a tight per-record read()/write() loop over
// hundreds of millions of points pays an OS transition on nearly every record — the actual cause
// of a build that looks "frozen" rather than merely slow (each of the ~log8(N/leafSize) recursive
// split levels re-reads and re-writes the whole dataset once). Giving every stream a much larger
// buffer turns that into one OS transition per ~1 MB instead of one per ~30 bytes.
constexpr std::size_t kBigBufferBytes = 1 << 20;  // 1 MiB

/// `bufStorage` must outlive `stream` and must not be touched while `stream` is open. Must be
/// called BEFORE `open()` — `pubsetbuf` has no effect on an already-open stream.
template <typename Stream>
void UseBigBuffer(Stream &stream, std::vector<char> &bufStorage) {
  bufStorage.resize(kBigBufferBytes);
  stream.rdbuf()->pubsetbuf(bufStorage.data(), static_cast<std::streamsize>(bufStorage.size()));
}

// Fixed-layout sizes the header/node-table format is built from (see the format note in
// pointcloudcache.hpp). Kept as named constants, computed once, rather than re-derived at each
// read/write call site, so Open() and the writer below cannot silently drift apart.
constexpr std::size_t kFixedHeaderSize =
    8 /*magic*/ + 4 /*version*/ + 8 /*srcSize*/ + 8 /*srcMtime*/ + 1 /*hasColor*/ +
    1 /*hasIntensity*/ + 1 /*hasClasses*/ + 5 /*pad*/ + 4 /*nodeCount*/ + 8 /*totalPointCount*/;
constexpr std::size_t kNodeRecordSize = 6 * 8 /*bounds*/ + 8 * 4 /*children*/ + 8 /*leafOffset*/ +
                                        8 /*leafCount*/;

std::int64_t PointDataSectionStart(std::uint32_t nodeCount) {
  return static_cast<std::int64_t>(kFixedHeaderSize) +
         static_cast<std::int64_t>(nodeCount) * static_cast<std::int64_t>(kNodeRecordSize);
}

std::size_t RecordSize(bool hasColor, bool hasIntensity, bool hasClasses) {
  std::size_t sz = 3 * sizeof(double);
  if (hasColor) sz += 3 * sizeof(float);
  if (hasIntensity) sz += sizeof(float);
  if (hasClasses) sz += 1;
  return sz;
}

template <typename T>
void WritePod(std::ofstream &out, const T &v) {
  out.write(reinterpret_cast<const char *>(&v), sizeof(v));
}

template <typename T>
void ReadPod(std::ifstream &in, T &v) {
  in.read(reinterpret_cast<char *>(&v), sizeof(v));
}

/// Which of a bounds' 8 octants (x,y,z) falls in — identical convention to
/// `pointcloudoctree.cpp`'s `OctantOf` (duplicated rather than shared: the two are pure, tiny, and
/// live in different translation units for different reasons — one is in-memory, one is a byte
/// format on disk — so a shared header for an 8-line function would be the wrong-sized abstraction).
int OctantOf(const pointcloud::Bounds &b, double x, double y, double z) {
  int oct = 0;
  if (x >= b.centerX()) oct |= 1;
  if (y >= b.centerY()) oct |= 2;
  if (z >= b.centerZ()) oct |= 4;
  return oct;
}

pointcloud::Bounds ChildBounds(const pointcloud::Bounds &parent, int octant) {
  pointcloud::Bounds c = parent;
  const double cx = parent.centerX(), cy = parent.centerY(), cz = parent.centerZ();
  if (octant & 1) c.minX = cx; else c.maxX = cx;
  if (octant & 2) c.minY = cy; else c.maxY = cy;
  if (octant & 4) c.minZ = cz; else c.maxZ = cz;
  return c;
}

/// One node while the cache is being built out-of-core: either a leaf (`leafFile` names a temp
/// file holding exactly `leafPointCount` fixed-size records) or an interior node (`children` are
/// indices into the same vector this struct is stored in).
struct BuildNode {
  pointcloud::Bounds bounds;
  std::array<int, 8> children{-1, -1, -1, -1, -1, -1, -1, -1};
  std::string leafFile;
  std::int64_t leafPointCount = 0;
  /// Same fix, same reason, as `pointcloud::Node::isLeaf()` — see that header's comment. The two
  /// are not shared (one is in-memory, one is a disk-build intermediate) but the bug and its fix
  /// are identical, so keep them in sync if this ever changes again.
  [[nodiscard]] bool isLeaf() const {
    for (int c : children)
      if (c >= 0) return false;
    return true;
  }
};

/// Recursively splits (or keeps as a leaf) the `pointCount`-record temp file at `filePath`, under
/// `bounds`, entirely via local disk IO — no E57/network access below the root call. Consumes
/// (deletes) `filePath` once it has been split into children; a file that stays a leaf is left in
/// place and referenced by the returned node, to be consumed later when the leaf data is copied
/// into the final cache file.
///
/// On failure, `*failed` is set and every temp file this call created (including ones already
/// recursed into) is removed before returning, so a build error never leaves the temp directory
/// half-populated for the caller's cleanup pass to stumble over mid-write.
int SplitOrKeep(const std::string &filePath, std::int64_t pointCount, const pointcloud::Bounds &bounds,
                int depth, std::size_t recordSize, const fs::path &tempDir, int &tempFileCounter,
                std::vector<BuildNode> &nodes, std::string *errorMessage, bool *failed,
                std::atomic<std::int64_t> *pointsFinalizedOut, const std::atomic<bool> *cancelRequested,
                bool *cancelled) {
  if (*failed) return -1;
  if (cancelRequested && cancelRequested->load(std::memory_order_relaxed)) {
    *failed = true;
    *cancelled = true;
    std::error_code rmEc;
    fs::remove(filePath, rmEc);
    return -1;
  }

  if (pointCount <= kLeafPointThreshold || depth >= kMaxDepth) {
    BuildNode n;
    n.bounds = bounds;
    n.leafFile = filePath;
    n.leafPointCount = pointCount;
    nodes.push_back(std::move(n));
    if (pointsFinalizedOut) pointsFinalizedOut->fetch_add(pointCount, std::memory_order_relaxed);
    return static_cast<int>(nodes.size() - 1);
  }

  std::vector<char> inBuf;
  std::ifstream in;
  UseBigBuffer(in, inBuf);
  in.open(filePath, std::ios::binary);
  if (!in) {
    *failed = true;
    if (errorMessage) *errorMessage = "point-cloud cache build: cannot reopen " + filePath;
    return -1;
  }

  std::array<std::string, 8> childPaths;
  std::array<std::unique_ptr<std::ofstream>, 8> childStreams;
  std::array<std::vector<char>, 8> childBufs;  // must outlive each stream (UseBigBuffer's contract)
  std::array<std::int64_t, 8> childCounts{};
  for (int oct = 0; oct < 8; ++oct)
    childPaths[oct] = (tempDir / ("n" + std::to_string(tempFileCounter++) + ".tmp")).string();

  // Read many records into one buffer per iteration rather than one record at a time — the
  // dominant cost at this recursion level is exactly this read/route/write pass over every point,
  // so this is the loop \ref kBigBufferBytes exists to keep off the OS-transition-per-record path.
  const std::int64_t recordsPerBlock =
      std::max<std::int64_t>(1, static_cast<std::int64_t>(kBigBufferBytes) /
                                     static_cast<std::int64_t>(recordSize));
  std::vector<char> block(static_cast<std::size_t>(recordsPerBlock) * recordSize);

  std::int64_t remaining = pointCount;
  while (remaining > 0 && !*failed) {
    if (cancelRequested && cancelRequested->load(std::memory_order_relaxed)) {
      *failed = true;
      *cancelled = true;
      break;
    }
    const std::int64_t thisBlock = std::min(remaining, recordsPerBlock);
    const std::streamsize bytes = static_cast<std::streamsize>(thisBlock) * static_cast<std::streamsize>(recordSize);
    in.read(block.data(), bytes);
    if (!in) {
      *failed = true;
      if (errorMessage) *errorMessage = "point-cloud cache build: truncated temp file " + filePath;
      break;
    }
    for (std::int64_t r = 0; r < thisBlock; ++r) {
      const char *rec = block.data() + static_cast<std::size_t>(r) * recordSize;
      double x, y, z;
      std::memcpy(&x, rec, sizeof(double));
      std::memcpy(&y, rec + sizeof(double), sizeof(double));
      std::memcpy(&z, rec + 2 * sizeof(double), sizeof(double));
      const int oct = OctantOf(bounds, x, y, z);
      if (!childStreams[oct]) {
        childStreams[oct] = std::make_unique<std::ofstream>();
        UseBigBuffer(*childStreams[oct], childBufs[oct]);
        childStreams[oct]->open(childPaths[oct], std::ios::binary);
        if (!*childStreams[oct]) {
          *failed = true;
          if (errorMessage) *errorMessage = "point-cloud cache build: cannot create a temp file";
          break;
        }
      }
      childStreams[oct]->write(rec, static_cast<std::streamsize>(recordSize));
      ++childCounts[oct];
    }
    remaining -= thisBlock;
  }
  in.close();
  for (auto &s : childStreams)
    if (s) s->close();
  std::error_code ec;
  fs::remove(filePath, ec);

  if (*failed) {
    for (int oct = 0; oct < 8; ++oct)
      if (childCounts[oct] > 0) fs::remove(childPaths[oct], ec);
    return -1;
  }

  BuildNode n;
  n.bounds = bounds;
  for (int oct = 0; oct < 8; ++oct) {
    if (childCounts[oct] == 0) continue;
    n.children[oct] = SplitOrKeep(childPaths[oct], childCounts[oct], ChildBounds(bounds, oct),
                                  depth + 1, recordSize, tempDir, tempFileCounter, nodes, errorMessage,
                                  failed, pointsFinalizedOut, cancelRequested, cancelled);
  }
  nodes.push_back(std::move(n));
  return static_cast<int>(nodes.size() - 1);
}

/// Shared body of \ref BuildFromE57, \ref BuildFromPts, \ref BuildFromPtx, \ref BuildFromLas, and
/// \ref BuildFromLaz: the out-of-core build (stream to a root temp file, then recursively
/// bucket-split it) does not care which format the points came from — only `streamFn` (one of
/// `pointcloud_e57::StreamE57File` / `pointcloud_pts::StreamPtsFile` /
/// `pointcloud_ptx::StreamPtxFile` / `pointcloud_las::StreamLasFile` /
/// `pointcloud_laz::StreamLazFile`) and the "zero points" message differ between formats. Kept
/// as a template rather than a fifth ~250-line copy (REQ-172 PTS/PTX/LAS/LAZ increments) — the
/// same "parameterize by format" shape
/// `RunPointCloudImportWorker` in `CadCommands.cpp` also uses.
bool BuildFromStreamedSourceImpl(const std::string &sourcePath, const std::string &cachePath,
                             std::vector<std::string> &progressLog, std::string *errorMessage,
                             std::atomic<std::int64_t> *pointsStreamedOut,
                             std::atomic<std::int64_t> *pointsFinalizedOut,
                             const std::atomic<bool> *cancelRequested,
                             const pointcloud::StreamedPointReader &streamFn,
                             const char *zeroPointsMessage) {
  const auto fail = [&](const std::string &msg) {
    if (errorMessage) *errorMessage = msg;
    return false;
  };
  if (cancelRequested && cancelRequested->load(std::memory_order_relaxed))
    return fail("Import cancelled.");

  std::error_code ec;
  std::mt19937_64 rng(std::random_device{}());
  const fs::path tempDir =
      fs::temp_directory_path() / ("gosurvey_pcbuild_" + std::to_string(rng()));
  fs::create_directories(tempDir, ec);
  if (ec) return fail("point-cloud cache build: cannot create a temp directory");
  const auto cleanupTemp = [&] {
    std::error_code ec2;
    fs::remove_all(tempDir, ec2);
  };

  const std::string rootFile = (tempDir / "root.tmp").string();
  std::vector<char> rootBuf;
  std::ofstream rootOut;
  UseBigBuffer(rootOut, rootBuf);
  rootOut.open(rootFile, std::ios::binary);
  if (!rootOut) {
    cleanupTemp();
    return fail("point-cloud cache build: cannot create the root temp file");
  }

  pointcloud::Bounds bounds;
  bool boundsInit = false;
  std::int64_t totalCount = 0;
  bool hasColor = false;
  bool hasIntensity = false;
  bool hasClasses = false;
  bool decided = false;
  bool writeFailed = false;
  std::string streamErr;

  // One streaming pass over the source (bounded memory — see CadPointCloudE57.hpp's own note)
  // writes every point straight to disk as a fixed-size record, while also folding bounds/counts.
  // hasColor/hasIntensity are decided from the FIRST chunk that carries any points and held fixed
  // for the whole file — an E57 with genuinely inconsistent per-scan schemas (rare; ADR-042 (a)
  // already treats multi-setup files as a smaller-first simplification) would have a later scan's
  // channel silently zero-filled rather than sized differently mid-stream, which fixed-size
  // records require anyway.
  const bool streamOk = streamFn(
      sourcePath, kStreamChunkPoints,
      [&](const pointcloud::StreamedChunkView &chunk) -> bool {
        if (cancelRequested && cancelRequested->load(std::memory_order_relaxed)) return false;
        const std::int64_t n = static_cast<std::int64_t>(chunk.pointsXyz.size() / 3);
        if (n == 0) return true;
        if (!decided) {
          hasColor = !chunk.colorsRgb.empty();
          hasIntensity = !chunk.intensity.empty();
          hasClasses = !chunk.classes.empty();
          decided = true;
        }
        for (std::int64_t i = 0; i < n; ++i) {
          const double x = chunk.pointsXyz[static_cast<std::size_t>(i) * 3 + 0];
          const double y = chunk.pointsXyz[static_cast<std::size_t>(i) * 3 + 1];
          const double z = chunk.pointsXyz[static_cast<std::size_t>(i) * 3 + 2];
          if (!boundsInit) {
            bounds.minX = bounds.maxX = x;
            bounds.minY = bounds.maxY = y;
            bounds.minZ = bounds.maxZ = z;
            boundsInit = true;
          } else {
            bounds.minX = std::min(bounds.minX, x);
            bounds.maxX = std::max(bounds.maxX, x);
            bounds.minY = std::min(bounds.minY, y);
            bounds.maxY = std::max(bounds.maxY, y);
            bounds.minZ = std::min(bounds.minZ, z);
            bounds.maxZ = std::max(bounds.maxZ, z);
          }
          // Assembled once and written with a SINGLE call — up to three separate write() calls
          // per point (one each for xyz/rgb/intensity) was needless call overhead on top of the
          // OS-transition cost \ref kBigBufferBytes's stream buffering already fixes.
          char rec[3 * sizeof(double) + 3 * sizeof(float) + sizeof(float) + 1];
          std::size_t off = 0;
          double xyz[3] = {x, y, z};
          std::memcpy(rec + off, xyz, sizeof(xyz));
          off += sizeof(xyz);
          if (hasColor) {
            float rgb[3] = {0.f, 0.f, 0.f};
            if (!chunk.colorsRgb.empty()) {
              rgb[0] = chunk.colorsRgb[static_cast<std::size_t>(i) * 3 + 0];
              rgb[1] = chunk.colorsRgb[static_cast<std::size_t>(i) * 3 + 1];
              rgb[2] = chunk.colorsRgb[static_cast<std::size_t>(i) * 3 + 2];
            }
            std::memcpy(rec + off, rgb, sizeof(rgb));
            off += sizeof(rgb);
          }
          if (hasIntensity) {
            const float inten = chunk.intensity.empty() ? 0.f : chunk.intensity[static_cast<std::size_t>(i)];
            std::memcpy(rec + off, &inten, sizeof(inten));
            off += sizeof(inten);
          }
          if (hasClasses)
            rec[off++] = static_cast<char>(chunk.classes.empty() ? 0 : chunk.classes[static_cast<std::size_t>(i)]);
          rootOut.write(rec, static_cast<std::streamsize>(off));
        }
        totalCount += n;
        if (pointsStreamedOut) pointsStreamedOut->store(totalCount, std::memory_order_relaxed);
        if (!rootOut) {
          writeFailed = true;
          return false;
        }
        return true;
      },
      &streamErr);
  rootOut.close();

  if (!streamOk) {
    cleanupTemp();
    if (cancelRequested && cancelRequested->load(std::memory_order_relaxed))
      return fail("Import cancelled.");
    return fail(writeFailed ? "point-cloud cache build: disk write failed" : streamErr);
  }
  if (totalCount == 0) {
    cleanupTemp();
    return fail(zeroPointsMessage);
  }

  progressLog.push_back("Indexing " + std::to_string(totalCount) + " point(s)...");

  const std::size_t recordSize = RecordSize(hasColor, hasIntensity, hasClasses);
  std::vector<BuildNode> nodes;
  bool splitFailed = false;
  bool splitCancelled = false;
  int tempFileCounter = 0;
  const int rootIdx =
      SplitOrKeep(rootFile, totalCount, bounds, 0, recordSize, tempDir, tempFileCounter, nodes,
                 errorMessage, &splitFailed, pointsFinalizedOut, cancelRequested, &splitCancelled);
  if (splitFailed || rootIdx < 0) {
    cleanupTemp();
    if (splitCancelled) return fail("Import cancelled.");
    return false;  // *errorMessage already set by SplitOrKeep
  }

  // pointcloud::Octree (and every consumer of it) assumes nodes[0] is the root; the recursive
  // builder above appends children before their parent, so the root lands last. Swap it into
  // place and fix up the two indices' cross-references — cheaper than re-deriving the whole tree
  // in root-first order.
  if (rootIdx != 0) {
    for (auto &n : nodes)
      for (auto &c : n.children) {
        if (c == 0) c = rootIdx;
        else if (c == rootIdx) c = 0;
      }
    std::swap(nodes[0], nodes[static_cast<std::size_t>(rootIdx)]);
  }

  progressLog.push_back(std::to_string(nodes.size()) + " octree node(s) built.");

  // --- Write the final .gscloud: header, node table, then each leaf's temp-file bytes -----------
  std::error_code statEc;
  const auto srcSize = fs::file_size(sourcePath, statEc);
  const auto srcMtime = fs::last_write_time(sourcePath, statEc);
  if (statEc) {
    cleanupTemp();
    return fail("point-cloud cache build: cannot stat the source file");
  }

  bool ok = true;
  {
    std::ofstream out(cachePath, std::ios::binary | std::ios::trunc);
    if (!out) {
      ok = false;
      if (errorMessage) *errorMessage = "point-cloud cache build: cannot create " + cachePath;
    } else {
      out.write(kMagic, sizeof(kMagic));
      WritePod(out, hasClasses ? kVersionClasses : kVersionPlain);
      WritePod(out, static_cast<std::uint64_t>(srcSize));
      WritePod(out, static_cast<std::int64_t>(srcMtime.time_since_epoch().count()));
      WritePod(out, static_cast<std::uint8_t>(hasColor ? 1 : 0));
      WritePod(out, static_cast<std::uint8_t>(hasIntensity ? 1 : 0));
      WritePod(out, static_cast<std::uint8_t>(hasClasses ? 1 : 0));
      const std::uint8_t pad[5] = {0, 0, 0, 0, 0};
      out.write(reinterpret_cast<const char *>(pad), sizeof(pad));
      WritePod(out, static_cast<std::uint32_t>(nodes.size()));
      WritePod(out, static_cast<std::int64_t>(totalCount));

      std::vector<std::int64_t> leafByteOffsets(nodes.size(), -1);
      std::int64_t running = 0;
      for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].isLeaf()) {
          leafByteOffsets[i] = running;
          running += nodes[i].leafPointCount * static_cast<std::int64_t>(recordSize);
        }
      }
      for (std::size_t i = 0; i < nodes.size() && ok; ++i) {
        const BuildNode &n = nodes[i];
        double b[6] = {n.bounds.minX, n.bounds.minY, n.bounds.minZ,
                      n.bounds.maxX, n.bounds.maxY, n.bounds.maxZ};
        out.write(reinterpret_cast<const char *>(b), sizeof(b));
        for (int c : n.children) {
          const std::int32_t cc = c;
          out.write(reinterpret_cast<const char *>(&cc), sizeof(cc));
        }
        const std::int64_t off = leafByteOffsets[i];
        const std::int64_t cnt = n.isLeaf() ? n.leafPointCount : 0;
        out.write(reinterpret_cast<const char *>(&off), sizeof(off));
        out.write(reinterpret_cast<const char *>(&cnt), sizeof(cnt));
        if (!out) ok = false;
      }

      if (ok) {
        std::vector<char> copyBuf(1 << 20);
        for (std::size_t i = 0; i < nodes.size() && ok; ++i) {
          if (!nodes[i].isLeaf()) continue;
          std::ifstream in(nodes[i].leafFile, std::ios::binary);
          if (!in) {
            ok = false;
            if (errorMessage) *errorMessage = "point-cloud cache build: cannot read a temp leaf file";
            break;
          }
          std::int64_t remaining = nodes[i].leafPointCount * static_cast<std::int64_t>(recordSize);
          while (remaining > 0) {
            const std::streamsize toRead = static_cast<std::streamsize>(
                std::min<std::int64_t>(remaining, static_cast<std::int64_t>(copyBuf.size())));
            in.read(copyBuf.data(), toRead);
            if (!in) {
              ok = false;
              if (errorMessage) *errorMessage = "point-cloud cache build: truncated temp leaf file";
              break;
            }
            out.write(copyBuf.data(), toRead);
            remaining -= toRead;
          }
        }
      }
      if (!out) ok = false;
    }
  }
  cleanupTemp();
  if (!ok) {
    std::error_code rmEc;
    fs::remove(cachePath, rmEc);  // never leave a partial cache (REQ-001)
    if (errorMessage && errorMessage->empty()) *errorMessage = "point-cloud cache build failed";
    return false;
  }
  progressLog.push_back("Wrote cache: " + cachePath);
  return true;
}

}  // namespace

bool BuildFromStreamedSource(const std::string &sourcePath, const std::string &cachePath,
                             std::vector<std::string> &progressLog, std::string *errorMessage,
                             std::atomic<std::int64_t> *pointsStreamedOut,
                             std::atomic<std::int64_t> *pointsFinalizedOut,
                             const std::atomic<bool> *cancelRequested,
                             const pointcloud::StreamedPointReader &reader,
                             const char *zeroPointsMessage) {
  return BuildFromStreamedSourceImpl(sourcePath, cachePath, progressLog, errorMessage,
                                 pointsStreamedOut, pointsFinalizedOut, cancelRequested, reader,
                                 zeroPointsMessage);
}

OpenResult Open(const std::string &cachePath) {
  OpenResult res;
  std::ifstream in(cachePath, std::ios::binary);
  if (!in) {
    res.errorMessage = "cannot open '" + cachePath + "'";
    return res;
  }
  char magic[8];
  in.read(magic, sizeof(magic));
  if (!in || std::memcmp(magic, kMagic, sizeof(magic)) != 0) {
    res.errorMessage = "'" + cachePath + "' is not a .gscloud file";
    return res;
  }
  std::uint32_t version = 0;
  ReadPod(in, version);
  if (version != kVersionPlain && version != kVersionClasses) {
    res.errorMessage = "'" + cachePath + "' is a newer/older .gscloud version (" +
                       std::to_string(version) + ")";
    return res;
  }
  std::uint64_t srcSize = 0;
  std::int64_t srcMtime = 0;
  std::uint8_t hasColorByte = 0, hasIntensityByte = 0, hasClassesByte = 0;
  ReadPod(in, srcSize);
  ReadPod(in, srcMtime);
  ReadPod(in, hasColorByte);
  ReadPod(in, hasIntensityByte);
  ReadPod(in, hasClassesByte);
  std::uint8_t pad[5];
  in.read(reinterpret_cast<char *>(pad), sizeof(pad));
  std::uint32_t nodeCount = 0;
  std::int64_t totalPointCount = 0;
  ReadPod(in, nodeCount);
  ReadPod(in, totalPointCount);
  if (!in) {
    res.errorMessage = "'" + cachePath + "' header is truncated";
    return res;
  }

  pointcloud::Octree tree;
  tree.totalPointCount = totalPointCount;
  tree.nodes.resize(nodeCount);
  for (auto &n : tree.nodes) {
    double b[6];
    in.read(reinterpret_cast<char *>(b), sizeof(b));
    n.bounds = pointcloud::Bounds{b[0], b[1], b[2], b[3], b[4], b[5]};
    for (auto &c : n.children) {
      std::int32_t cc = 0;
      ReadPod(in, cc);
      c = cc;
    }
    std::int64_t off = 0, cnt = 0;
    ReadPod(in, off);
    ReadPod(in, cnt);
    n.pointIndexBegin = off;  // byte offset — see the OpenCache field-reuse note in the header
    n.pointCount = cnt;
  }
  if (!in) {
    res.errorMessage = "'" + cachePath + "' node table is truncated";
    return res;
  }

  res.ok = true;
  res.cache.cachePath = cachePath;
  res.cache.octree = std::move(tree);
  res.cache.hasColor = hasColorByte != 0;
  res.cache.hasIntensity = hasIntensityByte != 0;
  res.cache.hasClasses = version == kVersionClasses && hasClassesByte != 0;
  res.cache.totalPointCount = totalPointCount;
  res.cache.stamp.sizeBytes = srcSize;
  res.cache.stamp.mtimeTicks = srcMtime;
  return res;
}

OpenResult Open(const std::string &cachePath, std::shared_ptr<const pointcloud::ScanView> view) {
  OpenResult res = Open(cachePath);
  if (!res.ok || !view || view->empty()) return res;
  OpenCache &cache = res.cache;
  cache.octree = view->withoutHidden(std::move(cache.octree));
  if (!view->classLayer.empty()) {
    std::ifstream in(fs::u8path(ClassFilePath(cachePath, view->classLayer)), std::ios::binary | std::ios::ate);
    const std::int64_t size = in ? static_cast<std::int64_t>(in.tellg()) : -1;
    char magic[8] = {};
    SourceStamp stamp;
    std::int64_t count = -1;
    if (in.seekg(0) && in.read(magic, sizeof(magic))) {
      ReadPod(in, stamp.sizeBytes);
      ReadPod(in, stamp.mtimeTicks);
      ReadPod(in, count);
    }
    cache.classLayerOk = in && std::memcmp(magic, kClassMagic, sizeof(magic)) == 0 &&
                         stamp.sizeBytes == cache.stamp.sizeBytes && stamp.mtimeTicks == cache.stamp.mtimeTicks &&
                         count == cache.totalPointCount && size == kClassHeaderSize + count;
  }
  if (!view->classLayer.empty() && !cache.classLayerOk) {
    cache.lostClassFile = ClassFilePath(cachePath, view->classLayer);
    auto fallback = std::make_shared<pointcloud::ScanView>(*view);
    fallback->classLayer.clear();
    fallback->classEdits = std::exchange(fallback->layerEdits, {});
    fallback->classEdits.insert(fallback->classEdits.end(), view->classEdits.begin(), view->classEdits.end());
    view = std::move(fallback);
  }
  cache.view = std::move(view);
  return res;
}

namespace {

std::uint64_t ScanVersionOf(const SourceStamp &stamp, bool hasClasses) {
  std::uint64_t h = 14695981039346656037ull;  // FNV-1a, by the word
  for (const std::uint64_t v : {stamp.sizeBytes, static_cast<std::uint64_t>(stamp.mtimeTicks),
                                static_cast<std::uint64_t>(hasClasses)})
    h = (h ^ v) * 1099511628211ull;
  return h == 0 ? 1 : h;
}

}  // namespace

std::uint64_t ScanVersion(const OpenCache &cache) {
  return ScanVersionOf(cache.stamp, cache.hasClasses);
}

std::uint64_t SourceScanVersion(const std::string &sourcePath, bool hasClasses) {
  std::error_code error;
  const auto path = fs::u8path(sourcePath);
  const auto size = fs::file_size(path, error);
  if (error) return 0;
  const auto mtime = fs::last_write_time(path, error);
  if (error) return 0;
  return ScanVersionOf({static_cast<std::uint64_t>(size), static_cast<std::int64_t>(mtime.time_since_epoch().count())},
                       hasClasses);
}

std::string MissingClassLayer(const OpenCache &cache) {
  if (cache.lostClassFile.empty()) return {};
  return "the file with its worked-out classes (" + cache.lostClassFile +
         ") is missing or belongs to another scan. The classes the scan came with are used, with the ones painted by "
         "hand.";
}

DeviationFile::~DeviationFile() {
  std::error_code ec;
  fs::remove(fs::u8path(path), ec);
}

namespace {
/// Which point of the whole cache a leaf's first one is. What other files keep of its points is there too, whatever order
/// the nodes are in.
std::int64_t FirstPointOf(const OpenCache &cache, const pointcloud::Node &leaf) {
  return leaf.pointIndexBegin / static_cast<std::int64_t>(RecordSize(cache.hasColor, cache.hasIntensity, cache.hasClasses));
}
}  // namespace

bool ReadLeaf(const OpenCache &cache, int leafNodeIndex, pointcloud::PointSet *out) {
  out->clear();
  if (leafNodeIndex < 0 || static_cast<std::size_t>(leafNodeIndex) >= cache.octree.nodes.size())
    return false;
  const pointcloud::Node &node = cache.octree.nodes[static_cast<std::size_t>(leafNodeIndex)];
  if (!node.isLeaf()) return false;

  std::ifstream in(cache.cachePath, std::ios::binary);
  if (!in) return false;
  const std::int64_t sectionStart =
      PointDataSectionStart(static_cast<std::uint32_t>(cache.octree.nodes.size()));
  in.seekg(sectionStart + node.pointIndexBegin, std::ios::beg);
  if (!in) return false;

  const std::size_t recordSize = RecordSize(cache.hasColor, cache.hasIntensity, cache.hasClasses);
  const std::size_t count = static_cast<std::size_t>(node.pointCount);

  // One read() for the whole leaf rather than one per point — a leaf is bounded to
  // kLeafPointThreshold points (a few MB at most), so reading it whole is always safe, and this is
  // called once per leaf every time a preview/renderer pages one in.
  std::vector<char> raw(count * recordSize);
  in.read(raw.data(), static_cast<std::streamsize>(raw.size()));
  if (!in) return false;

  out->xyz.resize(count * 3);
  if (cache.hasColor) out->colorsRgb.resize(count * 3);
  if (cache.hasIntensity) out->intensity.resize(count);
  if (cache.hasClasses) out->classes.resize(count);
  for (std::size_t i = 0; i < count; ++i) {
    const char *rec = raw.data() + i * recordSize;
    std::memcpy(&out->xyz[i * 3], rec, 3 * sizeof(double));
    rec += 3 * sizeof(double);
    if (cache.hasColor) {
      std::memcpy(&out->colorsRgb[i * 3], rec, 3 * sizeof(float));
      rec += 3 * sizeof(float);
    }
    if (cache.hasIntensity) {
      std::memcpy(&out->intensity[i], rec, sizeof(float));
      rec += sizeof(float);
    }
    if (cache.hasClasses) out->classes[i] = static_cast<std::uint8_t>(*rec);
  }

  const std::int64_t firstPoint = FirstPointOf(cache, node);
  if (cache.deviations) {
    out->deviations.resize(count);
    std::ifstream file(fs::u8path(cache.deviations->path), std::ios::binary);
    file.seekg(firstPoint * static_cast<std::int64_t>(sizeof(pointcloud::Deviation)), std::ios::beg);
    file.read(reinterpret_cast<char *>(out->deviations.data()),
              static_cast<std::streamsize>(count * sizeof(pointcloud::Deviation)));
    if (!file) out->deviations.clear();
  }
  if (!cache.view) return true;
  if (cache.classLayerOk) {
    out->classes.resize(count);
    std::ifstream layer(fs::u8path(ClassFilePath(cache.cachePath, cache.view->classLayer)), std::ios::binary);
    layer.seekg(kClassHeaderSize + firstPoint, std::ios::beg);
    layer.read(reinterpret_cast<char *>(out->classes.data()), static_cast<std::streamsize>(count));
    if (!layer) {
      out->clear();
      return false;
    }
  }
  cache.view->apply(node.bounds, out);
  return true;
}

bool ReadLeafPoints(const OpenCache &cache, int leafNodeIndex, std::vector<double> &outXyz,
                    std::vector<float> &outColorsRgb, std::vector<float> &outIntensity) {
  pointcloud::PointSet points;
  const bool ok = ReadLeaf(cache, leafNodeIndex, &points);
  outXyz = std::move(points.xyz);
  outColorsRgb = std::move(points.colorsRgb);
  outIntensity = std::move(points.intensity);
  return ok;
}

std::string ClassFilePath(const std::string &cachePath, const std::string &layer) {
  return cachePath + "." + layer + ".gsclass";
}

bool WriteClassFile(const OpenCache &cache, const std::string &layer,
                    const std::function<bool(pointcloud::PointSet *)> &classify) {
  const fs::path path = fs::u8path(ClassFilePath(cache.cachePath, layer));
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(kClassMagic, sizeof(kClassMagic));
  WritePod(out, cache.stamp.sizeBytes);
  WritePod(out, cache.stamp.mtimeTicks);
  WritePod(out, cache.totalPointCount);

  std::int64_t written = 0;
  bool ok = true;
  pointcloud::PointSet leaf;
  for (std::size_t i = 0; ok && i < cache.octree.nodes.size(); ++i) {
    const pointcloud::Node &node = cache.octree.nodes[i];
    if (!node.isLeaf() || node.pointCount == 0) continue;
    ok = ReadLeaf(cache, static_cast<int>(i), &leaf) && static_cast<std::int64_t>(leaf.count()) == node.pointCount;
    if (!ok) break;
    leaf.classes.resize(leaf.count());
    ok = classify(&leaf) && out.seekp(kClassHeaderSize + FirstPointOf(cache, node)) &&
         out.write(reinterpret_cast<const char *>(leaf.classes.data()), static_cast<std::streamsize>(leaf.count()));
    written += node.pointCount;
  }
  out.close();
  ok = ok && out && written == cache.totalPointCount;
  if (!ok) {
    std::error_code ec;
    fs::remove(path, ec);
  }
  return ok;
}

bool WriteDeviationFile(const OpenCache &cache, const DeviationFile &to, const pointcloud::ScanView &shown,
                        const std::function<bool(pointcloud::PointSet *)> &measure, std::string *errorMessage) {
  const auto fail = [&](const char *why) {
    *errorMessage = why;
    return false;
  };
  constexpr const char *kNotRead = "the scan's cache could not be read.";
  constexpr const char *kNotWritten = "the result could not be written to the temporary folder. Is the disk full?";
  std::ofstream out(fs::u8path(to.path), std::ios::binary | std::ios::trunc);
  std::int64_t written = 0;
  if (!out) return fail(kNotWritten);
  pointcloud::PointSet leaf;
  for (std::size_t i = 0; i < cache.octree.nodes.size(); ++i) {
    const pointcloud::Node &node = cache.octree.nodes[i];
    if (!node.isLeaf() || node.pointCount == 0) continue;
    leaf.clear();
    const bool hidden = shown.hides(node.bounds);
    if (!hidden && !(ReadLeaf(cache, static_cast<int>(i), &leaf) && static_cast<std::int64_t>(leaf.count()) == node.pointCount))
      return fail(kNotRead);
    leaf.deviations.assign(static_cast<std::size_t>(node.pointCount), pointcloud::kNotCompared);
    if (!hidden && !measure(&leaf)) return false;
    constexpr std::int64_t kSize = sizeof(pointcloud::Deviation);
    if (!out.seekp(FirstPointOf(cache, node) * kSize) ||
        !out.write(reinterpret_cast<const char *>(leaf.deviations.data()), static_cast<std::streamsize>(node.pointCount * kSize)))
      return fail(kNotWritten);
    written += node.pointCount;
  }
  out.close();
  if (!out) return fail(kNotWritten);
  return written == cache.totalPointCount || fail(kNotRead);
}

bool MatchesSource(const std::string &cachePath, const std::string &sourcePath) {
  const OpenResult res = Open(cachePath);
  if (!res.ok) return false;
  std::error_code ec;
  const auto srcSize = fs::file_size(sourcePath, ec);
  if (ec) return false;
  const auto srcMtime = fs::last_write_time(sourcePath, ec);
  if (ec) return false;
  return res.cache.stamp.sizeBytes == static_cast<std::uint64_t>(srcSize) &&
        res.cache.stamp.mtimeTicks == static_cast<std::int64_t>(srcMtime.time_since_epoch().count());
}

}  // namespace pointcloudcache
