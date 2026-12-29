#include "f2f/CadFieldPhotosCommands.hpp"

#include "CadCommandsInternal.hpp"
#include "ProjectFiles.hpp"
#include "engine/CommandRegistry.hpp"

#include <GoSurvey/Core/Units.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <unordered_map>

namespace photo_fs = std::filesystem;
namespace gs_photos = GoSurvey::Survey;

namespace {

constexpr std::size_t kExifReadBudgetBytes = 262144;  // 256 KB covers any JPEG/PNG EXIF header safely.

std::string LowerPhotoAscii(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
  return out;
}

photo_fs::path Utf8ToPath(const std::string& utf8) {
  return photo_fs::u8path(utf8);
}

std::string PathToUtf8(const photo_fs::path& p) {
  return p.generic_u8string();
}

std::string ActiveProjectFolderUtf8(const AppCommandState& st) {
  if (st.activeDrawingIdx < 1 || st.activeDrawingIdx >= static_cast<int>(st.drawingTabs.size())) return {};
  const std::uint32_t uid = st.drawingTabs[static_cast<std::size_t>(st.activeDrawingIdx)].projectUid;
  if (uid == 0) return {};
  for (const auto& s : st.openProjects) {
    if (s.uid == uid) return PathToUtf8(s.project.Folder());
  }
  return {};
}

std::uint32_t ActiveProjectUidForPhotos(const AppCommandState& st) {
  if (st.activeDrawingIdx < 1 || st.activeDrawingIdx >= static_cast<int>(st.drawingTabs.size())) return 0;
  return st.drawingTabs[static_cast<std::size_t>(st.activeDrawingIdx)].projectUid;
}

std::string ActiveDrawingFolderUtf8(const AppCommandState& st) {
  if (!st.activeDocFilePath.empty()) {
    const photo_fs::path parent = Utf8ToPath(st.activeDocFilePath).parent_path();
    if (!parent.empty()) return PathToUtf8(parent);
  }
  if (st.activeDrawingIdx >= 1 && st.activeDrawingIdx < static_cast<int>(st.documents.size())) {
    const std::string& fp = st.documents[static_cast<std::size_t>(st.activeDrawingIdx)].filePath;
    if (!fp.empty()) {
      const photo_fs::path parent = Utf8ToPath(fp).parent_path();
      if (!parent.empty()) return PathToUtf8(parent);
    }
  }
  return {};
}

/// Copies \p source into `<baseFolder>/Photos/` deduplicating by content hash so identical files are reused.
/// Returns the relative path ("Photos/<name>") and sets \p outCopiedAbs to the destination absolute path.
bool CopyPhotoIntoBaseFolder(const photo_fs::path& source, const photo_fs::path& baseFolder, const std::string& contentHash,
                             std::string* outRelative, photo_fs::path* outCopiedAbs, std::string* outErr) {
  std::error_code ec;
  if (!photo_fs::is_regular_file(source, ec)) {
    if (outErr) *outErr = "Source photo file does not exist or is unreadable.";
    return false;
  }

  const photo_fs::path photosDir = baseFolder / "Photos";
  photo_fs::create_directories(photosDir, ec);
  if (ec) {
    if (outErr) *outErr = "Could not create Photos folder: " + ec.message();
    return false;
  }

  // If the source is ALREADY inside `<baseFolder>/Photos/`, reuse it directly.
  const photo_fs::path canonSrc = photo_fs::weakly_canonical(source, ec);
  const photo_fs::path canonPhotos = photo_fs::weakly_canonical(photosDir, ec);
  if (!ec) {
    const photo_fs::path relToPhotos = canonSrc.lexically_relative(canonPhotos);
    const std::string relStr = relToPhotos.generic_u8string();
    if (!relStr.empty() && relStr.rfind("..", 0) != 0 && relStr != ".") {
      *outRelative = "Photos/" + relStr;
      if (outCopiedAbs) *outCopiedAbs = canonSrc;
      return true;
    }
  }

  // Deduplicate against existing files already in `Photos/` by content hash.
  if (!contentHash.empty()) {
    const std::uintmax_t srcSize = photo_fs::file_size(source, ec);
    if (!ec) {
      for (photo_fs::directory_iterator it(photosDir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        if (photo_fs::file_size(it->path(), ec) != srcSize) continue;
        if (ComputeFieldPhotoFileHash(it->path().u8string()) == contentHash) {
          *outRelative = "Photos/" + it->path().filename().u8string();
          if (outCopiedAbs) *outCopiedAbs = it->path();
          return true;
        }
      }
    }
  }

  // Pick a non-colliding filename inside `Photos/`.
  const std::string stem = source.stem().u8string();
  const std::string ext = source.extension().u8string();
  photo_fs::path dest = photosDir / source.filename();
  int suffix = 2;
  while (photo_fs::exists(dest, ec) && suffix < 10000) {
    dest = photosDir / photo_fs::u8path(stem + "_" + std::to_string(suffix++) + ext);
  }
  if (photo_fs::exists(dest, ec)) {
    if (outErr) *outErr = "Could not allocate a unique photo filename in Photos/.";
    return false;
  }

  photo_fs::copy_file(source, dest, photo_fs::copy_options::none, ec);
  if (ec) {
    if (outErr) *outErr = "Could not copy photo into Photos/: " + ec.message();
    return false;
  }

  *outRelative = "Photos/" + dest.filename().u8string();
  if (outCopiedAbs) *outCopiedAbs = dest;
  return true;
}

std::string MakePhotoLinkId(int pointId, const std::string& contentHash, const std::string& relPath,
                            const std::vector<gs_photos::FieldPhotoLink>& existing) {
  const std::string seed = std::to_string(pointId) + "|" + contentHash + "|" + relPath;
  std::string base = gs_photos::ComputePhotoContentHash(
      reinterpret_cast<const std::uint8_t*>(seed.data()), seed.size());
  std::string id = base;
  int n = 2;
  auto taken = [&](const std::string& cand) {
    for (const auto& l : existing)
      if (l.id == cand) return true;
    return false;
  };
  while (taken(id)) id = base + "_" + std::to_string(n++);
  return id;
}

}  // namespace

gs_photos::ExifMetadata ReadFieldPhotoExifFromFile(const std::string& absPath) {
  if (absPath.empty()) return {};
  std::ifstream in(Utf8ToPath(absPath), std::ios::binary);
  if (!in.is_open()) return {};

  std::uint8_t sig[16] = {};
  in.read(reinterpret_cast<char*>(sig), sizeof(sig));
  const std::streamsize sigGot = in.gcount();
  if (sigGot < 8) return {};

  constexpr std::size_t kMaxExifPayload = 1024u * 1024u;  // 1 MB cap per EXIF segment/chunk

  // 1. JPEG: stream markers via seekg so APP1 after large ICC/XMP blocks is always reached.
  if (sig[0] == 0xFF && sig[1] == 0xD8) {
    in.clear();
    in.seekg(2, std::ios::beg);
    for (int guard = 0; guard < 2048 && in; ++guard) {
      int ch = in.get();
      if (ch != 0xFF) break;
      while (ch == 0xFF) ch = in.get();
      if (ch == EOF) break;
      const auto marker = static_cast<std::uint8_t>(ch);
      if (marker == 0xD9 || marker == 0xDA) break;  // EOI or SOS
      if (marker == 0x00 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
      std::uint8_t lenBuf[2] = {};
      if (!in.read(reinterpret_cast<char*>(lenBuf), 2)) break;
      const std::size_t segLen = (static_cast<std::size_t>(lenBuf[0]) << 8) | lenBuf[1];
      if (segLen < 2) break;
      const std::size_t payloadLen = segLen - 2;
      if (marker == 0xE1 && payloadLen >= 14 && payloadLen <= kMaxExifPayload) {
        std::vector<std::uint8_t> payload(payloadLen);
        if (!in.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(payloadLen))) break;
        if (std::memcmp(payload.data(), "Exif\0\0", 6) == 0) {
          const gs_photos::ExifMetadata parsed =
              gs_photos::ParseExifFromBytes(payload.data() + 6, payloadLen - 6);
          if (parsed.hasGps || !parsed.dateTimeOriginal.empty() || parsed.hasExif) return parsed;
        }
      } else {
        in.seekg(static_cast<std::streamoff>(payloadLen), std::ios::cur);
      }
    }
    return {};
  }

  // 2. PNG: walk chunks via seekg so an eXIf chunk placed after large IDAT chunks is still read.
  static constexpr std::uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  if (std::memcmp(sig, kPngSig, 8) == 0) {
    in.clear();
    in.seekg(8, std::ios::beg);
    for (int guard = 0; guard < 4096 && in; ++guard) {
      std::uint8_t hdr[8] = {};
      if (!in.read(reinterpret_cast<char*>(hdr), 8)) break;
      const std::uint32_t chunkLen = (static_cast<std::uint32_t>(hdr[0]) << 24) |
                                     (static_cast<std::uint32_t>(hdr[1]) << 16) |
                                     (static_cast<std::uint32_t>(hdr[2]) << 8) |
                                     static_cast<std::uint32_t>(hdr[3]);
      if (std::memcmp(hdr + 4, "eXIf", 4) == 0 && chunkLen >= 8 && chunkLen <= kMaxExifPayload) {
        std::vector<std::uint8_t> payload(chunkLen);
        if (!in.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(chunkLen))) break;
        return gs_photos::ParseExifFromBytes(payload.data(), payload.size());
      }
      if (std::memcmp(hdr + 4, "IEND", 4) == 0) break;
      in.seekg(static_cast<std::streamoff>(chunkLen) + 4, std::ios::cur);
    }
    return {};
  }

