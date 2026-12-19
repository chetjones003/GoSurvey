// Issue #1799: AutoCAD-style ZOOM command with Extents / All / Previous / Window / Center / Scale / Object.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CadCommands.hpp"
#include "engine/StepEngine.hpp"
#include "ucs/CadUcsViewSessions.hpp"
#include "ViewportPickPolicy.hpp"
#include <GoSurvey/UI/StepPrompt.hpp>

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace {

void SubmitLine(AppCommandState& st, const std::string& line, std::vector<std::string>& log) {
  char buf[512]{};
  const size_t n = std::min(line.size(), sizeof(buf) - 1);
  std::memcpy(buf, line.data(), n);
  buf[n] = '\0';
  ProcessCommandLineSubmit(buf, static_cast<int>(sizeof(buf)), st, log);
}

void AddLine(AppCommandState& st, double x0, double y0, double x1, double y1, double z0 = 0.0, double z1 = 0.0) {
  st.drawing.userLinesFlat.push_back(static_cast<float>(x0));
  st.drawing.userLinesFlat.push_back(static_cast<float>(y0));
  st.drawing.userLinesFlat.push_back(static_cast<float>(z0));
  st.drawing.userLinesFlat.push_back(static_cast<float>(x1));
  st.drawing.userLinesFlat.push_back(static_cast<float>(y1));
  st.drawing.userLinesFlat.push_back(static_cast<float>(z1));
  st.drawing.userLineAttrs.emplace_back();
}

} // namespace

TEST_CASE("ZOOM offers AutoCAD options and exact autocomplete instead of jumping to ZOOMWINDOW",
          "[zoom][issue1799]") {
  // Exact-match autocomplete: ZOOM and Z resolve to ZOOM, never jumping to ZOOMWINDOW.
  {
    const auto zoomSug = FuzzyCommandSuggestions("ZOOM", 1);
    REQUIRE(zoomSug.size() == 1);
    CHECK(zoomSug[0].name == "ZOOM");
    CHECK(zoomSug[0].exactMatch);

    const auto zSug = FuzzyCommandSuggestions("Z", 1);
    REQUIRE(zSug.size() == 1);
    CHECK(zSug[0].name == "ZOOM");
    CHECK(zSug[0].exactMatch);

    const auto zeSug = FuzzyCommandSuggestions("ZE", 1);
    REQUIRE(zeSug.size() == 1);
    CHECK(zeSug[0].name == "ZOOMEXTENTS");
    CHECK(zeSug[0].exactMatch);

    const auto zwSug = FuzzyCommandSuggestions("ZW", 1);
    REQUIRE(zwSug.size() == 1);
    CHECK(zwSug[0].name == "ZOOMWINDOW");
    CHECK(zwSug[0].exactMatch);
  }

  AppCommandState st;
  std::vector<std::string> log;
  AddLine(st, 0.0, 0.0, 100.0, 100.0);

  // Bare ZOOM enters WaitOptionOrWindowCorner (not ZOOM WINDOW) and advertises clickable options.
  SubmitLine(st, "ZOOM", log);
  REQUIRE(st.active == CadCommandKind::Zoom);
  auto* zsess = st.sessionAs<stepengine::ZoomSession>();
  REQUIRE(zsess != nullptr);
  CHECK(zsess->phase == stepengine::ZoomPhase::WaitOptionOrWindowCorner);

  const std::string prompt = ActiveCommandPromptHint(st);
  const auto parsed = GoSurvey::UI::ReadStepPrompt(prompt, "ZOOM");
  CHECK(parsed.command == "ZOOM");
  CHECK(parsed.defaultValue == "Extents");
  REQUIRE(parsed.options.size() == 7);
  CHECK(parsed.options[0].shortcut == "A");
  CHECK(parsed.options[1].shortcut == "C");
  CHECK(parsed.options[2].shortcut == "E");
  CHECK(parsed.options[3].shortcut == "O");
  CHECK(parsed.options[4].shortcut == "P");
  CHECK(parsed.options[5].shortcut == "S");
  CHECK(parsed.options[6].shortcut == "W");

  CHECK(ViewportClickRouteFor(st) == ViewportClickRoute::SelectionBox);
  CHECK(ViewportUseRawWorldForSelectionRectPick(st));
  CHECK_FALSE(ViewportIsObjectSelectionStep(st));

  // Unknown option stays in ZOOM rather than silently exiting.
  log.clear();
  SubmitLine(st, "bogus", log);
  CHECK(st.active == CadCommandKind::Zoom);
  REQUIRE_FALSE(log.empty());
  CHECK(log.back().find("unknown option") != std::string::npos);

  // ZOOM -> E frames extents and records the previous view.
  st.viewportPanX = -500.0;
  st.viewportPanY = -500.0;
  st.viewportZoom = 0.25f;
  SubmitLine(st, "E", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.pendingZoomExtents);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  CHECK_FALSE(st.pendingZoomExtents);
  CHECK(st.viewportPanX == Catch::Approx(50.0).margin(1e-3));
  CHECK(st.viewportPanY == Catch::Approx(50.0).margin(1e-3));
  const float extentsZoom = st.viewportZoom;
  CHECK(extentsZoom > 0.5f);

  // ZOOM -> P restores the view from before ZOOM E.
  SubmitLine(st, "ZOOM", log);
  SubmitLine(st, "P", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.viewportPanX == Catch::Approx(-500.0).margin(1e-6));
  CHECK(st.viewportPanY == Catch::Approx(-500.0).margin(1e-6));
  CHECK(st.viewportZoom == Catch::Approx(0.25f).margin(1e-5f));

  // Empty history reports cleanly without mutating the camera.
  log.clear();
  SubmitLine(st, "Z P", log);
  CHECK(st.active == CadCommandKind::None);
  REQUIRE_FALSE(log.empty());
  CHECK(log.back().find("no previous view") != std::string::npos);

  // Blank Enter at ZOOM prompt takes default <Extents>.
  SubmitLine(st, "ZOOM", log);
  SubmitLine(st, "", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.pendingZoomExtents);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  CHECK(st.viewportPanX == Catch::Approx(50.0).margin(1e-3));
  CHECK(st.viewportZoom == Catch::Approx(extentsZoom).margin(1e-4f));

  // Direct viewport clicks from bare ZOOM still work as a zoom window.
  SubmitLine(st, "ZOOM", log);
  REQUIRE(st.active == CadCommandKind::Zoom);
  BeginSelectionBoxCorner(st, 10.f, 20.f, 0.f, 0.f);
  CHECK(st.selBoxWaitingSecond);
  SubmitViewportPick(st, 50.0, 60.0, log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.pendingZoomWindow);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  CHECK(st.viewportPanX == Catch::Approx(30.0).margin(1e-3));
  CHECK(st.viewportPanY == Catch::Approx(40.0).margin(1e-3));

  // Active-command guard: ZOOM refuses while LINE is active without disturbing LINE.
  SubmitLine(st, "LINE", log);
  REQUIRE(st.active == CadCommandKind::Line);
  log.clear();
  StartZoomCommand(st, "E", log);
  CHECK(st.active == CadCommandKind::Line);
  REQUIRE_FALSE(log.empty());
  CHECK(log.back().find("finish or cancel") != std::string::npos);
  CancelActiveCommand(st, log);
}

