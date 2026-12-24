// Objects drawn on a sheet survive a save and reopen, and can be picked and edited there.

#include "GoSurvey/Document/MtextRichFormat.hpp"
#include <catch2/catch_test_macros.hpp>

#include "CadCommands.hpp"
#include "CadField.hpp"
#include "CadPropertyEdit.hpp"
#include "DxfIo.hpp"
#include "GsIo.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace {

/// A sheet with a multileader (two branches), a table and a text, each on its own layer.
AppCommandState SheetState() {
  AppCommandState st;
  PaperLayout sheet;
  CadMultileader leader;
  leader.pathXyz = {5.0, 9.0, 0.0, 6.123456789012, 9.5, 0.0};
  leader.extraLeaderPaths = {{4.0, 8.0, 0.0, 6.0, 9.5, 0.0}};
  leader.styleName = "Notes";
  leader.showArrow = false;
  leader.labelWidthWorld = 2.0;
  leader.labelHeightWorld = 0.1;
  leader.label.kind = CadAnnotation::Kind::Mtext;
  leader.label.text = "SAMPLE NOTE\n45%%D30'00\"";
  leader.label.insX = leader.label.boxMinX = 6.2;
  leader.label.insY = leader.label.boxMaxY = 9.6;
  leader.label.boxMaxX = 8.2;
  leader.label.boxMinY = 9.3;
  leader.label.plottedHeightInches = 0.1;
  sheet.paperMultileaders = {leader};
  sheet.paperMultileaderAttrs.resize(1);
  sheet.paperMultileaderAttrs[0].layer = "Leaders";
  CadTable table;
  table.cols = 2;
  table.insX = 13.0;
  table.insY = 2.5;
  table.width = 3.0;
  table.height = 1.0;
  table.cells = {"DRAWING", "TITLE", "S01", "PLAN"};
  sheet.paperTables = {table};
  sheet.paperTableAttrs.resize(1);
  sheet.paperTableAttrs[0].layer = "Tables";
  CadAnnotation text;
  text.kind = CadAnnotation::Kind::Text;
  text.insX = 1.0;
  text.insY = 1.0;
  text.plottedHeightInches = 0.1;
  text.text = "SHEET";
  sheet.paperTexts = {text};
  sheet.paperTextAttrs.resize(1);
  sheet.paperTextAttrs[0].layer = "Text";
  for (const char* name : {"0", "Leaders", "Tables", "Text"}) {
    CadLayerRow row;
    row.name = name;
    st.drawing.drawingLayerTable.push_back(row);
  }
  st.drawing.paperLayouts = {sheet};
  st.activeSpaceIndex = 0;
  return st;
}

}  // namespace

TEST_CASE("Sheet multileaders and tables survive a save and reopen", "[sheet][io]") {
  const AppCommandState st = SheetState();
  AppCommandState back;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(st), log));
  REQUIRE(back.drawing.paperLayouts.size() == 1);
  const PaperLayout& sheet = back.drawing.paperLayouts[0];

  REQUIRE(sheet.paperMultileaders.size() == 1);
  const CadMultileader& was = st.drawing.paperLayouts[0].paperMultileaders[0];
  const CadMultileader& leader = sheet.paperMultileaders[0];
  CHECK(leader.pathXyz == was.pathXyz);
  CHECK(leader.extraLeaderPaths == was.extraLeaderPaths);
  CHECK(leader.styleName == "Notes");
  CHECK_FALSE(leader.showArrow);
  CHECK(leader.labelWidthWorld == was.labelWidthWorld);
  CHECK(leader.labelHeightWorld == was.labelHeightWorld);
  CHECK(leader.label.text == was.label.text);
  CHECK(leader.label.boxMaxX == was.label.boxMaxX);
  REQUIRE(sheet.paperMultileaderAttrs.size() == 1);
  CHECK(sheet.paperMultileaderAttrs[0].layer == "Leaders");

  REQUIRE(sheet.paperTables.size() == 1);
  CHECK(sheet.paperTables[0].cells == st.drawing.paperLayouts[0].paperTables[0].cells);
  CHECK(sheet.paperTables[0].insX == 13.0);
  REQUIRE(sheet.paperTableAttrs.size() == 1);
  CHECK(sheet.paperTableAttrs[0].layer == "Tables");
}

