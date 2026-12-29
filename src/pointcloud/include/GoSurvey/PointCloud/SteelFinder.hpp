#pragma once

#include "GoSurvey/PointCloud/PointsNear.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <cstddef>
#include <optional>
#include <vector>

/// Steel members in a scan: which rolled shape one is, and where it runs (issue #1953).
namespace pointcloud {

/// A shape a member can have.
struct SteelSection {
  std::vector<ray3d::Vec3> outline;  ///< its corners, counter-clockwise in x and y, with sides along x and y; z is 0
  int kind = 0;                      ///< wide flange, channel...: some of every kind are among the fits
};

struct SteelSettings {
  double longestGap = 1.5;  ///< bridged where something hides the member
  double longest = 200.0;   ///< each way from the click
};

/// How a shape lies on the scanned cross-section.
struct SteelFit {
  std::size_t shape = 0;  ///< of the ones looked for
  double score = 0.0;     ///< length of its outline that was seen, less what does not agree with it
  double off = 0.0;       ///< average distance of the points of the cross-section from it
  double x = 0.0, y = 0.0, turn = 0.0;  ///< of its middle, and round it, in the cross-section
  bool mirrored = false;
};

struct ScannedSteel {
  bool ok = false;
  std::vector<SteelFit> fits;  ///< the best first
  /// The middle of the best one runs from here to there. They are at the ends of the member.
  ray3d::Vec3 from, to;
  ray3d::Vec3 u, v;  ///< the x and y of the cross-section; the way from `from` to `to` is their cross product
  double within = 0.03;  ///< how near its outline a point had to be to count as on it: more where the scan is rough
  double bow = 0.0;  ///< the most the member is off that straight
  std::vector<double> section;  ///< x,y,z of the cross-section's points, in it; the click is at 0,0
  std::vector<double> points;   ///< x,y,z of scan points on it, thinned evenly
};

/// The member with \p at on it. At least two of its faces have to be seen.
[[nodiscard]] ScannedSteel FindSteel(const ray3d::Vec3& at, const std::vector<SteelSection>& shapes, const SteelSettings& settings,
                                     const PointsNear& pointsNear);

/// Where \p shape would lie on the cross-section of \p steel, however badly it fits. None when nothing of it was seen.
[[nodiscard]] std::optional<SteelFit> FitSteelSection(const ScannedSteel& steel, const SteelSection& shape);

/// A member of one shape where a fit puts it.
struct SteelPlace {
  ray3d::Vec3 from, to;  ///< the middle of the shape at its ends
  ray3d::Vec3 x, y;      ///< the shape's own; their cross product goes from `from` to `to`
};
[[nodiscard]] SteelPlace PlaceOf(const ScannedSteel& steel, const SteelFit& fit);

/// \p place made level, plumb or 45 degrees up when it is within \p toleranceDegrees of that, about its middle, and turned so that
/// its shape stands upright when it nearly does.
[[nodiscard]] SteelPlace SquareSteel(const SteelPlace& place, double toleranceDegrees);

/// How far \p p is from the outside of \p shape at \p place, taken as endless.
[[nodiscard]] double DistanceToSteel(const SteelSection& shape, const SteelPlace& place, const ray3d::Vec3& p);

}  // namespace pointcloud