  // 3. Raw TIFF (arbitrary IFD offsets): read up to 8 MB bounded buffer.
  if ((sig[0] == 'I' && sig[1] == 'I' && sig[2] == 42 && sig[3] == 0) ||
      (sig[0] == 'M' && sig[1] == 'M' && sig[2] == 0 && sig[3] == 42)) {
    std::error_code ec;
    const std::uintmax_t fileSize = photo_fs::file_size(Utf8ToPath(absPath), ec);
    constexpr std::uintmax_t kMaxTiffRead = 8u * 1024u * 1024u;
    const std::size_t toRead = (!ec && fileSize > 0)
                                   ? static_cast<std::size_t>(std::min<std::uintmax_t>(fileSize, kMaxTiffRead))
                                   : kExifReadBudgetBytes;
    in.clear();
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(toRead);
    in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    const std::streamsize got = in.gcount();
    if (got <= 0) return {};
    return gs_photos::ParseExifFromBytes(buf.data(), static_cast<std::size_t>(got));
  }

  return {};
}

std::string ComputeFieldPhotoFileHash(const std::string& absPath) {
  if (absPath.empty()) return {};
  std::ifstream in(Utf8ToPath(absPath), std::ios::binary);
  if (!in.is_open()) return {};
  std::uint64_t h = 14695981039346656037ull;
  std::size_t total = 0;
  std::uint8_t chunk[16384];
  while (in) {
    in.read(reinterpret_cast<char*>(chunk), sizeof(chunk));
    const std::streamsize got = in.gcount();
    if (got <= 0) break;
    for (std::streamsize i = 0; i < got; ++i) {
      h ^= static_cast<std::uint64_t>(chunk[i]);
      h *= 1099511628211ull;
    }
    total += static_cast<std::size_t>(got);
  }
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%016llx-%zu", static_cast<unsigned long long>(h), total);
  return std::string(buf);
}

