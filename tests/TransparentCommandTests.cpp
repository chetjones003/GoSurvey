#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CadCommands.hpp"
#include "engine/StepEngine.hpp"
#include "engine/TransparentCommand.hpp"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace {

void SubmitLine(AppCommandState& st, const char* text, std::vector<std::string>& log) {
  char buf[256];
  std::strncpy(buf, text, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  ProcessCommandLineSubmit(buf, static_cast<int>(sizeof(buf)), st, log);
}

}  // namespace

TEST_CASE("TransparentCommand: PLINE + 'BD one-shot, step-by-step, Reverse, and two-stage Esc", "[Commands][Transparent]") {
  AppCommandState st;
  std::vector<std::string> log;

  SubmitLine(st, "POLYLINE", log);
  REQUIRE(st.active == AppCommandState::Kind::Polyline);
  SubmitLine(st, "0,0", log);

  // Enter 'BD with inline one-shot N45-30-30E 100 and check angleInputDdmmss toggle
  st.angleInputDdmmss = true;
  SubmitLine(st, "'bd N00.0000E 100", log);
  REQUIRE(st.transparentSession != nullptr);
  CHECK(stepengine::ActiveTransparentCode(st) == "'BD");

  // Classic step-by-step: Quadrant 1 (NE), Bearing 90, Distance 50 -> (50, 100)
  SubmitLine(st, "1", log);
  SubmitLine(st, "90", log);
  SubmitLine(st, "50", log);

  // Live preview check before committing next shot
  const auto preview = stepengine::BuildTransparentPreview(st, "S00.0000E 100", 0.0, 0.0);
  CHECK(preview.active);
  CHECK(preview.showCompass);
  CHECK(preview.hasTarget);
  CHECK(preview.targetLocal.x == Catch::Approx(50.0).margin(1e-6));
  CHECK(preview.targetLocal.y == Catch::Approx(0.0).margin(1e-6));
  CHECK(preview.hasClosure);
  CHECK(preview.closureDist == Catch::Approx(50.0).margin(1e-6));

  // Reverse test: Q1 -> N00E -> R flips to S00W (180 deg) -> dist 100 -> (50, 0)
  SubmitLine(st, "N00.0000E", log);
  SubmitLine(st, "R", log);
  SubmitLine(st, "100", log);

  // First Esc pops ONLY 'BD; PLINE stays alive!
  CancelActiveCommand(st, log);
  CHECK(st.transparentSession == nullptr);
  REQUIRE(st.active == AppCommandState::Kind::Polyline);

  // Finish PLINE with blank Enter
  SubmitLine(st, "", log);
  CHECK(st.active == AppCommandState::Kind::None);
  REQUIRE(st.drawing.userPolylineOffsets.size() == 2);
  REQUIRE(st.drawing.vertexCount() == 4);
  CHECK(st.drawing.vertex(0).x == Catch::Approx(0.0).margin(1e-6));
  CHECK(st.drawing.vertex(0).y == Catch::Approx(0.0).margin(1e-6));
  CHECK(st.drawing.vertex(1).x == Catch::Approx(0.0).margin(1e-6));
  CHECK(st.drawing.vertex(1).y == Catch::Approx(100.0).margin(1e-6));
  CHECK(st.drawing.vertex(2).x == Catch::Approx(50.0).margin(1e-6));
  CHECK(st.drawing.vertex(2).y == Catch::Approx(100.0).margin(1e-6));
  CHECK(st.drawing.vertex(3).x == Catch::Approx(50.0).margin(1e-6));
  CHECK(st.drawing.vertex(3).y == Catch::Approx(0.0).margin(1e-6));
}

TEST_CASE("TransparentCommand: LINE + 'AD and 'SS turned angles", "[Commands][Transparent]") {
  AppCommandState st;
  std::vector<std::string> log;

  SubmitLine(st, "LINE", log);
  SubmitLine(st, "0,0", log);
  SubmitLine(st, "100,0", log);  // First segment East (90 deg). Occupied=(100,0), auto-BS=(0,0) (Az 270 deg)

  // 'AD turns Right 90 deg from West -> due North (0 deg), dist 40 -> (100, 40)
  SubmitLine(st, "'ad 90 40", log);
  REQUIRE(st.drawing.lineCount() == 2);
  CHECK(st.drawing.line(1).x1 == Catch::Approx(100.0).margin(1e-6));
  CHECK(st.drawing.line(1).y1 == Catch::Approx(40.0).margin(1e-6));

  // Switch to Angle Left 90 deg from new BS (100,0) (South = 180 deg) -> East (90 deg), dist 25 -> (125, 40)
  SubmitLine(st, "L", log);
  SubmitLine(st, "90 25", log);
  REQUIRE(st.drawing.lineCount() == 3);
  CHECK(st.drawing.line(2).x1 == Catch::Approx(125.0).margin(1e-6));
  CHECK(st.drawing.line(2).y1 == Catch::Approx(40.0).margin(1e-6));
}

