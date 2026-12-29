#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

/// Moving a scan onto control points or onto another scan, by least squares (issue #1953). Z is up. A scan is moved and
/// turned, never made larger or bent.
namespace pointcloud {

/// A turn about \ref pivot, then a shift. The turn is a unit quaternion.
struct RigidMove {
  ray3d::Vec3 pivot;
  std::array<double, 4> turn{1.0, 0.0, 0.0, 0.0};  ///< w, x, y, z
  ray3d::Vec3 shift;

  [[nodiscard]] ray3d::Vec3 turned(const ray3d::Vec3& v) const;
  [[nodiscard]] ray3d::Vec3 moved(const ray3d::Vec3& p) const;
  /// How far it turns, radians, 0 to pi.
  [[nodiscard]] double angle() const;
  /// What it turns about; up when it does not turn.
  [[nodiscard]] ray3d::Vec3 axis() const;
  /// How far it tips what was plumb, radians.
  [[nodiscard]] double tilt() const;
  /// How far it turns in plan, counterclockwise, radians, -pi to pi.
  [[nodiscard]] double planTurn() const;
};

/// A place of the scan and where it belongs.
struct FitPair {
  ray3d::Vec3 from, to;
  bool used = true;  ///< false for one that only checks the fit
};

/// What the pairs could settle. With fewer than three, or all in one line, the scan is kept level.
struct PairsFit {
  RigidMove move;
  int used = 0;
  bool turned = false;  ///< they say how to turn it; one pair only shifts it
  bool tilted = false;  ///< and how to tip it
  /// How many times larger the scan would have to be to fit best; nothing when they do not say. It is not made larger.
  std::optional<double> scale;
};
/// The move with the least sum of squared distances from where the pairs that are used go to where they belong. With
/// \p level it keeps upright what is upright. Nothing when no pair is used.
[[nodiscard]] std::optional<PairsFit> FitPairs(const std::vector<FitPair>& pairs, bool level);

/// The surface of a scan in cubes, each with the middle and the flattest direction of its points. That averages the noise
/// of a scan away, and takes the same room however dense it is.
class SurfaceCells {
 public:
  /// Cubes \p size wide. They are doubled when there would be more than \p most.
  explicit SurfaceCells(double size, std::size_t most = 1'000'000);

  void add(const ray3d::Vec3& p);
  /// Doubles the cubes.
  void coarsen();
  [[nodiscard]] double size() const { return size_; }

  struct Flat {
    ray3d::Vec3 at, normal;
  };
  /// The cubes with a flat enough piece of surface in them.
  [[nodiscard]] std::vector<Flat> flat() const;

 private:
  struct Sum {
    double count = 0.0;
    ray3d::Vec3 middle;
    std::array<double, 6> spread{};  ///< xx, xy, xz, yy, yz, zz about the middle, summed
    void add(const Sum& other);
  };

  double size_;
  std::size_t most_;
  bool started_ = false;
  ray3d::Vec3 start_;  ///< cube 0,0,0 has its corner there
  std::unordered_map<std::uint64_t, Sum> cells_;
};

struct ScanFitSettings {
  double reach = 3.0;  ///< how far off the scan may be now
  bool level = true;   ///< what is upright stays upright
};

struct ScanFit {
  bool ok = false;
  RigidMove move;
  int pieces = 0;       ///< flat pieces of the moving scan that were laid on the other one
  double shared = 0.0;  ///< the share of all its pieces those are, 0 to 1
  double average = 0.0, rootMeanSquare = 0.0, within95 = 0.0;  ///< how far the pieces are off
  /// A way the scan can still be moved with next to no change: along \ref shift, or turned about \ref turn. In a way like
  /// that it was left where it was.
  struct Loose {
    ray3d::Vec3 shift, turn;  ///< one of them is a unit vector, the other is zero
  };
  std::vector<Loose> loose;
};

/// Lays \p moving, as \p start puts it, on \p fixed. Both are coarsened. Not ok when they do not share enough flat pieces, or when
/// \p stopped said so.
[[nodiscard]] ScanFit FitScans(SurfaceCells moving, SurfaceCells fixed, const RigidMove& start, const ScanFitSettings& settings,
                               const std::function<bool()>& stopped);

}  // namespace pointcloud
