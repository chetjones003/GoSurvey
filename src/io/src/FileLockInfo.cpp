#include "FileLockInfo.hpp"

#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_set>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <restartmanager.h>
#endif

namespace gosurvey::io {
namespace {

std::string TrimWhitespace(std::string_view text) {
  std::size_t start = 0;
  while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
  std::size_t end = text.size();
  while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
  return std::string(text.substr(start, end - start));
}

std::string ExtractXmlTagValue(std::string_view xml, std::string_view tagName) {
  const std::string openTag = "<" + std::string(tagName) + ">";
  const std::string closeTag = "</" + std::string(tagName) + ">";
  const std::size_t openPos = xml.find(openTag);
  if (openPos == std::string_view::npos) return {};
  const std::size_t valueStart = openPos + openTag.size();
  const std::size_t closePos = xml.find(closeTag, valueStart);
  if (closePos == std::string_view::npos) return {};
  return TrimWhitespace(xml.substr(valueStart, closePos - valueStart));
}

std::string DisplayFileName(const std::filesystem::path& path) {
  const std::string fileName = path.filename().u8string();
  return fileName.empty() ? path.u8string() : fileName;
}

std::string FriendlyAppNameForExe(std::string_view exeName) {
  const std::string lower = StringUtil::toLowerAsciiCopy(std::string(exeName));
  if (lower == "acad.exe") return "AutoCAD / Civil 3D";
  if (lower == "accoreconsole.exe") return "AutoCAD Core Console";
  if (lower == "dwgviewr.exe") return "Autodesk DWG TrueView";
  if (lower == "gosurvey.exe") return "GoSurvey";
  return {};
}

std::string FormatHolderLabel(const FileLockHolder& holder) {
  std::string name = TrimWhitespace(holder.appName);
  const std::string exe = TrimWhitespace(holder.exeName);
  if (name.empty() && !exe.empty()) name = FriendlyAppNameForExe(exe);

  std::string out;
  if (!name.empty()) {
    out = name;
    if (!exe.empty()) {
      const std::string lowerName = StringUtil::toLowerAsciiCopy(name);
      const std::string lowerExe = StringUtil::toLowerAsciiCopy(exe);
      if (lowerName.find(lowerExe) == std::string::npos)
        out += " (" + exe + ")";
    }
  } else if (!exe.empty()) {
    out = exe;
  } else {
    out = "another process";
  }
  if (holder.pid != 0)
    out += " [PID " + std::to_string(holder.pid) + "]";
  return out;
}

std::string JoinHolderLabels(const std::vector<FileLockHolder>& holders) {
  std::string joined;
  for (std::size_t i = 0; i < holders.size(); ++i) {
    if (i > 0) joined += (i + 1 == holders.size()) ? " and " : ", ";
    joined += FormatHolderLabel(holders[i]);
  }
  return joined;
}

#ifdef _WIN32
std::string WideToUtf8(const wchar_t* text) {
  if (text == nullptr || text[0] == L'\0') return {};
  const int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (needed <= 1) return {};
  std::string out(static_cast<std::size_t>(needed - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), needed, nullptr, nullptr);
  return out;
}

std::string QueryProcessExeName(DWORD pid) {
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (process == nullptr) return {};
  std::wstring buffer(1024, L'\0');
  DWORD length = static_cast<DWORD>(buffer.size());
  while (!QueryFullProcessImageNameW(process, 0, buffer.data(), &length)) {
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || buffer.size() >= 32768) {
      length = 0;
      break;
    }
    buffer.resize(buffer.size() * 2);
    length = static_cast<DWORD>(buffer.size());
  }
  CloseHandle(process);
  if (length == 0) return {};
  const std::filesystem::path imagePath(buffer.data(), buffer.data() + length);
  return imagePath.filename().u8string();
}
#endif

}  // namespace

std::optional<AutoCadLockFileInfo> ParseAutoCadDwl2(std::string_view content) {
  AutoCadLockFileInfo info;
  info.userName = ExtractXmlTagValue(content, "username");
  info.machineName = ExtractXmlTagValue(content, "machinename");
  if (info.userName.empty() && info.machineName.empty()) return std::nullopt;
  return info;
}