TEST_CASE("A click on a sheet selects its objects and their properties can be edited", "[sheet][select]") {
  AppCommandState st = SheetState();
  using T = PaperEntityRef::Type;

  REQUIRE(ClickPaperEntity(st, 5.0, 9.0, 0.05, false));  // the leader's tip
  REQUIRE(st.selectedPaperEntities.size() == 1);
  CHECK(st.selectedPaperEntities[0].type == T::Leader);
  REQUIRE(ClickPaperEntity(st, 1.05, 0.95, 0.05, true));  // the text joins it
  REQUIRE(st.selectedPaperEntities.size() == 2);
  CHECK(CadSelectionLayer(st) == kCadSelectionLayerVaries);

  CHECK(CadApplyLayerToSelection(st, "0") == 2);  // one undo step for both
  CHECK(st.drawing.paperLayouts[0].paperMultileaderAttrs[0].layer == "0");
  CHECK(st.drawing.paperLayouts[0].paperTextAttrs[0].layer == "0");
  CHECK(CadSelectionLayer(st) == "0");
  CHECK(propedit::ReadGeneralAttrs(st).count == 2);

  const PaperEntityRef leader{T::Leader, 0}, text{T::Text, 0};
  CHECK(propedit::SetSheetTextContent(st, leader, "NEW").result == propedit::Result::Applied);
  CHECK(st.drawing.paperLayouts[0].paperMultileaders[0].label.text == "NEW");
  st.drawing.worldDocumentOriginX = 1000.0;  // sheet text is in paper inches: the origin plays no part
  CHECK(propedit::SetSheetTextNumber(st, text, propedit::TextField::InsertionX, 2.5).result ==
        propedit::Result::Applied);
  CHECK(st.drawing.paperLayouts[0].paperTexts[0].insX == 2.5);
  CHECK(propedit::SetSheetTextContent(st, {T::Text, 9}, "X").result == propedit::Result::Rejected);

  CHECK_FALSE(ClickPaperEntity(st, 10.0, 5.0, 0.05, true));  // additive click on empty sheet keeps it
  CHECK(st.selectedPaperEntities.size() == 2);
  CHECK_FALSE(ClickPaperEntity(st, 10.0, 5.0, 0.05, false));
  CHECK(st.selectedPaperEntities.empty());
}

TEST_CASE("An object on a hidden layer of a sheet cannot be selected", "[sheet][select]") {
  AppCommandState st = SheetState();
  for (CadLayerRow& row : st.drawing.drawingLayerTable)
    if (row.name == "Leaders")
      row.frozen = true;
  CHECK_FALSE(ClickPaperEntity(st, 5.0, 9.0, 0.05, false));
  CHECK(st.selectedPaperEntities.empty());
}

TEST_CASE("Feet-and-inch styles from before the scale change keep reading the same", "[dimstyle][io]") {
  AppCommandState st;
  DimensionStyle style = DimensionStyles::Default();
  style.unitFormat = DimUnitFormat::Architectural;
  st.drawing.dimensionStyles = {style};
  st.drawing.activeDimensionStyle = style;
  std::vector<std::string> log;
  AppCommandState back;
  const std::string saved = SerializeGoSurveyJson(st);
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, saved, log));
  CHECK(back.drawing.activeDimensionStyle.unitScale == 1.0);  // saved by this version: left alone

  std::string older = saved;
  const std::string key = "dimensionFeetInchesFrom";
  REQUIRE(older.find(key) != std::string::npos);
  older.replace(older.find(key), key.size(), "unused");
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, older, log));
  CHECK(back.drawing.activeDimensionStyle.unitScale == 12.0);
  REQUIRE(back.drawing.dimensionStyles.size() == 1);
  CHECK(back.drawing.dimensionStyles[0].unitScale == 12.0);

  // Whatever its scale, round-off, alternate units or drawing unit, an older style's dimension reads as it did.
  struct Old {
    DimUnitFormat format;
    double scale;
    std::map<std::string, std::string> props;
    const char* reads;  // for a length of 10
  };
  const Old cases[] = {
      {DimUnitFormat::Engineering, 2.0, {}, "20'"},
      {DimUnitFormat::Engineering, 1.0, {{"roundOff", "4"}}, "12'"},
      {DimUnitFormat::Architectural, 1.0, {{"altEnabled", "1"}, {"altMultiplier", "0.3048"}}, "10' [3.05]"},
      {DimUnitFormat::Decimal, 1.0, {{"altEnabled", "1"}, {"altFormat", "Engineering"}, {"altMultiplier", "0.5"}}, "10.00 [5']"},
      {DimUnitFormat::Decimal, 1.0, {{"altFormat", "Engineering"}}, "10.00"},
  };
  for (const Old& old : cases) {
    CAPTURE(old.reads);
    AppCommandState from;
    from.drawing.drawingInsUnits = 1;
    DimensionStyle s = DimensionStyles::Default();
    s.name = "Old";
    s.unitFormat = old.format;
    s.unitScale = old.scale;
    s.props = old.props;
    from.drawing.dimensionStyles = {s};  // the active style is the default one
    std::string text = SerializeGoSurveyJson(from);
    REQUIRE(text.find(key) != std::string::npos);
    text.replace(text.find(key), key.size(), "unused");
    REQUIRE(LoadGoSurveyFromJsonUtf8(back, text, log));
    const DimensionStyle* read = DimensionStyles::Find(back.drawing.dimensionStyles, "Old");
    REQUIRE(read != nullptr);
    CHECK(DimensionStyles::FormatLinearDim(10.0, *read) == old.reads);
  }
}

