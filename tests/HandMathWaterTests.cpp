// Water drops, watersheds and catchments held to hand math (issue #1908). HandMathWater.py follows the water in exact
// fractions; HandMathWater.ps1 lets drops go on a grid and walks each one down in small steps to check the areas.
// Nothing here shares math with the app: the app is given the shots and asked through its own commands.
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Terrain/watershed.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "HandMath.hpp"
#include "HandMathJob.hpp"

namespace {

using handmath::After;
using handmath::Job;
using handmath::Tally;
using handmath::Typed;

struct Basin { int kind; double area, x, y, z; };
struct Spot { double x, y, z; };
struct Drop { long long x, y; int kind; std::vector<Spot> path; };
struct Inside { long long x, y; bool in; };
struct Catchment { long long x, y; bool ditch; double ox, oy, oz, area, low, high, mean; std::vector<Inside> spots; };
struct Ground {
  std::vector<std::vector<long long>> shots;
  int breakline[2] = {-1, -1};
  std::vector<Basin> basins;
  double outlines = 0.0;
  std::vector<Drop> drops;
  std::vector<Catchment> catchments;
};

const std::vector<Ground>& Grounds() {
  static const std::vector<Ground> all = [] {
    std::vector<Ground> g;
#define SURFACE() g.emplace_back();
#define SHOT(x, y, z) g.back().shots.push_back({x, y, z});
#define BREAKLINE(a, b) g.back().breakline[0] = a, g.back().breakline[1] = b;
#define BASIN(kind, corner, area, x, y, z) g.back().basins.push_back({kind, area, x, y, z});
#define OUTLINES(length) g.back().outlines = length;
#define DROP(x, y, kind) g.back().drops.push_back({x, y, kind, {}});
#define PATH(x, y, z) g.back().drops.back().path.push_back({x, y, z});
#define CATCHMENT(x, y, ditch, ox, oy, oz, area, low, high, mean) \
  g.back().catchments.push_back({x, y, ditch != 0, ox, oy, oz, area, low, high, mean, {}});
#define WITHIN(x, y, in) g.back().catchments.back().spots.push_back({x, y, in != 0});
#include "HandMathWater.inc"
#undef SURFACE
#undef SHOT
#undef BREAKLINE
#undef BASIN
#undef OUTLINES
#undef DROP
#undef PATH
#undef CATCHMENT
#undef WITHIN
    return g;
  }();
  return all;
}

const char* const kKinds[] = {"boundary", "depression", "flat"};

double Size(const Ground& g) {
  double area = 0.0;
  for (const Basin& b : g.basins) area += b.area;
  return std::sqrt(area);
}

std::string Where(size_t surface, size_t item) { return "surface " + std::to_string(surface) + " item " + std::to_string(item); }

/// The number after the first comma past \p label.
double Second(const std::string& text, const std::string& label) {
  const size_t at = text.find(label);
  return at == std::string::npos ? NAN : After(text.substr(at + label.size()), ", ");
}

bool Holds(const std::vector<std::vector<double>>& rings, double x, double y) {
  bool in = false;
  for (const std::vector<double>& r : rings)
    for (size_t i = 0, j = r.size() - 3; i < r.size(); j = i, i += 3)
      if ((r[i + 1] > y) != (r[j + 1] > y) && x < r[i] + (y - r[i + 1]) * (r[j] - r[i]) / (r[j + 1] - r[i + 1])) in = !in;
  return in;
}

}  // namespace

