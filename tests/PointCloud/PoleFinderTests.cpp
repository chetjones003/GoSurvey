// Poles, trees and signs found in made-up scans (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "GoSurvey/PointCloud/PoleFinder.hpp"
#include "PointCloud/PoleScan.hpp"

namespace {

using Catch::Approx;
using pointcloud::PoleKind;
using ray3d::Vec3;

pointcloud::ScannedPole Find(const ShapeScan& scan, const Vec3& click) { return pointcloud::FindPole(scan.nearest(click), {}, scan.reader()); }

}  // namespace

TEST_CASE("A leaning utility pole with arms and wires is a pole", "[pointcloud][pole][issue1953]") {
  PoleScan scan;
  scan.sheet({-12, -12, 100}, {24, 0, 0}, {0, 24, 0.0}, 0.15);
  scan.shaft({0, 0, 100}, {0.8, 0, 140}, 0.6, 0.4, 1.7, 0.08);
  scan.sheet({-3.3, 0.4, 136}, {8, 0, 0}, {0, 0, 0.35}, 0.08);  // an arm, on the far side
  for (const double y : {-3.0, 0.4, 3.5})
    scan.sheet({0.7, y, 137}, {0, y < 0 ? -20.0 : 20.0, 1.0}, {0.05, 0, 0}, 0.04);
  const auto pole = Find(scan, {0, -0.6, 105});
  REQUIRE(pole.ok);
  CHECK(pole.kind == PoleKind::Pole);
  CHECK(pole.round);
  CHECK(pole.groundSeen);
  CHECK(pole.foot.z == Approx(100.0).margin(0.02));
  CHECK(std::hypot(pole.foot.x, pole.foot.y) < 0.02);
  CHECK(pole.top.z == Approx(140.0).margin(0.1));
  CHECK(pole.top.x == Approx(0.8).margin(0.03));
  CHECK(pointcloud::RadiusAt(pole, 104.5) == Approx(0.6 - 0.2 * 4.5 / 40.0).margin(0.01));
  CHECK(pointcloud::RadiusAt(pole, 139.0) == Approx(0.405).margin(0.015));
  CHECK_FALSE(pole.panel);
}