TEST_CASE("TransparentCommand: 'NE survey order (Northing, Easting)", "[Commands][Transparent]") {
  AppCommandState st;
  std::vector<std::string> log;

  SubmitLine(st, "LINE", log);
  // N=500, E=200 => local X=200, Y=500
  SubmitLine(st, "'ne 500,200", log);
  SubmitLine(st, "600,250", log);
  CancelActiveCommand(st, log);  // exit 'NE
  CancelActiveCommand(st, log);  // exit LINE

  REQUIRE(st.drawing.lineCount() == 1);
  CHECK(st.drawing.line(0).x0 == Catch::Approx(200.0).margin(1e-6));
  CHECK(st.drawing.line(0).y0 == Catch::Approx(500.0).margin(1e-6));
  CHECK(st.drawing.line(0).x1 == Catch::Approx(250.0).margin(1e-6));
  CHECK(st.drawing.line(0).y1 == Catch::Approx(600.0).margin(1e-6));
}

TEST_CASE("TransparentCommand: 'PN point number range and code filter", "[Commands][Transparent]") {
  AppCommandState st;
  std::vector<std::string> log;

  auto addPt = [&](int id, double e, double n, double z, const char* desc) {
    SurveyPoint p;
    p.id = id;
    p.easting = e;
    p.northing = n;
    p.elevation = z;
    p.rawDescription = desc;
    p.description = desc;
    st.drawing.surveyPoints.push_back(p);
  };
  addPt(101, 10.0, 20.0, 100.5, "EP");
  addPt(102, 30.0, 25.0, 101.0, "EP");
  addPt(103, 50.0, 22.0, 102.0, "TREE");
  addPt(104, 70.0, 30.0, 103.5, "EP");

  SubmitLine(st, "POLYLINE", log);
  SubmitLine(st, "'pn", log);

  // Live preview of range with code filter "101-104 EP" -> 3 points (101, 102, 104)
  const auto prev = stepengine::BuildTransparentPreview(st, "101-104 EP", 0.0, 0.0);
  REQUIRE(prev.chainLocal.size() == 3);
  CHECK(prev.chainLocal[0].x == Catch::Approx(10.0));
  CHECK(prev.chainLocal[1].x == Catch::Approx(30.0));
  CHECK(prev.chainLocal[2].x == Catch::Approx(70.0));

  SubmitLine(st, "101-104 EP", log);
  CancelActiveCommand(st, log);  // exit 'PN
  SubmitLine(st, "", log);       // finish PLINE

  REQUIRE(st.drawing.userPolylineOffsets.size() == 2);
  REQUIRE(st.drawing.vertexCount() == 3);
  CHECK(st.drawing.vertex(0).x == Catch::Approx(10.0));
  CHECK(st.drawing.vertex(0).y == Catch::Approx(20.0));
  CHECK(st.drawing.vertex(2).x == Catch::Approx(70.0));
  CHECK(st.drawing.vertex(2).y == Catch::Approx(30.0));
}

TEST_CASE("TransparentCommand: 'SO alignment station & offset", "[Commands][Transparent]") {
  AppCommandState st;
  std::vector<std::string> log;

  alignment::Alignment al;
  al.name = "MainCL";
  REQUIRE(al.AppendTangent({0.0, 0.0}, 0.0, 500.0));
  st.drawing.alignments.push_back(al);

  SubmitLine(st, "LINE", log);
  SubmitLine(st, "'so 1+00 -20", log);  // STA 100, 20 LT => (-20, 100)
  SubmitLine(st, "2+00 25", log);       // STA 200, 25 RT => (25, 200)
  CancelActiveCommand(st, log);         // exit 'SO
  CancelActiveCommand(st, log);         // exit LINE

  REQUIRE(st.drawing.lineCount() == 1);
  CHECK(st.drawing.line(0).x0 == Catch::Approx(-20.0).margin(1e-6));
  CHECK(st.drawing.line(0).y0 == Catch::Approx(100.0).margin(1e-6));
  CHECK(st.drawing.line(0).x1 == Catch::Approx(25.0).margin(1e-6));
  CHECK(st.drawing.line(0).y1 == Catch::Approx(200.0).margin(1e-6));
}

