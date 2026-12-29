#pragma once

#include <GoSurvey/Survey/SurveyPointRecords.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace GoSurvey::Survey {

/// How a field photo was associated with a survey point (issue #1868).
enum class PhotoMatchSource : std::uint8_t {
  Manual = 0,
  Filename = 1,
  ExifGps = 2,
};

/// One field photo linked to a survey point and persisted with the drawing (issue #1868).
struct FieldPhotoLink {
  std::string id;                ///< Stable unique link ID.
  int pointId = 0;               ///< Linked SurveyPoint::id.
  std::string relativePath;      ///< Path relative to project/drawing folder (e.g. "Photos/214.jpg"), or absolute before first save.
  std::string fileName;          ///< Display filename (e.g. "214.jpg").
  std::string contentHash;       ///< Content fingerprint (FNV-1a 64 + byte length hex) for deduplication on copy.
  std::string capturedAtIso;     ///< EXIF capture timestamp ("YYYY-MM-DD HH:MM:SS"), empty if absent.
  bool hasGps = false;
  double latitudeDeg = 0.0;      ///< WGS84 signed latitude (+N / -S).
  double longitudeDeg = 0.0;     ///< WGS84 signed longitude (+E / -W).
  bool hasAltitude = false;
  double altitudeMeters = 0.0;
  int exifOrientation = 1;       ///< EXIF orientation 1..8.
  PhotoMatchSource matchSource = PhotoMatchSource::Manual;
  double matchDistance = 0.0;    ///< Plan distance in drawing units when matched via EXIF GPS.
  std::string caption;           ///< Optional user note.

  [[nodiscard]] bool operator==(const FieldPhotoLink& o) const {
    return id == o.id && pointId == o.pointId && relativePath == o.relativePath && fileName == o.fileName &&
           contentHash == o.contentHash && capturedAtIso == o.capturedAtIso && hasGps == o.hasGps &&
           latitudeDeg == o.latitudeDeg && longitudeDeg == o.longitudeDeg && hasAltitude == o.hasAltitude &&
           altitudeMeters == o.altitudeMeters && exifOrientation == o.exifOrientation &&
           matchSource == o.matchSource && matchDistance == o.matchDistance && caption == o.caption;
  }
  [[nodiscard]] bool operator!=(const FieldPhotoLink& o) const { return !(*this == o); }
};

/// Parsed EXIF metadata extracted from a JPEG/PNG/TIFF photo buffer.
struct ExifMetadata {
  bool hasExif = false;
  bool hasGps = false;
  double latitudeDeg = 0.0;
  double longitudeDeg = 0.0;
  bool hasAltitude = false;
  double altitudeMeters = 0.0;
  std::string dateTimeOriginal;  ///< Normalized "YYYY-MM-DD HH:MM:SS" when present.
  std::string cameraModel;
  int orientation = 1;
};

/// Parses EXIF GPS, capture timestamp, camera model, and orientation from JPEG, PNG (eXIf), or raw TIFF bytes.
/// Safe on truncated or malformed inputs; never throws.
[[nodiscard]] ExifMetadata ParseExifFromBytes(const std::uint8_t* data, std::size_t size);

/// Extracts a survey point number from a photo filename (e.g. "214.jpg", "PT214_2.jpg", "P-214.jpg", "214_MH.jpg").
/// Avoids false positives on standard camera sequence names (IMG_0001.jpg, DSC_0012.jpg, PXL_20261228_143022.jpg).
/// Returns std::nullopt if no known point ID matched; optional \p outUnmatchedHint receives a parsed ID not in \p knownPointIds.
[[nodiscard]] std::optional<int> ExtractPointIdFromPhotoFilename(
    std::string_view fileName, const std::unordered_set<int>& knownPointIds, int* outUnmatchedHint = nullptr);

/// True when \p fileName has a supported field photo extension (.jpg, .jpeg, .png, .webp, .bmp, .tif, .tiff).
[[nodiscard]] bool IsSupportedPhotoExtension(std::string_view fileName);

/// One candidate photo inspected during folder/file matching.
struct PhotoCandidateInput {
  std::string sourcePath;
  std::string fileName;
  ExifMetadata exif;
};

/// Options controlling filename + EXIF GPS photo matching.
struct PhotoMatchOptions {
  std::string coordinateSystemCode;  ///< Active drawing coordinate system code (empty = no CRS set).
  double worldOriginX = 0.0;         ///< DrawingContent::worldDocumentOriginX.
  double worldOriginY = 0.0;         ///< DrawingContent::worldDocumentOriginY.
  double maxGpsDistance = 25.0;      ///< Maximum 2D distance (drawing units) for EXIF GPS match (default 25 ft / 8 m).
  double ambiguityRatio = 1.35;      ///< Flag ambiguous when 2nd-closest is within 1.35x of closest.
  double ambiguityMinDelta = 3.0;    ///< Or when 2nd-closest is within this many drawing units of closest.
  /// Optional SurveyPoint::id -> ISO timestamp ("YYYY-MM-DD HH:MM:SS" or "YYYY-MM-DDTHH:MM:SS") for breaking
  /// spatial EXIF GPS ties when multiple shots lie near the same location.
  std::unordered_map<int, std::string> pointTimestampsIso;
  double maxTimestampTieBreakSec = 1800.0;  ///< Max time delta (seconds) allowed for timestamp tie-breaking.
  /// Optional custom WGS84 (lonDeg, latDeg) -> drawing local (X, Y) projector (e.g. DrawingWgs84Frame).
  /// When set, overrides the built-in Wgs84GridConverter so ground scale/units/origin transforms match exactly.
  std::function<bool(double lonDeg, double latDeg, double* outLocalX, double* outLocalY)> wgs84ToLocal;
};

enum class PhotoMatchStatus : std::uint8_t {
  Matched = 0,
  Ambiguous = 1,
  Unmatched = 2,
};

struct PhotoMatchCandidate {
  int pointId = 0;
  double distance = 0.0;
};

struct PhotoMatchEntry {
  PhotoCandidateInput input;
  PhotoMatchStatus status = PhotoMatchStatus::Unmatched;
  PhotoMatchSource source = PhotoMatchSource::Manual;
  int matchedPointId = 0;  ///< Best matched point ID (for Matched or Ambiguous); 0 when Unmatched.
  double matchedDistance = 0.0;
  std::vector<PhotoMatchCandidate> candidates;  ///< Nearest points sorted by distance (up to 5).
  std::string reason;
};

struct PhotoMatchReport {
  bool crsAvailable = false;
  bool skippedGpsForMissingCrs = false;
  std::string crsError;
  int matchedCount = 0;
  int ambiguousCount = 0;
  int unmatchedCount = 0;
  std::vector<PhotoMatchEntry> entries;
};

/// Matches candidate field photos against \p points: filename match first, then EXIF GPS proximity via drawing CRS.
/// When no CRS is set, EXIF GPS matching is skipped and reported via \c skippedGpsForMissingCrs.
[[nodiscard]] PhotoMatchReport MatchFieldPhotos(const std::vector<PhotoCandidateInput>& inputs,
                                                const std::vector<SurveyPoint>& points,
                                                const PhotoMatchOptions& opts);

/// Computes a deterministic hex fingerprint (FNV-1a 64-bit + byte count) over raw bytes for deduplicating copied photos.
[[nodiscard]] std::string ComputePhotoContentHash(const std::uint8_t* data, std::size_t size);

}  // namespace GoSurvey::Survey
