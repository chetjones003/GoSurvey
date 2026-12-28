#pragma once

#include "GoSurvey/PointCloud/PointsNear.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <vector>

/// Curbs, pavement edges and other lines where the ground steps or breaks (issue #1953). Z is up.
namespace pointcloud {

struct EdgeSettings {
  double smallestStep = 0.06;    ///< less is not a step
  double smallestBreak = 4.0;    ///< degrees; where the slope changes by less there is no break
  double longestGap = 3.0;       ///< bridged where a car or a driveway hides the edge
  double longest = 2000.0;       ///< each way from the click
};

struct ScannedEdge {
  bool ok = false;
  bool step = false;    ///< a curb or drop; else a break in the slope, whose top and bottom are the same
  bool closed = false;  ///< it goes round, as an island's does
  std::vector<ray3d::Vec3> top, bottom;  ///< one of each where it was looked at, in order along it
  double height = 0.0, lowest = 0.0, highest = 0.0;  ///< of the step: the middle one, the least and the most
};

/// The edge nearest to \p at, followed both ways.
[[nodiscard]] ScannedEdge FindEdge(const ray3d::Vec3& at, const EdgeSettings& settings, const PointsNear& pointsNear);

/// \p line without the points that are within \p within of the straights between the others. A closed one keeps at least 3
/// corners, however small it is.
[[nodiscard]] std::vector<ray3d::Vec3> SimplifyLine(const std::vector<ray3d::Vec3>& line, bool closed, double within);

/// Long straights that pass every point of \p line within \p within, each the best one for its points where that one does, up
/// to where they meet.
[[nodiscard]] std::vector<ray3d::Vec3> StraightenLine(const std::vector<ray3d::Vec3>& line, bool closed, double within);

/// From \p p to the nearest place on \p line.
[[nodiscard]] double DistanceToLine(const std::vector<ray3d::Vec3>& line, bool closed, const ray3d::Vec3& p);

}  // namespace pointcloud
