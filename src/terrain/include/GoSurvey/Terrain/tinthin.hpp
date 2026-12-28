#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include <GoSurvey/Math/plangrid.hpp>

#include "GoSurvey/Terrain/tinbuild.hpp"

/// Picks the few points of a dense scan that make a good enough surface (issue #1953, ADR 0027).

/// One scan point for each cell of a plan grid: the real point whose height is nearest the average of its cell. Points
/// are given twice, once to work the averages out and once to pick.
class PlanGridSampler {
 public:
  /// \p cell is widened when the grid would be too large to hold.
  PlanGridSampler(double minX, double minY, double maxX, double maxY, double cell);
  void measure(double x, double y, double z);
  void pick(double x, double y, double z);
  [[nodiscard]] std::vector<TinInputPoint> points() const;
  [[nodiscard]] double cell() const { return grid_.cell; }
  [[nodiscard]] std::size_t filledCells() const;

 private:
  struct Cell {
    double sum = 0.0;
    double x = 0.0, y = 0.0, z = 0.0;
    std::uint32_t count = 0;
    bool picked = false;
  };
  PlanGrid grid_;
  std::vector<Cell> cells_;
};

struct TinThinResult {
  std::vector<TinInputPoint> points;
  double worst = 0.0;         ///< the farthest a point left out is from the surface of the kept ones, in height
  bool hitMaxPoints = false;  ///< stopped at the most points allowed, before every point was within the tolerance or on the
                              ///< surface at all
};

/// The points of \p candidates whose triangulation passes within \p tolerance, in height, of all the others, or the best
/// \p maxPoints of them. Starts from a coarse few and keeps adding the point that is farthest off in each triangle.
/// \p stopped ends it early with what there is.
[[nodiscard]] TinThinResult ThinForTin(const std::vector<TinInputPoint>& candidates, double tolerance,
                                       std::size_t maxPoints, const std::function<bool()>& stopped = {});

/// How far \p check is from the surface through \p points, in height. Points outside the surface are not counted, so
/// \ref TinFitReport::count can be 0. \p stopped ends it early.
struct TinFitReport {
  std::size_t count = 0;
  double average = 0.0;
  double worst = 0.0;
};
[[nodiscard]] TinFitReport TinFitOf(const std::vector<TinInputPoint>& points, const std::vector<TinInputPoint>& check,
                                    const std::function<bool()>& stopped = {});