std::string ResolveFieldPhotoAbsolutePath(const AppCommandState& st, const gs_photos::FieldPhotoLink& link) {
  if (link.relativePath.empty()) return {};
  std::error_code ec;
  const photo_fs::path stored = Utf8ToPath(link.relativePath);
  if (stored.is_absolute()) {
    return photo_fs::is_regular_file(stored, ec) ? PathToUtf8(stored) : std::string();
  }
  const std::string projFolder = ActiveProjectFolderUtf8(st);
  if (!projFolder.empty()) {
    const photo_fs::path cand = Utf8ToPath(projFolder) / stored;
    if (photo_fs::is_regular_file(cand, ec)) return PathToUtf8(cand);
  }
  const std::string drawFolder = ActiveDrawingFolderUtf8(st);
  if (!drawFolder.empty()) {
    const photo_fs::path cand = Utf8ToPath(drawFolder) / stored;
    if (photo_fs::is_regular_file(cand, ec)) return PathToUtf8(cand);
  }
  return {};
}

std::vector<std::string> ScanFieldPhotoFolder(const std::string& folderPath, bool recursive) {
  std::vector<std::string> out;
  if (folderPath.empty()) return out;
  std::error_code ec;
  const photo_fs::path root = Utf8ToPath(folderPath);
  if (!photo_fs::is_directory(root, ec)) return out;

  auto collect = [&](const photo_fs::path& p) {
    if (!photo_fs::is_regular_file(p, ec)) return;
    const std::string name = p.filename().u8string();
    if (gs_photos::IsSupportedPhotoExtension(name)) out.push_back(PathToUtf8(p));
  };

  if (recursive) {
    for (photo_fs::recursive_directory_iterator it(root, photo_fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
      collect(it->path());
    }
  } else {
    for (photo_fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
      collect(it->path());
    }
  }

  std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
    return LowerPhotoAscii(a) < LowerPhotoAscii(b);
  });
  return out;
}

