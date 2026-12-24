#include <GoSurvey/Geometry/ClothoidIntegration.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>

namespace geometry {
namespace {

// Ten-point Gauss-Legendre nodes and weights on [-1, 1] (the positive half; the rule is symmetric).
constexpr std::array<double, 5> kNode{0.14887433898163121088, 0.43339539412924719080, 0.67940956829902440623,
                                      0.86506336668898451073, 0.97390652851717172008};
constexpr std::array<double, 5> kWeight{0.29552422471475287017, 0.26926671930999635509, 0.21908636251598204400,
                                        0.14945134915058059315, 0.06667134430868813759};
constexpr double kMaxPanels = 65536.0;  // past this many radians of turn the shape is not a usable spiral

}  // namespace

void IntegrateClothoidLocal(double k0, double k1, double length, double s, double* dx, double* dy, double* dHeading) {
  assert(dx != nullptr);
  assert(dy != nullptr);
  assert(dHeading != nullptr);
  assert(length > 0.0);
  assert(s >= 0.0);
  const double travel = std::min(s, length);
  if (!(travel > 0.0)) {
    *dx = 0.0;
    *dy = 0.0;
    *dHeading = 0.0;
    return;
  }
  // The heading is known exactly, so only sin and cos of it are integrated. No panel turns more than a radian,
  // which keeps the ten-point rule at rounding error: a spiral's points match hand math (issue #1908).
  const double rate = (k1 - k0) / length;
  const auto heading = [&](double u) { return (k0 + 0.5 * rate * u) * u; };
  const double turn = travel * std::max(std::fabs(k0), std::fabs(k0 + rate * travel));
  const int panels = static_cast<int>(std::clamp(std::ceil(turn), 1.0, kMaxPanels));
  const double half = 0.5 * travel / panels;
  double x = 0.0;
  double y = 0.0;
  for (int i = 0; i < panels; ++i) {
    const double middle = (2.0 * i + 1.0) * half;
    for (size_t n = 0; n < kNode.size(); ++n) {
      const double h0 = heading(middle - half * kNode[n]), h1 = heading(middle + half * kNode[n]);
      x += kWeight[n] * (std::sin(h0) + std::sin(h1));
      y += kWeight[n] * (std::cos(h0) + std::cos(h1));
    }
  }
  *dx = x * half;
  *dy = y * half;
  *dHeading = heading(travel);
}

}  // namespace geometry
