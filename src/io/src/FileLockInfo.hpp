#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gosurvey::io {

struct FileLockHolder {
  std::uint32_t pid = 0;
  std::string appName;
  std::string exeName;
};

struct AutoCadLockFileInfo {
  std::string userName;
  std::string machineName;
};

/// Parses AutoCAD / Civil 3D's XML `.dwl2` sidecar lock file for username and machine name.
[[nodiscard]] std::optional<AutoCadLockFileInfo> ParseAutoCadDwl2(std::string_view content);

/// Parses AutoCAD / Civil 3D's plain-text `.dwl` sidecar lock file for username and machine name.
[[nodiscard]] std::optional<AutoCadLockFileInfo> ParseAutoCadDwl(std::string_view content);

/// Reads `<stem>.dwl2` or `<stem>.dwl` beside \p drawingPath when present.
[[nodiscard]] std::optional<AutoCadLockFileInfo> ReadAutoCadSidecarLock(const std::filesystem::path& drawingPath);

/// Queries the OS (Windows Restart Manager) for processes currently holding an open handle on \p path.
[[nodiscard]] std::vector<FileLockHolder> FindFileLockHolders(const std::filesystem::path& path);

/// Formats a user-facing save error explaining why \p path could not be written/replaced,
/// naming the locking program(s) (and AutoCAD `.dwl`/`.dwl2` owner when available).
/// \p osErrorCode is a Win32 error code on Windows (0 to probe via OS) or errno on other platforms.
[[nodiscard]] std::string FormatFileWriteFailureMessage(const std::filesystem::path& path,
                                                        unsigned long osErrorCode = 0);

/// Non-destructively checks whether an existing file at \p path can be overwritten.
/// Returns an empty string when \p path does not exist or is writable; otherwise returns a
/// clear diagnostic naming the cause (e.g., locked by AutoCAD, read-only, access denied).
[[nodiscard]] std::string CheckFileWritableForSave(const std::filesystem::path& path);

}  // namespace gosurvey::io
