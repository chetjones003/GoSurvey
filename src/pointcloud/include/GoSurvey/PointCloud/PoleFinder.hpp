#pragma once

#include "GoSurvey/PointCloud/PointsNear.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <optional>
#include <vector>

/// Poles, trees and signs in a scan: where they stand, how thick and how high they are (issue #1953). Z is up.
namespace pointcloud {

struct PoleSettings {
  double smallestRadius = 0.04;
  double largestRadius = 5.0;
  double steepest = 25.0;     ///< degrees off plumb it may lean
  double longestGap = 6.0;    ///< of its shaft, bridged where leaves or a sign hide it
  double tallest = 300.0;
  double widestCrown = 60.0;  ///< of a tree, from its middle
};

enum class PoleKind : unsigned char { Pole, Tree, Sign };

/// The shaft at one height.
struct PoleRing {
  double z = 0.0;
  double radius = 0.0;
  double seen = 0.0;  ///< share of the way round, 0 to 1
};

/// The flat face of a sign. It stands on its lower edge.
struct SignPanel {
  ray3d::Vec3 middle;
  ray3d::Vec3 normal;  ///< level; which of the two sides has the writing is not known
  double width = 0.0, height = 0.0;
};

struct ScannedPole {
  bool ok = false;
  PoleKind kind = PoleKind::Pole;  ///< what it looks like
  ray3d::Vec3 foot, top;           ///< its axis at the ground, and where the shaft ends or is last seen
  bool groundSeen = false;         ///< if not, `foot` is as low as the shaft was seen
  bool round = true;               ///< if not it is too thin or not round, and the radius is half its width
  std::vector<PoleRing> rings;     ///< upwards
  // These are there for every kind, in case it is not what it looks like.
  double crownRadius = 0.0;        ///< how far what is joined to the shaft reaches, as a tree; 0 when there is nothing
  double crownTop = 0.0;           ///< the highest of that
  std::optional<SignPanel> panel;  ///< the largest plate on it
  std::vector<double> points;      ///< x,y,z of scan points on the shaft, thinned evenly
};

/// The pole, trunk or post with \p at on it. About a sixth of the way round has to be seen.
[[nodiscard]] ScannedPole FindPole(const ray3d::Vec3& at, const PoleSettings& settings, const PointsNear& pointsNear);

/// The radius of the shaft at the height \p z, between the rings on each side; beyond them that of the last one.
[[nodiscard]] double RadiusAt(const ScannedPole& pole, double z);

/// Its axis at the height \p z.
[[nodiscard]] ray3d::Vec3 AxisAt(const ScannedPole& pole, double z);

}  // namespace pointcloud
