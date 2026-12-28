#include "CadCommands.hpp"
#include "CadCommandsInternal.hpp"  // ComputeSelectionFromRect
#include "CadDynInput.hpp"
#include "CadSnap.hpp"
#include "ViewportPickPolicy.hpp"
#include "CadPropertyEdit.hpp"
#include "CadRubberPreview.hpp"
#include "pipe/CadPipeCommands.hpp"
#include "draw/CadDrawSessions.hpp"
#include "engine/StepEngine.hpp"
#include "modify/CadModifyRestSessions.hpp"
#include "modify/CadModifySessions.hpp"
#include "modify/CadQuickTrim.hpp"
#include "pipe/CadPipeSiteSessions.hpp"
#include <algorithm>
#include <limits>
#include <memory>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

bool CadHatchTraceAt(const AppCommandState& st, double wx, double wy, CadFilledRegion* out);

TEST_CASE("TRIM records and repeats its command", "[editor][issue1624]") {
  AppCommandState st;
  std::vector<std::string> log;
  StartTrimCommand(st, log);
  CancelActiveCommand(st, log);
  RepeatLastCommand(st, log);
  CHECK(st.active == AppCommandState::Kind::Trim);
}

TEST_CASE("MTEXT box preview retains both axes with ORTHO on", "[editor][issue1624]") {
  AppCommandState st;
  auto session = std::make_unique<stepengine::MtextSession>();
  session->phase = stepengine::MtextPhase::WaitCorner2;
  session->x1 = 1; session->y1 = 2;
  stepengine::BeginSession(st, std::move(session), false);
  st.orthoMode = true;
  std::vector<float> lines;
  AppendCadDraftRubberLines(st, 8, 6, true, 0, 0, 20, 800, lines);
  REQUIRE(lines.size() == 24);
  bool foundOpposite = false;
  for (std::size_t i = 0; i + 2 < lines.size(); i += 3)
    if (lines[i] == 8 && lines[i + 1] == 6) foundOpposite = true;
  CHECK(foundOpposite);
}

TEST_CASE("MIRROR mouse axis respects ORTHO and publishes its relative base", "[editor][issue1624]") {
  AppCommandState st;
  std::vector<std::string> log;
  stepengine::BeginSession(st, std::make_unique<stepengine::MirrorSession>(stepengine::MirrorPhase::NeedP1), false);
  st.orthoMode = true;
  SubmitViewportPick(st, 2, 3, log);
  const auto prompt = CadDynInputPromptFor(st);
  REQUIRE(prompt.haveBase);
  CHECK(prompt.baseWorld.x == 2);
  CHECK(prompt.baseWorld.y == 3);
  SubmitViewportPick(st, 10, 5, log);
  const auto* mirror = st.sessionAs<stepengine::MirrorSession>();
  REQUIRE(mirror);
  CHECK(mirror->p2X == 10);
  CHECK(mirror->p2Y == 3);
}

TEST_CASE("Rotating MTEXT preserves wrapping and rotates its local box", "[editor][issue1624]") {
  AppCommandState st;
  CadAnnotation text;
  text.kind = CadAnnotation::Kind::Mtext;
  text.boxMinX = 2; text.boxMaxX = 12;
  text.boxMinY = 1; text.boxMaxY = 5;
  st.drawing.cadAnnotations.push_back(text);
  st.selection.push_back({SelectedEntity::Type::Annotation, 0});
  std::vector<std::string> log;
  stepengine::BeginSession(st, std::make_unique<stepengine::RotateSession>(stepengine::RotatePhase::NeedAngleOrReference), false);
  std::vector<CadAnnotation> preview;
  CadAnnotationCollectTransformPreviews(st, -1, 0, &preview);
  REQUIRE(preview.size() == 1);
  ApplyRotationAboutUcsZ(st, 0, 0, 0, 1.57079632679f, log);
  const auto& rotated = st.drawing.cadAnnotations.front();
  CHECK(rotated.boxMaxX - rotated.boxMinX == Catch::Approx(10));
  CHECK(rotated.boxMaxY - rotated.boxMinY == Catch::Approx(4));
  CHECK(rotated.boxMinX == Catch::Approx(-5));
  CHECK(rotated.boxMaxY == Catch::Approx(2));
  CHECK(rotated.rotationRad == Catch::Approx(1.57079632679f));
  CHECK(preview[0].boxMinX == Catch::Approx(rotated.boxMinX));
  CHECK(preview[0].boxMaxY == Catch::Approx(rotated.boxMaxY));
  CHECK(preview[0].rotationRad == Catch::Approx(rotated.rotationRad));
}

TEST_CASE("Rotated text picking and crossing boxes reject empty AABB corners", "[editor][issue1624]") {
  AppCommandState st;
  CadAnnotation text;
  text.kind = CadAnnotation::Kind::Text;
  text.text = "ABCDEFGHIJ";
  text.plottedHeightInches = 1;
  text.rotationRad = .78539816339f;
  st.drawing.modelUnitsPerPlottedInch = 1;
  st.drawing.cadAnnotations.push_back(text);
  // Actual quad is diagonal; (0,3) lies in its AABB but outside the text.
  CHECK(PickCadAnnotationAt(0, 3, st, 1, 10000) == -1);
  CHECK(PickCadAnnotationAt(2, 2.5f, st, 1, 10000) == 0);
  st.selBoxWaitingSecond = true;
  st.selBoxAnchorX = -.1f; st.selBoxAnchorY = 2.9f;
  UpdateSelectionBoxPreview(st, .1f, 3.1f, false, nullptr, 0, 0);
  CHECK(st.selBoxPreview.empty());
  st.selBoxAnchorX = 1.9f; st.selBoxAnchorY = 2.4f;
  UpdateSelectionBoxPreview(st, 2.1f, 2.6f, false, nullptr, 0, 0);
  CHECK(st.selBoxPreview.size() == 1);
  // A window around only part of the text cannot fully contain it.
  UpdateSelectionBoxPreview(st, 2.1f, 2.6f, true, nullptr, 0, 0);
  CHECK(st.selBoxPreview.empty());
}

TEST_CASE("Quick TRIM previews and removes the piece under the pick, exactly", "[editor][issue1624]") {
  AppCommandState st;
  st.drawing.userLinesFlat = {0,0,0, 10,0,0, 5,-5,0, 5,5,0};
  st.drawing.pushCircle(CadCircleRecord{5, 0, 0, 2});
  std::vector<std::string> log;
  StartTrimCommand(st, log);
  REQUIRE(st.sessionAs<stepengine::TrimSession>());
  CHECK(st.sessionAs<stepengine::TrimSession>()->phase == stepengine::TrimPhase::Quick);
  // Line 0 is crossed at x = 3 (circle), 5 (line 1) and 7 (circle): a pick at 4 takes 3..5.
  REQUIRE(SubmitTrimViewportPick(st, 4.f, 0.f, 0.1f, log));
  REQUIRE(st.drawing.lineCount() == 3);
  CHECK(st.drawing.line(0).x1 == Catch::Approx(3.0).margin(1e-9));
  CHECK(st.drawing.line(2).x0 == Catch::Approx(5.0).margin(1e-9));
  CHECK(st.drawing.line(2).x1 == Catch::Approx(10.0));
  // The circle between the top of line 1 and the line to its right: a quarter goes, three quarters stay.
  REQUIRE(SubmitTrimViewportPick(st, 5.f + 1.41421356f, 1.41421356f, 0.1f, log));
  CHECK(st.drawing.circleCount() == 0);
  REQUIRE(st.drawing.userArcs.size() == 1);
  CHECK(st.drawing.userArcs[0].r == Catch::Approx(2.0));
  CHECK(st.drawing.userArcs[0].startRad == Catch::Approx(1.5707963268).margin(1e-6));
  CHECK(st.drawing.userArcs[0].sweepRad == Catch::Approx(4.7123889804).margin(1e-6));
  CHECK(st.active == AppCommandState::Kind::Trim);  // stays active for the next piece
}

