#include "GoSurvey/PointCloud/Slice.hpp"

#include <algorithm>
#include <limits>

namespace pointcloud {

Reach ReachAlong(const ucs::Ucs& frame, const Bounds& box, const Placement& place) {
  Reach reach{std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
  for (int corner = 0; corner < 8; ++corner) {
    double p[3];
    place.toDrawing((corner & 1) ? box.maxX : box.minX, (corner & 2) ? box.maxY : box.minY, (corner & 4) ? box.maxZ : box.minZ, p);
    const double at = ucs::SignedDistanceToPlane(frame, {p[0], p[1], p[2]});
    reach.low = std::min(reach.low, at);
    reach.high = std::max(reach.high, at);
  }
  return reach;
}

bool Slice::meets(const Bounds& box, const Placement& place) const {
  if (!on)
    return true;
  const Reach reach = ReachAlong(frame, box, place);
  return reach.high >= offset - 0.5 * thickness && reach.low <= offset + 0.5 * thickness;
}

std::vector<CylinderLodLeaf> SelectLeavesInSlice(const Octree& tree, const Placement& place, const Slice& slice,
                                                 const double focus[3], const double dir[3], double radius, int maxLeaves) {
  // The most that may be taken counts after the ones outside the slice are gone.
  const int most = slice.on ? std::max(maxLeaves, static_cast<int>(tree.nodes.size())) : maxLeaves;
  std::vector<CylinderLodLeaf> leaves =
      SelectLodLeavesInCylinder(tree, focus[0], focus[1], focus[2], dir[0], dir[1], dir[2], radius, most);
  if (!slice.on)
    return leaves;
  leaves.erase(std::remove_if(leaves.begin(), leaves.end(),
                              [&](const CylinderLodLeaf& leaf) {
                                return !slice.meets(tree.nodes[static_cast<std::size_t>(leaf.leafNodeIndex)].bounds, place);
                              }),
               leaves.end());
  if (leaves.size() > static_cast<std::size_t>(std::max(0, maxLeaves)))
    leaves.resize(static_cast<std::size_t>(std::max(0, maxLeaves)));
  return leaves;
}

}  // namespace pointcloud
