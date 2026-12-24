// Paper-space edits through Document's per-kind operations (issue #1700 phase 6). A sheet keeps its
// own arrays in paper inches; MOVE, COPY, ROTATE, SCALE, MIRROR and STRETCH copy each selected object
// into a scratch store, run the same operation model space runs, and write it back.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CadCommands.hpp"
#include "engine/StepEngine.hpp"
#include "paperspace/PaperEntityStore.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using Catch::Approx;

namespace {

constexpr double kHalfPi = 1.57079632679489661923;

/// A layout holding one of each paper kind the edits reach, and the state with it active.
AppCommandState PaperState() {
  AppCommandState st;
  PaperLayout L;
  L.paperLines = {1.f, 0.f, 0.f, 2.f, 0.f, 0.f};
  L.paperLineAttrs.resize(1);
  L.paperLineAttrs[0].layer = "SHEET";
  L.paperCircles = {2.f, 0.f, 1.f};
  L.paperCircleAttrs.resize(1);
  CadArc a;
  a.cx = 3.0;
  a.cy = 0.0;
  a.r = 1.0;
  a.startRad = 0.f;
  a.sweepRad = static_cast<float>(kHalfPi);
  L.paperArcs = {a};
  L.paperArcAttrs.resize(1);
  L.paperPolyOffsets = {0, 2};
  L.paperPolyVerts = {1.f, 1.f, 0.f, 3.f, 1.f, 0.f};
  L.paperPolyVertsBulge = {0.5f, 0.f};
  L.paperPolyClosed = {0};
  L.paperPolyAttrs.resize(1);
  CadAnnotation t;
  t.kind = CadAnnotation::Kind::Text;
  t.insX = 4.f;
  t.insY = 0.f;
  t.plottedHeightInches = 0.125f;
  t.text = "NOTE";
  L.paperTexts = {t};
  L.paperTextAttrs.resize(1);
  CadMultileader ml;
  ml.pathXyz = {5.f, 0.f, 0.f, 6.f, 0.f, 0.f};
  ml.label.insX = 6.2f;
  ml.label.boxMinX = 6.2f;
  ml.label.boxMaxX = 7.f;
  ml.label.boxMinY = -0.1f;
  ml.label.boxMaxY = 0.1f;
  L.paperMultileaders = {ml};
  L.paperMultileaderAttrs.resize(1);
  st.drawing.paperLayouts.push_back(L);
  st.activeSpaceIndex = 0;
  return st;
}

void SelectAll(AppCommandState& st) {
  using T = PaperEntityRef::Type;
  st.selectedPaperEntities = {{T::Line, 0},     {T::Circle, 0}, {T::Arc, 0},
                              {T::Polyline, 0}, {T::Text, 0},   {T::Leader, 0}};
}

const PaperLayout& Sheet(const AppCommandState& st) { return st.drawing.paperLayouts[0]; }

}  // namespace

TEST_CASE("Paper ROTATE turns every kind, multileaders included", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  SelectAll(st);
  std::vector<std::string> log;
  RotateSelectedPaperEntities(st, 0.f, 0.f, static_cast<float>(kHalfPi), log, true);
  const PaperLayout& L = Sheet(st);
  CHECK(L.paperLines[0] == Approx(0.f).margin(1e-5));
  CHECK(L.paperLines[1] == Approx(1.f));
  CHECK(L.paperLines[4] == Approx(2.f));
  CHECK(L.paperCircles[0] == Approx(0.f).margin(1e-5));
  CHECK(L.paperCircles[1] == Approx(2.f));
  CHECK(L.paperCircles[2] == Approx(1.f));
  CHECK(L.paperArcs[0].cy == Approx(3.0));
  CHECK(L.paperArcs[0].startRad == Approx(kHalfPi));
  CHECK(L.paperPolyVerts[0] == Approx(-1.f));
  CHECK(L.paperPolyVerts[1] == Approx(1.f));
  CHECK(L.paperPolyVertsBulge[0] == Approx(0.5f));
  CHECK(L.paperTexts[0].insY == Approx(4.f));
  CHECK(L.paperTexts[0].rotationRad == Approx(kHalfPi));
  // A multileader used to be refused by name; it now turns like any object.
  CHECK(L.paperMultileaders[0].pathXyz[1] == Approx(5.f));
  CHECK(L.paperMultileaders[0].pathXyz[4] == Approx(6.f));
  for (const std::string& line : log)
    CHECK(line.find("left unchanged") == std::string::npos);
}

