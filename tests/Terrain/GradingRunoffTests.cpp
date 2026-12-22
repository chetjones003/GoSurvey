#include <GoSurvey/Terrain/watershed.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <cmath>

TEST_CASE("Grading runoff follows a sloping valley to a marked point", "[grading-runoff]") {
  // Two sloping faces both fall onto the centre ridge in plan. After arriving on the valley
  // edge, water turns downhill along it to (0, 0).
  const std::vector<double> xyz{0, 0, 100, 0, 10, 101, -5, 5, 103, 5, 5, 103};
  const std::vector<std::uint32_t> triangles{0, 1, 2, 0, 3, 1};
  const std::vector<GradingRunoffOutlet> outlets{{0, 0, 0, 0}};
  CHECK(TraceGradingRunoff(xyz, triangles, 2, 5, outlets).outlet == 0);
  CHECK(TraceGradingRunoff(xyz, triangles, -2, 5, outlets).outlet == 0);
  CHECK_FALSE(TraceGradingRunoff(xyz, triangles, 2, 5, {}).outlet.has_value());
}

TEST_CASE("Grading runoff accepts only the marked part of an edge", "[grading-runoff]") {
  const std::vector<double> xyz{0, 0, 100, 10, 0, 101, 10, 10, 101, 0, 10, 100};
  const std::vector<std::uint32_t> triangles{0, 1, 2, 0, 2, 3};
  const std::vector<GradingRunoffOutlet> outlets{{0, 2, 0, 4}};
  CHECK(TraceGradingRunoff(xyz, triangles, 8, 3, outlets).outlet == 0);
  CHECK_FALSE(TraceGradingRunoff(xyz, triangles, 8, 7, outlets).outlet.has_value());
  CHECK(TraceGradingRunoff(xyz, triangles, -1, 3, outlets).outside);

  const std::vector<GradingRunoffOutlet> withShedPoint{{5, 3, 5, 3}, outlets.front()};
  CHECK(TraceGradingRunoff(xyz, triangles, 8, 3, withShedPoint).outlet == 0);
  const auto assignedEdge = [](double x, double, size_t outlet) { return x < 7.0 || outlet == 1; };
  const auto assigned = TraceGradingRunoffPoints(xyz, triangles, {8.0, 3.0, 6.0, 3.0}, withShedPoint, assignedEdge);
  REQUIRE(assigned.size() == 2);
  CHECK(assigned[0].outlet == 1);
  CHECK(assigned[1].outlet == 0);
}

TEST_CASE("Grading runoff crosses oblique shared edges without roundoff trapping flow", "[grading-runoff]") {
  const auto rotate = [](double x, double y) {
    return std::pair<double, double>{125437.0 + x * std::cos(0.39) - y * std::sin(0.39),
                                     281912.0 + x * std::sin(0.39) + y * std::cos(0.39)};
  };
  std::vector<double> xyz{0, 0, 100, 0, 10, 101, -5, 5, 103, 5, 5, 103};
  for (size_t i = 0; i < xyz.size(); i += 3) {
    const auto [x, y] = rotate(xyz[i], xyz[i + 1]);
    xyz[i] = x;
    xyz[i + 1] = y;
  }
  const std::vector<std::uint32_t> triangles{0, 1, 2, 0, 3, 1};
  const auto [ox, oy] = rotate(0, 0);
  const auto [sx, sy] = rotate(2, 5);
  CHECK(TraceGradingRunoff(xyz, triangles, sx, sy, {{ox, oy, ox, oy}}).outlet == 0);
}

TEST_CASE("An estimated drainage area accounts for both faces of a valley", "[grading-runoff]") {
  const std::vector<double> xyz{0, 0, 100, 0, 10, 101, -5, 5, 103, 5, 5, 103};
  const std::vector<std::uint32_t> triangles{0, 1, 2, 0, 3, 1};
  const auto areas = EstimateGradingRunoffAreas(xyz, triangles, {{0, 0, 0, 0}, {5, 5, 5, 5}});
  REQUIRE(areas.outletFt2.size() == 2);
  CHECK(areas.outletFt2[0] == Catch::Approx(50.0));
  CHECK(areas.outletFt2[1] == 0.0);
  CHECK(areas.blockedFt2 == 0.0);
}
