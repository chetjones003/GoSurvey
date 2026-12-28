#pragma once

// What the FILLET and CHAMFER edge tests share: simple solids, finding their edges, and checking a result.

#include "../BrepTestFixtures.hpp"

namespace {

brep::Solid Box(double l, double w, double h) {
  brep::Solid s;
  Problem why{};
  REQUIRE(brep::MakeBox(World(), l, w, h, &s, &why));
  return s;
}

/// The index of the one straight edge whose midpoint is \p mid.
int EdgeAt(const brep::Solid& s, const ray3d::Vec3& mid) {
  for (std::size_t i = 0; i < s.edges.size(); ++i) {
    if (s.edges[i].kind != brep::CurveKind::Line)
      continue;
    const ray3d::Vec3 a = s.vertices[static_cast<std::size_t>(s.edges[i].v0)].p;
    const ray3d::Vec3 b = s.vertices[static_cast<std::size_t>(s.edges[i].v1)].p;
    const ray3d::Vec3 m{0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z)};
    if (ray3d::Length(ray3d::Sub(m, mid)) < 1e-9)
      return static_cast<int>(i);
  }
  return -1;
}

/// Every edge that ends at \p corner.
std::vector<int> EdgesAtCorner(const brep::Solid& s, const ray3d::Vec3& corner) {
  std::vector<int> out;
  for (std::size_t i = 0; i < s.edges.size(); ++i)
    for (const int v : {s.edges[i].v0, s.edges[i].v1})
      if (ray3d::Length(ray3d::Sub(s.vertices[static_cast<std::size_t>(v)].p, corner)) < 1e-9)
        out.push_back(static_cast<int>(i));
  return out;
}

/// Every edge lying wholly at height \p z.
std::vector<int> RimEdges(const brep::Solid& s, double z) {
  std::vector<int> out;
  for (std::size_t i = 0; i < s.edges.size(); ++i)
    if (std::fabs(s.vertices[static_cast<std::size_t>(s.edges[i].v0)].p.z - z) < 1e-9 &&
        std::fabs(s.vertices[static_cast<std::size_t>(s.edges[i].v1)].p.z - z) < 1e-9)
      out.push_back(static_cast<int>(i));
  return out;
}

brep::Solid Prism(const std::vector<ray3d::Vec3>& corners, double height) {
  brep::Profile profile;
  profile.vertices = corners;
  profile.edges.resize(corners.size());
  brep::Solid s;
  Problem why{};
  REQUIRE(brep::Extrude(profile, height, &s, &why));
  return s;
}

/// A regular prism of \p sides sides \p side long, standing \p height high.
brep::Solid RegularPrism(int sides, double side, double height) {
  const double r = side / (2.0 * std::sin(kPi / sides));
  std::vector<ray3d::Vec3> corners;
  for (int i = 0; i < sides; ++i)
    corners.push_back({r * std::cos(2.0 * kPi * i / sides), r * std::sin(2.0 * kPi * i / sides), 0.0});
  return Prism(corners, height);
}

/// The block `0 <= y, z <= 10`, `lean (y + z) <= x <= length + lean (y + z)`: its two ends slant the same way.
brep::Solid LeaningBlock(double length, double lean) {
  brep::Solid s;
  Problem why{};
  REQUIRE(brep::MakeBox(World(), length, 10.0, 10.0, &s, &why));
  const auto leaned = [&](ray3d::Vec3 p) { return ray3d::Vec3{p.x + lean * (p.y + p.z), p.y, p.z}; };
  const ray3d::Vec3 corner{0.5 * length, 5.0, 0.0};  // MakeBox centres its base on the origin
  for (brep::Vertex& v : s.vertices)
    v.p = leaned(ray3d::Add(v.p, corner));
  for (brep::Face& f : s.faces) {
    ucs::Ucs& at = f.surface.frame;
    at.origin = leaned(ray3d::Add(at.origin, corner));
    at.xAxis = ray3d::Normalize(leaned(at.xAxis));
    at.zAxis = ray3d::Normalize({at.zAxis.x, at.zAxis.y - lean * at.zAxis.x, at.zAxis.z - lean * at.zAxis.x});
    at.yAxis = ray3d::Cross(at.zAxis, at.xAxis);
  }
  s.recipe = {};
  REQUIRE(brep::Validate(s) == Problem::Ok);
  return s;
}

/// A 20 x 10 block, 4 high, turned \p turn about its lower left corner, with a hole of radius 1 through it. The hole
/// is 2 in from the long front edge, whose upper side runs between \p front[0] and \p front[1].
brep::Solid BlockWithHole(double turn, ray3d::Vec3 (&front)[2]) {
  const auto at = [&](double x, double y, double z) {
    return ray3d::Vec3{x * std::cos(turn) - y * std::sin(turn), x * std::sin(turn) + y * std::cos(turn), z};
  };
  front[0] = at(0, 0, 4), front[1] = at(20, 0, 4);
  brep::Solid s;
  Problem why{};
  REQUIRE(brep::SubtractCircleThrough(Prism({at(0, 0, 0), at(20, 0, 0), at(20, 10, 0), at(0, 10, 0)}, 4.0),
                                      at(10, 2, 0), {0, 0, 1}, 1.0, &s, &why));
  return s;
}

/// A sound solid of the expected volume, whose drawn mesh is closed and holds that volume too.
void RequireBlended(const brep::Solid& s, double volume) {
  REQUIRE(brep::Validate(s) == Problem::Ok);
  CHECK(brep::ComputeMassProperties(s).volume == Approx(volume).epsilon(1e-9));
  brep::Tessellation mesh;
  REQUIRE(brep::Tessellate(s, 1e-3, &mesh, nullptr));
  RequireMeshWatertight(mesh);
  double six = 0.0;
  const auto at = [&](std::uint32_t i) {
    return ray3d::Vec3{mesh.vertsXyz[i * 3 + 0], mesh.vertsXyz[i * 3 + 1], mesh.vertsXyz[i * 3 + 2]};
  };
  for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
    six += ray3d::Dot(at(mesh.indices[i]), ray3d::Cross(at(mesh.indices[i + 1]), at(mesh.indices[i + 2])));
  CHECK(six / 6.0 == Approx(volume).epsilon(2e-3));
}

}  // namespace