TEST_CASE("A tree is told from a pole, with its trunk and crown", "[pointcloud][pole][issue1953]") {
  PoleScan scan;
  scan.sheet({-25, -25, 9}, {50, 0, 2}, {0, 50, 0}, 0.25);  // sloping, 10 at the trunk
  scan.shaft({0, 0, 9.9}, {0, 0.2, 20}, 0.7, 0.55, 2.0, 0.1);
  scan.leaves({0, 0, 26}, 11.0, 9.0, 60'000);
  scan.leaves({21, 0, 26}, 11.0, 9.0, 60'000);  // the next tree touches it
  const auto tree = Find(scan, {0, -0.7, 14});
  REQUIRE(tree.ok);
  CHECK(tree.kind == PoleKind::Tree);
  CHECK(tree.foot.z == Approx(10.0).margin(0.1));
  CHECK(pointcloud::RadiusAt(tree, 14.5) == Approx(0.63).margin(0.03));
  CHECK(tree.crownTop == Approx(35.0).margin(0.4));
  CHECK(tree.crownRadius == Approx(11.0).margin(0.8));
}

TEST_CASE("A tree among others that touch it keeps its own crown and height", "[pointcloud][pole][issue1953]") {
  PoleScan scan;
  scan.sheet({-40, -40, 10}, {80, 0, 0}, {0, 80, 0}, 0.35);
  scan.shaft({0, 0, 10}, {0, 0, 20}, 0.7, 0.55, 2.0, 0.1);
  scan.leaves({0, 0, 26}, 11.0, 9.0, 50'000);
  for (int i = 0; i < 6; ++i)  // taller ones on every side
    scan.leaves({21.0 * std::cos(1.0472 * i), 21.0 * std::sin(1.0472 * i), 28}, 11.0, 11.0, 50'000);
  const auto tree = Find(scan, {0, -0.7, 14});
  REQUIRE(tree.ok);
  CHECK(tree.kind == PoleKind::Tree);
  CHECK(tree.crownRadius == Approx(10.5).margin(1.5));
  CHECK(tree.crownTop == Approx(35.0).margin(0.4));
}

TEST_CASE("Bare branches are measured though it looks like a pole", "[pointcloud][pole][issue1953]") {
  PoleScan scan;
  scan.sheet({-12, -12, 0}, {24, 0, 0}, {0, 24, 0}, 0.2);
  scan.shaft({0, 0, 0}, {0, 0, 14}, 0.6, 0.4, 2.0, 0.08);
  for (const double x : {-6.0, 6.0})
    scan.shaft({0.05 * x, 0, 13}, {x, 0, 24}, 0.2, 0.1, 3.2, 0.08);
  const auto tree = Find(scan, {0, -0.6, 5});
  REQUIRE(tree.ok);
  CHECK(tree.kind == PoleKind::Pole);
  CHECK(tree.crownRadius == Approx(6.0).margin(0.8));
  CHECK(tree.crownTop == Approx(24.0).margin(0.4));
}

TEST_CASE("A sign on a thin square post is found with its plate", "[pointcloud][pole][issue1953]") {
  PoleScan scan;
  scan.sheet({-6, -6, 0}, {12, 0, 0}, {0, 12, 0}, 0.1);
  for (const double side : {-1.0, 1.0}) {
    scan.sheet({-0.08, side * 0.08, 0}, {0.16, 0, 0}, {0, 0, 9.5}, 0.03);
    scan.sheet({side * 0.08, -0.08, 0}, {0, 0.16, 0}, {0, 0, 9.5}, 0.03);
  }
  scan.sheet({-1.25, -0.1, 7}, {2.5, 0, 0}, {0, 0, 2.5}, 0.05);
  const auto sign = Find(scan, {0, -0.08, 4});
  REQUIRE(sign.ok);
  CHECK(sign.kind == PoleKind::Sign);
  CHECK(std::hypot(sign.foot.x, sign.foot.y) < 0.05);
  CHECK(sign.foot.z == Approx(0.0).margin(0.02));
  REQUIRE(sign.panel);
  CHECK(sign.panel->width == Approx(2.5).margin(0.12));
  CHECK(sign.panel->height == Approx(2.5).margin(0.12));
  CHECK(sign.panel->middle.z == Approx(8.25).margin(0.06));
  CHECK(std::fabs(sign.panel->normal.y) > 0.999);
}

TEST_CASE("A round post without ground in the scan ends where it was last seen", "[pointcloud][pole][issue1953]") {
  PoleScan scan;
  scan.shaft({5, 5, 2}, {5, 5, 12}, 0.33, 0.33, 3.2, 0.05);
  const auto pole = Find(scan, {5, 4.67, 6});
  REQUIRE(pole.ok);
  CHECK_FALSE(pole.groundSeen);
  CHECK(pole.foot.z == Approx(2.0).margin(0.5));
  CHECK(pole.top.z == Approx(12.0).margin(0.1));
  CHECK(pointcloud::RadiusAt(pole, 7.0) == Approx(0.33).margin(0.005));
  CHECK(pole.crownRadius == 0.0);
}

TEST_CASE("A post with ground at two heights beside it stands on scanned ground", "[pointcloud][pole][issue1953]") {
  PoleScan scan;  // on a retaining wall, with only a patch of ground on each side
  scan.shaft({0, 0, 6}, {0, 0, 16}, 0.33, 0.33, 3.2, 0.05);
  scan.sheet({1.5, 0.3, 6}, {1, 0, 0}, {0, 0.5, 0}, 0.08);
  scan.sheet({-2.5, -0.8, 3}, {1, 0, 0}, {0, 0.5, 0}, 0.08);
  const auto pole = Find(scan, {0, -0.33, 10});
  REQUIRE(pole.ok);
  CHECK(pole.groundSeen);
  CHECK(pole.foot.z == Approx(6.0).margin(0.05));
}

TEST_CASE("A wall, the ground, a level pipe and a stopped search are not poles", "[pointcloud][pole][issue1953]") {
  PoleScan scan;
  scan.sheet({0, 0, 0}, {20, 0, 0}, {0, 0, 12}, 0.08);
  scan.sheet({0, -20, 0}, {20, 0, 0}, {0, 20, 0}, 0.12);
  scan.shaft({0, -10, 5}, {20, -10, 5}, 0.5, 0.5, 3.2, 0.06);
  CHECK_FALSE(Find(scan, {10, 0, 6}).ok);
  CHECK_FALSE(Find(scan, {10, -5, 0}).ok);
  CHECK_FALSE(Find(scan, {10, -10.5, 5}).ok);
  CHECK_FALSE(pointcloud::FindPole({10, 0, 6}, {}, [](const Vec3&, double, std::vector<double>*) { return false; }).ok);
}