TEST_CASE("Paper SCALE scales sizes about the base point", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  SelectAll(st);
  std::vector<std::string> log;
  ScaleSelectedPaperEntities(st, 0.f, 0.f, 2.f, log);
  const PaperLayout& L = Sheet(st);
  CHECK(L.paperLines[3] == Approx(4.f));
  CHECK(L.paperCircles[0] == Approx(4.f));
  CHECK(L.paperCircles[2] == Approx(2.f));
  CHECK(L.paperArcs[0].r == Approx(2.0));
  CHECK(L.paperTexts[0].plottedHeightInches == Approx(0.25f));
  CHECK(L.paperMultileaders[0].pathXyz[3] == Approx(12.f));
}

TEST_CASE("Paper MIRROR adds mirrored copies, keeps the sources, and selects the copies", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  SelectAll(st);
  std::vector<std::string> log;
  MirrorSelectedPaperEntities(st, 0.f, 0.f, 0.f, 1.f, log);  // across the Y axis
  const PaperLayout& L = Sheet(st);
  REQUIRE(L.paperLines.size() == 12);
  CHECK(L.paperLines[0] == Approx(1.f));    // the source stays
  CHECK(L.paperLines[6] == Approx(-1.f));   // the copy is mirrored
  CHECK(L.paperLineAttrs[1].layer == "SHEET");  // and keeps its attributes
  REQUIRE(L.paperCircles.size() == 6);
  CHECK(L.paperCircles[3] == Approx(-2.f));
  REQUIRE(L.paperPolyOffsets.size() == 3);
  CHECK(L.paperPolyVerts[6] == Approx(-1.f));
  CHECK(L.paperPolyVertsBulge[2] == Approx(-0.5f));  // a mirror reverses the bulge's turn
  REQUIRE(L.paperMultileaders.size() == 2);
  CHECK(L.paperMultileaders[1].pathXyz[0] == Approx(-5.f));
  REQUIRE(st.selectedPaperEntities.size() == 6);
  CHECK(st.selectedPaperEntities[0].index == 1);  // the copy of the line
}

TEST_CASE("Paper MIRROR re-places annotative text by its paper height, not an annotation scale", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  st.drawing.modelUnitsPerPlottedInch = 50.f;  // drawing scale 1"=50'
  CadAnnotationScale scale;                     // current annotation scale 1"=100'
  scale.name = "1:100";
  scale.paperUnits = 1.f;
  scale.drawingUnits = 100.f;
  st.drawing.annotationScales = {scale};
  st.currentAnnotationScaleIndex = 0;
  st.drawing.paperLayouts[0].paperTexts[0].annotative = true;
  SelectAll(st);
  std::vector<std::string> log;
  MirrorSelectedPaperEntities(st, 0.f, 0.f, 1.f, 0.f, log);  // across the X axis: top for bottom
  const PaperLayout& L = Sheet(st);
  REQUIRE(L.paperTexts.size() == 2);
  // The 0.125-inch text starts from the mirrored top of its start: (4, -0.125) on the sheet.
  CHECK(L.paperTexts[1].insX == Approx(4.f));
  CHECK(L.paperTexts[1].insY == Approx(-0.125f));
}

