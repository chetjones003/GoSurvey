#pragma once

#include "GoSurvey/PointCloud/PointsNear.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <vector>

/// Follows a scanned pipe from one point on it, both ways, through its bends (issue #1953). Knows nothing of caches or
/// drawings: the points come through a function.
namespace pipetrace {

using ray3d::Vec3;

using pointcloud::PointsNear;

/// Lengths are in the units of the points.
struct Settings {
  double smallestRadius = 0.03;  ///< of a pipe
  double largestRadius = 1.5;
  double longestGap = 3.0;  ///< bridged where a hanger, a valve or a shadow hides the pipe
  double longest = 2000.0;  ///< each way from the start
};

/// A flange or another collar round the pipe.
struct Collar {
  Vec3 from, to;        ///< its two faces, on the pipe's axis
  double radius = 0.0;  ///< of its rim
};

struct Trace {
  bool ok = false;
  double radius = 0.0;      ///< of the pipe, measured
  std::vector<Vec3> route;  ///< the ends, and where the axes of the straights either side of a bend meet
  double bendRadius = 0.0;  ///< the middle one of the bends, to the pipe's axis; 0 without a bend
  std::vector<Collar> collars;
  std::vector<double> onPipe;  ///< x,y,z of scan points the pipe was found by, thinned evenly
};

/// Traces the pipe with the point \p at on it, or on a flange of it. Not `ok` when no pipe is found there: about a third
/// of the way round it has to be seen.
[[nodiscard]] Trace TracePipe(const Vec3& at, const Settings& settings, const PointsNear& pointsNear);

/// A straight piece of a pipe.
struct Piece {
  bool ok = false;
  double radius = 0.0;
  double noise = 0.0;  ///< typical distance of its points from the pipe's wall
  Vec3 from, to;  ///< on its axis, as far as its points go without a gap
};

/// The piece of the pipe with the point \p at on it that is among the points \p xyz, which reach \p reach from there. What else
/// is among them is left out. Not `ok` when no pipe is found.
[[nodiscard]] Piece PieceOfPipe(const Vec3& at, double reach, const std::vector<double>& xyz);

}  // namespace pipetrace
