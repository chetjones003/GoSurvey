// AutoCAD AUDIT of a LibreDWG-route DXF: MTEXT and TABLESTYLE are written the way AutoCAD's own
// DXFOUT writes them (issue #1787).

#include "CadCommands.hpp"
#include "DxfIo.hpp"
#include "LibreDwgCad.hpp"

#include <GoSurvey/Document/cadtablestyle.hpp>

#if defined(__cplusplus) && !defined(restrict)
#define restrict
#endif
extern "C" {
#include <dwg.h>
#include <dwg_api.h>
#include "../../third_party/libredwg/src/bits.h"
int dwg_write_dxf(Bit_Chain* dat, Dwg_Data* dwg);
}

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

struct ScratchDir {
  std::filesystem::path path;
  explicit ScratchDir(const char* name) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path = std::filesystem::temp_directory_path() / ("gosurvey-" + std::string(name) + "-" + std::to_string(stamp));
    std::filesystem::create_directories(path);
  }
  ~ScratchDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
  ScratchDir(const ScratchDir&) = delete;
  ScratchDir& operator=(const ScratchDir&) = delete;
};

// Every (group code, value) pair of an ASCII DXF, values with the writer's padding trimmed.
std::vector<std::pair<int, std::string>> ReadDxfGroups(const std::string& path) {
  std::ifstream in(path);
  REQUIRE(in.good());
  std::vector<std::pair<int, std::string>> groups;
  for (std::string code, value; std::getline(in, code) && std::getline(in, value);) {
    if (!value.empty() && value.back() == '\r') value.pop_back();
    const int groupCode = std::stoi(code);
    if (groupCode != 1 && groupCode != 3) value.erase(0, value.find_first_not_of(' '));  // keep text as written
    groups.emplace_back(groupCode, value);
  }
  return groups;
}

// The groups of each object of `type`, from its group 0 up to the next one.
std::vector<std::vector<std::pair<int, std::string>>> DxfObjects(
    const std::vector<std::pair<int, std::string>>& groups, const std::string& type) {
  std::vector<std::vector<std::pair<int, std::string>>> objects;
  for (size_t i = 0; i < groups.size(); ++i) {
    if (groups[i].first != 0 || groups[i].second != type) continue;
    objects.emplace_back();
    for (size_t j = i + 1; j < groups.size() && groups[j].first != 0; ++j) objects.back().push_back(groups[j]);
  }
  return objects;
}

int CountDxfGroup(const std::vector<std::pair<int, std::string>>& object, int code) {
  return static_cast<int>(std::count_if(object.begin(), object.end(), [&](const auto& g) { return g.first == code; }));
}

}  // namespace

// AutoCAD's AUDIT reported every MTEXT of a GoSurvey DXF and could not repair it (issue #1787): the
// writer added a `101 Embedded Object` block to MTEXT without columns, and the default extrusion and
// X direction. AutoCAD's own DXFOUT writes none of them; a rotated MTEXT still needs its group 11.
TEST_CASE("DXF writes MTEXT without columns the way AutoCAD does", "[dxf][libredwg][issue1787]") {
  ScratchDir dir("dxf-mtext-plain");
  const auto p = (dir.path / "mtext.dxf").string();
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  const float rotations[] = {0.f, 0.5f, 1.5707964f};  // level, turned, and exactly 90 degrees: 11 = (0,1,0)
  const char* names[] = {"LEVEL", "TURNED", "UPRIGHT"};
  for (int k = 0; k < 3; ++k) {
    const float rotation = rotations[k];
    CadAnnotation a;
    a.kind = CadAnnotation::Kind::Mtext;
    a.text = names[k];
    a.plottedHeightInches = 1.f;
    a.insX = 16.f;
    a.insY = 12.f;
    a.rotationRad = rotation;
    a.mtextAttach = 1;
    a.boxMinX = 16.f;
    a.boxMaxX = 20.f;
    a.boxMinY = 9.f;
    a.boxMaxY = 12.f;
    st.drawing.cadAnnotations.push_back(a);
    st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  }
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, true));

  const auto mtexts = DxfObjects(ReadDxfGroups(p), "MTEXT");
  REQUIRE(mtexts.size() == 3);
  for (const auto& mtext : mtexts) {
    const bool turned = !std::any_of(mtext.begin(), mtext.end(), [](const auto& g) { return g.first == 1 && g.second.find("LEVEL") != std::string::npos; });
    INFO((turned ? "rotated MTEXT" : "level MTEXT"));
    CHECK(CountDxfGroup(mtext, 101) == 0);  // no embedded object without columns
    CHECK(CountDxfGroup(mtext, 210) == 0);  // default extrusion 0,0,1
    CHECK(CountDxfGroup(mtext, 11) == (turned ? 1 : 0));
    CHECK(CountDxfGroup(mtext, 10) == 1);  // only the insertion point, not the embedded copy
    CHECK(CountDxfGroup(mtext, 40) == 1);
  }

  // GoSurvey reads its own MTEXT back from the new layout; without group 11 the reader's default
  // X direction (1,0,0) applies, and the 90-degree MTEXT's 11 = (0,1,0) must not be taken for it.
  AppCommandState in;
  in.drawing.modelUnitsPerPlottedInch = 1.f;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/true));
  REQUIRE(in.drawing.cadAnnotations.size() == 3);
  for (const auto& back : in.drawing.cadAnnotations) {
    INFO(back.text);
    float want = 0.f;
    for (int k = 0; k < 3; ++k)
      if (back.text.find(names[k]) != std::string::npos) want = rotations[k];
    CHECK(back.kind == CadAnnotation::Kind::Mtext);
    CHECK(back.rotationRad == Catch::Approx(want).margin(1e-5));
  }
}

