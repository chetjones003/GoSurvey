// Every drawing and editing command keeps coordinates double from input to store (issue #1906).
//
// Reported from the field: two points on easting 3403.776 read an azimuth of 179.9997 instead of 180,
// and a 403 ft course read 402.9999. A float holds 3403.776 as 3403.775879, and the command prompt's base
// point went through one. #1668, #1808 and #1809 were the same defect in other commands, so these cases
// sweep the commands rather than the one that was reported.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "CadDynInput.hpp"
#include "DwgIo.hpp"
#include "DxfIo.hpp"

namespace {

// Far below the 0.0001 ft the readouts show, far above double rounding at 5,000 ft (~1e-12).
constexpr double kExact = 1e-9;
constexpr double kE = 3403.776;  // the reported easting: float holds it 0.000121 ft low
constexpr double kN = 5012.3457;

struct Run {
  AppCommandState st;
  std::vector<std::string> log;

  Run() {
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
  }
  void Cmd(const std::string& text) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", text.c_str());
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
  }
  void Pick(double x, double y) { SubmitViewportPick(st, x, y, log); }
  void Line(double x0, double y0, double x1, double y1) {
    st.drawing.pushLine(CadLineRecord{x0, y0, 0.0, x1, y1, 0.0});
    st.drawing.userLineAttrs.push_back(EntityAttributes{});
  }
  void Select(SelectedEntity::Type type, int index) { st.selection.push_back({type, index}); }
  void CheckLine(size_t i, double x0, double y0, double x1, double y1) {
    REQUIRE(st.drawing.lineCount() > i);
    const CadLineRecord l = st.drawing.line(i);
    INFO("line " << i << ": " << l.x0 - x0 << " " << l.y0 - y0 << " " << l.x1 - x1 << " " << l.y1 - y1);
    CHECK(std::fabs(l.x0 - x0) < kExact);
    CHECK(std::fabs(l.y0 - y0) < kExact);
    CHECK(std::fabs(l.x1 - x1) < kExact);
    CHECK(std::fabs(l.y1 - y1) < kExact);
  }
};

void Near(double got, double want) {
  INFO("got " << got << ", want " << want << ", off by " << got - want);
  CHECK(std::fabs(got - want) < kExact);
}

}  // namespace

TEST_CASE("Distance/Angle boxes read 180 between points on one easting", "[precision][issue1906]") {
  for (const char* command : {"LINE", "POLYLINE"}) {
    INFO(command);
    Run r;
    r.Cmd(command);
    r.Pick(kE, kN);
    const CadDynInputPrompt prompt = CadDynInputPromptFor(r.st);
    REQUIRE(prompt.haveBase);
    const auto south =
        CadDynInputLive(r.st, prompt, dyninput::Mode::RelativePolar, kE, kN - 19.9381, 0.0);
    Near(south.v[0], 19.9381);
    Near(south.v[1], 270.0);  // internal math angle: azimuth 180
    const auto west = CadDynInputLive(r.st, prompt, dyninput::Mode::RelativePolar, kE - 403.0, kN, 0.0);
    Near(west.v[0], 403.0);
    Near(west.v[1], 180.0);  // azimuth 270

    // What the boxes print, at the reported four decimals.
    dyninput::Group g;
    dyninput::Reset(g, dyninput::Mode::RelativePolar, false);
    CHECK(dyninput::ShownText(g, south, 0, 4) == "19.9381");
    CHECK(dyninput::ShownText(g, south, 1, 4) == "180.0000");
    CHECK(dyninput::ShownText(g, west, 0, 4) == "403.0000");
    CHECK(dyninput::ShownText(g, west, 1, 4) == "270.0000");
  }
}

TEST_CASE("The Angle box never prints 360.0000 or -0.0000 for due north", "[precision][issue1906]") {
  dyninput::Group g;
  dyninput::Reset(g, dyninput::Mode::RelativePolar, false);
  for (const double mathDeg : {90.0, 90.0 + 1e-10, 90.0 - 1e-10}) {
    dyninput::Live live;
    live.v[0] = 10.0;
    live.v[1] = mathDeg;
    CHECK(dyninput::ShownText(g, live, 1, 4) == "0.0000");
  }
  dyninput::Reset(g, dyninput::Mode::Relative, false);
  dyninput::Live live;
  live.v[0] = -1e-12;
  CHECK(dyninput::ShownText(g, live, 0, 4) == "0.0000");
}

