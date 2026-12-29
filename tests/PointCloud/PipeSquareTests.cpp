// Squaring up a scanned pipe's route (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#include "GoSurvey/PointCloud/PipeSquare.hpp"

using Catch::Approx;
using ray3d::Vec3;

namespace {
double Between(const Vec3& a, const Vec3& b) { return ray3d::Length(ray3d::Sub(a, b)); }
}  // namespace

TEST_CASE("A route a little off is squared up close to where it was", "[pointcloud][pipesquare]") {
  // 30 degrees off north all of it, as plants are.
  const double c = std::cos(0.5235987755982988), s = std::sin(0.5235987755982988);
  const std::vector<Vec3> route{{0, 0, 5.02}, {20 * c, 20 * s, 4.98}, {20 * c + 0.05, 20 * s - 0.03, 12},
                                {20 * c - 8 * s, 20 * s + 8 * c + 0.06, 12.03}, {28 * c - 16 * s, 28 * s + 16 * c, 12.0}};
  std::vector<Vec3> square;
  REQUIRE(pipesquare::SquareUp(route, 3.0, &square));
  REQUIRE(square.size() == route.size());
  for (std::size_t i = 0; i < route.size(); ++i)
    CHECK(Between(route[i], square[i]) < 0.08);
  CHECK(square[0].z == Approx(square[1].z).margin(1e-9));
  CHECK(square[1].x == Approx(square[2].x).margin(1e-9));
  CHECK(square[1].y == Approx(square[2].y).margin(1e-9));
  const auto was = pipesquare::MeasureOffSquare(route, 3.0), now = pipesquare::MeasureOffSquare(square, 3.0);
  CHECK(was.level.count == 3);
  CHECK(was.plumb.count == 1);
  CHECK(was.bends.count == 3);
  CHECK(was.level.degrees > 0.1);
  CHECK(was.plumb.degrees == Approx(0.476).margin(0.01));
  CHECK(now.level.degrees < 1e-6);
  CHECK(now.plumb.degrees < 1e-6);
  CHECK(now.bends.degrees < 1e-6);
}

TEST_CASE("What is meant to slope is left sloping", "[pointcloud][pipesquare]") {
  const std::vector<Vec3> route{{0, 0, 10}, {20, 0, 10}, {30, 0, 8}};
  std::vector<Vec3> square;
  REQUIRE(pipesquare::SquareUp(route, 3.0, &square));
  REQUIRE(square.size() == 3);
  CHECK(square[2].z == Approx(8.0).margin(1e-9));
  const auto off = pipesquare::MeasureOffSquare(route, 3.0);
  CHECK(off.level.count == 1);
  CHECK(off.sloped.count == 1);
  CHECK(off.oddBends.count == 1);
  CHECK(off.sloped.degrees == Approx(11.31).margin(0.01));
  CHECK(off.oddBends.degrees == Approx(33.69).margin(0.01));
  // A joint that is a little out of line is no bend.
  const auto joint = pipesquare::MeasureOffSquare({{0, 0, 10}, {20, 0, 10}, {40, 0.2, 10}}, 3.0);
  CHECK(joint.oddBends.count == 0);
  CHECK(joint.slight.count == 1);
  CHECK(joint.slight.degrees == Approx(0.573).margin(0.001));
}

TEST_CASE("A 45 degree slope and a square bend after an odd one are squared up too", "[pointcloud][pipesquare]") {
  const auto at = [](double degrees) { return Vec3{std::cos(degrees * 0.017453292519943295), std::sin(degrees * 0.017453292519943295), 0.0}; };
  const auto turned = [](const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 in = ray3d::Sub(b, a), out = ray3d::Sub(c, b);
    return std::atan2(ray3d::Length(ray3d::Cross(in, out)), ray3d::Dot(in, out)) / 0.017453292519943295;
  };
  // Level at 0, 22.5 and 113 degrees, both ways round; then down at 44.
  std::vector<Vec3> route{{0, 0, 9}};
  route.push_back(ray3d::Add(route.back(), ray3d::Scale(at(0.0), 20.0)));
  route.push_back(ray3d::Add(route.back(), ray3d::Scale(at(22.5), 10.0)));
  route.push_back(ray3d::Add(route.back(), ray3d::Scale(at(113.0), 10.0)));
  std::vector<Vec3> square;
  for (int way = 0; way < 2; ++way) {
    REQUIRE(pipesquare::SquareUp(route, 3.0, &square));
    REQUIRE(square.size() == 4);
    const bool back = way == 1;
    CHECK(turned(square[back ? 0 : 1], square[back ? 1 : 2], square[back ? 2 : 3]) == Approx(90.0).margin(1e-6));
    CHECK(turned(square[back ? 1 : 0], square[back ? 2 : 1], square[back ? 3 : 2]) == Approx(22.5).margin(0.1));
    std::reverse(route.begin(), route.end());
  }
  const std::vector<Vec3> down{{0, 0, 9}, {10, 0, 9}, {15, 0, 9 - 5 * 0.96569}};
  CHECK(pipesquare::MeasureOffSquare(down, 3.0).diagonal.count == 1);
  CHECK(pipesquare::MeasureOffSquare(down, 3.0).sloped.count == 0);
  REQUIRE(pipesquare::SquareUp(down, 3.0, &square));
  CHECK(turned(square[0], square[1], square[2]) == Approx(45.0).margin(1e-6));
}

TEST_CASE("A corner that turns no more is left out; a route that folds up is refused", "[pointcloud][pipesquare]") {
  std::vector<Vec3> square;
  REQUIRE(pipesquare::SquareUp({{0, 0, 0}, {10, 0.1, 0}, {20, 0, 0}}, 3.0, &square));
  CHECK(square.size() == 2);
  const std::vector<Vec3> untouched = square;
  CHECK_FALSE(pipesquare::SquareUp({{0, 0, 0}}, 3.0, &square));
  CHECK_FALSE(pipesquare::SquareUp({}, 3.0, &square));
  CHECK(square.size() == untouched.size());
  // A plumb pipe has no heading to go by.
  REQUIRE(pipesquare::SquareUp({{5, 5, 0}, {5.02, 5, 10}}, 3.0, &square));
  CHECK(square[0].x == Approx(5.01));
  CHECK(square[1].x == Approx(5.01));
}
