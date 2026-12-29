// Issue #1783 / ADR-0019: the measures behind Grading Optimization's rules. See gradingrules.hpp.

#include <GoSurvey/Terrain/gradingrules.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace GoSurvey::Terrain {

namespace {
constexpr double kPi = 3.14159265358979323846;
}  // namespace

GradingRuleVerdict JudgeGradingRule(double excess, double tolerance) {
  return {std::max(0.0, excess), excess <= tolerance};
}

std::optional<GradingSlopeRange> TriangleSlopeRange(const std::vector<double>& vertsXyz,
                                                    const std::vector<std::uint32_t>& indices,
                                                    const std::vector<size_t>& triangles) {
  GradingSlopeRange range{std::numeric_limits<double>::infinity(), 0.0};
  bool any = false;
  for (const size_t t : triangles) {
    if (t * 3 + 2 >= indices.size()) continue;
    const double* p[3];
    bool inside = true;
    for (int k = 0; k < 3; ++k) {
      const size_t v = static_cast<size_t>(indices[t * 3 + static_cast<size_t>(k)]) * 3;
      inside = inside && v + 2 < vertsXyz.size();
      p[k] = inside ? &vertsXyz[v] : nullptr;
    }
    if (!inside) continue;
    const double ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2];
    const double vx = p[2][0] - p[0][0], vy = p[2][1] - p[0][1], vz = p[2][2] - p[0][2];
    const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    if (std::abs(nz) < 1e-12) continue;  // vertical: no slope in plan
    const double pct = std::hypot(nx / nz, ny / nz) * 100.0;
    range.flattestPct = std::min(range.flattestPct, pct);
    range.steepestPct = std::max(range.steepestPct, pct);
    any = true;
  }
  if (!any) return std::nullopt;
  return range;
}

std::optional<GradingPlane> FitGradingPlane(const std::vector<double>& xyz) {
  const size_t n = xyz.size() / 3;
  if (n < 3) return std::nullopt;
  GradingPlane plane;
  for (size_t i = 0; i < n; ++i) plane.cx += xyz[i * 3], plane.cy += xyz[i * 3 + 1], plane.z0 += xyz[i * 3 + 2];
  plane.cx /= static_cast<double>(n);
  plane.cy /= static_cast<double>(n);
  plane.z0 /= static_cast<double>(n);
  double sxx = 0.0, sxy = 0.0, syy = 0.0, sxz = 0.0, syz = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double dx = xyz[i * 3] - plane.cx, dy = xyz[i * 3 + 1] - plane.cy, dz = xyz[i * 3 + 2] - plane.z0;
    sxx += dx * dx, sxy += dx * dy, syy += dy * dy, sxz += dx * dz, syz += dy * dz;
  }
  const double det = sxx * syy - sxy * sxy;
  if (std::abs(det) <= 1e-12 * std::max(1.0, sxx * syy)) return std::nullopt;  // collinear in plan
  plane.sx = (sxz * syy - syz * sxy) / det;
  plane.sy = (syz * sxx - sxz * sxy) / det;
  return plane;
}

std::optional<double> FallAngleOffDeg(double sx, double sy, double fromX, double fromY, double toX, double toY,
                                      double flatGradient) {
  const double tx = toX - fromX, ty = toY - fromY;
  const double g = std::hypot(sx, sy), t = std::hypot(tx, ty);
  if (g < flatGradient || t < 1e-9) return std::nullopt;
  const double c = (-sx * tx - sy * ty) / (g * t);
  return std::acos(std::clamp(c, -1.0, 1.0)) * 180.0 / kPi;
}

double FallDirectionDeg(double sx, double sy) {
  const double toward = std::atan2(-sy, -sx) * 180.0 / kPi;
  return toward < 0.0 ? toward + 360.0 : toward;
}

std::optional<double> ClosestVerticalGapFt(const std::vector<double>& lower, const std::vector<double>& upper) {
  double best = std::numeric_limits<double>::infinity(), gap = 0.0;
  for (size_t i = 0; i + 2 < lower.size(); i += 3)
    for (size_t j = 0; j + 2 < upper.size(); j += 3) {
      const double d = std::hypot(lower[i] - upper[j], lower[i + 1] - upper[j + 1]);
      if (d < best) best = d, gap = upper[j + 2] - lower[i + 2];
    }
  if (!std::isfinite(best)) return std::nullopt;
  return gap;
}

std::optional<double> DeepestCutOrFillFt(const std::vector<double>& xyz, const ISurfaceQuery& ground) {
  std::optional<double> deepest;
  for (size_t i = 0; i + 2 < xyz.size(); i += 3)
    if (double g = 0.0; ground.elevationAt(xyz[i], xyz[i + 1], &g))
      deepest = std::max(deepest.value_or(0.0), std::abs(xyz[i + 2] - g));
  return deepest;
}

std::optional<double> SteepestLineGradePct(const std::vector<double>& lineXyz, const ISurfaceQuery& surface) {
  std::optional<double> worst;
  for (size_t i = 0; i + 5 < lineXyz.size(); i += 3) {
    const double x1 = lineXyz[i], y1 = lineXyz[i + 1], x2 = lineXyz[i + 3], y2 = lineXyz[i + 4];
    const double run = std::hypot(x2 - x1, y2 - y1);
    double z1 = 0.0, z2 = 0.0;
    if (run < 1e-6 || !surface.elevationAt(x1, y1, &z1) || !surface.elevationAt(x2, y2, &z2)) continue;
    worst = std::max(worst.value_or(0.0), std::abs(z2 - z1) / run * 100.0);
  }
  return worst;
}

std::optional<double> SteepestCrossSlopePct(const std::vector<double>& lineXyz, const ISurfaceQuery& surface,
                                            double reachFt) {
  constexpr double kStepFt = 5.0;
  std::optional<double> worst;
  for (size_t i = 0; i + 5 < lineXyz.size(); i += 3) {
    const double x1 = lineXyz[i], y1 = lineXyz[i + 1];
    const double dx = lineXyz[i + 3] - x1, dy = lineXyz[i + 4] - y1;
    const double len = std::hypot(dx, dy);
    if (len < 1e-6) continue;
    const double px = -dy / len * reachFt, py = dx / len * reachFt;
    const int steps = std::max(2, static_cast<int>(std::ceil(std::min(len / kStepFt, 10000.0))));
    for (int k = 0; k <= steps; ++k) {
      const double t = static_cast<double>(k) / steps;
      const double x = x1 + dx * t, y = y1 + dy * t;
      double z = 0.0;
      if (!surface.elevationAt(x, y, &z)) continue;
      // Each side on its own: a crown that falls 2% both ways slopes 2%, not the 0% its two sides average to.
      for (const double side : {1.0, -1.0})
        if (double zs = 0.0; surface.elevationAt(x + side * px, y + side * py, &zs))
          worst = std::max(worst.value_or(0.0), std::abs(zs - z) / reachFt * 100.0);
    }
  }
  return worst;
}

}  // namespace GoSurvey::Terrain
