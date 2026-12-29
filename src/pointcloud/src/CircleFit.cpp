#include "CircleFit.hpp"

#include "PointMath.hpp"

namespace pointcloud::detail {

std::optional<Circle> FitCircle(const std::vector<Flat>& points, double radius) {
  if (points.size() < 5)
    return std::nullopt;
  double m[3][4] = {}, k[3];
  Flat mid;
  for (const Flat& p : points)
    mid.u += p.u / static_cast<double>(points.size()), mid.v += p.v / static_cast<double>(points.size());
  for (const Flat& p : points) {
    const double u = p.u - mid.u, v = p.v - mid.v, row[4] = {u, v, 1.0, u * u + v * v};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 4; ++j)
        m[i][j] += row[i] * row[j];
  }
  if (!Solve(m, k))
    return std::nullopt;
  Circle c{mid.u + 0.5 * k[0], mid.v + 0.5 * k[1], std::sqrt(std::max(0.0, k[2] + 0.25 * (k[0] * k[0] + k[1] * k[1])))};
  if (radius > 0.0)
    c.r = radius;
  for (int pass = 0; pass < 20; ++pass) {
    std::vector<double> off;
    for (const Flat& p : points)
      off.push_back(std::fabs(std::hypot(p.u - c.u, p.v - c.v) - c.r));
    const double width = std::max(3.0 * Middle(off), 1e-4 * c.r + 0.003);
    double a[3][4] = {}, move[3];
    for (const Flat& p : points) {
      const double du = p.u - c.u, dv = p.v - c.v, d = std::hypot(du, dv);
      if (!(d > 0.0))
        continue;
      const double miss = d - c.r, t = miss / width, weight = 1.0 / ((1.0 + t * t) * (1.0 + t * t)), row[4] = {du / d, dv / d, 1.0, miss};
      for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
          a[i][j] += weight * row[i] * row[j];
    }
    if (radius > 0.0)
      a[2][2] += 1e12;
    if (!Solve(a, move))
      return std::nullopt;
    c.u += move[0], c.v += move[1], c.r += move[2];
    if (std::fabs(move[0]) + std::fabs(move[1]) + std::fabs(move[2]) < 1e-7 * c.r)
      break;
  }
  if (!std::isfinite(c.u + c.v + c.r) || !(c.r > 0.0))
    return std::nullopt;
  return c;
}

double ArcOf(std::vector<double> angles) {
  if (angles.size() < 2)
    return 0.0;
  std::sort(angles.begin(), angles.end());
  double gap = angles.front() + 2.0 * kPi - angles.back();
  for (std::size_t i = 1; i < angles.size(); ++i)
    gap = std::max(gap, angles[i] - angles[i - 1]);
  return 2.0 * kPi - gap;
}

}  // namespace pointcloud::detail