TEST_CASE("A typed distance or angle box commits at full precision", "[precision][issue1906]") {
  Run r;
  r.Cmd("LINE");
  r.Pick(kE, kN);
  dyninput::Group g;
  dyninput::Reset(g, dyninput::Mode::RelativePolar, false);
  dyninput::TypeText(g, "1234.5678");
  const auto live = CadDynInputLive(r.st, CadDynInputPromptFor(r.st), g.mode, kE + 30.0, kN + 40.0, 0.0);
  r.Cmd(dyninput::Compose(g, live));
  r.CheckLine(0, kE, kN, kE + 1234.5678 * 0.6, kN + 1234.5678 * 0.8);
}

TEST_CASE("MOVE and COPY land exactly on the picked point", "[precision][issue1906]") {
  for (const bool copy : {false, true}) {
    Run r;
    r.Line(kE, kN, kE + 7.699, kN);
    r.Select(SelectedEntity::Type::LineSeg, 0);
    r.Cmd(copy ? "COPY" : "MOVE");
    r.Pick(kE, kN);
    r.Pick(3806.7771, 4990.0013);
    r.CheckLine(copy ? 1 : 0, 3806.7771, 4990.0013, 3806.7771 + 7.699, 4990.0013);
  }
}

TEST_CASE("ROTATE, SCALE and MIRROR keep the base point fixed", "[precision][issue1906]") {
  const std::string base = "3403.776,5012.3457";
  {
    Run r;
    r.Line(kE, kN, kE + 7.699, kN);
    r.Select(SelectedEntity::Type::LineSeg, 0);
    r.Cmd("ROTATE");
    r.Cmd(base);
    r.Cmd("90");  // clockwise
    r.CheckLine(0, kE, kN, kE, kN - 7.699);
  }
  {
    Run r;
    r.Line(kE, kN, kE + 7.699, kN);
    r.Select(SelectedEntity::Type::LineSeg, 0);
    r.Cmd("SCALE");
    r.Cmd(base);
    r.Cmd("1.1");
    r.CheckLine(0, kE, kN, kE + 7.699 * 1.1, kN);
  }
  {
    Run r;
    r.Line(kE, kN, kE + 7.699, kN);
    r.Select(SelectedEntity::Type::LineSeg, 0);
    r.Cmd("MIRROR");
    r.Pick(kE, kN);
    r.Pick(kE, kN + 33.3331);
    r.Cmd("");
    r.CheckLine(1, kE, kN, kE - 7.699, kN);
  }
}

TEST_CASE("OFFSET keeps the typed distance", "[precision][issue1906]") {
  Run r;
  r.Line(kE, kN, kE, kN + 40.1);
  r.Cmd("OFFSET");
  r.Cmd("7.699");
  r.Pick(kE, kN + 20.0);
  r.Pick(kE + 5.0, kN + 20.0);
  r.CheckLine(1, kE + 7.699, kN, kE + 7.699, kN + 40.1);
}

TEST_CASE("STRETCH moves an endpoint exactly", "[precision][issue1906]") {
  Run r;
  r.Line(kE, kN, kE + 40.1, kN);
  r.Cmd("STRETCH");
  r.st.selBoxWaitingSecond = true;
  r.st.selBoxAnchorX = kE + 30.0;
  r.st.selBoxAnchorY = kN - 10.0;
  SubmitViewportPick(r.st, kE + 50.0, kN + 10.0, r.log, false, false);
  if (r.st.drawing.lineCount() == 1 && r.st.active == AppCommandState::Kind::Stretch) {
    r.Pick(kE, kN);
    r.Pick(kE + 7.699, kN);
  }
  r.CheckLine(0, kE, kN, kE + 40.1 + 7.699, kN);
}

