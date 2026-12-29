#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "CadCommands.hpp"
#include "GsIo.hpp"
#include "LibreDwgCad.hpp"
#include "io/src/LibreDwgCivil.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>

TEST_CASE("Civil point tables decode explicit point selections in stored row order", "[dwg][pointtable]") {
  constexpr std::size_t matrices = 396, strings = 2463;
  std::array<unsigned char, (strings + 7) / 8> bytes{};
  auto writeBits = [&](std::size_t offset, unsigned count, std::uint32_t value) {
    for (unsigned bit = 0; bit < count; ++bit) {
      const auto index = (offset + bit) / 8;
      const auto mask = static_cast<unsigned char>(1u << (7 - (offset + bit) % 8));
      if ((value >> (count - bit - 1)) & 1u) bytes[index] |= mask;
      else bytes[index] &= static_cast<unsigned char>(~mask);
    }
  };
  auto writePointNumber = [&](std::size_t offset, std::uint32_t id) {
    writeBits(offset, 2, 0);
    for (unsigned octet = 0; octet < 4; ++octet)
      writeBits(offset + 2 + octet * 8, 8, (id >> (octet * 8)) & 0xffu);
  };
  writeBits(0, 32, 0x54254150);
  writeBits(212, 10, 2);  // Explicit selection.
  writeBits(222, 2, 1);   // The count fits in one byte.
  writeBits(224, 8, 2);
  writePointNumber(232, 5101);
  writePointNumber(266, 5000);
  writeBits(300, 6, 0b101010);
  writeBits(306, 2, 1);
  writeBits(308, 8, 20);  // Maximum rows per segment.
  writeBits(316, 2, 2);   // First row is zero.
  writeBits(318, 14, 0x340c);
  for (std::size_t matrix = 0; matrix < 2; ++matrix) {
    for (std::size_t diagonal = 0; diagonal < 16; diagonal += 5)
      writeBits(matrices + (matrix * 16 + diagonal) * 64 + 48, 16, 0xf03f);  // 1.0 as a little-endian double.
  }
  writeBits(2444, 19, 0b0001011111000000100u);

  const auto parsed = libredwgcivil::DecodePointTable(bytes.data(), strings, strings);
  REQUIRE(parsed);
  CHECK(parsed->selectedPoints == std::vector<int>{5101, 5000});
  CHECK(parsed->maximumRows == 20);
  writeBits(224, 8, 3);
  CHECK_FALSE(libredwgcivil::DecodePointTable(bytes.data(), strings, strings));
}

