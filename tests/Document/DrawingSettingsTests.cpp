// REQ-357 (GitHub issue #582 increment 1): the Drawing Settings window's command-layer half — the
// DRAWINGSETTINGS command, the one-undo-step apply, units as a relabel, the drawing's foot
// definition in INSERT's unit factor, the plot-scale list shared with the status bar, trailer
// persistence, per-tab isolation and the DXF header variables.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "CadBlocks.hpp"
#include "CadCommands.hpp"
#include "DxfIo.hpp"
#include "GsIo.hpp"
#include "GoSurvey/Document/PlotScales.hpp"

namespace {

void Submit(AppCommandState& st, const std::string& text, std::vector<std::string>& log) {
  char buf[256];
  std::snprintf(buf, sizeof(buf), "%s", text.c_str());
  ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
}

void OneLine(AppCommandState& st) {
  st.drawing.userLinesFlat = {1.25, 2.5, 0.0, 10.75, 20.5, 3.0};
  st.drawing.userLineAttrs = {EntityAttributes{}};
}

std::string ReadFile(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

/// The value line after a DXF header variable, or empty when the variable is absent.
std::string DxfHeaderValue(const std::string& dxf, const std::string& var) {
  const size_t at = dxf.find("\r\n" + var + "\r\n");
  if (at == std::string::npos)
    return {};
  size_t p = at + var.size() + 4;          // past "\r\n$VAR\r\n"
  p = dxf.find("\r\n", p);                 // past the group code line
  if (p == std::string::npos)
    return {};
  const size_t e = dxf.find("\r\n", p + 2);
  return dxf.substr(p + 2, e - (p + 2));
}

}  // namespace

TEST_CASE("DRAWINGSETTINGS and EDITDRAWINGSETTINGS open the window (REQ-357)", "[req357]") {
  std::vector<std::string> log;
  AppCommandState st;
  Submit(st, "DRAWINGSETTINGS", log);
  CHECK(st.showDrawingSettingsWindow);

  AppCommandState alias;
  Submit(alias, "editdrawingsettings", log);
  CHECK(alias.showDrawingSettingsWindow);
}

TEST_CASE("Applying Drawing Settings is one undo step and moves no geometry (REQ-357)", "[req357]") {
  std::vector<std::string> log;
  AppCommandState st;
  OneLine(st);
  const std::vector<double> before = st.drawing.userLinesFlat;
  const size_t undo0 = CadActiveUndoStackSize(st);

  // Nothing changed: no undo frame.
  REQUIRE(ApplyDrawingSettings(st, st.drawing.drawingInsUnits, st.drawing.modelUnitsPerPlottedInch, st.drawing.drawingSettings, log));
  CHECK(CadActiveUndoStackSize(st) == undo0);

  DrawingSettings s;
  s.angularUnits = DrawingSettings::AngularUnits::Grads;
  s.footDefinition = DrawingSettings::FootDefinition::International;
  s.scaleInsertedObjects = false;
  s.setDrawingVariables = false;
  REQUIRE(ApplyDrawingSettings(st, 6, 20.f, s, log));
  CHECK(CadActiveUndoStackSize(st) == undo0 + 1);
  CHECK(st.drawing.drawingInsUnits == 6);
  CHECK(st.drawing.modelUnitsPerPlottedInch == 20.f);
  CHECK(st.drawing.drawingSettings == s);
  CHECK(st.drawing.userLinesFlat == before);  // a relabel: every coordinate identical

  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.drawingInsUnits == 2);
  CHECK(st.drawing.modelUnitsPerPlottedInch == 50.f);
  CHECK(st.drawing.drawingSettings == DrawingSettings{});
  CHECK(st.drawing.userLinesFlat == before);

  REQUIRE(DoRedo(st, log));
  CHECK(st.drawing.drawingInsUnits == 6);
  CHECK(st.drawing.drawingSettings == s);
}

