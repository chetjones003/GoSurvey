#pragma once

#include "GoSurvey/PointCloud/Placement.hpp"

#include <string>
#include <string_view>

namespace pointcloud_e57 {

/// Where a file says its scans stand. Each has a position and direction of its own on the site, in meters.
struct Setups {
  pointcloud::Placement first;  ///< of the first scan
  bool apart = false;           ///< another one stands elsewhere
};

/// Added to the name of a file for its cache when \ref Setups::apart, instead of `.gscloud`. The cache of that name has the setups
/// on top of each other where an earlier version wrote it, and drawings still use it with work drawn on it (ADR 0032). This
/// one begins and ends like it, so it goes wherever that goes with the scan.
inline constexpr char kPlacedCacheSuffix[] = ".gscloud.setups.gscloud";

/// Whether \p cachePath is such a cache.
[[nodiscard]] inline bool IsPlacedCache(const std::string &cachePath) {
  const std::string_view suffix = kPlacedCacheSuffix;
  return cachePath.size() >= suffix.size() && cachePath.compare(cachePath.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/// Reads only the headers. A file that cannot be read gives what a file without positions does.
[[nodiscard]] Setups ReadSetups(const std::string &pathUtf8);

}  // namespace pointcloud_e57