TEST_CASE("Quick TRIM keeps a polyline's arc and splits it", "[editor][issue1624]") {
  AppCommandState st;
  // (0,0) -> (4,0), a half circle to (4,2), back to (0,2); a vertical line at x = 2 crosses both legs.
  st.drawing.userPolylineOffsets = {0, 4};
  st.drawing.userPolylineVerts = {0,0,1, 4,0,1, 4,2,1, 0,2,1};
  st.drawing.userPolylineVertsBulge = {0, 1, 0, 0};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
  st.drawing.userLinesFlat = {2,-5,0, 2,5,0};
  std::vector<std::string> log;
  StartTrimCommand(st, log);
  REQUIRE(SubmitTrimViewportPick(st, 1.f, 0.f, 0.1f, log));
  REQUIRE(st.drawing.userPolylineOffsets.size() == 2);
  REQUIRE(st.drawing.userPolylineOffsets.back() == 4);
  CHECK(st.drawing.vertex(0).x == Catch::Approx(2.0));
  CHECK(st.drawing.vertex(0).z == Catch::Approx(1.0));
  CHECK(st.drawing.userPolylineVertsBulge[1] == Catch::Approx(1.0).margin(1e-6));
  CHECK(st.drawing.vertex(3).x == Catch::Approx(0.0));
}

TEST_CASE("Box selection excludes off and frozen layers", "[editor][issue1624]") {
  AppCommandState st;
  st.drawing.userLinesFlat = {0,0,0, 1,1,0};
  EntityAttributes attrs; attrs.layer = "Hidden";
  st.drawing.userLineAttrs.push_back(attrs);
  CadLayerRow layer; layer.name = "Hidden"; layer.on = false;
  st.drawing.drawingLayerTable.push_back(layer);
  st.selBoxWaitingSecond = true;
  st.selBoxAnchorX = -1; st.selBoxAnchorY = -1;
  UpdateSelectionBoxPreview(st, 2, 2, true, nullptr, 0, 0);
  CHECK(st.selBoxPreview.empty());
}

TEST_CASE("Text picking uses the supplied font measurement", "[editor][issue1624]") {
  AppCommandState st;
  CadAnnotation text;
  text.kind = CadAnnotation::Kind::Text; text.text = "WWW";
  text.plottedHeightInches = 1;
  st.drawing.modelUnitsPerPlottedInch = 1;
  st.drawing.cadAnnotations.push_back(text);
  st.measureAnnotationText = [](float, const std::string&, const std::string&, float* w, float* h) {
    *w = 300; *h = 100;
  };
  CHECK(PickCadAnnotationAt(2.8f, .5f, st, 1, 10000) == 0);
  CHECK(PickCadAnnotationAt(3.2f, .5f, st, 1, 10000) == -1);
}

TEST_CASE("PIPERUN accepts its size on the command line", "[editor][issue1624]") {
  AppCommandState st;
  std::vector<std::string> log;
  char input[] = "PIPERUN 4in";
  ProcessCommandLineSubmit(input, sizeof input, st, log);
  CHECK(st.active == AppCommandState::Kind::PipeRun);
  CHECK(st.pipeRunNominalSize == "4in");
  const auto* pipe = st.sessionAs<stepengine::PipeRunSession>();
  REQUIRE(pipe);
  CHECK(pipe->phase == stepengine::PipeRunPhase::WaitWallThickness);
}

TEST_CASE("PIPERUN typed length follows a live object snap, not the compass", "[editor][issue1624]") {
  AppCommandState st;
  std::vector<std::string> log;
  auto session = std::make_unique<stepengine::PipeRunSession>();
  session->phase = stepengine::PipeRunPhase::WaitNextPoint;
  session->draftVerts = {0.0, 0.0, 0.0};
  stepengine::BeginSession(st, std::move(session), false);
  st.pipeRunCompassOn = true;
  st.polarIncrementDeg = 45.0;
  // A snapped point at 36.87 degrees — between compass spokes, so a compass lock would move it.
  st.viewportSnapPickValid = true;
  st.viewportSnapPickLocalX = 8.0;
  st.viewportSnapPickLocalY = 6.0;
  REQUIRE(HandlePipeRunTextInput("5", st, log));
  const auto* pipe = st.sessionAs<stepengine::PipeRunSession>();
  REQUIRE(pipe);
  REQUIRE(pipe->draftVerts.size() == 6);
  CHECK(pipe->draftVerts[3] == Catch::Approx(4.0).margin(1e-4));
  CHECK(pipe->draftVerts[4] == Catch::Approx(3.0).margin(1e-4));
}

TEST_CASE("PIPERUN's compass stops at 45 degrees and turns level with the last point", "[editor][piperun]") {
  AppCommandState st;
  std::vector<std::string> log;
  CHECK_FALSE(CadPipeRunCompassPlane(st));
  auto session = std::make_unique<stepengine::PipeRunSession>();
  session->phase = stepengine::PipeRunPhase::WaitNextPoint;
  session->draftVerts = {1.0, 2.0, 0.0, 1.0, 2.0, 4.0};
  stepengine::BeginSession(st, std::move(session), false);
  st.pipeRunCompassOn = true;
  st.polarIncrementDeg = 90.0;
  const auto plane = CadPipeRunCompassPlane(st);
  REQUIRE(plane);
  CHECK(plane->point.z == Catch::Approx(4.0));
  CHECK(plane->normal.z == Catch::Approx(1.0));

  st.uiCursorWorldX = 6.0;
  st.uiCursorWorldY = 6.6;  // 42.6 degrees off the anchor
  REQUIRE(HandlePipeRunTextInput("10", st, log));
  const auto* pipe = st.sessionAs<stepengine::PipeRunSession>();
  REQUIRE(pipe);
  REQUIRE(pipe->draftVerts.size() == 9);
  CHECK(pipe->draftVerts[6] == Catch::Approx(1.0 + 10.0 / std::sqrt(2.0)));
  CHECK(pipe->draftVerts[7] == Catch::Approx(2.0 + 10.0 / std::sqrt(2.0)));
  CHECK(pipe->draftVerts[8] == Catch::Approx(4.0));

  st.pipeRunCompassOn = false;
  CHECK_FALSE(CadPipeRunCompassPlane(st));
}