TEST_CASE("A scale that is not a positive number is refused (REQ-357)", "[req357]") {
  std::vector<std::string> log;
  AppCommandState st;
  const size_t undo0 = CadActiveUndoStackSize(st);
  CHECK_FALSE(ApplyDrawingSettings(st, 6, 0.f, st.drawing.drawingSettings, log));
  CHECK_FALSE(ApplyDrawingSettings(st, 6, -10.f, st.drawing.drawingSettings, log));
  CHECK_FALSE(ApplyDrawingSettings(st, 6, std::numeric_limits<float>::quiet_NaN(), st.drawing.drawingSettings, log));
  CHECK(st.drawing.drawingInsUnits == 2);  // nothing was changed
  CHECK(st.drawing.modelUnitsPerPlottedInch == 50.f);
  CHECK(CadActiveUndoStackSize(st) == undo0);
}

TEST_CASE("INSERT's unit factor uses the drawing's foot definition and can be switched off (REQ-357)",
          "[req357]") {
  AppCommandState st;
  st.drawing.drawingInsUnits = 2;  // feet
  CadBlockDefinition def;
  def.units = "meters";

  st.drawing.drawingSettings.footDefinition = DrawingSettings::FootDefinition::UsSurvey;
  CHECK(CadBlockInsertUnitsScale(st, def) == Catch::Approx(39.37 / 12.0).epsilon(1e-7));  // 3.2808333…
  st.drawing.drawingSettings.footDefinition = DrawingSettings::FootDefinition::International;
  CHECK(CadBlockInsertUnitsScale(st, def) == Catch::Approx(1.0 / 0.3048).epsilon(1e-7));  // 3.2808399…
  st.drawing.drawingSettings.scaleInsertedObjects = false;
  CHECK(CadBlockInsertUnitsScale(st, def) == 1.f);

  // Millimetres follow the same foot: a 1000 mm block is exactly 1 m.
  st.drawing.drawingSettings.scaleInsertedObjects = true;
  st.drawing.drawingSettings.footDefinition = DrawingSettings::FootDefinition::UsSurvey;
  def.units = "millimeters";
  CHECK(CadBlockInsertUnitsScale(st, def) == Catch::Approx(39.37 / 12.0 / 1000.0).epsilon(1e-7));
}

TEST_CASE("The plot-scale list is chosen by the drawing unit and shared with the status bar (REQ-357)",
          "[req357]") {
  const std::vector<PlotScaleChoice> feet = PlotScaleChoicesFor(2);
  REQUIRE(feet.size() == 16);
  CHECK(feet.front().label == "1\" = 1'");
  CHECK(feet.back().label == "1\" = 500'");
  CHECK(PlotScaleLabel(2, 50.f) == "1\" = 50'");
  CHECK(PlotScaleLabel(1, 600.f) == "1\" = 50'");  // an Inches drawing: 50 ft = 600 in
  CHECK(PlotScaleLabel(6, 12.7f) == "1:500");      // 0.0254 m × 500
  CHECK(PlotScaleLabel(4, 12700.f) == "1:500");    // 25.4 mm × 500
  CHECK(PlotScaleLabel(2, 37.f) == "1\" = 37' (custom)");
  CHECK(PlotScaleChoiceIndex(PlotScaleChoicesFor(6), 50.f) == -1);
}

TEST_CASE("PLOTSCALE and INSUNITS changes are undoable, and undo restores the scale (REQ-357)", "[req357]") {
  std::vector<std::string> log;
  AppCommandState st;
  Submit(st, "PLOTSCALE 20", log);
  CHECK(st.drawing.modelUnitsPerPlottedInch == 20.f);
  Submit(st, "INSUNITS meters", log);
  CHECK(st.drawing.drawingInsUnits == 6);
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.drawingInsUnits == 2);
  CHECK(st.drawing.modelUnitsPerPlottedInch == 20.f);
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.modelUnitsPerPlottedInch == 50.f);
}