TEST_CASE("Paper MOVE and COPY", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  SelectAll(st);
  std::vector<std::string> log;
  TranslateSelectedPaperEntities(st, 1.f, 2.f, /*copy=*/false, log, true);
  CHECK(Sheet(st).paperLines[0] == Approx(2.f));
  CHECK(Sheet(st).paperLines[1] == Approx(2.f));
  CHECK(Sheet(st).paperMultileaders[0].label.insY == Approx(2.f));
  TranslateSelectedPaperEntities(st, 1.f, 0.f, /*copy=*/true, log, true);
  REQUIRE(Sheet(st).paperLines.size() == 12);
  CHECK(Sheet(st).paperLines[6] == Approx(3.f));
  CHECK(Sheet(st).paperLines[0] == Approx(2.f));
}

TEST_CASE("Paper STRETCH moves what the crossing box holds, for every kind", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  SelectAll(st);
  st.paperSelBoxLastValid = true;  // a box round x in [1.5, 6.5]
  st.paperSelBoxLast = SelectRegion::Rect(1.5, -0.5, 6.5, 0.5);
  std::vector<std::string> log;
  ApplyStretchToPaperSelection(st, 0.f, 1.f, log);
  const PaperLayout& L = Sheet(st);
  CHECK(L.paperLines[1] == Approx(0.f));  // (1,0) is outside
  CHECK(L.paperLines[4] == Approx(1.f));  // (2,0) is inside
  CHECK(L.paperCircles[1] == Approx(1.f));
  CHECK(L.paperTexts[0].insY == Approx(1.f));
  // A multileader's path points inside move (it was not stretched in paper space before).
  CHECK(L.paperMultileaders[0].pathXyz[1] == Approx(1.f));
  CHECK(L.paperMultileaders[0].pathXyz[4] == Approx(1.f));
}

TEST_CASE("Paper STRETCH after a lasso moves only what is inside its outline", "[paper][issue1926]") {
  AppCommandState st = PaperState();
  SelectAll(st);
  // A triangle whose bounds hold both ends of the line, (1,0) and (2,0), and whose outline holds only the second.
  st.selBoxLasso = {{2.5, -2.0, 0.0}, {2.5, 3.0, 0.0}, {0.5, 3.0, 0.0}};
  st.selBoxAnchorX = 2.5;
  st.selBoxAnchorY = -2.0;
  std::vector<std::string> log;
  stepengine::FinishSelectionBox(st, 0.5, 3.0, false, false, false, log);
  REQUIRE(st.paperSelBoxLastValid);
  ApplyStretchToPaperSelection(st, 0.f, 1.f, log);
  CHECK(Sheet(st).paperLines[1] == Approx(0.f));
  CHECK(Sheet(st).paperLines[4] == Approx(1.f));
}

TEST_CASE("Paper STRETCH with no box moves objects whole, arcs exactly", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  SelectAll(st);
  st.paperSelBoxLastValid = false;  // a click selection
  std::vector<std::string> log;
  ApplyStretchToPaperSelection(st, 1.f, 0.f, log);
  const PaperLayout& L = Sheet(st);
  CHECK(L.paperArcs[0].cx == 4.0);  // moved, not refit through its moved ends
  CHECK(L.paperArcs[0].r == 1.0);
  CHECK(L.paperLines[0] == Approx(2.f));
  CHECK(L.paperMultileaders[0].pathXyz[0] == Approx(6.f));
}

TEST_CASE("Paper SCALE re-measures a dimension", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  CadAnnotation d;
  d.kind = CadAnnotation::Kind::DimLinear;
  d.dimExt1X = 0.0;
  d.dimExt1Y = 0.0;
  d.dimExt2X = 2.0;
  d.dimExt2Y = 0.0;
  d.dimSignedOffset = 0.5;
  d.insX = 1.f;
  d.insY = 0.5f;
  d.plottedHeightInches = 0.1f;
  d.text = "stale";  // whatever it read before, a rescale re-measures it
  const std::string before = d.text;
  st.drawing.paperLayouts[0].paperTexts.push_back(d);
  st.drawing.paperLayouts[0].paperTextAttrs.resize(2);
  st.selectedPaperEntities = {{PaperEntityRef::Type::Text, 1}};
  std::vector<std::string> log;
  ScaleSelectedPaperEntities(st, 0.f, 0.f, 2.f, log);
  const CadAnnotation& after = Sheet(st).paperTexts[1];
  CHECK(after.dimExt2X == Approx(4.0));
  CHECK(after.text != before);  // the measurement follows the doubled length
  CHECK(after.text.find('4') != std::string::npos);
}

