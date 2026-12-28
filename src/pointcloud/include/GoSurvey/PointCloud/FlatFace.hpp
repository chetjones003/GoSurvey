#pragma once

#include "GoSurvey/PointCloud/PointsNear.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <optional>
#include <utility>
#include <vector>

/// Flat faces in a scan, their outlines, and the lines where they meet (issue #1953).
namespace pointcloud {

struct FaceSettings {
  double farthest = 150.0;  ///< from the click, in the units of the points
};

struct FlatFace {
  bool ok = false;
  ray3d::Vec3 at, normal;
  std::vector<ray3d::Vec3> outline;  ///< its corners in order, on the plane; closed
  int holes = 0;                     ///< openings in it, which are not outlined
  bool cutOff = false;               ///< it goes on beyond `FaceSettings::farthest`
  double spacing = 0.0;              ///< of its points, about; the outline is no finer
  std::vector<double> points;        ///< x,y,z of scan points on it, thinned evenly
};

/// The face with \p at on it, as far as it goes on without a break.
[[nodiscard]] FlatFace FindFlatFace(const ray3d::Vec3& at, const FaceSettings& settings, const PointsNear& pointsNear);

/// \p face made level, plumb or 45 degrees when it is within \p toleranceDegrees of that, and its sides that nearly are at
/// 45 or 90 degrees to each other made so. None when its corners cannot be found again.
[[nodiscard]] std::optional<FlatFace> SquareFace(const FlatFace& face, double toleranceDegrees);

/// The line along which two faces meet: where the outlines of both come within \p reach of it. None when they do not.
[[nodiscard]] std::optional<std::pair<ray3d::Vec3, ray3d::Vec3>> WhereFacesMeet(const FlatFace& a, const FlatFace& b,
                                                                                double reach);

[[nodiscard]] double AreaOf(const FlatFace& face);

}  // namespace pointcloud
