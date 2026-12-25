#pragma once

// REQ-381 (issue #696 P8), #1931 — turnovers: what was handed over, when, and to whom.
//
// A turnover is a package (one ZIP in the project's Turnovers folder) and its record, a small
// `.gsturnover` file beside it. The record names what the package holds, and the project files it was made
// from, each with its size and CRC-32, so later the delivered version can be told from the current one.
// Records written before #1931 have no package.
//
// Pure like Project.hpp / ProjectFiles.hpp: <filesystem>, nlohmann::json and miniz only; every path and the
// clock are passed in and nothing here knows about a window or a drawing. Failures come back as a message
// (REQ-201); nothing throws.

#include "io/src/Project.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace projturn {

inline constexpr int kFormatVersion = 1;
inline constexpr const char* kExtension = ".gsturnover";

struct Entry {
  std::string    path;  ///< the tracked item's path as the project stores it
  std::string    kind;  ///< "in-project" / "local-link" / a future kind
  std::uintmax_t sizeBytes = 0;
  std::string    crcHex;   ///< 8 lower-case hex digits; empty when the file could not be read
  bool           missing = false;  ///< not on disk when the turnover was made (a Health problem the user accepted)
};

/// One file in the package.
struct Content {
  std::string              name;  ///< in the ZIP, forward slashes
  std::string              kind;  ///< "sheets" / "drawing" / "points" / "file" / "contents"
  std::string              from;  ///< the tracked path it was made from; empty for a file from elsewhere
  std::vector<std::string> sheets;  ///< the layouts plotted ("sheets")
  int                      pointLayout = 0;  ///< the column order ("points"), as SurveyCsvLayoutFromUiIndex counts
  std::uintmax_t           sizeBytes = 0;
  std::string              crcHex;
};

struct Record {
  int                formatVersion = kFormatVersion;
  std::string        projectId;
  std::string        projectName;
  std::string        recipient;
  std::int64_t       createdUnix = 0;
  std::string        date;  ///< YYYY-MM-DD (UTC), derived from createdUnix
  std::vector<Entry> items;  ///< the project files it was made from
  std::string        package;  ///< project-relative path of the ZIP; empty in a record without one
  std::string        preset;   ///< which kind of package the user picked, for the next one to this recipient
  std::vector<Content> contents;
  std::string        file;  ///< project-relative path of the record (set by Create / List)
};

/// The tracked items a turnover may include: every tracked item except the turnover records themselves.
std::vector<std::string> Candidates(const gsproj::Project& p);

/// YYYY-MM-DD (UTC) of a Unix time.
std::string DateText(std::int64_t unix);

/// The project's Turnovers folder, project-relative.
std::string FolderName(const gsproj::Project& p);

/// Why no file can be called \p name, for the user; empty when one can.
std::string FileNameProblem(const std::string& name);

/// Why the package cannot be called \p name (without ".zip"), for the user; empty when it can. Reads the disk.
std::string PackageNameProblem(const gsproj::Project& p, const std::string& name);

/// \p path (a tracked item, or the shared point database) as it is on disk now. Taken before a sheet is
/// plotted from it, so a change made meanwhile shows up as one.
Entry Fingerprint(const gsproj::Project& p, const std::string& path, const std::string& kind);

/// One file for the package.
struct DeliveryFile {
  std::filesystem::path file;  ///< what goes in: the project's own file, or one made from it
  Content               content;  ///< name, kind, from and sheets; Deliver fills in the rest
  Entry                 source;  ///< the project file behind it; path empty for a file from elsewhere
  std::vector<Entry>    shows;  ///< other project files its sheets draw: shared points, a referenced surface's drawing
};

struct Delivery {
  std::string               recipient;
  std::string               preset;
  std::string               packageName;  ///< without ".zip"
  std::int64_t              nowUnix = 0;
  std::vector<DeliveryFile> files;
};

/// Writes the package and its record into the Turnovers folder, tracks the record and saves the .gsproj. All
/// or nothing: on failure \p err says why and everything written is removed. Refused when the recipient is
/// blank, there is nothing to hand over, the name is taken, a source is not a file of this project, or a
/// project file that goes in as it is changed after it was fingerprinted. Sizes and checksums in the record
/// are read back from the finished package.
bool Deliver(gsproj::Project* p, const Delivery& delivery, const std::function<void(std::size_t)>& progress,
             Record* out, std::string* err);

/// Reads one record file. False (with \p err) when it is unreadable, not a record, or newer than this version.
bool Read(const std::filesystem::path& file, Record* out, std::string* err);

/// The records in the project's Turnovers folder, newest first. A damaged one is skipped and named in
/// \p problems ("<file>: why") for the caller to log.
std::vector<Record> List(const gsproj::Project& p, std::vector<std::string>* problems);

/// What happened to the delivered files since \p Record was made (#1931).
struct Changes {
  std::vector<std::string> changed;  ///< on disk now with other contents than were handed over
  std::vector<std::string> missing;  ///< handed over, but not readable now
  bool                     cancelled = false;  ///< stopped early through the cancel flag; the lists are incomplete
  bool Current() const { return !cancelled && changed.empty() && missing.empty(); }
};

/// Checksums already computed, by file; an empty one could not be read.
using Checksums = std::map<std::filesystem::path, std::string>;

/// Compares every item of \p r with the file on disk, by size first and then by CRC-32. An item that was
/// already missing when the turnover was made is skipped: nothing was delivered to compare with. Reads whole
/// files, so callers run it off the UI thread; \p cancel (may be null) stops it early. Pass the same
/// \p checksums (may be null) for several records so a file they share is read once.
Changes CompareWithDisk(const gsproj::Project& p, const Record& r, const std::atomic<bool>* cancel,
                        Checksums* checksums = nullptr);

/// Where the delivered item \p e is now; empty when there is nowhere to look. A record is a file anyone can
/// edit, so it never decides what gets read: an in-project path must stay in the project folder, and a linked
/// path must be one the project itself still links. A link since copied into the project is found by name.
std::filesystem::path DeliveredFile(const gsproj::Project& p, const Entry& e);

/// Changes whenever \ref CompareWithDisk could give another answer: what the records say, where each delivered
/// file is now, and its size and time. Reads no file contents.
std::string ComparisonKey(const gsproj::Project& p, const std::vector<Record>& records);

/// True when the tracked item \p path is a turnover record (it sits in the project's Turnovers folder).
bool IsRecordPath(const gsproj::Project& p, const std::string& path);

}  // namespace projturn
