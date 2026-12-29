#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <functional>
#include <vector>

namespace pointcloud {

/// Appends x,y,z of every scan point within \p radius of \p centre to \p xyz. False stops whatever is being found. What
/// finds shapes in a scan reads it only through this, and knows nothing of caches or drawings.
using PointsNear = std::function<bool(const ray3d::Vec3& centre, double radius, std::vector<double>* xyz)>;

}  // namespace pointcloud
