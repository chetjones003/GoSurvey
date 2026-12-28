// Flat faces found in made-up scans (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "GoSurvey/PointCloud/FlatFace.hpp"
#include "PointCloud/ShapeScan.hpp"

#include <algorithm>

namespace {

using Catch::Approx;
using ray3d::Vec3;

double Off(const std::vector<Vec3>& outline, const Vec3& corner) {
  double best = 1e300;
  for (const Vec3& p : outline)
    best = std::min(best, ray3d::Length(ray3d::Sub(p, corner)));
  return best;
}

/// A wall 20 by 9 with a door and a window, a floor in front of it and a return wall.
ShapeScan Room() {
  ShapeScan scan;
  scan.sheet({0, 0, 0}, {20, 0, 0}, {0, 0, 9}, 0.04, [](double x, double z) {
    return (x > 4 && x < 7 && z < 7) || (x > 12 && x < 15 && z > 3 && z < 6);
  });
  scan.sheet({0, -12, 0}, {20, 0, 0}, {0, 12, 0}, 0.04);
  scan.sheet({20, -12, 0}, {0, 12, 0}, {0, 0, 9}, 0.04);
  return scan;
}

}  // namespace

TEST_CASE("A wall is outlined to its corners and round its door, and its window is counted", "[pointcloud][face][issue1953]") {
  const ShapeScan scan = Room();
  const pointcloud::FlatFace wall = pointcloud::FindFlatFace(scan.nearest({9, 0, 4}), {}, scan.reader());
  REQUIRE(wall.ok);
  CHECK(std::fabs(wall.normal.y) > 0.99999);
  CHECK(wall.holes == 1);
  CHECK(wall.outline.size() == 8);
  for (const Vec3& corner : {Vec3{0, 0, 0}, {4, 0, 0}, {4, 0, 7}, {7, 0, 7}, {7, 0, 0}, {20, 0, 0}, {20, 0, 9}, {0, 0, 9}})
    CHECK(Off(wall.outline, corner) < 0.06);
  CHECK(pointcloud::AreaOf(wall) == Approx(20.0 * 9.0 - 21.0).epsilon(0.01));
}

TEST_CASE("A wall and the floor meet along the bottom of the wall", "[pointcloud][face][issue1953]") {
  const ShapeScan scan = Room();
  const auto reader = scan.reader();
  const auto wall = pointcloud::FindFlatFace(scan.nearest({9, 0, 4}), {}, reader);
  const auto floor = pointcloud::FindFlatFace(scan.nearest({9, -5, 0}), {}, reader);
  REQUIRE(wall.ok);
  REQUIRE(floor.ok);
  CHECK(pointcloud::AreaOf(floor) == Approx(240.0).epsilon(0.01));
  // On both sides of the doorway, and not through it.
  const auto lines = pointcloud::WhereFacesMeet(wall, floor, 0.3);
  REQUIRE(lines.size() == 2);
  std::vector<double> ends;
  for (const auto& [from, to] : lines)
    for (const Vec3& p : {from, to}) {
      CHECK(std::hypot(p.y, p.z) < 0.005);
      ends.push_back(p.x);
    }
  std::sort(ends.begin(), ends.end());
  CHECK(ends[0] == Approx(0.0).margin(0.1));
  CHECK(ends[1] == Approx(4.0).margin(0.1));
  CHECK(ends[2] == Approx(7.0).margin(0.1));
  CHECK(ends[3] == Approx(20.0).margin(0.1));
  // Two that are alike do not meet.
  CHECK(pointcloud::WhereFacesMeet(wall, wall, 0.3).empty());
}