TEST_CASE("Dimension size overrides edit, clear, undo, and track drawn label placement (issue #1676)",
          "[editor][dimension]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 120.f;
  st.drawing.annotationScales = {{"1\" = 10'", 1.f, 120.f}, {"1\" = 40'", 1.f, 480.f}};
  st.currentAnnotationScaleIndex = 1;  // 1" = 40'
  st.viewportDimArrowScale = 1.5f;
  st.drawing.activeDimensionStyle.textSizeInches = 0.1f;
  st.drawing.activeDimensionStyle.arrowSizeInches = 0.1f;
  st.drawing.activeDimensionStyle.props["annotative"] = "1";
  st.drawing.dimensionStyles = {st.drawing.activeDimensionStyle};

  CadAnnotation dim;
  dim.kind = CadAnnotation::Kind::DimAligned;
  dim.dimensionStyleName = st.drawing.activeDimensionStyle.name;
  dim.dimExt1X = 0.0; dim.dimExt1Y = 0.0;
  dim.dimExt2X = 500.0; dim.dimExt2Y = 0.0;
  dim.dimSignedOffset = 20.f;
  dim.insX = 250.f; dim.insY = 30.f;  // stale stored spot from 1"=10'
  dim.text = "500.00";
  dim.dimTextUserPlaced = false;
  st.drawing.cadAnnotations.push_back(dim);

  // Derived readout reflects annotation scale and arrow multiplier before overrides.
  const auto base = propedit::ReadDimensionSizes(st, st.drawing.cadAnnotations[0]);
  CHECK(base.textHeightModel == Catch::Approx(48.0));
  CHECK(base.arrowSizeModel == Catch::Approx(72.0));
  CHECK(base.labelY == Catch::Approx(20.0 + 1.08 * 48.0).epsilon(1e-3));

  // Picking hits the lifted auto-placed label at 1"=40', not only the old stored insY.
  CHECK(PickCadAnnotationAt(static_cast<float>(base.labelX), static_cast<float>(base.labelY), st, 100.f, 1000.f) == 0);

  // Setting overrides applies and can be undone.
  std::vector<std::string> log;
  const auto setText = propedit::SetTextNumber(st, 0, propedit::TextField::DimTextHeightModel, 3.5);
  CHECK(setText.result == propedit::Result::Applied);
  const auto setArrow = propedit::SetTextNumber(st, 0, propedit::TextField::DimArrowSizeModel, 2.25);
  CHECK(setArrow.result == propedit::Result::Applied);
  const auto overridden = propedit::ReadDimensionSizes(st, st.drawing.cadAnnotations[0]);
  CHECK(overridden.textHeightModel == Catch::Approx(3.5));
  CHECK(overridden.arrowSizeModel == Catch::Approx(2.25));

  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.cadAnnotations[0].dimArrowSizeModel == 0.0);
  CHECK(st.drawing.cadAnnotations[0].dimTextHeightModel == Catch::Approx(3.5));
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.cadAnnotations[0].dimTextHeightModel == 0.0);

  // Zero and negative clear back to "follow the style"; NaN is rejected.
  REQUIRE(propedit::SetTextNumber(st, 0, propedit::TextField::DimTextHeightModel, 4.0).result ==
          propedit::Result::Applied);
  CHECK(propedit::SetTextNumber(st, 0, propedit::TextField::DimTextHeightModel, 0.0).result ==
        propedit::Result::Applied);
  CHECK(st.drawing.cadAnnotations[0].dimTextHeightModel == 0.0);
  CHECK(propedit::SetTextNumber(st, 0, propedit::TextField::DimArrowSizeModel, -5.0).result ==
        propedit::Result::Unchanged);
  CHECK(propedit::SetTextNumber(st, 0, propedit::TextField::DimTextHeightModel,
                                std::numeric_limits<double>::quiet_NaN()).result == propedit::Result::Rejected);

  // Editing Insertion X on an auto-placed dimension marks it user-placed without jumping Y back to stale insY.
  const auto beforeMove = propedit::ReadDimensionSizes(st, st.drawing.cadAnnotations[0]);
  REQUIRE(propedit::SetTextNumber(st, 0, propedit::TextField::InsertionX, 260.0).result ==
          propedit::Result::Applied);
  CHECK(st.drawing.cadAnnotations[0].dimTextUserPlaced);
  CHECK(st.drawing.cadAnnotations[0].insX == Catch::Approx(260.f));
  CHECK(st.drawing.cadAnnotations[0].insY == Catch::Approx(beforeMove.labelY).epsilon(1e-3));
  REQUIRE(DoUndo(st, log));
  CHECK_FALSE(st.drawing.cadAnnotations[0].dimTextUserPlaced);

  // Non-dimension annotations reject dimension size overrides.
  CadAnnotation txt;
  txt.kind = CadAnnotation::Kind::Text;
  st.drawing.cadAnnotations.push_back(txt);
  CHECK(propedit::SetTextNumber(st, 1, propedit::TextField::DimTextHeightModel, 2.0).result ==
        propedit::Result::Rejected);
}

TEST_CASE("MTEXT frame: the height follows the wrapped content, so grips enclose the text", "[editor][issue1667]") {
  // The reported case: "TEST MTEXT" in a 0.458-wide frame dragged at 1" = 5', drawn at 1" = 50'.
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 50;  // 0.125 in -> 6.25 model units
  CadAnnotation a;
  a.kind = CadAnnotation::Kind::Mtext;
  a.text = "TEST MTEXT";
  a.plottedHeightInches = 0.125f;
  a.insX = 6; a.insY = 28;
  CadMtextPlaceFrame(a, 0.458f, 1.5f);
  const float h = 6.25f;
  CHECK(CadMtextContentHeight(st, a, false) == Catch::Approx(h * (1.3f + 1.4f)));  // two lines
  CadMtextFitHeight(st, a, false);
  CHECK(CadMtextFrameHeight(a) == Catch::Approx(h * 2.7f));
  CHECK(CadMtextFrameWidth(a) == Catch::Approx(0.458f));
  CHECK(a.insX == Catch::Approx(6));  // top-left attachment stays where it was placed
  CHECK(a.insY == Catch::Approx(28));
  // Wide enough for one line: the frame shrinks back to one line.
  CadMtextPlaceFrame(a, 100.f, CadMtextFrameHeight(a));
  CadMtextFitHeight(st, a, false);
  CHECK(CadMtextFrameHeight(a) == Catch::Approx(h * 1.3f));
}

