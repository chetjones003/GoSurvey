#pragma once

#include <optional>
#include <vector>

namespace pointcloud::detail {

struct Flat {
  double u = 0.0, v = 0.0;
};
struct Circle {
  double u = 0.0, v = 0.0, r = 0.0;
};
/// The circle nearest \p points. Those far off it count for little. With \p radius over 0 it has that one.
[[nodiscard]] std::optional<Circle> FitCircle(const std::vector<Flat>& points, double radius);

/// How much of the way round is between the first and the last of \p angles, the widest gap left out: radians.
[[nodiscard]] double ArcOf(std::vector<double> angles);

}  // namespace pointcloud::detail