// AutoCAD's AUDIT reported every TABLESTYLE of a GoSurvey DXF and could not repair it (issue #1787):
// the writer used the R2010+ TABLEFORMAT / CELLSTYLE blocks, but AutoCAD's own R2018 DXFOUT writes
// the classic flat layout, one block each for the data, title and header cells.
TEST_CASE("DXF writes table styles in AutoCAD's flat layout", "[dxf][libredwg][issue1787]") {
  ScratchDir dir("dxf-tablestyle");
  const auto p = (dir.path / "tablestyle.dxf").string();
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  st.drawing.tableStyles = CadTableBuiltinStyles();
  CadTableStyle custom;
  custom.name = "Custom";
  custom.textHeightInches = 0.1f;
  custom.titleTextHeightInches = 0.3f;
  custom.headerTextHeightInches = 0.2f;
  custom.props["Title.fillColor"] = "#00FF00";  // ACI 3
  custom.props["Data.alignment"] = "Bottom Right";
  custom.props["Header.textColor"] = "#FF0000";  // ACI 1
  custom.props["Data.bordersVisible"] = "0";
  st.drawing.tableStyles.push_back(custom);
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, true));

  std::map<std::string, std::vector<std::pair<int, std::string>>> byName;
  for (const auto& style : DxfObjects(ReadDxfGroups(p), "TABLESTYLE")) {
    for (const auto& g : style) {
      CHECK(g.second.find("_BEGIN") == std::string::npos);  // no TABLEFORMAT / CELLSTYLE blocks
      CHECK(g.first != 300);
    }
    const auto name = std::find_if(style.begin(), style.end(), [](const auto& g) { return g.first == 3; });
    REQUIRE(name != style.end());
    byName[name->second] = style;
  }
  REQUIRE(byName.count("Standard") == 1);
  REQUIRE(byName.count("Custom") == 1);

  // The cells, in AutoCAD's order: data, title, header.
  struct Cell {
    std::string font;
    double height = 0;
    int alignment = 0, text = -1, fill = -1, hasFill = -1;
    std::vector<int> shown;
  };
  const auto cells = [](const std::vector<std::pair<int, std::string>>& style) {
    std::vector<Cell> out;
    for (const auto& g : style) {
      if (g.first == 7) out.push_back(Cell{g.second});
      if (out.empty()) continue;
      if (g.first == 140) out.back().height = std::stod(g.second);
      if (g.first == 170) out.back().alignment = std::stoi(g.second);
      if (g.first == 62) out.back().text = std::stoi(g.second);
      if (g.first == 63) out.back().fill = std::stoi(g.second);
      if (g.first == 283) out.back().hasFill = std::stoi(g.second);
      if (g.first >= 284 && g.first <= 289) out.back().shown.push_back(std::stoi(g.second));
    }
    return out;
  };

  // The Standard style laid out as AutoCAD writes its own (resources/blocks/_matchline_*.dxf).
  const auto& standard = byName["Standard"];
  const auto subclass = std::find(standard.begin(), standard.end(), std::make_pair(100, std::string("AcDbTableStyle")));
  REQUIRE(subclass != standard.end());
  REQUIRE(subclass + 1 < standard.end());
  CHECK(subclass[1] == std::make_pair(280, std::string("0")));  // version, first, as AutoCAD writes it
  CHECK(CountDxfGroup(standard, 40) == 1);
  CHECK(CountDxfGroup(standard, 41) == 1);
  const auto standardCells = cells(standard);
  REQUIRE(standardCells.size() == 3);
  for (size_t i = 0; i < 3; ++i) {
    INFO("Standard cell " << i);
    CHECK(standardCells[i].font == "Standard");
    CHECK(standardCells[i].text == 256);  // GoSurvey's styles color text ByLayer
    CHECK(standardCells[i].fill == 7);
    CHECK(standardCells[i].hasFill == 0);
    CHECK(standardCells[i].shown == std::vector<int>(6, 1));
  }
  CHECK(standardCells[0].alignment == 5);  // GoSurvey's styles default every cell to Middle Center

  const auto customCells = cells(byName["Custom"]);
  REQUIRE(customCells.size() == 3);
  CHECK(customCells[0].height == Catch::Approx(0.1));  // data
  CHECK(customCells[1].height == Catch::Approx(0.3));  // title
  CHECK(customCells[2].height == Catch::Approx(0.2));  // header
  CHECK(customCells[0].alignment == 9);                 // Bottom Right
  CHECK(customCells[0].shown == std::vector<int>(6, 0));
  CHECK(customCells[1].fill == 3);
  CHECK(customCells[1].hasFill == 1);
  CHECK(customCells[0].hasFill == 0);
  CHECK(customCells[2].text == 1);

  // GoSurvey still opens the DXF and finds the style by name.
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/true));
  CHECK(std::any_of(in.drawing.tableStyles.begin(), in.drawing.tableStyles.end(),
                    [](const CadTableStyle& s) { return s.name == "Custom"; }));
}