TEST_CASE("RECT previews the typed length and width from the first corner", "[editor][rect]") {
  AppCommandState st;
  std::vector<std::string> log;
  StartRectCommand(st, log);
  SubmitViewportPick(st, 10, 20, log);
  const auto prompt = CadDynInputPromptFor(st);
  REQUIRE(prompt.haveBase);
  REQUIRE(prompt.initialMode == dyninput::Mode::Dimensions);

  dyninput::Group g;
  dyninput::Reset(g, prompt.initialMode, /*showZ=*/true);
  CHECK(dyninput::FieldCount(g) == 2);
  const auto live = CadDynInputLive(st, prompt, g.mode, 4, 50, 0);
  CHECK(dyninput::ShownValue(g, live, 0) == 6);
  CHECK(dyninput::ShownValue(g, live, 1) == 30);

  ray3d::Vec3 corner{};
  CHECK_FALSE(CadDynInputTypedCorner(st, prompt, g, live, &corner));  // nothing typed: the cursor is the corner
  dyninput::EditText(g, 0, "200");
  REQUIRE(CadDynInputTypedCorner(st, prompt, g, live, &corner));
  CHECK(corner.x == -190);
  CHECK(corner.y == 50);
  dyninput::EditText(g, 1, "-5");
  REQUIRE(CadDynInputTypedCorner(st, prompt, g, live, &corner));
  CHECK(corner.y == 15);
  dyninput::EditText(g, 1, "abc");
  CHECK_FALSE(CadDynInputTypedCorner(st, prompt, g, live, &corner));
}

TEST_CASE("A click ignores a line or a text on a layer that is off or frozen", "[editor]") {
  AppCommandState st;
  CadLayerRow layer;
  layer.name = "Notes";
  st.drawing.drawingLayerTable.push_back(layer);
  EntityAttributes attrs;
  attrs.layer = "Notes";
  st.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  st.drawing.userLineAttrs.push_back(attrs);
  CadAnnotation text;
  text.kind = CadAnnotation::Kind::Text;
  text.text = "NOTE";
  text.insX = 0.0;
  text.insY = 50.0;
  text.plottedHeightInches = 1.0;
  st.drawing.cadAnnotations.push_back(text);
  st.drawing.cadAnnotationAttrs.push_back(attrs);

  const auto pickLine = [&] {
    SelectedEntity hit{};
    double d2 = 0.0;
    return PickClosestCadEntity(st, 5.0, 0.1, 0.5, &hit, &d2);
  };
  const auto pickText = [&] { return PickCadAnnotationAt(0.1, 50.1, st, 50.f, 800.0, nullptr); };
  CHECK(pickLine());
  CHECK(pickText() == 0);
  st.drawing.drawingLayerTable.back().on = false;
  CHECK_FALSE(pickLine());
  CHECK(pickText() == -1);
  st.drawing.drawingLayerTable.back().on = true;
  st.drawing.drawingLayerTable.back().frozen = true;
  CHECK_FALSE(pickLine());
  CHECK(pickText() == -1);
}

TEST_CASE("Quick TRIM and box selection ignore hidden-layer linework inside visible blocks (issue #1624)",
          "[editor][issue1624]") {
  AppCommandState st;
  CadLayerRow off; off.name = "OffLayer"; off.on = false;
  CadLayerRow frz; frz.name = "FrozenLayer"; frz.frozen = true;
  CadLayerRow vis; vis.name = "VisibleLayer";
  st.drawing.drawingLayerTable.push_back(off);
  st.drawing.drawingLayerTable.push_back(frz);
  st.drawing.drawingLayerTable.push_back(vis);

  CadBlockDefinition def;
  def.name = "MIXED_LAYERS";
  const auto addBlockLine = [&](float x, const char* layer) {
    def.content.userLinesFlat.insert(def.content.userLinesFlat.end(), {x, 0.f, 0.f, x, 10.f, 0.f});
    EntityAttributes a;
    a.layer = layer;
    def.content.userLineAttrs.push_back(a);
  };
  addBlockLine(5.f, "OffLayer");
  addBlockLine(8.f, "FrozenLayer");
  addBlockLine(12.f, "0");  // inherits visible block ref layer
  st.drawing.blockDefs.push_back(def);

  CadBlockRef ref;
  ref.defName = "MIXED_LAYERS";
  st.drawing.cadBlockRefs.push_back(ref);
  EntityAttributes refAttr;
  refAttr.layer = "VisibleLayer";
  st.drawing.cadBlockRefAttrs.push_back(refAttr);

  // Target line crossing all three block lines at y = 5.
  st.drawing.userLinesFlat.insert(st.drawing.userLinesFlat.end(), {0.f, 5.f, 0.f, 20.f, 5.f, 0.f});
  EntityAttributes lineAttr;
  lineAttr.layer = "VisibleLayer";
  st.drawing.userLineAttrs.push_back(lineAttr);

  QuickTrimPlan plan;
  std::string why;
  REQUIRE(CadQuickTrimPlan(st, 2.0, 5.0, 1.0f, nullptr, nullptr, &plan, &why));
  REQUIRE_FALSE(plan.whole);
  // Hidden cutters at x=5 and x=8 must be ignored; trim reaches the visible cutter at x=12 (t = 12/20 = 0.6).
  CHECK(plan.lo == Catch::Approx(0.0).margin(1e-4));
  CHECK(plan.hi == Catch::Approx(0.6).margin(1e-4));

  // Crossing box over only the hidden line at x=5 must not select the block; crossing x=12 selects it.
  st.selection.clear();
  ComputeSelectionFromRect(st, 4.f, 4.f, 0.f, 6.f, 6.f, 0.f, /*subtract=*/false, /*windowMode=*/false, false, nullptr, 0, 0);
  const bool selectedHidden = std::any_of(st.selection.begin(), st.selection.end(), [](const SelectedEntity& e) {
    return e.type == SelectedEntity::Type::BlockRef;
  });
  CHECK_FALSE(selectedHidden);
  st.selection.clear();
  ComputeSelectionFromRect(st, 11.f, 4.f, 0.f, 13.f, 6.f, 0.f, /*subtract=*/false, /*windowMode=*/false, false, nullptr, 0, 0);
  const bool selectedVisible = std::any_of(st.selection.begin(), st.selection.end(), [](const SelectedEntity& e) {
    return e.type == SelectedEntity::Type::BlockRef;
  });
  CHECK(selectedVisible);
}

