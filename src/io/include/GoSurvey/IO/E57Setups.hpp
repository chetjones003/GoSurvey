#pragma once

#include "GoSurvey/PointCloud/Placement.hpp"

#include <string>

namespace pointcloud_e57 {

/// Where a file says its scans stand. Each has a position and direction of its own on the site, in meters.
struct Setups {
  pointcloud::Placement first;  ///< of the first scan
  bool apart = false;           ///< another one stands elsewhere
};

/// Reads only the headers. A file that cannot be read gives what a file without positions does.
[[nodiscard]] Setups ReadSetups(const std::string &pathUtf8);

}  // namespace pointcloud_e57
