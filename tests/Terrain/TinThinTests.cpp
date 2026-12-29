// Thinning a dense scan for a surface (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "GoSurvey/Terrain/tinthin.hpp"

namespace {

/// Points one unit apart, at state plane coordinates.
template <class Height>
std::vector<TinInputPoint> Grid(int n, Height height) {
  std::vector<TinInputPoint> out;
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x)
      out.push_back({3'201'000.0 + x, 812'000.0 + y, height(x, y)});
  return out;
}

double Ridge(int x, int) { return x < 50 ? 100.0 + 0.2 * x : 110.0 - 0.3 * (x - 50); }
double Waves(int x, int y) { return 100.0 + 3.0 * std::sin(x / 9.0) * std::cos(y / 11.0); }

}  // namespace

TEST_CASE("The grid sampler gives one of two points a hair apart across a cell's edge", "[tinthin]") {
  PlanGridSampler grid(0.0, 0.0, 4.0, 4.0, 1.0);
  const double at[][3] = {{0.999, 0.5, 5.0}, {1.001, 0.5, 6.0}, {2.5, 1.999, 5.0}, {2.5, 2.001, 5.0}, {3.5, 3.5, 5.0}};
  for (const auto& p : at)
    grid.measure(p[0], p[1], p[2]);
  for (const auto& p : at)
    grid.pick(p[0], p[1], p[2]);
  CHECK(grid.points().size() == 3);
}

TEST_CASE("ThinForTin keeps every point left out within the tolerance", "[terrain][tinthin]") {
  for (const double tolerance : {0.5, 0.1}) {
    const std::vector<TinInputPoint> all = Grid(100, Waves);
    const TinThinResult thin = ThinForTin(all, tolerance, all.size());
    CHECK_FALSE(thin.hitMaxPoints);
    CHECK(thin.worst <= tolerance);
    CHECK(thin.points.size() < all.size() / 2);
    const TinFitReport fit = TinFitOf(thin.points, all);
    CHECK(fit.count > all.size() * 99 / 100);
    CHECK(fit.worst <= tolerance + 1e-6);
    CHECK(fit.average <= fit.worst);
  }
}

TEST_CASE("ThinForTin puts points where the ground bends", "[terrain][tinthin]") {
  const TinThinResult plane = ThinForTin(Grid(100, [](int x, int y) { return 0.1 * x + 0.2 * y; }), 0.05, 100'000);
  const TinThinResult ridge = ThinForTin(Grid(100, Ridge), 0.05, 100'000);
  const TinThinResult waves = ThinForTin(Grid(100, Waves), 0.05, 100'000);
  CHECK(plane.points.size() < 1200);
  CHECK(waves.points.size() > ridge.points.size());
}

TEST_CASE("ThinForTin stops at the most points and says so", "[terrain][tinthin]") {
  const std::vector<TinInputPoint> all = Grid(100, Waves);
  const TinThinResult thin = ThinForTin(all, 0.001, 900);
  CHECK(thin.hitMaxPoints);
  CHECK(thin.points.size() <= 900);
  CHECK(thin.worst > 0.001);
}

TEST_CASE("ThinForTin keeps to the most points when the edge alone has more", "[terrain][tinthin]") {
  std::vector<TinInputPoint> round;
  for (int i = 0; i < 2000; ++i)
    for (const double r : {100.0, 60.0, 20.0}) {
      const double a = i * 3.14159265358979323846 / 1000.0;
      round.push_back({r * std::cos(a), r * std::sin(a), 0.1 * r * std::cos(3.0 * a)});
    }
  const TinThinResult thin = ThinForTin(round, 0.001, 100);
  CHECK(thin.points.size() == 100);
  CHECK(thin.hitMaxPoints);
}

TEST_CASE("ThinForTin does not call it done while the edge is cut short", "[terrain][tinthin]") {
  // Flat, so only the edge needs points.
  const auto disc = [](int around) {
    std::vector<TinInputPoint> out;
    for (int i = 0; i < around; ++i)
      for (const double r : {100.0, 50.0}) {
        const double a = i * 2.0 * 3.14159265358979323846 / around;
        out.push_back({r * std::cos(a), r * std::sin(a), 5.0});
      }
    return out;
  };
  const TinThinResult some = ThinForTin(disc(1000), 0.1, 200);
  CHECK(some.points.size() == 200);
  CHECK(some.hitMaxPoints);
  const std::vector<TinInputPoint> all = disc(130);  // more than half of the most allowed, but there is room
  const TinThinResult whole = ThinForTin(all, 0.1, 200);
  CHECK_FALSE(whole.hitMaxPoints);
  CHECK(TinFitOf(whole.points, all).count >= all.size() - 2);
}

TEST_CASE("ThinForTin copes with too few points and points in a line", "[terrain][tinthin]") {
  CHECK(ThinForTin({}, 0.1, 100).points.empty());
  CHECK(ThinForTin({{0, 0, 1}, {1, 0, 2}}, 0.1, 100).points.size() == 2);
  std::vector<TinInputPoint> line;
  for (int i = 0; i < 50; ++i)
    line.push_back({static_cast<double>(i), 2.0 * i, 0.0});
  CHECK_FALSE(ThinForTin(line, 0.1, 100).points.empty());  // the surface build says why it cannot use them
}

TEST_CASE("PlanGridSampler gives the real point nearest the average of each cell", "[terrain][tinthin]") {
  PlanGridSampler grid(0, 0, 10, 10, 5.0);
  const std::vector<TinInputPoint> shots = {{1, 1, 10.0}, {2, 2, 10.4}, {3, 3, 14.0}, {7, 7, 5.0}};
  for (const TinInputPoint& p : shots)
    grid.measure(p.x, p.y, p.z);
  for (const TinInputPoint& p : shots)
    grid.pick(p.x, p.y, p.z);
  const std::vector<TinInputPoint> picked = grid.points();
  REQUIRE(picked.size() == 2);
  CHECK(picked[0].z == Catch::Approx(10.4));  // the average is 11.47
  CHECK(picked[0].x == Catch::Approx(2.0));
  CHECK(picked[1].z == Catch::Approx(5.0));
}

TEST_CASE("ThinForTin on a million points", "[.][benchmark][tinthin]") {
  const std::vector<TinInputPoint> all = Grid(1000, Waves);
  const TinThinResult thin = ThinForTin(all, 0.02, 100'000);
  WARN("kept " << thin.points.size() << ", worst " << thin.worst);
}
