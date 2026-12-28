#pragma once

#include <cstdint>
#include <vector>

#include "GoSurvey/PointCloud/OctreeIndex.hpp"

namespace pointcloud {

/// About how far apart the scan's points are, taking each part of it as a surface. 0 when it cannot be told.
[[nodiscard]] double EstimateSpacing(const Octree& tree);

/// Finds points with next to nothing around them (issue #1953). Space is cut into cubes as wide as the search distance;
/// a point is stray when its cube and the 26 around it hold too few points. Memory goes with the number of cubes in use,
/// not of points, so a scan of any size is read once to count and once to decide.
class StrayFinder {
 public:
  /// \p mayWiden: when there would be too many cubes, double the distance and carry on instead of giving up.
  StrayFinder(const Bounds& bounds, double distance, bool mayWiden);
  /// Counts a point. False once there are more cubes than fit in memory.
  [[nodiscard]] bool add(double x, double y, double z);
  /// Fewer than \p minNeighbours others near a counted point?
  [[nodiscard]] bool isStray(double x, double y, double z, int minNeighbours) const;
  /// The distance in use, wider than asked for if it had to be.
  [[nodiscard]] double distance() const { return distance_; }

 private:
  struct Cell {
    std::uint64_t key = kEmpty;
    std::uint32_t points = 0;
  };
  static constexpr std::uint64_t kEmpty = ~std::uint64_t{0};

  [[nodiscard]] std::uint64_t keyOf(double x, double y, double z) const;
  [[nodiscard]] std::size_t slotOf(std::uint64_t key) const;
  void put(std::uint64_t key, std::uint32_t points);
  [[nodiscard]] bool makeRoom();

  Bounds bounds_;
  double distance_;
  bool mayWiden_;
  std::vector<Cell> cells_;  ///< open addressing, a power of two long
  std::size_t used_ = 0;
};

}  // namespace pointcloud