TEST_CASE("Layer rename and delete match case-insensitively and bulk delete is one undo step (issue #1624)",
          "[editor][issue1624]") {
  AppCommandState st;
  std::vector<std::string> log;
  std::string err;
  REQUIRE(CadAddDrawingLayer(st, "Roads", &err));
  REQUIRE(CadAddDrawingLayer(st, "TempA", &err));
  REQUIRE(CadAddDrawingLayer(st, "TempB", &err));

  st.drawing.userLinesFlat.insert(st.drawing.userLinesFlat.end(), {0, 0, 0, 10, 0, 0,  0, 1, 0, 10, 1, 0,  0, 2, 0, 10, 2, 0});
  EntityAttributes a0; a0.layer = "roads";
  EntityAttributes a1; a1.layer = "tempa";
  EntityAttributes a2; a2.layer = "TEMPB";
  st.drawing.userLineAttrs = {a0, a1, a2};

  decltype(st.drawing.alignments)::value_type al;
  al.name = "CL";
  al.layer = "ROADS";
  st.drawing.alignments.push_back(al);
  PaperLayout layout;
  layout.name = "Layout1";
  Viewport vp;
  vp.layer = "rOaDs";
  layout.viewports.push_back(vp);
  st.drawing.paperLayouts.push_back(layout);

  // Case-insensitive rename reassigns model entities, alignments, and paper viewports.
  REQUIRE(CadRenameDrawingLayer(st, "Roads", "Streets", &err));
  CHECK(st.drawing.userLineAttrs[0].layer == "Streets");
  CHECK(st.drawing.alignments[0].layer == "Streets");
  CHECK(st.drawing.paperLayouts[0].viewports[0].layer == "Streets");

  // Bulk delete removes both TempA and TempB in a single undo step and reports refusal for layer 0.
  const std::size_t undoBefore = CadActiveUndoStackSize(st);
  std::vector<std::string> errors;
  CHECK(CadDeleteDrawingLayers(st, {"0", "TempA", "TempB"}, &errors) == 2);
  CHECK(errors.size() == 1);
  CHECK(CadActiveUndoStackSize(st) == undoBefore + 1);
  CHECK(FindDrawingLayerRowCi(st, "TempA") == nullptr);
  CHECK(FindDrawingLayerRowCi(st, "TempB") == nullptr);
  CHECK(st.drawing.userLineAttrs[1].layer == "0");
  CHECK(st.drawing.userLineAttrs[2].layer == "0");

  // One undo restores both deleted layers and both reassigned entities.
  REQUIRE(DoUndo(st, log));
  CHECK(FindDrawingLayerRowCi(st, "TempA") != nullptr);
  CHECK(FindDrawingLayerRowCi(st, "TempB") != nullptr);
  CHECK(st.drawing.userLineAttrs[1].layer == "tempa");
  CHECK(st.drawing.userLineAttrs[2].layer == "TEMPB");
}

TEST_CASE("HATCH traces only boundaries at the work-plane elevation", "[editor][hatch]") {
  AppCommandState st;
  st.drawing.pushCircle(CadCircleRecord{0, 0, 0, 10});
  CadFilledRegion region;
  REQUIRE(CadHatchTraceAt(st, 0, 0, &region));

  st.drawing.userCircleNormals = {0.f, 0.6f, 0.8f};
  CHECK_FALSE(CadHatchTraceAt(st, 0, 0, &region));

  AppCommandState elevated;
  elevated.drawing.pushCircle(CadCircleRecord{0, 0, 5, 10});
  CHECK_FALSE(CadHatchTraceAt(elevated, 0, 0, &region));
}

TEST_CASE("Crossing selection tests the text inside a text-only block", "[editor][selection]") {
  AppCommandState st;
  CadBlockDefinition def;
  def.name = "LABELS";
  CadAnnotation label;
  label.kind = CadAnnotation::Kind::Text;
  label.text = "A";
  EntityAttributes textAttrs;
  textAttrs.layer = "LABEL_TEXT";
  label.plottedHeightInches = 0.1f;
  def.content.cadAnnotations.push_back(label);
  def.content.cadAnnotationAttrs.push_back(textAttrs);
  label.insX = 100.f;
  def.content.cadAnnotations.push_back(label);
  def.content.cadAnnotationAttrs.push_back(textAttrs);
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "LABELS";
  st.drawing.cadBlockRefs.push_back(ref);
  EntityAttributes insertAttrs;
  insertAttrs.id = 42;
  insertAttrs.layer = "INSERTS";
  st.drawing.cadBlockRefAttrs.push_back(insertAttrs);

  const auto select = [&](float x) {
    st.selection.clear();
    ComputeSelectionFromRect(st, x - 1.f, -1.f, 0.f, x + 1.f, 1.f, 0.f, false, false, false, nullptr, 0, 0);
    return !st.selection.empty();
  };
  CHECK_FALSE(select(50.f));
  CHECK(select(0.f));

  st.hiddenEntityIds = {insertAttrs.id};
  CHECK_FALSE(select(0.f));
  st.hiddenEntityIds.clear();

  CadLayerRow layer;
  layer.name = insertAttrs.layer;
  layer.on = false;
  st.drawing.drawingLayerTable.push_back(layer);
  CHECK_FALSE(select(0.f));
}

TEST_CASE("Survey point hover, click, MULTI candidates, and crossing-box hit drawn marker geometry",
          "[editor][selection][survey-point][civil3d]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 20.f;  // 1" = 20'

  SurveyPointStyleDefinition xStyle;
  xStyle.name = "Basic";
  xStyle.hasExplicitMarkerGeometry = true;
  xStyle.markerType = 1;
  xStyle.customMarker = 3;  // X marker
  xStyle.markerSizeType = 0;  // paper size
  xStyle.crossSpanPlottedInches = 0.2f;  // span = 4.0 world units, arm = 2.0
  xStyle.annotative = false;
  st.drawing.surveyPointStyles.push_back(xStyle);

  SurveyPointStyleDefinition hiddenStyle = xStyle;
  hiddenStyle.name = "HiddenStyle";
  hiddenStyle.markerVisible = false;
  st.drawing.surveyPointStyles.push_back(hiddenStyle);

  SurveyPoint p1;
  p1.id = 101;
  p1.easting = 100.0;
  p1.northing = 200.0;
  p1.elevation = 10.0;
  p1.layer = "V-NODE";
  p1.styleName = "Basic";
  p1.labelStyle = SurveyPointLabelStyle::None;
  st.drawing.surveyPoints.push_back(p1);

  SurveyPoint p2 = p1;
  p2.id = 102;
  p2.easting = 100.1;
  p2.northing = 200.0;
  st.drawing.surveyPoints.push_back(p2);

  SurveyPoint pHidden = p1;
  pHidden.id = 103;
  pHidden.easting = 150.0;
  pHidden.northing = 200.0;
  pHidden.styleName = "HiddenStyle";
  st.drawing.surveyPoints.push_back(pHidden);

  // Hover directly on the upper-right arm of p1's X marker (1.5 units from center along +45 deg).
  ViewportPickRequest rq;
  rq.rawX = 101.5;
  rq.rawY = 201.5;
  rq.lineTol = 0.15f;
  rq.orthoHalfH = 5.f;
  rq.viewportHeightPx = 800.f;
  rq.modelSpace = true;

  const ViewportPickResult hover = ResolveViewportPick(st, rq);
  REQUIRE(hover.family == ViewportPickFamily::SurveyPoint);
  CHECK(hover.surveyPointIndex == 0);
  // Both overlapping X arms pass within 0.15 of (101.5, 201.5): p1 at dist 0, p2 at ~0.0707.
  REQUIRE(hover.surveyPointCandidates.size() == 2);
  CHECK(hover.surveyPointCandidates[0] == 0);
  CHECK(hover.surveyPointCandidates[1] == 1);

  // Click pick matches hover and carries both candidates for MULTI cycling.
  rq.lineTol = 0.30f;
  const ViewportPickResult click = ResolveViewportClickPick(st, rq, 0.15f);
  REQUIRE(click.family == ViewportPickFamily::SurveyPoint);
  CHECK(click.surveyPointIndex == 0);
  CHECK(click.surveyPointCandidates.size() == 2);

  // Empty space between X arms is NOT a hit.
  ViewportPickRequest missRq = rq;
  missRq.rawX = 101.5;
  missRq.rawY = 200.0;
  missRq.lineTol = 0.15f;
  CHECK(ResolveViewportPick(st, missRq).family == ViewportPickFamily::None);

  // Hidden style marker is NOT pickable.
  ViewportPickRequest hiddenRq = rq;
  hiddenRq.rawX = 150.0;
  hiddenRq.rawY = 200.0;
  CHECK(ResolveViewportPick(st, hiddenRq).family == ViewportPickFamily::None);

  // Frozen / off layer survey points are NOT pickable.
  CadLayerRow vnode;
  vnode.name = "V-NODE";
  vnode.on = false;
  st.drawing.drawingLayerTable.push_back(vnode);
  CHECK(ResolveViewportPick(st, rq).family == ViewportPickFamily::None);
  st.drawing.drawingLayerTable.back().on = true;

  // Crossing box touching only the arm of p1/p2 selects them; window box without center does not.
  st.selectedSurveyPointIndices.clear();
  ComputeSelectionFromRect(st, 101.2f, 201.2f, 0.f, 101.8f, 201.8f, 0.f, false, /*windowMode=*/true, true, nullptr, 0, 0);
  CHECK(st.selectedSurveyPointIndices.empty());

  ComputeSelectionFromRect(st, 101.2f, 201.2f, 0.f, 101.8f, 201.8f, 0.f, false, /*windowMode=*/false, true, nullptr, 0, 0);
  CHECK(st.selectedSurveyPointIndices.size() == 2);

  // Crossing box over hidden style point does NOT select it.
  st.selectedSurveyPointIndices.clear();
  ComputeSelectionFromRect(st, 149.f, 199.f, 0.f, 151.f, 201.f, 0.f, false, false, true, nullptr, 0, 0);
  CHECK(st.selectedSurveyPointIndices.empty());

  // Command object-selection accumulate click selects and Shift-deselects a survey point.
  st.selectedSurveyPointIndices.clear();
  std::vector<std::string> log;
  REQUIRE(SubmitViewportSelectionAccumulateClick(st, 101.5, 201.5, 400.f, 400.f, /*shift=*/false, /*ctrl=*/false,
                                                 nullptr, 800.f, 800.f, 5.f, log, false));
  REQUIRE(st.selectedSurveyPointIndices == std::vector<int>{0});
  REQUIRE(SubmitViewportSelectionAccumulateClick(st, 101.5, 201.5, 400.f, 400.f, /*shift=*/true, /*ctrl=*/false,
                                                 nullptr, 800.f, 800.f, 5.f, log, false));
  CHECK(st.selectedSurveyPointIndices.empty());
}