TEST_CASE("Drawing Settings survive the drawing's save and reopen; old drawings get the defaults (REQ-357)",
          "[req357]") {
  std::vector<std::string> log;
  AppCommandState st;
  st.drawing.drawingInsUnits = 4;
  st.drawing.modelUnitsPerPlottedInch = 12700.f;
  st.drawing.drawingSettings.angularUnits = DrawingSettings::AngularUnits::Radians;
  st.drawing.drawingSettings.footDefinition = DrawingSettings::FootDefinition::International;
  st.drawing.drawingSettings.scaleInsertedObjects = false;
  st.drawing.drawingSettings.setDrawingVariables = false;

  const std::string json = SerializeGoSurveyJson(st);
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, json, log));
  CHECK(back.drawing.drawingInsUnits == 4);
  CHECK(back.drawing.modelUnitsPerPlottedInch == 12700.f);
  CHECK(back.drawing.drawingSettings == st.drawing.drawingSettings);

  std::string legacy = json;
  const size_t at = legacy.find("\"drawingSettings\"");
  REQUIRE(at != std::string::npos);
  legacy.replace(at, std::string("\"drawingSettings\"").size(), "\"unusedSettings\"");
  AppCommandState old;
  old.drawing.drawingSettings.scaleInsertedObjects = false;  // must be reset, not kept from before the load
  REQUIRE(LoadGoSurveyFromJsonUtf8(old, legacy, log));
  CHECK(old.drawing.drawingSettings == DrawingSettings{});
}

TEST_CASE("Each drawing tab keeps its own units, scale and Drawing Settings (REQ-357)", "[req357]") {
  AppCommandState st;
  st.documents.resize(3);
  st.drawing.drawingInsUnits = 6;
  st.drawing.modelUnitsPerPlottedInch = 12.7f;
  st.drawing.drawingSettings.angularUnits = DrawingSettings::AngularUnits::Grads;
  SaveDocumentToSnapshot(st, 1);

  RestoreDocumentFromSnapshot(st, 2);  // a drawing that never changed them
  CHECK(st.drawing.drawingInsUnits == 2);
  CHECK(st.drawing.modelUnitsPerPlottedInch == 50.f);
  CHECK(st.drawing.drawingSettings == DrawingSettings{});

  RestoreDocumentFromSnapshot(st, 1);
  CHECK(st.drawing.drawingInsUnits == 6);
  CHECK(st.drawing.modelUnitsPerPlottedInch == 12.7f);
  CHECK(st.drawing.drawingSettings.angularUnits == DrawingSettings::AngularUnits::Grads);
}