TEST_CASE("ADDPOINTTABLE refreshes dynamic rows and preserves static rows across save and reopen", "[pointtable]") {
  AppCommandState state;
  state.drawing.tableStyles = CadTableBuiltinStyles();
  state.drawing.worldDocumentOriginX = 20000.0;
  state.drawing.worldDocumentOriginY = 10000.0;
  state.displayLinearPrecision = 2;
  SurveyPoint point{};
  point.id = 12;
  point.northing = 25.0;
  point.easting = 15.0;
  point.elevation = 10.0;
  state.drawing.surveyPoints.push_back(point);
  point.id = 13;
  state.drawing.surveyPoints.push_back(point);
  state.pointTableLayer = "V-NODE-TABL";
  state.pointTableMaxRows = 1;
  state.pointTableMaxStack = 2;
  std::vector<std::string> log;

  REQUIRE(BeginAddPointTableWithPoints(state, "NameNEZD", {13, 12, 12}, log));
  SubmitViewportPick(state, 100.0, 100.0, log);
  state.pointTableDynamic = false;
  REQUIRE(BeginAddPointTableWithPoints(state, "NameNEZD", {12}, log));
  SubmitViewportPick(state, 100.0, 50.0, log);

  REQUIRE(state.drawing.cadTables.size() == 3);
  const auto& first = state.drawing.cadTables[0];
  const auto& second = state.drawing.cadTables[1];
  CHECK(first.surveyPointIds == std::vector<int>{12, 13});
  CHECK(first.pointSplit.setId != 0);
  CHECK(second.pointSplit.setId == first.pointSplit.setId);
  CHECK(first.pointSplit.firstRow == 0);
  CHECK(second.pointSplit.firstRow == 1);
  CHECK(second.pointSplit.maxRows == 1);
  CHECK(first.cells[4] == "12");
  CHECK(second.cells[4] == "13");
  CHECK(second.insX > first.insX + first.width);
  CHECK(second.insY == first.insY);
  CHECK(first.cells[5] == "10025.00");
  CHECK(std::string(CadTableDefaultTextAlignment(first, 1)) == "Middle Center");
  CHECK(first.nativeDwgTable);
  CHECK(state.drawing.cadTableAttrs[0].layer == "V-NODE-TABL");
  CHECK(FindDrawingLayerRowCi(state, "V-NODE-TABL") != nullptr);

  AppCommandState reopened;
  REQUIRE(LoadGoSurveyFromJsonUtf8(reopened, SerializeGoSurveyJson(state), log));
  REQUIRE(reopened.drawing.surveyPoints.size() == 2);
  reopened.drawing.surveyPoints[0].elevation = 12.75;
  BumpCadGpuCache(reopened);
  REQUIRE(reopened.drawing.cadTables.size() == 3);
  CHECK(reopened.drawing.cadTables[0].cells[7] == "12.75");
  CHECK(reopened.drawing.cadTables[1].cells[7] == "10.00");
  CHECK(reopened.drawing.cadTables[2].cells[7] == "10.00");
  CHECK(reopened.drawing.cadTables[2].surveyPointIds.empty());

  // A new point joins the split as a third segment, placed like the others.
  SurveyPoint added = reopened.drawing.surveyPoints[1];
  added.id = 14;
  reopened.drawing.surveyPoints.push_back(added);
  reopened.drawing.cadTables[0].surveyPointIds.push_back(14);
  reopened.drawing.cadTables[1].surveyPointIds.push_back(14);
  BumpCadGpuCache(reopened);
  REQUIRE(reopened.drawing.cadTables.size() == 4);
  REQUIRE(reopened.drawing.cadTableAttrs.size() == 4);
  const CadTable& third = reopened.drawing.cadTables[3];
  CHECK(third.pointSplit.firstRow == 2);
  CHECK(third.cells[4] == "14");
  CHECK(CadTableRowCount(third) == 2);
  CHECK(reopened.drawing.cadTableAttrs[3].layer == "V-NODE-TABL");
  CHECK(reopened.drawing.cadTableAttrs[3].id != reopened.drawing.cadTableAttrs[1].id);
  CHECK(third.insX == Catch::Approx(reopened.drawing.cadTables[0].insX));  // stack of 2: a new stack below
  CHECK(third.insY < reopened.drawing.cadTables[0].insY);

  // Deleting points 12 and 14 reflows the split: 13 moves up and the extra segments go.
  reopened.drawing.surveyPoints.erase(reopened.drawing.surveyPoints.begin());
  reopened.drawing.surveyPoints.pop_back();
  BumpCadGpuCache(reopened);
  REQUIRE(reopened.drawing.cadTables.size() == 2);
  CHECK(reopened.drawing.cadTables[0].cells[4] == "13");
  CHECK(reopened.drawing.cadTables[1].cells[4] == "12");  // the static table keeps its values
  CHECK(reopened.drawing.cadTables[1].pointSplit.setId == 0);
}