TEST_CASE("Survey block marker hover follows each instance of a shared style", "[editor][selection][survey-point]") {
  AppCommandState st;
  CadBlockDefinition def;
  def.name = "OffsetMarker";
  def.content.userLinesFlat = {2.f, 1.f, 0.f, 4.f, 1.f, 0.f};
  def.content.userLineAttrs.emplace_back();
  st.drawing.blockDefs.push_back(def);

  SurveyPointStyleDefinition style;
  style.name = "BlockMarker";
  style.hasExplicitMarkerGeometry = true;
  style.markerType = 2;
  style.markerBlockName = def.name;
  style.markerSizeType = 3;
  style.markerFixedScale = {2.0, 3.0, 1.0};
  st.drawing.surveyPointStyles.push_back(style);

  SurveyPoint point;
  point.styleName = style.name;
  point.easting = 100.0;
  st.drawing.surveyPoints.push_back(point);
  point.easting = 200.0;
  st.drawing.surveyPoints.push_back(point);

  CHECK(PickClosestSurveyPoint(st, 106.0, 3.0, 0.1f, nullptr, 10.f) == 0);
  CHECK(PickClosestSurveyPoint(st, 206.0, 3.0, 0.1f, nullptr, 10.f) == 1);
  CHECK(PickClosestSurveyPoint(st, 200.0, 0.0, 0.1f, nullptr, 10.f) == -1);
}

TEST_CASE("A dragged survey label leader picks its point and resets with the label", "[editor][survey]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  SurveyPoint point;
  point.id = 7;
  point.labelStyle = SurveyPointLabelStyle::NumberOnly;
  st.drawing.surveyPoints.push_back(point);
  std::vector<std::string> log;
  EnsureSurveyPointLabelMtext(st, 0, &log);
  REQUIRE(FindSurveyLabelAnnIndex(st, st.drawing.surveyPoints.front()) == 0);
  const float defaultLeft = st.drawing.cadAnnotations.front().boxMinX;
  auto& label = st.drawing.cadAnnotations.front();
  label.surveyLabelHasUserOffset = true;
  label.surveyLabelUserOffsetEast = 10.f;
  label.surveyLabelUserOffsetNorth = 8.f;
  RepositionSurveyLabelMtextForPoint(st, 0);

  const Camera camera = CadViewCamera(st);
  ViewportPickRequest request;
  request.viewportWidthPx = 1000.f;
  request.viewportHeightPx = 800.f;
  request.orthoHalfH = camera.orthoHalfH;
  request.lineTol = camera.orthoHalfH * 8.f / request.viewportHeightPx;
  const auto leader = BuildSurveyLabelLeader(st, point, st.drawing.cadAnnotations.front(), 1.,
      &camera, request.viewportWidthPx, request.viewportHeightPx);
  REQUIRE(leader);
  request.screenX = (leader->elbow.x + leader->tip.x) * .5;
  request.screenY = (leader->elbow.y + leader->tip.y) * .5;
  request.eyeRay = camera.ScreenRay(request.screenX, request.screenY, request.viewportWidthPx, request.viewportHeightPx);
  request.eyeRayValid = true;
  ray3d::Vec3 cursor;
  REQUIRE(ray3d::RayPlaneIntersect(request.eyeRay, {{0, 0, 0}, {0, 0, 1}}, &cursor));
  request.rawX = cursor.x;
  request.rawY = cursor.y;
  CHECK(ResolveViewportPick(st, request).surveyPointIndex == 0);
  CHECK(ResolveViewportClickPick(st, request, request.lineTol * .5f).surveyPointIndex == 0);

  const auto box = [&](bool window) {
    st.selectedSurveyPointIndices.clear();
    ComputeSelectionFromRect(st, cursor.x - .1f, cursor.y - .1f, 0.f, cursor.x + .1f, cursor.y + .1f, 0.f,
        false, window, true, &camera, request.viewportWidthPx, request.viewportHeightPx);
  };
  box(true);
  CHECK(st.selectedSurveyPointIndices.empty());
  box(false);
  REQUIRE(st.selectedSurveyPointIndices == std::vector<int>{0});

  REQUIRE(CanResetSelectedSurveyLabelPositions(st));
  ResetSelectedSurveyLabelPositions(st);
  CHECK_FALSE(st.drawing.cadAnnotations.front().surveyLabelHasUserOffset);
  CHECK(st.drawing.cadAnnotations.front().boxMinX == defaultLeft);
  CHECK_FALSE(CanResetSelectedSurveyLabelPositions(st));
  CHECK(ResolveViewportPick(st, request).surveyPointIndex == -1);
}

