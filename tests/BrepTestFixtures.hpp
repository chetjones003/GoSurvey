#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "io/src/BrepJson.hpp"
#include <GoSurvey/Geometry/brep.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using brep::Problem;
using brep::Solid;
using brep::Vec3;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPiTest = 2.0 * kPi;

ucs::Ucs World() { return ucs::Ucs{}; }

ucs::Ucs At(double x, double y, double z) {
  ucs::Ucs u;
  u.origin = {x, y, z};
  return u;
}

/// A frame that is rotated in all three axes and translated to a state-plane-sized coordinate — the
/// case where a formula that quietly assumes the world frame stops agreeing with one that does not.
ucs::Ucs TiltedAt(double x, double y, double z) {
  ucs::Ucs u;
  REQUIRE(ucs::FromNormal(Vec3{x, y, z}, Vec3{0.3, -0.5, 0.81}, &u));
  REQUIRE(ucs::IsRightHandedOrthonormal(u, 1e-9));
  return u;
}

struct Counts {
  int v = 0;
  int e = 0;
  int f = 0;
};

Counts CountOf(const Solid& s) {
  return Counts{static_cast<int>(s.vertices.size()), static_cast<int>(s.edges.size()),
                static_cast<int>(s.faces.size())};
}

/// Volume re-derived from the triangles alone, by the divergence theorem. Referenced to the first
/// vertex so the arithmetic stays at model scale even when the mesh sits at easting 2e6.
double TessellatedVolume(const brep::Tessellation& t) {
  if (t.triangleCount() == 0)
    return 0.0;
  const Vec3 ref{t.vertsXyz[0], t.vertsXyz[1], t.vertsXyz[2]};
  auto at = [&](std::uint32_t i) {
    return Vec3{t.vertsXyz[3 * i] - ref.x, t.vertsXyz[3 * i + 1] - ref.y, t.vertsXyz[3 * i + 2] - ref.z};
  };
  double acc = 0.0;
  for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3) {
    const Vec3 a = at(t.indices[i]);
    const Vec3 b = at(t.indices[i + 1]);
    const Vec3 c = at(t.indices[i + 2]);
    acc += ray3d::Dot(a, ray3d::Cross(b, c));
  }
  return acc / 6.0;
}

/// Surface area re-derived from the triangles alone.
double TessellatedArea(const brep::Tessellation& t) {
  auto at = [&](std::uint32_t i) {
    return Vec3{t.vertsXyz[3 * i], t.vertsXyz[3 * i + 1], t.vertsXyz[3 * i + 2]};
  };
  double acc = 0.0;
  for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3) {
    const Vec3 a = at(t.indices[i]);
    const Vec3 b = at(t.indices[i + 1]);
    const Vec3 c = at(t.indices[i + 2]);
    acc += 0.5 * ray3d::Length(ray3d::Cross(ray3d::Sub(b, a), ray3d::Sub(c, a)));
  }
  return acc;
}

/// Every triangle's winding must agree with the analytic normal stored on its vertices. A face
/// tessellated inside-out still shades and still fills; it is only wrong once something culls or
/// lights it, which is much later and much harder to attribute.
void RequireWindingMatchesNormals(const brep::Tessellation& t) {
  auto pos = [&](std::uint32_t i) {
    return Vec3{t.vertsXyz[3 * i], t.vertsXyz[3 * i + 1], t.vertsXyz[3 * i + 2]};
  };
  auto nrm = [&](std::uint32_t i) {
    return Vec3{t.normalsXyz[3 * i], t.normalsXyz[3 * i + 1], t.normalsXyz[3 * i + 2]};
  };
  int checked = 0;
  for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3) {
    const Vec3 a = pos(t.indices[i]);
    const Vec3 b = pos(t.indices[i + 1]);
    const Vec3 c = pos(t.indices[i + 2]);
    const Vec3 geo = ray3d::Cross(ray3d::Sub(b, a), ray3d::Sub(c, a));
    if (ray3d::Length(geo) < 1e-12)
      continue;  // a pole sliver; it has no winding to check
    const Vec3 n = nrm(t.indices[i]);
    REQUIRE(ray3d::Dot(ray3d::Normalize(geo), n) > 0.0);
    ++checked;
  }
  REQUIRE(checked > 0);
}

/// A closed, non-self-intersecting solid's triangulation must be watertight: every undirected
/// triangle edge is shared by exactly two triangles. A face that tessellates its own boundary loop
/// at a different segment count than the neighbouring face it shares that boundary with leaves some
/// edges used once instead of twice — a crack — which is exactly what SHADED rendering shows as
/// ragged, torn-looking geometry where a curved face meets a planar one (e.g. a bolt hole's rim).
void RequireMeshWatertight(const brep::Tessellation& t) {
  auto pos = [&](std::uint32_t i) {
    return Vec3{t.vertsXyz[3 * i], t.vertsXyz[3 * i + 1], t.vertsXyz[3 * i + 2]};
  };
  auto quant = [](double v) { return static_cast<long long>(std::llround(v * 1.0e6)); };
  using Key = std::array<long long, 3>;
  auto key = [&](const Vec3& p) { return Key{quant(p.x), quant(p.y), quant(p.z)}; };
  std::map<std::pair<Key, Key>, int> edgeUses;
  for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3) {
    const std::uint32_t tri[3] = {t.indices[i], t.indices[i + 1], t.indices[i + 2]};
    for (int e = 0; e < 3; ++e) {
      const Key a = key(pos(tri[e]));
      const Key b = key(pos(tri[(e + 1) % 3]));
      if (a == b)
        continue;  // a degenerate/collapsed edge, not a seam
      ++edgeUses[a < b ? std::make_pair(a, b) : std::make_pair(b, a)];
    }
  }
  int cracked = 0;
  for (const auto& [k, count] : edgeUses)
    if (count != 2)
      ++cracked;
  INFO("cracked (non-manifold) triangle edges: " << cracked << " of " << edgeUses.size());
  REQUIRE(cracked == 0);
}

