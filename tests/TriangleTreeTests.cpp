// The nearest triangle to a place, and which side of it the place is on (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

#include <GoSurvey/Geometry/TriangleTree.hpp>
#include <GoSurvey/Geometry/brep.hpp>

using Catch::Approx;
using geometry::TriangleTree;
using ray3d::Vec3;

namespace {

TriangleTree TreeOf(const brep::Solid& solid) {
  brep::Tessellation t;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::Tessellate(solid, 0.001, &t, &why));
  return TriangleTree(t.vertsXyz, t.indices);
}

std::array<double, 3> Size(const TriangleTree& tree) {
  std::array<double, 3> size{};
  for (std::size_t k = 0; k < 3; ++k)
    size[k] = tree.box().high[k] - tree.box().low[k];
  return size;
}

/// The signed distance to a box, worked out from its sides.
double ToBox(const TriangleTree::Box& box, const Vec3& p) {
  const std::array<double, 3> at{p.x, p.y, p.z};
  double out = 0.0, deepest = -1e300;
  for (std::size_t k = 0; k < 3; ++k) {
    const double off = std::max(box.low[k] - at[k], at[k] - box.high[k]);
    out += off > 0.0 ? off * off : 0.0;
    deepest = std::max(deepest, off);
  }
  return out > 0.0 ? std::sqrt(out) : deepest;
}

}  // namespace

TEST_CASE("The nearest place on a box has the right distance and side everywhere around it", "[pointcloud][triangletree]") {
  brep::Solid box;
  brep::Problem why = brep::Problem::Ok;
  ucs::Ucs frame;
  frame.origin = {1000.0, 2000.0, 50.0};
  REQUIRE(brep::MakeBox(frame, 4.0, 3.0, 0.5, &box, &why));
  const TriangleTree tree = TreeOf(box);
  const auto size = Size(tree);
  CHECK(size[0] * size[1] * size[2] == Approx(6.0));
  std::mt19937 random(7);
  std::uniform_real_distribution<double> part(-0.5, 1.5);
  for (int i = 0; i < 20000; ++i) {  // many of them nearest an edge or a corner
    const Vec3 p{tree.box().low[0] + part(random) * size[0], tree.box().low[1] + part(random) * size[1],
                 tree.box().low[2] + part(random) * size[2]};
    const auto nearest = tree.nearest(p, 1e9);
    REQUIRE(nearest);
    REQUIRE(nearest->distance == Approx(ToBox(tree.box(), p)).margin(1e-6));
    REQUIRE(ray3d::Length(ray3d::Sub(p, nearest->at)) == Approx(std::fabs(nearest->distance)).margin(1e-9));
  }
}

TEST_CASE("The nearest place on a cylinder is its radius away from the middle", "[pointcloud][triangletree]") {
  brep::Solid pipe;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::MakeCylinder({}, 2.0, 10.0, &pipe, &why));
  const TriangleTree tree = TreeOf(pipe);
  for (int side = 0; side < 360; ++side) {
    const double a = side * 0.0174533;
    CHECK(tree.nearest({3.0 * std::cos(a), 3.0 * std::sin(a), 5.0}, 5.0)->distance == Approx(1.0).margin(0.002));
    CHECK(tree.nearest({1.5 * std::cos(a), 1.5 * std::sin(a), 5.0}, 5.0)->distance == Approx(-0.5).margin(0.002));
  }
}

TEST_CASE("Nothing is found farther than asked for, or among no triangles", "[pointcloud][triangletree]") {
  const std::vector<double> verts{0, 0, 0, 1, 0, 0, 0, 1, 0};
  const TriangleTree tree(verts, {0, 1, 2});
  CHECK_FALSE(tree.nearest({0.2, 0.2, 1.01}, 1.0));
  CHECK(tree.nearest({0.2, 0.2, 1.0}, 1.0)->distance == Approx(1.0));
  CHECK(tree.nearest({0.2, 0.2, -1.0}, 1.0)->distance == Approx(-1.0));
  CHECK(tree.nearest({0.2, 0.2, 0.0}, 0.0)->distance == Approx(0.0).margin(1e-12));
  CHECK(TriangleTree(verts, {0, 1, 1, 0, 1, 9}).empty());  // one without an area, one with a vertex that is not there
  CHECK_FALSE(TriangleTree().nearest({}, 1.0));
}

TEST_CASE("Triangles that do not close are a sheet, and closed ones that face inwards are turned", "[pointcloud][triangletree]") {
  const std::vector<double> square{0, 0, 0, 4, 0, 0, 4, 4, 0, 0, 4, 0};
  std::vector<std::uint32_t> sheet{0, 1, 2, 0, 2, 3};
  geometry::FaceOutward(square, &sheet);
  const TriangleTree flat(square, sheet);
  CHECK(flat.nearest({1, 1, 2}, 5.0)->distance == Approx(2.0));
  CHECK(flat.nearest({1, 1, -2}, 5.0)->distance == Approx(2.0));
  CHECK(flat.nearest({-3, 0, -4}, 9.0)->distance == Approx(5.0));  // past a corner

  brep::Solid box;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::MakeBox(ucs::Ucs{}, 4.0, 4.0, 4.0, &box, &why));
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(box, 0.001, &t, &why));
  const TriangleTree::Box around = TriangleTree(t.vertsXyz, t.indices).box();
  const Vec3 inside{around.low[0] + 1.0, around.low[1] + 2.0, around.low[2] + 2.0};
  for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3)
    std::swap(t.indices[i], t.indices[i + 1]);
  CHECK(TriangleTree(t.vertsXyz, t.indices).nearest(inside, 9.0)->distance == Approx(1.0));
  const std::size_t count = t.indices.size();
  geometry::FaceOutward(t.vertsXyz, &t.indices);
  CHECK(t.indices.size() == count);
  CHECK(TriangleTree(t.vertsXyz, t.indices).nearest(inside, 9.0)->distance == Approx(-1.0));
}
