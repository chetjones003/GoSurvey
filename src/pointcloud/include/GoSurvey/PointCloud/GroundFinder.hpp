#pragma once

#include <cstddef>
#include <functional>
#include <vector>

/// Tells the ground from what stands on it (issue #1953, ADR 0027).
namespace pointcloud {

/// Lengths are in the units of the points given.
struct GroundSettings {
  double objectSize = 60.0;  ///< the widest thing standing on the ground, such as a building
  double slope = 0.2;        ///< the steepest ground, rise over run
  double height = 0.5;       ///< how far a ground point may be from the ground worked out
};

/// A simple morphological filter, after Pingel, Clarke and McBride (2013). The lowest point of each cell of a plan grid
/// makes a rough ground; a window that grows up to the object size is then opened over it, and what stands out by more
/// than the slope allows is an object. Memory goes with the grid, not with the number of points.
///
/// Heights are along Z, so points are given in drawing coordinates.
class GroundFinder {
 public:
  /// \p pointSpacing: about how far apart the points are. Cells are no smaller than the points can fill.
  GroundFinder(double minX, double minY, double maxX, double maxY, double pointSpacing, const GroundSettings& settings);

  void add(double x, double y, double z);
  /// Works the ground out, once every point is added. False when \p stopped said so, or there was no point.
  [[nodiscard]] bool finish(const std::function<bool()>& stopped = {});
  /// Whether a point is on the ground. Only after \ref finish.
  [[nodiscard]] bool isGround(double x, double y, double z) const;
  [[nodiscard]] double cellSize() const { return cell_; }

 private:
  [[nodiscard]] std::size_t at(int col, int row) const {
    return static_cast<std::size_t>(row) * static_cast<std::size_t>(cols_) + static_cast<std::size_t>(col);
  }
  [[nodiscard]] double groundAt(double x, double y, double* steepness) const;

  GroundSettings settings_;
  double minX_, minY_, cell_ = 1.0;
  int cols_ = 1, rows_ = 1;
  std::vector<double> z_;  ///< the lowest point of each cell, NaN where there is none; after \ref finish, the ground
};

}  // namespace pointcloud