TEST_CASE("Paper MOVE round-trips inserts, tables, splines and points", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  PaperLayout& L = st.drawing.paperLayouts[0];
  CadBlockRef br;
  br.defName = "TITLE";
  br.xf.x = 1.0;
  L.paperBlockRefs = {br};
  L.paperBlockRefAttrs.resize(1);
  CadTable t;
  t.insX = 2.f;
  t.width = 1.f;
  t.height = 1.f;
  t.cols = 1;
  t.cells = {"A"};
  L.paperTables = {t};
  L.paperTableAttrs.resize(1);
  CadSpline sp;
  sp.degree = 1;
  sp.ctrl = {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}};
  sp.knots = {0.0, 0.0, 1.0, 1.0};
  L.paperSplines = {sp};
  L.paperSplineAttrs.resize(1);
  L.paperPoints = {CadPoint{3.0, 0.0, 0.0}};
  L.paperPointAttrs.resize(1);
  using T = PaperEntityRef::Type;
  st.selectedPaperEntities = {{T::Block, 0}, {T::Table, 0}, {T::Spline, 0}, {T::Point, 0}};
  std::vector<std::string> log;
  TranslateSelectedPaperEntities(st, 0.f, 1.f, /*copy=*/false, log, true);
  CHECK(Sheet(st).paperBlockRefs[0].xf.y == Approx(1.0));
  CHECK(Sheet(st).paperTables[0].insY == Approx(1.f));
  CHECK(Sheet(st).paperSplines[0].ctrl[1].y == Approx(1.0));
  CHECK(Sheet(st).paperPoints[0].y == Approx(1.0));
}

TEST_CASE("Paper COPY puts the copy's attributes at its own index on a legacy sheet", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  PaperLayout& L = st.drawing.paperLayouts[0];
  L.paperLines = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 1.f, 1.f, 0.f};  // two lines, one attribute
  L.paperLineAttrs.resize(1);
  L.paperLineAttrs[0].layer = "A";
  st.selectedPaperEntities = {{PaperEntityRef::Type::Line, 0}};
  std::vector<std::string> log;
  TranslateSelectedPaperEntities(st, 5.f, 0.f, /*copy=*/true, log, true);
  REQUIRE(Sheet(st).paperLineAttrs.size() == 3);
  CHECK(Sheet(st).paperLineAttrs[1].layer != "A");  // line 1 keeps its own (default) attributes
  CHECK(Sheet(st).paperLineAttrs[2].layer == "A");   // the copy carries the source's
}

TEST_CASE("Paper SCALE places an angular dimension's text in paper inches", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  st.drawing.modelUnitsPerPlottedInch = 50.f;  // a model drawing scale far from a sheet's 1
  CadAnnotation d;
  d.kind = CadAnnotation::Kind::DimAngular;
  d.dimAngVertexX = 0.0;
  d.dimAngVertexY = 0.0;
  d.dimExt1X = 1.0;
  d.dimExt1Y = 0.0;
  d.dimExt2X = 0.0;
  d.dimExt2Y = 1.0;
  d.dimSignedOffset = 1.0;
  d.plottedHeightInches = 0.1f;
  st.drawing.paperLayouts[0].paperTexts.push_back(d);
  st.drawing.paperLayouts[0].paperTextAttrs.resize(2);
  st.selectedPaperEntities = {{PaperEntityRef::Type::Text, 1}};
  std::vector<std::string> log;
  ScaleSelectedPaperEntities(st, 0.f, 0.f, 2.f, log);
  const CadAnnotation& after = Sheet(st).paperTexts[1];
  CadAnnotation atPaper = after, atModel = after;
  CadDimAngularSyncTextPlacement(&atPaper, 1.f);
  CadDimAngularSyncTextPlacement(&atModel, 50.f);
  CHECK(after.insX == Approx(atPaper.insX));  // lifted off the arc by a paper text height
  CHECK(after.insY == Approx(atPaper.insY));
  CHECK(after.insX != Approx(atModel.insX));
}

