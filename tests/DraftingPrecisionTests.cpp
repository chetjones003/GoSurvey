// LINE and POLYLINE keep a typed distance exact at survey coordinates.
//
// Reported from the field: with ORTHO on near (5000, 5000), typing 7.699 drew a line 7.6988 long and
// typing .8229 drew one .8230 long. The document origin only moves past 100,000 ft, so local
// coordinates stay near 5,000, where a float is spaced about 0.0005 ft apart. The store is double
// (ADR-054), but the drafting anchor, the vertex submit and the ortho/polar/bearing helpers were
// float, so every typed distance and every picked second point was rounded on its way in.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "CadCommands.hpp"

namespace {

void Submit(AppCommandState& st, const std::string& text, std::vector<std::string>& log) {
  char buf[256];
  std::snprintf(buf, sizeof(buf), "%s", text.c_str());
  ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
}

AppCommandState Drawing() {
  AppCommandState st;
  st.documents.resize(2);
  st.activeDrawingIdx = 1;
  return st;
}

double LineLength(const AppCommandState& st, size_t i) {
  const auto& v = st.drawing.userLinesFlat;
  REQUIRE(v.size() >= (i + 1) * 6);
  return std::hypot(v[i * 6 + 3] - v[i * 6], v[i * 6 + 4] - v[i * 6 + 1]);
}

double PolylineSegmentLength(const AppCommandState& st, size_t seg) {
  const auto& v = st.drawing.userPolylineVerts;
  REQUIRE(v.size() >= (seg + 2) * 3);
  return std::hypot(v[(seg + 1) * 3] - v[seg * 3], v[(seg + 1) * 3 + 1] - v[seg * 3 + 1]);
}

// Far below the 0.0001 ft the field reports at, far above double rounding at 5,000 ft (~1e-12).
constexpr double kTol = 1e-9;

// A start point whose coordinates a float cannot hold: 5280.4321 rounds to 5280.43212890625.
constexpr const char* kStart = "5280.4321,4975.1234";

}  // namespace

TEST_CASE("LINE with ORTHO keeps a typed distance exact near 5,000 ft", "[draft][precision]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "LINE", log);
  Submit(st, kStart, log);
  st.orthoMode = true;
  st.uiCursorWorldX = 5300.f;  // east of the anchor
  st.uiCursorWorldY = 4975.f;
  Submit(st, "7.699", log);
  st.uiCursorWorldX = 5288.f;  // north of the new anchor
  st.uiCursorWorldY = 4990.f;
  Submit(st, ".8229", log);
  REQUIRE(st.drawing.userLinesFlat.size() == 12);
  CHECK(std::fabs(LineLength(st, 0) - 7.699) < kTol);
  CHECK(std::fabs(LineLength(st, 1) - 0.8229) < kTol);
  CHECK(st.drawing.userLinesFlat[0] == 5280.4321);
  CHECK(st.drawing.userLinesFlat[1] == 4975.1234);
  // Ortho keeps the segment square: the second end shares the first end's Y exactly.
  CHECK(st.drawing.userLinesFlat[4] == st.drawing.userLinesFlat[1]);
}

TEST_CASE("LINE keeps typed relative and absolute points exact near 5,000 ft", "[draft][precision]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "LINE", log);
  Submit(st, kStart, log);
  Submit(st, "@7.699,0", log);
  Submit(st, "5288.1311,4976.1234", log);
  REQUIRE(st.drawing.userLinesFlat.size() == 12);
  CHECK(std::fabs(LineLength(st, 0) - 7.699) < kTol);
  CHECK(st.drawing.userLinesFlat[9] == 5288.1311);
  CHECK(st.drawing.userLinesFlat[10] == 4976.1234);
}

