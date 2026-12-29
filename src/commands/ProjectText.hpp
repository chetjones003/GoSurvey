#pragma once
// Small wordings the project flows share (#1931).

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

namespace projtext {

/// "1,284 points".
inline std::string Counted(std::size_t n, const char* one, const char* many) {
  std::string digits = std::to_string(n);
  for (std::size_t at = digits.size(); at > 3;) digits.insert(at -= 3, ",");
  return digits + ' ' + (n == 1 ? one : many);
}

inline std::string FileName(const std::string& path) { return std::filesystem::u8path(path).filename().u8string(); }

/// "1.8 MB".
inline std::string FileSize(std::uintmax_t bytes) {
  const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  char buf[48];
  if (mb >= 1024.0) std::snprintf(buf, sizeof(buf), "%.1f GB", mb / 1024.0);
  else if (mb >= 0.1) std::snprintf(buf, sizeof(buf), "%.1f MB", mb);
  else std::snprintf(buf, sizeof(buf), "%.0f KB", std::max(1.0, mb * 1024.0));
  return buf;
}

}  // namespace projtext