TEST_CASE("ZOOM All includes outliers and source limits; Window, Center, Scale, Object, and Previous work end to end",
          "[zoom][issue1799]") {
  AppCommandState st;
  std::vector<std::string> log;

  // Build 20 clustered lines near [100..110] and one distant outlier at [10000, 10000].
  for (int i = 0; i < 20; ++i)
    AddLine(st, 100.0, 100.0 + i * 0.5, 110.0, 100.0 + i * 0.5);
  AddLine(st, 10000.0, 10000.0, 10010.0, 10010.0);

  // ZOOM E skips the distant outlier.
  SubmitLine(st, "Z E", log);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  const float zoomExtentsVal = st.viewportZoom;
  CHECK(st.viewportPanX == Catch::Approx(105.0).margin(1.0));

  // ZOOM A includes ALL entities including the outlier.
  SubmitLine(st, "Z A", log);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  CHECK(st.viewportZoom < zoomExtentsVal * 0.05f);
  CHECK(st.viewportPanX > 4000.0);

  // ZOOM A also respects sourceDrawing limits when wider than geometry.
  st.drawing.sourceDrawing.present = true;
  st.drawing.sourceDrawing.limitsMin = {-5000.0, -5000.0};
  st.drawing.sourceDrawing.limitsMax = {25000.0, 25000.0};
  SubmitLine(st, "ZOOM ALL", log);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  CHECK(st.viewportPanX == Catch::Approx(10000.0).margin(5.0));

  // ZOOM W with typed coordinates frames the window and records history.
  SubmitLine(st, "ZOOM W 0,0 200,100", log);
  CHECK(st.active == CadCommandKind::None);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  CHECK(st.viewportPanX == Catch::Approx(100.0).margin(1e-3));
  CHECK(st.viewportPanY == Catch::Approx(50.0).margin(1e-3));
  const float winZoom = st.viewportZoom;

  // ZOOM direct scale factor (2X, 0.5X, 1/2X) and invalid factor rejection.
  SubmitLine(st, "Z 2X", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.viewportZoom == Catch::Approx(winZoom * 2.f).margin(1e-4f));

  SubmitLine(st, "ZOOM S 1/2X", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.viewportZoom == Catch::Approx(winZoom).margin(1e-4f));

  const float zoomBeforeBad = st.viewportZoom;
  const size_t histBeforeBad = st.viewPrevious.size();
  SubmitLine(st, "ZOOM S 0", log);
  CHECK(st.active == CadCommandKind::Zoom);
  CHECK(st.viewportZoom == Catch::Approx(zoomBeforeBad));
  CHECK(st.viewPrevious.size() == histBeforeBad);
  SubmitLine(st, "-3x", log);
  CHECK(st.active == CadCommandKind::Zoom);
  CHECK(st.viewportZoom == Catch::Approx(zoomBeforeBad));
  SubmitLine(st, "1/0x", log);
  CHECK(st.active == CadCommandKind::Zoom);
  CHECK(st.viewportZoom == Catch::Approx(zoomBeforeBad));
  SubmitLine(st, "nan", log);
  CHECK(st.active == CadCommandKind::Zoom);
  CHECK(st.viewportZoom == Catch::Approx(zoomBeforeBad));
  CancelActiveCommand(st, log);

  // XP outside a layout viewport is rejected cleanly without mutating zoom.
  log.clear();
  SubmitLine(st, "ZOOM 1/50XP", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.viewportZoom == Catch::Approx(zoomBeforeBad));
  REQUIRE_FALSE(log.empty());
  CHECK(log.back().find("viewport") != std::string::npos);

  // ZOOM Center: point + height, and point + blank Enter keeps zoom.
  SubmitLine(st, "ZOOM C 25,75 50", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.viewportPanX == Catch::Approx(25.0).margin(1e-6));
  CHECK(st.viewportPanY == Catch::Approx(75.0).margin(1e-6));
  CHECK(st.viewportZoom == Catch::Approx(2.0f).margin(1e-4f));

  SubmitLine(st, "ZOOM", log);
  SubmitLine(st, "C", log);
  CHECK(ViewportClickRouteFor(st) == ViewportClickRoute::SnappedPointPick);
  CHECK_FALSE(stepengine::ActiveIsZoomRegionBox(st));
  SubmitLine(st, "40,60", log);
  SubmitLine(st, "", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.viewportPanX == Catch::Approx(40.0).margin(1e-6));
  CHECK(st.viewportPanY == Catch::Approx(60.0).margin(1e-6));
  CHECK(st.viewportZoom == Catch::Approx(2.0f).margin(1e-4f));

  // ZOOM Object frames only the selected entity; without pre-selection it prompts and finishes on Enter.
  st.selection.clear();
  SubmitLine(st, "ZOOM O", log);
  REQUIRE(st.active == CadCommandKind::Zoom);
  CHECK(ViewportClickRouteFor(st) == ViewportClickRoute::SelectionAccumulate);
  CHECK(ViewportIsObjectSelectionStep(st));
  st.selection.push_back({SelectedEntity::Type::LineSeg, 20});  // the [10000..10010] line
  SubmitLine(st, "", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.pendingZoomObject);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  CHECK(st.viewportPanX == Catch::Approx(10005.0).margin(1e-2));
  CHECK(st.viewportPanY == Catch::Approx(10005.0).margin(1e-2));

  // ZOOM Previous restores the view before ZOOM Object (40, 60, zoom=2).
  SubmitLine(st, "Z P", log);
  CHECK(st.viewportPanX == Catch::Approx(40.0).margin(1e-6));
  CHECK(st.viewportPanY == Catch::Approx(60.0).margin(1e-6));
  CHECK(st.viewportZoom == Catch::Approx(2.0f).margin(1e-4f));

  // 3D orbited view: ZOOM E records orientation and ZOOM P restores 3D orientation + panZ.
  st.viewportAzimuthDeg = 45.f;
  st.viewportElevationDeg = 35.f;
  st.viewportPanZ = 12.5;
  AddLine(st, 0.0, 0.0, 10.0, 10.0, 0.0, 50.0);
  SubmitLine(st, "ZOOM E", log);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 800, 600, 800.f / 600.f, log);
  st.viewportAzimuthDeg = 120.f;
  st.viewportElevationDeg = 60.f;
  SubmitLine(st, "Z P", log);
  CHECK(st.viewportAzimuthDeg == Catch::Approx(45.f));
  CHECK(st.viewportElevationDeg == Catch::Approx(35.f));
  CHECK(st.viewportPanZ == Catch::Approx(12.5).margin(1e-6));

  // ZOOM Previous stack depth is bounded by kViewPreviousDepth (10).
  st.viewPrevious.clear();
  for (int i = 1; i <= 15; ++i)
    SubmitLine(st, "Z C " + std::to_string(i * 10) + ",0 50", log);
  CHECK(st.viewPrevious.size() == kViewPreviousDepth);
  int popped = 0;
  while (ApplyZoomPrevious(st, log))
    ++popped;
  CHECK(popped == static_cast<int>(kViewPreviousDepth));

  // Tab switch preserves viewPrevious per document; ClearCadGeometry clears it.
  st.documents.resize(2);
  st.activeDrawingIdx = 0;
  SubmitLine(st, "Z C 10,10 50", log);
  REQUIRE(st.viewPrevious.size() == 1);
  SaveDocumentToSnapshot(st, 0);
  RestoreDocumentFromSnapshot(st, 1);
  CHECK(st.viewPrevious.empty());
  RestoreDocumentFromSnapshot(st, 0);
  CHECK(st.viewPrevious.size() == 1);
  ClearCadGeometry(st);
  CHECK(st.viewPrevious.empty());
}

