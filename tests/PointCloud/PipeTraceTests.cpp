// Following a scanned pipe (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#include "PointCloud/PipeScan.hpp"

using Catch::Approx;
using pipetrace::Trace;
using ray3d::Add;
using ray3d::Cross;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

namespace {

/// The trace may run either way.
void CheckRoute(const Trace& t, std::vector<Vec3> route, double within) {
  REQUIRE(t.ok);
  for (const Vec3& p : t.route)
    UNSCOPED_INFO(p.x << ", " << p.y << ", " << p.z);
  REQUIRE(t.route.size() == route.size());
  if (Length(Sub(t.route.front(), route.front())) > Length(Sub(t.route.front(), route.back())))
    std::reverse(route.begin(), route.end());
  for (std::size_t i = 0; i < route.size(); ++i) {
    INFO("corner " << i << ": " << t.route[i].x << ", " << t.route[i].y << ", " << t.route[i].z);
    CHECK(Length(Sub(t.route[i], route[i])) < within);
  }
}

}  // namespace

TEST_CASE("A straight pipe is traced from end to end at its own size", "[pointcloud][pipetrace]") {
  for (const double r : {0.055, 0.1875, 0.53}) {
    INFO(r);
    PipeScan scan;
    const std::vector<Vec3> route{{100.0, 50.0, 10.0}, {112.0, 55.0, 10.4}};
    scan.pipe(route, r, 1.0);
    const Trace t = scan.trace({106.0, 52.0, 10.4});
    CheckRoute(t, route, 0.04);
    CHECK(t.radius == Approx(r).margin(0.003));
    CHECK(t.bendRadius == 0.0);
    CHECK(t.collars.empty());
  }
}

TEST_CASE("The piece of a pipe under the cursor is found among other things", "[pointcloud][pipetrace]") {
  for (const double r : {0.19, 0.53}) {
    INFO(r);
    PipeScan scan;
    scan.pipe({{-5, 0, 5}, {5, 0, 5}}, r, 1.0);
    scan.pipe({{1.0, -4, 5.0 - r - 0.3}, {1.0, 4, 5.0 - r - 0.3}}, 0.25, 1.0);  // one crossing under it
    for (double x = -3; x < 3; x += 0.03)                                       // and a floor
      for (double y = -3; y < 3; y += 0.03)
        scan.add({x, y, 4.0});
    const Vec3 at = scan.nearest({0.0, -0.5 * r, 5.0 + r});
    std::vector<double> close;
    for (std::size_t i = 0; i < scan.xyz.size(); i += 3)
      if (const Vec3 p{scan.xyz[i], scan.xyz[i + 1], scan.xyz[i + 2]}; Length(Sub(p, at)) <= 2.0)
        close.insert(close.end(), {p.x, p.y, p.z});
    const pipetrace::Piece piece = pipetrace::PieceOfPipe(at, 2.0, close);
    REQUIRE(piece.ok);
    CHECK(piece.radius == Approx(r).margin(0.005));
    for (const Vec3& end : {piece.from, piece.to}) {
      CHECK(std::hypot(end.y, end.z - 5.0) < 0.02);
      CHECK(std::fabs(end.x) > 1.5);
      CHECK(std::fabs(end.x) < 2.1);
    }
  }
}

TEST_CASE("A floor is no piece of a pipe", "[pointcloud][pipetrace]") {
  std::vector<double> xyz;
  for (double x = -2; x < 2; x += 0.03)
    for (double y = -2; y < 2; y += 0.03)
      xyz.insert(xyz.end(), {x, y, 0.003 * std::sin(40 * x + 17 * y)});
  CHECK_FALSE(pipetrace::PieceOfPipe({0, 0, 0}, 2.0, xyz).ok);
  CHECK_FALSE(pipetrace::PieceOfPipe({0, 0, 0}, 2.0, {}).ok);
}

