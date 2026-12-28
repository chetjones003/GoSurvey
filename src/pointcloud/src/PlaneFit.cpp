#include "GoSurvey/PointCloud/PlaneFit.hpp"

#include "Jacobi3x3.hpp"
#include "PointMath.hpp"

namespace pointcloud {

using namespace detail;

void SpreadSum::add(const Vec3& v) {
  xx_ += v.x * v.x, xy_ += v.x * v.y, xz_ += v.x * v.z;
  yy_ += v.y * v.y, yz_ += v.y * v.z, zz_ += v.z * v.z;
  ++count_;
}

Spread SpreadSum::spread() const {
  Spread out;
  const double size = std::max({xx_, yy_, zz_});  // the solver stops at a fixed one
  if (!(size > 0.0))
    return out;
  std::array<std::array<double, 3>, 3> m{{{xx_, xy_, xz_}, {xy_, yy_, yz_}, {xz_, yz_, zz_}}}, axes{};
  for (auto& row : m)
    for (double& v : row)
      v /= size;
  JacobiEigenSymmetric3x3(m, axes);
  std::array<std::size_t, 3> order{0, 1, 2};
  std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return m[a][a] < m[b][b]; });
  for (std::size_t i = 0; i < 3; ++i) {
    const std::size_t k = order[i];
    out.axis[i] = Normalize({axes[0][k], axes[1][k], axes[2][k]});
    out.along[i] = std::max(0.0, m[k][k]) * size / count_;
  }
  return out;
}

PlaneFit RefinePlane(const std::vector<double>& xyz, const Vec3& at, const Vec3& normal, double within) {
  PlaneFit fit;
  fit.at = at;
  fit.normal = normal;
  for (int pass = 0; pass < 6; ++pass) {
    Vec3 middle;
    std::vector<Vec3> on;
    for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
      const Vec3 d = Sub(PointAt(xyz, i), fit.at);
      if (std::fabs(Dot(d, fit.normal)) > within)
        continue;
      on.push_back(d);
      middle = Add(middle, d);
    }
    if (on.size() < 6)
      return {};
    middle = Scale(middle, 1.0 / static_cast<double>(on.size()));
    SpreadSum sum;
    for (const Vec3& d : on)
      sum.add(Sub(d, middle));
    const Spread s = sum.spread();
    if (!(s.along[1] > 0.0))
      return {};  // all in one line
    const Vec3 next = Dot(s.axis[0], fit.normal) < 0.0 ? Scale(s.axis[0], -1.0) : s.axis[0];
    const double turned = Length(Sub(next, fit.normal));
    fit = {true, Add(fit.at, middle), next, std::sqrt(s.along[0]), static_cast<int>(on.size())};
    if (turned < 1e-7)
      break;
  }
  return fit;
}

PlaneFit FindPlane(const std::vector<double>& xyz, const Vec3& at, double within) {
  // Planes through the point and two of the others. The ones tried are spread over the whole list.
  const std::vector<double> few = Thinned(xyz, 400);
  const std::size_t n = few.size() / 3;
  if (n < 6)
    return {};
  constexpr std::size_t kTries = 120;
  Vec3 best;
  int most = 0;
  for (std::size_t k = 0; k < kTries; ++k) {
    const Vec3 a = Sub(PointAt(few, (k * 7919) % n), at), b = Sub(PointAt(few, (k * 104'729 + n / 3) % n), at);
    const Vec3 across = Cross(a, b);
    if (!(Length(across) > 0.2 * Length(a) * Length(b)) || Length(a) < 2.0 * within || Length(b) < 2.0 * within)
      continue;
    const Vec3 normal = Normalize(across);
    int on = 0;
    for (std::size_t i = 0; i < n; ++i)
      on += std::fabs(Dot(Sub(PointAt(few, i), at), normal)) <= within;
    if (on > most) {
      most = on;
      best = normal;
    }
  }
  return most >= 6 ? RefinePlane(xyz, at, best, within) : PlaneFit{};
}

}  // namespace pointcloud
