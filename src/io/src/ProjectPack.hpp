#pragma once

// REQ-380 (issue #696 P7) — Pack Project / Open Packed Project: the project folder as one `.gspack`
// file (a standard ZIP, ADR-066) and back again.
//
// Pure like Project.hpp / ProjectFiles.hpp: <filesystem>, nlohmann::json and the vendored miniz only;
// every path is passed in and nothing here knows about a drawing or a window. Failures come back as a
// message for the caller to log (REQ-201); nothing throws.

#include "Project.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace gspack {

inline constexpr int kFormatVersion = 1;
inline constexpr const char* kExtension = ".gspack";
inline constexpr const char* kManifestName = "gspack.json";

/// REQ-380 clause 2: a further size warning appears at this many bytes (ASSUMPTION recorded in
/// TASK-696-p7: a common email attachment limit; the SPEC gives no number).
inline constexpr std::uintmax_t kEmailWarnBytes = 25ull * 1024 * 1024;

struct PackFile {
  std::filesystem::path abs;
  std::string           rel;  ///< project-relative, forward slashes
  std::uintmax_t        sizeBytes = 0;
  std::int64_t          mtimeTicks = 0;  ///< exact modified time (file_time_type ticks), restored on open
  bool                  pointCloud = false;
  bool                  turnover = false;  ///< a package Create Turnover made, which can be made again
};

struct PackPlan {
  std::vector<PackFile> files;
  std::uintmax_t        totalBytes = 0;       ///< before compression
  std::uintmax_t        pointCloudBytes = 0;  ///< the point clouds' share of totalBytes
  std::uintmax_t        turnoverBytes = 0;    ///< the past turnover packages' share of totalBytes
  bool Large() const { return totalBytes >= kEmailWarnBytes; }
};

struct PackOptions {
  bool         excludePointClouds = false;
  bool         excludeTurnovers = false;  ///< the packages only; the records of what was sent always go
  std::int64_t nowUnix = 0;
};

struct Manifest {
  int                      formatVersion = kFormatVersion;
  std::string              projectId;
  std::string              projectName;
  std::int64_t             packedUnix = 0;
  std::vector<std::string> excluded;  ///< project-relative files left out of the pack
};

/// One entry of a ZIP: a file on disk, or \p text when \p file is empty.
struct ZipSource {
  std::filesystem::path file;
  std::string           name;  ///< in the ZIP, forward slashes
  std::string           text;
  std::uintmax_t        sizeBytes = 0;  ///< the size \p file must still have
  bool                  dense = false;  ///< hardly compresses (a scan, a PDF), so little time is spent trying
};

/// Writes \p entries to \p out through a temporary file, so a failure leaves nothing. \p timeUnix dates the
/// entries; 0 leaves them undated. \p progress (may be empty) is told each entry's index before it is written.
/// On failure \p err is a sentence about "The <what>".
bool WriteZip(const std::vector<ZipSource>& entries, const std::string& what, std::int64_t timeUnix,
              const std::filesystem::path& out, const std::function<void(std::size_t)>& progress, std::string* err);

/// An entry as the ZIP itself describes it.
struct ZipEntryInfo {
  std::string    name;
  std::uintmax_t sizeBytes = 0;
  std::uint32_t  crc = 0;
};

/// The entries of the ZIP \p file, in order. False when it cannot be read.
bool ReadZipEntries(const std::filesystem::path& file, std::vector<ZipEntryInfo>* out);

/// Lists what a pack of \p p would hold: every file in the project folder except the lock file,
/// temporary files and earlier packs, and \p skip (the pack's own output when it lies in the project). Changes nothing.
bool PlanPack(const gsproj::Project& p, const std::filesystem::path& skip, PackPlan* out, std::string* err);

/// Writes \p out as a ZIP of the plan (point clouds and their caches left out when asked) plus the
/// `gspack.json` manifest. Written to a temporary file and renamed, so a failure leaves no half pack.
/// \p progress (may be empty) is told each file's project-relative path before it is written.
bool WritePack(const gsproj::Project& p, const PackPlan& plan, const PackOptions& opt,
               const std::filesystem::path& out, std::string* err,
               const std::function<void(const std::string&)>& progress = {});

/// What a pack holds, read without extracting it.
struct PackInfo {
  Manifest       manifest;
  std::size_t    fileCount = 0;   ///< without the manifest
  std::uintmax_t totalBytes = 0;  ///< once unpacked
};

/// Checks \p pack the way ExtractPack does before it writes anything. False with \p err when it would be refused.
bool ReadPackInfo(const std::filesystem::path& pack, PackInfo* out, std::string* err);

/// Why the project cannot be unpacked into a folder \p name in \p parentDir, for the user; empty when it can.
/// Reads the disk.
std::string UnpackProblem(const std::filesystem::path& parentDir, const std::string& name);

/// Checks every entry of \p pack, then extracts it into \p destDir (empty or not yet existing) and
/// points the opened project's left-out point clouds at "unavailable". On any problem nothing is left
/// behind (REQ-380 clause 4). \p gsprojOut receives the extracted marker file. \p progress (may be empty)
/// is told each file's path before it is extracted.
bool ExtractPack(const std::filesystem::path& pack, const std::filesystem::path& destDir,
                 std::filesystem::path* gsprojOut, Manifest* manifestOut, std::string* err,
                 const std::function<void(const std::string&)>& progress = {});

}  // namespace gspack
