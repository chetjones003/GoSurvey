#include "GoSurvey/PointCloud/StrayPoints.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace pointcloud {
namespace {

// Each axis takes 21 bits of a key.
constexpr int kAxisBits = 21;
constexpr std::uint64_t kAxisMask = (std::uint64_t{1} << kAxisBits) - 1;
constexpr double kMostCellsAcross = static_cast<double>(kAxisMask) - 2.0;  // room for a neighbour each side
constexpr std::size_t kFirstSize = std::size_t{1} << 12;
constexpr std::size_t kLargestSize = std::size_t{1} << 24;  // 16 bytes each: 256 MB

std::uint64_t Pack(std::uint64_t x, std::uint64_t y, std::uint64_t z) {
  return (x << (2 * kAxisBits)) | (y << kAxisBits) | z;
}

double LongestSide(const Bounds& b) { return std::max({b.maxX - b.minX, b.maxY - b.minY, b.maxZ - b.minZ}); }

}  // namespace

double EstimateSpacing(const Octree& tree) {
  std::vector<double> spacings;
  for (const Node& n : tree.nodes) {
    if (!n.isLeaf() || n.pointCount < 100)
      continue;
    double side[3] = {n.bounds.maxX - n.bounds.minX, n.bounds.maxY - n.bounds.minY, n.bounds.maxZ - n.bounds.minZ};
    std::sort(side, side + 3);
    spacings.push_back(std::sqrt(side[1] * side[2] / static_cast<double>(n.pointCount)));
  }
  if (spacings.empty())
    return 0.0;
  const auto middle = spacings.begin() + static_cast<std::ptrdiff_t>(spacings.size() / 2);
  std::nth_element(spacings.begin(), middle, spacings.end());
  return *middle;
}

StrayFinder::StrayFinder(const Bounds& bounds, double distance, bool mayWiden)
    : bounds_(bounds), distance_(distance), mayWiden_(mayWiden), cells_(kFirstSize) {
  while (mayWiden_ && LongestSide(bounds_) / distance_ > kMostCellsAcross)
    distance_ *= 2.0;
}

std::uint64_t StrayFinder::keyOf(double x, double y, double z) const {
  // Numbered from 1, so the cube before the first is still a number.
  const auto along = [this](double v, double lo) { return static_cast<std::uint64_t>(std::max(0.0, (v - lo) / distance_)) + 1; };
  return Pack(along(x, bounds_.minX), along(y, bounds_.minY), along(z, bounds_.minZ));
}

std::size_t StrayFinder::slotOf(std::uint64_t key) const {
  const std::size_t mask = cells_.size() - 1;
  std::uint64_t h = key * 0x9E3779B97F4A7C15ull;
  std::size_t slot = static_cast<std::size_t>(h ^ (h >> 32)) & mask;
  while (cells_[slot].key != kEmpty && cells_[slot].key != key)
    slot = (slot + 1) & mask;
  return slot;
}

void StrayFinder::put(std::uint64_t key, std::uint32_t points) {
  Cell& c = cells_[slotOf(key)];
  if (c.key == kEmpty) {
    c.key = key;
    ++used_;
  }
  c.points += std::min(points, ~std::uint32_t{0} - c.points);
}

bool StrayFinder::makeRoom() {
  const bool widen = cells_.size() >= kLargestSize;
  if (widen && !mayWiden_)
    return false;
  std::vector<Cell> old(widen ? cells_.size() : cells_.size() * 2);
  old.swap(cells_);
  used_ = 0;
  if (widen)
    distance_ *= 2.0;
  for (const Cell& c : old) {
    if (c.key == kEmpty)
      continue;
    // Twice as wide, two cubes become one: 1 and 2 are the new 1.
    const auto halved = [&](int shift) { return (((c.key >> shift) & kAxisMask) - 1) / 2 + 1; };
    put(widen ? Pack(halved(2 * kAxisBits), halved(kAxisBits), halved(0)) : c.key, c.points);
  }
  return true;
}

bool StrayFinder::add(double x, double y, double z) {
  if (LongestSide(bounds_) / distance_ > kMostCellsAcross)
    return false;
  while (used_ * 4 >= cells_.size() * 3)
    if (!makeRoom())
      return false;
  put(keyOf(x, y, z), 1);
  return true;
}

bool StrayFinder::isStray(double x, double y, double z, int minNeighbours) const {
  const std::uint64_t middle = keyOf(x, y, z);
  std::uint64_t near = 0;
  // The point's own cube comes first: in most of a scan it settles the matter.
  for (const int i : {13, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26}) {
    const std::uint64_t dx = static_cast<std::uint64_t>(i / 9), dy = static_cast<std::uint64_t>(i / 3 % 3),
                        dz = static_cast<std::uint64_t>(i % 3);
    near += cells_[slotOf(middle + Pack(dx, dy, dz) - Pack(1, 1, 1))].points;
    if (near > static_cast<std::uint64_t>(minNeighbours))
      return false;
  }
  return true;
}

}  // namespace pointcloud
