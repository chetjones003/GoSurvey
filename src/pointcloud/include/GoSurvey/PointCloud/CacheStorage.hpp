#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "GoSurvey/PointCloud/StreamedChunk.hpp"
#include "GoSurvey/PointCloud/Octree.hpp"
#include "GoSurvey/PointCloud/ScanView.hpp"

/// `.gscloud` out-of-core point-cloud cache (REQ-171/172, ADR-060).
///
/// A sidecar file next to the source scan holding a pre-built octree (`pointcloud::Octree`) plus,
/// per leaf, its point data on disk — built once from a source scan via a purely
/// **out-of-core** construction: the source is streamed once into a root temp file (bounded
/// memory), then recursively bucket-split into child
/// temp files entirely by local disk IO, never holding more than one chunk of points in memory at
/// once. This is what makes importing a multi-GB scan not exhaust RAM (the bug ADR-060 exists to
/// fix — see the point-cloud epic's TASK-270 log).
namespace pointcloudcache {

/// Format-neutral out-of-core cache construction. The reader streams bounded chunks synchronously;
/// each view is valid only during its callback. The caller supplies the established no-points error.
/// \p scansPlaced marks the cache of a file whose scans stand apart as having each in its place.
[[nodiscard]] bool BuildFromStreamedSource(
    const std::string &sourcePath, const std::string &cachePath,
    std::vector<std::string> &progressLog, std::string *errorMessage,
    std::atomic<std::int64_t> *pointsStreamedOut,
    std::atomic<std::int64_t> *pointsFinalizedOut,
    const std::atomic<bool> *cancelRequested, const pointcloud::StreamedPointReader &reader,
    const char *zeroPointsMessage, bool scansPlaced = false);

/// Header stamp (ADR-060 (b)): identifies the source file this cache was built from, so a stale or
/// mismatched cache is detected and rebuilt rather than silently trusted.
struct SourceStamp {
  std::uint64_t sizeBytes = 0;
  /// Opaque `std::filesystem::file_time_type` tick count — never a real calendar time (that would
  /// need `clock_cast`, whose MSVC support is uneven). Only ever compared to another tick count
  /// read the same way, on the same machine, which is all a staleness check needs. One bit of it is turned over when
  /// \ref OpenCache::scansPlaced is set.
  std::int64_t mtimeTicks = 0;
};

/// How far each point of a cache is from what the scan was compared with, in the cache's own order. It is a temporary file,
/// deleted with the last thing that uses it.
struct DeviationFile {
  explicit DeviationFile(std::string file) : path(std::move(file)) {}
  ~DeviationFile();
  DeviationFile(const DeviationFile &) = delete;
  DeviationFile &operator=(const DeviationFile &) = delete;

