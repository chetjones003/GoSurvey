// Lengths of shapes, and QUICKSELECT finding them by it, held to hand math (issue #1908). HandMathShapes.py works them out;
// HandMathShapes.ps1 checks them by laying short chords along each curve. The Properties panel is held to the same key in
// qt/PropertiesPanelMeasurementTests.cpp.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "CadPropertyEdit.hpp"
#include "HandMath.hpp"
#include "HandMathJob.hpp"
#include "HandMathShapes.hpp"

using handmath::Shape;
using handmath::Tally;
using QO = AppCommandState::QsOperator;
using QP = AppCommandState::QsProperty;

namespace {

void QuickSelect(AppCommandState& st, QP property, QO is, const std::string& value) {
  std::vector<std::string> log;
  st.qsApplyTo = AppCommandState::QsApplyTo::EntireDrawing;
  st.qsObjectType = AppCommandState::QsObjectType::All;
  st.qsIncludeMode = AppCommandState::QsInclude::Include;
  st.qsAppendToExisting = false;
  st.qsProperty = property;
  st.qsOperator = is;
  std::snprintf(st.qsValueBuf, sizeof(st.qsValueBuf), "%s", value.c_str());
  ExecuteQuickSelect(st, log);
}

bool Selected(const AppCommandState& st, const SelectedEntity& e) {
  for (const SelectedEntity& s : st.selection)
    if (s.type == e.type && s.index == e.index) return true;
  return false;
}

}  // namespace

TEST_CASE("Every shape has its hand-math length, and QUICKSELECT finds it by that", "[handmath][shapes][issue1908]") {
  for (const double origin : {0.0, 13400000.0}) {
    AppCommandState st;
    st.drawing.worldDocumentOriginX = origin;
    const std::vector<Shape> shapes = handmath::AddShapes(st.drawing);
    REQUIRE(shapes.size() == 333);
    Tally length("lengths");
    int missed = 0, extra = 0;
    for (size_t i = 0; i < shapes.size(); ++i) {
      const Shape& s = shapes[i];
      const double want = std::strtod(s.length.c_str(), nullptr);
      const auto got = propedit::PlanLength(st.drawing, s.entity);
      const bool circle = s.entity.type == SelectedEntity::Type::Circle;
      CHECK(got.has_value() == !circle);
      if (circle) continue;
      // Corners 13.4 million feet from the origin are good to 2e-9 ft each.
      length.Near(*got, want, 1e-7 + 1e-12 * want, "shape " + std::to_string(i));
      if (i % 5 != 0) continue;
      QuickSelect(st, QP::Length, QO::Equals, s.length);
      missed += !Selected(st, s.entity);
      for (const SelectedEntity& e : st.selection) {
        const auto other = propedit::PlanLength(st.drawing, e);
        extra += !other || std::fabs(*other - want) > 1.1e-5;
      }
      QuickSelect(st, QP::Length, QO::LessThan, s.length);
      extra += Selected(st, s.entity);
    }
    length.Finish(300);
    CHECK(missed == 0);
    CHECK(extra == 0);
    // What has no length, or no radius, is never shorter than something.
    QuickSelect(st, QP::Length, QO::LessThan, "1e12");
    CHECK(st.selection.size() == 303);
    QuickSelect(st, QP::Radius, QO::LessThan, "1e12");
    CHECK(st.selection.size() == 70);
    QuickSelect(st, QP::Length, QO::SelectAll, "");
    CHECK(st.selection.size() == 333);
  }
}

TEST_CASE("QUICKSELECT finds survey points by the coordinates they are given", "[handmath][shapes][issue1908]") {
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 2345000.0;
  st.drawing.worldDocumentOriginY = 654000.0;
  for (int i = 0; i < 5; ++i) {
    SurveyPoint p;
    p.id = i + 1;
    p.easting = 2345678.901 + i - st.drawing.worldDocumentOriginX;
    p.northing = 654321.098 + i - st.drawing.worldDocumentOriginY;
    st.drawing.surveyPoints.push_back(p);
  }
  QuickSelect(st, QP::Easting, QO::Equals, "2345680.901");
  CHECK(st.selectedSurveyPointIndices == std::vector<int>{2});
  QuickSelect(st, QP::Northing, QO::GreaterThan, "654323.098");
  CHECK(st.selectedSurveyPointIndices == std::vector<int>{3, 4});
}
