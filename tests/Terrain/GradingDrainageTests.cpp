#include <GoSurvey/Terrain/gradingdrainage.hpp>
#include <GoSurvey/Terrain/watershed.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

using namespace GoSurvey::Terrain;

namespace {

// A square pad, \p cells cells of \p spacing ft a side, flat at \p z over flat ground at \p ground. Each cell is two
// triangles; each point carries a third of its triangles' area.
struct DrainPad {
  std::vector<DrainageNode> nodes;
  std::vector<std::uint32_t> triangles;
  int side = 0;
  int At(int i, int j) const { return j * side + i; }
};

DrainPad MakeDrainPad(int cells, double spacing, double z, double ground) {
  DrainPad pad;
  pad.side = cells + 1;
  for (int j = 0; j <= cells; ++j)
    for (int i = 0; i <= cells; ++i) {
      DrainageNode n;
      n.x = i * spacing;
      n.y = j * spacing;
      n.z = z;
      n.groundZ = ground;
      pad.nodes.push_back(n);
    }
  for (int j = 0; j < cells; ++j)
    for (int i = 0; i < cells; ++i) {
      const auto a = static_cast<std::uint32_t>(pad.At(i, j)), b = static_cast<std::uint32_t>(pad.At(i + 1, j));
      const auto c = static_cast<std::uint32_t>(pad.At(i + 1, j + 1)), d = static_cast<std::uint32_t>(pad.At(i, j + 1));
      pad.triangles.insert(pad.triangles.end(), {a, b, c, a, c, d});
    }
  for (size_t t = 0; t < pad.triangles.size(); t += 3)
    for (int k = 0; k < 3; ++k) pad.nodes[pad.triangles[t + k]].area += spacing * spacing / 2.0 / 3.0;
  return pad;
}

std::vector<double> DrainPadXyz(const DrainPad& pad, const std::vector<double>& z) {
  std::vector<double> xyz;
  for (size_t i = 0; i < pad.nodes.size(); ++i) xyz.insert(xyz.end(), {pad.nodes[i].x, pad.nodes[i].y, z[i]});
  return xyz;
}

void HoldDrainOutlet(DrainPad& pad, int i, int j, double rim, int group = -1) {
  auto& n = pad.nodes[static_cast<size_t>(pad.At(i, j))];
  n.outlet = true;
  n.low = n.high = rim;
  n.areaGroup = group;
}

}  // namespace

TEST_CASE("Drainage grading drains a flat pad to its drain", "[grading-drainage]") {
  DrainPad pad = MakeDrainPad(6, 10.0, 100.0, 100.0);
  HoldDrainOutlet(pad, 3, 3, 99.5);
  DrainageGradingSettings settings;
  settings.valleyGrade = 0.01;
  const auto result = SolveDrainageGrading(pad.nodes, pad.triangles, {}, settings);
  INFO(result.message);
  REQUIRE(result.succeeded);
  REQUIRE(result.z.size() == pad.nodes.size());
  // Every point stands at least 1% above the neighbour it drains through.
  for (size_t i = 0; i < pad.nodes.size(); ++i)
    if (result.tree.next[i] >= 0)
      CHECK(result.z[i] - result.z[static_cast<size_t>(result.tree.next[i])] >=
            0.01 * result.tree.length[i] - kDrainageToleranceFt);
  // An independent check: steepest descent over the solved surface, from points all over it, reaches the drain.
  const auto xyz = DrainPadXyz(pad, result.z);
  const std::vector<GradingRunoffOutlet> drain{{30.0, 30.0, 30.0, 30.0}};
  for (const double x : {2.0, 17.0, 33.0, 58.0})
    for (const double y : {3.0, 28.0, 41.0, 57.0}) CHECK(TraceGradingRunoff(xyz, pad.triangles, x, y, drain).outlet == 0);
  // It barely leaves the ground: the drain sits half a foot down, so the surface dips toward it.
  CHECK(result.z[static_cast<size_t>(pad.At(0, 0))] > 99.5);
  CHECK(result.z[static_cast<size_t>(pad.At(0, 0))] < 101.0);
}

