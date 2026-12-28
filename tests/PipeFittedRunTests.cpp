// Standard parts put into a run taken from a scan (issue #1953): elbows go where the run turns exactly as they do and has
// room for them, and meet the pipe on both sides.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "GoSurvey/Document/StandardPipeParts.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"
#include "pipe/CadPipeFittedRun.hpp"

using ray3d::Vec3;

namespace {

CadPipeRun Run(const std::vector<Vec3>& corners, const std::string& size = "4in") {
  CadPipeRun run;
  run.exactBends = true;
  run.nominalSize = size;
  for (const Vec3& p : corners)
    run.vertsXyz.insert(run.vertsXyz.end(), {p.x, p.y, p.z});
  return run;
}

Vec3 End(const CadPipeRun& run, bool last) {
  const std::size_t i = last ? run.vertsXyz.size() - 3 : 0;
  return {run.vertsXyz[i], run.vertsXyz[i + 1], run.vertsXyz[i + 2]};
}

double Apart(const Vec3& a, const Vec3& b) { return ray3d::Length(ray3d::Sub(a, b)); }

}  // namespace

TEST_CASE("Elbows at 45 and 90 degrees meet the pipe on both sides, in every size and any direction", "[piperun][pointcloudpipe]") {
  const double d = std::sqrt(0.5);
  for (const CadPipeNpsEntry& size : kCadPipeNpsTable) {
    const std::string name = CadPipeNpsLabel(size.nps);
    INFO(name);
    // Along, up, back down at 45 degrees, and sideways.
    const Vec3 a{0, 0, 0}, b{10, 0, 0}, c{10, 0, 10}, e{10 + 10 * d, 0, 10 + 10 * d}, f{10 + 10 * d, 10, 10 + 10 * d};
    const CadPipeFittedRun fitted = CadPipeCutForFittings(Run({a, b, c, e, f}, name), {}, true);
    REQUIRE(fitted.elbows.size() == 3);
    CHECK(fitted.bendsWithoutRoom == 0);
    CHECK(fitted.elbows[1].part == name + "_ELBOW_45_LR");
    REQUIRE(fitted.pipes.size() == 4);
    AppCommandState st;
    std::string why;
    REQUIRE(CadPipePlaceFittedRun(st, fitted, "test", &why));
    REQUIRE(st.drawing.cadBlockRefs.size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
      const CadBlockRef& ref = st.drawing.cadBlockRefs[i];
      const auto def = std::find_if(st.drawing.blockDefs.begin(), st.drawing.blockDefs.end(),
                                    [&](const CadBlockDefinition& b) { return b.name == ref.defName; });
      REQUIRE(def != st.drawing.blockDefs.end());
      REQUIRE(def->connections.size() == 2);
      const Vec3 wanted[2] = {End(fitted.pipes[i], true), End(fitted.pipes[i + 1], false)};
      for (std::size_t k = 0; k < 2; ++k) {
        const CadBlockConnection& port = def->connections[k];
        Vec3 at;
        CadBlockXformPoint(ref.xf, port.x, port.y, port.z, &at.x, &at.y, &at.z);
        CHECK(Apart(at, wanted[k]) < 1e-6);
      }
    }
  }
}