// Issue #1787: the DXF writer drops MTEXT's embedded object when there are no columns, which
// AutoCAD's AUDIT rejected. MTEXT with real columns keeps it, through the same DWG -> DXF path
// GoSurvey's DXF export takes.
TEST_CASE("DXF keeps the embedded object of MTEXT with columns", "[dxf][libredwg][issue1787]") {
  ScratchDir dir("dxf-mtext-columns");
  const std::string dwgPath = (dir.path / "columns.dwg").string();
  const std::string dxfPath = (dir.path / "columns.dxf").string();
  // Freed however the test ends.
  struct Drawing {
    Dwg_Data* data;
    ~Drawing() {
      if (data == nullptr) return;
      dwg_free(data);
      std::free(data);
    }
  } owned{dwg_new_Document(R_2018, 0, 0)};
  auto* drawing = owned.data;
  REQUIRE(drawing != nullptr);
  auto* model = dwg_model_space_object(drawing)->tio.object->tio.BLOCK_HEADER;
  const dwg_point_3d at{5, 5, 0};
  auto* text = dwg_add_MTEXT(model, &at, 10.0, "ONE TWO THREE FOUR");
  REQUIRE(text != nullptr);
  REQUIRE(text->is_not_annotative);
  text->column_type = 1;  // static columns
  text->numfragments = 2;
  text->column_width = 4.0;
  text->gutter = 0.5;
  text->auto_height = 1;
  REQUIRE(dwg_write_file(dwgPath.c_str(), drawing) == 0);

  struct Loaded {
    Dwg_Data data{};
    ~Loaded() { dwg_free(&data); }
  } loaded;
  REQUIRE(dwg_read_file(dwgPath.c_str(), &loaded.data) < DWG_ERR_CRITICAL);
  Bit_Chain dat{};
  dat.version = loaded.data.header.version;
  dat.from_version = loaded.data.header.from_version;
  dat.fh = std::fopen(dxfPath.c_str(), "wb");
  REQUIRE(dat.fh != nullptr);
  const int written = dwg_write_dxf(&dat, &loaded.data);
  std::fclose(dat.fh);
  std::free(dat.chain);
  REQUIRE(written < DWG_ERR_CRITICAL);

  const auto mtexts = DxfObjects(ReadDxfGroups(dxfPath), "MTEXT");
  REQUIRE(mtexts.size() == 1);
  const auto& mtext = mtexts.front();
  const auto embedded = std::find(mtext.begin(), mtext.end(), std::make_pair(101, std::string("Embedded Object")));
  REQUIRE(embedded != mtext.end());
  const auto columnType = std::find_if(embedded, mtext.end(), [](const auto& g) { return g.first == 71; });
  REQUIRE(columnType != mtext.end());
  CHECK(columnType->second == "1");
  CHECK(std::find(embedded, mtext.end(), std::make_pair(72, std::string("2"))) != mtext.end());  // fragments
}

// Issue #1787 review: one R2010+ border record may cover several borders through its index mask,
// and a cell style that leaves its borders, text height, alignment or text color unset inherits
// the table's base cell style. Written from a style read back from a DWG and edited in memory.
TEST_CASE("DXF table styles resolve combined border masks and inherited cell settings", "[dxf][libredwg][issue1787]") {
  ScratchDir dir("dxf-tablestyle-inherit");
  const std::string dwgPath = (dir.path / "styles.dwg").string();
  const std::string dxfPath = (dir.path / "styles.dxf").string();
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  CadTableStyle custom;
  custom.name = "Custom";
  st.drawing.tableStyles.push_back(custom);
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, dwgPath.c_str(), log, false));

  // Holds the edited style's original borders so dwg_free sees what it allocated.
  struct Swap {
    Dwg_CellStyle* cell = nullptr;
    Dwg_GridFormat* borders = nullptr;
    BITCODE_BL count = 0;
  };
  struct Loaded {
    Dwg_Data data{};
    std::vector<Swap> swaps;
    ~Loaded() {
      for (auto& s : swaps) {
        s.cell->borders = s.borders;
        s.cell->num_borders = s.count;
      }
      dwg_free(&data);
    }
  } loaded;
  REQUIRE(dwg_read_file(dwgPath.c_str(), &loaded.data) < DWG_ERR_CRITICAL);
  Dwg_Object_TABLESTYLE* style = nullptr;
  for (BITCODE_BL i = 0; i < loaded.data.num_objects; ++i) {
    const auto& obj = loaded.data.object[i];
    if (obj.fixedtype != DWG_TYPE_TABLESTYLE || obj.tio.object->tio.TABLESTYLE->name == nullptr) continue;
    // R2007+ names are UTF-16.
    char* name = bit_convert_TU(reinterpret_cast<BITCODE_TU>(obj.tio.object->tio.TABLESTYLE->name));
    if (name != nullptr && std::strcmp(name, "Custom") == 0) style = obj.tio.object->tio.TABLESTYLE;
    std::free(name);
  }
  REQUIRE(style != nullptr);
  Dwg_CellStyle* title = nullptr;
  Dwg_CellStyle* header = nullptr;
  for (BITCODE_BL n = 0; n < style->numoverrides; ++n) {
    if (style->overrides[n].id == 1) title = &style->overrides[n].cellstyle;
    if (style->overrides[n].id == 2) header = &style->overrides[n].cellstyle;
  }
  REQUIRE(title != nullptr);
  REQUIRE(header != nullptr);
  REQUIRE(title->data_flags != 0);
  REQUIRE(header->data_flags != 0);
  Dwg_CellStyle* base = &style->sty.cellstyle;

  // Base: one record for all six borders, 0.35 mm, shown, blue. Title: one record for all six
  // borders, 0.50 mm, hidden, red. Header: no borders and no height, alignment or text color.
  Dwg_GridFormat baseAll{};
  baseAll.index_mask = 0x3f;
  baseAll.linewt = 35;
  baseAll.visible = 0;
  baseAll.color.method = static_cast<Dwg_Color_Method>(0xc3);
  baseAll.color.index = 5;
  Dwg_GridFormat titleAll = baseAll;
  titleAll.linewt = 50;
  titleAll.visible = 1;
  titleAll.color.index = 1;
  loaded.swaps.push_back({base, base->borders, base->num_borders});
  loaded.swaps.push_back({title, title->borders, title->num_borders});
  loaded.swaps.push_back({header, header->borders, header->num_borders});
  base->borders = &baseAll;
  base->num_borders = 1;
  title->borders = &titleAll;
  title->num_borders = 1;
  header->borders = nullptr;
  header->num_borders = 0;
  base->content_format.text_height = 0.25;
  base->content_format.cell_alignment = 7;
  base->content_format.content_color.method = static_cast<Dwg_Color_Method>(0xc3);
  base->content_format.content_color.index = 4;
  header->content_format.text_height = 0.0;
  header->content_format.cell_alignment = 0;
  header->content_format.content_color.method = static_cast<Dwg_Color_Method>(0);

  Bit_Chain dat{};
  dat.version = loaded.data.header.version;
  dat.from_version = loaded.data.header.from_version;
  dat.fh = std::fopen(dxfPath.c_str(), "wb");
  REQUIRE(dat.fh != nullptr);
  const int written = dwg_write_dxf(&dat, &loaded.data);
  std::fclose(dat.fh);
  std::free(dat.chain);
  REQUIRE(written < DWG_ERR_CRITICAL);

  std::vector<std::pair<int, std::string>> written_style;
  for (const auto& s : DxfObjects(ReadDxfGroups(dxfPath), "TABLESTYLE"))
    if (std::find(s.begin(), s.end(), std::make_pair(3, std::string("Custom"))) != s.end()) written_style = s;
  REQUIRE(!written_style.empty());
  // Each cell's groups, from its group 7 to the next.
  std::vector<std::map<int, std::string>> cells;
  for (const auto& g : written_style) {
    if (g.first == 7) cells.emplace_back();
    if (!cells.empty()) cells.back()[g.first] = g.second;
  }
  REQUIRE(cells.size() == 3);  // data, title, header
  const auto& t = cells[1];
  const auto& h = cells[2];
  for (int j = 0; j < 6; ++j) {
    INFO("border " << j);
    CHECK(t.at(274 + j) == "50");  // the title's combined record
    CHECK(t.at(284 + j) == "0");
    CHECK(t.at(64 + j) == "1");
    CHECK(h.at(274 + j) == "35");  // the base's, inherited
    CHECK(h.at(284 + j) == "1");
    CHECK(h.at(64 + j) == "5");
  }
  CHECK(std::stod(h.at(140)) == Catch::Approx(0.25));
  CHECK(h.at(170) == "7");
  CHECK(h.at(62) == "4");
  CHECK(std::stod(t.at(140)) > 0.0);  // the title keeps its own height
}

