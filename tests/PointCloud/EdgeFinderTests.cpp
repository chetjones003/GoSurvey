// Curbs and other edges followed in made-up scans (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "GoSurvey/PointCloud/EdgeFinder.hpp"
#include "PointCloud/ShapeScan.hpp"

#include <algorithm>
#include <functional>

namespace {

using Catch::Approx;
using ray3d::Vec3;

/// Ground where \p inside says how far a place is within the edge (negative: outside). Inside it is \p step higher, over a
/// face 0.08 wide, and all of it slopes.
ShapeScan Ground(double x0, double y0, double x1, double y1, double step, double spacing, const std::function<double(double, double)>& inside) {
  ShapeScan scan;
  std::normal_distribution<double> noise(0.0, 0.006);
  std::uniform_real_distribution<double> jitter(-0.4 * spacing, 0.4 * spacing);
  for (double x = x0; x < x1; x += spacing)
    for (double y = y0; y < y1; y += spacing) {
      const double px = x + jitter(scan.rng), py = y + jitter(scan.rng), in = inside(px, py);
      const double up = step * std::clamp(in / 0.08 + 0.5, 0.0, 1.0);
      scan.add({px, py, 100.0 + 0.02 * px + 0.01 * py + up + noise(scan.rng)});
    }
  // The face has as many points as the ground.
  for (double x = x0; x < x1; x += 0.25 * spacing)
    for (double y = y0; y < y1; y += 0.25 * spacing)
      if (const double in = inside(x, y); std::fabs(in) < 0.04)
        scan.add({x, y, 100.0 + 0.02 * x + 0.01 * y + step * (in / 0.08 + 0.5) + noise(scan.rng)});
  return scan;
}

pointcloud::ScannedEdge Find(const ShapeScan& scan, const Vec3& click, const pointcloud::EdgeSettings& settings = {}) {
  return pointcloud::FindEdge(scan.nearest(click), settings, scan.reader());
}
double LengthOf(const std::vector<Vec3>& line) {
  double length = 0.0;
  for (std::size_t i = 1; i < line.size(); ++i)
    length += ray3d::Length(ray3d::Sub(line[i], line[i - 1]));
  return length;
}

}  // namespace

TEST_CASE("A curb is followed to both ends, past a gap, with its top and flow line", "[pointcloud][edge][issue1953]") {
  ShapeScan scan = Ground(0, -3, 40, 3, 0.5, 0.05, [](double x, double y) { return y - 0.1 * x + 2.0; });
  std::vector<double> left;
  for (std::size_t i = 0; i < scan.xyz.size(); i += 3)
    if (scan.xyz[i] < 25.0 || scan.xyz[i] > 27.0)
      left.insert(left.end(), {scan.xyz[i], scan.xyz[i + 1], scan.xyz[i + 2]});
  scan.xyz = left;
  const auto edge = Find(scan, {10, -1, 100.4});
  REQUIRE(edge.ok);
  CHECK(edge.step);
  CHECK_FALSE(edge.closed);
  CHECK(edge.height == Approx(0.5).margin(0.03));
  CHECK(LengthOf(edge.top) == Approx(40.0 * std::hypot(1.0, 0.1)).margin(1.2));
  for (const Vec3& p : edge.top) {
    CHECK(std::fabs(p.y - 0.1 * p.x + 2.0) < 0.09);
    CHECK(p.z == Approx(100.5 + 0.02 * p.x + 0.01 * p.y).margin(0.03));
  }
  for (const Vec3& p : edge.bottom)
    CHECK(p.z == Approx(100.0 + 0.02 * p.x + 0.01 * p.y).margin(0.03));
  const auto straight = pointcloud::StraightenLine(edge.top, false, 0.1);
  CHECK(straight.size() == 2);
}

TEST_CASE("A curb turns a sharp corner", "[pointcloud][edge][issue1953]") {
  const ShapeScan scan = Ground(-10, -10, 4, 4, 0.5, 0.05, [](double x, double y) { return std::max(x, y); });
  const auto edge = Find(scan, {0, -6, 100.2});
  REQUIRE(edge.ok);
  const auto line = pointcloud::SimplifyLine(edge.top, false, 0.05);
  double nearest = 1e9;
  for (const Vec3& p : line)
    nearest = std::min(nearest, std::hypot(p.x, p.y));
  CHECK(nearest < 0.12);
  CHECK(LengthOf(line) == Approx(20.0).margin(1.2));
  CHECK(line.size() <= 5);
}

TEST_CASE("The curb of an island closes", "[pointcloud][edge][issue1953]") {
  // 12 by 6 with corners rounded to 2.5.
  const ShapeScan scan = Ground(-9, -6, 9, 6, 0.5, 0.05, [](double x, double y) {
    const double dx = std::max(0.0, std::fabs(x) - 3.5), dy = std::max(0.0, std::fabs(y) - 0.5);
    return 2.5 - std::hypot(dx, dy);
  });
  const auto edge = Find(scan, {0, 3, 100.2});
  REQUIRE(edge.ok);
  CHECK(edge.closed);
  const auto line = pointcloud::SimplifyLine(edge.bottom, true, 0.03);
  double worst = 0.0;
  for (const Vec3& p : edge.bottom) {
    const double dx = std::max(0.0, std::fabs(p.x) - 3.5), dy = std::max(0.0, std::fabs(p.y) - 0.5);
    worst = std::max(worst, std::fabs(2.5 - std::hypot(dx, dy)));
    CHECK(pointcloud::DistanceToLine(line, true, p) < 0.031);
  }
  CHECK(worst < 0.12);
  CHECK(line.size() < edge.bottom.size());
}

