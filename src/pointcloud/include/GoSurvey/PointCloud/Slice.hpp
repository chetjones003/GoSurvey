#pragma once

#include "GoSurvey/PointCloud/OctreeIndex.hpp"
#include "GoSurvey/PointCloud/Placement.hpp"

#include <GoSurvey/Math/ray3d.hpp>
#include <GoSurvey/Math/ucs.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

namespace pointcloud {

/// A thin slab: only the scan points in it are seen and clicked, to draw over (issue #1953). It is how one drawing is
/// looked at, not part of what its scans show: extraction, surfaces and export do not know of it.
struct Slice {
  bool on = false;
  ucs::Ucs frame;          ///< where it began; its Z goes through the slab
  double offset = 0.0;     ///< of the slab's middle, along Z
  double thickness = 0.0;

  /// The plane in the slab's middle, the one drawn on.
  [[nodiscard]] ucs::Ucs plane() const {
    return ucs::WithOrigin(frame, ray3d::Add(frame.origin, ray3d::Scale(frame.zAxis, offset)));
  }
  [[nodiscard]] bool shows(const ray3d::Vec3& p) const {
    return !on || std::fabs(ucs::SignedDistanceToPlane(frame, p) - offset) <= 0.5 * thickness;
  }
  /// Whether some of \p box, in the cache coordinates of a cloud at \p place, is in the slab.
  [[nodiscard]] bool meets(const Bounds& box, const Placement& place) const;
};

/// How far \p box, in the cache coordinates of a cloud at \p place, reaches along the Z of \p frame.
struct Reach {
  double low = 0.0, high = 0.0;
};
[[nodiscard]] Reach ReachAlong(const ucs::Ucs& frame, const Bounds& box, const Placement& place);

/// \ref SelectLodLeavesInCylinder for a cloud at \p place, without the leaves that have nothing in \p slice. The line and
/// radius are in cache coordinates.
[[nodiscard]] std::vector<CylinderLodLeaf> SelectLeavesInSlice(const Octree& tree, const Placement& place, const Slice& slice,
                                                               const double focus[3], const double dir[3], double radius,
                                                               int maxLeaves);

}  // namespace pointcloud