// Issue #1858: DXF import must read every per-cell group of the flat AcDbTableStyle layout
// (data, title, header), including true colors (420-427), ByLayer/ByBlock colors, margins,
// alignments, fill, border visibility and lineweights.
TEST_CASE("DXF round trip preserves every flat table style setting including true colors",
          "[dxf][libredwg][issue1858]") {
  ScratchDir dir("dxf-tablestyle-roundtrip");
  const auto p = (dir.path / "tablestyle-roundtrip.dxf").string();

  AppCommandState out;
  out.drawing.modelUnitsPerPlottedInch = 1.f;
  TextStyles::EnsureStandard(out.drawing.textStyles);
  for (const char* fontName : {"Notes", "TitleFont", "HeaderFont"}) {
    TextStyle ts;
    ts.name = fontName;
    out.drawing.textStyles.push_back(ts);
  }
  out.drawing.tableStyles = CadTableBuiltinStyles();

  CadTableStyle custom;
  custom.name = "SurveyCustom";
  custom.headerRow = true;
  custom.textStyleName = "Notes";
  custom.titleTextStyleName = "TitleFont";
  custom.headerTextStyleName = "HeaderFont";
  custom.textHeightInches = 0.11f;
  custom.titleTextHeightInches = 0.32f;
  custom.headerTextHeightInches = 0.21f;
  custom.props["direction"] = "Up";
  custom.props["Data.horizontalMargin"] = "0.15";
  custom.props["Data.verticalMargin"] = "0.09";
  custom.props["Data.alignment"] = "Bottom Right";
  custom.props["Data.textColor"] = "#123456";      // true color (420)
  custom.props["Data.fillColor"] = "None";         // has_bgcolor = 0
  custom.props["Data.borderColor"] = "#345678";    // true color (422-427)
  custom.props["Data.borderWeight"] = "0.35 mm";
  custom.props["Data.bordersVisible"] = "0";
  custom.props["Title.alignment"] = "Top Left";
  custom.props["Title.textColor"] = "#000005";     // low-byte-only true color (420)
  custom.props["Title.fillColor"] = "#ABCDEF";     // true color (421)
  custom.props["Title.borderColor"] = "#FF0000";   // ACI 1
  custom.props["Title.borderWeight"] = "0.50 mm";
  custom.props["Title.bordersVisible"] = "1";
  custom.props["Header.alignment"] = "Middle Left";
  custom.props["Header.textColor"] = "ByLayer";    // ACI 256
  custom.props["Header.fillColor"] = "#00FF00";    // ACI 3
  custom.props["Header.borderColor"] = "ByLayer";  // ACI 256
  custom.props["Header.borderWeight"] = "ByLayer";
  custom.props["Header.bordersVisible"] = "1";
  out.drawing.tableStyles.push_back(custom);

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(out, p.c_str(), log, /*asDxf=*/true));

  const auto verifyCustom = [](const CadTableStyle* loaded) {
    REQUIRE(loaded != nullptr);
    CHECK(loaded->name == "SurveyCustom");
    CHECK(loaded->headerRow);
    CHECK(loaded->props.at("direction") == "Up");

    // Data cell
    CHECK(loaded->textStyleName == "Notes");
    CHECK(loaded->props.at("Data.textStyle") == "Notes");
    CHECK(loaded->textHeightInches == Catch::Approx(0.11f).margin(1e-4f));
    CHECK(std::stod(loaded->props.at("Data.textHeight")) == Catch::Approx(0.11).margin(1e-4));
    CHECK(loaded->rowHeightInches == Catch::Approx(0.29f).margin(1e-4f));  // max(0.11*1.6, 0.09*2 + 0.11)
    CHECK(loaded->props.at("Data.alignment") == "Bottom Right");
    CHECK(loaded->dataTextColor == "#123456");
    CHECK(loaded->props.at("Data.textColor") == "#123456");
    CHECK(loaded->props.at("Data.fillColor") == "None");
    CHECK(loaded->gridLineColor == "#345678");
    CHECK(loaded->props.at("Data.borderColor") == "#345678");
    CHECK(loaded->props.at("Data.borderWeight") == "0.35 mm");
    CHECK(loaded->props.at("Data.bordersVisible") == "0");
    CHECK(std::stod(loaded->props.at("Data.horizontalMargin")) == Catch::Approx(0.15).margin(1e-4));
    CHECK(std::stod(loaded->props.at("Data.verticalMargin")) == Catch::Approx(0.09).margin(1e-4));

    // Title cell
    CHECK(loaded->titleTextStyleName == "TitleFont");
    CHECK(loaded->props.at("Title.textStyle") == "TitleFont");
    CHECK(loaded->titleTextHeightInches == Catch::Approx(0.32f).margin(1e-4f));
    CHECK(std::stod(loaded->props.at("Title.textHeight")) == Catch::Approx(0.32).margin(1e-4));
    CHECK(loaded->props.at("Title.alignment") == "Top Left");
    CHECK(loaded->titleTextColor == "#000005");
    CHECK(loaded->props.at("Title.textColor") == "#000005");
    CHECK(loaded->props.at("Title.fillColor") == "#ABCDEF");
    CHECK(loaded->borderColor == "#FF0000");
    CHECK(loaded->props.at("Title.borderColor") == "#FF0000");
    CHECK(loaded->props.at("Title.borderWeight") == "0.50 mm");
    CHECK(loaded->props.at("Title.bordersVisible") == "1");
    CHECK(std::stod(loaded->props.at("Title.horizontalMargin")) == Catch::Approx(0.15).margin(1e-4));
    CHECK(std::stod(loaded->props.at("Title.verticalMargin")) == Catch::Approx(0.09).margin(1e-4));

    // Header cell
    CHECK(loaded->headerTextStyleName == "HeaderFont");
    CHECK(loaded->props.at("Header.textStyle") == "HeaderFont");
    CHECK(loaded->headerTextHeightInches == Catch::Approx(0.21f).margin(1e-4f));
    CHECK(std::stod(loaded->props.at("Header.textHeight")) == Catch::Approx(0.21).margin(1e-4));
    CHECK(loaded->props.at("Header.alignment") == "Middle Left");
    CHECK(loaded->headerTextColor == "ByLayer");
    CHECK(loaded->props.at("Header.textColor") == "ByLayer");
    CHECK(loaded->props.at("Header.fillColor") == "#00FF00");
    CHECK(loaded->props.at("Header.borderColor") == "ByLayer");
    CHECK(loaded->props.at("Header.borderWeight") == "ByLayer");
    CHECK(loaded->props.at("Header.bordersVisible") == "1");
    CHECK(std::stod(loaded->props.at("Header.horizontalMargin")) == Catch::Approx(0.15).margin(1e-4));
    CHECK(std::stod(loaded->props.at("Header.verticalMargin")) == Catch::Approx(0.09).margin(1e-4));
  };

  {
    INFO("ImportLibreCadFile DXF route");
    AppCommandState in;
    in.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/true));
    verifyCustom(CadTableFindStyle(in.drawing.tableStyles, "SurveyCustom"));
  }
  {
    INFO("ImportDxfFile route");
    AppCommandState in;
    in.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE(ImportDxfFile(in, p.c_str(), log));
    verifyCustom(CadTableFindStyle(in.drawing.tableStyles, "SurveyCustom"));
  }
  {
    // Verify suppressed header row (group 281 = 1) is read on both routes.
    const auto suppressedPath = (dir.path / "tablestyle-suppressed-header.dxf").string();
    std::ifstream src(p, std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(src)), std::istreambuf_iterator<char>());
    const size_t posName = content.find("SurveyCustom");
    REQUIRE(posName != std::string::npos);
    const size_t posAcDb = content.find("AcDbTableStyle", posName);
    const size_t searchFrom = posAcDb != std::string::npos ? content.find("SurveyCustom", posAcDb) : posName;
    REQUIRE(searchFrom != std::string::npos);
    const size_t pos281 = content.find("281\r\n", searchFrom) != std::string::npos
                              ? content.find("281\r\n", searchFrom)
                              : content.find("281\n", searchFrom);
    REQUIRE(pos281 != std::string::npos);
    const size_t valStart = content.find('\n', pos281) + 1;
    const size_t valEnd = content.find_first_of("\r\n", valStart);
    REQUIRE(valEnd != std::string::npos);
    content.replace(valStart, valEnd - valStart, "     1");
    std::ofstream dst(suppressedPath, std::ios::binary);
    dst << content;
    dst.close();

    AppCommandState inLibre;
    inLibre.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE(ImportLibreCadFile(inLibre, suppressedPath.c_str(), log, /*asDxf=*/true));
    const CadTableStyle* sLibre = CadTableFindStyle(inLibre.drawing.tableStyles, "SurveyCustom");
    REQUIRE(sLibre != nullptr);
    CHECK_FALSE(sLibre->headerRow);

    AppCommandState inDxf;
    inDxf.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE(ImportDxfFile(inDxf, suppressedPath.c_str(), log));
    const CadTableStyle* sDxf = CadTableFindStyle(inDxf.drawing.tableStyles, "SurveyCustom");
    REQUIRE(sDxf != nullptr);
    CHECK_FALSE(sDxf->headerRow);
  }
}