double DefaultFieldPhotoGpsRadius(int drawingInsUnits) {
  // Metric DXF $INSUNITS -> 8 m; imperial/feet -> 25 ft; inches -> 300 in.
  if (drawingInsUnits == 1) return 300.0;
  if (drawingInsUnits == 4) return 8000.0;
  if (drawingInsUnits == 5) return 800.0;
  if (drawingInsUnits == 6) return 8.0;
  if (drawingInsUnits == 7) return 0.008;
  return 25.0;
}

gs_photos::PhotoMatchReport MatchFieldPhotoFiles(const AppCommandState& st, const std::vector<std::string>& filePaths,
                                              double maxGpsDistance) {
  std::vector<gs_photos::PhotoCandidateInput> inputs;
  inputs.reserve(filePaths.size());
  for (const std::string& p : filePaths) {
    if (p.empty()) continue;
    gs_photos::PhotoCandidateInput in;
    in.sourcePath = p;
    in.fileName = Utf8ToPath(p).filename().u8string();
    in.exif = ReadFieldPhotoExifFromFile(p);
    inputs.push_back(std::move(in));
  }

  gs_photos::PhotoMatchOptions opts;
  opts.coordinateSystemCode = st.drawing.drawingSettings.zoneCode;
  opts.worldOriginX = st.drawing.worldDocumentOriginX;
  opts.worldOriginY = st.drawing.worldDocumentOriginY;
  opts.maxGpsDistance = (std::isfinite(maxGpsDistance) && maxGpsDistance > 0.0)
                            ? maxGpsDistance
                            : DefaultFieldPhotoGpsRadius(st.drawing.drawingInsUnits);
  const double metersPerUnit = GoSurvey::Core::MetersPerInsUnit(
      st.drawing.drawingInsUnits, st.drawing.drawingInsUnits == 21);
  const double physicalAmbiguityInDrawingUnits =
      (std::isfinite(metersPerUnit) && metersPerUnit > 1e-9) ? (0.9144 / metersPerUnit) : 3.0;
  opts.ambiguityMinDelta = std::min(opts.maxGpsDistance * 0.15, physicalAmbiguityInDrawingUnits);

  // Feed persisted SurveyPoint timestamps (#1869) into EXIF GPS timestamp tie-breaking (#1868).
  for (const SurveyPoint& pt : st.drawing.surveyPoints) {
    if (pt.id > 0 && !pt.capturedAtIso.empty()) {
      opts.pointTimestampsIso[pt.id] = pt.capturedAtIso;
    }
  }

  DrawingWgs84Frame frame;
  std::string frameErr;
  if (!opts.coordinateSystemCode.empty() && frame.Open(st, &frameErr)) {
    opts.wgs84ToLocal = [&frame](double lonDeg, double latDeg, double* outX, double* outY) {
      const geo::GeoResult r = frame.LocalFromWgs84(lonDeg, latDeg);
      if (!r.ok) return false;
      *outX = r.x;
      *outY = r.y;
      return true;
    };
  }

  return gs_photos::MatchFieldPhotos(inputs, st.drawing.surveyPoints, opts);
}

