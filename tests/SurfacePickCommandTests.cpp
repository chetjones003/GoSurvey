// Surface labels, legends, sight lines, volume tables and drapes placed with the mouse: each has to make what the typed
// coordinates make.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "HandMathJob.hpp"
#include "engine/StepEngine.hpp"

namespace {

using handmath::Job;

/// A plane falling 1 ft in 10 to the east, 100 ft square, far from zero so a mix-up of world and local shows.
Job Hillside() {
  static const int none[2] = {-1, -1};
  Job job({{2000000000, 1000000000, 110000}, {2000100000, 1000000000, 100000},
           {2000100000, 1000100000, 100000}, {2000000000, 1000100000, 110000}}, none);
  SurfaceStyle style;
  style.name = "Ground style";
  style.minorIntervalFt = 2.0;
  style.majorIntervalFt = 4.0;
  job.st.drawing.surfaceStyles.push_back(style);
  job.st.drawing.cadSurfaces[0].styleName = style.name;
  return job;
}

void Pick(Job& job, double x, double y) {
  stepengine::StepPickInput at;
  at.localX = x;
  at.localY = y;
  stepengine::SubmitViewportPick(job.st, at, job.log);
}

}  // namespace

TEST_CASE("Surface labels are placed with the mouse", "[surface][surfacepick]") {
  Job job = Hillside();
  SECTION("spot labels repeat until Esc") {
    job.Run("SURFLABEL Ground, SPOT");
    Pick(job, 20.0, 30.0);
    Pick(job, 40.0, 30.0);
    CancelActiveCommand(job.st, job.log);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 2);
    CHECK(job.st.drawing.cadAnnotations[0].text.find("108") != std::string::npos);
    CHECK(job.st.drawing.cadAnnotations[1].text.find("106") != std::string::npos);
    CHECK(job.st.active == CadCommandKind::None);
  }
  SECTION("a slope label takes two clicks") {
    job.Run("SURFLABEL Ground, SLOPE");
    Pick(job, 10.0, 50.0);
    CHECK(job.st.drawing.cadAnnotations.empty());
    Pick(job, 60.0, 50.0);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 1);
    CHECK(job.st.drawing.cadAnnotations[0].text.find("-10") != std::string::npos);
  }
  SECTION("a click beside a contour labels that contour, on it") {
    job.Run("SURFLABEL Ground, CONTOUR");  // 2 ft contours, so one every 20 ft east
    Pick(job, 43.0, 25.0);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 1);
    CHECK(std::abs(job.st.drawing.cadAnnotations[0].insX - 40.0) < 1e-6);
    CHECK(job.st.drawing.cadAnnotations[0].surfaceLabelValues == std::vector<double>{106.0});
  }
  SECTION("a line across the contours labels the major ones, every 4 ft, in one undo step") {
    job.Run("SURFLABEL Ground, CONTOUR, GUIDE");
    Pick(job, 5.0, 50.0);
    Pick(job, 95.0, 50.0);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 2);  // 104 and 108; 100 is past the end of the line
    CancelActiveCommand(job.st, job.log);
    job.Run("UNDO");
    CHECK(job.st.drawing.cadAnnotations.empty());
  }
  SECTION("a click off the surface adds nothing and asks again") {
    job.Run("SURFLABEL Ground, SPOT");
    Pick(job, 500.0, 500.0);
    CHECK(job.st.drawing.cadAnnotations.empty());
    CHECK(job.st.active == CadCommandKind::SurfaceLabelPick);
  }
}

TEST_CASE("A line of sight is picked, with heights that default", "[surface][surfacepick]") {
  Job typed = Hillside(), picked = Hillside();
  typed.Run("SURFACEVISIBILITY Ground, LOS, 2000010, 1000050, 5.5, 2000090, 1000050, 0");
  picked.Run("SURFACEVISIBILITY Ground, LOS");
  Pick(picked, 10.0, 50.0);
  picked.Run("");
  Pick(picked, 90.0, 50.0);
  picked.Run("");
  REQUIRE(typed.st.drawing.userLinesFlat.size() == 6);
  CHECK(picked.st.drawing.userLinesFlat == typed.st.drawing.userLinesFlat);
  CHECK(picked.st.active == CadCommandKind::None);
}

TEST_CASE("A legend is not asked for when its analysis has not been run", "[surface][surfacepick]") {
  Job job = Hillside();
  const std::string said = job.Run("SURFACELEGEND Ground, SLOPE");
  CHECK(said.find("Run that analysis first") != std::string::npos);
  CHECK(job.st.active == CadCommandKind::None);
  job.Run("SURFACELEGEND Ground, CONTOUR");
  Pick(job, 120.0, 90.0);
  REQUIRE(job.st.drawing.cadTables.size() == 1);
  CHECK(std::abs(job.st.drawing.cadTables[0].insX - 120.0) < 1e-6);
}

TEST_CASE("Drape asks for its lines and links them", "[surface][surfacepick]") {
  Job job = Hillside();
  job.st.drawing.pushLine(CadLineRecord{10.0, 10.0, 0.0, 50.0, 10.0, 0.0});
  job.st.drawing.userLineAttrs.push_back({});
  job.st.selection = {{SelectedEntity::Type::Surface, 0}};
  StartDrapePickCommand(job.st, "Ground", job.log);
  CHECK(job.st.selection.empty());
  job.Run("");
  CHECK(job.st.active == CadCommandKind::DrapePick);  // nothing picked yet, so it still waits
  job.st.selection = {{SelectedEntity::Type::LineSeg, 0}};
  job.Run("");
  CHECK(job.st.active == CadCommandKind::None);
  CHECK(std::abs(job.st.drawing.userLinesFlat[2] - 109.0) < 1e-6);
  CHECK(std::abs(job.st.drawing.userLinesFlat[5] - 105.0) < 1e-6);
}

TEST_CASE("A volume table goes where it is clicked", "[surface][surfacepick]") {
  Job job = Hillside();
  CHECK(job.Run("VOLTABLE PICK").find("no volume result") != std::string::npos);
  CHECK(job.st.active == CadCommandKind::None);
  job.Run("VOLUMES Ground, Ground");
  job.Run("VOLTABLE PICK");
  Pick(job, 30.0, 40.0);
  REQUIRE(job.st.drawing.cadTables.size() == 1);
  CHECK(std::abs(job.st.drawing.cadTables[0].insX - 30.0) < 1e-6);
  CHECK(std::abs(job.st.drawing.cadTables[0].insY - 40.0) < 1e-6);
}