TEST_CASE("FILLET and CHAMFER cut at the exact distance", "[precision][issue1906]") {
  {
    Run r;
    r.Line(kE, kN, kE + 40.1, kN);
    r.Line(kE, kN, kE, kN + 40.1);
    r.Cmd("FILLET");
    r.Cmd("R");
    r.Cmd("7.699");
    r.Pick(kE + 30.0, kN);
    r.Pick(kE, kN + 30.0);
    REQUIRE(r.st.drawing.userArcs.size() == 1);
    const CadArc& a = r.st.drawing.userArcs[0];
    Near(a.cx, kE + 7.699);
    Near(a.cy, kN + 7.699);
    Near(a.r, 7.699);
    Near(std::fabs(static_cast<double>(a.sweepRad)), 1.57079632679489661923);
  }
  {
    Run r;
    r.Line(kE, kN, kE + 40.1, kN);
    r.Line(kE, kN, kE, kN + 40.1);
    r.Cmd("CHAMFER");
    r.Cmd("D");
    r.Cmd("7.699");
    r.Cmd("7.699");
    r.Pick(kE + 30.0, kN);
    r.Pick(kE, kN + 30.0);
    REQUIRE(r.st.drawing.lineCount() == 3);
    const CadLineRecord cut = r.st.drawing.line(2);
    Near(std::hypot(cut.x1 - cut.x0, cut.y1 - cut.y0), 7.699 * std::sqrt(2.0));
  }
}

TEST_CASE("TRIM and EXTEND meet the cutting edge exactly", "[precision][issue1906]") {
  {
    Run r;
    r.Line(kE, kN - 10.0, kE, kN + 10.0);
    r.Line(kE - 20.1, kN, kE + 20.1, kN);
    r.Select(SelectedEntity::Type::LineSeg, 0);
    r.Cmd("TRIM");
    SubmitTrimViewportPick(r.st, kE + 15.0, kN, 1.f, r.log);
    r.CheckLine(1, kE - 20.1, kN, kE, kN);
  }
  {
    Run r;
    r.Line(kE, kN - 10.0, kE, kN + 10.0);
    r.Line(kE - 20.1, kN, kE - 5.0, kN);
    r.Cmd("EXTEND");
    r.Pick(kE, kN + 5.0);
    r.Cmd("");
    r.Pick(kE - 6.0, kN);
    r.CheckLine(1, kE - 20.1, kN, kE, kN);
  }
}

TEST_CASE("LENGTHEN reaches the typed total", "[precision][issue1906]") {
  Run r;
  r.Line(kE, kN, kE + 7.0, kN);
  r.Cmd("LENGTHEN");
  r.Cmd("T");
  r.Cmd("19.9381");
  r.Pick(kE + 6.5, kN);
  r.CheckLine(0, kE, kN, kE + 19.9381, kN);
}

TEST_CASE("CIRCLE, ARC and RECT keep their picked points", "[precision][issue1906]") {
  {
    Run r;
    r.Cmd("CIRCLE");
    r.Pick(kE, kN);
    r.Cmd("7.699");
    REQUIRE(r.st.drawing.circleCount() == 1);
    const auto c = r.st.drawing.circle(0);
    Near(c.cx, kE);
    Near(c.cy, kN);
    Near(c.r, 7.699);
  }
  {
    Run r;
    r.Cmd("ARC");
    r.Pick(kE - 7.699, kN);
    r.Pick(kE, kN + 7.699);
    r.Pick(kE + 7.699, kN);
    REQUIRE(r.st.drawing.userArcs.size() == 1);
    const CadArc& a = r.st.drawing.userArcs[0];
    Near(a.cx, kE);
    Near(a.cy, kN);
    Near(a.r, 7.699);
    Near(std::fabs(static_cast<double>(a.sweepRad)), 3.14159265358979323846);
  }
  {
    Run r;
    r.Cmd("RECT");
    r.Pick(kE, kN);
    r.Pick(kE + 402.9999, kN + 19.9381);
    REQUIRE(r.st.drawing.userPolylineVerts.size() >= 12);
    double mxX = 0.0, mnX = 1e9;
    for (size_t i = 0; i < r.st.drawing.userPolylineVerts.size(); i += 3) {
      mxX = std::max(mxX, r.st.drawing.userPolylineVerts[i]);
      mnX = std::min(mnX, r.st.drawing.userPolylineVerts[i]);
    }
    Near(mnX, kE);
    Near(mxX, kE + 402.9999);
  }
}