TEST_CASE("TransparentCommand: 'BI bearing-bearing intersection and 'ML match length", "[Commands][Transparent]") {
  AppCommandState st;
  std::vector<std::string> log;

  // Existing line of length 75
  st.drawing.pushLine(CadLineRecord{0.0, 0.0, 0.0, 75.0, 0.0, 0.0});
  st.drawing.userLineAttrs.emplace_back();

  // Use 'BI inside CIRCLE to place center at intersection of (0,0) N0E and (100,50) N90W => (0,50)
  SubmitLine(st, "CIRCLE", log);
  SubmitLine(st, "'bi", log);
  SubmitLine(st, "0,0", log);
  SubmitLine(st, "N00.0000E", log);
  SubmitLine(st, "100,50", log);
  SubmitLine(st, "N90.0000W", log);
  CHECK(st.transparentSession == nullptr);  // one-shot auto-exits

  // Now CIRCLE asks for radius: use 'ML to pick the 75-unit line!
  SubmitLine(st, "'ml", log);
  REQUIRE(st.transparentSession != nullptr);
  SubmitViewportPick(st, 30.0, 0.0, log);

  CHECK(st.active == AppCommandState::Kind::None);
  REQUIRE(st.drawing.circleCount() == 1);
  CHECK(st.drawing.circle(0).cx == Catch::Approx(0.0).margin(1e-6));
  CHECK(st.drawing.circle(0).cy == Catch::Approx(50.0).margin(1e-6));
  CHECK(st.drawing.circle(0).r == Catch::Approx(75.0).margin(1e-6));
}

TEST_CASE("TransparentCommand: 'CAL inline expression with END + CEN + INT + [0, 1, 0] snaps", "[Commands][Transparent][Calc]") {
  AppCommandState st;
  std::vector<std::string> log;

  SubmitLine(st, "LINE", log);
  SubmitLine(st, "0,0", log);

  // Start 'CAL inline with 3 snaps + vector offset
  SubmitLine(st, "'cal end + cen + int + [0, 1, 0]", log);
  REQUIRE(st.transparentSession != nullptr);
  CHECK(stepengine::ActiveTransparentCode(st) == "'CAL");
  // Snap 1 armed: Endpoint (ordinal 0)
  CHECK(st.objectSnapKindOverrideValid);
  CHECK(st.objectSnapKindOverrideKind == 0);

  SubmitViewportPick(st, 10.0, 20.0, log);  // END
  // Snap 2 armed: Center (ordinal 2)
  CHECK(st.objectSnapKindOverrideValid);
  CHECK(st.objectSnapKindOverrideKind == 2);

  SubmitViewportPick(st, 30.0, 40.0, log);  // CEN
  // Snap 3 armed: Intersection (ordinal 7)
  CHECK(st.objectSnapKindOverrideValid);
  CHECK(st.objectSnapKindOverrideKind == 7);

  SubmitViewportPick(st, 50.0, 60.0, log);  // INT -> evaluates (90, 121, 0) and feeds LINE!
  CHECK(st.transparentSession == nullptr);
  CHECK_FALSE(st.objectSnapKindOverrideValid);
  REQUIRE(st.drawing.lineCount() == 1);
  CHECK(st.drawing.line(0).x1 == Catch::Approx(90.0).margin(1e-6));
  CHECK(st.drawing.line(0).y1 == Catch::Approx(121.0).margin(1e-6));

  // Scalar 'CAL into CIRCLE radius
  CancelActiveCommand(st, log);
  SubmitLine(st, "CIRCLE", log);
  SubmitLine(st, "0,0", log);
  SubmitLine(st, "'cal sqrt(30^2 + 40^2) * 2", log);
  CHECK(st.active == AppCommandState::Kind::None);
  REQUIRE(st.drawing.circleCount() == 1);
  CHECK(st.drawing.circle(0).r == Catch::Approx(100.0).margin(1e-6));
}

TEST_CASE("TransparentCommand: a 'CAL point keeps its own elevation over the snap it was picked with",
          "[Commands][Transparent][Calc]") {
  AppCommandState st;
  std::vector<std::string> log;
  SubmitLine(st, "LINE", log);
  SubmitLine(st, "0,0", log);
  SubmitLine(st, "'cal end + [0.5, 0.5, -1]", log);
  st.viewportSnapPickValid = true;
  st.viewportSnapPickLocalZ = 3.5;
  SubmitViewportPick(st, 2.0, 2.0, log);
  REQUIRE(st.drawing.lineCount() == 1);
  CHECK(st.drawing.line(0).x1 == Catch::Approx(2.5));
  CHECK(st.drawing.line(0).z1 == Catch::Approx(2.5));
}
