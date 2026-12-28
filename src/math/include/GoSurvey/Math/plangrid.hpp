#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

/// Square cells over a box in plan. A place outside the box belongs to the nearest cell.
struct PlanGrid {
  double minX = 0.0, minY = 0.0, cell = 1.0;
  int cols = 1, rows = 1;

  /// \p wantedCell is widened when there would be more than \p maxCells.
  PlanGrid(double x0, double y0, double x1, double y1, double wantedCell, double maxCells) : minX(x0), minY(y0) {
    const double width = std::max(0.0, x1 - x0), depth = std::max(0.0, y1 - y0);
    cell = std::max({wantedCell, std::sqrt(width * depth / maxCells), std::max(width, depth) / maxCells});
    if (!(cell > 0.0) || !std::isfinite(cell))
      cell = 1.0;
    cols = static_cast<int>(width / cell) + 1;
    rows = static_cast<int>(depth / cell) + 1;
  }

  [[nodiscard]] std::size_t size() const { return static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows); }
  [[nodiscard]] std::size_t at(int col, int row) const {
    return static_cast<std::size_t>(row) * static_cast<std::size_t>(cols) + static_cast<std::size_t>(col);
  }
  [[nodiscard]] std::size_t cellOf(double x, double y) const {
    return at(std::clamp(static_cast<int>((x - minX) / cell), 0, cols - 1),
              std::clamp(static_cast<int>((y - minY) / cell), 0, rows - 1));
  }
};
