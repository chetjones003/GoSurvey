// Tanks and vessels found in made-up scans (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "GoSurvey/PointCloud/TankFinder.hpp"
#include "PointCloud/ShapeScan.hpp"

#include <chrono>

namespace {

using Catch::Approx;
using pointcloud::TankEnd;
using ray3d::Add;
using ray3d::Dot;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

constexpr double kPi = 3.14159265358979323846;

/// The shell from \p from to \p to, seen \p seen radians each way from \p side, and its head beyond \p to of some \p depth.
struct TankScan : ShapeScan {
  void tank(const Vec3& from, const Vec3& to, double r, const Vec3& side, double seen, TankEnd end, double depth, double step, double oval = 0.0) {
    const Vec3 w = ray3d::Normalize(Sub(to, from)), u = ray3d::Normalize(Sub(side, Scale(w, Dot(side, w)))), v = ray3d::Cross(w, u);
    std::uniform_real_distribution<double> jitter(-0.3 * step, 0.3 * step);
    const auto at = [&](double t, double radius, double a) {
      return Add(Add(from, Scale(w, t)), Scale(Add(Scale(u, std::cos(a)), Scale(v, std::sin(a))), radius));
    };
    const double length = ray3d::Length(Sub(to, from));
    for (double t = 0.5 * step; t < length; t += step)
      for (double a = -seen; a < seen; a += step / r)
        add(at(t + jitter(rng), r + oval * std::cos(2.0 * a) + noise(rng), a + jitter(rng) / r));
    if (end == TankEnd::Flat && depth < 0.0)
      return;  // not seen
    for (double q = 0.5 * step / r; q < 1.0; q += (end == TankEnd::Elliptical ? std::max(0.1, std::sqrt(1.0 - q * q)) : 1.0) * step / r)
      for (double a = -kPi; a < kPi; a += step / (r * q)) {
        const double h = end == TankEnd::Cone ? depth * (1.0 - q) : end == TankEnd::Elliptical ? depth * std::sqrt(1.0 - q * q) : 0.0;
        add(at(length + h + noise(rng), q * r, a));
      }
  }
};

pointcloud::ScannedTank Find(const ShapeScan& scan, const Vec3& click) { return pointcloud::FindTank(scan.nearest(click), {}, scan.reader()); }

}  // namespace

TEST_CASE("A leaning tank with a cone roof is measured from one side", "[pointcloud][tank][issue1953]") {
  TankScan scan;
  const Vec3 from{100, 50, 20}, to{100.3, 50, 44};
  scan.tank(from, to, 15.0, {0, -1, 0}, 1.4, TankEnd::Cone, 2.5, 0.08);
  scan.sheet({80, 30, 20}, {40, 0, 0}, {0, 5, 0}, 0.1);
  const auto tank = Find(scan, {100, 35, 30});
  REQUIRE(tank.ok);
  CHECK(tank.radius == Approx(15.0).margin(0.03));
  CHECK(ray3d::Length(Sub(tank.from, from)) < 0.2);
  CHECK(ray3d::Length(Sub(tank.to, to)) < 0.2);
  const Vec3 lean = Sub(tank.to, tank.from);
  CHECK(std::atan2(std::hypot(lean.x, lean.y), lean.z) == Approx(std::atan2(0.3, 24.0)).margin(0.002));
  CHECK(tank.heads[1].seen);
  CHECK(tank.heads[1].shape == TankEnd::Cone);
  CHECK(tank.heads[1].depth == Approx(2.5).margin(0.15));
  CHECK_FALSE(tank.heads[0].seen);
  const double shell = kPi * 15.0 * 15.0 * 24.0;
  CHECK(pointcloud::TankVolume(tank).below(100.0) == Approx(shell + kPi * 225.0 * 2.5 / 3.0).epsilon(0.01));
  CHECK(pointcloud::TankVolume(tank).below(32.0) == Approx(0.5 * shell).epsilon(0.01));
  CHECK(pointcloud::TankVolume(tank).below(19.0) == 0.0);
}