TEST_CASE("Survey grip snap lands on the displayed square before and after moving the label", "[editor][survey]") {
  AppCommandState st;
  SurveyPoint point;
  point.id = 7;
  point.elevation = 12;
  point.labelStyle = SurveyPointLabelStyle::NumberOnly;
  st.drawing.surveyPoints.push_back(point);
  EnsureSurveyPointLabelMtext(st, 0, nullptr);
  REQUIRE(FindSurveyLabelAnnIndex(st, st.drawing.surveyPoints.front()) == 0);
  st.selectedSurveyPointIndices = {0};
  SyncSurveyPointLinkedMtextSelection(st, 0);

  const Camera camera = CadViewCamera(st);
  constexpr float width = 1000, height = 800;
  const float tolerance = camera.orthoHalfH * st.objectSnapAperturePx / height;
  const auto snap = [&](double x, double y, double z, float cursorX, float cursorY, CadSnap::SnapExclude exclude = {}) {
    const CadSnap::GripSnapView view{camera, width, height, cursorX, cursorY};
    const auto hit = CadSnap::FindGripSnap(x, y, st, tolerance, exclude, &view);
    REQUIRE(hit.valid);
    CHECK(hit.kind == CadSnap::Kind::Grip);
    CHECK(hit.z == Catch::Approx(z));
    float sx = 0, sy = 0;
    camera.WorldToScreen(hit.x, hit.y, hit.z, width, height, &sx, &sy);
    return std::pair{sx, sy};
  };

  float markerX = 0, markerY = 0;
  camera.WorldToScreen(0, 0, point.elevation, width, height, &markerX, &markerY);
  const auto [squareX, squareY] = snap(0, 15.0 * 2.0 * camera.orthoHalfH / height, point.elevation,
      markerX + 2, markerY - 14);
  CHECK(squareX == Catch::Approx(markerX).margin(.01));
  CHECK(squareY == Catch::Approx(markerY - 15).margin(.01));
  const auto [diamondX, diamondY] = snap(0, 0, point.elevation, markerX, markerY);
  CHECK(diamondX == Catch::Approx(markerX).margin(.01));
  CHECK(diamondY == Catch::Approx(markerY).margin(.01));

  auto& label = st.drawing.cadAnnotations.front();
  label.surveyLabelHasUserOffset = true;
  label.surveyLabelUserOffsetEast = 15.f;
  label.surveyLabelUserOffsetNorth = 9.f;
  RepositionSurveyLabelMtextForPoint(st, 0);
  const double y = .5 * (label.boxMinY + label.boxMaxY);
  float labelX = 0, labelY = 0;
  camera.WorldToScreen(label.boxMinX, y, label.insZ, width, height, &labelX, &labelY);
  const auto [movedX, movedY] = snap(label.boxMinX, y, label.insZ, labelX + 3, labelY);
  CHECK(movedX == Catch::Approx(labelX).margin(.01));
  CHECK(movedY == Catch::Approx(labelY).margin(.01));
  const CadSnap::GripSnapView view{camera, width, height, labelX, labelY};
  CHECK_FALSE(CadSnap::FindGripSnap(label.boxMinX, y, st, tolerance,
      {true, SelectedEntity::Type::Annotation, 0}, &view).valid);
}

namespace {
// Issue #1805: one polyline (0,0)-(10,0)-(10,10) and one line (20,0)-(30,0), both on layer "Locked".
AppCommandState LockedLayerGripFixture(bool locked) {
  AppCommandState st;
  CadLayerRow layer; layer.name = "Locked"; layer.locked = locked;
  st.drawing.drawingLayerTable.push_back(layer);
  EntityAttributes attrs; attrs.layer = "LOCKED";  // layer names match case-insensitively
  st.drawing.userPolylineOffsets = {0, 3};
  st.drawing.userPolylineVerts = {0,0,0, 10,0,0, 10,10,0};
  st.drawing.userPolylineVertsBulge = {0, 0, 0};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.push_back(attrs);
  st.drawing.userLinesFlat = {20,0,0, 30,0,0};
  st.drawing.userLineAttrs.push_back(attrs);
  st.selection = {SelectedEntity{SelectedEntity::Type::Polyline, 0}, SelectedEntity{SelectedEntity::Type::LineSeg, 0}};
  return st;
}

bool LogMentionsLockedLayer(const std::vector<std::string>& log) {
  return std::any_of(log.begin(), log.end(), [](const std::string& l) { return l.find("locked layer") != std::string::npos; });
}
}  // namespace

TEST_CASE("Grip edits leave objects on a locked layer unchanged and say why (issue #1805)", "[editor][issue1805]") {
  AppCommandState st = LockedLayerGripFixture(true);
  const auto polyBefore = st.drawing.userPolylineVerts;
  const auto lineBefore = st.drawing.userLinesFlat;

  SECTION("Stretch: neither the polyline vertex nor the line end is grabbed") {
    std::vector<std::string> log;
    CHECK_FALSE(TryBeginEntityGripAtLocal(st, 10.f, 0.f, 0.5f, &log));
    CHECK(LogMentionsLockedLayer(log));
    log.clear();
    CHECK_FALSE(TryBeginEntityGripAtLocal(st, 30.f, 0.f, 0.5f, &log));
    CHECK(LogMentionsLockedLayer(log));
    CHECK_FALSE(st.entityGripMoveActive);
  }
  SECTION("Lengthen arms through the same grab, so it is refused too") {
    std::vector<std::string> log;
    CHECK_FALSE(TryBeginEntityGripAtLocal(st, 20.f, 0.f, 0.5f, &log));
    CHECK_FALSE(st.entityGripMoveActive);
    CHECK(LogMentionsLockedLayer(log));
    // The grip menu asks the guard first, so a coincident unlocked grip is never armed in its place.
    log.clear();
    CHECK(CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::LineSeg, 0}, &log, "Lengthen"));
    REQUIRE(log.size() == 1);
    CHECK(log.back().rfind("Lengthen", 0) == 0);
    CHECK(log.back().find("\"Locked\"") != std::string::npos);  // names the layer as the table spells it
  }
  SECTION("Add Vertex and Remove Vertex") {
    std::vector<std::string> log;
    CHECK_FALSE(CadGripMenuAddPolylineVertex(st, 0, 0, &log));
    CHECK(LogMentionsLockedLayer(log));
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().rfind("Add Vertex", 0) == 0);  // reported under the action's own name
    log.clear();
    CHECK_FALSE(CadGripMenuRemovePolylineVertex(st, 0, 1, &log));
    CHECK(LogMentionsLockedLayer(log));
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().rfind("Remove Vertex", 0) == 0);
    CHECK_FALSE(st.entityGripMoveActive);
  }
  SECTION("A miss far from any grip says nothing") {
    std::vector<std::string> log;
    CHECK_FALSE(TryBeginEntityGripAtLocal(st, 50.f, 50.f, 0.5f, &log));
    CHECK(log.empty());
  }
  CHECK(st.drawing.userPolylineVerts == polyBefore);
  CHECK(st.drawing.userLinesFlat == lineBefore);
  CHECK(st.drawing.userPolylineOffsets.size() == 2);
  CHECK(st.drawing.userPolylineOffsets.back() == 3);
}