std::optional<AutoCadLockFileInfo> ParseAutoCadDwl(std::string_view content) {
  std::vector<std::string> lines;
  std::size_t pos = 0;
  while (pos < content.size() && lines.size() < 2) {
    std::size_t nl = content.find('\n', pos);
    const std::string_view slice =
        nl == std::string_view::npos ? content.substr(pos) : content.substr(pos, nl - pos);
    std::string trimmed = TrimWhitespace(slice);
    if (!trimmed.empty()) lines.push_back(std::move(trimmed));
    if (nl == std::string_view::npos) break;
    pos = nl + 1;
  }
  if (lines.empty()) return std::nullopt;
  AutoCadLockFileInfo info;
  info.userName = lines[0];
  if (lines.size() >= 2) info.machineName = lines[1];
  return info;
}

std::optional<AutoCadLockFileInfo> ReadAutoCadSidecarLock(const std::filesystem::path& drawingPath) {
  if (drawingPath.empty()) return std::nullopt;
  auto readText = [](const std::filesystem::path& p, std::string& out) -> bool {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec)) return false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return !out.empty();
  };

  std::filesystem::path dwl2 = drawingPath;
  dwl2.replace_extension(".dwl2");
  std::string content;
  if (readText(dwl2, content)) {
    if (auto parsed = ParseAutoCadDwl2(content)) return parsed;
  }

  std::filesystem::path dwl = drawingPath;
  dwl.replace_extension(".dwl");
  content.clear();
  if (readText(dwl, content)) {
    if (auto parsed = ParseAutoCadDwl(content)) return parsed;
  }
  return std::nullopt;
}

std::vector<FileLockHolder> FindFileLockHolders(const std::filesystem::path& path) {
  std::vector<FileLockHolder> holders;
#ifdef _WIN32
  if (path.empty()) return holders;
  std::error_code ec;
  const std::filesystem::path absPath = std::filesystem::absolute(path, ec);
  const std::wstring widePath = (ec ? path : absPath).wstring();
  if (widePath.empty()) return holders;

  HMODULE rmModule = LoadLibraryW(L"rstrtmgr.dll");
  if (rmModule == nullptr) return holders;

  using RmStartSessionFn = DWORD(WINAPI*)(DWORD*, DWORD, WCHAR[]);
  using RmRegisterResourcesFn =
      DWORD(WINAPI*)(DWORD, UINT, LPCWSTR[], UINT, RM_UNIQUE_PROCESS[], UINT, LPCWSTR[]);
  using RmGetListFn = DWORD(WINAPI*)(DWORD, UINT*, UINT*, RM_PROCESS_INFO[], LPDWORD);
  using RmEndSessionFn = DWORD(WINAPI*)(DWORD);

  const auto startSession = reinterpret_cast<RmStartSessionFn>(GetProcAddress(rmModule, "RmStartSession"));
  const auto registerResources =
      reinterpret_cast<RmRegisterResourcesFn>(GetProcAddress(rmModule, "RmRegisterResources"));
  const auto getList = reinterpret_cast<RmGetListFn>(GetProcAddress(rmModule, "RmGetList"));
  const auto endSession = reinterpret_cast<RmEndSessionFn>(GetProcAddress(rmModule, "RmEndSession"));

  if (startSession && registerResources && getList && endSession) {
    DWORD sessionHandle = 0;
    WCHAR sessionKey[CCH_RM_SESSION_KEY + 1] = {};
    if (startSession(&sessionHandle, 0, sessionKey) == ERROR_SUCCESS) {
      LPCWSTR files[] = {widePath.c_str()};
      if (registerResources(sessionHandle, 1, files, 0, nullptr, 0, nullptr) == ERROR_SUCCESS) {
        UINT needed = 0;
        UINT count = 16;
        DWORD rebootReasons = RmRebootReasonNone;
        std::vector<RM_PROCESS_INFO> infos(count);
        DWORD status = ERROR_MORE_DATA;
        for (int attempt = 0; attempt < 4 && status == ERROR_MORE_DATA; ++attempt) {
          infos.resize(count);
          status = getList(sessionHandle, &needed, &count, infos.data(), &rebootReasons);
          if (status == ERROR_MORE_DATA) count = needed + 4;
        }
        if (status == ERROR_SUCCESS) {
          std::unordered_set<std::uint32_t> seenPids;
          for (UINT i = 0; i < count; ++i) {
            const DWORD pid = infos[i].Process.dwProcessId;
            if (pid != 0 && !seenPids.insert(static_cast<std::uint32_t>(pid)).second) continue;
            FileLockHolder holder;
            holder.pid = static_cast<std::uint32_t>(pid);
            holder.appName = WideToUtf8(infos[i].strAppName);
            holder.exeName = QueryProcessExeName(pid);
            holders.push_back(std::move(holder));
          }
        }
      }
      endSession(sessionHandle);
    }
  }

  FreeLibrary(rmModule);
#else
  (void)path;
#endif
  return holders;
}

