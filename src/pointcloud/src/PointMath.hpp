#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

/// Small things the shape finders share.
namespace pointcloud::detail {

using ray3d::Add;
using ray3d::Cross;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

inline constexpr double kPi = 3.14159265358979323846;

inline Vec3 PointAt(const std::vector<double>& xyz, std::size_t i) { return {xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]}; }
inline void Append(std::vector<double>* xyz, const Vec3& p) { xyz->insert(xyz->end(), {p.x, p.y, p.z}); }

/// The value \p share of the way up the sorted \p v; 0 when it is empty.
inline double Quantile(std::vector<double> v, double share) {
  if (v.empty())
    return 0.0;
  const auto at = static_cast<std::ptrdiff_t>(share * static_cast<double>(v.size() - 1) + 0.5);
  std::nth_element(v.begin(), v.begin() + at, v.end());
  return v[static_cast<std::size_t>(at)];
}
inline double Middle(std::vector<double> v) { return Quantile(std::move(v), 0.5); }

/// Every so many of \p xyz, so that at most \p most are left.
inline std::vector<double> Thinned(const std::vector<double>& xyz, std::size_t most) {
  const std::size_t n = xyz.size() / 3, step = n / most + 1;
  std::vector<double> out;
  out.reserve((n / step + 1) * 3);
  for (std::size_t i = 0; i < n; i += step)
    Append(&out, PointAt(xyz, i));
  return out;
}

/// Solves the \p N equations of \p m, each with its right side last, in place. False when they do not say.
template <int N>
bool Solve(double (&m)[N][N + 1], double (&out)[N]) {
  for (int i = 0; i < N; ++i) {
    int pivot = i;
    for (int k = i + 1; k < N; ++k)
      if (std::fabs(m[k][i]) > std::fabs(m[pivot][i]))
        pivot = k;
    if (!(std::fabs(m[pivot][i]) > 1e-14))
      return false;
    std::swap(m[i], m[pivot]);
    for (int k = 0; k < N; ++k)
      if (k != i) {
        const double f = m[k][i] / m[i][i];
        for (int j = i; j <= N; ++j)
          m[k][j] -= f * m[i][j];
      }
  }
  for (int i = 0; i < N; ++i)
    out[i] = m[i][N] / m[i][i];
  return true;
}

/// Axes across a direction, which has to be a unit vector. The first is level when the direction is not nearly upright.
struct Frame {
  Vec3 u, v, w;
  explicit Frame(const Vec3& along) : w(along) {
    u = Normalize(Cross(std::fabs(along.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, along));
    v = Cross(w, u);
  }
};

}  // namespace pointcloud::detail