TEST_CASE("Watersheds are cut where hand math parts the water", "[handmath][water][watershed][issue1908]") {
  Tally area("areas"), drain("drains"), outline("outlines");
  int ties = 0;
  for (size_t i = 0; i < Grounds().size(); ++i) {
    const Ground& g = Grounds()[i];
    Job job(g.shots, g.breakline);
    REQUIRE(job.Tin());
    const WatershedResult w = ComputeWatershed(job.Tin()->vertsXyz, job.Tin()->indices);
    REQUIRE(w.ok);
    INFO("surface " << i);
    CHECK(w.basins.size() == g.basins.size());
    std::vector<WatershedBasin> left = w.basins;
    int count[3] = {};
    for (size_t k = 0; k < g.basins.size(); ++k) {
      const Basin& b = g.basins[k];
      ++count[b.kind];
      const auto off = [&](const WatershedBasin& o) {
        return static_cast<int>(o.drain) == b.kind ? std::fabs(o.area2d - b.area) : HUGE_VAL;
      };
      const auto best = std::min_element(left.begin(), left.end(), [&](const auto& p, const auto& q) { return off(p) < off(q); });
      REQUIRE(best != left.end());
      area.Near(off(*best), 0.0, 1e-6 * Size(g), Where(i, k));
      // Two border corners can be as low as each other; then either is where it drains.
      const bool tied = std::fabs(best->drainX + static_cast<double>(job.ox) / 1000.0 - b.x) > 1e-3 &&
                        std::any_of(g.shots.begin(), g.shots.end(), [&](const std::vector<long long>& s) {
                          return std::hypot(job.X(s[0]) - best->drainX, job.Y(s[1]) - best->drainY) < 1e-8 &&
                                 std::fabs(static_cast<double>(s[2]) / 1000.0 - b.z) < 1e-9;
                        });
      ties += tied;
      if (b.kind != 2 && !tied) {
        drain.Near(best->drainX, b.x - static_cast<double>(job.ox) / 1000.0, 1e-8, Where(i, k));
        drain.Near(best->drainY, b.y - static_cast<double>(job.oy) / 1000.0, 1e-8, Where(i, k));
        drain.Near(best->drainZ, b.z, 1e-9, Where(i, k));
      }
      left.erase(best);
    }
    double length = 0.0;
    for (size_t k = 0; k + 5 < w.outlines.size(); k += 6)
      length += std::hypot(w.outlines[k + 3] - w.outlines[k], w.outlines[k + 4] - w.outlines[k + 1]);
    outline.Near(length, g.outlines, 1e-6 * Size(g), Where(i, 0));
    const std::string said = job.Run("WATERSHED Ground");
    INFO(said);
    CHECK(said.find(std::to_string(g.basins.size()) + " basin(s) (" + std::to_string(count[0]) + " boundary, " +
                    std::to_string(count[1]) + " depression, " + std::to_string(count[2]) + " flat)") != std::string::npos);
  }
  area.Finish(100);
  drain.Finish(290);
  outline.Finish(30);
  CHECK(ties <= 1);
}

TEST_CASE("WATERDROP follows the hand-math path", "[handmath][water][watershed][issue1908]") {
  Tally path("paths"), printed("printed ends");
  for (size_t i = 0; i < Grounds().size(); ++i) {
    const Ground& g = Grounds()[i];
    Job job(g.shots, g.breakline);
    REQUIRE(job.Tin());
    for (size_t k = 0; k < g.drops.size(); ++k) {
      const Drop& want = g.drops[k];
      const size_t before = job.st.drawing.userPolylineVerts.size();
      const std::string said = job.Run("WATERDROP Ground, " + Typed(want.x) + ", " + Typed(want.y));
      INFO(Where(i, k) << " " << said);
      const std::string label = std::string(kKinds[want.kind]) + " drain at ";
      CHECK(said.find(label) != std::string::npos);
      if (want.path.size() < 2) continue;  // put down on level ground
      const std::vector<double>& all = job.st.drawing.userPolylineVerts;
      const std::vector<double> got(all.begin() + static_cast<std::ptrdiff_t>(before), all.end());
      CHECK(got.size() == 3 * want.path.size());
      if (got.size() != 3 * want.path.size()) continue;
      for (size_t v = 0; v < want.path.size(); ++v) {
        path.Near(got[3 * v], want.path[v].x - static_cast<double>(job.ox) / 1000.0, 1e-6, Where(i, k));
        path.Near(got[3 * v + 1], want.path[v].y - static_cast<double>(job.oy) / 1000.0, 1e-6, Where(i, k));
        path.Near(got[3 * v + 2], want.path[v].z, 1e-6, Where(i, k));
      }
      printed.Near(After(said, label), want.path.back().x, 1e-6, Where(i, k));
      printed.Near(Second(said, label), want.path.back().y, 1e-6, Where(i, k));
    }
  }
  path.Finish(2000);
  printed.Finish(400);
}

