#include <GoSurvey/Geometry/TriangleTree.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace geometry {
namespace {

using ray3d::Add;
using ray3d::Dot;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

constexpr std::size_t kLeafTriangles = 4;
/// Triangles this close to equally near share the edge or corner that is nearest.
constexpr double kTie = 1e-7;

/// Where on triangle \p a \p b \p c is nearest \p p (Ericson, Real-Time Collision Detection, 5.1.5).
Vec3 ClosestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
  const Vec3 ab = Sub(b, a), ac = Sub(c, a), ap = Sub(p, a);
  const double d1 = Dot(ab, ap), d2 = Dot(ac, ap);
  if (d1 <= 0.0 && d2 <= 0.0)
    return a;
  const Vec3 bp = Sub(p, b);
  const double d3 = Dot(ab, bp), d4 = Dot(ac, bp);
  if (d3 >= 0.0 && d4 <= d3)
    return b;
  const double vc = d1 * d4 - d3 * d2;
  if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
    return Add(a, Scale(ab, d1 / (d1 - d3)));
  const Vec3 cp = Sub(p, c);
  const double d5 = Dot(ab, cp), d6 = Dot(ac, cp);
  if (d6 >= 0.0 && d5 <= d6)
    return c;
  const double vb = d5 * d2 - d1 * d6;
  if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
    return Add(a, Scale(ac, d2 / (d2 - d6)));
  const double va = d3 * d6 - d5 * d4;
  if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0)
    return Add(b, Scale(Sub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
  const double all = va + vb + vc;
  return Add(a, Add(Scale(ab, vb / all), Scale(ac, vc / all)));
}

std::array<double, 3> Coordinates(const Vec3& p) { return {p.x, p.y, p.z}; }

}  // namespace

double TriangleTree::Box::distanceSquared(const Vec3& p) const {
  const std::array<double, 3> at = Coordinates(p);
  double sum = 0.0;
  for (std::size_t k = 0; k < 3; ++k) {
    const double off = std::max({low[k] - at[k], 0.0, at[k] - high[k]});
    sum += off * off;
  }
  return sum;
}

double TriangleTree::Box::distanceTo(const Box& other) const {
  double sum = 0.0;
  for (std::size_t k = 0; k < 3; ++k) {
    const double off = std::max({low[k] - other.high[k], 0.0, other.low[k] - high[k]});
    sum += off * off;
  }
  return std::sqrt(sum);
}

TriangleTree::TriangleTree(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices) {
  const std::size_t vertices = vertsXyz.size() / 3;
  const auto vertex = [&](std::uint32_t i) { return Vec3{vertsXyz[i * 3u], vertsXyz[i * 3u + 1], vertsXyz[i * 3u + 2]}; };
  triangles_.reserve(indices.size() / 3);
  for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
    if (indices[i] >= vertices || indices[i + 1] >= vertices || indices[i + 2] >= vertices)
      continue;
    Triangle t{{vertex(indices[i]), vertex(indices[i + 1]), vertex(indices[i + 2])}, {}};
    const Vec3 n = ray3d::Cross(Sub(t.corner[1], t.corner[0]), Sub(t.corner[2], t.corner[0]));
    const double size = std::sqrt(Dot(n, n));
    if (!(size > 0.0) || !std::isfinite(size))
      continue;
    t.normal = Scale(n, 1.0 / size);
    triangles_.push_back(t);
  }
  if (!triangles_.empty())
    build(0, triangles_.size());
}

void TriangleTree::build(std::size_t first, std::size_t end) {
  constexpr double kNone = std::numeric_limits<double>::infinity();
  Box box{{kNone, kNone, kNone}, {-kNone, -kNone, -kNone}}, middles = box;
  const auto middle = [](const Triangle& t, std::size_t axis) {
    return Coordinates(t.corner[0])[axis] + Coordinates(t.corner[1])[axis] + Coordinates(t.corner[2])[axis];
  };
  for (std::size_t i = first; i < end; ++i)
    for (std::size_t k = 0; k < 3; ++k) {
      for (const Vec3& c : triangles_[i].corner) {
        box.low[k] = std::min(box.low[k], Coordinates(c)[k]);
        box.high[k] = std::max(box.high[k], Coordinates(c)[k]);
      }
      middles.low[k] = std::min(middles.low[k], middle(triangles_[i], k));
      middles.high[k] = std::max(middles.high[k], middle(triangles_[i], k));
    }
  const std::size_t node = nodes_.size();
  nodes_.push_back({box, static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(end - first)});
  if (end - first <= kLeafTriangles)
    return;
  std::size_t axis = 0;
  for (std::size_t k = 1; k < 3; ++k)
    if (middles.high[k] - middles.low[k] > middles.high[axis] - middles.low[axis])
      axis = k;
  const std::size_t half = first + (end - first) / 2;
  const auto at = [this](std::size_t i) { return triangles_.begin() + static_cast<std::ptrdiff_t>(i); };
  std::nth_element(at(first), at(half), at(end),
                   [&](const Triangle& a, const Triangle& b) { return middle(a, axis) < middle(b, axis); });
  build(first, half);
  nodes_[node].first = static_cast<std::uint32_t>(nodes_.size());
  nodes_[node].count = 0;
  build(half, end);
}

std::optional<TriangleTree::Nearest> TriangleTree::nearest(const Vec3& p, double within) const {
  if (nodes_.empty() || !(within >= 0.0))
    return std::nullopt;
  double best = within;
  double facing = -1.0;  // how squarely the best triangle faces p, front or back
  std::optional<Nearest> found;
  struct Visit {
    std::uint32_t node;
    double distanceSquared;
  };
  std::array<Visit, 64> stack;  // halving 2^32 triangles at every level is 32 deep, with one child waiting at each
  std::size_t waiting = 0;
  stack[waiting++] = {0, nodes_.front().box.distanceSquared(p)};
  while (waiting > 0) {
    const Visit visit = stack[--waiting];
    if (visit.distanceSquared > (best + kTie) * (best + kTie))
      continue;
    const Node& node = nodes_[visit.node];
    if (node.count == 0) {
      Visit left{visit.node + 1, nodes_[visit.node + 1].box.distanceSquared(p)};
      Visit right{node.first, nodes_[node.first].box.distanceSquared(p)};
      if (left.distanceSquared < right.distanceSquared)
        std::swap(left, right);
      stack[waiting++] = left;
      stack[waiting++] = right;
      continue;
    }
    for (std::uint32_t i = node.first; i < node.first + node.count; ++i) {
      const Triangle& t = triangles_[i];
      const Vec3 at = ClosestOnTriangle(p, t.corner[0], t.corner[1], t.corner[2]);
      const Vec3 off = Sub(p, at);
      const double distance = std::sqrt(Dot(off, off));
      if (distance > (found ? best + kTie : within))
        continue;
      // At an edge or corner the triangles that meet there are equally near, and one seen almost edge-on can have p on its
      // wrong side. The one that faces p most squarely has it right.
      const double front = distance > 0.0 ? Dot(off, t.normal) / distance : 1.0;
      if (found && distance >= best - kTie && std::fabs(front) <= facing)
        continue;
      facing = std::fabs(front);
      best = std::min(best, distance);
      found = Nearest{front < 0.0 ? -distance : distance, at};
    }
  }
  return found;
}

}  // namespace geometry