// Issue #1858: opening an AutoCAD-written DXF keeps its table style settings (heights,
// alignments, ByBlock colors/weights, margins, border visibility, and data/unit types).
TEST_CASE("Opening an AutoCAD DXF preserves its table style settings", "[dxf][libredwg][issue1858]") {
  const auto dxfPath =
      std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "resources" / "blocks" /
      "_matchline_EASTING.dxf";
  REQUIRE(std::filesystem::exists(dxfPath));

  AppCommandState in;
  in.drawing.modelUnitsPerPlottedInch = 1.f;
  std::vector<std::string> log;
  REQUIRE(ImportDxfFile(in, dxfPath.string().c_str(), log));
  const CadTableStyle* standard = CadTableFindStyle(in.drawing.tableStyles, "Standard");
  REQUIRE(standard != nullptr);

  CHECK(standard->headerRow);
  CHECK(standard->props.at("direction") == "Down");

  // Data cell: height 0.18, Top Center (2), ByBlock (0), no fill, ByBlock (-2) borders shown.
  CHECK(standard->textStyleName == "Standard");
  CHECK(standard->textHeightInches == Catch::Approx(0.18f).margin(1e-4f));
  CHECK(standard->props.at("Data.alignment") == "Top Center");
  CHECK(standard->dataTextColor == "ByBlock");
  CHECK(standard->props.at("Data.textColor") == "ByBlock");
  CHECK(standard->props.at("Data.fillColor") == "None");
  CHECK(standard->gridLineColor == "ByBlock");
  CHECK(standard->props.at("Data.borderColor") == "ByBlock");
  CHECK(standard->props.at("Data.borderWeight") == "ByBlock");
  CHECK(standard->props.at("Data.bordersVisible") == "1");
  CHECK(std::stod(standard->props.at("Data.horizontalMargin")) == Catch::Approx(0.06).margin(1e-4));
  CHECK(std::stod(standard->props.at("Data.verticalMargin")) == Catch::Approx(0.06).margin(1e-4));
  CHECK(standard->props.at("Data.nativeDataType") == "512");
  CHECK(standard->props.at("Data.nativeUnitType") == "0");
  CHECK(standard->props.at("Data.nativeFormat").empty());

  // Title cell: height 0.25, Middle Center (5), ByBlock (0), no fill, ByBlock (-2) borders shown.
  CHECK(standard->titleTextStyleName == "Standard");
  CHECK(standard->titleTextHeightInches == Catch::Approx(0.25f).margin(1e-4f));
  CHECK(standard->props.at("Title.alignment") == "Middle Center");
  CHECK(standard->titleTextColor == "ByBlock");
  CHECK(standard->props.at("Title.fillColor") == "None");
  CHECK(standard->borderColor == "ByBlock");
  CHECK(standard->props.at("Title.borderColor") == "ByBlock");
  CHECK(standard->props.at("Title.borderWeight") == "ByBlock");
  CHECK(standard->props.at("Title.bordersVisible") == "1");

  // Header cell: height 0.18, Middle Center (5), ByBlock (0), no fill, ByBlock (-2) borders shown.
  CHECK(standard->headerTextStyleName == "Standard");
  CHECK(standard->headerTextHeightInches == Catch::Approx(0.18f).margin(1e-4f));
  CHECK(standard->props.at("Header.alignment") == "Middle Center");
  CHECK(standard->headerTextColor == "ByBlock");
  CHECK(standard->props.at("Header.fillColor") == "None");
  CHECK(standard->props.at("Header.borderColor") == "ByBlock");
  CHECK(standard->props.at("Header.borderWeight") == "ByBlock");
  CHECK(standard->props.at("Header.bordersVisible") == "1");
}