TEST_CASE("LINE keeps a clicked second point exact near 5,000 ft", "[draft][precision]") {
  // Every click after the first passes through the ORTHO/POLAR constraint, even with both off.
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "LINE", log);
  SubmitViewportPick(st, 5280.4321, 4975.1234, log);
  SubmitViewportPick(st, 5288.1311, 4975.1234, log);
  REQUIRE(st.drawing.userLinesFlat.size() == 6);
  CHECK(st.drawing.userLinesFlat[0] == 5280.4321);
  CHECK(st.drawing.userLinesFlat[3] == 5288.1311);
  CHECK(std::fabs(LineLength(st, 0) - 7.699) < kTol);

  // With ORTHO on, the locked axis is the anchor's own coordinate, not a rounded copy of it.
  st.orthoMode = true;
  SubmitViewportPick(st, 5288.1311 + 0.01, 4975.1234 + 0.8229, log);
  REQUIRE(st.drawing.userLinesFlat.size() == 12);
  CHECK(st.drawing.userLinesFlat[9] == 5288.1311);
  CHECK(std::fabs(LineLength(st, 1) - 0.8229) < kTol);
}

TEST_CASE("LINE bearing lock keeps a typed distance exact near 5,000 ft", "[draft][precision]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "LINE", log);
  Submit(st, kStart, log);
  Submit(st, "A 90", log);  // due east
  Submit(st, "7.699", log);
  REQUIRE(st.drawing.userLinesFlat.size() == 6);
  CHECK(std::fabs(LineLength(st, 0) - 7.699) < kTol);
}

TEST_CASE("LINE with ORTHO under a rotated UCS keeps a typed distance exact", "[draft][precision]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  const double c = std::cos(0.5), s = std::sin(0.5);
  st.activeUcs.origin = {5000.0, 5000.0, 0.0};
  st.activeUcs.xAxis = {c, s, 0.0};
  st.activeUcs.yAxis = {-s, c, 0.0};
  st.activeUcs.zAxis = {0.0, 0.0, 1.0};
  Submit(st, "LINE", log);
  SubmitViewportPick(st, 5280.4321, 4975.1234, log);
  st.orthoMode = true;
  st.uiCursorWorldX = static_cast<float>(5280.4321 + 20.0 * c);  // along the UCS X axis
  st.uiCursorWorldY = static_cast<float>(4975.1234 + 20.0 * s);
  Submit(st, "7.699", log);
  REQUIRE(st.drawing.userLinesFlat.size() == 6);
  CHECK(std::fabs(LineLength(st, 0) - 7.699) < kTol);
}

TEST_CASE("POLYLINE with ORTHO keeps typed distances exact near 5,000 ft", "[draft][precision]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "POLYLINE", log);
  Submit(st, kStart, log);
  st.orthoMode = true;
  st.uiCursorWorldX = 5300.f;
  st.uiCursorWorldY = 4975.f;
  Submit(st, "7.699", log);
  st.uiCursorWorldX = 5288.f;
  st.uiCursorWorldY = 4990.f;
  Submit(st, ".8229", log);
  st.orthoMode = false;
  Submit(st, "@-3.3333,0", log);
  SubmitViewportPick(st, 5280.4321, 4900.0001, log);
  Submit(st, "END", log);
  REQUIRE(st.drawing.userPolylineVerts.size() == 15);
  CHECK(st.drawing.userPolylineVerts[0] == 5280.4321);
  CHECK(st.drawing.userPolylineVerts[1] == 4975.1234);
  CHECK(std::fabs(PolylineSegmentLength(st, 0) - 7.699) < kTol);
  CHECK(std::fabs(PolylineSegmentLength(st, 1) - 0.8229) < kTol);
  CHECK(std::fabs(PolylineSegmentLength(st, 2) - 3.3333) < kTol);
  CHECK(st.drawing.userPolylineVerts[12] == 5280.4321);
  CHECK(st.drawing.userPolylineVerts[13] == 4900.0001);
}

TEST_CASE("LINE and POLYLINE refuse a typed distance past the storable range", "[draft][precision]") {
  // A double carries a typed 1e300 to the commit; the float parse used to stop it earlier (issue #122).
  for (const char* cmd : {"LINE", "POLYLINE"}) {
    AppCommandState st = Drawing();
    std::vector<std::string> log;
    Submit(st, cmd, log);
    Submit(st, kStart, log);
    st.orthoMode = true;
    st.uiCursorWorldX = 5300.f;
    st.uiCursorWorldY = 4975.f;
    Submit(st, "1e300", log);
    Submit(st, "7.699", log);
    if (std::string(cmd) == "POLYLINE")
      Submit(st, "END", log);
    INFO(cmd);
    const auto& stored = std::string(cmd) == "LINE" ? st.drawing.userLinesFlat : st.drawing.userPolylineVerts;
    for (double v : stored)
      CHECK(std::fabs(v) < 1e7);
    CHECK(stored.size() == 6u);  // the refused point is skipped; 7.699 still draws one segment
  }
}