TEST_CASE("A bend stays pipe where no elbow fits it", "[piperun][pointcloudpipe]") {
  // A 4" long-radius 90 is 6" from its middle to either end.
  const auto placed = [](const CadPipeRun& run, const std::vector<CadPipeFlangeSpot>& flanges = {}) {
    CadPipeFittedRun fitted = CadPipeCutForFittings(run, flanges, true);
    AppCommandState st;
    std::string why;
    CHECK(CadPipePlaceFittedRun(st, fitted, "test", &why));
    return fitted;
  };
  SECTION("another angle") {
    const CadPipeFittedRun fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {10, 3, 0}}));
    CHECK(fitted.elbows.empty());
    CHECK(fitted.bendsWithoutRoom == 0);
    CHECK(fitted.pipes.size() == 1);
  }
  SECTION("two elbows end to end fit, and closer they are both bent") {
    CadPipeFittedRun fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {5, 1, 0}, {10, 1, 0}}));
    CHECK(fitted.elbows.size() == 2);
    CHECK(fitted.pipes.size() == 2);  // none between them
    fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {5, 0.95, 0}, {10, 0.95, 0}}));
    CHECK(fitted.elbows.empty());
    CHECK(fitted.bendsWithoutRoom == 2);
    CHECK(fitted.pipes.size() == 1);
  }
  SECTION("too near a bend of another angle") {
    const CadPipeFittedRun fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {5, 0.55, 0}, {2, 3, 0}}));
    CHECK(fitted.elbows.empty());
    CHECK(fitted.bendsWithoutRoom == 1);
  }
  SECTION("too near the end") {
    const CadPipeFittedRun fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {5, 0.4, 0}}));
    CHECK(fitted.elbows.empty());
    CHECK(fitted.bendsWithoutRoom == 1);
  }
  SECTION("too near a flange, which stays") {
    // The flange is 3" long. Its face 9" from the corner leaves the elbow just enough.
    const auto flangeAt = [](double y) { return CadPipeFlangeSpot{"4in_FLANGE_WN_CS150", {5, y, 0}, {0, 1, 0}, 0.25}; };
    CadPipeFittedRun fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {5, 0.7, 0}}), {flangeAt(0.7)});
    CHECK(fitted.elbows.empty());
    CHECK(fitted.flanges.size() == 1);
    CHECK(fitted.bendsWithoutRoom == 1);
    fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {5, 0.75, 0}}), {flangeAt(0.75)});
    CHECK(fitted.elbows.size() == 1);
    CHECK(fitted.pipes.size() == 1);
  }
  SECTION("a short piece of pipe is kept between an elbow and what is next to it") {
    const CadPipeFittedRun fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {5, 1.05, 0}, {10, 1.05, 0}}));
    CHECK(fitted.elbows.size() == 2);
    REQUIRE(fitted.pipes.size() == 3);
    CHECK(Apart(End(fitted.pipes[1], false), End(fitted.pipes[1], true)) == Catch::Approx(0.05).margin(1e-6));
  }
  SECTION("an elbow a little off the fitting it is welded to is brought up to it, and the rest follows") {
    const auto flangeAt = [](double x, double facing) { return CadPipeFlangeSpot{"4in_FLANGE_WN_CS150", {x, 1.02, 0}, {facing, 0, 0}, 0.25}; };
    // Elbow, elbow, a pair of flanges, elbow, all welded to each other: 1 ft, then 6 + 3 + 3 + 6 in.
    CadPipeFittedRun fitted = placed(Run({{0, 0, 0}, {5, 0, 0}, {5, 1.02, 0}, {6.48, 1.02, 0}, {6.48, 6, 0}}),
                                     {flangeAt(5.76, 1), flangeAt(5.76, -1)});
    CHECK(fitted.elbows.size() == 3);
    CHECK(fitted.bendsWithoutRoom == 0);
    CHECK(fitted.closedJoints == 3);
    CHECK(fitted.mostClosed == Catch::Approx(0.03).margin(1e-6));
    REQUIRE(fitted.pipes.size() == 2);
    REQUIRE(fitted.flanges.size() == 2);
    CHECK(Apart(fitted.flanges[0].face, {5.75, 1, 0}) < 1e-9);
    CHECK(Apart(fitted.flanges[1].face, {5.75, 1, 0}) < 1e-9);
    CHECK(Apart(End(fitted.whole, true), {6.5, 5.98, 0}) < 1e-9);
    CHECK(Apart(End(fitted.pipes[1], false), {6.5, 1.5, 0}) < 1e-9);

    // Without elbows nothing moves.
    fitted = CadPipeCutForFittings(Run({{0, 0, 0}, {5, 0, 0}, {5, 1.02, 0}, {10, 1.02, 0}}), {}, false);
    CHECK(fitted.closedJoints == 0);
    CHECK(Apart(End(fitted.whole, true), {10, 1.02, 0}) == 0.0);
  }
  SECTION("nothing is moved up to an elbow that has no room itself") {
    // The middle straight is 0.02 ft too long for two elbows, but the ends are too short for either.
    const CadPipeFittedRun fitted = placed(Run({{0, 0, 0}, {0.4, 0, 0}, {0.4, 1.02, 0}, {0.8, 1.02, 0}}));
    CHECK(fitted.elbows.empty());
    CHECK(fitted.bendsWithoutRoom == 2);
    CHECK(fitted.closedJoints == 0);
    CHECK(Apart(End(fitted.whole, true), {0.8, 1.02, 0}) == 0.0);
    // Nor when only one of the two has none, and a good elbow farther on stays.
    const CadPipeFittedRun other = placed(Run({{0, 0, 0}, {0.4, 0, 0}, {0.4, 1.02, 0}, {5, 1.02, 0}, {5, 6, 0}}));
    CHECK(other.elbows.size() == 2);
    CHECK(other.bendsWithoutRoom == 1);
    CHECK(other.closedJoints == 0);
    CHECK(Apart(End(other.whole, true), {5, 6, 0}) == 0.0);
  }
}

TEST_CASE("A stub of pipe at either end of an elbow is kept and can be built, in every size", "[piperun][pointcloudpipe]") {
  for (const CadPipeNpsEntry& size : kCadPipeNpsTable) {
    const std::string name = CadPipeNpsLabel(size.nps);
    INFO(name);
    const double takeout = StandardElbow(name, CadPipePartType::Elbow90).centreToEnd;
    for (const double stub : {0.005, 0.0011}) {
      const CadPipeFittedRun fitted = CadPipeCutForFittings(Run({{0, 0, 0}, {takeout + stub, 0, 0}, {takeout + stub, takeout + stub, 0}}, name), {}, true);
      CHECK(fitted.elbows.size() == 1);
      REQUIRE(fitted.pipes.size() == 2);
      CHECK(Apart(End(fitted.pipes[1], false), End(fitted.pipes[1], true)) == Catch::Approx(stub).margin(1e-9));
      AppCommandState st;
      std::string why;
      CHECK(CadPipePlaceFittedRun(st, fitted, "test", &why));
    }
  }
}

TEST_CASE("A square turn in a drain that falls 1/4 inch per foot gets its elbow, and one less square does not", "[piperun][pointcloudpipe]") {
  const double fall = 1.0 / 48.0;
  const CadPipeFittedRun drain = CadPipeCutForFittings(Run({{0, 0, 0}, {10, 0, -10 * fall}, {10, 10, -20 * fall}}), {}, true);
  CHECK(drain.elbows.size() == 1);
  const CadPipeFittedRun steep = CadPipeCutForFittings(Run({{0, 0, 0}, {10, 0, -0.3}, {10, 10, -0.6}}), {}, true);  // 0.05 degrees off
  CHECK(steep.elbows.empty());
}