// PR #1873 review boundaries: true-color groups before ACI, tiny heights/margins without
// 6-decimal rounding to zero, and case-insensitive dictionary handle fallback.
TEST_CASE("DXF table style import handles color order, small scales, and handle case",
          "[dxf][libredwg][issue1858]") {
  ScratchDir dir("dxf-tablestyle-boundaries");
  const auto basePath = (dir.path / "base.dxf").string();
  const auto reorderedPath = (dir.path / "reordered.dxf").string();

  AppCommandState out;
  out.drawing.modelUnitsPerPlottedInch = 1.f;
  out.drawing.tableStyles = CadTableBuiltinStyles();
  CadTableStyle tiny;
  tiny.name = "BoundaryStyle";
  tiny.textHeightInches = 0.0000004f;
  tiny.titleTextHeightInches = 0.0000008f;
  tiny.headerTextHeightInches = 0.0000006f;
  tiny.props["Data.horizontalMargin"] = "0.0000004";
  tiny.props["Data.verticalMargin"] = "0.0000005";
  tiny.props["Data.textColor"] = "#123456";
  tiny.props["Data.fillColor"] = "#ABCDEF";
  tiny.props["Data.borderColor"] = "#345678";
  tiny.props["Data.borderWeight"] = "0.35 mm";
  out.drawing.tableStyles.push_back(tiny);

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(out, basePath.c_str(), log, /*asDxf=*/true));

  // Swap 62/420, 63/421, and 64/422 in the exported BoundaryStyle so true color precedes ACI.
  const auto swapPair = [](std::string& text, size_t from, const std::string& firstCode,
                           const std::string& secondCode) {
    const auto findCode = [&](size_t start, const std::string& code) -> size_t {
      for (size_t pos = start; (pos = text.find(code, pos)) != std::string::npos; pos += code.size()) {
        const bool lineStart = pos == 0 || text[pos - 1] == '\n';
        const size_t after = pos + code.size();
        const bool lineEnd = after < text.size() && (text[after] == '\r' || text[after] == '\n');
        if (lineStart && lineEnd) return pos;
      }
      return std::string::npos;
    };
    const size_t p1 = findCode(from, firstCode);
    REQUIRE(p1 != std::string::npos);
    const size_t v1End = text.find('\n', text.find('\n', p1) + 1) + 1;
    const size_t p2 = findCode(v1End, secondCode);
    REQUIRE(p2 == v1End);
    const size_t v2End = text.find('\n', text.find('\n', p2) + 1) + 1;
    const std::string block1 = text.substr(p1, v1End - p1);
    const std::string block2 = text.substr(p2, v2End - p2);
    text.replace(p1, v2End - p1, block2 + block1);
  };

  std::ifstream src(basePath, std::ios::binary);
  std::string content((std::istreambuf_iterator<char>(src)), std::istreambuf_iterator<char>());
  const size_t dictPos = content.find("BoundaryStyle");
  REQUIRE(dictPos != std::string::npos);
  const size_t acdbPos = content.find("BoundaryStyle", dictPos + 13);
  REQUIRE(acdbPos != std::string::npos);
  swapPair(content, acdbPos, " 62", "420");
  swapPair(content, acdbPos, " 63", "421");
  swapPair(content, acdbPos, " 64", "422");
  std::ofstream dst(reorderedPath, std::ios::binary);
  dst << content;
  dst.close();

  const auto verify = [](const CadTableStyle* s) {
    REQUIRE(s != nullptr);
    CHECK(s->dataTextColor == "#123456");
    CHECK(s->props.at("Data.textColor") == "#123456");
    CHECK(s->props.at("Data.fillColor") == "#ABCDEF");
    CHECK(s->gridLineColor == "#345678");
    CHECK(s->props.at("Data.borderColor") == "#345678");
    CHECK(s->props.at("Data.borderWeight") == "0.35 mm");
    CHECK(std::stod(s->props.at("Data.textHeight")) == Catch::Approx(4e-7).margin(1e-9));
    CHECK(std::stod(s->props.at("Data.horizontalMargin")) == Catch::Approx(4e-7).margin(1e-9));
    CHECK(std::stod(s->props.at("Data.verticalMargin")) == Catch::Approx(5e-7).margin(1e-9));
  };

  {
    INFO("ImportLibreCadFile DXF route");
    AppCommandState in;
    in.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE(ImportLibreCadFile(in, reorderedPath.c_str(), log, /*asDxf=*/true));
    verify(CadTableFindStyle(in.drawing.tableStyles, "BoundaryStyle"));
  }
  {
    INFO("ImportDxfFile route");
    AppCommandState in;
    in.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE(ImportDxfFile(in, reorderedPath.c_str(), log));
    verify(CadTableFindStyle(in.drawing.tableStyles, "BoundaryStyle"));
  }

  // Case-insensitive dictionary handle fallback when group 3 is empty (ab vs AB).
  const auto handleCasePath = (dir.path / "handle-case.dxf").string();
  std::ofstream hc(handleCasePath, std::ios::binary);
  hc << "  0\nSECTION\n  2\nENTITIES\n  0\nENDSEC\n"
        "  0\nSECTION\n  2\nOBJECTS\n"
        "  0\nDICTIONARY\n  5\n10\n100\nAcDbDictionary\n  3\nCaseStyle\n350\nab\n"
        "  0\nTABLESTYLE\n  5\nAB\n100\nAcDbTableStyle\n280\n0\n  3\n\n"
        " 70\n0\n 40\n0.06\n 41\n0.06\n280\n0\n281\n0\n"
        "  7\nStandard\n140\n0.2\n170\n5\n 62\n256\n 63\n7\n283\n0\n"
        "274\n35\n284\n1\n 64\n1\n"
        "  0\nENDSEC\n  0\nEOF\n";
  hc.close();
  AppCommandState inCase;
  inCase.drawing.modelUnitsPerPlottedInch = 1.f;
  REQUIRE(ImportDxfFile(inCase, handleCasePath.c_str(), log));
  const CadTableStyle* recovered = CadTableFindStyle(inCase.drawing.tableStyles, "CaseStyle");
  REQUIRE(recovered != nullptr);
  CHECK(recovered->textHeightInches == Catch::Approx(0.2f).margin(1e-4f));
  CHECK(recovered->props.at("Data.borderWeight") == "0.35 mm");
  CHECK(recovered->gridLineColor == "#FF0000");
}