TEST_CASE("Grip edits on unlocked layers work as before (issue #1805)", "[editor][issue1805]") {
  AppCommandState st = LockedLayerGripFixture(false);
  std::vector<std::string> log;
  REQUIRE(TryBeginEntityGripAtLocal(st, 30.f, 0.f, 0.5f, &log));
  CHECK(st.entityGripMoveActive);
  CHECK(st.entityGripType == SelectedEntity::Type::LineSeg);
  CHECK(st.entityGripWhich == 1);
  RestoreEntityGripOriginal(st);
  ClearEntityGripInteraction(st);
  REQUIRE(CadGripMenuRemovePolylineVertex(st, 0, 1, &log));
  CHECK(st.drawing.userPolylineOffsets.back() == 2);
  REQUIRE(CadGripMenuAddPolylineVertex(st, 0, 0, &log));
  CHECK(st.drawing.userPolylineOffsets.back() == 3);
  CHECK_FALSE(LogMentionsLockedLayer(log));
  CHECK_FALSE(CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::Polyline, 0}, &log));
  CHECK_FALSE(CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::LineSeg, 7}, &log));  // out of range
}

TEST_CASE("Text and alignments on a locked layer are locked to grips too (issue #1814)", "[editor][issue1814]") {
  AppCommandState st;
  CadLayerRow locked; locked.name = "Locked"; locked.locked = true;
  st.drawing.drawingLayerTable.push_back(locked);
  st.drawing.cadAnnotations.push_back(CadAnnotation{});
  EntityAttributes onLocked; onLocked.layer = "Locked";
  st.drawing.cadAnnotationAttrs.push_back(onLocked);
  CHECK(CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::Annotation, 0}, nullptr));
  st.drawing.cadAnnotationAttrs[0].layer = "";  // layer 0, unlocked
  CHECK_FALSE(CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::Annotation, 0}, nullptr));
  st.drawing.alignments.emplace_back();
  st.drawing.alignments[0].layer = "locked";
  CHECK(CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::Alignment, 0}, nullptr));
  CHECK_FALSE(CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::Alignment, 1}, nullptr));
}

TEST_CASE("A grip shared by a locked and an unlocked object moves only the unlocked one (issue #1805)",
          "[editor][issue1805]") {
  AppCommandState st;
  CadLayerRow locked; locked.name = "Locked"; locked.locked = true;
  st.drawing.drawingLayerTable.push_back(locked);
  // Line 0 (locked) and line 1 (layer 0) meet at (10,0).
  st.drawing.userLinesFlat = {0,0,0, 10,0,0, 10,0,0, 20,0,0};
  EntityAttributes onLocked; onLocked.layer = "Locked";
  st.drawing.userLineAttrs = {onLocked, EntityAttributes{}};
  st.selection = {SelectedEntity{SelectedEntity::Type::LineSeg, 0}, SelectedEntity{SelectedEntity::Type::LineSeg, 1}};
  std::vector<std::string> log;
  REQUIRE(TryBeginEntityGripAtLocal(st, 10.f, 0.f, 0.5f, &log));
  CHECK(st.entityGripEntityIndex == 1);
  CHECK(st.entityGripWhich == 0);
  CHECK(st.entityGripCompanions.empty());  // the locked line's end does not follow
  CHECK(log.empty());
}

TEST_CASE("A click made while the pointer moves is not a drag", "[editor][selection]") {
  CHECK_FALSE(ViewportPressWasDrag(0.0, 5000.0));   // held still
  CHECK_FALSE(ViewportPressWasDrag(7.9, 5000.0));   // hand tremor
  CHECK(ViewportPressWasDrag(8.0, kViewportDragHoldMs));
  CHECK_FALSE(ViewportPressWasDrag(300.0, kViewportDragHoldMs - 1.0));  // clicked in passing
}

TEST_CASE("In Shaded, a solid's face is picked over another solid's hidden edge behind it", "[pick]") {
  AppCommandState st;
  std::vector<std::string> log;
  for (const char* line : {"VS SHADED", "BOX 0,0,0 12 8 2", "BOX 4.5,3,2 3 2 1.5"}) {  // centred on their points
    char buf[256];
    std::snprintf(buf, sizeof buf, "%s", line);
    ProcessCommandLineSubmit(buf, sizeof buf, st, log);
  }
  REQUIRE(st.drawing.cadSolids.size() == 2);
  RefreshSolidDisplayGeometry(st);

  // Through the small box's east face at (6, 3.2, 2), then the big box's far top edge at (5.5, 4, 1).
  const ray3d::Vec3 dir = ray3d::Normalize({-0.5, 0.8, -1.0});
  const ray3d::Ray ray{ray3d::Sub({6.0, 3.2, 2.0}, ray3d::Scale(dir, 50.0)), dir};
  ViewportPickRequest rq;
  rq.orbitRay = &ray;
  rq.eyeRay = ray;
  rq.eyeRayValid = true;
  rq.lineTol = 0.1;
  rq.orthoHalfH = 7.f;
  rq.viewportHeightPx = 640.f;
  rq.modelSpace = true;
  const ViewportPickResult hit = ResolveViewportPick(st, rq);
  CHECK(hit.entity.type == SelectedEntity::Type::Solid);
  CHECK(hit.entity.index == 1);
}

TEST_CASE("Where a polyline crosses the cursor twice, its nearer piece decides what is in front", "[pick]") {
  AppCommandState st;
  std::vector<std::string> log;
  // The far piece comes first in the polyline; the line lies between the two.
  for (const char* line : {"3DPOLY", "-5,0,0", "5,0,0", "0,-5,10", "0,5,10", "", "LINE", "-5,-5,5", "5,5,5", ""}) {
    char buf[256];
    std::snprintf(buf, sizeof buf, "%s", line);
    ProcessCommandLineSubmit(buf, sizeof buf, st, log);
  }
  REQUIRE(st.drawing.userPolylineOffsets.size() == 2);
  REQUIRE(st.drawing.lineCount() == 1);
  const ray3d::Ray ray{{0.0, 0.0, 50.0}, {0.0, 0.0, -1.0}};
  std::vector<CadPickCandidate> candidates;
  SelectedEntity hit;
  double d2 = 0.0;
  REQUIRE(PickClosestCadEntity(st, 0.0, 0.0, 0.1, &hit, &d2, &ray, &candidates));
  REQUIRE(candidates.size() == 2);
  REQUIRE(PickCadEntityByDepth(candidates, &hit, &ray));
  CHECK(hit.type == SelectedEntity::Type::Polyline);
}