TEST_CASE("Drainage grading sends an area only to its own outlet", "[grading-drainage]") {
  DrainPad pad = MakeDrainPad(8, 10.0, 100.0, 100.0);
  HoldDrainOutlet(pad, 0, 4, 99.0, 0);
  HoldDrainOutlet(pad, 8, 4, 99.0, 1);
  // A point near the east outlet still follows the west outlet assigned to its area.
  for (int j = 0; j <= 8; ++j)
    for (int i = 0; i <= 8; ++i)
      pad.nodes[static_cast<size_t>(pad.At(i, j))].areaGroup = j < 3 ? -1 : (i < 8 ? 0 : 1);
  HoldDrainOutlet(pad, 8, 0, 99.0);
  const auto tree = BuildDrainageFlowTree(pad.nodes, pad.triangles);
  CHECK(tree.outletOf[static_cast<size_t>(pad.At(7, 4))] == pad.At(0, 4));
  CHECK(tree.outletOf[static_cast<size_t>(pad.At(8, 8))] == pad.At(8, 4));
  CHECK(tree.outletOf[static_cast<size_t>(pad.At(1, 1))] == pad.At(8, 0));
  CHECK(tree.unreachable.empty());
}

TEST_CASE("Drainage grading keeps every triangle within the slope limit", "[grading-drainage]") {
  DrainPad pad = MakeDrainPad(6, 10.0, 100.0, 104.0);  // the ground is 4 ft above the pad, pulling it up
  HoldDrainOutlet(pad, 0, 0, 100.0);
  DrainageGradingSettings settings;
  settings.valleyGrade = 0.01;
  settings.minSlope = 0.01;
  settings.maxSlope = 0.03;
  const auto result = SolveDrainageGrading(pad.nodes, pad.triangles, {}, settings);
  INFO(result.message);
  REQUIRE(result.succeeded);
  for (size_t t = 0; t < pad.triangles.size(); t += 3) {
    const auto& a = pad.nodes[pad.triangles[t]];
    const auto& b = pad.nodes[pad.triangles[t + 1]];
    const auto& c = pad.nodes[pad.triangles[t + 2]];
    const double za = result.z[pad.triangles[t]], zb = result.z[pad.triangles[t + 1]], zc = result.z[pad.triangles[t + 2]];
    const double det = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    const double gx = ((zb - za) * (c.y - a.y) - (zc - za) * (b.y - a.y)) / det;
    const double gy = ((zc - za) * (b.x - a.x) - (zb - za) * (c.x - a.x)) / det;
    CHECK(std::hypot(gx, gy) <= 0.03 + 1e-4);
    CHECK(std::hypot(gx, gy) >= 0.01 - 1e-4);
  }
  // The far corner is 120 ft of flow path from the drain at no more than 3%: it cannot reach the 104 ft ground.
  CHECK(result.z[static_cast<size_t>(pad.At(6, 6))] <= 100.0 + 0.03 * std::hypot(60.0, 60.0) + 1e-3);
}

TEST_CASE("Drainage grading reports a held point it cannot drain", "[grading-drainage]") {
  DrainPad pad = MakeDrainPad(4, 10.0, 100.0, 100.0);
  HoldDrainOutlet(pad, 0, 0, 100.0);
  auto& low = pad.nodes[static_cast<size_t>(pad.At(4, 4))];
  low.low = low.high = 99.0;  // a lock a foot below the only outlet
  const auto result = SolveDrainageGrading(pad.nodes, pad.triangles, {}, DrainageGradingSettings{});
  CHECK_FALSE(result.succeeded);
  CHECK(result.worstFlowMissFt > 0.1);  // the foot it is short is spread along the path, not dumped on one step
  CHECK(result.message == "The conditions cannot all be met; this is the closest it came.");
}

TEST_CASE("Drainage grading holds the net volume it is given", "[grading-drainage]") {
  DrainPad pad = MakeDrainPad(6, 10.0, 100.0, 100.0);
  HoldDrainOutlet(pad, 3, 3, 99.0);
  pad.nodes[static_cast<size_t>(pad.At(3, 3))].low = 98.0;  // a drain whose rim may sit anywhere from 98 to 102
  pad.nodes[static_cast<size_t>(pad.At(3, 3))].high = 102.0;
  DrainageGradingSettings settings;
  settings.holdNet = true;
  settings.targetNetFt3 = 900.0;  // a quarter foot of fill over the 3600 ft2 pad
  const auto result = SolveDrainageGrading(pad.nodes, pad.triangles, {}, settings);
  INFO(result.message);
  REQUIRE(result.succeeded);
  CHECK(result.netFt3 == Catch::Approx(900.0).margin(4.0));
}

TEST_CASE("Drainage grading names points no outlet reaches", "[grading-drainage]") {
  DrainPad pad = MakeDrainPad(2, 10.0, 100.0, 100.0);
  const auto result = SolveDrainageGrading(pad.nodes, pad.triangles, {}, DrainageGradingSettings{});
  CHECK_FALSE(result.succeeded);
  CHECK(result.tree.unreachable.size() == pad.nodes.size());
}