// Issue #1857: AutoCAD's AUDIT rejected tilted MTEXT in GoSurvey-exported DWGs and could not repair
// it because the writer copied float (nx, ny, nz) directly into double-precision DWG extrusion,
// leaving |extrusion| off from 1.0 by ~2e-8 (outside AutoCAD's 1e-10 unit-vector tolerance).
TEST_CASE("DWG writes double-precision unit extrusions for tilted MTEXT and sibling entities",
          "[dwg][libredwg][issue1857]") {
  ScratchDir dir("dwg-tilted-mtext");
  const std::string dwgPath = (dir.path / "tilted.dwg").string();

  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;

  auto makeMtext = [](const char* name, float rot, float nx, float ny, float nz) {
    CadAnnotation a;
    a.kind = CadAnnotation::Kind::Mtext;
    a.text = name;
    a.plottedHeightInches = 1.f;
    a.insX = 16.f;
    a.insY = 12.f;
    a.insZ = 3.f;
    a.rotationRad = rot;
    a.nx = nx;
    a.ny = ny;
    a.nz = nz;
    a.mtextAttach = 1;
    a.boxMinX = 16.f;
    a.boxMaxX = 20.f;
    a.boxMinY = 9.f;
    a.boxMaxY = 12.f;
    return a;
  };
  auto pushAnn = [&](const CadAnnotation& a) {
    st.drawing.cadAnnotations.push_back(a);
    st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  };

  pushAnn(makeMtext("LEVEL", 0.f, 0.f, 0.f, 1.f));
  pushAnn(makeMtext("TILTED_345", 0.3f, 0.6f, 0.f, 0.8f));
  pushAnn(makeMtext("TILTED_DIAG", 0.7f, 0.57735027f, 0.57735027f, 0.57735027f));
  pushAnn(makeMtext("TILTED_UNNORM", 1.1f, 3.f, 4.f, 12.f));
  pushAnn(makeMtext("TILTED_ZERO_NORMAL", 0.2f, 0.f, 0.f, 0.f));

  CadAnnotation tiltedText;
  tiltedText.kind = CadAnnotation::Kind::Text;
  tiltedText.text = "TILTED_TEXT";
  tiltedText.plottedHeightInches = 1.f;
  tiltedText.insX = 5.f;
  tiltedText.insY = 6.f;
  tiltedText.insZ = 1.f;
  tiltedText.rotationRad = 0.4f;
  tiltedText.nx = 0.6f;
  tiltedText.ny = 0.f;
  tiltedText.nz = 0.8f;
  pushAnn(tiltedText);

  CadBlockDefinition blk;
  blk.name = "TiltedBlock";
  blk.content.cadAnnotations.push_back(makeMtext("BLOCK_MTEXT", 0.5f, 0.6f, 0.f, 0.8f));
  blk.content.cadAnnotationAttrs.push_back(EntityAttributes{});
  blk.content.cadAnnotations.push_back(tiltedText);
  blk.content.cadAnnotationAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(blk);

  CadBlockRef ref;
  ref.defName = "TiltedBlock";
  ref.xf.x = 10.0;
  ref.xf.y = 20.0;
  st.drawing.cadBlockRefs.push_back(ref);
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, dwgPath.c_str(), log, /*asDxf=*/false));

  struct Loaded {
    Dwg_Data data{};
    ~Loaded() { dwg_free(&data); }
  } loaded;
  REQUIRE(dwg_read_file(dwgPath.c_str(), &loaded.data) < DWG_ERR_CRITICAL);

  int mtextCount = 0;
  int textCount = 0;
  for (BITCODE_BL i = 0; i < loaded.data.num_objects; ++i) {
    const auto& obj = loaded.data.object[i];
    if (obj.tio.entity == nullptr) continue;
    if (obj.fixedtype == DWG_TYPE_MTEXT && obj.tio.entity->tio.MTEXT != nullptr) {
      ++mtextCount;
      const auto* m = obj.tio.entity->tio.MTEXT;
      const double extLen =
          std::sqrt(m->extrusion.x * m->extrusion.x + m->extrusion.y * m->extrusion.y + m->extrusion.z * m->extrusion.z);
      const double dirLen = std::sqrt(m->x_axis_dir.x * m->x_axis_dir.x + m->x_axis_dir.y * m->x_axis_dir.y +
                                      m->x_axis_dir.z * m->x_axis_dir.z);
      const double dot =
          m->x_axis_dir.x * m->extrusion.x + m->x_axis_dir.y * m->extrusion.y + m->x_axis_dir.z * m->extrusion.z;
      CHECK(extLen == Catch::Approx(1.0).epsilon(0.0).margin(1e-12));
      CHECK(dirLen == Catch::Approx(1.0).epsilon(0.0).margin(1e-12));
      CHECK(dot == Catch::Approx(0.0).epsilon(0.0).margin(1e-12));
    } else if (obj.fixedtype == DWG_TYPE_TEXT && obj.tio.entity->tio.TEXT != nullptr) {
      ++textCount;
      const auto* t = obj.tio.entity->tio.TEXT;
      const double extLen =
          std::sqrt(t->extrusion.x * t->extrusion.x + t->extrusion.y * t->extrusion.y + t->extrusion.z * t->extrusion.z);
      CHECK(extLen == Catch::Approx(1.0).epsilon(0.0).margin(1e-12));
    }
  }
  CHECK(mtextCount == 6);  // 5 in model space + 1 in TiltedBlock
  CHECK(textCount == 2);   // 1 in model space + 1 in TiltedBlock

  // GoSurvey still round-trips the tilted MTEXT cleanly.
  AppCommandState back;
  back.drawing.modelUnitsPerPlottedInch = 1.f;
  REQUIRE(ImportLibreCadFile(back, dwgPath.c_str(), log, /*asDxf=*/false));
  const auto it = std::find_if(back.drawing.cadAnnotations.begin(), back.drawing.cadAnnotations.end(),
                               [](const CadAnnotation& a) { return a.text.find("TILTED_345") != std::string::npos; });
  REQUIRE(it != back.drawing.cadAnnotations.end());
  CHECK(it->nx == Catch::Approx(0.6f).epsilon(0.0).margin(1e-5f));
  CHECK(it->ny == Catch::Approx(0.0f).epsilon(0.0).margin(1e-5f));
  CHECK(it->nz == Catch::Approx(0.8f).epsilon(0.0).margin(1e-5f));
  CHECK(it->rotationRad == Catch::Approx(0.3f).epsilon(0.0).margin(1e-5f));
}
