// Telling the ground from what stands on it (issue #1953).

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "GoSurvey/PointCloud/GroundFinder.hpp"

namespace {

struct Shot {
  double x, y, z;
  bool ground;
};

/// A site 200 ft square on a 10 % slope with a swell in it, at state plane coordinates: a building 40 x 40 x 18, a tank
/// berm-like mound that is ground, a pipe rack over bare ground, trees, and one shot far under the ground.
std::vector<Shot> Site(double e0, double n0) {
  const auto ground = [](double x, double y) { return 100.0 + 0.10 * x + 1.5 * std::sin(x / 25.0) * std::cos(y / 30.0); };
  std::vector<Shot> out;
  for (double x = 0.0; x <= 200.0; x += 1.0)
    for (double y = 0.0; y <= 200.0; y += 1.0) {
      const double wobble = 0.03 * std::sin(17.0 * x + 29.0 * y);
      const bool roof = x >= 80 && x <= 120 && y >= 60 && y <= 100;
      if (roof) {
        out.push_back({e0 + x, n0 + y, ground(100, 80) + 18.0 + wobble, false});
        continue;
      }
      out.push_back({e0 + x, n0 + y, ground(x, y) + wobble, true});
      if (y >= 150 && y <= 156)
        out.push_back({e0 + x, n0 + y, ground(x, y) + 14.0 + wobble, false});  // pipe rack
      if (std::hypot(x - 40, y - 40) < 8)
        out.push_back({e0 + x, n0 + y, ground(x, y) + 6.0 + 8.0 - std::hypot(x - 40, y - 40), false});  // tree
    }
  for (double z = 1.0; z < 18.0; z += 0.5)
    for (double y = 60; y <= 100; y += 1.0)
      out.push_back({e0 + 79.8, n0 + y, ground(79.8, y) + z, false});  // wall
  out.push_back({e0 + 150.5, n0 + 40.5, 60.0, false});
  return out;
}

pointcloud::GroundFinder Found(const std::vector<Shot>& site, double e0, double n0, const pointcloud::GroundSettings& s) {
  pointcloud::GroundFinder finder(e0, n0, e0 + 200, n0 + 200, 1.0, s);
  for (const Shot& p : site)
    finder.add(p.x, p.y, p.z);
  REQUIRE(finder.finish());
  return finder;
}

}  // namespace

TEST_CASE("GroundFinder keeps a sloping ground and drops what stands on it", "[pointcloud][ground]") {
  for (const double e0 : {0.0, 3'201'000.0}) {
    const std::vector<Shot> site = Site(e0, e0 / 4.0);
    const pointcloud::GroundFinder finder = Found(site, e0, e0 / 4.0, {});
    int ground = 0, groundLost = 0, other = 0, otherKept = 0;
    for (const Shot& p : site) {
      const bool found = finder.isGround(p.x, p.y, p.z);
      (p.ground ? ground : other) += 1;
      groundLost += p.ground && !found ? 1 : 0;
      otherKept += !p.ground && found ? 1 : 0;
    }
    INFO("ground lost " << groundLost << " of " << ground << ", others kept " << otherKept << " of " << other);
    CHECK(groundLost * 100 < ground);  // under 1 %
    CHECK(otherKept == 0);
  }
}

TEST_CASE("GroundFinder takes a building wider than the object size for ground", "[pointcloud][ground]") {
  const std::vector<Shot> site = Site(0, 0);
  pointcloud::GroundSettings small;
  small.objectSize = 15.0;
  const pointcloud::GroundFinder finder = Found(site, 0, 0, small);
  int roofKept = 0;
  for (const Shot& p : site)
    roofKept += !p.ground && p.x >= 90 && p.x <= 110 && p.y >= 70 && p.y <= 90 && finder.isGround(p.x, p.y, p.z) ? 1 : 0;
  CHECK(roofKept > 0);  // what the object size setting is for
}

TEST_CASE("GroundFinder handles a scan with nothing or next to nothing in it", "[pointcloud][ground]") {
  pointcloud::GroundFinder none(0, 0, 10, 10, 1.0, {});
  CHECK_FALSE(none.finish());
  pointcloud::GroundFinder one(5, 5, 5, 5, 0.0, {});
  one.add(5, 5, 12);
  REQUIRE(one.finish());
  CHECK(one.isGround(5, 5, 12));
  CHECK_FALSE(one.isGround(5, 5, 14));
  pointcloud::GroundFinder stopped(0, 0, 10, 10, 1.0, {});
  stopped.add(1, 1, 1);
  CHECK_FALSE(stopped.finish([] { return true; }));
}