TEST_CASE("Faces meet where both are, across the middle of one too", "[pointcloud][face][issue1953]") {
  const auto face = [](const Vec3& normal, std::vector<Vec3> outline) {
    pointcloud::FlatFace f;
    f.ok = true;
    f.at = outline.front();
    f.normal = normal;
    f.outline = std::move(outline);
    return f;
  };
  // A wall that stands in the middle of a floor, which has a notch in it.
  const auto wall = face({0, 1, 0}, {{2, 0, 0.1}, {12, 0, 0.1}, {12, 0, 8}, {2, 0, 8}});
  const auto floor = face({0, 0, 1}, {{0, -5, 0}, {6, -5, 0}, {6, 3, 0}, {8, 3, 0}, {8, -5, 0}, {20, -5, 0}, {20, 5, 0}, {0, 5, 0}});
  for (const auto& lines : {pointcloud::WhereFacesMeet(wall, floor, 0.25), pointcloud::WhereFacesMeet(floor, wall, 0.25)}) {
    REQUIRE(lines.size() == 2);
    double length = 0.0;
    for (const auto& [from, to] : lines) {
      length += std::fabs(to.x - from.x);
      CHECK_FALSE((std::min(from.x, to.x) < 7.0 && std::max(from.x, to.x) > 7.0));
    }
    CHECK(length == Approx(8.0).margin(1e-6));
  }
  // One that ends well above the floor does not meet it.
  CHECK(pointcloud::WhereFacesMeet(face({0, 1, 0}, {{2, 0, 0.5}, {12, 0, 0.5}, {12, 0, 8}, {2, 0, 8}}), floor, 0.25).empty());
}

TEST_CASE("A face that leans a little is squared only within the tolerance", "[pointcloud][face][issue1953]") {
  ShapeScan scan;
  const double lean = 0.02;  // radians, 1.15 degrees
  scan.sheet({3, 5, 1}, {10, 0.1, 0}, {0, std::sin(lean) * 6, std::cos(lean) * 6}, 0.05);
  const auto face = pointcloud::FindFlatFace(scan.nearest({8, 5, 4}), {}, scan.reader());
  REQUIRE(face.ok);
  CHECK(face.outline.size() == 4);
  CHECK(std::fabs(std::asin(face.normal.z)) == Approx(lean).margin(0.0005));
  const auto same = pointcloud::SquareFace(face, 0.5);
  REQUIRE(same.has_value());
  CHECK(same->normal.z == Approx(face.normal.z));
  const auto square = pointcloud::SquareFace(face, 2.0);
  REQUIRE(square.has_value());
  CHECK(square->normal.z == Approx(0.0).margin(1e-12));
  for (std::size_t i = 0; i < 4; ++i) {
    const Vec3 a = ray3d::Sub(square->outline[(i + 1) % 4], square->outline[i]), b = ray3d::Sub(square->outline[(i + 2) % 4], square->outline[(i + 1) % 4]);
    CHECK(ray3d::Dot(ray3d::Normalize(a), ray3d::Normalize(b)) == Approx(0.0).margin(1e-9));
  }
}

TEST_CASE("No flat face is found on a pipe, on loose points or on nothing", "[pointcloud][face][issue1953]") {
  ShapeScan scan;
  for (double z = 0; z < 6; z += 0.02)
    for (double a = 0; a < 6.28; a += 0.08)
      scan.add({0.25 * std::cos(a), 0.25 * std::sin(a), z});
  CHECK_FALSE(pointcloud::FindFlatFace(scan.nearest({0.25, 0, 3}), {}, scan.reader()).ok);
  ShapeScan leaves;
  std::uniform_real_distribution<double> any(-2.0, 2.0);
  for (int i = 0; i < 20'000; ++i)
    leaves.add({any(leaves.rng), any(leaves.rng), any(leaves.rng)});
  CHECK_FALSE(pointcloud::FindFlatFace(leaves.nearest({0, 0, 0}), {}, leaves.reader()).ok);
  CHECK_FALSE(pointcloud::FindFlatFace({0, 0, 0}, {}, [](const Vec3&, double, std::vector<double>*) { return true; }).ok);
}

TEST_CASE("Squaring a face does not depend on where it was clicked", "[pointcloud][face][issue1953]") {
  pointcloud::FlatFace face;
  face.ok = true;
  const double tilt = 0.03;  // a slab 100 long
  const Vec3 along{std::cos(tilt), 0.0, std::sin(tilt)};
  face.normal = {-std::sin(tilt), 0.0, std::cos(tilt)};
  face.outline = {{0, 0, 0}, ray3d::Scale(along, 100.0), ray3d::Add(ray3d::Scale(along, 100.0), {0, 20, 0}), {0, 20, 0}};
  for (const double click : {1.0, 99.0}) {
    face.at = ray3d::Add(ray3d::Scale(along, click), {0, 3, 0});
    const auto square = pointcloud::SquareFace(face, 3.0);
    REQUIRE(square);
    for (const Vec3& p : square->outline)
      CHECK(p.z == Catch::Approx(50.0 * std::sin(tilt)));
  }
}
