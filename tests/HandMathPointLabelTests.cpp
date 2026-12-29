// Issue #1908: survey point labels print hand-math coordinates and elevations, in the drawing's units and in metres, feet
// and inches of the drawing's own foot. The key comes from HandMathPointLabels.py; HandMathPointLabels.ps1 confirms it.
#include "HandMath.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "CadCommands.hpp"

TEST_CASE("Survey point labels print hand-math numbers", "[handmath][pointlabels][issue1908]") {
  int checked = 0, wrong = 0;
  std::string first;
  const auto ft = [](long long mils) { return static_cast<double>(mils) / 1000.0; };
  const auto label = [&](int units, bool usFoot, long long e, long long n, long long z, int places, const std::string& want) {
    AppCommandState st;
    std::vector<std::string> log;
    st.drawing.drawingInsUnits = units;
    st.drawing.drawingSettings.footDefinition =
        usFoot ? DrawingSettings::FootDefinition::UsSurvey : DrawingSettings::FootDefinition::International;
    // Held from a round origin near the point, as a drawing holds it.
    const long long ox = e / 1000000 * 1000000, oy = n / 1000000 * 1000000;
    st.drawing.worldDocumentOriginX = ft(ox);
    st.drawing.worldDocumentOriginY = ft(oy);
    SurveyPointLabelStyleDefinition style;
    style.name = "KEY";
    SurveyPointLabelComponent text;
    text.contents.clear();
    const std::string p = "P" + std::to_string(places);
    for (const char* what : {"Northing", "Easting", "Point Elevation"})
      for (const char* unit : {"", "Um|", "Uft|", "Uin|"})
        text.contents += (text.contents.empty() ? "<[" : " <[") + std::string(what) + "(" + unit + p + ")]>";
    style.components.push_back(text);
    st.drawing.surveyPointLabelStyles.push_back(style);
    SurveyPoint point;
    point.id = 7;
    point.easting = ft(e - ox);
    point.northing = ft(n - oy);
    point.elevation = ft(z);
    point.labelStyle = SurveyPointLabelStyle::NumberDesc;
    point.labelStyleName = "KEY";
    st.drawing.surveyPoints.push_back(point);

    const auto same = [&](const std::string& shown, const std::string& expected) {
      ++checked;
      if (shown != expected && ++wrong <= 4) first += "\n  shown    " + shown + "\n  expected " + expected;
    };
    EnsureSurveyPointLabelMtext(st, 0, &log);
    REQUIRE(st.drawing.cadAnnotations.size() == 1);
    same(st.drawing.cadAnnotations[0].text, want);
    // As laid out on screen, part by part.
    const auto parts = LayoutSurveyPointLabelComponents(st.drawing.surveyPoints[0], style, 0.05, places, st.drawing.worldDocumentOriginX,
                                                        st.drawing.worldDocumentOriginY, {}, false, SurveyPointLabelFormatOf(st.drawing));
    REQUIRE(parts.size() == 1);
    same(parts[0].text, want);
    // The built-in styles print the drawing's own units.
    st.surveyPointDisplayPrecision = places;
    st.drawing.surveyPoints[0].labelStyleName.clear();
    st.drawing.surveyPoints[0].labelStyle = SurveyPointLabelStyle::NumberNorthEastElev;
    st.drawing.display.surveyLabelTemplates.numberNorthEastElev = "{id}: {north} {east} {elev}";
    EnsureSurveyPointLabelMtext(st, 0, &log);
    REQUIRE(st.drawing.cadAnnotations.size() == 1);
    same(st.drawing.cadAnnotations[0].text, "7: " + handmath::RoundedMils(n, places) + " " + handmath::RoundedMils(e, places) + " " +
                                                handmath::RoundedMils(z, places));
  };
#define LABEL(...) label(__VA_ARGS__);
#include "HandMathPointLabels.inc"
#undef LABEL
  INFO(wrong << " of " << checked << " labels wrong" << first);
  CHECK(wrong == 0);
  CHECK(checked == 3 * 480);
}