TEST_CASE("A straightened line passes every point within the tolerance", "[pointcloud][edge][issue1953]") {
  // The best straight for these is near y = 0.7 and passes the low one by 1.6.
  std::vector<Vec3> dip;
  for (int x = 0; x <= 10; ++x)
    dip.push_back({static_cast<double>(x), x == 0 || x == 10 ? 0.0 : x == 5 ? -0.9 : 0.9, 0.0});
  std::vector<Vec3> winding;
  ShapeScan random;
  std::uniform_real_distribution<double> off(-0.3, 0.3);
  for (double x = 0; x < 200; x += 0.5)
    winding.push_back({x, 8.0 * std::sin(0.1 * x) + off(random.rng), off(random.rng)});
  std::vector<Vec3> loop;
  for (double a = 0; a < 6.28; a += 0.02)
    loop.push_back({30.0 * std::cos(a) + off(random.rng), 12.0 * std::sin(a) + off(random.rng), 0.0});
  for (const auto& [line, closed] : std::vector<std::pair<std::vector<Vec3>, bool>>{{dip, false}, {winding, false}, {loop, true}})
    for (const double within : {0.35, 0.5, 1.0, 2.0}) {
      INFO(line.size() << " within " << within);
      const auto straight = pointcloud::StraightenLine(line, closed, within);
      CHECK(straight.size() <= pointcloud::SimplifyLine(line, closed, within).size());
      double worst = 0.0;
      for (const Vec3& p : line)
        worst = std::max(worst, pointcloud::DistanceToLine(straight, closed, p));
      CHECK(worst <= within + 1e-9);
    }
}

TEST_CASE("A loop smaller than the tolerance still goes round", "[pointcloud][edge][issue1953]") {
  std::vector<Vec3> square, triangle{{0, 0, 0}, {1, 0, 0}, {0.4, 0.5, 0}};
  for (const auto& [from, way] : std::vector<std::pair<Vec3, Vec3>>{{{0, 0, 0}, {1, 0, 0}}, {{1, 0, 0}, {0, 1, 0}}, {{1, 1, 0}, {-1, 0, 0}}, {{0, 1, 0}, {0, -1, 0}}})
    for (int i = 0; i < 4; ++i)
      square.push_back({from.x + 0.25 * i * way.x, from.y + 0.25 * i * way.y, 0.0});
  const auto area = [](const std::vector<Vec3>& loop) {
    double twice = 0.0;
    for (std::size_t i = 0; i < loop.size(); ++i)
      twice += loop[i].x * loop[(i + 1) % loop.size()].y - loop[(i + 1) % loop.size()].x * loop[i].y;
    return 0.5 * std::fabs(twice);
  };
  for (const auto& line : {pointcloud::SimplifyLine(square, true, 2.0), pointcloud::StraightenLine(square, true, 2.0)}) {
    CHECK(line.size() == 4);
    CHECK(area(line) == Approx(1.0).margin(0.1));
  }
  for (const auto& line : {pointcloud::SimplifyLine(triangle, true, 2.0), pointcloud::StraightenLine(triangle, true, 2.0)}) {
    CHECK(line.size() == 3);
    CHECK(area(line) == Approx(0.25).margin(0.01));
  }
}

TEST_CASE("A break in the slope is an edge without a step, in a thin scan too", "[pointcloud][edge][issue1953]") {
  for (const double spacing : {0.05, 0.2}) {
    ShapeScan scan;
    std::normal_distribution<double> noise(0.0, 0.005);
    std::uniform_real_distribution<double> jitter(-0.4 * spacing, 0.4 * spacing);
    for (double x = 0; x < 30; x += spacing)
      for (double y = -5; y < 5; y += spacing) {
        const double py = y + jitter(scan.rng);
        scan.add({x + jitter(scan.rng), py, 50.0 + (py > 0 ? 0.3 * py : -0.02 * py) + noise(scan.rng)});
      }
    INFO(spacing);
    const auto edge = Find(scan, {15, 0.1, 50});
    REQUIRE(edge.ok);
    CHECK_FALSE(edge.step);
    CHECK(LengthOf(edge.top) > 26.0);
    for (const Vec3& p : edge.top)
      CHECK(std::fabs(p.y) < 0.1);
  }
}

TEST_CASE("Flat ground has no edge", "[pointcloud][edge][issue1953]") {
  const ShapeScan scan = Ground(0, 0, 10, 10, 0.0, 0.05, [](double, double) { return 1.0; });
  CHECK_FALSE(Find(scan, {5, 5, 100}).ok);
  CHECK_FALSE(pointcloud::FindEdge({0, 0, 0}, {}, [](const Vec3&, double, std::vector<double>*) { return true; }).ok);
}