TEST_CASE("Water goes on past a corner that is notched into the surface", "[handmath][water][watershed][issue1908]") {
  // Ground all round the origin but for the southeast quarter. Its east part falls hardest, west by south; that way is on
  // the ground here, not off it, so water runs on down the west part, two west for one south.
  const std::vector<double> xyz = {0, 0, 0, 10, 0, 20, 10, 10, 25, -10, 10, -5, -10, -10, -15, 0, -10, -5};
  const std::vector<std::uint32_t> faces = {0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5};
  const WaterDropResult d = ComputeWaterDrop(xyz, faces, 0.0, 0.0);
  REQUIRE(d.ok);
  REQUIRE(d.pathXyz.size() == 6);
  CHECK(std::fabs(d.pathXyz[3] + 10.0) < 1e-9);
  CHECK(std::fabs(d.pathXyz[4] + 5.0) < 1e-9);
  CHECK(std::fabs(d.pathXyz[5] + 12.5) < 1e-9);
}

TEST_CASE("Low shots joined by a dead level ditch are one pond", "[handmath][water][watershed][issue1908]") {
  // A 30 x 20 pit, level round its edge, with a level bottom line from one low shot to another.
  const std::vector<double> xyz = {0, 0, 10, 30, 0, 10, 30, 20, 10, 0, 20, 10, 10, 10, 0, 20, 10, 0};
  const std::vector<std::uint32_t> faces = {0, 1, 5, 0, 5, 4, 1, 2, 5, 2, 3, 4, 2, 4, 5, 3, 0, 4};
  const WatershedResult w = ComputeWatershed(xyz, faces);
  REQUIRE(w.basins.size() == 1);
  CHECK(w.basins[0].drain == DrainKind::Depression);
  CHECK(std::fabs(w.basins[0].area2d - 600.0) < 1e-9);
  const CatchmentResult c = ComputeCatchment(xyz, faces, 5.0, 10.0);
  CHECK(std::fabs(c.area2d - 600.0) < 1e-9);
}

TEST_CASE("CATCHMENT is the hand-math ground above the outlet", "[handmath][water][watershed][issue1908]") {
  Tally area("areas"), height("heights"), outlet("outlets");
  int in = 0, out = 0;
  for (size_t i = 0; i < Grounds().size(); ++i) {
    const Ground& g = Grounds()[i];
    Job job(g.shots, g.breakline);
    REQUIRE(job.Tin());
    for (size_t k = 0; k < g.catchments.size(); ++k) {
      const Catchment& c = g.catchments[k];
      const std::string where = Where(i, k), said = job.Run("CATCHMENT Ground, " + Typed(c.x) + ", " + Typed(c.y));
      INFO(where << " " << said);
      const std::string label = c.ditch ? "to the ditch at " : ", to ";
      CHECK((said.find("to the ditch at ") != std::string::npos) == c.ditch);
      area.Near(After(said, "area "), c.area, 1e-6 * Size(g), where);
      height.Near(After(said, "elev "), c.low, 1e-6, where);
      height.Near(After(said, "elev " + said.substr(said.find("elev ") + 5, said.find(" to ") - said.find("elev ") - 5) + " to "), c.high,
                  1e-6, where);
      height.Near(After(said, " mean "), c.mean, 1e-6, where);
      outlet.Near(After(said, label), c.ox, 1e-6, where);
      outlet.Near(Second(said, label), c.oy, 1e-6, where);
      auto& d = job.st.drawing;
      const size_t before = d.userPolylineClosed.size();
      job.Run("CATCHMENT EXTRACT");
      REQUIRE(d.userPolylineClosed.size() > before);
      std::vector<std::vector<double>> rings;
      for (size_t p = before; p < d.userPolylineClosed.size(); ++p) {
        CHECK(d.userPolylineClosed[p] != 0);
        rings.emplace_back(d.userPolylineVerts.begin() + 3 * d.userPolylineOffsets[p],
                           d.userPolylineVerts.begin() + 3 * d.userPolylineOffsets[p + 1]);
      }
      for (const Inside& s : c.spots) {
        INFO(Typed(s.x) << ", " << Typed(s.y));
        CHECK(Holds(rings, job.X(s.x), job.Y(s.y)) == s.in);
        ++(s.in ? in : out);
      }
    }
  }
  area.Finish(240);
  height.Finish(700);
  outlet.Finish(480);
  CHECK(in >= 290);
  CHECK(out >= 400);
}
