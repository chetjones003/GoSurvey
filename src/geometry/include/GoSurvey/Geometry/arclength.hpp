#pragma once

#include <algorithm>
#include <cmath>

/// Lengths of curves that have no formula for it: the speed along the curve, summed to the last digits (issue #1908).
namespace geometry {

namespace detail {

/// Seven-point Gauss-Legendre.
template <typename Speed>
double GaussLength(const Speed& speed, double a, double b) {
  constexpr double at[] = {0.0, 0.4058451513773972, 0.7415311855993945, 0.9491079123427585};
  constexpr double weight[] = {0.4179591836734694, 0.3818300505051189, 0.2797053914892766, 0.1294849661688697};
  const double middle = 0.5 * (a + b), half = 0.5 * (b - a);
  double sum = weight[0] * speed(middle);
  for (int i = 1; i < 4; ++i)
    sum += weight[i] * (speed(middle - half * at[i]) + speed(middle + half * at[i]));
  return sum * half;
}

template <typename Speed>
double RefinedLength(const Speed& speed, double a, double b, double whole, double tolerance, int depth) {
  const double m = 0.5 * (a + b), left = GaussLength(speed, a, m), right = GaussLength(speed, m, b);
  if (depth == 0 || std::fabs(left + right - whole) <= tolerance)
    return left + right;
  return RefinedLength(speed, a, m, left, tolerance, depth - 1) + RefinedLength(speed, m, b, right, tolerance, depth - 1);
}

}  // namespace detail

/// Every piece is held to one tolerance: a share of its own shrinking length would sink below rounding and never be met.
/// The length run at \p speed(t) from \p a to \p b, good to about a part in 10^13. Speed should be smooth between them.
template <typename Speed>
[[nodiscard]] double LengthAtSpeed(const Speed& speed, double a, double b) {
  const double whole = detail::GaussLength(speed, a, b);
  return detail::RefinedLength(speed, a, b, whole, 1.0e-13 * std::fabs(whole), 30);
}

/// Length of the ellipse (\p major cos t, \p minor sin t) from t = \p start through \p sweep, radians.
[[nodiscard]] inline double EllipseLength(double major, double minor, double start, double sweep) {
  constexpr double kQuarter = 1.57079632679489661923;
  const auto speed = [=](double t) { return std::hypot(major * std::sin(t), minor * std::cos(t)); };
  const double from = std::min(start, start + sweep), to = std::max(start, start + sweep);
  double length = 0.0;
  // A flat ellipse turns sharply at the ends of its axis, so each quarter is summed on its own.
  for (double a = from; a < to;) {
    const double b = std::min(to, (std::floor(a / kQuarter + 1.0e-9) + 1.0) * kQuarter);
    length += LengthAtSpeed(speed, a, b);
    a = b;
  }
  return length;
}

}  // namespace geometry