TEST_CASE("A pipe is followed through its bends, whatever their angle", "[pointcloud][pipetrace]") {
  PipeScan scan;
  const std::vector<Vec3> route{{0, 0, 5}, {10, 0, 5}, {10, 0, 12}, {14, 3, 12}, {22, 3.5, 12}};
  scan.pipe(route, 0.1875, 0.5);
  const Trace t = scan.trace({5.0, 0.0, 5.2});
  CheckRoute(t, route, 0.04);
  CHECK(t.radius == Approx(0.1875).margin(0.003));
  CHECK(t.bendRadius == Approx(0.5).margin(0.06));
}

TEST_CASE("Two elbows with hardly any pipe between them are two corners", "[pointcloud][pipetrace]") {
  PipeScan scan;
  const std::vector<Vec3> route{{0, 0, 5}, {8, 0, 5}, {8, 0, 6.1}, {15, 0, 6.1}};
  scan.pipe(route, 0.1875, 0.5);
  CheckRoute(scan.trace({3.0, 0.0, 5.2}), route, 0.08);
}

TEST_CASE("A hidden piece is bridged, but not to a pipe that is not in line", "[pointcloud][pipetrace]") {
  PipeScan scan;
  scan.pipe({{0, 0, 5}, {20, 0, 5}}, 0.1875, 0.5);
  scan.cut({8.0, 0.0, 5.0}, 1.0);
  CheckRoute(scan.trace({3.0, 0.0, 5.2}), {{0, 0, 5}, {20, 0, 5}}, 0.04);
  scan.cut({15.0, 0.0, 5.0}, 2.0);  // longer than the longest gap
  CheckRoute(scan.trace({3.0, 0.0, 5.2}), {{0, 0, 5}, {13, 0, 5}}, 0.08);

  PipeScan two;
  two.pipe({{0, 0, 5}, {8, 0, 5}}, 0.1875, 0.5);
  two.pipe({{9.5, 0.15, 5}, {20, 0.15, 5}}, 0.1875, 0.5);
  CheckRoute(two.trace({3.0, 0.0, 5.2}), {{0, 0, 5}, {8, 0, 5}}, 0.05);
}

TEST_CASE("Tees, supports, walls and a noisy scan do not lead it astray", "[pointcloud][pipetrace]") {
  PipeScan scan;
  scan.noise = std::normal_distribution<double>{0.0, 0.012};
  const std::vector<Vec3> route{{0, 0, 5}, {10, 0, 5}, {10, 9, 5}, {10, 9, 12}};
  scan.pipe(route, 0.1875, 0.5);
  scan.pipe({{4.0, 0.0, 5.0}, {4.0, 6.0, 5.0}}, 0.1875, 0.5);  // a branch as large as the pipe
  scan.pipe({{0.0, -0.39, 5.0}, {8.0, -0.39, 5.0}}, 0.1875, 0.5);  // one that touches it
  for (double y = -1.0; y < 1.0; y += 0.02)  // a beam it rests on
    for (double x = 6.0; x < 6.5; x += 0.02)
      scan.add({x, y, 5.0 - 0.1875 + scan.noise(scan.rng)});
  for (double y = -1.0; y < 9.0; y += 0.03)  // a wall close behind the riser
    for (double z = 3.0; z < 13.0; z += 0.03)
      scan.add({10.25 + scan.noise(scan.rng), y, z});
  const Trace t = scan.trace({2.0, 0.0, 5.2});
  CheckRoute(t, route, 0.1);
  CHECK(t.radius == Approx(0.1875).margin(0.006));
}

TEST_CASE("Flanges are found on the pipe, and a neighbour is not taken for one", "[pointcloud][pipetrace]") {
  PipeScan scan;
  const std::vector<Vec3> route{{0, 0, 5}, {20, 0, 5}};
  scan.pipe(route, 0.1875, 0.5);
  scan.pipe({{0, 0.6, 5}, {20, 0.6, 5}}, 0.1875, 0.5);
  scan.collar({9.0, 0, 5}, {9.2, 0, 5}, 0.19, 0.375);
  const Trace t = scan.trace({3.0, 0.0, 5.2});
  CheckRoute(t, route, 0.04);
  REQUIRE(t.collars.size() == 1);
  CHECK(t.collars.front().radius == Approx(0.375).margin(0.02));
  CHECK(0.5 * (t.collars.front().from.x + t.collars.front().to.x) == Approx(9.1).margin(0.04));
  // Clicked on the flange itself.
  CheckRoute(scan.trace({9.1, 0.0, 5.4}), route, 0.04);
}

