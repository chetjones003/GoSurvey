#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <functional>
#include <vector>

/// Follows a scanned pipe from one point on it, both ways, through its bends (issue #1953). Knows nothing of caches or
/// drawings: the points come through a function.
namespace pipetrace {

using ray3d::Vec3;

/// Appends x,y,z of every scan point within \p radius of \p centre to \p xyz. False stops the trace.
using PointsNear = std::function<bool(const Vec3& centre, double radius, std::vector<double>* xyz)>;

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

}  // namespace pipetrace
