#include "CadCommands.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("FINDOUTLIERS selects distant visible geometry without marking an edit", "[entitykindops][extents]") {
  AppCommandState st;
  st.uiViewportWidthPx = 800;
  st.uiViewportHeightPx = 600;
  for (int i = 0; i < 12; ++i) {
    st.drawing.pushLine(CadLineRecord{double(i), 0., 0., double(i), 10., 0.});
    st.drawing.userLineAttrs.emplace_back();
  }
  st.drawing.pushLine(CadLineRecord{10000., 10000., 0., 10010., 10010., 0.});
  st.drawing.userLineAttrs.emplace_back();
  st.drawing.pushLine(CadLineRecord{20000., 20000., 0., 20010., 20010., 0.});
  st.drawing.userLineAttrs.emplace_back().layer = "Off";
  CadLayerRow hidden;
  hidden.name = "Off";
  hidden.on = false;
  st.drawing.drawingLayerTable.push_back(hidden);

  const auto revision = st.cadGpuRevision;
  std::vector<std::string> log;
  const auto candidates = FindOutliers(st, log);
  REQUIRE(candidates);
  REQUIRE(candidates->size() == 1);
  CHECK(st.selection.empty());
  FocusDrawingOutliers(st, *candidates);
  REQUIRE(st.selection.size() == 1);
  CHECK(st.selection[0].type == SelectedEntity::Type::LineSeg);
  CHECK(st.selection[0].index == 12);
  CHECK(st.viewportPanX == Catch::Approx(10005.));
  CHECK(st.viewportPanY == Catch::Approx(10005.));
  CHECK(st.cadGpuRevision == revision);
}