TEST_CASE("DIST and INVERSE read an exact distance between picks near 5,000 ft", "[draft][precision]") {
  // The two checks a user reaches for to verify a line. Picked as floats, the 7.699 span read 7.6987.
  for (const char* cmd : {"DIST", "INVERSE"}) {
    AppCommandState st = Drawing();
    std::vector<std::string> log;
    Submit(st, cmd, log);
    SubmitViewportPick(st, 5280.4321, 4975.1234, log);
    SubmitViewportPick(st, 5288.1311, 4975.1234, log);
    INFO(cmd);
    REQUIRE(!log.empty());
    bool found = false;
    for (const auto& l : log)
      found = found || l.find("7.6990") != std::string::npos;
    CHECK(found);
  }
}

TEST_CASE("LINE bearing lock keeps a non-round bearing's direction exact", "[draft][precision]") {
  // 296.7926388 degrees is spaced ~3e-5 degrees apart as a float: ~0.0005 ft at the end of 1,000 ft.
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "LINE", log);
  Submit(st, kStart, log);
  Submit(st, "A 296.7926388", log);
  Submit(st, "1000", log);
  REQUIRE(st.drawing.userLinesFlat.size() == 6);
  const double th = (90.0 - 296.7926388) * 3.14159265358979323846 / 180.0;
  CHECK(std::fabs(st.drawing.userLinesFlat[3] - (5280.4321 + 1000.0 * std::cos(th))) < 1e-7);
  CHECK(std::fabs(st.drawing.userLinesFlat[4] - (4975.1234 + 1000.0 * std::sin(th))) < 1e-7);
}

TEST_CASE("LINE and POLYLINE refuse a zero ORTHO distance", "[draft][precision]") {
  for (const char* cmd : {"LINE", "POLYLINE"}) {
    AppCommandState st = Drawing();
    std::vector<std::string> log;
    Submit(st, cmd, log);
    Submit(st, kStart, log);
    st.orthoMode = true;
    st.uiCursorWorldX = 5300.f;
    st.uiCursorWorldY = 4975.f;
    Submit(st, "0", log);
    INFO(cmd);
    CHECK(st.drawing.userLinesFlat.empty());
    CHECK(log.back() == "Ortho distance must be non-zero.");
  }
}

TEST_CASE("3DPOLY drops the typed Z of a refused point", "[draft][precision]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "3DPOLY", log);
  Submit(st, "10,10,0", log);
  Submit(st, "9e20,0,50", log);  // past the storable range: refused, and its Z with it
  Submit(st, "20,10", log);
  Submit(st, "END", log);
  REQUIRE(st.drawing.userPolylineVerts.size() == 6);
  CHECK(st.drawing.userPolylineVerts[5] == 0.0);
}

TEST_CASE("ID reports a picked point exactly near 5,000 ft", "[draft][precision]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "ID", log);
  SubmitViewportPick(st, 5288.1311, 4975.1234, log);
  REQUIRE(!log.empty());
  CHECK(log.back().find("5288.1311") != std::string::npos);
  CHECK(log.back().find("4975.1234") != std::string::npos);
}

// Issue #1809: FEATURELINE narrowed typed and picked points to float the same way LINE/POLYLINE did.

namespace {

double FeatureLineSegmentLength(const AppCommandState& st, size_t seg) {
  const auto& v = st.drawing.featureLineVerts;
  REQUIRE(v.size() >= (seg + 2) * 3);
  return std::hypot(v[(seg + 1) * 3] - v[seg * 3], v[(seg + 1) * 3 + 1] - v[seg * 3 + 1]);
}

}  // namespace