int AttachFieldPhotos(AppCommandState& st, const std::vector<FieldPhotoAssignRequest>& requests,
                      std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back("FIELDPHOTOS — the project is read-only; no photos were attached.");
    return 0;
  }

  const std::string projFolder = ActiveProjectFolderUtf8(st);
  const std::string drawFolder = ActiveDrawingFolderUtf8(st);
  const std::string targetBase = !projFolder.empty() ? projFolder : drawFolder;
  const std::uint32_t projUid = ActiveProjectUidForPhotos(st);

  std::vector<gs_photos::FieldPhotoLink> staged;
  std::vector<std::string> copiedForProject;
  int skippedDupes = 0;

  for (const FieldPhotoAssignRequest& req : requests) {
    if (req.pointId <= 0 || req.sourcePath.empty()) continue;
    if (SurveyPointIndexForId(st, req.pointId) < 0) continue;

    const std::string hash = ComputeFieldPhotoFileHash(req.sourcePath);
    if (hash.empty()) {
      log.push_back("FIELDPHOTOS — skipped unreadable photo: " + req.sourcePath);
      continue;
    }

    // Avoid linking the exact same photo twice to the same survey point.
    bool alreadyLinked = false;
    for (const auto& existing : st.drawing.fieldPhotos) {
      if (existing.pointId == req.pointId && !existing.contentHash.empty() && existing.contentHash == hash) {
        alreadyLinked = true;
        break;
      }
    }
    if (!alreadyLinked) {
      for (const auto& existing : staged) {
        if (existing.pointId == req.pointId && existing.contentHash == hash) {
          alreadyLinked = true;
          break;
        }
      }
    }
    if (alreadyLinked) {
      ++skippedDupes;
      continue;
    }

    std::string storedRel;
    if (!targetBase.empty()) {
      photo_fs::path copiedAbs;
      std::string err;
      if (!CopyPhotoIntoBaseFolder(Utf8ToPath(req.sourcePath), Utf8ToPath(targetBase), hash, &storedRel, &copiedAbs,
                                   &err)) {
        log.push_back("FIELDPHOTOS — " + Utf8ToPath(req.sourcePath).filename().u8string() + ": " + err);
        continue;
      }
      if (projUid != 0 && !copiedAbs.empty()) copiedForProject.push_back(PathToUtf8(copiedAbs));
    } else {
      // Unsaved standalone drawing: keep canonical source path until Save copies into `<savedDir>/Photos/`.
      std::error_code ec;
      const photo_fs::path abs = photo_fs::weakly_canonical(Utf8ToPath(req.sourcePath), ec);
      storedRel = PathToUtf8(ec ? Utf8ToPath(req.sourcePath) : abs);
    }

    gs_photos::FieldPhotoLink link;
    link.id = MakePhotoLinkId(req.pointId, hash, storedRel, st.drawing.fieldPhotos);
    link.pointId = req.pointId;
    link.relativePath = storedRel;
    link.fileName = Utf8ToPath(req.sourcePath).filename().u8string();
    link.contentHash = hash;
    link.capturedAtIso = req.exif.dateTimeOriginal;
    link.hasGps = req.exif.hasGps;
    link.latitudeDeg = req.exif.latitudeDeg;
    link.longitudeDeg = req.exif.longitudeDeg;
    link.hasAltitude = req.exif.hasAltitude;
    link.altitudeMeters = req.exif.altitudeMeters;
    link.exifOrientation = std::clamp(req.exif.orientation, 1, 8);
    link.matchSource = req.matchSource;
    link.matchDistance = req.matchDistance;
    link.caption = req.caption;
    staged.push_back(std::move(link));
  }

  if (staged.empty()) {
    if (skippedDupes > 0) {
      log.push_back("FIELDPHOTOS — all selected photos were already linked to those points.");
    }
    return 0;
  }

  PushUndoSnapshot(st, staged.size() == 1 ? "Attach field photo" : "Attach field photos");
  for (auto& link : staged) st.drawing.fieldPhotos.push_back(std::move(link));
  BumpCadGpuCache(st);

  if (projUid != 0) {
    for (const std::string& copied : copiedForProject) {
      TrackProjectFile(st, projUid, copied, log);
    }
  }

  log.push_back("FIELDPHOTOS — linked " + std::to_string(staged.size()) +
                (staged.size() == 1 ? " photo" : " photos") +
                (skippedDupes > 0 ? (" (" + std::to_string(skippedDupes) + " duplicate skipped).") : "."));
  return static_cast<int>(staged.size());
}

void MaterializePendingFieldPhotosForSave(AppCommandState& st, const std::string& savedDrawingPath,
                                          std::vector<std::string>* log) {
  if (st.drawing.fieldPhotos.empty() || savedDrawingPath.empty()) return;
  const std::string projFolder = ActiveProjectFolderUtf8(st);
  const photo_fs::path baseDir = !projFolder.empty() ? Utf8ToPath(projFolder) : Utf8ToPath(savedDrawingPath).parent_path();
  if (baseDir.empty()) return;

  for (gs_photos::FieldPhotoLink& link : st.drawing.fieldPhotos) {
    if (link.relativePath.empty()) continue;
    const std::string resolvedStr = ResolveFieldPhotoAbsolutePath(st, link);
    const photo_fs::path source = !resolvedStr.empty() ? Utf8ToPath(resolvedStr) : Utf8ToPath(link.relativePath);

    std::error_code ec;
    if (!photo_fs::is_regular_file(source, ec)) continue;
    if (link.contentHash.empty()) link.contentHash = ComputeFieldPhotoFileHash(PathToUtf8(source));

    std::string relOut;
    photo_fs::path copiedAbs;
    std::string err;
    if (CopyPhotoIntoBaseFolder(source, baseDir, link.contentHash, &relOut, &copiedAbs, &err)) {
      link.relativePath = std::move(relOut);
    } else if (log) {
      log->push_back("FIELDPHOTOS — could not copy " + link.fileName + " on save: " + err);
    }
  }
}