  const std::string path;
};

/// The small, always-in-memory part of an open cache: the octree structure and the flags/counts
/// needed to interpret leaf point data. Point data itself is read on demand via \ref ReadLeafPoints
/// — this struct alone is typically a few thousand nodes, not gigabytes.
///
/// **Field reuse note**: for an `Octree` obtained this way, each leaf `Node::pointIndexBegin`
/// holds a **byte offset into the cache file's point-data section** — not an index into
/// `Octree::pointIndices` (which `pointcloudcache` leaves empty; that indexing scheme is
/// `pointcloudoctree.hpp`'s in-memory-build convention, meaningless for a disk-backed tree). This
/// is a pragmatic reuse of one field for two purposes across the two ways an `Octree` gets built,
/// documented here rather than forking the type — see TASK-270 for the tradeoff.
struct OpenCache {
  std::string cachePath;
  pointcloud::Octree octree;
  bool hasColor = false;
  bool hasIntensity = false;
  bool hasClasses = false;
  std::int64_t totalPointCount = 0;
  SourceStamp stamp;
  /// The scans of a file with several were put where each stands. Caches written before that was done have them all on
  /// top of the first.
  bool scansPlaced = false;
  /// Which points exist for the drawing. Every read of the cache goes through it, so a hidden point reaches nobody. When
  /// the class file it names is lost, this is the view without it: its painted regions are back in `classEdits`.
  std::shared_ptr<const pointcloud::ScanView> view;
  /// The view's class file is there and belongs to this cache.
  bool classLayerOk = false;
  /// The class file the view named, when it is missing or belongs to another scan. The scan's own classes are used.
  std::string lostClassFile;
  /// When set, \ref ReadLeaf gives points their deviations out of it. They stay without where it cannot be read.
  std::shared_ptr<const DeviationFile> deviations;
};

/// Reads a cache's header + octree structure (not point data) from `cachePath`. `ok` is false and
/// `errorMessage` is set if the file is missing, truncated, or its magic/version does not match —
/// a caller should treat this the same as ADR-060 (d)'s "missing file is a logged rebuild, never a
/// load failure."
struct OpenResult {
  bool ok = false;
  std::string errorMessage;
  OpenCache cache;
};
[[nodiscard]] OpenResult Open(const std::string &cachePath);
/// The same, seen through \p view (may be null): the octree leaves out what is clipped away, and leaves come back
/// without their hidden points.
[[nodiscard]] OpenResult Open(const std::string &cachePath, std::shared_ptr<const pointcloud::ScanView> view);

/// Tells one version of a scan file from another by what the cache says of it, never 0. Any change to the file gives
/// another number, and so does a cache that has classes where the one before had none.
[[nodiscard]] std::uint64_t ScanVersion(const OpenCache &cache);

/// What to tell the user when the view's class file is missing or belongs to another scan; empty when all is well.
[[nodiscard]] std::string MissingClassLayer(const OpenCache &cache);

/// Reads one leaf's visible points, with every channel the cache has. False as for \ref ReadLeafPoints.
[[nodiscard]] bool ReadLeaf(const OpenCache &cache, int leafNodeIndex, pointcloud::PointSet *out);

/// Classes worked out by a command, one byte per point of the cache in the cache's own order, kept beside it as
/// `<cache>.<layer>.gsclass`. The cache itself is never rewritten.
[[nodiscard]] std::string ClassFilePath(const std::string &cachePath, const std::string &layer);

/// Writes class file \p layer for \p cache, one leaf after another. \p classify is given a leaf's points and sets their
/// classes, starting from the ones \p cache reads them with (0 where the scan has none). The cache must be open without
/// anything hidden. False when a leaf could not be read, the file not written, or \p classify returned false to stop.
[[nodiscard]] bool WriteClassFile(const OpenCache &cache, const std::string &layer,
                                  const std::function<bool(pointcloud::PointSet *)> &classify);

/// Writes the file of \p to that \ref OpenCache::deviations reads. \p measure is given a leaf's points and sets their
/// deviations, all `kNotCompared` before; leaves \p shown hides are passed over. The cache must be open without anything
/// hidden. False as for \ref WriteClassFile, with \p errorMessage set unless it was \p measure that stopped it.
[[nodiscard]] bool WriteDeviationFile(const OpenCache &cache, const DeviationFile &to, const pointcloud::ScanView &shown,
                                      const std::function<bool(pointcloud::PointSet *)> &measure,
                                      std::string *errorMessage);

/// Reads leaf `leafNodeIndex`'s point data from `cache.cachePath` on disk into `outXyz` (+
/// `outColorsRgb`/`outIntensity` if the cache carries those channels). Returns false (leaving the
/// outputs empty) if `leafNodeIndex` does not name a leaf node or the read fails.
[[nodiscard]] bool ReadLeafPoints(const OpenCache &cache, int leafNodeIndex,
                                   std::vector<double> &outXyz, std::vector<float> &outColorsRgb,
                                   std::vector<float> &outIntensity);

/// Compares `cachePath`'s stored \ref SourceStamp against `sourcePath`'s current size/mtime
/// (ADR-060 (b)). `true` only when the cache file exists, parses, and matches exactly — any other
/// outcome (missing cache, parse failure, mismatch) is `false`, meaning "rebuild."
[[nodiscard]] bool MatchesSource(const std::string &cachePath, const std::string &sourcePath);

}  // namespace pointcloudcache