TEST_CASE("FEATURELINE keeps typed X,Y and @dx,dy points exact near 5,000 ft", "[draft][precision][featureline]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "FEATURELINE", log);
  Submit(st, kStart, log);       // X,Y: asks for an elevation
  Submit(st, "100.5", log);
  Submit(st, "@7.699,0", log);   // relative X,Y: asks for an elevation
  Submit(st, "101", log);
  Submit(st, "E @0,.8229,1.25", log);  // relative X,Y,Z elevation point: Z is 101 + 1.25
  Submit(st, "5288.1311,4900.0001,99", log);
  Submit(st, "END", log);
  const auto& v = st.drawing.featureLineVerts;
  REQUIRE(v.size() == 12);
  CHECK(v[0] == 5280.4321);
  CHECK(v[1] == 4975.1234);
  CHECK(std::fabs(FeatureLineSegmentLength(st, 0) - 7.699) < kTol);
  CHECK(std::fabs(FeatureLineSegmentLength(st, 1) - 0.8229) < kTol);
  CHECK(v[9] == 5288.1311);
  CHECK(v[10] == 4900.0001);
  // Elevations and the PI / elevation-point flags are unchanged.
  CHECK(v[2] == Catch::Approx(100.5));
  CHECK(v[5] == Catch::Approx(101.0));
  CHECK(v[8] == Catch::Approx(102.25));
  CHECK(v[11] == Catch::Approx(99.0));
  REQUIRE(st.drawing.featureLineElevPt.size() == 4);
  CHECK(st.drawing.featureLineElevPt[0] == 0);
  CHECK(st.drawing.featureLineElevPt[1] == 0);
  CHECK(st.drawing.featureLineElevPt[2] == 1);
  CHECK(st.drawing.featureLineElevPt[3] == 0);
}

TEST_CASE("FEATURELINE keeps clicked points exact near 5,000 ft", "[draft][precision][featureline]") {
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "FEATURELINE", log);
  SubmitViewportPick(st, 5280.4321, 4975.1234, log);
  Submit(st, "100", log);
  Submit(st, "E", log);  // the next click is an elevation point
  SubmitViewportPick(st, 5000.0, 5000.0, log);
  SubmitViewportPick(st, 5288.1311, 4975.1234, log);  // moves the pending point before its elevation
  Submit(st, "", log);   // blank Enter takes the default: the previous vertex's elevation
  Submit(st, "END", log);
  const auto& v = st.drawing.featureLineVerts;
  REQUIRE(v.size() == 6);
  CHECK(v[0] == 5280.4321);
  CHECK(v[1] == 4975.1234);
  CHECK(v[3] == 5288.1311);
  CHECK(v[4] == 4975.1234);
  CHECK(std::fabs(FeatureLineSegmentLength(st, 0) - 7.699) < kTol);
  CHECK(v[5] == Catch::Approx(100.0));
  REQUIRE(st.drawing.featureLineElevPt.size() == 2);
  CHECK(st.drawing.featureLineElevPt[0] == 0);
  CHECK(st.drawing.featureLineElevPt[1] == 1);
}

TEST_CASE("FEATURELINE refuses a typed point past the storable range", "[draft][precision][featureline]") {
  // The shared point parser refuses what the viewport cannot draw (issues #122, #1906).
  AppCommandState st = Drawing();
  std::vector<std::string> log;
  Submit(st, "FEATURELINE", log);
  Submit(st, "5280.4321,4975.1234,100", log);
  Submit(st, "1e300,0,50", log);  // refused, and its Z with it
  CHECK(log.back().rfind("FEATURELINE — click a point, or type", 0) == 0);  // asks again
  Submit(st, "E 1e300,0", log);   // refused before the elevation prompt, and its E with it
  CHECK(log.back().rfind("FEATURELINE — click a point, or type", 0) == 0);  // asks again
  Submit(st, "5288.1311,4975.1234", log);
  Submit(st, "", log);  // default elevation: the previous vertex's
  Submit(st, "END", log);
  const auto& v = st.drawing.featureLineVerts;
  REQUIRE(v.size() == 6);
  for (double c : v)
    CHECK(std::fabs(c) < 1e7);
  CHECK(v[5] == Catch::Approx(100.0));
  REQUIRE(st.drawing.featureLineElevPt.size() == 2);
  CHECK(st.drawing.featureLineElevPt[1] == 0);  // a PI: the refused point's E did not carry over
}