TEST_CASE("Paper pick follows each object's drawn shape", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  const PaperLayout& L = Sheet(st);
  PaperEntityRef hit{};
  SECTION("an arc is picked on its sweep, not anywhere on its circle") {
    // The arc runs from (4,0) round to (3,1); (3,-1) is on its circle but not its sweep.
    REQUIRE(PickPaperEntityAt(L, 3.70711f, 0.70711f, 0.05f, &hit));
    CHECK(hit.type == PaperEntityRef::Type::Arc);
    CHECK_FALSE(PickPaperEntityAt(L, 3.f, -1.f, 0.05f, &hit));
  }
  SECTION("a rotated ellipse is picked on its rim") {
    CadEllipse e;
    e.cx = 20.0;
    e.cy = 20.0;
    e.majVx = 0.f;
    e.majVy = 2.f;  // major axis along Y
    e.ratio = 0.5f;
    st.drawing.paperLayouts[0].paperEllipses = {e};
    st.drawing.paperLayouts[0].paperEllAttrs.resize(1);
    REQUIRE(PickPaperEntityAt(Sheet(st), 20.f, 22.f, 0.05f, &hit));  // the end of its major axis
    CHECK(hit.type == PaperEntityRef::Type::Ellipse);
    CHECK_FALSE(PickPaperEntityAt(Sheet(st), 22.f, 20.f, 0.05f, &hit));  // where an unrotated one would be
  }
}

TEST_CASE("Paper box select tests bulges and spline curves as drawn", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  PaperLayout& L = st.drawing.paperLayouts[0];
  std::vector<PaperEntityRef> hits;
  SECTION("a window must enclose a polyline's bulge") {
    // The polyline (1,1)-(3,1) with bulge 0.5 swings below y = 1.
    SelectPaperEntitiesInBox(L, SelectRegion::Rect(0.5f, 0.9f, 3.5f, 1.5f), /*windowMode=*/true, hits);
    CHECK(std::none_of(hits.begin(), hits.end(),
                       [](const PaperEntityRef& r) { return r.type == PaperEntityRef::Type::Polyline; }));
  }
  SECTION("a spline is selected by its curve, not its control points' box") {
    CadSpline sp;
    sp.degree = 2;
    sp.ctrl = {{10.0, 10.0, 0.0}, {12.0, 14.0, 0.0}, {14.0, 10.0, 0.0}};
    sp.knots = {0.0, 0.0, 0.0, 1.0, 1.0, 1.0};  // the curve peaks at y = 12, under the control point
    L.paperSplines = {sp};
    L.paperSplineAttrs.resize(1);
    SelectPaperEntitiesInBox(L, SelectRegion::Rect(11.5f, 13.f, 12.5f, 14.5f), /*windowMode=*/false, hits);  // only the control point
    CHECK(std::none_of(hits.begin(), hits.end(),
                       [](const PaperEntityRef& r) { return r.type == PaperEntityRef::Type::Spline; }));
  }
}

TEST_CASE("Paper pick finds a one-vertex polyline at its vertex", "[paper][issue1700]") {
  AppCommandState st = PaperState();
  PaperLayout& L = st.drawing.paperLayouts[0];
  L.paperPolyOffsets = {0, 1};
  L.paperPolyVerts = {30.f, 30.f, 0.f};
  L.paperPolyVertsBulge = {0.f};
  L.paperPolyClosed = {1};
  PaperEntityRef hit{};
  REQUIRE(PickPaperEntityAt(L, 30.02f, 30.f, 0.05f, &hit));
  CHECK(hit.type == PaperEntityRef::Type::Polyline);
}