/// The whole tessellation must sit inside the reported bounds. `ComputeBounds` is allowed to be
/// generous and is never allowed to be tight — a box that clips geometry out of zoom extents is the
/// failure this pins.
void RequireBoundsContain(const brep::Bounds& b, const brep::Tessellation& t) {
  REQUIRE(b.valid);
  for (int i = 0; i < t.vertexCount(); ++i) {
    REQUIRE(t.vertsXyz[3 * i] >= b.mn.x - 1e-6);
    REQUIRE(t.vertsXyz[3 * i] <= b.mx.x + 1e-6);
    REQUIRE(t.vertsXyz[3 * i + 1] >= b.mn.y - 1e-6);
    REQUIRE(t.vertsXyz[3 * i + 1] <= b.mx.y + 1e-6);
    REQUIRE(t.vertsXyz[3 * i + 2] >= b.mn.z - 1e-6);
    REQUIRE(t.vertsXyz[3 * i + 2] <= b.mx.z + 1e-6);
  }
}

/// Build, validate, and confirm the analytic figures — the shape every primitive case below takes.
void RequireSolid(const Solid& s, Counts expect, int euler, double volume, double area) {
  REQUIRE(brep::Validate(s) == Problem::Ok);
  const Counts got = CountOf(s);
  REQUIRE(got.v == expect.v);
  REQUIRE(got.e == expect.e);
  REQUIRE(got.f == expect.f);
  REQUIRE(brep::EulerCharacteristic(s) == euler);

  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.volume == Approx(volume).epsilon(1e-12));
  REQUIRE(mp.surfaceArea == Approx(area).epsilon(1e-12));
}

}  // namespace

namespace {

/// A straight-edged profile from 2D points in \p plane's own coordinates.
brep::Profile PolyProfile(const ucs::Ucs& plane, const std::vector<ucs::Point2D>& pts2) {
  brep::Profile pr;
  pr.plane = plane;
  for (const ucs::Point2D& q : pts2)
    pr.vertices.push_back(ucs::PlaneToWorld(plane, q));
  pr.edges.assign(pts2.size(), brep::ProfileEdge{});
  return pr;
}

/// A full circle expressed the way the cylinder builder expresses its rims: two opposite points,
/// two half-turn arcs.
brep::Profile CircleProfile(const ucs::Ucs& plane, double r) {
  brep::Profile pr;
  pr.plane = plane;
  pr.vertices = {ucs::PlaneToWorld(plane, {r, 0.0}), ucs::PlaneToWorld(plane, {-r, 0.0})};
  brep::ProfileEdge e;
  e.arc = true;
  e.centre = plane.origin;
  e.sweep = kPi;
  pr.edges = {e, e};
  return pr;
}

}  // namespace

namespace {
constexpr double kPiT = 3.14159265358979323846;
}

namespace {

/// A square profile of side `side`, centred on `plane`'s origin, on `plane`.
brep::Profile SquareProfile(const ucs::Ucs& plane, double side) {
  const double h = 0.5 * side;
  return PolyProfile(plane, {{-h, -h}, {h, -h}, {h, h}, {-h, h}});
}

/// A plane parallel to `base`, its origin moved `along` up `base`'s normal.
ucs::Ucs PlaneAlong(const ucs::Ucs& base, double along) {
  ucs::Ucs u = base;
  u.origin = {base.origin.x + base.zAxis.x * along, base.origin.y + base.zAxis.y * along,
              base.origin.z + base.zAxis.z * along};
  return u;
}

double ConeFrustumVolume(double ra, double rb, double h) {
  return kPi * h / 3.0 * (ra * ra + ra * rb + rb * rb);
}

}  // namespace

namespace {

brep::SweepPath LinePath(const Vec3& a, const Vec3& b) {
  brep::SweepPath p;
  p.points = {a, b};
  p.segments = {brep::SweepSegment{}};
  return p;
}

brep::SweepPath ArcPath(const Vec3& start, const Vec3& centre, const Vec3& axis, double sweep) {
  brep::SweepSegment seg;
  seg.arc = true;
  seg.centre = centre;
  seg.normal = axis;
  seg.sweep = sweep;
  const Vec3 r0 = ray3d::Sub(start, centre);
  const double c = std::cos(sweep), s = std::sin(sweep);
  const Vec3 k = ray3d::Normalize(axis);
  const Vec3 end = ray3d::Add(
      centre, ray3d::Add(ray3d::Add(ray3d::Scale(r0, c), ray3d::Scale(ray3d::Cross(k, r0), s)),
                         ray3d::Scale(k, ray3d::Dot(k, r0) * (1.0 - c))));
  brep::SweepPath p;
  p.points = {start, end};
  p.segments = {seg};
  return p;
}

}  // namespace