TEST_CASE("DXF export writes LUNITS and AUNITS only with Set drawing variables on (REQ-357)", "[req357]") {
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gosurvey-req357-dxf";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::filesystem::path p = dir / "units.dxf";
  std::vector<std::string> log;

  AppCommandState st;
  OneLine(st);
  st.drawing.drawingInsUnits = 4;
  st.drawing.drawingSettings.angularUnits = DrawingSettings::AngularUnits::Radians;
  REQUIRE(ExportDxfFile(st, p.string().c_str(), log));
  std::string dxf = ReadFile(p);
  CHECK(DxfHeaderValue(dxf, "$INSUNITS") == "4");
  CHECK(DxfHeaderValue(dxf, "$LUNITS") == "2");
  CHECK(DxfHeaderValue(dxf, "$AUNITS") == "3");

  AppCommandState in;  // a millimetre drawing's unit comes back on import
  REQUIRE(ImportDxfFile(in, p.string().c_str(), log));
  CHECK(in.drawing.drawingInsUnits == 4);

  st.drawing.drawingSettings.setDrawingVariables = false;
  REQUIRE(ExportDxfFile(st, p.string().c_str(), log));
  dxf = ReadFile(p);
  CHECK(DxfHeaderValue(dxf, "$INSUNITS") == "4");
  CHECK(DxfHeaderValue(dxf, "$AUNITS").empty());
  CHECK(DxfHeaderValue(dxf, "$LUNITS").empty());
  std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Drawing payload round-trips named dimension and table style collections", "[issue804][styles]") {
  AppCommandState original;
  DimensionStyle dim = DimensionStyles::Default();
  dim.name = "Project Survey";
  dim.textSizeInches = 0.18f;
  dim.unitPrecision = 4;
  dim.props = {{"suppressExt1", "1"}, {"altMultiplier", "25.4"}, {"tolUpper", "0.125"}};
  original.drawing.dimensionStyles.push_back(dim);
  original.drawing.activeDimensionStyle = dim;
  CadTableStyle table;
  table.name = "Field Notes";
  table.point = true;
  table.headerRow = false;
  table.pointColumns = {CadPointTableColumn::Name, CadPointTableColumn::Description};
  table.gridLineColor = "1";
  table.borderColor = "5";
  table.dataTextColor = "150";
  table.props = {{"Data.horizontalMargin", "0.2"}, {"Title.fillColor", "Yellow"}};
  original.drawing.tableStyles.push_back(table);
  MultileaderStyle mleader = MultileaderStyles::Default();
  mleader.name = "Site Callout";
  mleader.textSizeInches = 0.16f;
  mleader.props = {{"leaderType", "Spline"}, {"defaultText", "Survey note"}};
  original.drawing.multileaderStyles.push_back(mleader);
  original.drawing.activeMultileaderStyle = mleader;
  TextStyle textStyle;
  textStyle.name = "Wide Survey";
  textStyle.fontFamily = "romans.shx";
  textStyle.heightInches = 0.18f;
  textStyle.widthFactor = 0.82f;
  textStyle.obliqueDeg = 7.f;
  textStyle.props = {{"backwards", "1"}, {"bigFont", "bigfont.shx"}};
  original.drawing.textStyles.push_back(textStyle);
  SurveyPointStyleDefinition pointStyle;
  pointStyle.name = "Construction Point";
  pointStyle.crossSpanPlottedInches = 0.22f;
  pointStyle.color = "ACI:3";
  pointStyle.markerVisible = false;
  pointStyle.labelVisible = false;
  pointStyle.description = "Stake-out marker";
  pointStyle.createdBy = "GoSurvey";
  pointStyle.lastModifiedBy = "crew";
  pointStyle.hasExplicitMarkerGeometry = true;
  pointStyle.customMarker = 2;
  pointStyle.markerOverlay = 3;
  pointStyle.markerOrientation = 2;
  pointStyle.markerDisplay3dType = 2;
  pointStyle.markerScaleFactor = 4.5;
  pointStyle.displayComponents[2].layer = "V-NODE";
  pointStyle.displayComponents[2].lineweight = 35;
  original.drawing.surveyPointStyles.push_back(pointStyle);
  SurveyPointLabelStyleDefinition labelStyle;
  labelStyle.name = "Coordinates";
  labelStyle.templates.northEast = "N={north}\nE={east}";
  labelStyle.fontFamily = "ROMANS";
  labelStyle.visible = false;
  labelStyle.civilTextContents = {"<[16797697]>", "<[67129348(2449)]>"};
  original.drawing.surveyPointLabelStyles.push_back(labelStyle);
  SurveyPoint point;
  point.id = 42;
  point.styleName = pointStyle.name;
  point.labelStyleName = labelStyle.name;
  original.drawing.surveyPoints.push_back(point);

  const std::string payload = SerializeGoSurveyJson(original);
  AppCommandState loaded;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, payload, log));
  const DimensionStyle* loadedDim = DimensionStyles::Find(loaded.drawing.dimensionStyles, "Project Survey");
  REQUIRE(loadedDim != nullptr);
  CHECK(loadedDim->unitPrecision == 4);
  CHECK(loadedDim->props == dim.props);
  CHECK(loaded.drawing.activeDimensionStyle.props == dim.props);
  CHECK(loadedDim->textSizeInches == Catch::Approx(0.18f));
  CHECK(loaded.drawing.activeDimensionStyle.name == "Project Survey");
  const CadTableStyle* loadedTable = CadTableFindStyle(loaded.drawing.tableStyles, "Field Notes");
  REQUIRE(loadedTable != nullptr);
  CHECK_FALSE(loadedTable->headerRow);
  CHECK(loadedTable->pointColumns == table.pointColumns);
  CHECK(loadedTable->gridLineColor == "1");
  CHECK(loadedTable->borderColor == "5");
  CHECK(loadedTable->dataTextColor == "150");
  CHECK(loadedTable->props == table.props);
  CHECK(MultileaderStyles::Find(loaded.drawing.multileaderStyles, "Site Callout") != nullptr);
  CHECK(loaded.drawing.activeMultileaderStyle.name == "Site Callout");
  CHECK(loaded.drawing.activeMultileaderStyle.props == mleader.props);
  const TextStyle* loadedTextStyle = TextStyles::Find(loaded.drawing.textStyles, "Wide Survey");
  REQUIRE(loadedTextStyle != nullptr);
  CHECK(loadedTextStyle->widthFactor == Catch::Approx(0.82f));
  CHECK(loadedTextStyle->obliqueDeg == Catch::Approx(7.f));
  CHECK(loadedTextStyle->props == textStyle.props);
  REQUIRE(loaded.drawing.surveyPointStyles.size() == 2);
  CHECK(loaded.drawing.surveyPointStyles.back().name == "Construction Point");
  CHECK(loaded.drawing.surveyPointStyles.back().crossSpanPlottedInches == Catch::Approx(0.22f));
  CHECK_FALSE(loaded.drawing.surveyPointStyles.back().markerVisible);
  CHECK_FALSE(loaded.drawing.surveyPointStyles.back().labelVisible);
  CHECK(loaded.drawing.surveyPointStyles.back().description == "Stake-out marker");
  CHECK(loaded.drawing.surveyPointStyles.back().createdBy == "GoSurvey");
  CHECK(loaded.drawing.surveyPointStyles.back().lastModifiedBy == "crew");
  CHECK(loaded.drawing.surveyPointStyles.back().hasExplicitMarkerGeometry);
  CHECK(loaded.drawing.surveyPointStyles.back().customMarker == 2u);
  CHECK(loaded.drawing.surveyPointStyles.back().markerOverlay == 3u);
  CHECK(loaded.drawing.surveyPointStyles.back().markerOrientation == 2u);
  CHECK(loaded.drawing.surveyPointStyles.back().markerDisplay3dType == 2u);
  CHECK(loaded.drawing.surveyPointStyles.back().markerScaleFactor == Catch::Approx(4.5));
  CHECK(loaded.drawing.surveyPointStyles.back().displayComponents[2].layer == "V-NODE");
  CHECK(loaded.drawing.surveyPointStyles.back().displayComponents[2].lineweight == 35);
  CHECK(loaded.drawing.surveyPointStyles.front().description.empty());
  REQUIRE(loaded.drawing.surveyPointLabelStyles.size() == 2);
  CHECK(loaded.drawing.surveyPointLabelStyles.back().templates.northEast == "N={north}\nE={east}");
  CHECK_FALSE(loaded.drawing.surveyPointLabelStyles.back().visible);
  CHECK(loaded.drawing.surveyPointLabelStyles.back().civilTextContents == labelStyle.civilTextContents);
  REQUIRE(loaded.drawing.surveyPoints.size() == 1);
  CHECK(loaded.drawing.surveyPoints.front().styleName == "Construction Point");
  CHECK(loaded.drawing.surveyPoints.front().labelStyleName == "Coordinates");
  CHECK_FALSE(SurveyPointMarkerVisible(loaded.drawing.surveyPoints.front(), loaded.drawing.surveyPointStyles));
  CHECK_FALSE(SurveyPointLabelVisible(loaded.drawing.surveyPoints.front(), loaded.drawing.surveyPointStyles));
}

TEST_CASE("Active styles are merged into their named collections on save", "[issue804][styles]") {
  AppCommandState original;
  original.drawing.activeDimensionStyle.name = "Legacy Dimension";
  original.drawing.activeDimensionStyle.textSizeInches = 0.19f;
  original.drawing.activeMultileaderStyle.name = "Legacy Leader";
  original.drawing.activeMultileaderStyle.textSizeInches = 0.21f;

  AppCommandState loaded;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, SerializeGoSurveyJson(original), log));

  const DimensionStyle* dimension = DimensionStyles::Find(loaded.drawing.dimensionStyles, "Legacy Dimension");
  REQUIRE(dimension != nullptr);
  CHECK(dimension->textSizeInches == Catch::Approx(0.19f));
  CHECK(loaded.drawing.activeDimensionStyle.name == "Legacy Dimension");
  const MultileaderStyle* leader = MultileaderStyles::Find(loaded.drawing.multileaderStyles, "Legacy Leader");
  REQUIRE(leader != nullptr);
  CHECK(leader->textSizeInches == Catch::Approx(0.21f));
  CHECK(loaded.drawing.activeMultileaderStyle.name == "Legacy Leader");
}
