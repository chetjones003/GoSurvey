// Point Style dialog editing rules: naming, what the dialog opens on, what it stores back, and
// keeping points and point groups attached to a renamed or deleted style.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "GoSurvey/Survey/SurveyPointStyleEdit.hpp"

namespace {

SurveyPointStyleDefinition Named(const std::string& name) {
  SurveyPointStyleDefinition style;
  style.name = name;
  return style;
}

SurveyPoint PointWithStyle(int id, const std::string& style) {
  SurveyPoint point;
  point.id = id;
  point.styleName = style;
  return point;
}

}  // namespace

TEST_CASE("Unique point style names skip existing names case-insensitively", "[survey][point-style]") {
  const std::vector<SurveyPointStyleDefinition> styles = {Named("Standard"), Named("basic"), Named("Basic (2)")};
  CHECK(UniqueSurveyPointStyleName(styles, "Control") == "Control");
  CHECK(UniqueSurveyPointStyleName(styles, "Basic") == "Basic (3)");
  CHECK(UniqueSurveyPointStyleName(styles, "") == "Point Style");
}

TEST_CASE("Point style names are validated against the other styles", "[survey][point-style]") {
  const std::vector<SurveyPointStyleDefinition> styles = {Named("Standard"), Named("Basic")};
  CHECK(SurveyPointStyleNameProblem(styles, "Control", "").empty());
  CHECK_FALSE(SurveyPointStyleNameProblem(styles, "", "").empty());
  CHECK_FALSE(SurveyPointStyleNameProblem(styles, "   ", "").empty());
  CHECK_FALSE(SurveyPointStyleNameProblem(styles, " Control", "").empty());
  CHECK_FALSE(SurveyPointStyleNameProblem(styles, "<NONE>", "").empty());
  CHECK_FALSE(SurveyPointStyleNameProblem(styles, "BASIC", "").empty());
  SECTION("editing a style may keep its own name or change only its case") {
    CHECK(SurveyPointStyleNameProblem(styles, "Basic", "Basic").empty());
    CHECK(SurveyPointStyleNameProblem(styles, "BASIC", "Basic").empty());
    CHECK_FALSE(SurveyPointStyleNameProblem(styles, "standard", "Basic").empty());
  }
  SECTION("the Standard style keeps its name, though its case may change") {
    CHECK(SurveyPointStyleNameProblem(styles, "Standard", "Standard").empty());
    CHECK(SurveyPointStyleNameProblem(styles, "STANDARD", "Standard").empty());
    CHECK_FALSE(SurveyPointStyleNameProblem(styles, "Topo", "Standard").empty());
    CHECK_FALSE(SurveyPointStyleNameProblem(styles, "Topo", "standard").empty());
    CHECK(SurveyPointStyleIsStandard("STANDARD"));
    CHECK_FALSE(SurveyPointStyleIsStandard("Standard 2"));
  }
}

TEST_CASE("A style without marker geometry opens on the default X marker it draws", "[survey][point-style]") {
  SurveyPointStyleDefinition plain = Named("Standard");
  plain.markerVisible = false;
  plain.labelVisible = true;
  plain.color = "ACI:3";
  plain.customMarker = 2;  // ignored: plain styles draw the default X
  const SurveyPointStyleDefinition edit = SurveyPointStyleForEditing(plain, 0.08f);
  CHECK(edit.crossSpanPlottedInches == Catch::Approx(0.08f));
  CHECK(edit.markerType == 1u);
  CHECK(edit.customMarker == 3u);
  CHECK(edit.markerSizeType == static_cast<unsigned>(SurveyPointMarkerSizeOption::DrawingScale));
  for (const auto view : {SurveyPointStyleView::Plan, SurveyPointStyleView::Model, SurveyPointStyleView::Section}) {
    CHECK_FALSE(edit.displayComponents[SurveyPointStyleMarkerComponent(view)].visible);
    CHECK(edit.displayComponents[SurveyPointStyleMarkerComponent(view)].color == "ACI:3");
    CHECK(edit.displayComponents[SurveyPointStyleLabelComponent(view)].visible);
  }
}

TEST_CASE("A style with marker geometry opens unchanged", "[survey][point-style]") {
  SurveyPointStyleDefinition civil = Named("Basic");
  civil.hasExplicitMarkerGeometry = true;
  civil.customMarker = 2;
  civil.markerOverlay = 1;
  civil.crossSpanPlottedInches = 0.25f;
  civil.displayComponents[2].visible = false;
  const SurveyPointStyleDefinition edit = SurveyPointStyleForEditing(civil, 0.08f);
  CHECK(edit.customMarker == 2u);
  CHECK(edit.markerOverlay == 1u);
  CHECK(edit.crossSpanPlottedInches == Catch::Approx(0.25f));
  CHECK_FALSE(edit.displayComponents[2].visible);

  SECTION("a zero size opens on the default size") {
    civil.crossSpanPlottedInches = 0.f;
    CHECK(SurveyPointStyleForEditing(civil, 0.08f).crossSpanPlottedInches == Catch::Approx(0.08f));
    CHECK(SurveyPointStyleForEditing(civil, 0.f).crossSpanPlottedInches == Catch::Approx(0.1f));
  }
  SECTION("an unknown size option opens as drawing scale") {
    civil.markerSizeType = 7;
    CHECK(SurveyPointStyleForEditing(civil, 0.08f).markerSizeType ==
          static_cast<unsigned>(SurveyPointMarkerSizeOption::DrawingScale));
  }
  SECTION("a screen-relative or absolute style without a size opens on the default size") {
    civil.markerSize = 0.0;
    civil.markerSizeType = static_cast<unsigned>(SurveyPointMarkerSizeOption::RelativeToScreen);
    CHECK(SurveyPointStyleForEditing(civil, 0.08f).markerSize == Catch::Approx(5.0));
    civil.markerSizeType = static_cast<unsigned>(SurveyPointMarkerSizeOption::AbsoluteUnits);
    CHECK(SurveyPointStyleForEditing(civil, 0.08f).markerSize == Catch::Approx(1.0));
    civil.markerSizeType = static_cast<unsigned>(SurveyPointMarkerSizeOption::DrawingScale);
    CHECK(SurveyPointStyleForEditing(civil, 0.08f).markerSize == 0.0);
  }
}

