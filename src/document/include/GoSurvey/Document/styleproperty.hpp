#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <string>

// Additional drawing-owned style settings. Unknown keys survive IO; malformed numeric values
// use the caller's existing setting rather than becoming zero through an unchecked conversion.
inline std::string StyleProperty(const std::map<std::string, std::string>& properties,
                                 const std::string& key, const std::string& fallback = {}) {
  const auto it = properties.find(key);
  return it == properties.end() ? fallback : it->second;
}

inline double StyleNumber(const std::map<std::string, std::string>& properties,
                          const std::string& key, double fallback) {
  const auto it = properties.find(key);
  if (it == properties.end() || it->second.empty()) return fallback;
  char* end = nullptr;
  const double value = std::strtod(it->second.c_str(), &end);
  return end != it->second.c_str() && *end == '\0' && std::isfinite(value) ? value : fallback;
}

/// The decimals a precision like "0.000" shows.
inline int StylePrecision(const std::string& text) {
  const auto point = text.find('.');
  if (point == std::string::npos) return 0;
  int count = 0;
  for (std::size_t i = point + 1; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) ++count;
  return std::clamp(count, 0, 8);
}

/// DIMADEC for an angular precision like "0.00" or "0d00'00.0\"".
inline int StyleAngularPrecisionValue(const std::string& text) {
  return text.find('"') != std::string::npos ? 4 + StylePrecision(text) :
      text.find('\'') != std::string::npos ? 2 : StylePrecision(text);
}

inline bool StyleFlag(const std::map<std::string, std::string>& properties,
                      const std::string& key, bool fallback = false) {
  return StyleNumber(properties, key, fallback ? 1 : 0) != 0;
}