TEST_CASE("Annotation insertion points are stored exactly", "[precision][issue1906]") {
  Run r;
  r.Cmd("TEXT");
  r.Cmd("3403.776,5012.3457");
  r.Cmd("2.5");
  r.Cmd("0");
  r.Cmd("LABEL");
  REQUIRE(r.st.drawing.cadAnnotations.size() == 1);
  Near(r.st.drawing.cadAnnotations[0].insX, kE);
  Near(r.st.drawing.cadAnnotations[0].insY, kN);
}

TEST_CASE("A grip drag lands exactly on the snapped point", "[precision][issue1906]") {
  Run r;
  r.Line(kE, kN, kE + 7.699, kN);
  r.Select(SelectedEntity::Type::LineSeg, 0);
  REQUIRE(TryBeginEntityGripAtLocal(r.st, kE + 7.699, kN, 0.1f, &r.log));
  ApplyEntityGripPoint(r.st, kE, kN - 19.9381, 0.0);
  r.CheckLine(0, kE, kN, kE, kN - 19.9381);
  CancelActiveCommand(r.st, r.log);
}

TEST_CASE("The cursor position the commands read is exact", "[precision][issue1906]") {
  AppCommandState st;
  st.uiCursorWorldX = kE;
  Near(st.uiCursorWorldX, kE);
}

TEST_CASE("BREAK cuts exactly at the picked points", "[precision][issue1906]") {
  Run r;
  r.Line(kE, kN, kE + 100.0, kN);
  r.Cmd("BREAK");
  r.Pick(kE + 20.0003, kN);
  r.Pick(kE + 60.0007, kN);
  REQUIRE(r.st.drawing.lineCount() == 2);
  double nearEnd = 0.0, farStart = 1e9;
  for (size_t i = 0; i < 2; ++i) {
    const CadLineRecord l = r.st.drawing.line(i);
    const double lo = std::min(l.x0, l.x1), hi = std::max(l.x0, l.x1);
    if (lo < kE + 1.0)
      nearEnd = hi;
    else
      farStart = lo;
  }
  Near(nearEnd, kE + 20.0003);
  Near(farStart, kE + 60.0007);
}

TEST_CASE("A command that crosses 100,000 ft keeps its earlier points", "[precision][issue1906]") {
  // The second point used to move the drawing origin while the command still held the first in the old frame.
  Run r;
  r.Cmd("LINE");
  r.Cmd("95000,99000");
  r.Cmd("95000,101000");
  CancelActiveCommand(r.st, r.log);
  r.CheckLine(0, 95000.0, 99000.0, 95000.0, 101000.0);
  CHECK(r.st.drawing.worldDocumentOriginX == 0.0);

  r.Cmd("LINE");  // the next command shifts the origin, and nothing moves in the world
  CHECK(r.st.drawing.worldDocumentOriginY != 0.0);
  r.Cmd("95000,101000");
  r.Cmd("97000,101000");
  CancelActiveCommand(r.st, r.log);
  for (const size_t i : {size_t{0}, size_t{1}}) {
    const CadLineRecord l = r.st.drawing.line(i);
    Near(l.x0 + r.st.drawing.worldDocumentOriginX, 95000.0);
    Near(l.y0 + r.st.drawing.worldDocumentOriginY, i == 0 ? 99000.0 : 101000.0);
    Near(l.x1 + r.st.drawing.worldDocumentOriginX, i == 0 ? 95000.0 : 97000.0);
    Near(l.y1 + r.st.drawing.worldDocumentOriginY, 101000.0);
  }
}