TEST_CASE("Nothing is traced where there is no pipe", "[pointcloud][pipetrace]") {
  PipeScan wall;
  for (double x = 0; x < 4; x += 0.03)
    for (double z = 0; z < 4; z += 0.03)
      wall.add({x, wall.noise(wall.rng), z});
  CHECK_FALSE(wall.trace({2, 0, 2}).ok);
  CHECK_FALSE(pipetrace::TracePipe({0, 0, 0}, {}, [](const Vec3&, double, std::vector<double>*) { return true; }).ok);
  // Stopped part of the way.
  PipeScan scan;
  scan.pipe({{0, 0, 5}, {20, 0, 5}}, 0.1875, 0.5);
  int calls = 0;
  CHECK_FALSE(pipetrace::TracePipe({3.0, 0.0, 5.1875}, {}, [&](const Vec3& c, double r, std::vector<double>* out) {
                for (std::size_t i = 0; i < scan.xyz.size(); i += 3)
                  if (const Vec3 p{scan.xyz[i], scan.xyz[i + 1], scan.xyz[i + 2]}; Length(Sub(p, c)) <= r)
                    out->insert(out->end(), {p.x, p.y, p.z});
                return ++calls < 30;
              }).ok);
}

TEST_CASE("A nozzle's short neck is enough to find its flange", "[pointcloud][pipetrace]") {
  PipeScan scan;
  scan.towards = {1.0, 0.7, 0.6};
  SECTION("seen from one side") {}
  SECTION("seen from all sides") { scan.seen = 3.14; }
  scan.pipe({{2.4, 0, 5}, {3.6, 0, 5}}, 0.1875, 0.5);
  scan.collar({3.57, 0, 5}, {3.67, 0, 5}, 0.1875, 0.375);
  for (double a = -0.8 * scan.seen; a < 0.8 * scan.seen; a += 0.012)  // the vessel it stands on
    for (double z = 0.0; z < 9.0; z += 0.03)
      scan.add({(2.5 + scan.noise(scan.rng)) * std::cos(a), (2.5 + scan.noise(scan.rng)) * std::sin(a), z});
  for (const Vec3& at : {Vec3{3.3, 0.05, 5.19}, Vec3{3.62, 0.1, 5.4}, Vec3{3.68, 0.2, 5.1}}) {
    INFO(at.x);
    const Trace t = scan.trace(at);
    REQUIRE(t.ok);
    CHECK(t.radius == Approx(0.1875).margin(0.008));
    REQUIRE(t.collars.size() == 1);
    CHECK(t.collars.front().radius == Approx(0.375).margin(0.02));
  }
}

TEST_CASE("The rim of a flange is not a pipe bent round", "[pointcloud][pipetrace]") {
  PipeScan scan;
  SECTION("seen from one side") {}
  SECTION("seen from all sides") { scan.seen = 3.14; }
  scan.collar({0, 0, 5}, {0.1, 0, 5}, 0.1875, 0.375);
  scan.collar({9, 0, 5}, {9.2, 0, 5}, 0.5, 1.0);
  for (const Vec3& at : {Vec3{0.05, -0.1, 5.36}, Vec3{0.05, -0.3, 5.2}, Vec3{0.1, -0.1, 5.3}, Vec3{9.1, -0.3, 5.95}, Vec3{9.0, -0.5, 5.7}}) {
    INFO(at.x << " " << at.y);
    CHECK_FALSE(scan.trace(at).ok);
  }
}
