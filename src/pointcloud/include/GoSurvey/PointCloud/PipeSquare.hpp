#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <vector>

/// How far a scanned pipe's route is from level, plumb and the usual angles, and the route that is (issue #1953).
namespace pipesquare {

/// How many straights and bends are nearly right, and how many are farther off than the tolerance and so meant to be, as a
/// drain slopes. With each the worst of them, in degrees off.
struct OffSquare {
  struct Worst {
    int count = 0;
    double degrees = 0.0;
  };
  Worst level;  ///< straights nearly level
  Worst plumb;  ///< straights nearly plumb
  Worst diagonal;  ///< straights nearly 45 degrees up or down
  Worst sloped;    ///< the other straights; off level or plumb, whichever is nearer
  Worst bends;     ///< bends nearly 45 or 90 degrees
  Worst slight;    ///< bends of no more than the tolerance; off straight
  Worst oddBends;  ///< the others; off 45 or 90, whichever is nearer
};

/// \p route has a point at each end and each corner; z is up.
[[nodiscard]] OffSquare MeasureOffSquare(const std::vector<ray3d::Vec3>& route, double toleranceDegrees);

/// \p route with every straight that is within \p toleranceDegrees of it made level, plumb or 45 degrees up or down, and
/// turned to a multiple of 45 degrees from the longest level one, or else from its neighbour; the straights are then as long as brings the corners nearest to where they were.
/// Corners that turn no more are left out. False, with \p out untouched, when a straight is too short to survive that.
[[nodiscard]] bool SquareUp(const std::vector<ray3d::Vec3>& route, double toleranceDegrees, std::vector<ray3d::Vec3>* out);

}  // namespace pipesquare
