#pragma once

#include "GoSurvey/PointCloud/Placement.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pointcloud_e57 {

/// Where a file says its scans stand. Each has a position and direction of its own on the site, in meters.
struct Setups {
  pointcloud::Placement first;  ///< of the first scan
  bool apart = false;           ///< another one stands elsewhere
  bool readable = false;
  std::uint64_t sourceVersion = 0;  ///< Cache source version, populated when reading a catalog.
};

struct SetupImage {
  std::int64_t index = 0;
  std::string guid;
  std::string name;
  bool panorama = false;
  std::optional<pointcloud::Placement> panoramaPlacement;  ///< Camera pose in the cache frame, when recorded.
};

struct Setup {
  std::int64_t number = 0;  ///< One-based scan number in the source file.
  std::string name;
  std::optional<pointcloud::Placement> placement;  ///< Recorded scanner pose in the cache frame.
  std::vector<SetupImage> images;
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

/// Reads only the headers. When requested, lists recorded scanner poses and associated embedded images.
[[nodiscard]] Setups ReadSetups(const std::string &pathUtf8, std::vector<Setup> *catalog = nullptr);

/// Reads a single embedded JPEG or PNG. An unavailable or oversized image gives an empty result.
[[nodiscard]] std::vector<std::uint8_t> ReadSetupImage(const std::string &pathUtf8, const SetupImage &image,
                                                      std::uint64_t sourceVersion);

}  // namespace pointcloud_e57