TEST_CASE("What closes only like the beginning of a cone is not taken for a head", "[pointcloud][tank]") {
  const double open = GENERATE(0.52, 0.3);  // of the radius
  INFO(open);
  TankScan scan;
  scan.tank({0, 0, 0}, {0, 0, 24}, 15.0, {0, -1, 0}, 1.4, TankEnd::Cone, 2.5, 0.08);
  std::vector<double> left;  // the middle was not seen
  for (std::size_t i = 0; i < scan.xyz.size(); i += 3)
    if (scan.xyz[i + 2] < 23.9 || std::hypot(scan.xyz[i], scan.xyz[i + 1]) > open * 15.0)
      left.insert(left.end(), scan.xyz.begin() + i, scan.xyz.begin() + i + 3);
  scan.xyz = std::move(left);
  const auto tank = Find(scan, {0, -15, 10});
  REQUIRE(tank.ok);
  CHECK(tank.heads[1].seen);
  CHECK(tank.heads[1].notAnEnd);
  CHECK(tank.heads[1].shape == TankEnd::Flat);
  CHECK(tank.heads[1].depth == 0.0);
}

TEST_CASE("A horizontal vessel is found with its dished head", "[pointcloud][tank][issue1953]") {
  TankScan scan;
  scan.tank({0, 0, 8}, {18, 2, 8}, 3.0, {0, -1, 0.5}, 1.6, TankEnd::Elliptical, 1.5, 0.04);
  const auto tank = Find(scan, {9, -2, 8});
  REQUIRE(tank.ok);
  CHECK(tank.radius == Approx(3.0).margin(0.02));
  CHECK(ray3d::Length(Sub(tank.to, tank.from)) == Approx(std::hypot(18.0, 2.0)).margin(0.5));
  const pointcloud::TankHead& head = tank.heads[tank.to.x > tank.from.x ? 1 : 0];
  CHECK(head.seen);
  CHECK(head.shape == TankEnd::Elliptical);
  CHECK(head.depth == Approx(1.5).margin(0.1));
  // Half full at the height of its axis.
  CHECK(pointcloud::TankVolume(tank).below(8.0) == Approx(0.5 * pointcloud::TankVolume(tank).below(20.0)).epsilon(0.02));
  const auto square = pointcloud::SquareTank(tank, 3.0, 3.0);
  CHECK(square.from.z == Approx(square.to.z));
}

TEST_CASE("How far a tank is out of round is measured all round", "[pointcloud][tank][issue1953]") {
  TankScan scan;
  scan.tank({0, 0, 0}, {0, 0, 12}, 6.0, {1, 0, 0}, kPi, TankEnd::Flat, 0.0, 0.06, 0.05);
  const auto tank = Find(scan, {6, 0, 6});
  REQUIRE(tank.ok);
  CHECK(tank.heads[1].shape == TankEnd::Flat);
  CHECK(tank.heads[1].seen);
  double worst = 0.0;
  for (const auto& ring : tank.rings)
    worst = std::max(worst, ring.most - ring.least);
  CHECK(worst == Approx(0.10).margin(0.02));
}

TEST_CASE("Volumes of simple tanks are right", "[pointcloud][tank][issue1953]") {
  pointcloud::ScannedTank tank;
  tank.from = {0, 0, 10};
  tank.to = {0, 0, 20};
  tank.radius = 2.0;
  tank.rings = {{0.0, 2.0, 2.0, 2.0, 1.0}};
  CHECK(pointcloud::TankVolume(tank).below(15.0) == Approx(20.0 * kPi));
  CHECK(pointcloud::TankVolume(tank).below(10.0) == 0.0);
  tank.heads[0] = {true, TankEnd::Elliptical, 2.0};  // half a ball
  CHECK(pointcloud::TankVolume(tank).below(10.0) == Approx(2.0 / 3.0 * kPi * 8.0).epsilon(0.001));
  CHECK(pointcloud::ReachOf(tank)[0] == Approx(8.0));
  tank.to = {10, 0, 10};
  tank.heads[0] = {};
  CHECK(pointcloud::TankVolume(tank).below(10.0) == Approx(20.0 * kPi));
  CHECK(pointcloud::ReachOf(tank)[1] == Approx(12.0));
}

TEST_CASE("The volume of a tank that hardly leans is right at every height", "[pointcloud][tank][issue1953]") {
  pointcloud::ScannedTank tank;
  tank.radius = 25.0;
  tank.rings = {{0.0, 25.0, 25.0, 25.0, 1.0}};
  for (const double lean : {0.0, 1e-7, 0.0003, 0.01, 0.2}) {
    tank.to = {48.0 * std::sin(lean), 0.0, 48.0 * std::cos(lean)};
    INFO(lean);
    // Cut through its whole width, a tank holds as much as a plumb one cut where its axis is.
    for (const double z : {6.0, 13.37, 40.0})
      CHECK(pointcloud::TankVolume(tank).below(z) == Approx(kPi * 625.0 * z / std::cos(lean)).epsilon(0.0005));
    CHECK(pointcloud::TankVolume(tank).below(100.0) == Approx(kPi * 625.0 * 48.0));
  }
}