bool ReassignFieldPhoto(AppCommandState& st, const std::string& linkId, int newPointId,
                        std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) return false;
  if (newPointId <= 0 || SurveyPointIndexForId(st, newPointId) < 0) return false;
  for (gs_photos::FieldPhotoLink& link : st.drawing.fieldPhotos) {
    if (link.id != linkId) continue;
    if (link.pointId == newPointId) return true;
    PushUndoSnapshot(st, "Reassign field photo");
    link.pointId = newPointId;
    link.matchSource = gs_photos::PhotoMatchSource::Manual;
    link.matchDistance = 0.0;
    BumpCadGpuCache(st);
    log.push_back("FIELDPHOTOS — moved \"" + link.fileName + "\" to Pt " + std::to_string(newPointId) + ".");
    return true;
  }
  return false;
}

bool UpdateFieldPhotoCaption(AppCommandState& st, const std::string& linkId, const std::string& caption,
                             std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) return false;
  for (gs_photos::FieldPhotoLink& link : st.drawing.fieldPhotos) {
    if (link.id != linkId) continue;
    if (link.caption == caption) return true;
    PushUndoSnapshot(st, "Edit field photo caption");
    link.caption = caption;
    BumpCadGpuCache(st);
    log.push_back("FIELDPHOTOS — updated caption on \"" + link.fileName + "\".");
    return true;
  }
  return false;
}

bool RemoveFieldPhoto(AppCommandState& st, const std::string& linkId, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) return false;
  for (std::size_t i = 0; i < st.drawing.fieldPhotos.size(); ++i) {
    if (st.drawing.fieldPhotos[i].id != linkId) continue;
    const std::string name = st.drawing.fieldPhotos[i].fileName;
    const int ptId = st.drawing.fieldPhotos[i].pointId;
    PushUndoSnapshot(st, "Remove field photo link");
    st.drawing.fieldPhotos.erase(st.drawing.fieldPhotos.begin() + static_cast<std::ptrdiff_t>(i));
    BumpCadGpuCache(st);
    log.push_back("FIELDPHOTOS — removed \"" + name + "\" from Pt " + std::to_string(ptId) + ".");
    return true;
  }
  return false;
}

std::vector<gs_photos::FieldPhotoLink> FieldPhotosForPoint(const AppCommandState& st, int pointId) {
  std::vector<gs_photos::FieldPhotoLink> out;
  if (pointId <= 0) return out;
  for (const gs_photos::FieldPhotoLink& link : st.drawing.fieldPhotos) {
    if (link.pointId == pointId) out.push_back(link);
  }
  return out;
}

namespace stepengine {

void RegisterFieldPhotosCommands(CommandRegistry& reg) {
  auto openPhotos = [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
    st.showFieldPhotosDialog = true;
    log.push_back("FIELDPHOTOS — Field Photos dialog opened.");
  };
  reg.Add({"fieldphotos", "photos",
           "Attach and review field photos linked to survey points (filename or EXIF GPS match)",
           CadCommandKind::None, false, true, openPhotos});
  reg.Add({"pointphotos", "attachphotos",
           "Attach and review field photos linked to survey points (filename or EXIF GPS match)",
           CadCommandKind::None, false, true, openPhotos});
  auto openReplay = [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
    st.showFieldReplayDock = true;
    log.push_back("FIELDREPLAY — Field Day Replay timeline opened.");
  };
  reg.Add({"fieldreplay", "replay",
           "Play back the field day timeline: animate survey shots in capture order with crew trail and gap markers",
           CadCommandKind::None, false, true, openReplay});
  reg.Add({"dayreplay", "",
           "Play back the field day timeline: animate survey shots in capture order with crew trail and gap markers",
           CadCommandKind::None, false, true, openReplay});
}

}  // namespace stepengine