TEST_CASE("Finalizing an edited style makes the plan view draw it", "[survey][point-style]") {
  SurveyPointStyleDefinition style = Named("Control");
  style.displayComponents[0].visible = false;
  style.displayComponents[0].color = "ACI:1";
  style.displayComponents[1].visible = false;
  FinalizeEditedSurveyPointStyle(style);
  CHECK(style.hasExplicitMarkerGeometry);
  CHECK_FALSE(style.markerVisible);
  CHECK_FALSE(style.labelVisible);
  CHECK(style.color == "ACI:1");
}

TEST_CASE("Finalizing clamps out-of-range marker values", "[survey][point-style]") {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  SurveyPointStyleDefinition style = Named("Odd");
  style.markerType = 9;
  style.customMarker = 9;
  style.markerOverlay = 9;
  style.markerSizeType = 9;
  style.markerOrientation = 9;
  style.markerDisplay3dType = 9;
  style.crossSpanPlottedInches = -1.f;
  style.markerSize = -4.0;
  style.markerRotationRad = nan;
  style.markerFixedScale = {0.0, nan, 2.0};
  style.markerScaleFactor = 0.0;
  style.markerElevation = nan;
  style.displayComponents[3].linetypeScale = -2.0;
  style.displayComponents[3].color.clear();
  FinalizeEditedSurveyPointStyle(style);
  CHECK(style.markerType == 1u);  // block without a block name falls back to the custom marker
  CHECK(style.customMarker == 4u);
  CHECK(style.markerOverlay == 3u);
  CHECK(style.markerSizeType == 3u);
  CHECK(style.markerOrientation == 2u);
  CHECK(style.markerDisplay3dType == 2u);
  CHECK(style.crossSpanPlottedInches == Catch::Approx(0.1f));
  CHECK(style.markerSize == 0.0);
  CHECK(style.markerRotationRad == 0.0);
  CHECK(style.markerFixedScale[0] == 1.0);
  CHECK(style.markerFixedScale[1] == 1.0);
  CHECK(style.markerFixedScale[2] == 2.0);
  CHECK(style.markerScaleFactor == 1.0);
  CHECK(style.markerElevation == 0.0);
  CHECK(style.displayComponents[3].linetypeScale == 1.0);
  CHECK(style.displayComponents[3].color == "ByLayer");

  SECTION("a block marker keeps its block") {
    SurveyPointStyleDefinition block = Named("Block");
    block.markerType = 2;
    block.markerBlockName = "_Dot";
    FinalizeEditedSurveyPointStyle(block);
    CHECK(block.markerType == 2u);
  }
}

TEST_CASE("Renaming a style moves its points and point groups with it", "[survey][point-style]") {
  std::vector<SurveyPoint> points = {PointWithStyle(1, "Basic"), PointWithStyle(2, "basic"),
                                     PointWithStyle(3, "Standard")};
  std::vector<PointGroup> groups(2);
  groups[0].pointStyleName = "BASIC";
  groups[1].pointStyleName = "Standard";
  CHECK(ReassignSurveyPointStyle(points, groups, "Basic", "Control") == 2);
  CHECK(points[0].styleName == "Control");
  CHECK(points[1].styleName == "Control");
  CHECK(points[2].styleName == "Standard");
  CHECK(groups[0].pointStyleName == "Control");
  CHECK(groups[1].pointStyleName == "Standard");
  CHECK(ReassignSurveyPointStyle(points, groups, "", "Control") == 0);
  CHECK(ReassignSurveyPointStyle(points, groups, "Control", "Control") == 0);
}

TEST_CASE("Deleting a style picks Standard, then any other style, then none", "[survey][point-style]") {
  CHECK(SurveyPointStyleDeleteFallback({Named("Basic"), Named("Standard")}, "Basic") == "Standard");
  CHECK(SurveyPointStyleDeleteFallback({Named("Standard"), Named("Basic")}, "standard") == "Basic");
  CHECK(SurveyPointStyleDeleteFallback({Named("Basic")}, "Basic") == "<none>");
}

TEST_CASE("Identical styles compare equal; any saved field difference does not", "[survey][point-style]") {
  SurveyPointStyleDefinition a = Named("Topo");
  a.hasExplicitMarkerGeometry = true;
  a.markerBlockName = "Hydrant";
  SurveyPointStyleDefinition b = a;
  CHECK(SurveyPointStylesIdentical(a, b));
  b.name = "TOPO";
  CHECK_FALSE(SurveyPointStylesIdentical(a, b));
  b = a;
  b.markerFixedScale[2] = 2.0;
  CHECK_FALSE(SurveyPointStylesIdentical(a, b));
  b = a;
  b.displayComponents[5].lineweight = 30;
  CHECK_FALSE(SurveyPointStylesIdentical(a, b));
  b = a;
  b.description = "changed";
  CHECK_FALSE(SurveyPointStylesIdentical(a, b));
}