TEST_CASE("The volume of an uneven shell is right between its rings and in its heads", "[pointcloud][tank][issue1953]") {
  pointcloud::ScannedTank tank;
  tank.to = {0, 0, 10};
  tank.radius = 3.0;
  tank.rings = {{2.0, 3.0, 3.0, 3.0, 1.0}, {6.0, 5.0, 5.0, 5.0, 1.0}, {8.0, 5.0, 5.0, 5.0, 1.0}};
  tank.heads = {pointcloud::TankHead{true, TankEnd::Cone, 1.0}, pointcloud::TankHead{true, TankEnd::Elliptical, 3.0}};
  for (const double z : {-2.0, -0.6, 0.0, 1.0, 3.7, 6.0, 9.0, 10.0, 11.5, 13.0, 20.0}) {
    // Against thin discs.
    double sum = 0.0;
    constexpr int kDiscs = 200000;
    const double step = (std::min(z, 13.0) + 1.0) / kDiscs;
    for (int i = 0; i < kDiscs && step > 0.0; ++i) {
      const double r = pointcloud::RadiusAt(tank, -1.0 + (i + 0.5) * step);
      sum += kPi * r * r * step;
    }
    INFO(z);
    CHECK(pointcloud::TankVolume(tank).below(z) == Approx(sum).epsilon(1e-5).margin(1e-9));
  }
}

TEST_CASE("The volumes of a very long shell are soon there", "[pointcloud][tank][issue1953]") {
  pointcloud::ScannedTank tank;
  tank.to = {6.0, 0, 600};
  tank.radius = 2.0;
  for (int i = 0; i <= 2400; ++i)
    tank.rings.push_back({0.25 * i, 2.0 + 0.01 * (i % 3), 2.0, 2.0, 1.0});
  const auto start = std::chrono::steady_clock::now();
  const pointcloud::TankVolume volume(tank);
  double last = -1.0;
  for (int i = 1; i < 6000; ++i) {
    const double v = volume.below(0.1 * i);
    REQUIRE(v > last);
    last = v;
  }
  // One by one from the start it took minutes.
  CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < 5.0);
}

TEST_CASE("A shell that is off its axis is still round, and one at about 45 degrees is squared to it", "[pointcloud][tank][issue1953]") {
  TankScan scan;  // two courses, the upper 0.08 to the side
  scan.tank({0, 0, 0}, {0, 0, 8}, 5.0, {1, 0, 0}, kPi, TankEnd::Flat, -1.0, 0.06);
  scan.tank({0.08, 0, 8}, {0.08, 0, 16}, 5.0, {1, 0, 0}, kPi, TankEnd::Flat, 0.0, 0.06);
  const auto bowed = Find(scan, {5, 0, 6});
  REQUIRE(bowed.ok);
  for (const auto& ring : bowed.rings)
    CHECK(ring.most - ring.least < 0.04);

  pointcloud::ScannedTank tank;
  tank.to = {10.0, 0.0, 10.2};
  tank.radius = 2.0;
  const auto square = pointcloud::SquareTank(tank, 3.0, 2.0);
  CHECK(square.to.x - square.from.x == Approx(square.to.z - square.from.z));
  CHECK(ray3d::Length(Sub(Add(square.from, square.to), Add(tank.from, tank.to))) < 1e-9);
}

TEST_CASE("A wall, a box and a pipe rack are not tanks", "[pointcloud][tank][issue1953]") {
  ShapeScan box;
  box.sheet({0, 0, 0}, {12, 0, 0}, {0, 0, 9}, 0.05);
  box.sheet({12, 0, 0}, {0, 12, 0}, {0, 0, 9}, 0.05);
  CHECK_FALSE(Find(box, {6, 0, 4}).ok);
  CHECK_FALSE(pointcloud::FindTank({0, 0, 0}, {}, [](const Vec3&, double, std::vector<double>*) { return true; }).ok);
}