TEST_CASE("Alternate units stack their fraction, whatever the primary format", "[dimstyle]") {
  AppCommandState st;
  DimensionStyle& style = st.drawing.activeDimensionStyle;
  style.name = "Both";
  style.props["altEnabled"] = "1";
  style.props["altFormat"] = "Architectural";
  style.props["altMultiplier"] = "12";
  st.drawing.dimensionStyles = {style};
  CadAnnotation dim;
  dim.kind = CadAnnotation::Kind::DimLinear;
  dim.dimensionStyleName = style.name;
  dim.dimExt2X = 0.5 + 0.25 / 12.0;
  dim.dimSignedOffset = 1.0;
  CHECK(CadAnnotationResolvedText(st, dim) == "0.52 [6[[stack]]1/4[[/stack]]\"]");
}

TEST_CASE("A feet-and-inch dimension stacks its fraction, and plain text keeps the fraction apart", "[dimstyle]") {
  AppCommandState st;
  DimensionStyle& style = st.drawing.activeDimensionStyle;
  style.name = "Feet and inches";
  style.unitFormat = DimUnitFormat::Architectural;
  style.unitPrecision = 2;
  style.unitScale = 1.0;
  st.drawing.dimensionStyles = {style};
  CadAnnotation dim;
  dim.kind = CadAnnotation::Kind::DimLinear;
  dim.dimensionStyleName = style.name;
  dim.dimExt2X = 11.75;
  dim.dimSignedOffset = 1.0;
  CHECK(CadAnnotationResolvedText(st, dim) == "11[[stack]]3/4[[/stack]]\"");
  CHECK(MtextRichFlattenToPlain(CadAnnotationResolvedText(st, dim)) == "11 3/4\"");
  dim.dimExt2X = 0.75;
  CHECK(CadAnnotationResolvedText(st, dim) == "[[stack]]3/4[[/stack]]\"");
  dim.dimExt2X = 27.5;
  CHECK(CadAnnotationResolvedText(st, dim) == "2'-3[[stack]]1/2[[/stack]]\"");
  st.drawing.dimensionStyles[0].props["fractionFormat"] = "Not stacked";
  st.drawing.activeDimensionStyle = st.drawing.dimensionStyles[0];
  CHECK(CadAnnotationResolvedText(st, dim) == "2'-3 1/2\"");

  // Zero feet and zero inches are left out unless the style keeps them, but never the 0 before a fraction.
  dim.dimExt2X = 12.75;
  CHECK(CadAnnotationResolvedText(st, dim) == "1'-0 3/4\"");
  dim.dimExt2X = 12.0;
  CHECK(CadAnnotationResolvedText(st, dim) == "1'");
  st.drawing.dimensionStyles[0].props["zeroFeet"] = st.drawing.dimensionStyles[0].props["zeroInches"] = "0";
  st.drawing.activeDimensionStyle = st.drawing.dimensionStyles[0];
  CHECK(CadAnnotationResolvedText(st, dim) == "1'-0\"");
  dim.dimExt2X = 6.0;
  CHECK(CadAnnotationResolvedText(st, dim) == "0'-6\"");
}

TEST_CASE("A field shows a survey point's world coordinates", "[field]") {
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 2100000.0;
  st.drawing.worldDocumentOriginY = 500000.0;
  SurveyPoint point;
  point.id = 7;
  point.easting = 512.165;
  point.northing = 417.334;
  point.elevation = 24.645;
  st.drawing.surveyPoints = {point};
  CadFieldContext context;
  const auto shown = [&](const char* prop) {
    return CadFieldEvaluateWire(st, CadFieldMakeGoSurveyPointWire(7, prop, ".2f"), context);
  };
  CHECK(shown("Easting") == "2100512.17");
  CHECK(shown("Northing") == "500417.33");
  CHECK(shown("Elevation") == "24.65");
}

TEST_CASE("A layer's Plot flag survives a DXF save", "[dxf][io]") {
  AppCommandState st;
  CadLayerRow frames;
  frames.name = "Frames";
  frames.on = true;
  frames.plottable = false;
  st.drawing.drawingLayerTable.push_back(frames);
  st.drawing.userLinesFlat = {0.0, 0.0, 0.0, 1.0, 1.0, 0.0};
  st.drawing.userLineAttrs.resize(1);
  st.drawing.userLineAttrs[0].layer = "Frames";
  const std::string path = (std::filesystem::temp_directory_path() / "gosurvey-plot-flag.dxf").string();
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, path.c_str(), log));
  AppCommandState back;
  REQUIRE(ImportDxfFile(back, path.c_str(), log));
  std::error_code ec;
  std::filesystem::remove(path, ec);
  bool found = false;
  for (const CadLayerRow& row : back.drawing.drawingLayerTable) {
    CHECK(row.plottable == (row.name != "Frames"));
    found |= row.name == "Frames";
  }
  CHECK(found);
}