TEST_CASE("ZOOM in floating paper-space viewport supports XP, Extents, All, Window, Previous, and respects lock",
          "[zoom][issue1799]") {
  AppCommandState st;
  std::vector<std::string> log;
  AddLine(st, 0.0, 0.0, 200.0, 100.0);

  PaperLayout layout;
  layout.name = "Sheet1";
  Viewport vp;
  vp.paperXIn = 1.f;
  vp.paperYIn = 1.f;
  vp.paperWIn = 8.f;
  vp.paperHIn = 4.f;
  vp.modelCenterX = 500.0;
  vp.modelCenterY = 500.0;
  vp.scaleModelPerPaperIn = 100.f;
  layout.viewports.push_back(vp);
  st.drawing.paperLayouts.push_back(layout);
  st.activeSpaceIndex = 0;
  st.floatingViewportLayout = 0;
  st.floatingViewportIndex = 0;

  // ZOOM 1/50XP sets viewport scale to 50 model units per paper inch.
  SubmitLine(st, "ZOOM 1/50XP", log);
  CHECK(st.active == CadCommandKind::None);
  CHECK(st.drawing.paperLayouts[0].viewports[0].scaleModelPerPaperIn == Catch::Approx(50.f).margin(1e-4f));

  // ZOOM E frames model extents into the viewport (even with fbW == 0, REQ-123).
  SubmitLine(st, "Z E", log);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 0, 0, 1.f, log);
  CHECK(st.drawing.paperLayouts[0].viewports[0].modelCenterX == Catch::Approx(100.0).margin(1e-2));
  CHECK(st.drawing.paperLayouts[0].viewports[0].modelCenterY == Catch::Approx(50.0).margin(1e-2));

  // ZOOM W frames a window into the viewport.
  SubmitLine(st, "Z W 0,0 40,20", log);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 0, 0, 1.f, log);
  CHECK(st.drawing.paperLayouts[0].viewports[0].modelCenterX == Catch::Approx(20.0).margin(1e-2));
  CHECK(st.drawing.paperLayouts[0].viewports[0].modelCenterY == Catch::Approx(10.0).margin(1e-2));

  // ZOOM P steps back to extents, then back to 1/50XP state (500,500, scale 50).
  SubmitLine(st, "Z P", log);
  CHECK(st.drawing.paperLayouts[0].viewports[0].modelCenterX == Catch::Approx(100.0).margin(1e-2));
  SubmitLine(st, "Z P", log);
  CHECK(st.drawing.paperLayouts[0].viewports[0].modelCenterX == Catch::Approx(500.0).margin(1e-4));
  CHECK(st.drawing.paperLayouts[0].viewports[0].scaleModelPerPaperIn == Catch::Approx(50.f).margin(1e-4f));

  // Locked viewport refuses ZOOM E, ZOOM 1/20XP, and ZOOM P without mutating the viewport.
  st.drawing.paperLayouts[0].viewports[0].locked = true;
  const float lockedScale = st.drawing.paperLayouts[0].viewports[0].scaleModelPerPaperIn;
  SubmitLine(st, "ZOOM 1/20XP", log);
  CHECK(st.drawing.paperLayouts[0].viewports[0].scaleModelPerPaperIn == Catch::Approx(lockedScale));
  SubmitLine(st, "Z E", log);
  ProcessPendingViewportZoom(st, nullptr, nullptr, nullptr, 0, 0, 1.f, log);
  CHECK(st.drawing.paperLayouts[0].viewports[0].scaleModelPerPaperIn == Catch::Approx(lockedScale));
  SubmitLine(st, "Z P", log);
  CHECK(st.drawing.paperLayouts[0].viewports[0].scaleModelPerPaperIn == Catch::Approx(lockedScale));
}