std::string FormatFileWriteFailureMessage(const std::filesystem::path& path, unsigned long osErrorCode) {
  const std::string name = DisplayFileName(path);
#ifdef _WIN32
  DWORD err = static_cast<DWORD>(osErrorCode);
  const DWORD attrs = GetFileAttributesW(path.c_str());
  const bool exists = attrs != INVALID_FILE_ATTRIBUTES;
  const bool isDir = exists && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
  const bool isReadOnly = exists && !isDir && (attrs & FILE_ATTRIBUTE_READONLY) != 0;

  if (isDir)
    return "Cannot save \"" + name + "\": the destination is a folder, not a file.";

  if (err == 0 && exists) {
    HANDLE probe = CreateFileW(path.c_str(), GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (probe != INVALID_HANDLE_VALUE) {
      CloseHandle(probe);
    } else {
      err = GetLastError();
    }
  }

  const bool isLockError = err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION;
  const std::vector<FileLockHolder> holders = exists ? FindFileLockHolders(path) : std::vector<FileLockHolder>{};

  if (!holders.empty()) {
    const std::string who = JoinHolderLabels(holders);
    return "Cannot save \"" + name + "\" because it is currently open in " + who +
           ". Close the drawing there and try again, or use Save As to save to a different file.";
  }

  if (isLockError || err == ERROR_ACCESS_DENIED) {
    if (const auto dwl = ReadAutoCadSidecarLock(path)) {
      std::string owner = dwl->userName;
      if (!dwl->machineName.empty()) {
        if (!owner.empty()) owner += " on ";
        owner += dwl->machineName;
      }
      return "Cannot save \"" + name + "\" because it is locked by AutoCAD / Civil 3D" +
             (owner.empty() ? "" : " (" + owner + ")") +
             ". Close the drawing in AutoCAD / Civil 3D and try again, or use Save As to save to a different file.";
    }
  }

  if (isLockError) {
    return "Cannot save \"" + name +
           "\" because another program currently holds a lock on the file. Close it in the other program and try "
           "again, or use Save As to save to a different file.";
  }

  if (isReadOnly) {
    return "Cannot save \"" + name +
           "\" because the file is marked read-only. Clear the read-only attribute or use Save As to save to a "
           "different file.";
  }

  if (err == ERROR_ACCESS_DENIED) {
    return "Cannot save \"" + name +
           "\": access was denied. Check file and folder permissions, or use Save As to save to a different location.";
  }

  if (err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL) {
    return "Cannot save \"" + name + "\": there is not enough free space on the drive.";
  }
#else
  (void)osErrorCode;
#endif
  return "Could not save \"" + name + "\" (" + path.u8string() + ").";
}

std::string CheckFileWritableForSave(const std::filesystem::path& path) {
  if (path.empty()) return {};
#ifdef _WIN32
  const DWORD attrs = GetFileAttributesW(path.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) return {};
  if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
    return "Cannot save \"" + DisplayFileName(path) + "\": the destination is a folder, not a file.";

  // Probe write access non-destructively (OPEN_EXISTING never truncates or updates mtime).
  // Requesting GENERIC_WRITE with full share flags succeeds if a background reader allows writers,
  // and fails with ERROR_SHARING_VIOLATION if AutoCAD or another editor holds a write-exclusive lock.
  HANDLE probe = CreateFileW(path.c_str(), GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (probe != INVALID_HANDLE_VALUE) {
    CloseHandle(probe);
    return {};
  }
  const DWORD err = GetLastError();
  if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return {};
  if ((attrs & FILE_ATTRIBUTE_READONLY) == 0 &&
      (err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED)) {
    // If a reader denies write but explicitly allows delete, MoveFileExW replacement can still succeed.
    HANDLE deleteProbe = CreateFileW(path.c_str(), DELETE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (deleteProbe != INVALID_HANDLE_VALUE) {
      CloseHandle(deleteProbe);
      return {};
    }
  }
  return FormatFileWriteFailureMessage(path, err);
#else
  (void)path;
  return {};
#endif
}

}  // namespace gosurvey::io
