#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <array>
#include <vector>

namespace pointcloud {

/// The axes a set of vectors spreads along, the least first, and the mean square along each.
struct Spread {
  std::array<ray3d::Vec3, 3> axis;
  std::array<double, 3> along{};
};
/// Sums up vectors for \ref Spread.
class SpreadSum {
 public:
  void add(const ray3d::Vec3& v);
  [[nodiscard]] Spread spread() const;

 private:
  double xx_ = 0.0, xy_ = 0.0, xz_ = 0.0, yy_ = 0.0, yz_ = 0.0, zz_ = 0.0;
  int count_ = 0;
};

struct PlaneFit {
  bool ok = false;
  ray3d::Vec3 at;  ///< the middle of the points on it
  ray3d::Vec3 normal;
  double noise = 0.0;  ///< root mean square distance of its points
  int points = 0;      ///< how many are on it
};

/// The plane nearest the points of \p xyz that are within \p within of the plane at \p at with \p normal, found again a few
/// times as it moves.
[[nodiscard]] PlaneFit RefinePlane(const std::vector<double>& xyz, const ray3d::Vec3& at, const ray3d::Vec3& normal,
                                   double within);

/// The plane through about \p at with the most of \p xyz within \p within of it.
[[nodiscard]] PlaneFit FindPlane(const std::vector<double>& xyz, const ray3d::Vec3& at, double within);

}  // namespace pointcloud