TEST_CASE("Block rotations convert between degrees and radians exactly", "[precision][issue1906]") {
  constexpr double kPi = 3.14159265358979323846;
  CHECK(CadBlockRotDegToRad(180.0) == kPi);
  CHECK(CadBlockRotDegToRad(90.0) == kPi / 2.0);
  CadBlockXform xf;
  CadBlockSetLocalZAxis(&xf, 1.0, 0.0, 0.0);
  CHECK(xf.rotY == kPi / 2.0);
}

TEST_CASE("A typed number too large to draw is refused", "[precision][issue1906]") {
  // Reading into a float used to refuse these by overflowing; the viewport buffers still are floats.
  {
    Run r;
    r.Line(kE, kN, kE + 7.699, kN);
    r.Select(SelectedEntity::Type::LineSeg, 0);
    r.Cmd("SCALE");
    r.Cmd("3403.776,5012.3457");
    r.Cmd("1e39");
    r.CheckLine(0, kE, kN, kE + 7.699, kN);
  }
  {
    Run r;
    r.Cmd("CIRCLE");
    r.Cmd("0,0");
    r.Cmd("1e39");
    CHECK(r.st.drawing.circleCount() == 0);
  }
}

TEST_CASE("Arc angles, bulges, ellipse axes and annotation points survive save and load exactly",
          "[precision][issue1906]") {
  const auto dir = std::filesystem::temp_directory_path() / "gosurvey-issue1906";
  std::filesystem::create_directories(dir);
  for (const char* name : {"p.dwg", "p.dxf"}) {
    INFO(name);
    Run w;
    DrawingContent& d = w.st.drawing;
    CadArc arc;
    arc.cx = kE;
    arc.cy = kN;
    arc.r = 123.4567;
    arc.startRad = 0.123456789012;
    arc.sweepRad = 1.234567890123;
    d.userArcs.push_back(arc);
    d.userArcAttrs.push_back(EntityAttributes{});
    CadEllipse el;
    el.cx = kE;
    el.cy = kN;
    el.majVx = 45.6789012345;
    el.majVy = 12.3456789012;
    el.ratio = 0.612345678901;
    d.userEllipses.push_back(el);
    d.userEllAttrs.push_back(EntityAttributes{});
    d.userPolylineOffsets = {0, 2};
    d.userPolylineVerts = {kE, kN, 0.0, kE + 402.9999, kN, 0.0};
    d.userPolylineVertsBulge = {0.123456789012, 0.0};
    d.userPolylineClosed = {0};
    d.userPolylineAttrs.push_back(EntityAttributes{});
    CadAnnotation text;
    text.kind = CadAnnotation::Kind::Text;
    text.text = "LABEL";
    text.insX = kE;
    text.insY = kN;
    d.cadAnnotations.push_back(text);
    d.cadAnnotationAttrs.push_back(EntityAttributes{});

    const std::string path = (dir / name).string();
    const bool dxf = std::string(name) == "p.dxf";
    Run r;
    REQUIRE((dxf ? ExportDxfFile(w.st, path.c_str(), w.log) : SaveDrawingDocument(w.st, path.c_str(), w.log)));
    REQUIRE((dxf ? ImportDxfFile(r.st, path.c_str(), r.log) : OpenDrawingDocument(r.st, path.c_str(), r.log)));
    const DrawingContent& g = r.st.drawing;
    const double ox = g.worldDocumentOriginX, oy = g.worldDocumentOriginY;
    REQUIRE(g.userArcs.size() == 1);
    Near(g.userArcs[0].cx + ox, kE);
    Near(g.userArcs[0].startRad, arc.startRad);
    Near(g.userArcs[0].sweepRad, arc.sweepRad);
    REQUIRE(g.userEllipses.size() == 1);
    Near(g.userEllipses[0].majVx, el.majVx);
    Near(g.userEllipses[0].ratio, el.ratio);
    REQUIRE(g.userPolylineVertsBulge.size() >= 1);
    Near(g.userPolylineVertsBulge[0], 0.123456789012);
    Near(g.userPolylineVerts[3] + ox, kE + 402.9999);
    REQUIRE(g.cadAnnotations.size() == 1);
    Near(g.cadAnnotations[0].insX + ox, kE);
    Near(g.cadAnnotations[0].insY + oy, kN);
  }
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
}