TEST_CASE("A dynamic point table follows its point group's membership", "[pointtable]") {
  AppCommandState state;
  state.drawing.tableStyles = CadTableBuiltinStyles();
  for (int id : {1, 2, 3}) {
    SurveyPoint point{};
    point.id = id;
    point.elevation = 100.0 + id;
    state.drawing.surveyPoints.push_back(point);
  }
  PointGroup group;
  group.name = "Control";
  group.rule.explicitIds = {2};
  state.drawing.pointGroups.push_back(group);
  state.pointTableSplitEnabled = false;
  std::vector<std::string> log;

  REQUIRE(BeginAddPointTableWithPoints(state, "NameNEZD", {}, log, {"Control"}));
  SubmitViewportPick(state, 0.0, 0.0, log);
  REQUIRE(state.drawing.cadTables.size() == 1);
  const CadTable& table = state.drawing.cadTables[0];
  CHECK(table.surveyPointIds.empty());
  CHECK(table.surveyPointGroups == std::vector<std::string>{"Control"});
  CHECK(CadTableRowCount(table) == 2);
  const float oneRowHeight = table.height;

  state.drawing.pointGroups[0].rule.explicitIds = {3, 2};
  BumpCadGpuCache(state);
  REQUIRE(CadTableRowCount(table) == 3);
  CHECK(table.cells[4] == "2");
  CHECK(table.cells[8] == "3");
  CHECK(table.height > oneRowHeight);

  state.drawing.pointGroups[0].rule.explicitIds = {3};
  BumpCadGpuCache(state);
  REQUIRE(CadTableRowCount(table) == 2);
  CHECK(table.cells[4] == "3");
  CHECK(table.height == Catch::Approx(oneRowHeight));

  std::vector<std::string> emptyLog;
  CHECK_FALSE(BeginAddPointTableWithPoints(state, "NameNEZD", {99}, emptyLog));  // no such point
}

TEST_CASE("DWG paper media in millimeters preserves inch sheet geometry and the viewport camera", "[dwg][layout]") {
  AppCommandState state;
  state.drawing.worldDocumentOriginX = 2600000.0;
  state.drawing.worldDocumentOriginY = 460000.0;
  state.drawing.userLinesFlat = {0., 0., 0., 2000., 1900., 0.};
  PaperLayout layout;
  layout.name = "Sheet";
  layout.portraitWidthIn = 11.f;
  layout.portraitHeightIn = 17.f;
  layout.landscape = true;
  layout.paperLines = {0.f, 0.f, 0.f, 17.f, 11.f, 0.f};
  CadAnnotation note;
  note.kind = CadAnnotation::Kind::Mtext;
  note.insX = 1.f;
  note.insY = 9.f;
  note.text = "[[u]]NOTE[[/u]]\nSecond line";
  note.plottedHeightInches = 0.08f;
  note.mtextBaselineSpacing = 2.f;
  CadMtextPlaceFrame(note, 3.f, 1.f);
  layout.paperTexts.push_back(note);
  Viewport viewport;
  viewport.paperWIn = 12.f;
  viewport.paperHIn = 8.f;
  viewport.modelCenterX = 2600853.6;
  viewport.modelCenterY = 460402.1;
  viewport.camRollDeg = 32.f;
  viewport.frozenLayers = {EnsureDrawingLayer(state, "Viewport frozen")};
  layout.viewports.push_back(viewport);
  state.drawing.paperLayouts.push_back(layout);

  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto path = std::filesystem::temp_directory_path() / ("gosurvey-paper-units-" + std::to_string(stamp) + ".dwg");
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(state, path.u8string().c_str(), log, false));
  AppCommandState reopened;
  const bool imported = ImportLibreCadFile(reopened, path.u8string().c_str(), log, false);
  std::filesystem::remove(path);
  REQUIRE(imported);
  REQUIRE(reopened.drawing.paperLayouts.size() == 1);
  const auto& sheet = reopened.drawing.paperLayouts.front();
  CHECK(sheet.landscape);
  CHECK(sheet.portraitWidthIn == Catch::Approx(11.f));
  CHECK(sheet.portraitHeightIn == Catch::Approx(17.f));
  CHECK(sheet.paperLines == layout.paperLines);
  REQUIRE(sheet.paperTexts.size() == 1);
  CHECK(sheet.paperTexts[0].mtextBaselineSpacing == Catch::Approx(2.f));
  REQUIRE(sheet.viewports.size() == 1);
  CHECK(sheet.viewports.front().frozenLayers == std::vector<std::string>{"Viewport frozen"});
  CHECK(sheet.viewports.front().camRollDeg == Catch::Approx(32.f));
  CHECK(sheet.viewports.front().modelCenterX == Catch::Approx(2600853.6).margin(.001));
  CHECK(sheet.viewports.front().modelCenterY == Catch::Approx(460402.1).margin(.001));
}
