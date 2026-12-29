// Issue #1783 / ADR-0019: the measures Grading Optimization's rules judge an answer by, each against a hand-computed
// value on a known plane or point set.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Terrain/gradingrules.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

using Catch::Approx;
using namespace GoSurvey::Terrain;

namespace {

/// Two triangles over the square (0,0)-(10,10) on the plane z = 100 + 0.02 x + 0.01 y.
struct PlaneTin {
  std::vector<double> verts{0, 0, 100, 10, 0, 100.2, 10, 10, 100.3, 0, 10, 100.1};
  std::vector<std::uint32_t> indices{0, 1, 2, 0, 2, 3};
};

}  // namespace

TEST_CASE("Grading rule verdict counts excess within tolerance as met", "[terrain][grading-rules]") {
  CHECK(JudgeGradingRule(-1.0, 0.0).met);
  CHECK(JudgeGradingRule(-1.0, 0.0).excess == 0.0);
  CHECK(JudgeGradingRule(0.004, 0.005).met);
  const GradingRuleVerdict over = JudgeGradingRule(0.25, 0.005);
  CHECK_FALSE(over.met);
  CHECK(over.excess == Approx(0.25));
}

TEST_CASE("Triangle slope range of a plane is its one slope", "[terrain][grading-rules]") {
  const PlaneTin tin;
  const auto range = TriangleSlopeRange(tin.verts, tin.indices, {0, 1});
  REQUIRE(range);
  const double pct = std::hypot(0.02, 0.01) * 100.0;
  CHECK(range->flattestPct == Approx(pct));
  CHECK(range->steepestPct == Approx(pct));
  CHECK_FALSE(TriangleSlopeRange(tin.verts, tin.indices, {}));
  CHECK_FALSE(TriangleSlopeRange(tin.verts, tin.indices, {7}));  // no such triangle
}

TEST_CASE("Plane fit recovers a known plane and refuses a line", "[terrain][grading-rules]") {
  const PlaneTin tin;
  const auto plane = FitGradingPlane(tin.verts);
  REQUIRE(plane);
  CHECK(plane->cx == Approx(5.0));
  CHECK(plane->cy == Approx(5.0));
  CHECK(plane->z0 == Approx(100.15));
  CHECK(plane->sx == Approx(0.02));
  CHECK(plane->sy == Approx(0.01));
  CHECK_FALSE(FitGradingPlane({0, 0, 1, 1, 1, 2, 2, 2, 3}));  // all on one line in plan
  CHECK_FALSE(FitGradingPlane({0, 0, 1, 1, 0, 2}));
}

TEST_CASE("Fall angle measures the downhill way against the way to the point", "[terrain][grading-rules]") {
  // Rising to the east (sx > 0) falls to the west.
  const auto west = FallAngleOffDeg(0.05, 0.0, 0.0, 0.0, -10.0, 0.0, 1e-4);
  REQUIRE(west);
  CHECK(*west == Approx(0.0).margin(1e-9));
  const auto south = FallAngleOffDeg(0.05, 0.0, 0.0, 0.0, 0.0, -10.0, 1e-4);
  REQUIRE(south);
  CHECK(*south == Approx(90.0));
  const auto east = FallAngleOffDeg(0.05, 0.0, 0.0, 0.0, 10.0, 0.0, 1e-4);
  REQUIRE(east);
  CHECK(*east == Approx(180.0));
  CHECK_FALSE(FallAngleOffDeg(0.0, 0.0, 0.0, 0.0, 10.0, 0.0, 1e-4));    // flat
  CHECK_FALSE(FallAngleOffDeg(0.05, 0.0, 3.0, 4.0, 3.0, 4.0, 1e-4));    // the point is the centre
  // The way it falls, counter-clockwise from +x and never negative.
  CHECK(FallDirectionDeg(0.05, 0.0) == Approx(180.0));
  CHECK(FallDirectionDeg(0.0, 0.05) == Approx(270.0));
  CHECK(FallDirectionDeg(-0.05, -0.05) == Approx(45.0));
}

TEST_CASE("Closest vertical gap is measured at the nearest pair in plan", "[terrain][grading-rules]") {
  const std::vector<double> lower{0, 0, 100, 50, 0, 90};
  const std::vector<double> upper{51, 1, 95, 200, 0, 0};
  const auto gap = ClosestVerticalGapFt(lower, upper);
  REQUIRE(gap);
  CHECK(*gap == Approx(5.0));  // (50,0,90) and (51,1,95)
  CHECK_FALSE(ClosestVerticalGapFt({}, upper));
}

TEST_CASE("Deepest cut or fill skips vertices off the ground", "[terrain][grading-rules]") {
  const PlaneTin tin;
  const TinSurfaceQuery ground(tin.verts, tin.indices);
  // On the plane at (5,5) the ground is 100.15; (50,50) is off it.
  const auto deepest = DeepestCutOrFillFt({5, 5, 102.15, 2, 2, 99.0, 50, 50, 0.0}, ground);
  REQUIRE(deepest);
  CHECK(*deepest == Approx(2.0));
  CHECK_FALSE(DeepestCutOrFillFt({50, 50, 0.0}, ground));
}

TEST_CASE("Line grade and cross slope on a known plane", "[terrain][grading-rules]") {
  const PlaneTin tin;
  const TinSurfaceQuery surface(tin.verts, tin.indices);
  // Along x the plane rises 2%; square to it (along y) 1%.
  const std::vector<double> line{2, 5, 0, 8, 5, 0};
  const auto grade = SteepestLineGradePct(line, surface);
  REQUIRE(grade);
  CHECK(*grade == Approx(2.0));
  const auto cross = SteepestCrossSlopePct(line, surface, 1.0);
  REQUIRE(cross);
  CHECK(*cross == Approx(1.0));
  CHECK_FALSE(SteepestLineGradePct({20, 20, 0, 30, 20, 0}, surface));
  CHECK_FALSE(SteepestCrossSlopePct({20, 20, 0, 30, 20, 0}, surface, 1.0));
}

TEST_CASE("Cross slope reads each side of a line by itself, all along it", "[terrain][grading-rules][issue1908]") {
  // A road 40 long crowned at y = 0: down 2% to y = -12, down 3% to y = 12. Hand value 3%; its two sides average to 0.5%.
  const std::vector<double> road{0, -12, 99.76, 40, -12, 99.76, 0, 0, 100, 40, 0, 100, 0, 12, 99.64, 40, 12, 99.64};
  const std::vector<std::uint32_t> faces{0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4};
  const TinSurfaceQuery surface(road, faces);
  const auto crown = SteepestCrossSlopePct({0, 0, 0, 40, 0, 0}, surface, 1.0);
  REQUIRE(crown);
  CHECK(*crown == Approx(3.0).epsilon(1e-9));

  // Level at both ends of the line and 1 high halfway, at (20,0).
  const std::vector<double> bump{0, 0, 0, 40, 0, 0, 40, 10, 0, 0, 10, 0, 20, 0, 1};
  const std::vector<std::uint32_t> hill{0, 4, 3, 4, 2, 3, 4, 1, 2};
  const TinSurfaceQuery one(bump, hill);
  // Halfway along, the ground falls 1 in 10 square to the line; at both its ends it is level.
  const auto middle = SteepestCrossSlopePct({0, 0, 0, 40, 0, 0}, one, 1.0);
  REQUIRE(middle);
  CHECK(*middle == Approx(10.0).epsilon(1e-9));
}
