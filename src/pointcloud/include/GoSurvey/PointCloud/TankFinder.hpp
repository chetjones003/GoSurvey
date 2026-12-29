#pragma once

#include "GoSurvey/PointCloud/PointsNear.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <array>
#include <vector>

/// Tanks and vessels in a scan: their size, lean, roundness, heads and volume (issue #1953). Z is up.
namespace pointcloud {

struct TankSettings {
  double smallestRadius = 0.7;
  double largestRadius = 200.0;
  double longestGap = 4.0;  ///< of its shell, bridged where platforms and pipes hide it
  double longest = 300.0;   ///< each way from the click
};

enum class TankEnd : unsigned char { Flat, Cone, Elliptical };

struct TankHead {
  bool seen = false;  ///< not seen it is taken as flat
  TankEnd shape = TankEnd::Flat;
  double depth = 0.0;  ///< beyond the shell, on the axis; 0 when it is flat
  double off = 0.0;    ///< how far what was seen of it is from that shape: root mean square
  bool notAnEnd = false;  ///< what is there does not close like the end of a tank, as far as it was seen: a skirt, a reducer
};

/// The shell at one place along it.
struct TankRing {
  double along = 0.0;   ///< the axis, from `ScannedTank::from`
  double radius = 0.0;  ///< from the axis, the middle one
  double least = 0.0, most = 0.0;  ///< from its own middle
  double seen = 0.0;    ///< share of the way round, 0 to 1
};

struct ScannedTank {
  bool ok = false;
  ray3d::Vec3 from, to;  ///< the axis at the ends of the shell; `from` is the lower one
  double radius = 0.0;
  std::vector<TankRing> rings;    ///< in order from `from`
  std::array<TankHead, 2> heads;  ///< at `from` and at `to`
  std::vector<double> points;     ///< x,y,z of scan points on the shell, thinned evenly
};

/// The tank or vessel with \p at on its shell. About a sixth of the way round has to be seen.
[[nodiscard]] ScannedTank FindTank(const ray3d::Vec3& at, const TankSettings& settings, const PointsNear& pointsNear);

/// \p tank made plumb about its lower end, or level or 45 degrees up about its middle, when it is within \p toleranceDegrees of
/// that, with the same radius \p radius all along.
[[nodiscard]] ScannedTank SquareTank(const ScannedTank& tank, double toleranceDegrees, double radius);

/// The radius of \p tank \p along its axis from `from`: of its rings, or of its heads, which are beyond 0 and its length.
[[nodiscard]] double RadiusAt(const ScannedTank& tank, double along);

/// How much a tank holds below a level. What takes long is done once, so many levels can be asked for.
class TankVolume {
 public:
  explicit TankVolume(ScannedTank&&) = delete;
  /// \p tank has to outlive it.
  explicit TankVolume(const ScannedTank& tank);
  [[nodiscard]] double below(double z) const;

 private:
  struct Knot {
    double along, radius, volume;  ///< of the shell up to there
  };
  /// Of all that is before a place on the axis.
  [[nodiscard]] double before(double along) const;

  const ScannedTank& tank_;
  double length_, widest_;
  ray3d::Vec3 dir_;
  std::vector<Knot> shell_;  ///< in order; between two the radius changes evenly
};

/// The lowest and the highest z of \p tank.
[[nodiscard]] std::array<double, 2> ReachOf(const ScannedTank& tank);

}  // namespace pointcloud