TEST_CASE("Commands accept both decimal and feet-and-inches measurements", "[draft][units][parser]") {
  const double fiveEight = 5.0 + 8.0 / 12.0;
  const double fiveEightHalf = 5.0 + 8.5 / 12.0;

  SECTION("LINE with ORTHO accepts decimal and feet-and-inches variations") {
    AppCommandState st = Drawing();
    std::vector<std::string> log;
    Submit(st, "LINE", log);
    Submit(st, "0,0", log);
    st.orthoMode = true;
    st.uiCursorWorldX = 100.f;
    st.uiCursorWorldY = 0.f;
    Submit(st, "5.5", log);
    Submit(st, "5'8\"", log);
    Submit(st, "5' 8\"", log);
    Submit(st, "5'-8\"", log);
    Submit(st, "5' 8 1/2\"", log);
    Submit(st, "8 1/2\"", log);
    REQUIRE(st.drawing.userLinesFlat.size() == 36);
    CHECK(std::fabs(LineLength(st, 0) - 5.5) < kTol);
    CHECK(std::fabs(LineLength(st, 1) - fiveEight) < kTol);
    CHECK(std::fabs(LineLength(st, 2) - fiveEight) < kTol);
    CHECK(std::fabs(LineLength(st, 3) - fiveEight) < kTol);
    CHECK(std::fabs(LineLength(st, 4) - fiveEightHalf) < kTol);
    CHECK(std::fabs(LineLength(st, 5) - (8.5 / 12.0)) < kTol);
    // Every segment stayed horizontal along +X (not misread as a 2D point like (5, 8/12)).
    for (size_t i = 0; i < 6; ++i)
      CHECK(st.drawing.userLinesFlat[i * 6 + 4] == 0.0);
  }

  SECTION("LINE accepts comma-separated feet-and-inches 2D and 3D coordinates") {
    AppCommandState st = Drawing();
    std::vector<std::string> log;
    Submit(st, "LINE", log);
    Submit(st, "5'8\", 10'6\"", log);
    Submit(st, "@5' 8 1/2\", 0, 2'3\"", log);
    REQUIRE(st.drawing.userLinesFlat.size() == 6);
    CHECK(st.drawing.userLinesFlat[0] == Catch::Approx(fiveEight));
    CHECK(st.drawing.userLinesFlat[1] == Catch::Approx(10.5));
    CHECK(st.drawing.userLinesFlat[3] == Catch::Approx(fiveEight + fiveEightHalf));
    CHECK(st.drawing.userLinesFlat[4] == Catch::Approx(10.5));
    CHECK(st.drawing.userLinesFlat[5] == Catch::Approx(2.25));
  }

  SECTION("CIRCLE radius/diameter, OFFSET, and ELEV accept feet-and-inches") {
    AppCommandState st = Drawing();
    std::vector<std::string> log;
    Submit(st, "CIRCLE", log);
    Submit(st, "0,0", log);
    Submit(st, "5' 8 1/2\"", log);
    REQUIRE(st.drawing.circleCount() == 1);
    CHECK(st.drawing.circle(0).r == Catch::Approx(fiveEightHalf));

    Submit(st, "CIRCLE", log);
    Submit(st, "10,0", log);
    Submit(st, "D 5'-8\"", log);
    REQUIRE(st.drawing.circleCount() == 2);
    CHECK(st.drawing.circle(1).r == Catch::Approx(fiveEight * 0.5));

    Submit(st, "ELEV 5' 8 1/2\"", log);
    CHECK(CadWorkPlaneElevation(st) == Catch::Approx(fiveEightHalf));
  }

  SECTION("Inches drawing converts feet-and-inches to inches while keeping decimals as-is") {
    AppCommandState st = Drawing();
    st.drawing.drawingInsUnits = 1;  // Inches
    std::vector<std::string> log;
    Submit(st, "LINE", log);
    Submit(st, "0,0", log);
    st.orthoMode = true;
    st.uiCursorWorldX = 1000.f;
    st.uiCursorWorldY = 0.f;
    Submit(st, "5'8\"", log);
    Submit(st, "5' 8 1/2\"", log);
    Submit(st, "5.5", log);
    REQUIRE(st.drawing.userLinesFlat.size() == 18);
    CHECK(std::fabs(LineLength(st, 0) - 68.0) < kTol);
    CHECK(std::fabs(LineLength(st, 1) - 68.5) < kTol);
    CHECK(std::fabs(LineLength(st, 2) - 5.5) < kTol);
  }
}
