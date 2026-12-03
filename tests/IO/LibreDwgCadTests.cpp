#include "DxfIo.hpp"
#include "DxfColors.hpp"
#include "DwgIo.hpp"
#include "LibreDwgCivil.hpp"
#include "GsIo.hpp"
#include "LibreDwg.hpp"
#include "LibreDwgCad.hpp"
#include "font/ShxFont.hpp"
#include "LibreDwgAnnotContext.hpp"
#include "LibreDwgMaterial.hpp"
#include "LibreDwgLights.hpp"
#include "TextStyle.hpp"

#include "CadCommands.hpp"
#include "CadCoordinateFrame.hpp"
#include "ConvertDrawing.hpp"
#include <GoSurvey/Document/EntityKindOps.hpp>
#include <GoSurvey/Document/HatchGeom.hpp>
#include <GoSurvey/Document/EntityKindEdit.hpp>
#include "CadField.hpp"
#include "CadDimStroke.hpp"
#include "CadRubberPreview.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "io/src/SurveyCsv.hpp"
#include <GoSurvey/Math/ucs.hpp>
#include "io/src/AcisSatParser.hpp"
#include <GoSurvey/Geometry/brep.hpp>
#include "GoSurvey/Document/cadpiperun.hpp"
#include <GoSurvey/Geometry/spline.hpp>
#include "io/src/RasterImage.hpp"

#include "SolidMeasure.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#if defined(__cplusplus) && !defined(restrict)
#define restrict
#endif
extern "C" {
#include <dwg.h>
#include <dwg_api.h>

void dwg_free_eed(Dwg_Object* obj);
extern "C" void dwg_resolve_objectrefs_silent(Dwg_Data* dwg);
}

namespace {

struct ScratchDir {
  std::filesystem::path path;
  explicit ScratchDir(const char* tag) {
    static int counter = 0;
    path = std::filesystem::temp_directory_path() /
           ("gosurvey-cadio-" + std::string(tag) + "-" + std::to_string(++counter));
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    std::filesystem::create_directories(path, ec);
  }
  ~ScratchDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

void OneLine(AppCommandState& st) {
  st.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  st.drawing.userLineAttrs = {EntityAttributes{}};
}

bool LogContains(const std::vector<std::string>& log, std::string_view needle) {
  for (const std::string& line : log) {
    if (line.find(needle) != std::string::npos)
      return true;
  }
  return false;
}

bool EedCode0Equals(const Dwg_Eed_Data* data, const char* literal) {
  if (data == nullptr || data->code != 0 || literal == nullptr)
    return false;
  std::string s;
  if (data->u.eed_0.is_tu != 0)
    s = libredwgcad_detail::DecodeDwgString(data->u.eed_0.string, true);
  else {
    const unsigned short len = data->u.eed_0.length;
    if (len == 0)
      return false;
    s.assign(reinterpret_cast<const char*>(data->u.eed_0.string), len);
  }
  return s == literal;
}

void StripGosurveyAnnotativeEed(Dwg_Data& dwg) {
  const BITCODE_H app = dwg_find_tablehandle(&dwg, "GOSURVEY", "APPID");
  if (app == nullptr)
    return;
  const BITCODE_RLL gosRef = app->absolute_ref;
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    Dwg_Object& obj = dwg.object[oi];
    if (obj.supertype != DWG_SUPERTYPE_ENTITY || obj.tio.entity == nullptr)
      continue;
    Dwg_Object_Entity* ent = obj.tio.entity;
    if (ent->eed == nullptr || ent->num_eed == 0)
      continue;
    if (ent->eed[0].handle.value != gosRef)
      continue;
    if (!EedCode0Equals(ent->eed[0].data, "annotative"))
      continue;
    free(ent->eed[0].data);
    ent->eed[0].data = nullptr;
    if (ent->num_eed == 1) {
      free(ent->eed);
      ent->eed = nullptr;
      ent->num_eed = 0;
      continue;
    }
    for (BITCODE_BL i = 1; i < ent->num_eed; ++i)
      ent->eed[i - 1] = ent->eed[i];
    ent->num_eed -= 1;
  }
}

void StripEntityEed(Dwg_Object* obj) {
  if (obj == nullptr || obj->supertype != DWG_SUPERTYPE_ENTITY || obj->tio.entity == nullptr ||
      obj->tio.entity->eed == nullptr)
    return;
  dwg_free_eed(obj);
}

bool DwgHasAcadAnnotativeDataEed(const Dwg_Data& dwg) {
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    const Dwg_Object& obj = dwg.object[oi];
    if (obj.supertype != DWG_SUPERTYPE_ENTITY || obj.tio.entity == nullptr)
      continue;
    const Dwg_Object_Entity* ent = obj.tio.entity;
    if (ent->eed == nullptr)
      continue;
    for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
      if (EedCode0Equals(ent->eed[i].data, "AnnotativeData"))
        return true;
    }
  }
  return false;
}


}  // namespace

TEST_CASE("LibreDWG DXF round-trips a model-space LINE", "[dxf][libredwg]") {
  ScratchDir dir("dxf");
  const auto p = (dir.path / "line.dxf").string();
  AppCommandState st;
  OneLine(st);
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userLinesFlat.size() == 6);
  REQUIRE(in.drawing.userLinesFlat[3] == Catch::Approx(10.f).margin(0.05f));
}

TEST_CASE("LibreDWG DWG round-trips a model-space LINE", "[dwg][libredwg]") {
  ScratchDir dir("dwg");
  const auto p = (dir.path / "line.dwg").string();
  AppCommandState st;
  OneLine(st);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  REQUIRE(DwgVersionName(p.c_str()) == "AutoCAD 2018");
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userLinesFlat.size() == 6);
  REQUIRE(in.drawing.userLinesFlat[3] == Catch::Approx(10.f).margin(0.05f));
}

TEST_CASE("Duplicated layouts and viewport controls persist through DWG and DXF (REQ-489, REQ-482)",
          "[req489][req482][dwg][dxf][libredwg]") {
  for (const bool dxf : {true, false}) {
    INFO("format: " << (dxf ? "DXF" : "DWG"));
    ScratchDir dir(dxf ? "layout-copy-dxf" : "layout-copy-dwg");
    const auto path = (dir.path / (dxf ? "copy.dxf" : "copy.dwg")).string();
    AppCommandState state;
    PaperLayout source;
    source.name = "Issued Sheet";
    source.portraitWidthIn = 18.f;
    source.portraitHeightIn = 24.f;
    source.landscape = true;
    source.paperLines = {1.f, 2.f, 0.f, 8.f, 2.f, 0.f};
    source.paperLineAttrs.resize(1);
    Viewport viewport;
    viewport.modelCenterX = 42.0;
    viewport.scaleModelPerPaperIn = 100.f;
    viewport.on = false;
    viewport.locked = true;
    viewport.hidePlot = true;
    source.viewports.push_back(viewport);
    state.drawing.paperLayouts.push_back(source);
    PaperLayout current;
    current.name = "Current Sheet";
    state.drawing.paperLayouts.push_back(current);
    state.activeSpaceIndex = 1;
    std::vector<std::string> log;
    REQUIRE(CopyPaperLayout(state, 0, {}, log) == 2);
    REQUIRE(state.activeSpaceIndex == 1);

    REQUIRE((dxf ? ExportDxfFile(state, path.c_str(), log) : ExportDwgFile(state, path.c_str(), log)));
    BITCODE_BL rawViewportFlags = 0;
    if (!dxf) {
      Dwg_Data raw{};
      REQUIRE(dwg_read_file(path.c_str(), &raw) == 0);
      for (BITCODE_BL i = 0; i < raw.num_objects; ++i) {
        Dwg_Object* object = &raw.object[i];
        if (object->fixedtype == DWG_TYPE_VIEWPORT && object->tio.entity != nullptr &&
            object->tio.entity->tio.VIEWPORT != nullptr) {
          rawViewportFlags = object->tio.entity->tio.VIEWPORT->status_flag;
          break;
        }
      }
      dwg_free(&raw);
    }
    AppCommandState loaded;
    REQUIRE((dxf ? ImportDxfFile(loaded, path.c_str(), log) : ImportDwgFile(loaded, path.c_str(), log)));
    const auto found = std::find_if(loaded.drawing.paperLayouts.begin(), loaded.drawing.paperLayouts.end(),
                                    [](const PaperLayout& layout) { return layout.name == "Issued Sheet (2)"; });
    REQUIRE(found != loaded.drawing.paperLayouts.end());
    CHECK(found->sheetWidthIn() == Catch::Approx(source.sheetWidthIn()).margin(0.01));
    CHECK(found->sheetHeightIn() == Catch::Approx(source.sheetHeightIn()).margin(0.01));
    REQUIRE(found->paperLines.size() == source.paperLines.size());
    REQUIRE(found->viewports.size() == 1);
    CHECK(found->viewports[0].modelCenterX == Catch::Approx(42.0).margin(1e-6));
    if (!dxf) {
      CHECK((rawViewportFlags & 16384) != 0);
      CHECK((rawViewportFlags & 2048) != 0);
    }
    CHECK_FALSE(found->viewports[0].on);
    CHECK(found->viewports[0].locked);
    CHECK(found->viewports[0].hidePlot);
  }
}

TEST_CASE("Plot-style values and Page Setup table reference persist in the drawing payload (REQ-485)",
          "[gsio][req485]") {
  AppCommandState source;
  source.drawing.userLinesFlat = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f};
  EntityAttributes attr;
  attr.plotStyleName = "Heavy Ink";
  source.drawing.userLineAttrs.push_back(attr);
  CadLayerRow layer;
  layer.name = "0";
  layer.plotStyleName = "Sheet Notes";
  source.drawing.drawingLayerTable = {layer};
  PaperLayout layout;
  layout.name = "Sheet";
  layout.plotStyleTablePath = "C:/plot styles/issue.ctb";
  source.drawing.paperLayouts.push_back(layout);
  PageSetup setup;
  setup.name = "Issue setup";
  setup.plotStyleTablePath = "C:/plot styles/issue.stb";
  source.drawing.savedPageSetups.push_back(setup);

  AppCommandState loaded;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, SerializeGoSurveyJson(source), log));
  REQUIRE(loaded.drawing.userLineAttrs.size() == 1);
  CHECK(loaded.drawing.userLineAttrs[0].plotStyleName == "Heavy Ink");
  REQUIRE(loaded.drawing.drawingLayerTable.size() == 1);
  CHECK(loaded.drawing.drawingLayerTable[0].plotStyleName == "Sheet Notes");
  REQUIRE(loaded.drawing.paperLayouts.size() == 1);
  CHECK(loaded.drawing.paperLayouts[0].plotStyleTablePath == source.drawing.paperLayouts[0].plotStyleTablePath);
  REQUIRE(loaded.drawing.savedPageSetups.size() == 1);
  CHECK(loaded.drawing.savedPageSetups[0].plotStyleTablePath == setup.plotStyleTablePath);
}

TEST_CASE("STB style assignments round-trip in DWG and DXF (REQ-485)", "[libredwg][dxf][dwg][req485]") {
  ScratchDir dir("req485-stb-roundtrip");
  for (const bool asDxf : {false, true}) {
    AppCommandState source;
    source.drawing.drawingLayerTable = DefaultDrawingLayerTable();
    source.drawing.drawingLayerTable.front().plotStyleName = "Sheet Notes";
    source.drawing.userLinesFlat = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 1.f, 1.f, 0.f};
    EntityAttributes explicitStyle;
    explicitStyle.plotStyleName = "Heavy Ink";
    explicitStyle.layer = "0";
    EntityAttributes byLayer;
    byLayer.plotStyleName = "ByLayer";
    byLayer.layer = "0";
    source.drawing.userLineAttrs = {explicitStyle, byLayer};
    const auto path = dir.path / (asDxf ? "styles.dxf" : "styles.dwg");
    std::vector<std::string> log;
    REQUIRE((asDxf ? ExportDxfFile(source, path.string().c_str(), log)
                   : ExportDwgFile(source, path.string().c_str(), log)));
    AppCommandState loaded;
    REQUIRE((asDxf ? ImportDxfFile(loaded, path.string().c_str(), log)
                   : ImportDwgFile(loaded, path.string().c_str(), log)));
    CAPTURE(asDxf);
    REQUIRE(loaded.drawing.userLineAttrs.size() == 2);
    CHECK(loaded.drawing.userLineAttrs[0].plotStyleName == "Heavy Ink");
    CHECK(loaded.drawing.userLineAttrs[1].plotStyleName == "ByLayer");
    const auto layer = std::find_if(loaded.drawing.drawingLayerTable.begin(), loaded.drawing.drawingLayerTable.end(),
                                    [](const CadLayerRow& row) { return row.name == "0"; });
    REQUIRE(layer != loaded.drawing.drawingLayerTable.end());
    CHECK(layer->plotStyleName == "Sheet Notes");
  }
}

TEST_CASE("DXF round-trips an open fit SPLINE", "[dxf][libredwg][req443]") {
  ScratchDir dir("dxf-spline");
  const auto p = (dir.path / "spline.dxf").string();
  AppCommandState st;
  spline::Spline spline;
  REQUIRE(spline::MakeFit({{0, 0, 0}, {3, 4, 1}, {7, 2, 2}, {10, 0, 3}}, false, &spline, nullptr));
  st.drawing.cadSplines.push_back(spline);
  st.drawing.cadSplineAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));

  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadSplines.size() == 1);
  const auto& loaded = in.drawing.cadSplines.front();
  CHECK(loaded.degree == 3);
  CHECK(loaded.isFit());
  REQUIRE(loaded.fit.size() == spline.fit.size());
  for (std::size_t i = 0; i < spline.fit.size(); ++i) {
    CHECK(loaded.fit[i].x == Catch::Approx(spline.fit[i].x).margin(1e-6));
    CHECK(loaded.fit[i].y == Catch::Approx(spline.fit[i].y).margin(1e-6));
    CHECK(loaded.fit[i].z == Catch::Approx(spline.fit[i].z).margin(1e-6));
  }
  CHECK(spline::Length(loaded) == Catch::Approx(spline::Length(spline)).margin(1e-5));
}

TEST_CASE("DWG round-trips a closed CV SPLINE", "[dwg][libredwg][req443]") {
  ScratchDir dir("dwg-spline");
  const auto p = (dir.path / "spline.dwg").string();
  AppCommandState st;
  spline::Spline spline;
  REQUIRE(spline::MakeControl({{0, 0, 0}, {8, 0, 1}, {10, 7, 2}, {2, 10, 1}}, true, &spline, nullptr));
  st.drawing.cadSplines.push_back(spline);
  st.drawing.cadSplineAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadSplines.size() == 1);
  const auto& loaded = in.drawing.cadSplines.front();
  CHECK(loaded.degree == 3);
  CHECK(loaded.periodic);
  CHECK_FALSE(loaded.isFit());
  CHECK(loaded.ctrl.size() == spline.ctrl.size());
  CHECK(spline::Length(loaded) == Catch::Approx(spline::Length(spline)).margin(1e-3));
}

// Issue #600: full export path respects dwgExportVersion (LibreDWG body only — no trailer).
namespace {

int CountDwg3DSolids(const char* pathUtf8) {
  Dwg_Data dwg{};
  if (dwg_read_file(pathUtf8, &dwg) != 0) {
    dwg_free(&dwg);
    return -1;
  }
  int n = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].type == DWG_TYPE__3DSOLID)
      ++n;
  }
  dwg_free(&dwg);
  return n;
}

int CountDwgFixedType(const char* pathUtf8, enum DWG_OBJECT_TYPE ty) {
  Dwg_Data dwg{};
  if (dwg_read_file(pathUtf8, &dwg) >= DWG_ERR_CRITICAL) {
    dwg_free(&dwg);
    return -1;
  }
  int n = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype == ty)
      ++n;
  }
  dwg_free(&dwg);
  return n;
}

int CountDwgMultileaders(const char* pathUtf8) {
  return CountDwgFixedType(pathUtf8, DWG_TYPE_MULTILEADER);
}

TEST_CASE("Modified dimension and text settings are native DWG fields", "[dwg][libredwg][req478][styles]") {
  ScratchDir dir("dwg-style-settings");
  const auto file = (dir.path / "styles.dwg").string();
  AppCommandState state;
  DimensionStyle dimension;
  dimension.name = "Modified";
  dimension.props = {{"suppressExt1", "1"}, {"suppressDim2", "1"}, {"offsetFromOrigin", "0.2"},
      {"extendBeyondDimLines", "0.3"}, {"altEnabled", "1"}, {"altMultiplier", "12"},
      {"tolMethod", "Deviation"}, {"tolUpper", "0.15"}, {"tolLower", "0.05"}, {"textOffset", "0.12"}};
  state.drawing.dimensionStyles = {dimension}; state.drawing.activeDimensionStyle = dimension;
  TextStyle text; text.name = "Mirrored"; text.fontFamily = "romans.shx"; text.heightInches = 0;
  text.props = {{"backwards", "1"}, {"upsideDown", "1"}, {"vertical", "1"},
      {"useBigFont", "1"}, {"bigFont", "bigfont.shx"}};
  state.drawing.textStyles.push_back(text);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(state, file.c_str(), log));
  Dwg_Data dwg{}; REQUIRE(dwg_read_file(file.c_str(), &dwg) == 0);
  auto dimHandle = dwg_find_tablehandle(&dwg, "Modified", "DIMSTYLE"); REQUIRE(dimHandle);
  const auto* dim = dwg_resolve_handle_silent(&dwg, dimHandle->absolute_ref)->tio.object->tio.DIMSTYLE;
  REQUIRE(dim);
  CHECK(dim->DIMSE1 == 1); CHECK(dim->DIMSD2 == 1);
  CHECK(dim->DIMEXO == Catch::Approx(10)); CHECK(dim->DIMEXE == Catch::Approx(15));
  CHECK(dim->DIMALT == 1); CHECK(dim->DIMALTF == Catch::Approx(12));
  CHECK(dim->DIMTOL == 1); CHECK(dim->DIMTP == Catch::Approx(.15)); CHECK(dim->DIMTM == Catch::Approx(.05));
  CHECK(dim->DIMGAP == Catch::Approx(6));
  auto textHandle = dwg_find_tablehandle(&dwg, "Mirrored", "STYLE"); REQUIRE(textHandle);
  const auto* native = dwg_resolve_handle_silent(&dwg, textHandle->absolute_ref)->tio.object->tio.STYLE;
  REQUIRE(native); CHECK(native->generation == 6); CHECK(native->is_vertical == 1);
  CHECK(native->text_size == Catch::Approx(0));
  dwg_free(&dwg);
}

TEST_CASE("Imported annotative styles retain paper heights independently of drawing scale", "[dwg][libredwg][req478][styles]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, (std::string(GOSURVEY_SAMPLES_DIR) + "/rapides-substation-civil3d-pointtables.dwg").c_str(), log, false));
  const auto* dimension = DimensionStyles::Find(state.drawing.dimensionStyles, "LEE-STANDARD");
  REQUIRE(dimension);
  CHECK(dimension->props.at("annotative") == "1");
  CHECK(dimension->textSizeInches == Catch::Approx(.08));
  CHECK(dimension->arrowSizeInches == Catch::Approx(.08));
  CHECK(dimension->props.at("dimLineWeight") == "ByLayer");
  CHECK(dimension->props.at("extLineWeight") == "ByBlock");
  const auto* text = TextStyles::Find(state.drawing.textStyles, "pnts"); REQUIRE(text);
  CHECK(text->props.at("annotative") == "1");
  CHECK(text->heightInches == Catch::Approx(.06));
  const auto* leader = MultileaderStyles::Find(state.drawing.multileaderStyles, "l60s Sline"); REQUIRE(leader);
  CHECK(leader->annotativeDefault);
  CHECK(leader->textSizeInches == Catch::Approx(.06));
}

TEST_CASE("Native TABLESTYLE carries all three independently editable cell styles", "[dwg][libredwg][req478][styles][table-style]") {
  ScratchDir dir("dwg-table-styles");
  const auto file = (dir.path / "table-styles.dwg").string();
  AppCommandState state;
  state.dwgExportVersion = DwgSaveVersion::R2018;
  CadTableStyle style;
  style.name = "Survey Schedule";
  style.textHeightInches = .14f;
  style.headerTextHeightInches = .18f;
  style.titleTextHeightInches = .24f;
  style.props = {{"Data.horizontalMargin", "0.2"}, {"Data.bordersVisible", "0"},
      {"Title.fillColor", "Yellow"}, {"Header.alignment", "Bottom Right"}};
  state.drawing.tableStyles.push_back(style);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(state, file.c_str(), log));
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(file.c_str(), &drawing) == 0);
  const auto reference = dwg_find_tablehandle(&drawing, "Survey Schedule", "TABLESTYLE");
  REQUIRE(reference);
  const auto* object = dwg_resolve_handle_silent(&drawing, reference->absolute_ref);
  REQUIRE(object);
  const auto* record = object->tio.object->tio.TABLESTYLE;
  REQUIRE(record); REQUIRE(record->overrides); REQUIRE(record->numoverrides == 3);
  CHECK(record->overrides[0].id == 1);
  CHECK(record->overrides[1].id == 2);
  CHECK(record->overrides[2].id == 3);
  CHECK(record->overrides[0].cellstyle.content_format.text_height == Catch::Approx(12));
  CHECK(record->overrides[1].cellstyle.content_format.text_height == Catch::Approx(9));
  CHECK(record->overrides[2].cellstyle.content_format.text_height == Catch::Approx(7));
  CHECK(record->overrides[1].cellstyle.content_format.cell_alignment == 9);
  CHECK(record->overrides[2].cellstyle.horiz_margin == Catch::Approx(10));
  REQUIRE(record->overrides[2].cellstyle.borders);
  CHECK(record->overrides[2].cellstyle.borders[0].visible == 1);
  dwg_free(&drawing);
  AppCommandState imported;
  REQUIRE(ImportLibreCadFile(imported, file.c_str(), log, false));
  const auto* loaded = CadTableFindStyle(imported.drawing.tableStyles, style.name);
  REQUIRE(loaded);
  CHECK(loaded->textHeightInches == Catch::Approx(.14));
  CHECK(loaded->headerTextHeightInches == Catch::Approx(.18));
  CHECK(loaded->titleTextHeightInches == Catch::Approx(.24));
  CHECK(loaded->props.at("Data.bordersVisible") == "0");
  CHECK(loaded->props.at("Header.alignment") == "Bottom Right");
}

TEST_CASE("DWG multileaders reference named MLEADERSTYLE records", "[dwg][libredwg][req478][mleader-style]") {
  ScratchDir dir("dwg-mleader-style");
  const auto p = (dir.path / "mleader-style.dwg").string();
  AppCommandState st;
  MultileaderStyle style = MultileaderStyles::Default();
  style.name = "Site Callout";
  style.textSizeInches = 0.16f;
  style.arrowSizeInches = 0.18f;
  style.landingGapInches = 0.07f;
  style.props = {{"leaderType", "Spline"}, {"landingLength", "0.75"},
                 {"defaultText", "Survey note"}, {"textFrame", "1"}, {"maxPoints", "4"}};
  st.drawing.multileaderStyles = {MultileaderStyles::Default(), style};
  st.drawing.activeMultileaderStyle = style;
  CadMultileader ml;
  ml.styleName = style.name;
  ml.pathXyz = {1.f, 2.f, 0.f, 5.f, 6.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.text = "Test callout";
  ml.label.insX = 5.f;
  ml.label.insY = 6.f;
  ml.label.plottedHeightInches = style.textSizeInches;
  ml.label.boxMinX = 5.f;
  ml.label.boxMinY = 5.f;
  ml.label.boxMaxX = 20.f;
  ml.label.boxMaxY = 7.f;
  st.drawing.cadMultileaders.push_back(ml);
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  BITCODE_H styleRef = dwg_find_tablehandle(&dwg, "Site Callout", "MLEADERSTYLE");
  REQUIRE(styleRef != nullptr);
  Dwg_Object* styleObject = dwg_resolve_handle_silent(&dwg, styleRef->absolute_ref);
  REQUIRE(styleObject != nullptr);
  REQUIRE(styleObject->fixedtype == DWG_TYPE_MLEADERSTYLE);
  REQUIRE(styleObject->tio.object != nullptr);
  const Dwg_Object_MLEADERSTYLE* nativeStyle = styleObject->tio.object->tio.MLEADERSTYLE;
  REQUIRE(nativeStyle != nullptr);
  CHECK(nativeStyle->text_height == Catch::Approx(8.0));
  CHECK(nativeStyle->arrow_head_size == Catch::Approx(9.0));
  CHECK(nativeStyle->landing_gap == Catch::Approx(3.5));
  CHECK(nativeStyle->type == 2);
  CHECK(nativeStyle->landing_dist == Catch::Approx(37.5));
  CHECK(nativeStyle->has_text_frame == 1);
  CHECK(nativeStyle->max_points == 4);
  int referenced = 0;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    Dwg_Object* object = &dwg.object[i];
    if (object->fixedtype != DWG_TYPE_MULTILEADER || object->tio.entity == nullptr ||
        object->tio.entity->tio.MULTILEADER == nullptr)
      continue;
    const Dwg_Entity_MULTILEADER* entity = object->tio.entity->tio.MULTILEADER;
    if (entity->mleaderstyle != nullptr && entity->mleaderstyle->absolute_ref == styleRef->absolute_ref)
      ++referenced;
  }
  CHECK(referenced == 1);
  dwg_free(&dwg);
}

}  // namespace

TEST_CASE("ExportDwgFile writes a CYLINDER recipe cadSolid as 3DSOLID (issue #612)",
          "[dwg][libredwg][issue612]") {
  ScratchDir dir("dwg-solid-cylinder");
  const auto p = (dir.path / "cyl.dwg").string();
  AppCommandState st;
  brep::Solid s;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::MakeCylinder(ucs::Ucs{}, 2.0, 8.0, &s, &why));
  st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(s)));
  st.drawing.cadSolidAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  REQUIRE(CountDwg3DSolids(p.c_str()) == 1);
}

TEST_CASE("ExportDwgFile writes a BOX cadSolid as 3DSOLID (issue #612)", "[dwg][libredwg][issue612]") {
  ScratchDir dir("dwg-solid-box");
  const auto p = (dir.path / "box.dwg").string();
  AppCommandState st;
  brep::Solid s;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::MakeBox(ucs::Ucs{}, 4.0, 5.0, 6.0, &s, &why));
  st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(s)));
  st.drawing.cadSolidAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  REQUIRE(CountDwg3DSolids(p.c_str()) == 1);
}

TEST_CASE("ExportDwgFile writes a straight pipe run as 3DSOLID (issue #612)", "[dwg][libredwg][issue612]") {
  ScratchDir dir("dwg-pipe-run");
  const auto p = (dir.path / "pipe.dwg").string();
  AppCommandState st;
  CadPipeRun run;
  run.nominalSize = "4in";
  run.vertsXyz = {0.f, 0.f, 0.f, 20.f, 0.f, 0.f};
  st.drawing.cadPipeRuns.push_back(std::move(run));
  st.drawing.cadPipeRunAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  REQUIRE(CountDwg3DSolids(p.c_str()) >= 1);
}

namespace {

std::shared_ptr<const CadMesh> MakeUnitSquareMesh() {
  auto m = std::make_shared<CadMesh>();
  m->sourceName = "test";
  m->vertsXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f, 10.f, 10.f, 0.f, 0.f, 10.f, 0.f};
  m->indices = {0, 1, 2, 0, 2, 3};
  CadMeshPart part;
  part.indexBegin = 0;
  part.indexCount = 6;
  m->parts.push_back(part);
  return m;
}

CadSurface MakeUnitSquareSurface() {
  CadSurface s;
  s.name = "T1";
  auto tin = std::make_shared<CadTin>();
  tin->vertsXyz = {0.0, 0.0, 0.0, 10.0, 0.0, 0.0, 10.0, 10.0, 0.0, 0.0, 10.0, 0.0};
  tin->indices = {0, 1, 2, 0, 2, 3};
  s.tin = std::move(tin);
  return s;
}

int CountDwgPolylinePface(const char* path) {
  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  if (dwg_read_file(path, &dwg) >= DWG_ERR_CRITICAL) {
    dwg_free(&dwg);
    return -1;
  }
  int n = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].type == DWG_TYPE_POLYLINE_PFACE)
      ++n;
  }
  dwg_free(&dwg);
  return n;
}

int CountDwgEntities(Dwg_Object_Type ty, const char* path) {
  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  if (dwg_read_file(path, &dwg) >= DWG_ERR_CRITICAL) {
    dwg_free(&dwg);
    return -1;
  }
  int n = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype == ty)
      ++n;
  }
  dwg_free(&dwg);
  return n;
}

}  // namespace

TEST_CASE("ExportDwgFile writes a CadMesh as POLYLINE_PFACE (issue #611)", "[dwg][libredwg][issue611]") {
  ScratchDir dir("dwg-mesh-export");
  const auto p = (dir.path / "mesh.dwg").string();
  AppCommandState st;
  st.drawing.cadMeshes.push_back(MakeUnitSquareMesh());
  st.drawing.cadMeshAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  REQUIRE(CountDwgPolylinePface(p.c_str()) == 1);
}

TEST_CASE("ExportDwgFile writes a built TIN surface as POLYLINE_PFACE (issue #611)",
          "[dwg][libredwg][issue611]") {
  ScratchDir dir("dwg-tin-export");
  const auto p = (dir.path / "tin.dwg").string();
  AppCommandState st;
  st.drawing.cadSurfaces.push_back(MakeUnitSquareSurface());
  st.drawing.cadSurfaceAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  REQUIRE(CountDwgPolylinePface(p.c_str()) == 1);
}

TEST_CASE("ExportDwgFile survives repeated save with two TIN surfaces (issue #663)",
          "[dwg][libredwg][issue663]") {
  ScratchDir dir("dwg-two-tin-stress");
  const auto p = (dir.path / "two.dwg").string();
  const std::filesystem::path demo =
      std::filesystem::path(GOSURVEY_SAMPLES_DIR) / "surface-demo.dwg";
  REQUIRE(std::filesystem::exists(demo));
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, demo.u8string().c_str(), log));
  INFO("imported, creating first surface");
  REQUIRE(CreateSurfaceFromPointGroups(st, "Test EG", {"Existing Ground"}, log) >= 0);
  EnsureEntityIds(st);
  RefreshSurfaceDisplayGeometry(st);
  REQUIRE(CreateSurfaceFromPointGroups(st, "Second", {"Ground + Curb"}, log) >= 0);
  EnsureEntityIds(st);
  REQUIRE(st.drawing.cadSurfaces.size() >= 2);
  REQUIRE(st.drawing.cadSurfaceAttrs.size() >= 2);
  REQUIRE(st.drawing.cadSurfaceAttrs[0].id != 0);
  REQUIRE(st.drawing.cadSurfaceAttrs[1].id != 0);
  REQUIRE(st.drawing.cadSurfaceAttrs[0].id != st.drawing.cadSurfaceAttrs[1].id);
  REQUIRE(st.drawing.cadSurfaces[0].tin != nullptr);
  REQUIRE(st.drawing.cadSurfaces[1].tin != nullptr);
  REQUIRE_FALSE(st.drawing.surfaceStyles.empty());
  st.drawing.surfaceStyles.front().triangles.visible = true;
  RefreshSurfaceDisplayGeometry(st);
  const size_t fullTriangleEdges = st.surfaceDisplayCache[0].triangleEdges.size();
  const size_t authoritativeFaces = st.drawing.cadSurfaces[0].tin->indices.size();
  st.drawing.cadSurfaces[0].reducedDisplayLod = true;
  RefreshSurfaceDisplayGeometry(st);
  CHECK(st.surfaceDisplayCache[0].triangleEdges.size() < fullTriangleEdges);
  CHECK(st.drawing.cadSurfaces[0].tin->indices.size() == authoritativeFaces);
  st.drawing.cadSurfaces[0].reducedDisplayLod = false;
  RefreshSurfaceDisplayGeometry(st);
  for (int i = 0; i < 100; ++i) {
    CAPTURE(i);
    RefreshSurfaceDisplayGeometry(st);
    REQUIRE(ExportDwgFile(st, p.c_str(), log));
  }
  // First surface stays POLYLINE_PFACE; the second uses 3DFACE (LibreDWG issue #663 workaround).
  REQUIRE(CountDwgPolylinePface(p.c_str()) >= 1);
}

TEST_CASE("DWG export loss summary omits exportable mesh and TIN (issue #611 / #614)",
          "[dwg][libredwg][issue611][issue614]") {
  AppCommandState st;
  OneLine(st);
  st.drawing.cadMeshes.push_back(MakeUnitSquareMesh());
  st.drawing.cadSurfaces.push_back(MakeUnitSquareSurface());
  const std::vector<DwgExportLoss> losses = ComputeDwgExportLosses(st);
  for (const DwgExportLoss& l : losses) {
    CHECK(l.label.find("mesh") == std::string::npos);
    CHECK(l.label.find("TIN surface") == std::string::npos);
  }
}

TEST_CASE("ExportDwgFile mesh round-trips through import (issue #611)", "[dwg][libredwg][issue611]") {
  ScratchDir dir("dwg-mesh-roundtrip");
  const auto p = (dir.path / "mesh.dwg").string();
  AppCommandState st;
  st.drawing.cadMeshes.push_back(MakeUnitSquareMesh());
  st.drawing.cadMeshAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState loaded;
  REQUIRE(ImportDwgFile(loaded, p.c_str(), log));
  REQUIRE(loaded.drawing.cadMeshes.size() >= 1);
  CHECK(loaded.drawing.cadMeshes[0]->triangleCount() == 2);
  CHECK(loaded.drawing.cadMeshes[0]->vertexCount() == 4);
}

TEST_CASE("ExportDwgFile writes an L-shaped pipe run as 3DSOLID (issue #612)", "[dwg][libredwg][issue612]") {
  ScratchDir dir("dwg-pipe-elbow");
  const auto p = (dir.path / "elbow.dwg").string();
  AppCommandState st;
  CadPipeRun run;
  run.nominalSize = "4in";
  run.vertsXyz = {0.f, 0.f, 0.f, 20.f, 0.f, 0.f, 20.f, 15.f, 0.f};
  st.drawing.cadPipeRuns.push_back(std::move(run));
  st.drawing.cadPipeRunAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  REQUIRE(CountDwg3DSolids(p.c_str()) >= 1);
}

TEST_CASE("R2004 DWG export writes native FIELD and FIELDLIST for GoSurvey area field (issue #617)",
          "[dwg][libredwg][issue617][req368]") {
  ScratchDir dir("dwg-field-native");
  const auto p = (dir.path / "area-field.dwg").string();
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 4};
  st.drawing.userPolylineClosed = {1};
  st.drawing.userPolylineVerts = {0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0};
  st.drawing.userPolylineAttrs = {EntityAttributes{}};
  st.drawing.userPolylineAttrs[0].id = 99;
  CadAnnotation ann;
  ann.kind = CadAnnotation::Kind::Mtext;
  ann.boxMinX = 0.f;
  ann.boxMaxX = 5.f;
  ann.boxMinY = 0.f;
  ann.boxMaxY = 2.f;
  ann.mtextAttach = 1;
  ann.text = CadFieldMakeGoSurveyWire(99, "Area", ".2f");
  st.drawing.cadAnnotations.push_back(ann);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  st.dwgExportVersion = DwgSaveVersion::R2004;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  CHECK(CountDwgFixedType(p.c_str(), DWG_TYPE_FIELD) >= 2);
  CHECK(CountDwgFixedType(p.c_str(), DWG_TYPE_FIELDLIST) >= 1);
  CHECK(LogContains(log, "FIELD object(s)"));
}

TEST_CASE("ExportLibreCadFile writes R2004 when dwgExportVersion is R2004 (issue #600)",
          "[dwg][libredwg][issue600]") {
  ScratchDir dir("dwg-r2004-export");
  const auto p = (dir.path / "line.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.dwgExportVersion = DwgSaveVersion::R2004;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(DwgVersionName(p.c_str()) == "AutoCAD 2004");
}

TEST_CASE("ExportLibreCadFile writes R2018 when dwgExportVersion is R2018", "[dwg][libredwg][r2018]") {
  ScratchDir dir("dwg-r2018-export");
  const auto p = (dir.path / "line.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.dwgExportVersion = DwgSaveVersion::R2018;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(DwgVersionName(p.c_str()) == "AutoCAD 2018");
  AppCommandState loaded;
  REQUIRE(ImportDwgFile(loaded, p.c_str(), log));
  REQUIRE(loaded.drawing.userLinesFlat.size() == 6);
}

TEST_CASE("R2004 DWG round-trips 24-bit entity and layer colours (issue #615)",
          "[dwg][libredwg][issue615]") {
  ScratchDir dir("dwg-truecolor-r2004");
  const auto p = (dir.path / "colors.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.dwgExportVersion = DwgSaveVersion::R2004;
  st.drawing.userLineAttrs[0].color = "#1E90FF";
  st.drawing.userLineAttrs[0].layer = "CustomBrown";
  CadLayerRow lyr;
  lyr.name = "CustomBrown";
  lyr.color = "#8B4513";
  st.drawing.drawingLayerTable.push_back(lyr);
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userLineAttrs.size() == 1);
  CHECK(in.drawing.userLineAttrs[0].color == "#1E90FF");
  const CadLayerRow* brown = nullptr;
  for (const CadLayerRow& row : in.drawing.drawingLayerTable) {
    if (row.name == "CustomBrown")
      brown = &row;
  }
  REQUIRE(brown != nullptr);
  CHECK(brown->color == "#8B4513");
}

TEST_CASE("R2000 DWG still rounds non-palette colours to ACI (issue #615)",
          "[dwg][libredwg][issue615]") {
  ScratchDir dir("dwg-aci-round-r2000");
  const auto p = (dir.path / "aci.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.dwgExportVersion = DwgSaveVersion::R2000;
  st.drawing.userLineAttrs[0].color = "#1E90FF";
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  uint32_t rgb = 0;
  REQUIRE(DxfColorStringToRgbPacked("#1E90FF", &rgb));
  const int aci = DxfNearestAciFromRgbPacked(rgb);
  char expected[16];
  DxfRgbPackedToHex(DxfRgbPackedFromAci(aci), expected, sizeof(expected));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userLineAttrs.size() == 1);
  CHECK(in.drawing.userLineAttrs[0].color == expected);
  CHECK(in.drawing.userLineAttrs[0].color != "#1E90FF");
}

TEST_CASE("DWG export loss omits colour rounding when saving R2004 (issue #615 / #614)",
          "[dwg][libredwg][issue615][issue614]") {
  AppCommandState st;
  OneLine(st);
  st.dwgExportVersion = DwgSaveVersion::R2004;
  st.drawing.userLineAttrs[0].color = "#1E90FF";
  const std::vector<DwgExportLoss> losses = ComputeDwgExportLosses(st);
  for (const DwgExportLoss& l : losses)
    CHECK(l.label.find("colour") == std::string::npos);
}

TEST_CASE("R2004 DWG round-trips entity transparency (issue #620)", "[dwg][libredwg][issue620]") {
  ScratchDir dir("dwg-transparency");
  const auto p = (dir.path / "tr.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.dwgExportVersion = DwgSaveVersion::R2004;
  st.drawing.userLineAttrs[0].transparency = 0.6f;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userLineAttrs.size() == 1);
  CHECK(in.drawing.userLineAttrs[0].transparency == Catch::Approx(0.6f).margin(0.02f));
}

TEST_CASE("R2018 DWG writes ByLayer transparency from layer table (issue #620)",
          "[dwg][libredwg][issue620]") {
  ScratchDir dir("dwg-layer-transparency");
  const auto p = (dir.path / "layer-tr.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadLayerRow row{};
  row.name = "C-TOPO";
  row.transparency = 0.3f;
  st.drawing.drawingLayerTable.push_back(row);
  st.drawing.userLineAttrs[0].layer = "C-TOPO";
  st.drawing.userLineAttrs[0].color = "ByLayer";
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.userLineAttrs.size() == 1);
  CHECK(in.drawing.userLineAttrs[0].transparency == Catch::Approx(0.3f).margin(0.02f));
}

TEST_CASE("DWG export loss lists transparency only for R2000 (issue #620 / #614)",
          "[dwg][libredwg][issue620][issue614]") {
  AppCommandState st;
  OneLine(st);
  st.drawing.userLineAttrs[0].transparency = 0.5f;
  st.dwgExportVersion = DwgSaveVersion::R2000;
  bool sawTransparency = false;
  for (const DwgExportLoss& l : ComputeDwgExportLosses(st)) {
    if (l.label.find("transparency") != std::string::npos)
      sawTransparency = true;
  }
  CHECK(sawTransparency);
  st.dwgExportVersion = DwgSaveVersion::R2004;
  for (const DwgExportLoss& l : ComputeDwgExportLosses(st)) {
    CHECK(l.label.find("transparency") == std::string::npos);
  }
}

TEST_CASE("LibreDWG dwg_add_MULTILEADER encodes and decodes (issue #619)",
          "[dwg][libredwg][issue619]") {
  ScratchDir dir("dwg-api-mleader");
  const auto p = (dir.path / "api-mleader.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(hdr != nullptr);
  const dwg_point_3d lpts[3] = {{0.0, 0.0, 0.0}, {10.0, 0.0, 0.0}, {12.0, 2.0, 0.0}};
  const dwg_point_3d textPt{12.0, 2.0, 0.0};
  const dwg_point_3d textDir{1.0, 0.0, 0.0};
  REQUIRE(dwg_add_MULTILEADER(hdr, 3, lpts, "Monument A", &textPt, &textDir, 0.18, 8.0) != nullptr);
  int inDoc = 0;
  for (unsigned i = 0; i < dwg->num_objects; ++i) {
    if (dwg->object[i].fixedtype == DWG_TYPE_MULTILEADER)
      ++inDoc;
  }
  CHECK(inDoc == 1);
  CHECK(hdr->num_owned >= 1);
  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);
  CHECK(CountDwgMultileaders(p.c_str()) == 1);
}

TEST_CASE("TEXT export starts with a valid unit width factor",
          "[dwg][libredwg][req170][issue993]") {
  for (const auto version : {R_2000, R_2010, R_2018}) {
    CAPTURE(version);
    Dwg_Data* dwg = dwg_new_Document(version, 0, 0);
    REQUIRE(dwg != nullptr);
    Dwg_Object* model = dwg_model_space_object(dwg);
    REQUIRE(model != nullptr);
    const dwg_point_3d point{1, 2, 0};
    auto* text = dwg_add_TEXT(model->tio.object->tio.BLOCK_HEADER, "PLAN", &point, 0.3);
    REQUIRE(text != nullptr);
    CHECK(text->width_factor == Catch::Approx(1));
    dwg_free(dwg);
    std::free(dwg);
  }
}

// R2010+ drops the arrowhead list, but retains the remaining common tail.
TEST_CASE("MULTILEADER retains its common tail in R2010 and R2018",
          "[dwg][libredwg][req170][issue993]") {
  for (const auto version : {R_2010, R_2018}) {
    CAPTURE(version);
    ScratchDir dir("dwg-mleader-common-tail");
    const auto path = (dir.path / "leader.dwg").string();
    Dwg_Data* dwg = dwg_new_Document(version, 0, 0);
    REQUIRE(dwg != nullptr);
    Dwg_Object* model = dwg_model_space_object(dwg);
    REQUIRE(model != nullptr);
    const dwg_point_3d points[] = {{0, 0, 0}, {10, 2, 0}};
    const dwg_point_3d textPoint{10, 2, 0}, direction{1, 0, 0};
    auto* leader = dwg_add_MULTILEADER(model->tio.object->tio.BLOCK_HEADER,
                                     2, points, "NOTE", &textPoint, &direction, 0.2, 3);
    REQUIRE(leader != nullptr);
    CHECK(leader->scale_factor == Catch::Approx(1));
    leader->is_neg_textdir = 1;
    leader->ipe_alignment = 2;
    leader->justification = 1;
    leader->scale_factor = 2.5;
    leader->attach_top = 9;
    leader->attach_bottom = 9;
    leader->ctx.leaders[0].lastleaderlinepoint = {10, 2, 0};
    leader->ctx.leaders[0].dogleg_vector = {1, 0, 0};
    LibreDwgLinkBlockEntities(dwg);
    REQUIRE(dwg_write_file(path.c_str(), dwg) == 0);
    dwg_free(dwg);
    std::free(dwg);
    Dwg_Data read{};
    REQUIRE(dwg_read_file(path.c_str(), &read) < DWG_ERR_CRITICAL);
    bool found = false;
    for (unsigned i = 0; i < read.num_objects; ++i) {
      if (read.object[i].fixedtype != DWG_TYPE_MULTILEADER) continue;
      const auto* decoded = read.object[i].tio.entity->tio.MULTILEADER;
      REQUIRE(decoded != nullptr);
      CHECK(decoded->is_neg_textdir == 1);
      CHECK(decoded->ipe_alignment == 2);
      CHECK(decoded->justification == 1);
      CHECK(decoded->scale_factor == Catch::Approx(2.5));
      CHECK(decoded->attach_top == 9);
      CHECK(decoded->attach_bottom == 9);
      CHECK(decoded->ctx.leaders[0].has_lastleaderlinepoint == 0);
      CHECK(decoded->ctx.leaders[0].has_dogleg == 0);
      CHECK(decoded->ctx.leaders[0].lastleaderlinepoint.x == Catch::Approx(10));
      CHECK(decoded->ctx.leaders[0].lastleaderlinepoint.y == Catch::Approx(2));
      CHECK(decoded->ctx.leaders[0].dogleg_vector.x == Catch::Approx(1));
      found = true;
    }
    CHECK(found);
    dwg_free(&read);
  }
}

TEST_CASE("CadMultileader round-trips through native MULTILEADER DWG export (issue #619)",
          "[dwg][libredwg][issue619]") {
  ScratchDir dir("dwg-mleader");
  const auto p = (dir.path / "ml.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadMultileader ml{};
  ml.pathXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f, 12.f, 2.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.insX = 12.f;
  ml.label.insY = 2.f;
  ml.label.text = "Monument A";
  ml.label.rotationRad = 0.35f;
  ml.label.mtextAttach = 6;
  ml.labelWidthWorld = 8.f;
  ml.labelHeightWorld = 0.18f;
  ml.label.boxMinX = 12.f;
  ml.label.boxMinY = 1.f;
  ml.label.boxMaxX = 20.f;
  ml.label.boxMaxY = 2.f;
  st.drawing.cadMultileaders.push_back(ml);
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  CHECK(CountDwgMultileaders(p.c_str()) == 1);
  CHECK(CountDwgFixedType(p.c_str(), DWG_TYPE_MLEADERSTYLE) >= 1);
  CHECK(CountDwgFixedType(p.c_str(), DWG_TYPE_LEADER) == 0);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadMultileaders.size() == 1);
  CHECK(in.drawing.cadMultileaders[0].pathXyz.size() == 9);
  CHECK(in.drawing.cadMultileaders[0].label.text.find("Monument") != std::string::npos);
  CHECK(in.drawing.cadMultileaders[0].label.mtextAttach == 6);
  CHECK(in.drawing.cadMultileaders[0].label.rotationRad == Catch::Approx(0.35f).margin(0.02f));
}

TEST_CASE("DWG import applies block scale to leader arrow sizes (REQ-367)", "[dwg][libredwg][req367]") {
  ScratchDir dir("dwg-scaled-leader-arrows");
  const auto path = (dir.path / "scaled-leaders.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* model = dwg_model_space_object(dwg);
  REQUIRE(model != nullptr);
  Dwg_Object_BLOCK_HEADER* modelHeader = model->tio.object->tio.BLOCK_HEADER;
  REQUIRE(modelHeader != nullptr);

  Dwg_Object_BLOCK_HEADER* mleaderHeader = dwg_add_BLOCK_HEADER(dwg, "*DML1");
  REQUIRE(mleaderHeader != nullptr);
  dwg_add_BLOCK(mleaderHeader, "*DML1");
  const dwg_point_3d mleaderPoints[] = {{0.0, 0.0, 0.0}, {10.0, 0.0, 0.0}};
  const dwg_point_3d mleaderText{10.0, 0.0, 0.0};
  const dwg_point_3d mleaderDirection{1.0, 0.0, 0.0};
  Dwg_Entity_MULTILEADER* mleader = dwg_add_MULTILEADER(mleaderHeader, 2, mleaderPoints, "MLeader",
                                                         &mleaderText, &mleaderDirection, 0.2, 8.0);
  REQUIRE(mleader != nullptr);
  dwg_add_ENDBLK(mleaderHeader);

  Dwg_Object_BLOCK_HEADER* leaderHeader = dwg_add_BLOCK_HEADER(dwg, "*DLD1");
  REQUIRE(leaderHeader != nullptr);
  dwg_add_BLOCK(leaderHeader, "*DLD1");
  const dwg_point_3d labelPoint{10.0, 0.0, 0.0};
  Dwg_Entity_MTEXT* label = dwg_add_MTEXT(leaderHeader, &labelPoint, 4.0, "LEADER");
  REQUIRE(label != nullptr);
  const dwg_point_3d leaderPoints[] = {{0.0, 0.0, 0.0}, {10.0, 0.0, 0.0}};
  Dwg_Entity_LEADER* leader = dwg_add_LEADER(leaderHeader, 2, leaderPoints, label, 0);
  REQUIRE(leader != nullptr);
  leader->dimasz = 0.2;
  dwg_add_ENDBLK(leaderHeader);

  const dwg_point_3d insertPoint{20.0, 30.0, 0.0};
  REQUIRE(dwg_add_INSERT(modelHeader, &insertPoint, "*DML1", 2.0, 2.0, 1.0, 0.0) != nullptr);
  REQUIRE(dwg_add_INSERT(modelHeader, &insertPoint, "*DLD1", 2.0, 2.0, 1.0, 0.0) != nullptr);
  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(path.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState imported;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(imported, path.c_str(), log, /*asDxf=*/false));
  REQUIRE(imported.drawing.cadMultileaders.size() == 2);
  CHECK(imported.drawing.cadMultileaders[0].arrowSizeWorld == Catch::Approx(0.36f));
  CHECK(imported.drawing.cadMultileaders[1].arrowSizeWorld == Catch::Approx(0.36f));
}

TEST_CASE("Block-content MULTILEADER import logs skip reason (REQ-367, issue #619)",
          "[dwg][libredwg][issue619]") {
  ScratchDir dir("dwg-mleader-block-skip");
  const auto p = (dir.path / "block-ml.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(hdr != nullptr);

  Dwg_Object_BLOCK_HEADER* blkHdr = dwg_add_BLOCK_HEADER(dwg, "MLBLK");
  REQUIRE(blkHdr != nullptr);
  dwg_add_BLOCK(blkHdr, "MLBLK");
  const dwg_point_3d circleCenter{0.0, 0.0, 0.0};
  dwg_add_CIRCLE(blkHdr, &circleCenter, 0.1);
  dwg_add_ENDBLK(blkHdr);

  const dwg_point_3d lpts[2] = {{0.0, 0.0, 0.0}, {10.0, 0.0, 0.0}};
  const dwg_point_3d textPt{10.0, 0.0, 0.0};
  const dwg_point_3d textDir{1.0, 0.0, 0.0};
  Dwg_Entity_MULTILEADER* ml =
      dwg_add_MULTILEADER(hdr, 2, lpts, "unused", &textPt, &textDir, 0.18, 8.0);
  REQUIRE(ml != nullptr);
  Dwg_Object* mlObj = nullptr;
  for (unsigned i = 0; i < dwg->num_objects; ++i) {
    if (dwg->object[i].fixedtype == DWG_TYPE_MULTILEADER) {
      mlObj = &dwg->object[i];
      break;
    }
  }
  REQUIRE(mlObj != nullptr);
  BITCODE_H blkRef = dwg_find_tablehandle(dwg, "MLBLK", "BLOCK");
  REQUIRE(blkRef != nullptr);
  ml->ctx.has_content_txt = 0;
  ml->ctx.has_content_blk = 1;
  ml->ctx.content.blk.location.x = textPt.x;
  ml->ctx.content.blk.location.y = textPt.y;
  ml->ctx.content.blk.location.z = textPt.z;
  ml->ctx.content.blk.normal.x = 0.0;
  ml->ctx.content.blk.normal.y = 0.0;
  ml->ctx.content.blk.normal.z = 1.0;
  ml->ctx.content.blk.scale.x = ml->ctx.content.blk.scale.y = ml->ctx.content.blk.scale.z = 1.0;
  ml->ctx.content.blk.block_table =
      dwg_add_handleref(dwg, 4, blkRef->absolute_ref, mlObj);
  ml->ctx.content.blk.transform = static_cast<BITCODE_BD*>(std::calloc(16, sizeof(BITCODE_BD)));
  REQUIRE(ml->ctx.content.blk.transform != nullptr);
  ml->ctx.content.blk.transform[0] = 1.0;
  ml->ctx.content.blk.transform[5] = 1.0;
  ml->ctx.content.blk.transform[10] = 1.0;
  ml->ctx.content.blk.transform[15] = 1.0;
  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  Dwg_Data reread{};
  std::memset(&reread, 0, sizeof(reread));
  const int err = dwg_read_file(p.c_str(), &reread);
  REQUIRE(err < DWG_ERR_CRITICAL);
  bool sawBlockOnly = false;
  for (unsigned i = 0; i < reread.num_objects; ++i) {
    if (reread.object[i].fixedtype != DWG_TYPE_MULTILEADER ||
        reread.object[i].tio.entity == nullptr ||
        reread.object[i].tio.entity->tio.MULTILEADER == nullptr)
      continue;
    const Dwg_Entity_MULTILEADER* got = reread.object[i].tio.entity->tio.MULTILEADER;
    if (got->ctx.has_content_blk && !got->ctx.has_content_txt)
      sawBlockOnly = true;
  }
  dwg_free(&reread);
  REQUIRE(sawBlockOnly);

  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  CHECK(in.drawing.cadMultileaders.empty());
  CHECK(LogContains(log, "MULTILEADER(block content, issue #619)"));
}

TEST_CASE("CadMultileader extra branches round-trip native MULTILEADER export (issue #619)",
          "[dwg][libredwg][issue619]") {
  ScratchDir dir("dwg-mleader-branches");
  const auto p = (dir.path / "ml-branches.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadMultileader ml{};
  ml.pathXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  ml.extraLeaderPaths.push_back({5.f, 8.f, 0.f, 10.f, 0.f, 0.f});
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.insX = 10.f;
  ml.label.insY = 0.f;
  ml.label.text = "Two branches";
  ml.label.boxMinX = 10.f;
  ml.label.boxMinY = -1.f;
  ml.label.boxMaxX = 24.f;
  ml.label.boxMaxY = 1.f;
  st.drawing.cadMultileaders.push_back(std::move(ml));
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int leaderNodes = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype != DWG_TYPE_MULTILEADER || dwg.object[i].tio.entity == nullptr ||
        dwg.object[i].tio.entity->tio.MULTILEADER == nullptr)
      continue;
    leaderNodes = static_cast<int>(dwg.object[i].tio.entity->tio.MULTILEADER->ctx.num_leaders);
  }
  dwg_free(&dwg);
  REQUIRE(leaderNodes == 2);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadMultileaders.size() == 1);
  CHECK(in.drawing.cadMultileaders[0].extraLeaderPaths.size() == 1);
}

TEST_CASE("Annotative multileader round-trips is_annotative in DWG (issue #622)",
          "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-mleader-annotative");
  const auto p = (dir.path / "ml-anno.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadMultileader ml{};
  ml.annotative = true;
  ml.pathXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.insX = 10.f;
  ml.label.insY = 0.f;
  ml.label.text = "Annotative callout";
  ml.label.boxMinX = 10.f;
  ml.label.boxMinY = -1.f;
  ml.label.boxMaxX = 26.f;
  ml.label.boxMaxY = 1.f;
  st.drawing.cadMultileaders.push_back(std::move(ml));
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  bool sawAnno = false;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype != DWG_TYPE_MULTILEADER || dwg.object[i].tio.entity == nullptr ||
        dwg.object[i].tio.entity->tio.MULTILEADER == nullptr)
      continue;
    if (dwg.object[i].tio.entity->tio.MULTILEADER->is_annotative != 0)
      sawAnno = true;
  }
  dwg_free(&dwg);
  REQUIRE(sawAnno);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadMultileaders.size() == 1);
  CHECK(in.drawing.cadMultileaders[0].annotative);
}

TEST_CASE("Annotative MTEXT round-trips is_not_annotative in DWG (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-mtext-annotative");
  const auto p = (dir.path / "mt-anno.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.insX = 0.f;
  m.insY = 0.f;
  m.text = "Annotative note";
  m.boxMinX = 0.f;
  m.boxMinY = -1.f;
  m.boxMaxX = 20.f;
  m.boxMaxY = 1.f;
  st.drawing.cadAnnotations.push_back(std::move(m));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  bool sawAnno = false;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype != DWG_TYPE_MTEXT || dwg.object[i].tio.entity == nullptr ||
        dwg.object[i].tio.entity->tio.MTEXT == nullptr)
      continue;
    if (dwg.object[i].tio.entity->tio.MTEXT->is_not_annotative == 0)
      sawAnno = true;
  }
  dwg_free(&dwg);
  REQUIRE(sawAnno);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].annotative);
}

namespace {
std::string SamplePath(const char* name);

const CadAnnotation* FindAnnotationText(const AppCommandState& st, const std::string& text) {
  for (const CadAnnotation& a : st.drawing.cadAnnotations)
    if (a.text == text) return &a;
  return nullptr;
}

float ActiveAnnotativeMup(const AppCommandState& st, const CadAnnotation& a) {
  return AnnotativeModelUnitsPerPlottedInch(a, nullptr, st.drawing.modelUnitsPerPlottedInch,
                                            &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
}

CadAnnotation AnnotationAsDrawn(const AppCommandState& st, const CadAnnotation& a) {
  return CadAnnotationAsDrawn(a, nullptr, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
                              st.currentAnnotationScaleIndex);
}

void SelectAnnotationScale(AppCommandState& st, const std::string& name) {
  for (int i = 0; i < static_cast<int>(st.drawing.annotationScales.size()); ++i)
    if (st.drawing.annotationScales[static_cast<size_t>(i)].name == name) st.currentAnnotationScaleIndex = i;
}
}  // namespace

TEST_CASE("AutoCAD annotative MTEXT opens at its CANNOSCALE size (issue #1685)", "[dwg][libredwg][issue1685]") {
  // samples/autocad-r2018-annotative-mtext.dwg, made by AutoCAD 2025: CANNOSCALE 1:20, paper height 0.1,
  // width 30 at 1:20 (75 in its 1:50 context). No Civil drawing scale, so the plot scale stays the default 50.
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, SamplePath("autocad-r2018-annotative-mtext.dwg").c_str(), log));
  const CadAnnotation* a = FindAnnotationText(st, "WRAPPING SAMPLE TEXT");
  REQUIRE(a != nullptr);
  CHECK(a->annotative);
  CHECK(a->fontFamily == "romans.shx");  // it draws in its text style's font
  CHECK(a->plottedHeightInches == Catch::Approx(0.1).epsilon(1e-4));
  REQUIRE(st.currentAnnotationScaleIndex >= 0);
  CHECK(st.drawing.annotationScales[static_cast<size_t>(st.currentAnnotationScaleIndex)].name == "1:20");
  CHECK(CadAnnotationHeightWorld(*a, ActiveAnnotativeMup(st, *a)) == Catch::Approx(2.0).epsilon(1e-4));
  const CadAnnotation drawn = AnnotationAsDrawn(st, *a);
  CHECK(CadMtextFrameWidth(drawn) == Catch::Approx(30.0).epsilon(1e-4));
  // The insertion (top-left attachment) stays where AutoCAD put it.
  CHECK(drawn.boxMinX + st.drawing.worldDocumentOriginX == Catch::Approx(100.0).margin(1e-3));
  CHECK(drawn.boxMaxY + st.drawing.worldDocumentOriginY == Catch::Approx(200.0).margin(1e-3));
  // At 1:50 it is the size of AutoCAD's 1:50 context.
  SelectAnnotationScale(st, "1:50");
  CHECK(CadAnnotationHeightWorld(*a, ActiveAnnotativeMup(st, *a)) == Catch::Approx(5.0).epsilon(1e-4));
  CHECK(CadMtextFrameWidth(AnnotationAsDrawn(st, *a)) == Catch::Approx(75.0).epsilon(1e-4));
}

TEST_CASE("AutoCAD annotative MTEXT keeps the size of its default scale when saved at another (issue #1685)",
          "[dwg][libredwg][issue1685]") {
  // samples/autocad-r2018-annotative-mtext-at-1-50.dwg: the same AutoCAD MTEXT, made at 1:20 (its default
  // context) and saved with CANNOSCALE 1:50. The entity record keeps the 1:20 size (2.0 high, 30 wide); AutoCAD
  // shows it 5.0 high and 75 wide at 1:50.
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, SamplePath("autocad-r2018-annotative-mtext-at-1-50.dwg").c_str(), log));
  const CadAnnotation* a = FindAnnotationText(st, "WRAPPING SAMPLE TEXT");
  REQUIRE(a != nullptr);
  CHECK(a->plottedHeightInches == Catch::Approx(0.1).epsilon(1e-4));
  REQUIRE(st.currentAnnotationScaleIndex >= 0);
  CHECK(st.drawing.annotationScales[static_cast<size_t>(st.currentAnnotationScaleIndex)].name == "1:50");
  CHECK(CadAnnotationHeightWorld(*a, ActiveAnnotativeMup(st, *a)) == Catch::Approx(5.0).epsilon(1e-4));
  CHECK(CadMtextFrameWidth(AnnotationAsDrawn(st, *a)) == Catch::Approx(75.0).epsilon(1e-4));
  SelectAnnotationScale(st, "1:20");
  CHECK(CadAnnotationHeightWorld(*a, ActiveAnnotativeMup(st, *a)) == Catch::Approx(2.0).epsilon(1e-4));
  CHECK(CadMtextFrameWidth(AnnotationAsDrawn(st, *a)) == Catch::Approx(30.0).epsilon(1e-4));
}

TEST_CASE("Annotative TEXT/MTEXT is written at the active annotation scale and reopens unchanged (issue #1685)",
          "[dwg][libredwg][issue1685]") {
  ScratchDir dir("dwg-annotative-scale-1685");
  const auto p = (dir.path / "anno-scale.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  st.drawing.modelUnitsPerPlottedInch = 50.f;
  st.drawing.annotationScales = {CadAnnotationScale{"1:5", 1.f, 5.f}, CadAnnotationScale{"1:50", 1.f, 50.f}};
  st.currentAnnotationScaleIndex = 0;
  const auto addMtext = [&](const char* text, bool annotative) {
    CadAnnotation m{};
    m.kind = CadAnnotation::Kind::Mtext;
    m.annotative = annotative;
    m.text = text;
    m.plottedHeightInches = 0.1f;
    m.mtextAttach = 1;
    m.insX = 10.f;
    m.insY = 20.f;
    // At 1:5 the annotative frame is narrower than one model unit and taller than the content.
    CadMtextPlaceFrame(m, annotative ? 8.f : 20.f, annotative ? 24.f : 6.f);
    st.drawing.cadAnnotations.push_back(m);
    st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  };
  addMtext("Annotative note", true);
  addMtext("Plot scale note", false);
  CadAnnotation t{};
  t.kind = CadAnnotation::Kind::Text;
  t.annotative = true;
  t.text = "Annotative label";
  t.plottedHeightInches = 0.08f;
  t.insX = 5.f;
  t.insY = 5.f;
  st.drawing.cadAnnotations.push_back(t);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  std::vector<double> contextWidths;
  bool sawAnnotative = false, sawPlotScale = false, sawText = false;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object& o = dwg.object[i];
    if (o.fixedtype == DWG_TYPE_MTEXT && o.tio.entity != nullptr && o.tio.entity->tio.MTEXT != nullptr) {
      const Dwg_Entity_MTEXT* e = o.tio.entity->tio.MTEXT;
      if (e->is_not_annotative == 0) {
        sawAnnotative = true;
        CHECK(e->text_height == Catch::Approx(0.5).epsilon(1e-4));  // 0.1" at 1:5
        CHECK(e->rect_width == Catch::Approx(0.8).epsilon(1e-4));
        CHECK(e->rect_height == Catch::Approx(2.4).epsilon(1e-4));
      } else {
        sawPlotScale = true;
        CHECK(e->text_height == Catch::Approx(5.0).epsilon(1e-4));  // 0.1" at the 1:50 plot scale
        CHECK(e->rect_width == Catch::Approx(20.0).epsilon(1e-4));
      }
    } else if (o.fixedtype == DWG_TYPE_TEXT && o.tio.entity != nullptr && o.tio.entity->tio.TEXT != nullptr) {
      sawText = true;
      CHECK(o.tio.entity->tio.TEXT->height == Catch::Approx(0.4).epsilon(1e-4));  // 0.08" at 1:5
    } else if (o.fixedtype == DWG_TYPE_MTEXTOBJECTCONTEXTDATA && o.tio.object != nullptr &&
               o.tio.object->tio.MTEXTOBJECTCONTEXTDATA != nullptr) {
      contextWidths.push_back(o.tio.object->tio.MTEXTOBJECTCONTEXTDATA->rect_width);
    }
  }
  dwg_free(&dwg);
  CHECK(sawAnnotative);
  CHECK(sawPlotScale);
  CHECK(sawText);
  std::sort(contextWidths.begin(), contextWidths.end());
  REQUIRE(contextWidths.size() == 2);  // one context per annotation scale, sized for that scale
  CHECK(contextWidths[0] == Catch::Approx(0.8).epsilon(1e-4));
  CHECK(contextWidths[1] == Catch::Approx(8.0).epsilon(1e-4));

  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));  // the DWG records, not the trailer
  CHECK(in.drawing.modelUnitsPerPlottedInch == Catch::Approx(50.f));
  for (const auto& [text, annotative] : {std::pair{"Annotative note", true}, std::pair{"Plot scale note", false}}) {
    const CadAnnotation* a = FindAnnotationText(in, text);
    REQUIRE(a != nullptr);
    CHECK(a->annotative == annotative);
    CHECK(a->plottedHeightInches == Catch::Approx(0.1).epsilon(1e-4));
    CHECK(CadMtextFrameWidth(*a) == Catch::Approx(annotative ? 8.0 : 20.0).epsilon(1e-4));
    if (annotative)
      CHECK(CadMtextFrameHeight(*a) == Catch::Approx(24.0).epsilon(1e-3));
  }
  const CadAnnotation* label = FindAnnotationText(in, "Annotative label");
  REQUIRE(label != nullptr);
  CHECK(label->plottedHeightInches == Catch::Approx(0.08).epsilon(1e-4));
}

TEST_CASE("MTEXT line breaks, braces and backslashes survive a DWG round trip (issue #1685)",
          "[dwg][libredwg][issue1685]") {
  ScratchDir dir("dwg-mtext-codes-1685");
  const auto p = (dir.path / "mtext-codes.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.text = "GT BASE\nANCHOR {A} C:\\temp";
  m.plottedHeightInches = 0.1f;
  m.mtextAttach = 1;
  CadMtextPlaceFrame(m, 20.f, 6.f);
  st.drawing.cadAnnotations.push_back(m);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));  // the DWG records, not the trailer
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].text == m.text);
}

TEST_CASE("Annotative MTEXT with annotation scales but none current keeps the plot scale (issue #1685)",
          "[dwg][libredwg][issue1685]") {
  ScratchDir dir("dwg-annotative-nocurrent-1685");
  const auto p = (dir.path / "anno-nocurrent.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  // A DWG keeps no GoSurvey plot scale outside its GoSurvey trailer, so it reopens at the default 50.
  st.drawing.modelUnitsPerPlottedInch = 50.f;
  st.drawing.annotationScales = {CadAnnotationScale{"1:1", 1.f, 1.f}, CadAnnotationScale{"1:40", 1.f, 40.f}};
  st.currentAnnotationScaleIndex = -1;  // no CANNOSCALE is written, so nothing claims the 1:1 scale
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.text = "No current scale";
  m.plottedHeightInches = 0.1f;
  m.mtextAttach = 1;
  CadMtextPlaceFrame(m, 20.f, 6.f);
  st.drawing.cadAnnotations.push_back(m);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  const CadAnnotation* a = FindAnnotationText(in, "No current scale");
  REQUIRE(a != nullptr);
  CHECK(a->plottedHeightInches == Catch::Approx(0.1).epsilon(1e-4));
  CHECK(CadMtextFrameWidth(*a) == Catch::Approx(20.0).epsilon(1e-4));
}

TEST_CASE("Annotative MTEXT without an active annotation scale keeps the plot scale (issue #1685)",
          "[dwg][libredwg][issue1685]") {
  ScratchDir dir("dwg-annotative-noscale-1685");
  const auto p = (dir.path / "anno-noscale.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  st.drawing.modelUnitsPerPlottedInch = 50.f;
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.text = "No scale";
  m.plottedHeightInches = 0.1f;
  m.mtextAttach = 1;
  CadMtextPlaceFrame(m, 20.f, 6.f);
  st.drawing.cadAnnotations.push_back(m);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));  // the DWG records, not the trailer
  const CadAnnotation* a = FindAnnotationText(in, "No scale");
  REQUIRE(a != nullptr);
  CHECK(a->plottedHeightInches == Catch::Approx(0.1).epsilon(1e-4));
  CHECK(CadMtextFrameWidth(*a) == Catch::Approx(20.0).epsilon(1e-4));
}

TEST_CASE("Annotative TEXT round-trips via GOSURVEY XDATA (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-text-annotative");
  const auto p = (dir.path / "txt-anno.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotation t{};
  t.kind = CadAnnotation::Kind::Text;
  t.annotative = true;
  t.insX = 2.f;
  t.insY = 3.f;
  t.plottedHeightInches = 0.125f;
  t.text = "Annotative label";
  st.drawing.cadAnnotations.push_back(std::move(t));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].annotative);
  CHECK(in.drawing.cadAnnotations[0].text == "Annotative label");
}

TEST_CASE("GOSURVEY annoVisScales EED round-trips on annotative TEXT (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-anno-vis-scales");
  const auto p = (dir.path / "vis.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale a;
  a.name = "1:20";
  a.paperUnits = 1.f;
  a.drawingUnits = 20.f;
  CadAnnotationScale b;
  b.name = "1:50";
  b.paperUnits = 1.f;
  b.drawingUnits = 50.f;
  st.drawing.annotationScales.push_back(std::move(a));
  st.drawing.annotationScales.push_back(std::move(b));
  CadAnnotation t{};
  t.kind = CadAnnotation::Kind::Text;
  t.annotative = true;
  t.annotativeVisibleScaleNames = {"1:20"};
  t.insX = 1.f;
  t.insY = 1.f;
  t.plottedHeightInches = 0.125f;
  t.text = "Scale filtered";
  st.drawing.cadAnnotations.push_back(std::move(t));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  REQUIRE(in.drawing.cadAnnotations[0].annotativeVisibleScaleNames.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].annotativeVisibleScaleNames[0] == "1:20");
}

TEST_CASE("AcadAnnotative EED imports when GOSURVEY marker stripped (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-acad-annotative-eed");
  const auto exported = (dir.path / "both.dwg").string();
  const auto acadOnly = (dir.path / "acad-only.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadBlockDefinition def;
  def.name = "SYM";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "SYM";
  ref.annotative = true;
  ref.xf.x = 1.f;
  ref.xf.y = 2.f;
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, exported.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(exported.c_str(), &dwg) < DWG_ERR_CRITICAL);
  REQUIRE(DwgHasAcadAnnotativeDataEed(dwg));
  StripGosurveyAnnotativeEed(dwg);
  REQUIRE(DwgHasAcadAnnotativeDataEed(dwg));
  REQUIRE(dwg_write_file(acadOnly.c_str(), &dwg) == 0);
  dwg_free(&dwg);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, acadOnly.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  CHECK(in.drawing.cadBlockRefs[0].annotative);
}

static void ClearHatchPathAnnotativeFlags(Dwg_Data& dwg) {
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    if (dwg.object[oi].fixedtype != DWG_TYPE_HATCH || dwg.object[oi].tio.entity == nullptr ||
        dwg.object[oi].tio.entity->tio.HATCH == nullptr)
      continue;
    Dwg_Entity_HATCH* h = dwg.object[oi].tio.entity->tio.HATCH;
    if (h->paths == nullptr)
      continue;
    for (BITCODE_BL pi = 0; pi < h->num_paths; ++pi)
      h->paths[pi].flag = static_cast<BITCODE_BL>(h->paths[pi].flag & ~0x200);
  }
}

TEST_CASE("AcadAnnotative EED imports annotative MTEXT when is_not_annotative set (issue #622)",
          "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-acad-annotative-mtext");
  const auto exported = (dir.path / "both.dwg").string();
  const auto acadOnly = (dir.path / "acad-only.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.insX = 1.f;
  m.insY = 2.f;
  m.plottedHeightInches = 0.125f;
  m.text = "Anno MTEXT";
  m.boxMinX = m.insX;
  m.boxMinY = m.insY - 0.2f;
  m.boxMaxX = m.insX + 2.f;
  m.boxMaxY = m.insY;
  st.drawing.cadAnnotations.push_back(std::move(m));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, exported.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(exported.c_str(), &dwg) < DWG_ERR_CRITICAL);
  StripGosurveyAnnotativeEed(dwg);
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    if (dwg.object[oi].fixedtype != DWG_TYPE_MTEXT || dwg.object[oi].tio.entity == nullptr ||
        dwg.object[oi].tio.entity->tio.MTEXT == nullptr)
      continue;
    dwg.object[oi].tio.entity->tio.MTEXT->is_not_annotative = 1;
  }
  REQUIRE(DwgHasAcadAnnotativeDataEed(dwg));
  REQUIRE(dwg_write_file(acadOnly.c_str(), &dwg) == 0);
  dwg_free(&dwg);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, acadOnly.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].annotative);
  CHECK(in.drawing.cadAnnotations[0].text.find("Anno MTEXT") != std::string::npos);
}

TEST_CASE("Annotation scale list round-trips through DWG (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-scale-list");
  const auto p = (dir.path / "scales.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale s;
  s.name = "1:25";
  s.paperUnits = 1.f;
  s.drawingUnits = 25.f;
  st.drawing.annotationScales.push_back(std::move(s));
  st.currentAnnotationScaleIndex = 0;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.annotationScales.size() == 1);
  CHECK(in.drawing.annotationScales[0].name == "1:25");
  CHECK(in.drawing.annotationScales[0].drawingUnits == Catch::Approx(25.f));
}

TEST_CASE("Two annotation scales round-trip through DWG (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-two-scales");
  const auto p = (dir.path / "two-scales.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale a;
  a.name = "1:10";
  a.paperUnits = 1.f;
  a.drawingUnits = 10.f;
  CadAnnotationScale b;
  b.name = "1:50";
  b.paperUnits = 1.f;
  b.drawingUnits = 50.f;
  st.drawing.annotationScales.push_back(a);
  st.drawing.annotationScales.push_back(b);
  st.currentAnnotationScaleIndex = 1;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data probe{};
  REQUIRE(dwg_read_file(p.c_str(), &probe) < DWG_ERR_CRITICAL);
  int scaleObjCount = 0;
  for (unsigned i = 0; i < probe.num_objects; ++i) {
    if (probe.object[i].fixedtype == DWG_TYPE_SCALE)
      ++scaleObjCount;
  }
  dwg_free(&probe);
  REQUIRE(scaleObjCount == 2);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.annotationScales.size() == 2);
  CHECK(in.drawing.annotationScales[0].name == "1:10");
  CHECK(in.drawing.annotationScales[1].name == "1:50");
  CHECK(in.currentAnnotationScaleIndex == 1);
}

TEST_CASE("GOSURVEY CANNOSCALE EED round-trips on model space (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-cannoscale-eed");
  const auto p = (dir.path / "cannoscale.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale s;
  s.name = "1:50";
  s.paperUnits = 1.f;
  s.drawingUnits = 50.f;
  st.drawing.annotationScales.push_back(std::move(s));
  st.drawing.annotationScales.push_back({"1:100", 1.f, 100.f});
  st.currentAnnotationScaleIndex = 0;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  in.drawing.modelUnitsPerPlottedInch = 10.f;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.annotationScales.size() == 2);
  CHECK(in.currentAnnotationScaleIndex == 0);
  CHECK(in.drawing.annotationScales[0].name == "1:50");
}

TEST_CASE("Native CANNOSCALE round-trips between GoSurvey and DWG (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-native-cannoscale-roundtrip");
  const auto p = (dir.path / "native-cannoscale.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  st.drawing.annotationScales = {{"1:50", 1.f, 50.f}, {"1:100", 1.f, 100.f}};
  st.currentAnnotationScaleIndex = 1;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  const char* nativeScale = dwg_variable_dict(&dwg, "CANNOSCALE");
  REQUIRE(nativeScale != nullptr);
  CHECK(libredwgcad_detail::DecodeDwgString(nativeScale, dwg.header.version >= R_2007) == "1:100");
  dwg_free(&dwg);

  AppCommandState imported;
  REQUIRE(ImportLibreCadFile(imported, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(imported.drawing.annotationScales.size() == 2);
  CHECK(imported.currentAnnotationScaleIndex == 1);
  CHECK(imported.drawing.annotationScales[static_cast<size_t>(imported.currentAnnotationScaleIndex)].name == "1:100");
}

TEST_CASE("DWG import restores the saved model viewport center, height, and twist (REQ-055)",
          "[dwg][libredwg][req055]") {
  ScratchDir dir("dwg-saved-model-view");
  const auto basePath = (dir.path / "base.dwg").string();
  const auto path = (dir.path / "saved-view.dwg").string();
  AppCommandState source;
  OneLine(source);
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(source, basePath.c_str(), log, /*asDxf=*/false));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(basePath.c_str(), &dwg) < DWG_ERR_CRITICAL);
  const BITCODE_H ref = dwg_find_tablehandle(&dwg, "*Active", "VPORT");
  REQUIRE(ref != nullptr);
  Dwg_Object* object = dwg_resolve_handle_silent(&dwg, ref->absolute_ref);
  REQUIRE(object != nullptr);
  REQUIRE(object->tio.object != nullptr);
  REQUIRE(object->tio.object->tio.VPORT != nullptr);
  Dwg_Object_VPORT* viewport = object->tio.object->tio.VPORT;
  viewport->VIEWSIZE = 80.0;
  viewport->view_width = 120.0;
  viewport->aspect_ratio = 1.5;
  viewport->VIEWCTR.x = -10.0;
  viewport->VIEWCTR.y = 20.0;
  viewport->view_target = {100.0, 200.0, 5.0};
  viewport->VIEWDIR = {0.0, 0.0, 1.0};
  viewport->VIEWTWIST = 3.0 * 3.14159265358979323846 / 2.0;
  REQUIRE((dwg_write_file(path.c_str(), &dwg) & DWG_ERR_CRITICAL) == 0);
  dwg_free(&dwg);

  AppCommandState imported;
  REQUIRE(ImportLibreCadFile(imported, path.c_str(), log, /*asDxf=*/false));
  CHECK(imported.viewportPanX == Catch::Approx(80.0));
  CHECK(imported.viewportPanY == Catch::Approx(190.0));
  CHECK(imported.viewportPanZ == Catch::Approx(5.0));
  CHECK(imported.viewportZoom == Catch::Approx(1.25f));
  CHECK(imported.viewportRollDeg == Catch::Approx(90.0f));
}

TEST_CASE("Legacy LEADER arrow size includes the saved CANNOSCALE model factor (REQ-367)",
          "[dwg][libredwg][issue619]") {
  // AutoCAD reports MESSER's DIMASZ 0.2 with ScaleFactor 16: header DIMSCALE 192 divided
  // by the active architectural scale's drawing-units value 12.
  CHECK(libredwgcad_detail::LegacyLeaderEffectiveDimScale(1.0, 192.0, 0.0625, 12.0) ==
        Catch::Approx(192.0));
  CHECK(libredwgcad_detail::LegacyLeaderEffectiveDimScale(1.0, 50.0, 1.0, 50.0) ==
        Catch::Approx(1.0));
  CHECK(libredwgcad_detail::LegacyLeaderEffectiveDimScale(50.0, 1.0, 0.0, 0.0) ==
        Catch::Approx(50.0));
  CHECK(libredwgcad_detail::LegacyLeaderScaleFactor(192.0, 0.0625, 12.0) == Catch::Approx(16.0));
  CHECK(libredwgcad_detail::LegacyLeaderScaleFactor(50.0, 1.0, 50.0) == Catch::Approx(50.0));
  CHECK(libredwgcad_detail::LegacyLeaderScaleFactor(1.0, 1.0, 50.0) == Catch::Approx(1.0));
  CHECK(libredwgcad_detail::LegacyLeaderScaleFactor(4.0, 1.0, 50.0) == Catch::Approx(4.0));
}

TEST_CASE("Legacy LEADER uses its referenced DIMSTYLE scale (REQ-367)",
          "[dwg][libredwg][issue619]") {
  ScratchDir dir("dwg-leader-style-dimscale");
  const auto path = (dir.path / "leader-style-dimscale.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  dwg->header_vars.DIMSCALE = 1.0;
  Dwg_Object* model = dwg_model_space_object(dwg);
  REQUIRE(model != nullptr);
  Dwg_Object_BLOCK_HEADER* header = model->tio.object->tio.BLOCK_HEADER;
  REQUIRE(header != nullptr);
  Dwg_Object_DIMSTYLE* style = dwg_add_DIMSTYLE(dwg, "Scaled Leader");
  REQUIRE(style != nullptr);
  style->DIMASZ = 0.2;
  style->DIMSCALE = 50.0;
  const dwg_point_3d textAt{6.0, 4.0, 0.0};
  Dwg_Entity_MTEXT* text = dwg_add_MTEXT(header, &textAt, 4.0, "Style scale");
  REQUIRE(text != nullptr);
  text->text_height = 1.0;
  const dwg_point_3d points[2] = {{0.0, 0.0, 0.0}, {6.0, 4.0, 0.0}};
  Dwg_Entity_LEADER* leader = dwg_add_LEADER(header, 2, points, text, 0);
  REQUIRE(leader != nullptr);
  BITCODE_H styleRef = dwg_find_tablehandle(dwg, "Scaled Leader", "DIMSTYLE");
  REQUIRE(styleRef != nullptr);
  leader->dimstyle = dwg_add_handleref(dwg, 5, styleRef->absolute_ref, nullptr);
  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(path.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState imported;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(imported, path.c_str(), log, /*asDxf=*/false));
  REQUIRE(imported.drawing.cadMultileaders.size() == 1);
  CHECK(imported.drawing.cadMultileaders.front().arrowSizeWorld == Catch::Approx(10.0f));
}

TEST_CASE("Legacy LEADER honors a unity DIMSTYLE scale over the drawing scale (REQ-367)",
          "[dwg][libredwg][issue619]") {
  ScratchDir dir("dwg-leader-unity-dimscale");
  const auto path = (dir.path / "leader-unity-dimscale.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  dwg->header_vars.DIMSCALE = 50.0;
  Dwg_Object* model = dwg_model_space_object(dwg);
  REQUIRE(model != nullptr);
  Dwg_Object_BLOCK_HEADER* header = model->tio.object->tio.BLOCK_HEADER;
  REQUIRE(header != nullptr);
  Dwg_Object_DIMSTYLE* style = dwg_add_DIMSTYLE(dwg, "Unity Leader");
  REQUIRE(style != nullptr);
  style->DIMASZ = 0.36;
  style->DIMSCALE = 1.0;
  const dwg_point_3d textAt{6.0, 4.0, 0.0};
  Dwg_Entity_MTEXT* text = dwg_add_MTEXT(header, &textAt, 4.0, "Unity style");
  REQUIRE(text != nullptr);
  text->text_height = 1.0;
  const dwg_point_3d points[2] = {{0.0, 0.0, 0.0}, {6.0, 4.0, 0.0}};
  Dwg_Entity_LEADER* leader = dwg_add_LEADER(header, 2, points, text, 0);
  REQUIRE(leader != nullptr);
  BITCODE_H styleRef = dwg_find_tablehandle(dwg, "Unity Leader", "DIMSTYLE");
  REQUIRE(styleRef != nullptr);
  leader->dimstyle = dwg_add_handleref(dwg, 5, styleRef->absolute_ref, nullptr);
  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(path.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState imported;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(imported, path.c_str(), log, /*asDxf=*/false));
  REQUIRE(imported.drawing.cadMultileaders.size() == 1);
  CHECK(imported.drawing.cadMultileaders.front().arrowSizeWorld == Catch::Approx(0.36f));
}

TEST_CASE("R2004 LEADER fallback keeps each multileader arrow size (REQ-367)",
          "[dwg][libredwg][issue619]") {
  ScratchDir dir("dwg-r2004-multileader-arrow-size");
  const auto path = (dir.path / "leader-arrow-size.dwg").string();
  AppCommandState source;
  source.dwgExportVersion = DwgSaveVersion::R2004;
  source.drawing.modelUnitsPerPlottedInch = 1.f;
  CadMultileader multileader;
  multileader.arrowSizeWorld = 0.36f;
  multileader.labelHeightWorld = 1.f;
  multileader.labelWidthWorld = 4.f;
  multileader.pathXyz = {0.f, 0.f, 0.f, 6.f, 0.f, 0.f};
  multileader.label.kind = CadAnnotation::Kind::Mtext;
  multileader.label.text = "Fallback arrow";
  multileader.label.insX = 6.f;
  source.drawing.cadMultileaders.push_back(multileader);
  source.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(source, path.c_str(), log, /*asDxf=*/false));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(path.c_str(), &dwg) < DWG_ERR_CRITICAL);
  Dwg_Entity_LEADER* leader = nullptr;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    Dwg_Object& object = dwg.object[i];
    if (object.fixedtype == DWG_TYPE_LEADER && object.tio.entity != nullptr) {
      leader = object.tio.entity->tio.LEADER;
      break;
    }
  }
  REQUIRE(leader != nullptr);
  REQUIRE(leader->dimstyle != nullptr);
  Dwg_Object* styleObject = dwg_resolve_handle_silent(&dwg, leader->dimstyle->absolute_ref);
  REQUIRE(styleObject != nullptr);
  REQUIRE(styleObject->fixedtype == DWG_TYPE_DIMSTYLE);
  REQUIRE(styleObject->tio.object != nullptr);
  REQUIRE(styleObject->tio.object->tio.DIMSTYLE != nullptr);
  CHECK(styleObject->tio.object->tio.DIMSTYLE->DIMASZ == Catch::Approx(0.36));
  dwg_free(&dwg);

  AppCommandState imported;
  REQUIRE(ImportLibreCadFile(imported, path.c_str(), log, /*asDxf=*/false));
  REQUIRE(imported.drawing.cadMultileaders.size() == 1);
  CHECK(imported.drawing.cadMultileaders.front().arrowSizeWorld == Catch::Approx(0.36f));
}

TEST_CASE("Legacy LEADER MTEXT keeps glyph height and orders hookline before text landing (REQ-367)",
          "[dwg][libredwg][req367]") {
  ScratchDir dir("dwg-legacy-leader-mtext-height");
  const auto path = (dir.path / "legacy-leader-height.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* model = dwg_model_space_object(dwg);
  REQUIRE(model != nullptr);
  Dwg_Object_BLOCK_HEADER* header = model->tio.object->tio.BLOCK_HEADER;
  REQUIRE(header != nullptr);
  const dwg_point_3d insertion{20.0, 10.0, 0.0};
  Dwg_Entity_MTEXT* text = dwg_add_MTEXT(header, &insertion, 5.4, "LRP 31");
  REQUIRE(text != nullptr);
  text->text_height = 1.0;
  text->attachment = 6;
  text->x_axis_dir = {0.0, 1.0, 0.0};
  text->rect_height = 1.0;
  text->extents_height = 6.91745;
  const dwg_point_3d points[2] = {{24.0, 25.0, 0.0}, {20.0, 11.44, 0.0}};
  Dwg_Entity_LEADER* leader = dwg_add_LEADER(header, 2, points, text, 0);
  REQUIRE(leader != nullptr);
  leader->hookline_on = 1;
  leader->hookline_dir = 1;
  leader->annot_type = 0;
  leader->x_direction = {0.0, 1.0, 0.0};
  leader->dimasz = 0.2;

  const dwg_point_3d leftInsertion{40.0, 12.88, 0.0};
  Dwg_Entity_MTEXT* leftText = dwg_add_MTEXT(header, &leftInsertion, 5.4, "LRP 32");
  REQUIRE(leftText != nullptr);
  leftText->text_height = 1.0;
  leftText->attachment = 4;
  leftText->x_axis_dir = {0.0, 1.0, 0.0};
  leftText->rect_height = 1.0;
  const dwg_point_3d leftPoints[2] = {{40.0, 0.0, 0.0}, {40.0, 11.44, 0.0}};
  Dwg_Entity_LEADER* leftLeader = dwg_add_LEADER(header, 2, leftPoints, leftText, 0);
  REQUIRE(leftLeader != nullptr);
  leftLeader->hookline_on = 1;
  leftLeader->hookline_dir = 1;
  leftLeader->annot_type = 0;
  leftLeader->x_direction = {0.0, 1.0, 0.0};
  leftLeader->dimasz = 0.2;

  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(path.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState imported;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(imported, path.c_str(), log, /*asDxf=*/false));
  REQUIRE(imported.drawing.cadMultileaders.size() == 2);
  const auto findCallout = [&](const char* text) -> const CadMultileader* {
    const auto found = std::find_if(imported.drawing.cadMultileaders.begin(), imported.drawing.cadMultileaders.end(),
                                    [&](const CadMultileader& callout) {
                                      return callout.label.text.find(text) != std::string::npos;
                                    });
    return found == imported.drawing.cadMultileaders.end() ? nullptr : &*found;
  };
  const CadMultileader* rightText = findCallout("LRP 31");
  const CadMultileader* leftCallout = findCallout("LRP 32");
  REQUIRE(rightText != nullptr);
  REQUIRE(leftCallout != nullptr);
  CHECK(rightText->label.mtextAttach == 6);
  CHECK(leftCallout->label.mtextAttach == 4);
  for (const CadMultileader* callout : {rightText, leftCallout}) {
    REQUIRE(callout->pathXyz.size() == 9);
    const size_t outer = callout->pathXyz.size() - 6;
    const size_t landing = callout->pathXyz.size() - 3;
    const double hookX = callout->pathXyz[outer] - callout->pathXyz[landing];
    const double hookY = callout->pathXyz[outer + 1] - callout->pathXyz[landing + 1];
    const double towardArrowX = callout->pathXyz[outer - 3] - callout->pathXyz[landing];
    const double towardArrowY = callout->pathXyz[outer - 2] - callout->pathXyz[landing + 1];
    CHECK(hookX * towardArrowX + hookY * towardArrowY > 0.0);
  }
}

TEST_CASE("Native MULTILEADER scale contexts restore GoSurvey scale visibility (REQ-384)",
          "[dwg][libredwg][req384]") {
  ScratchDir dir("dwg-native-mleader-scales");
  const auto p = (dir.path / "native-mleader-scales.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  st.drawing.annotationScales = {{"1:10", 1.f, 10.f}, {"1:50", 1.f, 50.f}};
  st.currentAnnotationScaleIndex = 0;
  CadMultileader ml{};
  ml.annotative = true;
  ml.arrowSizeWorld = 0.06f;
  ml.labelWidthWorld = 16.f;
  ml.labelHeightWorld = 2.f;
  ml.annotativeVisibleScaleNames = {"1:50"};
  ml.pathXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.mtextAttach = 3;
  ml.label.insX = 10.f;
  ml.label.text = "Scale-specific callout";
  ml.label.boxMinX = 10.f;
  ml.label.boxMinY = -1.f;
  ml.label.boxMaxX = 26.f;
  ml.label.boxMaxY = 1.f;
  st.drawing.cadMultileaders.push_back(std::move(ml));
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  Dwg_Object* mleaderObject = nullptr;
  Dwg_Object_Entity* mleader = nullptr;
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    Dwg_Object& obj = dwg.object[oi];
    if (obj.fixedtype == DWG_TYPE_MULTILEADER && obj.tio.entity != nullptr) {
      mleaderObject = &obj;
      mleader = obj.tio.entity;
      break;
    }
  }
  REQUIRE(mleader != nullptr);
  REQUIRE(mleader->tio.MULTILEADER != nullptr);
  CHECK(mleader->tio.MULTILEADER->ctx.content.txt.width == Catch::Approx(16.f));
  CHECK(mleader->tio.MULTILEADER->ctx.text_height == Catch::Approx(2.f));
  StripEntityEed(mleaderObject);
  REQUIRE((dwg_write_file(p.c_str(), &dwg) & DWG_ERR_CRITICAL) == 0);
  dwg_free(&dwg);

  AppCommandState imported;
  REQUIRE(ImportLibreCadFile(imported, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(imported.drawing.cadMultileaders.size() == 1);
  CHECK(imported.drawing.cadMultileaders[0].annotative);
  CHECK(imported.drawing.cadMultileaders[0].arrowSizeWorld == Catch::Approx(0.06f));
  CHECK(imported.drawing.cadMultileaders[0].labelWidthWorld == Catch::Approx(16.f));
  CHECK(imported.drawing.cadMultileaders[0].labelHeightWorld == Catch::Approx(2.f));
  CHECK(imported.drawing.cadMultileaders[0].label.mtextAttach == 3);
  CHECK(imported.drawing.cadMultileaders[0].annotativeVisibleScaleNames == std::vector<std::string>{"1:50"});
}

TEST_CASE("Multileader annotative flag persists through GsIo (issue #622)", "[issue622][gsio]") {
  AppCommandState src;
  CadMultileader ml{};
  ml.annotative = true;
  ml.arrowSizeWorld = 0.06f;
  ml.labelWidthWorld = 5.f;
  ml.labelHeightWorld = 1.f;
  ml.pathXyz = {0.f, 0.f, 0.f, 5.f, 0.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.text = "A";
  src.drawing.cadMultileaders.push_back(std::move(ml));
  src.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(src), log));
  REQUIRE(back.drawing.cadMultileaders.size() == 1);
  CHECK(back.drawing.cadMultileaders[0].annotative);
  CHECK(back.drawing.cadMultileaders[0].arrowSizeWorld == Catch::Approx(0.06f));
  CHECK(back.drawing.cadMultileaders[0].labelWidthWorld == Catch::Approx(5.f));
  CHECK(back.drawing.cadMultileaders[0].labelHeightWorld == Catch::Approx(1.f));
}

TEST_CASE("Multileader without an imported arrow override inherits its style size (REQ-367)",
          "[dwg][issue619]") {
  const CadMultileader multileader{};
  CHECK(multileader.arrowSizeWorld == 0.f);
}

TEST_CASE("annotativeVisibleScaleNames persist through GsIo for block, hatch, and multileader (issue #622)",
          "[issue622][gsio]") {
  AppCommandState src;
  CadBlockDefinition def;
  def.name = "SYM";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  src.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "SYM";
  ref.annotative = true;
  ref.annotativeVisibleScaleNames = {"1:20"};
  src.drawing.cadBlockRefs.push_back(std::move(ref));
  src.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});

  CadFilledRegion fr;
  fr.loopStart = {0};
  fr.vertsXyz = {0.0, 0.0, 0.0, 4.0, 0.0, 0.0, 4.0, 4.0, 0.0, 0.0, 4.0, 0.0};
  fr.annotative = true;
  fr.annotativeVisibleScaleNames = {"1:10", "1:50"};
  src.drawing.cadFilledRegions.push_back(std::move(fr));
  src.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});

  CadMultileader ml{};
  ml.annotative = true;
  ml.annotativeVisibleScaleNames = {"1:50"};
  ml.pathXyz = {0.f, 0.f, 0.f, 4.f, 0.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.text = "Note";
  src.drawing.cadMultileaders.push_back(std::move(ml));
  src.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(src), log));
  REQUIRE(back.drawing.cadBlockRefs.size() == 1);
  REQUIRE(back.drawing.cadBlockRefs[0].annotativeVisibleScaleNames.size() == 1);
  CHECK(back.drawing.cadBlockRefs[0].annotativeVisibleScaleNames[0] == "1:20");
  REQUIRE(back.drawing.cadFilledRegions.size() == 1);
  REQUIRE(back.drawing.cadFilledRegions[0].annotativeVisibleScaleNames.size() == 2);
  CHECK(back.drawing.cadFilledRegions[0].annotativeVisibleScaleNames[0] == "1:10");
  CHECK(back.drawing.cadFilledRegions[0].annotativeVisibleScaleNames[1] == "1:50");
  REQUIRE(back.drawing.cadMultileaders.size() == 1);
  REQUIRE(back.drawing.cadMultileaders[0].annotativeVisibleScaleNames.size() == 1);
  CHECK(back.drawing.cadMultileaders[0].annotativeVisibleScaleNames[0] == "1:50");
}

TEST_CASE("DWG annotation scale list persists through GsIo (issue #622)", "[issue622][gsio]") {
  AppCommandState src;
  CadAnnotationScale s;
  s.name = "1:20";
  s.paperUnits = 1.f;
  s.drawingUnits = 20.f;
  src.drawing.annotationScales.push_back(std::move(s));
  src.currentAnnotationScaleIndex = 0;
  std::vector<std::string> log;
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(src), log));
  REQUIRE(back.drawing.annotationScales.size() == 1);
  CHECK(back.drawing.annotationScales[0].name == "1:20");
  CHECK(back.drawing.annotationScales[0].drawingUnits == Catch::Approx(20.f));
  CHECK(back.currentAnnotationScaleIndex == 0);
}

TEST_CASE("SyncCurrentAnnotationScaleIndex picks scale closest to plot scale (issue #622)", "[issue622][gsio]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 20.f;
  CadAnnotationScale a;
  a.name = "1:10";
  a.paperUnits = 1.f;
  a.drawingUnits = 10.f;
  CadAnnotationScale b;
  b.name = "1:20";
  b.paperUnits = 1.f;
  b.drawingUnits = 20.f;
  st.drawing.annotationScales.push_back(a);
  st.drawing.annotationScales.push_back(b);
  st.currentAnnotationScaleIndex = -1;
  SyncCurrentAnnotationScaleIndex(st);
  REQUIRE(st.currentAnnotationScaleIndex == 1);
}

TEST_CASE("Dynamic anonymous *U INSERT round-trips as cadBlockRef (issue #618)", "[dwg][libredwg][issue618]") {
  ScratchDir dir("dwg-dynamic-u-block");
  const auto p = (dir.path / "dynu.dwg").string();
  AppCommandState st;
  CadBlockDefinition def;
  def.name = "*U42";
  def.dynamicAnonymous = true;
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 2.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "*U42";
  ref.dynamicCanonicalName = "DOOR";
  ref.xf.x = 3.f;
  ref.xf.y = 4.f;
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.blockDefs.size() == 1);
  CHECK(in.drawing.blockDefs[0].name == "*U42");
  CHECK(in.drawing.blockDefs[0].dynamicAnonymous);
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  CHECK(in.drawing.cadBlockRefs[0].defName == "*U42");
  CHECK(in.drawing.cadBlockRefs[0].xf.x == Catch::Approx(3.f));
  CHECK(in.drawing.cadBlockRefs[0].xf.y == Catch::Approx(4.f));
  CHECK(in.drawing.userLinesFlat.empty());
}

TEST_CASE("Foreign DWG with *U INSERT imports as block ref not exploded geometry (issue #618)",
          "[dwg][libredwg][issue618]") {
  ScratchDir dir("dwg-foreign-dynamic-u");
  const auto p = (dir.path / "foreign.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  auto* ms = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(ms != nullptr);

  Dwg_Object_BLOCK_HEADER* ublk = dwg_add_BLOCK_HEADER(dwg, "*U99");
  REQUIRE(ublk != nullptr);
  ublk->anonymous = 1;
  dwg_add_BLOCK(ublk, "*U99");
  dwg_point_3d a{0.0, 0.0, 0.0};
  dwg_point_3d b{5.0, 0.0, 0.0};
  dwg_add_LINE(ublk, &a, &b);
  dwg_add_ENDBLK(ublk);

  dwg_point_3d ins{10.0, 20.0, 0.0};
  REQUIRE(dwg_add_INSERT(ms, &ins, "*U99", 1.0, 1.0, 1.0, 0.0) != nullptr);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  CHECK(in.drawing.cadBlockRefs[0].defName == "*U99");
  CHECK(in.drawing.cadBlockRefs[0].xf.x == Catch::Approx(10.f));
  CHECK(in.drawing.cadBlockRefs[0].xf.y == Catch::Approx(20.f));
  CHECK(in.drawing.userLinesFlat.empty());
  REQUIRE(in.drawing.blockDefs.size() == 1);
  CHECK(in.drawing.blockDefs[0].dynamicAnonymous);
}

TEST_CASE("GoSurvey linear dynamic block exports evaluation graph at R2004 (issue #618 inc3)",
          "[dwg][libredwg][issue618][inc3]") {
  ScratchDir dir("dwg-gosurvey-dynamic-export");
  const auto p = (dir.path / "dynexport.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2004;
  CadBlockDefinition def;
  def.name = "STRETCH_DOOR";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 2.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  CadBlockParameter len;
  len.name = "Width";
  len.kind = CadBlockParamKind::Linear;
  len.value = 2.f;
  len.minValue = 0.f;
  len.maxValue = 10.f;
  def.parameters.push_back(len);
  CadBlockAction stretch;
  stretch.kind = CadBlockActionKind::Stretch;
  stretch.paramName = "Width";
  stretch.originX = 0.f;
  stretch.originY = 0.f;
  stretch.dirX = 1.f;
  stretch.dirY = 0.f;
  stretch.threshold = 0.f;
  def.actions.push_back(stretch);
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "STRETCH_DOOR";
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  Dwg_Data rd;
  std::memset(&rd, 0, sizeof(rd));
  REQUIRE(dwg_read_file(p.c_str(), &rd) < DWG_ERR_CRITICAL);
  int nGraph = 0;
  int nLinear = 0;
  int nStretch = 0;
  for (BITCODE_BL i = 0; i < rd.num_objects; ++i) {
    const Dwg_Object* o = &rd.object[i];
    if (o->fixedtype == DWG_TYPE_EVALUATION_GRAPH)
      ++nGraph;
    if (o->fixedtype == DWG_TYPE_BLOCKLINEARPARAMETER)
      ++nLinear;
    if (o->fixedtype == DWG_TYPE_BLOCKSTRETCHACTION)
      ++nStretch;
  }
  CHECK(nGraph >= 1);
  CHECK(nLinear >= 1);
  CHECK(nStretch >= 1);
  dwg_free(&rd);
}

TEST_CASE("GoSurvey dynamic block DWG import restores parameters and actions (issue #618 inc4)",
          "[dwg][libredwg][issue618][inc4]") {
  ScratchDir dir("dwg-gosurvey-dynamic-import");
  const auto p = (dir.path / "dynimport.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2004;
  CadBlockDefinition def;
  def.name = "STRETCH_DOOR";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 2.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  CadBlockParameter len;
  len.name = "Width";
  len.kind = CadBlockParamKind::Linear;
  len.value = 2.f;
  len.minValue = 0.f;
  len.maxValue = 10.f;
  def.parameters.push_back(len);
  CadBlockAction stretch;
  stretch.kind = CadBlockActionKind::Stretch;
  stretch.paramName = "Width";
  stretch.originX = 0.f;
  stretch.originY = 0.f;
  stretch.dirX = 1.f;
  stretch.dirY = 0.f;
  def.actions.push_back(stretch);
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "STRETCH_DOOR";
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.blockDefs.size() == 1);
  CHECK(in.drawing.blockDefs[0].name == "STRETCH_DOOR");
  REQUIRE(in.drawing.blockDefs[0].parameters.size() >= 1);
  CHECK(in.drawing.blockDefs[0].parameters[0].name == "Width");
  CHECK(in.drawing.blockDefs[0].parameters[0].value == Catch::Approx(2.f).margin(0.01f));
  REQUIRE(in.drawing.blockDefs[0].actions.size() >= 1);
  CHECK(in.drawing.blockDefs[0].actions[0].kind == CadBlockActionKind::Stretch);
  CHECK(in.drawing.blockDefs[0].actions[0].paramName == "Width");
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  REQUIRE(in.drawing.cadBlockRefs[0].paramState.size() >= 1);
  CHECK(in.drawing.cadBlockRefs[0].paramState[0].name == "Width");
}

static int DwgLossCountForLabel(const AppCommandState& st, std::string_view needle) {
  for (const DwgExportLoss& l : ComputeDwgExportLosses(st)) {
    if (l.label.find(needle) != std::string::npos)
      return l.count;
  }
  return 0;
}

static void Issue618StretchDoorDef(CadBlockDefinition& def, float defaultWidth) {
  def.name = "STRETCH_DOOR";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, defaultWidth, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  CadBlockParameter len;
  len.name = "Width";
  len.kind = CadBlockParamKind::Linear;
  len.value = defaultWidth;
  len.minValue = 0.f;
  len.maxValue = 10.f;
  def.parameters.push_back(len);
  CadBlockAction stretch;
  stretch.kind = CadBlockActionKind::Stretch;
  stretch.paramName = "Width";
  stretch.originX = 0.f;
  stretch.originY = 0.f;
  stretch.dirX = 1.f;
  stretch.dirY = 0.f;
  def.actions.push_back(stretch);
}

TEST_CASE("GoSurvey dynamic block DWG round trip writes INSERT param distance (issue #618 inc5)",
          "[dwg][libredwg][issue618][inc5]") {
  ScratchDir dir("dwg-gosurvey-dynamic-roundtrip");
  const auto p = (dir.path / "instparam.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2004;
  CadBlockDefinition def;
  Issue618StretchDoorDef(def, 2.f);
  st.drawing.blockDefs.push_back(def);
  CadBlockRef ref;
  ref.defName = "STRETCH_DOOR";
  CadBlockParameter inst = def.parameters[0];
  inst.value = 4.f;
  ref.paramState.push_back(inst);
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.blockDefs.size() == 1);
  REQUIRE(in.drawing.blockDefs[0].parameters.size() >= 1);
  CHECK(in.drawing.blockDefs[0].parameters[0].value == Catch::Approx(4.f).margin(0.02f));
}

TEST_CASE("DWG export loss summary names dynamic-block gaps at R2004 (issue #618 inc5 / #614)",
          "[dwg][libredwg][issue618][inc5][issue614]") {
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2004;
  CadBlockDefinition def;
  Issue618StretchDoorDef(def, 2.f);
  st.drawing.blockDefs.push_back(def);
  CadBlockRef ref;
  ref.defName = "STRETCH_DOOR";
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  CHECK(DwgLossCountForLabel(st, "entity associations") >= 1);
  CHECK(DwgLossCountForLabel(st, "evaluation graph requires R2004") == 0);

  AppCommandState visSt;
  visSt.dwgExportVersion = DwgSaveVersion::R2004;
  CadBlockDefinition visDef;
  Issue618StretchDoorDef(visDef, 2.f);
  visDef.visibilityStates = {"Open", "Closed"};
  visSt.drawing.blockDefs.push_back(std::move(visDef));
  CHECK(DwgLossCountForLabel(visSt, "visibility dynamic parameters") >= 1);

  AppCommandState conflictSt;
  conflictSt.dwgExportVersion = DwgSaveVersion::R2004;
  CadBlockDefinition conflictDef;
  Issue618StretchDoorDef(conflictDef, 2.f);
  conflictSt.drawing.blockDefs.push_back(conflictDef);
  CadBlockRef r1;
  r1.defName = "STRETCH_DOOR";
  CadBlockParameter p1 = conflictDef.parameters[0];
  p1.value = 3.f;
  r1.paramState.push_back(p1);
  CadBlockRef r2;
  r2.defName = "STRETCH_DOOR";
  CadBlockParameter p2 = conflictDef.parameters[0];
  p2.value = 5.f;
  r2.paramState.push_back(p2);
  conflictSt.drawing.cadBlockRefs.push_back(std::move(r1));
  conflictSt.drawing.cadBlockRefs.push_back(std::move(r2));
  conflictSt.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  conflictSt.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  CHECK(DwgLossCountForLabel(conflictSt, "conflicting dynamic parameter") == 2);
}

TEST_CASE("Foreign dynamic insert draws evaluated *U geometry not default size (issue #618 inc2)",
          "[dwg][libredwg][issue618][inc2]") {
  ScratchDir dir("dwg-dynamic-golden-display");
  const auto p = (dir.path / "golden.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  auto* ms = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(ms != nullptr);

  Dwg_Object_BLOCK_HEADER* door = dwg_add_BLOCK_HEADER(dwg, "DOOR");
  REQUIRE(door != nullptr);
  dwg_add_BLOCK(door, "DOOR");
  dwg_point_3d d0{0.0, 0.0, 0.0};
  dwg_point_3d d1{1.0, 0.0, 0.0};
  dwg_add_LINE(door, &d0, &d1);
  dwg_add_ENDBLK(door);

  Dwg_Object_BLOCK_HEADER* ublk = dwg_add_BLOCK_HEADER(dwg, "*U1");
  REQUIRE(ublk != nullptr);
  ublk->anonymous = 1;
  dwg_add_BLOCK(ublk, "*U1");
  dwg_point_3d u1{0.0, 0.0, 0.0};
  dwg_point_3d u2{5.0, 0.0, 0.0};
  dwg_add_LINE(ublk, &u1, &u2);
  dwg_add_ENDBLK(ublk);

  dwg_point_3d ins{0.0, 0.0, 0.0};
  REQUIRE(dwg_add_INSERT(ms, &ins, "*U1", 1.0, 1.0, 1.0, 0.0) != nullptr);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(st.drawing.cadBlockRefs.size() == 1);
  CHECK(st.drawing.cadBlockRefs[0].defName == "*U1");
  REQUIRE(st.drawing.blockDefs.size() == 1);
  CHECK(st.drawing.blockDefs[0].name == "*U1");
  std::vector<CadBlockWorldSeg> segs;
  CadBlockCollectWorldLines(st.drawing.blockDefs, st.drawing.cadBlockRefs[0], EntityAttributes{}, &segs);
  REQUIRE(segs.size() == 1);
  const float span =
      std::hypot(segs[0].x1 - segs[0].x0, segs[0].y1 - segs[0].y0);
  CHECK(span == Catch::Approx(5.f).margin(0.01f));
  CHECK(st.drawing.userLinesFlat.empty());
}

TEST_CASE("Named block INSERT re-imports as cadBlockRef without trailer (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-block-insert-ref");
  const auto p = (dir.path / "blk.dwg").string();
  AppCommandState st;
  CadBlockDefinition def;
  def.name = "ANNO_SYM";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "ANNO_SYM";
  ref.annotative = true;
  ref.xf.x = 5.f;
  ref.xf.y = 10.f;
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.blockDefs.size() == 1);
  CHECK(in.drawing.blockDefs[0].name == "ANNO_SYM");
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  CHECK(in.drawing.cadBlockRefs[0].defName == "ANNO_SYM");
  CHECK(in.drawing.cadBlockRefs[0].xf.x == Catch::Approx(5.f));
  CHECK(in.drawing.cadBlockRefs[0].xf.y == Catch::Approx(10.f));
  CHECK(in.drawing.cadBlockRefs[0].annotative);
  CHECK(in.drawing.userLinesFlat.empty());
}

TEST_CASE("Paper-space named INSERT round-trips as paperBlockRef (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-paper-block-insert");
  const auto p = (dir.path / "paper-blk.dwg").string();
  AppCommandState st;
  CadBlockDefinition def;
  def.name = "TITLE_BLK";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 2.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(std::move(def));
  PaperLayout sheet;
  sheet.name = "Sheet1";
  CadBlockRef ref;
  ref.defName = "TITLE_BLK";
  ref.annotative = true;
  ref.xf.x = 1.25f;
  ref.xf.y = 0.5f;
  ref.xf.rotZ = 0.25f;
  sheet.paperBlockRefs.push_back(std::move(ref));
  sheet.paperBlockRefAttrs.push_back(EntityAttributes{});
  st.drawing.paperLayouts.push_back(std::move(sheet));
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  REQUIRE(in.drawing.paperLayouts[0].paperBlockRefs.size() == 1);
  CHECK(in.drawing.paperLayouts[0].paperBlockRefs[0].defName == "TITLE_BLK");
  CHECK(in.drawing.paperLayouts[0].paperBlockRefs[0].xf.x == Catch::Approx(1.25f));
  CHECK(in.drawing.paperLayouts[0].paperBlockRefs[0].xf.y == Catch::Approx(0.5f));
  CHECK(in.drawing.paperLayouts[0].paperBlockRefs[0].xf.rotZ == Catch::Approx(0.25f).margin(0.001f));
  CHECK(in.drawing.paperLayouts[0].paperBlockRefs[0].annotative);
  CHECK(in.drawing.cadBlockRefs.empty());
}

TEST_CASE("Nested block INSERT in definition round-trips through DWG (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-nested-block-insert");
  const auto p = (dir.path / "nested-blk.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2000;
  CadBlockDefinition leaf;
  leaf.name = "NEST_LEAF";
  leaf.content.userLinesFlat = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f};
  leaf.content.userLineAttrs.push_back(EntityAttributes{});
  CadBlockDefinition parent;
  parent.name = "NEST_PARENT";
  parent.content.userLinesFlat = {0.f, 0.f, 0.f, 0.f, 1.f, 0.f};
  parent.content.userLineAttrs.push_back(EntityAttributes{});
  CadBlockNested nested;
  nested.defName = "NEST_LEAF";
  nested.xf.x = 4.f;
  nested.xf.y = 2.f;
  nested.xf.rotZ = 0.5f;
  parent.content.nested.push_back(std::move(nested));
  st.drawing.blockDefs.push_back(std::move(leaf));
  st.drawing.blockDefs.push_back(std::move(parent));
  CadBlockRef top;
  top.defName = "NEST_PARENT";
  top.xf.x = 10.f;
  top.xf.y = 20.f;
  st.drawing.cadBlockRefs.push_back(std::move(top));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data exported;
  std::memset(&exported, 0, sizeof(exported));
  REQUIRE(dwg_read_file(p.c_str(), &exported) < DWG_ERR_CRITICAL);
  Dwg_Object* parentBlkObj = nullptr;
  int nestedLeafInserts = 0;
  for (BITCODE_BL i = 0; i < exported.num_objects; ++i) {
    const Dwg_Object* o = &exported.object[i];
    if (o->fixedtype == DWG_TYPE_BLOCK_HEADER && o->tio.object != nullptr &&
        o->tio.object->tio.BLOCK_HEADER != nullptr) {
      const std::string nm =
          libredwgcad_detail::DecodeDwgString(o->tio.object->tio.BLOCK_HEADER->name, false);
      if (nm == "NEST_PARENT")
        parentBlkObj = const_cast<Dwg_Object*>(o);
    }
    if (o->fixedtype != DWG_TYPE_INSERT || o->tio.entity == nullptr || o->tio.entity->tio.INSERT == nullptr)
      continue;
    const Dwg_Entity_INSERT* ins = o->tio.entity->tio.INSERT;
    if (ins->block_header == nullptr)
      continue;
    Dwg_Object* blk = dwg_resolve_handle_silent(&exported, ins->block_header->absolute_ref);
    if (blk == nullptr || blk->tio.object == nullptr || blk->tio.object->tio.BLOCK_HEADER == nullptr)
      continue;
    const std::string refName =
        libredwgcad_detail::DecodeDwgString(blk->tio.object->tio.BLOCK_HEADER->name, false);
    if (refName == "NEST_LEAF")
      ++nestedLeafInserts;
  }
  int ownedNestedInserts = 0;
  if (parentBlkObj != nullptr) {
    for (Dwg_Object* e = get_first_owned_entity(parentBlkObj); e != nullptr;
         e = get_next_owned_entity(parentBlkObj, e)) {
      if (e->fixedtype == DWG_TYPE_INSERT)
        ++ownedNestedInserts;
    }
  }
  dwg_free(&exported);
  REQUIRE(nestedLeafInserts >= 1);
  REQUIRE(ownedNestedInserts == 1);

  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.blockDefs.size() == 2);
  const CadBlockDefinition* parentIn = nullptr;
  for (const CadBlockDefinition& d : in.drawing.blockDefs) {
    if (d.name == "NEST_PARENT")
      parentIn = &d;
  }
  REQUIRE(parentIn != nullptr);
  REQUIRE(parentIn->content.nested.size() == 1);
  CHECK(parentIn->content.nested[0].defName == "NEST_LEAF");
  CHECK(parentIn->content.nested[0].xf.x == Catch::Approx(4.f));
  CHECK(parentIn->content.nested[0].xf.y == Catch::Approx(2.f));
  CHECK(parentIn->content.nested[0].xf.rotZ == Catch::Approx(0.5f).margin(0.001f));
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  CHECK(in.drawing.cadBlockRefs[0].defName == "NEST_PARENT");
}

TEST_CASE("Native DWG nested INSERT in block definition imports as nested (issue #622)",
          "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-native-nested");
  const auto p = (dir.path / "native-nested.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  auto* mhdr = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(mhdr != nullptr);

  Dwg_Object_BLOCK_HEADER* leafHdr = dwg_add_BLOCK_HEADER(dwg, "CHILD_BLK");
  REQUIRE(leafHdr != nullptr);
  dwg_add_BLOCK(leafHdr, "CHILD_BLK");
  dwg_point_3d a{0.0, 0.0, 0.0};
  dwg_point_3d b{1.0, 0.0, 0.0};
  dwg_add_LINE(leafHdr, &a, &b);
  dwg_add_ENDBLK(leafHdr);

  Dwg_Object_BLOCK_HEADER* parentHdr = dwg_add_BLOCK_HEADER(dwg, "PARENT_BLK");
  REQUIRE(parentHdr != nullptr);
  dwg_add_BLOCK(parentHdr, "PARENT_BLK");
  dwg_point_3d insNested{3.0, 4.0, 0.0};
  REQUIRE(dwg_add_INSERT(parentHdr, &insNested, "CHILD_BLK", 1.0, 1.0, 1.0, 0.0) != nullptr);
  dwg_add_ENDBLK(parentHdr);

  dwg_point_3d insTop{10.0, 20.0, 0.0};
  REQUIRE(dwg_add_INSERT(mhdr, &insTop, "PARENT_BLK", 1.0, 1.0, 1.0, 0.0) != nullptr);

  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  const CadBlockDefinition* parentIn = nullptr;
  for (const CadBlockDefinition& d : in.drawing.blockDefs) {
    if (d.name == "PARENT_BLK")
      parentIn = &d;
  }
  REQUIRE(parentIn != nullptr);
  REQUIRE(parentIn->content.nested.size() == 1);
  CHECK(parentIn->content.nested[0].defName == "CHILD_BLK");
  CHECK(parentIn->content.nested[0].xf.x == Catch::Approx(3.f));
  CHECK(parentIn->content.nested[0].xf.y == Catch::Approx(4.f));
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  CHECK(in.drawing.cadBlockRefs[0].defName == "PARENT_BLK");
}

TEST_CASE("GsIo syncs missing currentAnnotationScaleIndex on load (issue #622)", "[issue622][gsio]") {
  AppCommandState src;
  src.drawing.modelUnitsPerPlottedInch = 25.f;
  CadAnnotationScale s;
  s.name = "1:25";
  s.paperUnits = 1.f;
  s.drawingUnits = 25.f;
  src.drawing.annotationScales.push_back(s);
  src.currentAnnotationScaleIndex = 0;
  std::vector<std::string> log;
  std::string json = SerializeGoSurveyJson(src);
  const auto pos = json.find("\"currentAnnotationScaleIndex\"");
  if (pos != std::string::npos) {
    const auto lineEnd = json.find('\n', pos);
    json.erase(pos, lineEnd == std::string::npos ? std::string::npos : lineEnd - pos + 1);
  }
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, json, log));
  REQUIRE(back.drawing.annotationScales.size() == 1);
  REQUIRE(back.currentAnnotationScaleIndex == 0);
}

TEST_CASE("MultileaderStyle persists through GsIo JSON (issue #619)", "[issue619][gsio]") {
  AppCommandState src;
  src.drawing.activeMultileaderStyle.textSizeInches = 0.14f;
  src.drawing.activeMultileaderStyle.arrowSizeInches = 0.12f;
  std::vector<std::string> log;
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(src), log));
  CHECK(back.drawing.activeMultileaderStyle.textSizeInches == Catch::Approx(0.14f));
  CHECK(back.drawing.activeMultileaderStyle.arrowSizeInches == Catch::Approx(0.12f));
}

TEST_CASE("CadMultileader extra leader paths persist through GsIo (issue #619)",
          "[issue619][gsio]") {
  AppCommandState src;
  CadMultileader ml{};
  ml.pathXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  ml.extraLeaderPaths.push_back({5.f, 8.f, 0.f, 10.f, 0.f, 0.f});
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.insX = 10.f;
  ml.label.insY = 0.f;
  ml.label.text = "Callout";
  src.drawing.cadMultileaders.push_back(std::move(ml));
  src.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(src), log));
  REQUIRE(back.drawing.cadMultileaders.size() == 1);
  REQUIRE(back.drawing.cadMultileaders[0].extraLeaderPaths.size() == 1);
  CHECK(back.drawing.cadMultileaders[0].extraLeaderPaths[0].size() == 6);
}

TEST_CASE("CadMultileader persists through GsIo JSON round trip (REQ-367, issue #619)",
          "[issue619][gsio]") {
  AppCommandState src;
  CadMultileader ml{};
  ml.pathXyz = {1.f, 2.f, 0.f, 11.f, 2.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.insX = 11.f;
  ml.label.insY = 2.f;
  ml.label.text = "Easement callout";
  ml.label.boxMinX = 11.f;
  ml.label.boxMinY = 1.f;
  ml.label.boxMaxX = 22.f;
  ml.label.boxMaxY = 2.5f;
  src.drawing.cadMultileaders.push_back(std::move(ml));
  EntityAttributes at{};
  at.layer = "C-ANNO-TEXT";
  src.drawing.cadMultileaderAttrs.push_back(at);
  std::vector<std::string> log;
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(src), log));
  REQUIRE(back.drawing.cadMultileaders.size() == 1);
  REQUIRE(back.drawing.cadMultileaderAttrs.size() == 1);
  CHECK(back.drawing.cadMultileaders[0].pathXyz.size() == 6);
  CHECK(back.drawing.cadMultileaders[0].label.text == "Easement callout");
  CHECK(back.drawing.cadMultileaderAttrs[0].layer == "C-ANNO-TEXT");
}

TEST_CASE("ExportDwgFile writes a CadTable as grid lines and MTEXT (issue #616)",
          "[dwg][libredwg][issue616]") {
  ScratchDir dir("dwg-table-export");
  const auto p = (dir.path / "table.dwg").string();
  AppCommandState st;
  CadTable table;
  table.cols = 2;
  table.width = 20.f;
  table.height = 8.f;
  table.cells = {"A1", "B1", "A2", "B2"};
  st.drawing.cadTables.push_back(table);
  st.drawing.cadTableAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(CountDwgEntities(DWG_TYPE_LINE, p.c_str()) >= 3);
  REQUIRE(CountDwgEntities(DWG_TYPE_MTEXT, p.c_str()) >= 4);
}

TEST_CASE("DWG export loss omits exportable tables (issue #616 / #614)", "[dwg][libredwg][issue616][issue614]") {
  AppCommandState st;
  CadTable table;
  table.cols = 2;
  table.cells = {"x", "y"};
  st.drawing.cadTables.push_back(table);
  for (const DwgExportLoss& l : ComputeDwgExportLosses(st)) {
    CHECK(l.label.find("table") == std::string::npos);
  }
}

TEST_CASE("ExportDwgFile writes a point-cloud extent box (issue #621)", "[dwg][libredwg][issue621]") {
  ScratchDir dir("dwg-pc-box");
  const auto p = (dir.path / "pc.dwg").string();
  AppCommandState st;
  auto pc = std::make_shared<CadPointCloud>();
  pc->sourcePath = "C:/surveys/site.e57";
  pc->pointsXyz = {0.0, 0.0, 0.0, 10.0, 5.0, 3.0};
  st.drawing.cadPointClouds.push_back(pc);
  st.drawing.cadPointCloudAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  CHECK(CountDwgEntities(DWG_TYPE_LINE, p.c_str()) == 12);
  for (const DwgExportLoss& l : ComputeDwgExportLosses(st))
    CHECK(l.label.find("point cloud") == std::string::npos);
}

// REQ-101 (D-2026-09-08-i) / ADR-054 Phase B (#441): the DWG-trailer document is the same `double`
// GsIo JSON tree as `.gst` (Phase A widened the stores it reads/writes) — a state-plane-magnitude
// coordinate must survive the trailer round trip within ±0.002 ft, not the pre-migration ±0.01 ft.
TEST_CASE("DWG trailer round-trips a state-plane coordinate within REQ-101 tolerance",
          "[dwg][libredwg][req101]") {
  ScratchDir dir("dwg-req101");
  const auto p = (dir.path / "stateplane.dwg").string();
  AppCommandState st;
  st.drawing.userLinesFlat = {2034567.891234, 891234.567891, 0.0, 2034577.891234, 891234.567891, 0.0};
  st.drawing.userLineAttrs = {EntityAttributes{}};
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userLinesFlat.size() == 6);
  // Local storage invariant: world = local + worldDocumentOrigin (a state-plane-magnitude
  // coordinate rebases on load, per CadCoordinateFrame — that is unrelated to REQ-101's precision
  // guarantee, which this test checks in world space).
  CHECK(in.drawing.userLinesFlat[0] + in.drawing.worldDocumentOriginX == Catch::Approx(2034567.891234).margin(0.002));
  CHECK(in.drawing.userLinesFlat[1] + in.drawing.worldDocumentOriginY == Catch::Approx(891234.567891).margin(0.002));
  CHECK(in.drawing.userLinesFlat[3] + in.drawing.worldDocumentOriginX == Catch::Approx(2034577.891234).margin(0.002));
}

// A DWG saved by a pre-migration build stored coordinates as `float` before writing the trailer
// JSON, so its text already carries only `float` resolution (~0.008 ft at state-plane magnitude).
// Loading such a file today must not error and must still land within the old, documented ±0.01 ft
// — the trailer JSON shape did not change, so there is no format-version gate to fail open on.
TEST_CASE("A legacy float-precision DWG trailer still loads within the old REQ-101 tolerance",
          "[dwg][libredwg][req101]") {
  ScratchDir dir("dwg-legacy");
  const auto p = (dir.path / "legacy.dwg").string();

  const double trueX = 2034567.891234;
  const double trueY = 891234.567891;
  const double legacyX = static_cast<double>(static_cast<float>(trueX));
  const double legacyY = static_cast<double>(static_cast<float>(trueY));

  AppCommandState legacy;
  legacy.drawing.userLinesFlat = {legacyX, legacyY, 0.0, legacyX + 10.0, legacyY, 0.0};
  legacy.drawing.userLineAttrs = {EntityAttributes{}};
  const std::string json = SerializeGoSurveyJson(legacy);

  // Mirrors DwgIo.cpp's private trailer layout (REQ-175 / ADR-044): a placeholder "DWG" prefix +
  // JSON document + 8-byte little-endian length + the 16-byte magic. TryGoSurveyDwgPayloadFromBytes
  // only inspects the trailer, so the prefix need not be real LibreDWG bytes.
  static constexpr unsigned char kMagic[16] = {'G', 'O', 'S', 'U', 'R', 'V', 'E', 'Y',
                                                '_', 'D', 'O', 'C', 'v', '1', '\n', '\0'};
  {
    std::ofstream f(p, std::ios::binary);
    f << "not-a-real-dwg-prefix";
    f.write(json.data(), static_cast<std::streamsize>(json.size()));
    std::uint64_t n = static_cast<std::uint64_t>(json.size());
    unsigned char b[8];
    for (int i = 0; i < 8; ++i)
      b[static_cast<size_t>(i)] = static_cast<unsigned char>((n >> (8 * i)) & 0xFFu);
    f.write(reinterpret_cast<const char*>(b), 8);
    f.write(reinterpret_cast<const char*>(kMagic), sizeof(kMagic));
  }

  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userLinesFlat.size() == 6);
  // Local storage invariant: world = local + worldDocumentOrigin.
  CHECK(in.drawing.userLinesFlat[0] + in.drawing.worldDocumentOriginX == Catch::Approx(trueX).margin(0.01));
  CHECK(in.drawing.userLinesFlat[1] + in.drawing.worldDocumentOriginY == Catch::Approx(trueY).margin(0.01));
}

// REQ-101 Phase F (#447): SurveyPoint::easting/northing/elevation widened `float` -> `double`. A
// survey point round-tripped through DXF POINT + GOSURVEY XDATA (1071 id / 1070 labelStyle / 1000
// desc, the format ADR-005/REQ-023 use) must land within +/-0.002 ft of a state-plane-magnitude
// value — the same guarantee Phase B already proved for plain LINE/CIRCLE geometry. Before this
// phase, DxfIo.cpp's reader narrowed `wx - worldDocumentOriginX` through `static_cast<float>` when
// rebuilding the point (float resolves ~0.008 ft at this magnitude), so this assertion would have
// failed at the old code with a margin tighter than 0.008.
TEST_CASE("DXF survey point XDATA round-trips a state-plane coordinate within REQ-101 tolerance",
          "[dxf][libredwg][req101][survey]") {
  ScratchDir dir("dxf-survey-req101");
  const auto p = (dir.path / "surveypoint.dxf").string();

  AppCommandState st;
  SurveyPoint sp;
  sp.id = 501;
  sp.easting = 2034567.891234;
  sp.northing = 891234.567891;
  sp.elevation = 456.789123;
  sp.description = "IPF";
  sp.rawDescription = "IPF";
  sp.layer = "0";
  sp.labelStyle = SurveyPointLabelStyle::None;  // no MTEXT needed for this round trip
  st.drawing.surveyPoints.push_back(sp);

  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));

  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.surveyPoints.size() == 1);

  // Local storage invariant: world = local + worldDocumentOrigin (a state-plane-magnitude
  // coordinate rebases on import) — REQ-101's guarantee is checked in world space, as the DWG-trailer
  // test above does for plain geometry.
  // `epsilon(0.0)` disables Catch2's default RELATIVE tolerance (~1.2e-3 of the larger operand) —
  // at a ~2e6 magnitude that alone is +/-2000+ ft, which would swallow the 0.002 ft absolute margin
  // entirely and let the test pass regardless of the actual error.
  const SurveyPoint& got = in.drawing.surveyPoints[0];
  CHECK(got.easting + in.drawing.worldDocumentOriginX == Catch::Approx(sp.easting).margin(0.002).epsilon(0.0));
  CHECK(got.northing + in.drawing.worldDocumentOriginY == Catch::Approx(sp.northing).margin(0.002).epsilon(0.0));
  CHECK(got.elevation == Catch::Approx(sp.elevation).margin(0.002).epsilon(0.0));
  CHECK(got.id == sp.id);
}

// REQ-101 Phase F (#447): SurveyPoint::easting/northing widened `float` -> `double`. The CSV
// importer computes each point's LOCAL coordinate as `worldE - worldDocumentOriginX` and stores it
// BEFORE the post-import rebase (`MaybeRebaseLargeCoordinates`) runs — so on a fresh document
// (origin still (0,0)) a state-plane-magnitude easting is assigned to `SurveyPoint::easting` at its
// FULL magnitude, then rebased afterward. With `easting` as `float`, that first assignment alone
// quantizes at ~0.008 ft (float spacing at 2e6), and the later rebase only rearranges an already
//-quantized value — it cannot recover the lost precision. This is the same "narrow-before-origin"
// hazard `regression-req101-origin-at-entry` pins for typed LINE points; this test pins the CSV
// import path for survey points and would have failed at the pre-Phase-F `float` field (error
// ~0.008-0.025 ft, outside +/-0.002 ft) — proven by reverting the field to `float` locally and
// re-running, then restored.
TEST_CASE("CSV import stores a state-plane survey point within REQ-101 tolerance", "[csv][survey][req101]") {
  ScratchDir dir("csv-survey-req101");
  const auto p = (dir.path / "points.csv").string();
  {
    std::ofstream f(p);
    // ENZ layout (no point-id column): E,N,Z. Same state-plane easting/northing
    // `regression-req101-origin-at-entry` uses for LINE — documented there to quantize to
    // 2000000.125 through a bare `float` cast (error 0.025 ft), so this value is known to expose
    // the hazard rather than happening to land within tolerance by luck.
    f << "2000000.10,500000.03,456.789123\n";
  }

  AppCommandState st;
  std::snprintf(st.surveyImportCsvPath, sizeof(st.surveyImportCsvPath), "%s", p.c_str());
  st.surveyImportCsvLayoutIdx = 3;  // ENZ (SurveyCsvLayoutFromUiIndex)
  st.surveyImportCsvSkipFirstRow = false;

  std::vector<std::string> log;
  REQUIRE(SurveyCsvImportFile(st, log));
  REQUIRE(st.drawing.surveyPoints.size() == 1);

  // Local storage invariant: world = local + worldDocumentOrigin — the point's magnitude triggers
  // the post-import rebase, so this checks the guarantee in world space, as the DWG-trailer test
  // above does for plain geometry.
  // `epsilon(0.0)`: see the DXF survey-point test above — without it Catch2's default RELATIVE
  // tolerance at this magnitude (~2000+ ft) would swallow the 0.002 ft margin entirely.
  const SurveyPoint& got = st.drawing.surveyPoints[0];
  CHECK(got.easting + st.drawing.worldDocumentOriginX == Catch::Approx(2000000.10).margin(0.002).epsilon(0.0));
  CHECK(got.northing + st.drawing.worldDocumentOriginY == Catch::Approx(500000.03).margin(0.002).epsilon(0.0));
  CHECK(got.elevation == Catch::Approx(456.789123).margin(0.002).epsilon(0.0));
}

TEST_CASE("DWG import refuses a non-DWG path", "[dwg][libredwg]") {
  ScratchDir dir("nodwg");
  const auto p = dir.path / "fake.dwg";
  {
    std::ofstream f(p, std::ios::binary);
    f << "not a dwg";
  }
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE_FALSE(ImportDwgFile(st, p.string().c_str(), log));
}

TEST_CASE("GoSurvey DWG preserves a survey point (REQ-175)", "[dwg][libredwg][req175]") {
  ScratchDir dir("svy");
  const auto p = (dir.path / "svy.dwg").string();
  AppCommandState st;
  OneLine(st);
  SurveyPoint pt;
  pt.id = 42;
  pt.easting = 100.f;
  pt.northing = 200.f;
  pt.elevation = 12.5f;
  pt.description = "IPF";
  pt.labelStyle = SurveyPointLabelStyle::None;
  st.drawing.surveyPoints.push_back(pt);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.surveyPoints.size() == 1);
  CHECK(in.drawing.surveyPoints[0].id == 42);
  CHECK(in.drawing.surveyPoints[0].easting == Catch::Approx(100.f).margin(0.05f));
  CHECK(in.drawing.surveyPoints[0].northing == Catch::Approx(200.f).margin(0.05f));
  CHECK(in.drawing.surveyPoints[0].elevation == Catch::Approx(12.5f).margin(0.05f));
  CHECK(in.drawing.surveyPoints[0].description == "IPF");
  REQUIRE(in.drawing.userLinesFlat.size() == 6);
}

// issue #167 — save staged the file beside the target then replaced it; the reopen-append race on
// the final (possibly sync-locked) path is gone, and no staging file is left behind.
TEST_CASE("DWG save overwrites an existing file with a full GoSurvey document (issue #167)",
          "[dwg][libredwg][issue167]") {
  ScratchDir dir("resave");
  const auto p = (dir.path / "resave.dwg").string();
  AppCommandState st;
  OneLine(st);
  SurveyPoint pt;
  pt.id = 7;
  pt.description = "REBAR";
  pt.labelStyle = SurveyPointLabelStyle::None;
  st.drawing.surveyPoints.push_back(pt);
  std::vector<std::string> log;

  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  st.drawing.surveyPoints[0].description = "IPF";
  REQUIRE(ExportDwgFile(st, p.c_str(), log));  // overwrite the existing target

  CHECK_FALSE(std::filesystem::exists(p + ".gosurvey-save.tmp"));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.surveyPoints.size() == 1);
  CHECK(in.drawing.surveyPoints[0].description == "IPF");
}

#if defined(_WIN32)
// issue #167 follow-up — re-opening the same std::ofstream after a failed append (clear() only)
// could leave MSVC's stream locale null and crash on write. Hold the staged DWG exclusively,
// release after the first retry sleep, and assert the trailer still lands.
TEST_CASE("DWG trailer append retries through a briefly locked staged file", "[dwg][io][issue167]") {
  ScratchDir dir("append-lock");
  const std::string stagedUtf8 = (dir.path / "staged.dwg").u8string();
  AppCommandState st;
  OneLine(st);
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, stagedUtf8.c_str(), log, false));

  const std::wstring wstaged = std::filesystem::u8path(stagedUtf8).wstring();
  const HANDLE lock =
      CreateFileW(wstaged.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                  FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);

  std::thread releaser([lock] {
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CloseHandle(lock);
  });

  REQUIRE(AppendGoSurveyPayloadToDwgFile(stagedUtf8.c_str(), st, log));
  releaser.join();

  AppCommandState loaded;
  REQUIRE(ImportDwgFile(loaded, stagedUtf8.c_str(), log));
  REQUIRE(loaded.drawing.userLinesFlat.size() == 6);
}
#endif

// issue #140 — the DWG layer table imported with garbled names / wrong colours / no linetypes.
TEST_CASE("LibreDWG decodes UTF-16LE (R2007+) table strings", "[dwg][libredwg][issue140]") {
  // The pre-fix code did std::string((char*)buf), which truncates a TU buffer at the first
  // NUL byte -> "P" instead of "Parcel Line", then the empty-name guard dropped the layer.
  const std::uint16_t wide[] = {'P', 'a', 'r', 'c', 'e', 'l', ' ', 'L', 'i', 'n', 'e', 0};
  CHECK(libredwgcad_detail::DecodeDwgString(wide, /*utf16le=*/true) == "Parcel Line");
  CHECK(libredwgcad_detail::DecodeDwgString("Parcel Line", /*utf16le=*/false) == "Parcel Line");
  CHECK(libredwgcad_detail::DecodeDwgString(nullptr, true).empty());
}

TEST_CASE("LibreDWG layer colour: negative ACI keeps its colour", "[dwg][libredwg][issue140]") {
  // method 0xc2 = entity/table default colour, index = signed ACI. A layer that is OFF stores a
  // negative ACI; the pre-fix code collapsed idx < 0 to "ByLayer", losing the colour.
  CHECK(libredwgcad_detail::ColorToStorage(3, 0xc2, 0) == "#00FF00");       // ACI 3 = green
  CHECK(libredwgcad_detail::ColorToStorage(-3, 0xc2, 0) == "#00FF00");      // off layer, same green
  CHECK(libredwgcad_detail::ColorToStorage(256, 0xc0, 0) == "ByLayer");
  CHECK(libredwgcad_detail::ColorToStorage(0, 0xc1, 0) == "ByBlock");
  CHECK(libredwgcad_detail::ColorToStorage(0, 0xc3, 0x1E90FFu) == "#1E90FF"); // true colour
  CHECK(libredwgcad_detail::ColorToStorage(0, 0xc3, 0) == "ByBlock");         // 0xc3 sentinel
  CHECK(libredwgcad_detail::ColorToStorage(256, 0xc3, 0x100u) == "ByLayer");  // 0xc3 sentinel
}

// issue #369 / D-2026-09-10-b — a Civil 3D parts-catalog file (pressure pipe / fitting /
// structure) stores no portable 3D geometry; its 3DSOLID is an empty placeholder and its class
// table is full of AECC_* custom classes. The importer names that skip for what it is rather than
// the ambiguous "3DSOLID(empty)".
TEST_CASE("Civil3D parts-catalog class signature is detected from the class table",
          "[dwg][libredwg][issue369]") {
  Dwg_Class classes[3] = {};
  classes[0].dxfname = const_cast<char*>("ACDBDICTIONARYWDFLT");
  classes[1].dxfname = const_cast<char*>("AECC_PRESSURE_PIPE");
  classes[2].dxfname = const_cast<char*>("AECC_FITTING_STYLE");

  Dwg_Data dwg = {};
  dwg.num_classes = 3;
  dwg.dwg_class = classes;
  CHECK(libredwgcad_detail::DwgHasCivil3dCatalogClasses(&dwg));

  // A plain drawing (no AECC_* classes) is not flagged.
  Dwg_Class plain[2] = {};
  plain[0].dxfname = const_cast<char*>("ACDBDICTIONARYWDFLT");
  plain[1].dxfname = const_cast<char*>("LWPOLYLINE");
  Dwg_Data ordinary = {};
  ordinary.num_classes = 2;
  ordinary.dwg_class = plain;
  CHECK_FALSE(libredwgcad_detail::DwgHasCivil3dCatalogClasses(&ordinary));

  // No class table, and a null drawing, are both safe.
  Dwg_Data empty = {};
  CHECK_FALSE(libredwgcad_detail::DwgHasCivil3dCatalogClasses(&empty));
  CHECK_FALSE(libredwgcad_detail::DwgHasCivil3dCatalogClasses(nullptr));
}

// issue #786 / TASK-734 (REQ-320 increment 2, D-2026-10-08-a/b) — the Plant 3D PI piping fixture,
// checked against AutoCAD itself. `samples/example-piping-system.acad-*.csv` hold AutoCAD 2027's
// MASSPROP of the same solids (tools/acad/*.lsp regenerate them); `Validate` passing is not evidence
// of the right shape on its own, so every solid GoSurvey keeps must match AutoCAD's volume and
// extents. Volume and extents are taken from the tessellated mesh — what the viewport draws.
namespace {

struct AcadSolid {
  std::string key;  // 3DSOLID handle (blocks file) or Plant part handle (placed file)
  double volume = 0.0;
  brep::Vec3 mn, mx;
  bool used = false;
};

std::vector<AcadSolid> LoadAcadSolids(const char* fileName, int keyColumns) {
  std::vector<AcadSolid> out;
  std::ifstream in(std::string(GOSURVEY_SAMPLES_DIR) + "/" + fileName);
  std::string line;
  bool header = true;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#')
      continue;
    if (header) {
      header = false;
      continue;
    }
    std::vector<std::string> cols;
    std::stringstream ss(line);
    for (std::string c; std::getline(ss, c, ',');)
      cols.push_back(c);
    if (cols.size() != static_cast<size_t>(keyColumns) + 7)
      continue;
    AcadSolid a;
    a.key = cols[0];
    const auto num = [&](int i) { return std::stod(cols[static_cast<size_t>(keyColumns + i)]); };
    a.volume = num(0);
    a.mn = brep::Vec3{num(1), num(2), num(3)};
    a.mx = brep::Vec3{num(4), num(5), num(6)};
    out.push_back(a);
  }
  return out;
}

/// Same solid as AutoCAD's: volume within 0.1% (the mesh's chord error) and every extent within
/// 0.005 drawing units.
bool MatchesAcad(const AcadSolid& a, double volume, const brep::Vec3& mn, const brep::Vec3& mx) {
  constexpr double kTol = 5e-3;
  return std::fabs(volume - a.volume) <= 1e-3 * a.volume && std::fabs(mn.x - a.mn.x) <= kTol &&
         std::fabs(mn.y - a.mn.y) <= kTol && std::fabs(mn.z - a.mn.z) <= kTol && std::fabs(mx.x - a.mx.x) <= kTol &&
         std::fabs(mx.y - a.mx.y) <= kTol && std::fabs(mx.z - a.mx.z) <= kTol;
}

std::string HexHandle(unsigned long long h) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%llX", h);
  return buf;
}

}  // namespace

TEST_CASE("every ACIS body the Plant fixture yields matches AutoCAD's solid", "[dwg][libredwg][issue786]") {
  const std::string p = std::string(GOSURVEY_SAMPLES_DIR) + "/example-piping-system.dwg";
  std::vector<AcadSolid> acad = LoadAcadSolids("example-piping-system.acad-blocks.csv", 2);
  REQUIRE(acad.size() == 89);

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int bodies = 0;
  int imported = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    Dwg_Object* obj = &dwg.object[i];
    if (obj->supertype != DWG_SUPERTYPE_ENTITY || obj->fixedtype != DWG_TYPE__3DSOLID)
      continue;
    Dwg_Entity__3DSOLID* sol = obj->tio.entity->tio._3DSOLID;
    // Each 3DSOLID gets its own AcDs body through the index (never a neighbour's).
    REQUIRE(sol != nullptr);
    REQUIRE_FALSE(sol->acis_empty);
    ++bodies;
    REQUIRE(dwg_convert_SAB_to_SAT1(sol) == 0);
    std::string sat;
    for (BITCODE_BL b = 0; b < sol->num_blocks && sol->block_size[b] != 0; ++b)
      sat.append(sol->encr_sat_data[b], sol->block_size[b]);
    const acissat::ImportResult r = acissat::ImportSatSolid(sat, "3DSOLID");
    if (!r.ok) {
      CHECK_FALSE(r.error.empty());  // refused by name (REQ-201)
      continue;
    }
    const std::string handle = HexHandle(obj->handle.value);
    const auto row = std::find_if(acad.begin(), acad.end(), [&](const AcadSolid& a) { return a.key == handle; });
    REQUIRE(row != acad.end());
    double volume = 0.0;
    brep::Vec3 mn, mx;
    REQUIRE(MeshVolumeAndExtents(r.solid, brep::Vec3{}, &volume, &mn, &mx));
    INFO("3DSOLID " << handle << " volume " << volume << " vs AutoCAD " << row->volume);
    CHECK(MatchesAcad(*row, volume, mn, mx));
    ++imported;
  }
  dwg_free(&dwg);
  CHECK(bodies == 89);
  // 60 bodies were exact against AutoCAD when this landed; fewer is a regression.
  CHECK(imported >= 60);
}

TEST_CASE("opening the Plant fixture places every part where AutoCAD does", "[dwg][libredwg][issue786]") {
  const std::string p = std::string(GOSURVEY_SAMPLES_DIR) + "/example-piping-system.dwg";
  std::vector<AcadSolid> acad = LoadAcadSolids("example-piping-system.acad-placed.csv", 1);
  REQUIRE(acad.size() == 127);

  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, p.c_str(), log));
  const brep::Vec3 docOrigin{st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY, 0.0};
  int matched = 0;
  for (size_t i = 0; i < st.drawing.cadSolids.size(); ++i) {
    double volume = 0.0;
    brep::Vec3 mn, mx;
    REQUIRE(MeshVolumeAndExtents(*st.drawing.cadSolids[i], docOrigin, &volume, &mn, &mx));
    const auto row = std::find_if(acad.begin(), acad.end(), [&](const AcadSolid& a) {
      return !a.used && MatchesAcad(a, volume, mn, mx);
    });
    INFO("solid " << i << " volume " << volume << " at " << mn.x << ", " << mn.y << ", " << mn.z);
    if (row == acad.end())
      continue;
    row->used = true;
    ++matched;
  }
  // 59 pipes, 52 fittings and 7 gaskets when this landed; fewer is a regression. The 117 W8x28
  // beams are not in the AutoCAD explode answer key (they have no stored solid); they are counted
  // apart from the rows they must not steal.
  CHECK(matched >= 118);
  CHECK(st.drawing.cadSolids.size() == static_cast<size_t>(matched) + 117);
  double mnX = 0.0, mxX = 0.0, mnY = 0.0, mxY = 0.0;
  REQUIRE(ComputeWorldExtents(st, &mnX, &mxX, &mnY, &mxY));
  CHECK(mxX > mnX);
  CHECK(mxY > mnY);

  // What is not imported is named (REQ-201). A fitting whose catalog solid the parser refuses says so.
  // Wide-flange beams are built from their standard name and are not in that skip list.
  const auto logged = [&](const char* text) {
    return std::any_of(log.begin(), log.end(), [&](const std::string& l) { return l.find(text) != std::string::npos; });
  };
  CHECK_FALSE(logged("ACPPSTRUCTUREBEAM"));
  CHECK(logged("ACPPPIPEINLINEASSET(catalog part not imported: 3DSOLID("));
  CHECK_FALSE(logged("3DSOLID(empty)"));
  CHECK_FALSE(logged("data layout not recognized"));
}

// issue #140 / DEBT-151-a — end-to-end against a real LibreDWG-decoded file: a multi-layer table
// must import names, colours (incl. off-layer negative ACI), assigned linetypes and freeze/lock
// flags intact. Fixture is R2000 because LibreDWG 0.13.4's own encoder does not round-trip
// R2004+ (a real R2018 fixture is the remaining half of DEBT-151-a); the UTF-16LE name path is
// covered by the DecodeDwgString case above.
TEST_CASE("LibreDWG imports a multi-layer table end to end", "[dwg][libredwg][issue140]") {
  ScratchDir dir("layers");
  const auto p = (dir.path / "layers.dwg").string();

  {
    Dwg_Data* dwg = dwg_new_Document(R_2000, /*imperial=*/0, /*loglevel=*/0);
    REQUIRE(dwg != nullptr);

    Dwg_Object_LTYPE* dashed = dwg_add_LTYPE(dwg, "DASHED");
    REQUIRE(dashed != nullptr);
    Dwg_Object* dashedObj = &dwg->object[dashed->parent->objid];

    struct Spec {
      const char* name;
      int16_t aci;      // signed: negative == layer off
      bool on;
      bool frozen;
      bool locked;
      bool dashed;
    };
    const Spec specs[] = {
        {"Parcel Line", 3, true, false, false, true},
        {"EXISTING-CONTOUR", 8, true, false, true, false},
        {"Utilities", -1, false, false, false, false},  // off -> negative ACI
        {"FROZEN LAYER", 5, true, true, false, false},
    };
    for (const Spec& s : specs) {
      Dwg_Object_LAYER* ly = dwg_add_LAYER(dwg, s.name);
      REQUIRE(ly != nullptr);
      ly->color.index = s.aci;
      ly->color.method = DWG_COLOR_METHOD_ACI;
      ly->off = s.on ? 0 : 1;
      ly->frozen = s.frozen ? 1 : 0;
      ly->locked = s.locked ? 1 : 0;
      // R2000 encode serialises the packed flag0 bits, not the decoded booleans.
      ly->flag0 = static_cast<BITCODE_BS>((s.frozen ? 1 : 0) | (s.on ? 2 : 0) | (s.locked ? 8 : 0) | 16);
      if (s.dashed)
        ly->ltype = dwg_add_handleref(dwg, 5, dashedObj->handle.value, dashedObj);
    }

    const int werr = dwg_write_file(p.c_str(), dwg);
    dwg_free(dwg);
    std::free(dwg);
    REQUIRE(werr == 0);
  }

  AppCommandState in;
  std::vector<std::string> log;
  const bool ok = ImportDwgFile(in, p.c_str(), log);
  for (const std::string& l : log)
    UNSCOPED_INFO(l);
  REQUIRE(ok);

  auto row = [&](const char* n) -> const CadLayerRow* {
    for (const CadLayerRow& r : in.drawing.drawingLayerTable)
      if (r.name == n)
        return &r;
    return nullptr;
  };

  REQUIRE(row("Parcel Line") != nullptr);        // TU name decoded, not truncated to "P"
  REQUIRE(row("EXISTING-CONTOUR") != nullptr);
  REQUIRE(row("Utilities") != nullptr);
  REQUIRE(row("FROZEN LAYER") != nullptr);

  CHECK(row("Parcel Line")->color == "#00FF00");
  CHECK(row("Parcel Line")->linetype == "DASHED");   // resolved from the LTYPE handle
  CHECK(row("EXISTING-CONTOUR")->locked);
  CHECK(row("EXISTING-CONTOUR")->linetype == "Continuous");
  CHECK(row("Utilities")->color == "#FF0000");        // ACI 1, recovered from the negative index
  CHECK(row("FROZEN LAYER")->frozen);
  CHECK_FALSE(row("FROZEN LAYER")->locked);
}

// DEBT-151-b — the DWG writer must emit the layer table and wire each entity to its layer /
// colour / linetype, not just the geometry.
TEST_CASE("DWG export writes the layer table and per-entity layer (DEBT-151-b)",
          "[dwg][libredwg][issue140]") {
  ScratchDir dir("layerexport");
  const auto p = (dir.path / "out.dwg").string();

  AppCommandState st;
  CadLayerRow contour;
  contour.name = "V-CONTOUR";
  contour.color = "#00FF00";
  contour.linetype = "DASHED";
  contour.locked = true;
  st.drawing.drawingLayerTable.push_back(contour);
  CadLayerRow border;
  border.name = "BORDER";
  border.color = "Red";
  st.drawing.drawingLayerTable.push_back(border);

  st.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 5.f, 0.f};
  EntityAttributes at;
  at.layer = "V-CONTOUR";
  at.color = "ByLayer";
  at.linetype = "ByLayer";
  st.drawing.userLineAttrs = {at};

  std::vector<std::string> log;
  // Bypass the GoSurvey payload so this exercises the CAD-level layer writer (the path a foreign
  // reader / a non-GoSurvey DWG hits).
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));

  auto row = [&](const char* n) -> const CadLayerRow* {
    for (const CadLayerRow& r : in.drawing.drawingLayerTable)
      if (r.name == n)
        return &r;
    return nullptr;
  };
  REQUIRE(row("V-CONTOUR") != nullptr);
  REQUIRE(row("BORDER") != nullptr);
  CHECK(row("V-CONTOUR")->color == "#00FF00");
  CHECK(row("V-CONTOUR")->linetype == "DASHED");
  CHECK(row("V-CONTOUR")->locked);
  CHECK(row("BORDER")->color == "#FF0000");

  REQUIRE(in.drawing.userLineAttrs.size() == 1);
  CHECK(in.drawing.userLineAttrs[0].layer == "V-CONTOUR");
}

// Save-As crash (issue #167 follow-up): TableWriter cached Dwg_Object* into dwg->object[], which
// LibreDWG can reallocate while later dwg_add_ARC calls run. Re-resolve by objid instead.
TEST_CASE("DWG export keeps layer handles valid after many entities (issue #167)",
          "[dwg][libredwg][issue140]") {
  ScratchDir dir("layerexport-realloc");
  const auto p = (dir.path / "many-arcs.dwg").string();

  AppCommandState st;
  CadLayerRow contour;
  contour.name = "V-CONTOUR";
  contour.color = "#00FF00";
  contour.linetype = "DASHED";
  st.drawing.drawingLayerTable.push_back(contour);
  CadLayerRow border;
  border.name = "BORDER";
  border.color = "Red";
  border.linetype = "CENTER";
  st.drawing.drawingLayerTable.push_back(border);

  EntityAttributes at;
  at.layer = "V-CONTOUR";
  at.color = "ByLayer";
  at.linetype = "DASHED";

  for (int i = 0; i < 200; ++i) {
    CadArc arc;
    arc.cx = static_cast<double>(i);
    arc.cy = 0.0;
    arc.r = 1.0;
    arc.startRad = 0.f;
    arc.sweepRad = 3.14159265f;
    st.drawing.userArcs.push_back(arc);
    st.drawing.userArcAttrs.push_back(at);
  }

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userArcs.size() == 200);
  REQUIRE(in.drawing.userArcAttrs.size() == 200);
  CHECK(in.drawing.userArcAttrs[0].layer == "V-CONTOUR");
  CHECK(in.drawing.userArcAttrs[0].linetype == "DASHED");
}

// issue #160 / DEBT-151-a — end-to-end against a genuine AutoCAD 2018 (AC1032, from_version
// R_2018) file, committed as samples/duke-main-clean-r2018.dwg (a real survey/topo drawing:
// 154 named layers, ~2300 lines, ~1500 polylines). LibreDWG 0.13.4's own encoder cannot produce
// an R2004+ file its decoder can re-read, so a real committed fixture is the only way to run the
// UTF-16LE (BITCODE_TU) name-decode path (IS_FROM_TU_DWG, from_version >= R_2007) end to end
// rather than via the hand-built uint16_t buffer in the DecodeDwgString unit case above.
//
// Fixture path: GOSURVEY_SAMPLES_DIR is defined on this target by CMakeLists.txt.
// Note: this drawing has no off / frozen / locked layers — those flags stay covered by the
// R2000 "multi-layer table end to end" case. AutoCAD-visual verification of the colours is out
// of scope here (no AutoCAD/ODA in the build env; REQ-170).
namespace {
std::string SamplePath(const char* name) {
  return std::string(GOSURVEY_SAMPLES_DIR) + "/" + name;
}
}  // namespace

TEST_CASE("LibreDWG imports the full layer table of a real R2018 DWG (issue #160)",
          "[dwg][libredwg][issue140][issue160]") {
  const std::string p = SamplePath("duke-main-clean-r2018.dwg");
  REQUIRE(std::filesystem::exists(p));

  // Criterion 4: the fixture really is R2007+, so the BITCODE_TU decode branch runs.
  CHECK(DwgVersionName(p.c_str()) == "AutoCAD 2018");
  {
    Dwg_Data dwg;
    std::memset(&dwg, 0, sizeof(dwg));
    REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
    CHECK(dwg.header.from_version >= R_2007);
    CHECK(dwg.header.from_version == R_2018);
    dwg_free(&dwg);
  }

  AppCommandState in;
  std::vector<std::string> log;
  const bool ok = ImportDwgFile(in, p.c_str(), log);
  for (const std::string& l : log) UNSCOPED_INFO(l);
  REQUIRE(ok);

  bool sawVersion = false, sawCount = false;
  for (const std::string& l : log) {
    if (l.find("AutoCAD 2018") != std::string::npos) sawVersion = true;
    if (l.find("155 layer(s)") != std::string::npos) sawCount = true;
  }
  CHECK(sawVersion);
  CHECK(sawCount);

  // All 155 source layers, including the drawing-owned layer "0".
  CHECK(in.drawing.drawingLayerTable.size() == 155);

  auto row = [&](const char* n) -> const CadLayerRow* {
    for (const CadLayerRow& r : in.drawing.drawingLayerTable)
      if (r.name == n) return &r;
    return nullptr;
  };

  // Names: multi-word and punctuated names decode intact (not truncated at the first UTF-16 NUL).
  REQUIRE(row("1 Node") != nullptr);
  REQUIRE(row("0 Center Lines") != nullptr);
  REQUIRE(row("JM- Ehouse 4") != nullptr);
  REQUIRE(row("CJ-TOPO-DRAINLINE") != nullptr);
  REQUIRE(row("C-FIRE-PIPE-12IN") != nullptr);

  // Colours: 0xc3-encoded indexed colours resolve through the ACI palette (regression: they used
  // to import as near-black #0000NN); 0xc2 colours keep their true-colour RGB.
  CHECK(row("1 Node")->color == "#FF0000");             // ACI 10
  CHECK(row("0 Center Lines")->color == "#BFFF00");     // ACI 60
  CHECK(row("CJ-TOPO-DRAINLINE")->color == "#FF007F");  // ACI 230
  CHECK(row("C-FIRE-PIPE-12IN")->color == "#00BFFF");   // ACI 140
  CHECK(row("C-TOPO-MAJR")->color == "#0000FF");        // 0xc2 true colour, unchanged
  CHECK(row("V-SSWR-PIPE")->color == "#BF00FF");        // 0xc2 true colour
  CHECK(row("C-PRKG-STRP")->color == "#ADADAD");        // 0xc2 true colour (was misread as ByLayer)

  // Linetypes: the layer's assigned LTYPE name is imported, not forced to Continuous.
  CHECK(row("0 Center Lines")->linetype == "CENTER2");
  CHECK(row("CJ-TOPO-DRAINLINE")->linetype == "PHANTOM2");
  CHECK(row("C-FIRE-PIPE-12IN")->linetype == "UT-FIRE12''");
  CHECK(row("C-FENC")->linetype == "Fence");
  CHECK(row("1 Node")->linetype == "Continuous");

  // Flags: every layer in this drawing is on / thawed / unlocked.
  for (const CadLayerRow& r : in.drawing.drawingLayerTable) {
    CHECK(r.on);
    CHECK_FALSE(r.frozen);
    CHECK_FALSE(r.locked);
  }

  // A sample entity resolves to the correct (named, non-"0") layer.
  int firePipe12 = 0;
  for (const EntityAttributes& a : in.drawing.userLineAttrs)
    if (a.layer == "C-FIRE-PIPE-12IN") ++firePipe12;
  for (const EntityAttributes& a : in.drawing.userPolylineAttrs)
    if (a.layer == "C-FIRE-PIPE-12IN") ++firePipe12;
  CHECK(firePipe12 > 100);
}

TEST_CASE("DWG import preserves the drawing's layer zero appearance",
          "[dwg][libredwg][civil3d][styles]") {
  ScratchDir dir("layerzeroappearance");
  const auto path = (dir.path / "source.dwg").string();
  AppCommandState source;
  source.drawing.drawingLayerTable = DefaultDrawingLayerTable();
  auto& zero = source.drawing.drawingLayerTable.front();
  REQUIRE(zero.name == "0");
  zero.color = "#FFFF00";
  zero.linetype = "DASHED";
  zero.lineweightMm = 0.5f;
  source.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  source.drawing.userLineAttrs = {EntityAttributes{}};
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(source, path.c_str(), log, false));
  AppCommandState imported;
  REQUIRE(ImportLibreCadFile(imported, path.c_str(), log, false));
  const auto layer = std::find_if(imported.drawing.drawingLayerTable.begin(), imported.drawing.drawingLayerTable.end(),
      [](const CadLayerRow& row) { return row.name == "0"; });
  REQUIRE(layer != imported.drawing.drawingLayerTable.end());
  CHECK(layer->color == "#FFFF00");
  CHECK(layer->linetype == "DASHED");
  CHECK(layer->lineweightMm == Catch::Approx(0.5f));
}

TEST_CASE("Explicit DWG entity RGB preserves dark blue and black without palette substitution",
          "[dwg][libredwg][styles]") {
  ScratchDir dir("entitydarkrgb");
  const auto path = (dir.path / "source.dwg").string();
  AppCommandState source;
  source.dwgExportVersion = DwgSaveVersion::R2018;
  const std::vector<std::string> colors = {"#000080", "#000001", "#000000", "#000100"};
  for (const auto& color : colors) {
    source.drawing.userLinesFlat.insert(source.drawing.userLinesFlat.end(), {0.f, 0.f, 0.f, 1.f, 1.f, 0.f});
    EntityAttributes attributes;
    attributes.color = color;
    source.drawing.userLineAttrs.push_back(attributes);
  }
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(source, path.c_str(), log, false));
  AppCommandState imported;
  REQUIRE(ImportLibreCadFile(imported, path.c_str(), log, false));
  REQUIRE(imported.drawing.userLineAttrs.size() == colors.size());
  for (std::size_t i = 0; i < colors.size(); ++i)
    CHECK(imported.drawing.userLineAttrs[i].color == colors[i]);
}

TEST_CASE("Native CMC ByColor preserves RGB instead of its derived palette index",
          "[dwg][libredwg][styles]") {
  CHECK(libredwgcad_detail::ColorToStorage(5, 0xc2, 0xc2000080u) == "#000080");
  CHECK(libredwgcad_detail::ColorToStorage(7, 0xc2, 0xc2123456u) == "#123456");
  CHECK(libredwgcad_detail::ColorToStorage(0, 0xc2, 0xc2000000u) == "#000000");
}

TEST_CASE("DWG layer and dimension colors carry native AutoCAD CMC method tags",
          "[dwg][libredwg][styles]") {
  ScratchDir dir("nativecmctags");
  const auto path = (dir.path / "colors.dwg").string();
  AppCommandState source;
  source.dwgExportVersion = DwgSaveVersion::R2018;
  CadLayerRow indexed;
  indexed.name = "Indexed red";
  indexed.color = "#FF0000";
  CadLayerRow rgb;
  rgb.name = "Exact RGB";
  rgb.color = "#123456";
  source.drawing.drawingLayerTable = {indexed, rgb};
  source.drawing.dimensionStyles = {source.drawing.activeDimensionStyle};
  source.drawing.dimensionStyles.front().dimLineColor = "#123456";
  source.drawing.dimensionStyles.front().extLineColor = "#FF0000";
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(source, path.c_str(), log, false));
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(path.c_str(), &drawing) < DWG_ERR_CRITICAL);
  bool sawIndexed = false, sawRgb = false, sawDimension = false;
  for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
    const auto& object = drawing.object[i];
    if (object.supertype != DWG_SUPERTYPE_OBJECT || object.tio.object == nullptr) continue;
    if (object.fixedtype == DWG_TYPE_LAYER && object.tio.object->tio.LAYER != nullptr) {
      const auto* layer = object.tio.object->tio.LAYER;
      const auto name = libredwgcad_detail::DecodeDwgString(layer->name, true);
      if (name == indexed.name) { sawIndexed = true; CHECK(layer->color.rgb == 0xc3000001u); }
      if (name == rgb.name) { sawRgb = true; CHECK(layer->color.rgb == 0xc2123456u); }
    }
    if (object.fixedtype == DWG_TYPE_DIMSTYLE && object.tio.object->tio.DIMSTYLE != nullptr) {
      const auto* style = object.tio.object->tio.DIMSTYLE;
      if (libredwgcad_detail::DecodeDwgString(style->name, true) != source.drawing.dimensionStyles.front().name) continue;
      sawDimension = true;
      CHECK(style->DIMCLRD.rgb == 0xc2123456u);
      CHECK(style->DIMCLRE.rgb == 0xc3000001u);
    }
  }
  CHECK(sawIndexed);
  CHECK(sawRgb);
  CHECK(sawDimension);
  dwg_free(&drawing);
}

TEST_CASE("DWG block symbols keep small details in a large-coordinate survey drawing",
          "[dwg][libredwg][styles][precision]") {
  ScratchDir dir("surveymarkersymbol");
  const auto path = (dir.path / "symbol.dwg").string();
  AppCommandState source;
  source.dwgExportVersion = DwgSaveVersion::R2018;
  source.drawing.worldDocumentOriginX = 3254000.1234;
  source.drawing.worldDocumentOriginY = 313000.4321;
  source.drawing.userLinesFlat = {0.f, 0.f, 0.f, 100.f, 100.f, 0.f};
  source.drawing.userLineAttrs = {EntityAttributes{}};
  CadBlockDefinition symbol;
  symbol.name = "Small survey marker";
  symbol.content.userLinesFlat = {0.0, 0.0, 0.0, 0.01, 0.025, 0.0};
  symbol.content.userLineAttrs = {EntityAttributes{}};
  source.drawing.blockDefs.push_back(symbol);
  CadBlockRef insert;
  insert.defName = symbol.name;
  insert.xf.x = 20.f;
  insert.xf.y = 30.f;
  source.drawing.cadBlockRefs.push_back(insert);
  source.drawing.cadBlockRefAttrs = {EntityAttributes{}};
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(source, path.c_str(), log, false));
  // Match the real survey fixture's populated extents so rebasing happens before block import.
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(path.c_str(), &drawing) < DWG_ERR_CRITICAL);
  drawing.header_vars.EXTMIN.x = source.drawing.worldDocumentOriginX;
  drawing.header_vars.EXTMIN.y = source.drawing.worldDocumentOriginY;
  drawing.header_vars.EXTMAX.x = source.drawing.worldDocumentOriginX + 100.0;
  drawing.header_vars.EXTMAX.y = source.drawing.worldDocumentOriginY + 100.0;
  const auto withExtents = (dir.path / "populated-extents.dwg").string();
  REQUIRE(dwg_write_file(withExtents.c_str(), &drawing) < DWG_ERR_CRITICAL);
  dwg_free(&drawing);
  AppCommandState imported;
  REQUIRE(ImportLibreCadFile(imported, withExtents.c_str(), log, false));
  REQUIRE(std::fabs(imported.drawing.worldDocumentOriginX) > 3000000.0);
  const auto definition = std::find_if(imported.drawing.blockDefs.begin(), imported.drawing.blockDefs.end(),
      [&](const CadBlockDefinition& value) { return value.name == symbol.name; });
  REQUIRE(definition != imported.drawing.blockDefs.end());
  REQUIRE(definition->content.userLinesFlat.size() == 6);
  CHECK(definition->content.userLinesFlat[0] == Catch::Approx(0.0).margin(1.e-7));
  CHECK(definition->content.userLinesFlat[1] == Catch::Approx(0.0).margin(1.e-7));
  CHECK(definition->content.userLinesFlat[3] - definition->content.userLinesFlat[0] == Catch::Approx(0.01).margin(1.e-7));
  CHECK(definition->content.userLinesFlat[4] - definition->content.userLinesFlat[1] == Catch::Approx(0.025).margin(1.e-7));
}

TEST_CASE("Civil 3D COGO point preview imports as GoSurvey survey points",
          "[dwg][libredwg][civil3d][req479]") {
  AppCommandState state;
  std::vector<std::string> log;
  const std::string path = SamplePath("rapides-substation-civil3d.dwg");
  REQUIRE(ImportLibreCadFile(state, path.c_str(), log, /*asDxf=*/false));

  // COGO markers become the domain point objects, without also leaving a duplicate generic CAD POINT.
  // Coordinates and descriptions come from the point node; the hidden marker inherits its group style.
  REQUIRE(state.drawing.surveyPoints.size() == 353);
  std::unordered_set<int> pointNumbers;
  for (const SurveyPoint& point : state.drawing.surveyPoints)
    CHECK(pointNumbers.insert(point.id).second);
  const auto pointOne = std::find_if(state.drawing.surveyPoints.begin(), state.drawing.surveyPoints.end(),
                                     [](const SurveyPoint& point) { return point.id == 1; });
  REQUIRE(pointOne != state.drawing.surveyPoints.end());
  CHECK(std::fabs(pointOne->easting + state.drawing.worldDocumentOriginX - 3254449.911) < 0.001);
  CHECK(std::fabs(pointOne->northing + state.drawing.worldDocumentOriginY - 313894.831) < 0.001);
  CHECK(std::fabs(pointOne->elevation - 83.445) < 0.001);
  CHECK(std::none_of(state.drawing.cadPoints.begin(), state.drawing.cadPoints.end(), [&](const CadPoint& point) {
    return std::fabs(point.x + state.drawing.worldDocumentOriginX - 3254449.911) < 0.001 &&
           std::fabs(point.y + state.drawing.worldDocumentOriginY - 313894.831) < 0.001 &&
           std::fabs(point.z - 83.445) < 0.001;
  }));
  CHECK(pointOne->rawDescription == "CP");
  CHECK(pointOne->styleName == "no points");
  const auto pointSixtyFive = std::find_if(state.drawing.surveyPoints.begin(), state.drawing.surveyPoints.end(),
                                           [](const SurveyPoint& point) { return point.id == 65; });
  REQUIRE(pointSixtyFive != state.drawing.surveyPoints.end());
  CHECK(std::fabs(pointSixtyFive->easting + state.drawing.worldDocumentOriginX - 3254495.084) < 0.001);
  CHECK(std::fabs(pointSixtyFive->northing + state.drawing.worldDocumentOriginY - 313792.433) < 0.001);
  CHECK(std::fabs(pointSixtyFive->elevation - 83.671) < 0.001);
}

TEST_CASE("Civil 3D COGO point number is decoded from its compact DWG field",
          "[dwg][libredwg][civil3d][req479]") {
  const unsigned char pointOne[] = {0x2f, 0x81, 0x10, 0x12, 0x8a, 0x40, 0xdb, 0x02};
  const unsigned char point1000[] = {0x2f, 0x81, 0x0e, 0x80, 0x30, 0x00, 0x02, 0x8a, 0x40, 0xdb, 0x02};
  const unsigned char point2000[] = {0x2f, 0x81, 0x0d, 0x00, 0x70, 0x00, 0x02, 0x8a, 0x40, 0xdb, 0x02};
  const auto decodedOne = libredwgcivil::DecodeCogoPointNumber(pointOne, 59);
  const auto decoded1000 = libredwgcivil::DecodeCogoPointNumber(point1000, 83);
  const auto decoded2000 = libredwgcivil::DecodeCogoPointNumber(point2000, 83);
  REQUIRE(decodedOne.has_value());
  REQUIRE(decoded1000.has_value());
  REQUIRE(decoded2000.has_value());
  CHECK(*decodedOne == 1);
  CHECK(*decoded1000 == 1000);
  CHECK(*decoded2000 == 2000);
  CHECK_FALSE(libredwgcivil::DecodeCogoPointNumber(pointOne, 16).has_value());
}

TEST_CASE("Resaved Rapides Civil 3D baseline contains point schedule tables",
          "[dwg][libredwg][civil3d][req479]") {
  const std::string source = SamplePath("rapides-substation-civil3d-pointtables.dwg");
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(source.c_str(), &drawing) < DWG_ERR_CRITICAL);

  std::size_t pointScheduleTables = 0;
  std::size_t nativeTables = 0;
  std::size_t nativeTableStyles = 0;
  for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
    const Dwg_Object& object = drawing.object[i];
    if (object.fixedtype == DWG_TYPE_TABLE) ++nativeTables;
    if (object.fixedtype == DWG_TYPE_TABLESTYLE) ++nativeTableStyles;
    if (object.supertype != DWG_SUPERTYPE_ENTITY || object.tio.entity == nullptr ||
        object.type < 500 || object.type - 500 >= drawing.num_classes)
      continue;
    const char* name = drawing.dwg_class[object.type - 500].dxfname;
    if (name == nullptr || std::string_view(name) != "AECC_POINT_TABLE") continue;
    ++pointScheduleTables;
    CHECK(object.tio.entity->preview != nullptr);
    CHECK(object.tio.entity->preview_size > 0);
  }

  CHECK(pointScheduleTables == 18);
  CHECK(nativeTables == 0);  // Civil 3D point tables are custom entities, not AutoCAD TABLEs.
  CHECK(nativeTableStyles == 3);
  dwg_free(&drawing);
}

TEST_CASE("Civil point-node coordinates match COGO identities independently of proxy graphics",
          "[dwg][libredwg][civil3d][req479]") {
  for (const char* file : {"rapides-substation-civil3d.dwg", "rapides-substation-civil3d-pointtables.dwg"}) {
    Dwg_Data drawing{};
    REQUIRE(dwg_read_file(SamplePath(file).c_str(), &drawing) < DWG_ERR_CRITICAL);
    std::map<int, CadPoint> coordinates;
    for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
      const auto& object = drawing.object[i];
      if (object.type < 500 || object.type - 500 >= drawing.num_classes) continue;
      const char* name = drawing.dwg_class[object.type - 500].dxfname;
      if (name == nullptr || std::string_view(name) != "AECC_POINT_NODE") continue;
      const auto decoded = libredwgcivil::DecodePointNodeLocations(object.unknown_bits, object.num_unknown_bits);
      REQUIRE(decoded.has_value());
      REQUIRE(decoded->size() == 353);
      for (const auto& point : *decoded)
        REQUIRE(coordinates.emplace(point.number, point.location).second);
      CHECK_FALSE(libredwgcivil::DecodePointNodeLocations(object.unknown_bits, 68).has_value());
    }
    REQUIRE(coordinates.size() == 353);
    std::size_t compared = 0;
    for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
      const auto& object = drawing.object[i];
      if (object.type < 500 || object.type - 500 >= drawing.num_classes ||
          object.supertype != DWG_SUPERTYPE_ENTITY || object.tio.entity == nullptr) continue;
      const char* name = drawing.dwg_class[object.type - 500].dxfname;
      if (name == nullptr || std::string_view(name) != "AECC_COGO_POINT") continue;
      const auto number = libredwgcivil::DecodeCogoPointNumber(object.unknown_bits, object.num_unknown_bits);
      const auto center = libredwgcivil::DecodeCogoPointProxyCenter(
          object.tio.entity->preview, object.tio.entity->preview_size);
      REQUIRE(number.has_value());
      REQUIRE(center.has_value());
      REQUIRE(coordinates.count(*number) == 1);
      CHECK(coordinates.at(*number).x == Catch::Approx(center->x).margin(0.001));
      CHECK(coordinates.at(*number).y == Catch::Approx(center->y).margin(0.001));
      CHECK(coordinates.at(*number).z == Catch::Approx(center->z).margin(0.001));
      ++compared;
    }
    CHECK(compared == 353);
    dwg_free(&drawing);
  }
  CHECK_FALSE(libredwgcivil::DecodePointNodeLocations(nullptr, 100).has_value());
}

TEST_CASE("Civil point-style decoder matches all source API style values",
          "[dwg][libredwg][civil3d][styles][req479]") {
  std::ifstream referenceFile(SamplePath("rapides-point-style-reference.json"));
  REQUIRE(referenceFile.good());
  const auto reference = nlohmann::json::parse(referenceFile);
  REQUIRE(reference.size() == 179);
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("rapides-substation-civil3d-pointtables.dwg").c_str(), &drawing) <
          DWG_ERR_CRITICAL);
  std::size_t checked = 0;
  for (const auto& expected : reference) {
    const auto handle = std::stoull(expected.at("handle").get<std::string>(), nullptr, 16);
    Dwg_Object* object = dwg_resolve_handle_silent(&drawing, handle);
    REQUIRE(object != nullptr);
    REQUIRE(object->has_strings);
    const std::size_t trailer = object->stringstream_size >= 32768 ? 33 : 17;
    const std::size_t prefix = object->common_size + object->bitsize_pos;
    REQUIRE(object->bitsize >= prefix + trailer + object->stringstream_size);
    const std::size_t start = object->bitsize - prefix - trailer - object->stringstream_size;
    const auto style = libredwgcivil::DecodePointStyle(object->unknown_bits, object->num_unknown_bits,
                                                     start, object->stringstream_size);
    INFO(expected.at("name").get<std::string>());
    REQUIRE(style.has_value());
    CHECK(libredwgcad_detail::DecodeDwgString(style->name.c_str(), true) ==
          expected.at("name").get<std::string>());
    CHECK(style->components[0].visible == expected.at("markerVisible").get<bool>());
    CHECK(style->components[1].visible == expected.at("labelVisible").get<bool>());
    CHECK(style->customMarker == expected.at("CustomMarkerStyle").get<unsigned>());
    CHECK(style->markerOverlay == expected.at("CustomMarkerSuperimposeStyle").get<unsigned>());
    CHECK(style->markerType == expected.at("MarkerType").get<unsigned>());
    CHECK(style->sizeType == expected.at("SizeType").get<unsigned>());
    CHECK(style->orientation == expected.at("Orientation").get<unsigned>());
    CHECK(style->display3dType == expected.at("Display3dType").get<unsigned>());
    CHECK(style->size == Catch::Approx(expected.at("MarkerSize").get<double>()).margin(1.e-12));
    CHECK(style->rotation == Catch::Approx(expected.at("MarkerRotationAngle").get<double>()).margin(1.e-12));
    CHECK(style->elevation == Catch::Approx(expected.at("Elevation").get<double>()).margin(1.e-12));
    CHECK(style->scaleFactor == Catch::Approx(expected.at("ScaleFactor").get<double>()).margin(1.e-12));
    const std::string colorMethod = expected.at("colorMethod");
    const unsigned method = colorMethod == "ByLayer" ? 0xc0u : colorMethod == "ByBlock" ? 0xc1u :
                            colorMethod == "ByColor" ? 0xc2u : 0xc3u;
    CHECK((style->components[0].color >> 24) == method);
    if (method == 0xc3)
      CHECK((style->components[0].color & 0xffffffu) == expected.at("colorIndex").get<unsigned>());
    CHECK_FALSE(libredwgcivil::DecodePointStyle(object->unknown_bits, object->num_unknown_bits,
                                               start + 1, object->stringstream_size).has_value());
    ++checked;
  }
  CHECK(checked == 179);
  CHECK_FALSE(libredwgcivil::DecodePointStyle(nullptr, 100, 50, 10).has_value());
  dwg_free(&drawing);
}

TEST_CASE("Civil point-style collections import as drawing-owned named styles",
          "[dwg][libredwg][civil3d][styles][req479]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d-pointtables.dwg").c_str(), log, false));
  REQUIRE(state.drawing.surveyPointStyles.size() == 179);
  const auto* basic = FindSurveyPointStyle(state.drawing.surveyPointStyles, "Basic");
  REQUIRE(basic != nullptr);
  CHECK(basic->markerVisible);
  CHECK(basic->color == "#FFFFFF");
  CHECK(basic->displayComponents[0].layer == "V-NODE");
  CHECK(basic->displayComponents[1].layer == "V-NODE-TEXT");
  CHECK(basic->customMarker == 2);
  const auto* hidden = FindSurveyPointStyle(state.drawing.surveyPointStyles, "no points");
  REQUIRE(hidden != nullptr);
  CHECK_FALSE(hidden->markerVisible);
  CHECK_FALSE(hidden->labelVisible);
  CHECK(hidden->customMarker == 3);
  CHECK(state.drawing.surveyPoints.size() == 353);
  for (const auto& point : state.drawing.surveyPoints)
    CHECK(point.styleName == "Basic");
}

TEST_CASE("Civil 3D proxy graphics expose their 3D-polyline display primitives",
          "[dwg][libredwg][civil3d][req479]") {
  const std::string source = SamplePath("rapides-substation-civil3d.dwg");
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(source.c_str(), &drawing) < DWG_ERR_CRITICAL);

  const Dwg_Object_Entity* surfaceEntity = nullptr;
  for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
    const Dwg_Object& object = drawing.object[i];
    if (object.supertype != DWG_SUPERTYPE_ENTITY || object.tio.entity == nullptr ||
        object.type < 500 || object.type - 500 >= drawing.num_classes)
      continue;
    const char* className = drawing.dwg_class[object.type - 500].dxfname;
    if (className != nullptr && std::string_view(className) == "AECC_TIN_SURFACE") {
      surfaceEntity = object.tio.entity;
      break;
    }
  }
  REQUIRE(surfaceEntity != nullptr);
  REQUIRE(surfaceEntity->preview != nullptr);
  REQUIRE(surfaceEntity->preview_size > 0);

  const auto decoded = libredwgcivil::DecodeProxyGraphicPolylines(
      surfaceEntity->preview, static_cast<std::size_t>(surfaceEntity->preview_size));
  REQUIRE(decoded.has_value());
  REQUIRE(decoded->size() == 6);
  std::size_t vertexCount = 0;
  for (const auto& chain : *decoded) {
    REQUIRE(chain.size() >= 2);
    vertexCount += chain.size();
    for (const CadPoint& point : chain) {
      CHECK(std::isfinite(point.x));
      CHECK(std::isfinite(point.y));
      CHECK(std::isfinite(point.z));
    }
  }
  CHECK(vertexCount == 18);

  std::vector<unsigned char> malformed(16, 0);
  malformed[0] = 16;
  malformed[4] = 8;
  malformed[8] = 4;  // Chunk sizes smaller than their 8-byte header are invalid.
  malformed[12] = 6;
  CHECK_FALSE(libredwgcivil::DecodeProxyGraphicPolylines(malformed.data(), malformed.size()).has_value());
  dwg_free(&drawing);
  // The TIN's preview outline is a fallback only: the surface test below checks that a decodable
  // surface is imported as a real surface instead of these loose polylines.
}

namespace {
// Civil API triangles of the supplied surface (world coordinates, rounded to 0.001 by the export).
std::vector<std::array<std::array<double, 3>, 3>> CivilTinReferenceTriangles() {
  std::ifstream file(SamplePath("rapides-tin-reference.json"));
  REQUIRE(file.good());
  const auto reference = nlohmann::json::parse(file);
  std::vector<std::array<std::array<double, 3>, 3>> triangles;
  for (const auto& triangle : reference.at("triangles")) {
    std::array<std::array<double, 3>, 3> value{};
    for (std::size_t vertex = 0; vertex < 3; ++vertex)
      for (std::size_t axis = 0; axis < 3; ++axis)
        value[vertex][axis] = triangle.at(vertex).at(axis).get<double>();
    triangles.push_back(value);
  }
  return triangles;
}

void CheckSurfaceMatchesCivilReference(const AppCommandState& state, const CadSurface& surface) {
  const auto expected = CivilTinReferenceTriangles();
  REQUIRE(surface.tin != nullptr);
  REQUIRE(surface.tin->triangleCount() == static_cast<int>(expected.size()));
  for (std::size_t t = 0; t < expected.size(); ++t)
    for (std::size_t vertex = 0; vertex < 3; ++vertex) {
      const std::size_t index = surface.tin->indices[t * 3 + vertex];
      REQUIRE(index < static_cast<std::size_t>(surface.tin->vertexCount()));
      CHECK(surface.tin->vertsXyz[index * 3 + 0] + state.drawing.worldDocumentOriginX ==
            Catch::Approx(expected[t][vertex][0]).margin(0.0006));
      CHECK(surface.tin->vertsXyz[index * 3 + 1] + state.drawing.worldDocumentOriginY ==
            Catch::Approx(expected[t][vertex][1]).margin(0.0006));
      CHECK(surface.tin->vertsXyz[index * 3 + 2] == Catch::Approx(expected[t][vertex][2]).margin(0.0006));
    }
}
}  // namespace

TEST_CASE("Civil 3D TIN surface imports as a GoSurvey surface with the source triangulation",
          "[dwg][libredwg][civil3d][req479][surface]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d.dwg").c_str(), log,
                             /*asDxf=*/false));
  REQUIRE(state.drawing.cadSurfaces.size() == 1);
  REQUIRE(state.drawing.cadSurfaceAttrs.size() == 1);
  const CadSurface& surface = state.drawing.cadSurfaces[0];
  CHECK(surface.name == "Surface");
  REQUIRE(surface.tin != nullptr);
  // 222 stored vertices include the four-corner superstructure; the Civil API reports 218 used by
  // 398 visible triangles (438 stored, 40 hidden by the superstructure and the boundaries).
  CHECK(surface.tin->vertexCount() == 218);
  CHECK(surface.tin->triangleCount() == 398);
  CheckSurfaceMatchesCivilReference(state, surface);
  for (std::size_t t = 0; t < surface.tin->indices.size(); t += 3) {
    const auto vertex = [&](std::size_t i) { return &surface.tin->vertsXyz[surface.tin->indices[t + i] * 3]; };
    const double twiceArea = (vertex(1)[0] - vertex(0)[0]) * (vertex(2)[1] - vertex(0)[1]) -
                             (vertex(2)[0] - vertex(0)[0]) * (vertex(1)[1] - vertex(0)[1]);
    CHECK(twiceArea > 0.0);  // counter-clockwise, as GoSurvey surfaces are
  }
  // The surface replaces its proxy outline rather than duplicating it as loose 3D polylines.
  bool previewOutlineImported = false;
  for (std::size_t offset = 0; offset + 2 < state.drawing.userPolylineVerts.size(); offset += 3)
    previewOutlineImported |=
        std::fabs(state.drawing.userPolylineVerts[offset] - (3254460.875 - state.drawing.worldDocumentOriginX)) < 0.001 &&
        std::fabs(state.drawing.userPolylineVerts[offset + 1] - (313637.598 - state.drawing.worldDocumentOriginY)) < 0.001;
  CHECK_FALSE(previewOutlineImported);
}

TEST_CASE("Point edits are refused on an imported fixed TIN instead of replacing its triangulation",
          "[dwg][libredwg][civil3d][req479][surface]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d.dwg").c_str(), log, /*asDxf=*/false));
  REQUIRE(state.drawing.cadSurfaces.size() == 1);
  const auto before = state.drawing.cadSurfaces[0].tin;
  REQUIRE(before != nullptr);
  for (const char* command : {"SURFACEADDPOINT Surface, 0, 0, 100", "SURFACEMOVEPOINT Surface, 0, 0, 1, 1, 100",
                              "SURFACEDELPOINT Surface, 0, 0"}) {
    log.clear();
    std::string line = command;
    line.resize(256);
    ProcessCommandLineSubmit(line.data(), static_cast<int>(line.size()), state, log);
    bool refused = false;
    for (const std::string& message : log) refused |= message.find("imported fixed triangulation") != std::string::npos;
    CHECK(refused);
  }
  const CadSurface& surface = state.drawing.cadSurfaces[0];
  CHECK(surface.addedPointXyz.empty());
  CHECK(surface.movedPoints.empty());
  CHECK(surface.deletedPointPicks.empty());
  CHECK(surface.tin == before);
}

TEST_CASE("Civil 3D TIN surface survives GoSurvey DWG save and reopen",
          "[dwg][libredwg][civil3d][req479][surface]") {
  ScratchDir dir("civil-tin-roundtrip");
  const auto path = (dir.path / "roundtrip.dwg").string();
  AppCommandState source;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(source, SamplePath("rapides-substation-civil3d.dwg").c_str(), log,
                             /*asDxf=*/false));
  REQUIRE(source.drawing.cadSurfaces.size() == 1);
  REQUIRE(ExportDwgFile(source, path.c_str(), log));
  AppCommandState reopened;
  REQUIRE(ImportDwgFile(reopened, path.c_str(), log));
  REQUIRE(reopened.drawing.cadSurfaces.size() == 1);
  CHECK(reopened.drawing.cadSurfaces[0].name == "Surface");
  CheckSurfaceMatchesCivilReference(reopened, reopened.drawing.cadSurfaces[0]);
}

TEST_CASE("Civil TIN decoder refuses payloads it cannot verify without returning a partial surface",
          "[dwg][libredwg][civil3d][req479][surface]") {
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("rapides-substation-civil3d.dwg").c_str(), &drawing) < DWG_ERR_CRITICAL);
  const Dwg_Object* surface = nullptr;
  for (BITCODE_BL i = 0; i < drawing.num_objects && surface == nullptr; ++i) {
    const Dwg_Object& object = drawing.object[i];
    if (object.type >= 500 && object.type - 500 < drawing.num_classes &&
        std::string_view(drawing.dwg_class[object.type - 500].dxfname) == "AECC_TIN_SURFACE")
      surface = &object;
  }
  REQUIRE(surface != nullptr);
  const std::size_t bits = surface->num_unknown_bits;
  const auto decoded = libredwgcivil::DecodeTinSurface(surface->unknown_bits, bits);
  REQUIRE(decoded.has_value());
  CHECK(decoded->indices.size() == 398 * 3);
  CHECK(decoded->hiddenTriangles == 40);

  CHECK_FALSE(libredwgcivil::DecodeTinSurface(nullptr, bits).has_value());
  CHECK_FALSE(libredwgcivil::DecodeTinSurface(surface->unknown_bits, 35).has_value());
  // Cut inside the triangle table.
  CHECK_FALSE(libredwgcivil::DecodeTinSurface(surface->unknown_bits, 481000).has_value());

  std::vector<unsigned char> copy(surface->unknown_bits, surface->unknown_bits + (bits + 7) / 8);
  copy[0] ^= 0x01;  // signature mismatch
  CHECK_FALSE(libredwgcivil::DecodeTinSurface(copy.data(), bits).has_value());
  copy[0] ^= 0x01;
  copy[2] ^= 0x10;  // revision mismatch
  CHECK_FALSE(libredwgcivil::DecodeTinSurface(copy.data(), bits).has_value());
  dwg_free(&drawing);
}

TEST_CASE("Civil surface styles decode to the source API values",
          "[dwg][libredwg][civil3d][req479][surface][styles]") {
  std::ifstream file(SamplePath("rapides-surface-style-reference.json"));
  REQUIRE(file.good());
  const auto reference = nlohmann::json::parse(file);
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("rapides-substation-civil3d.dwg").c_str(), &drawing) < DWG_ERR_CRITICAL);
  const std::map<std::string, std::size_t> slot = {{"Points", 0}, {"Triangles", 1}, {"Boundary", 2},
                                                   {"MajorContour", 3}, {"MinorContour", 4}};
  REQUIRE(reference.at("styles").size() == 9);
  for (const auto& expected : reference.at("styles")) {
    const auto handle = std::stoull(expected.at("handle").get<std::string>(), nullptr, 16);
    const Dwg_Object* object = dwg_resolve_handle_silent(&drawing, handle);
    REQUIRE(object != nullptr);
    INFO(expected.at("name").get<std::string>());
    const std::size_t prefix = object->common_size + object->bitsize_pos;
    const std::size_t trailer = object->stringstream_size >= 32768 ? 33 : 17;
    REQUIRE(object->bitsize >= prefix + trailer + object->stringstream_size);
    const std::size_t strings = object->bitsize - prefix - trailer - object->stringstream_size;
    const auto style = libredwgcivil::DecodeSurfaceStyle(object->unknown_bits, object->num_unknown_bits,
                                                         strings, object->stringstream_size);
    REQUIRE(style.has_value());
    const std::string name = expected.at("name").get<std::string>();
    CHECK(std::u16string(style->name) == std::u16string(name.begin(), name.end()));
    CHECK(style->minorInterval == Catch::Approx(expected.at("minorInterval").get<double>()));
    CHECK(style->majorInterval == Catch::Approx(expected.at("majorInterval").get<double>()));
    REQUIRE(style->smoothContours.has_value());
    REQUIRE(style->smoothingFactor.has_value());
    CHECK(*style->smoothContours == expected.at("smoothContours").get<bool>());
    CHECK(*style->smoothingFactor == expected.at("smoothingFactor").get<unsigned>());
    for (const auto& [component, index] : slot) {
      const auto& want = expected.at("components").at(component);
      CHECK(style->components[index].visible == want.at("visible").get<bool>());
      const int aci = want.at("colorIndex").get<int>();
      CHECK(style->components[index].color == (aci == 256 ? 0xc0000000u : (0xc3000000u | static_cast<unsigned>(aci))));
    }
  }
  // Refuses anything that is not the verified revision, without returning a partial style.
  const Dwg_Object* any = dwg_resolve_handle_silent(&drawing, 0x30f29);
  REQUIRE(any != nullptr);
  CHECK_FALSE(libredwgcivil::DecodeSurfaceStyle(nullptr, 100, 50, 10).has_value());
  CHECK_FALSE(libredwgcivil::DecodeSurfaceStyle(any->unknown_bits, 40, 20, 10).has_value());
  dwg_free(&drawing);
}

TEST_CASE("Civil 3D TIN surface keeps its Civil surface style",
          "[dwg][libredwg][civil3d][req479][surface][styles]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d.dwg").c_str(), log,
                             /*asDxf=*/false));
  REQUIRE(state.drawing.cadSurfaces.size() == 1);
  const std::string name = "Standard [Copy] [Copy] [Copy] [Copy]";
  CHECK(state.drawing.cadSurfaces[0].styleName == name);
  const SurfaceStyle* style = SurfaceStyles::Find(state.drawing.surfaceStyles, name);
  REQUIRE(style != nullptr);
  // The drawing shows this surface as a contour map: 0.5 ft minor and 1 ft major contours with a
  // visible border, and no triangles.
  CHECK(style->minorIntervalFt == Catch::Approx(0.5));
  CHECK(style->majorIntervalFt == Catch::Approx(1.0));
  // Smoothing is on with factor 7, so the contours are smoothed (three Chaikin passes).
  CHECK(style->contourSmoothPasses == 3);
  CHECK_FALSE(style->triangles.visible);
  CHECK_FALSE(style->points.visible);
  CHECK(style->border.visible);
  CHECK(style->majorContour.visible);
  CHECK(style->minorContour.visible);
  // The built-in "Standard" is replaced by the drawing's own definition of that name.
  const SurfaceStyle* standard = SurfaceStyles::Find(state.drawing.surfaceStyles, "Standard");
  REQUIRE(standard != nullptr);
  CHECK(standard->minorIntervalFt == Catch::Approx(1.0));
  CHECK(standard->majorIntervalFt == Catch::Approx(2.0));
  CHECK(standard->contourSmoothPasses == 0);
}

TEST_CASE("Rapides Civil 3D drawing imports dimension and multileader style tables",
          "[dwg][libredwg][civil3d][req479][styles]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d.dwg").c_str(), log, false));
  CHECK(state.drawing.activeDimensionStyle.name == "LEE-STANDARD");
  CHECK(state.drawing.dimensionStyles.size() >= 8);
  for (const char* name : {"Annotative", "LEE-STANDARD", "Proposed-ANNO", "PRO-TEXT", "ROMANS", "SlabSurvey",
                           "Standard", "STANDARD_96_3"}) {
    INFO(name);
    CHECK(DimensionStyles::Find(state.drawing.dimensionStyles, name) != nullptr);
  }
  const DimensionStyle* lee = DimensionStyles::Find(state.drawing.dimensionStyles, "LEE-STANDARD");
  REQUIRE(lee != nullptr);
  CHECK((lee->unitFormat == DimUnitFormat::Architectural || lee->unitFormat == DimUnitFormat::Engineering ||
         !lee->unitSuffix.empty()));
  CHECK(state.drawing.multileaderStyles.size() >= 6);
  for (const char* name :
       {"l100s Straight", "l60s Sline", "l60s Straight", "l80s Sline", "l80s Straight", "Standard"}) {
    INFO(name);
    CHECK(MultileaderStyles::Find(state.drawing.multileaderStyles, name) != nullptr);
  }
  CHECK(state.drawing.surfaceStyles.size() >= 9);
}

TEST_CASE("Civil label font fallback uses romans.shx without a decoded style font",
          "[dwg][libredwg][civil3d][req479][labels]") {
  AppCommandState state;
  TextStyles::EnsureStandard(state.drawing.textStyles);
  for (TextStyle& style : state.drawing.textStyles) style.fontFamily.clear();
  CHECK(libredwgcad_detail::CivilLabelFontFamily(state, nullptr) == TextStyles::kDefaultFontFamily);
}

TEST_CASE("Civil 3D surface elevation labels decode and import as marker plus elevation text",
          "[dwg][libredwg][civil3d][req479][surface][labels]") {
  std::ifstream file(SamplePath("rapides-elevation-label-reference.json"));
  REQUIRE(file.good());
  const auto reference = nlohmann::json::parse(file);
  const auto& labels = reference.at("labels");
  REQUIRE(labels.size() == 11);

  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("rapides-substation-civil3d.dwg").c_str(), &drawing) < DWG_ERR_CRITICAL);
  for (const auto& expected : labels) {
    const auto handle = std::stoull(expected.at("handle").get<std::string>(), nullptr, 16);
    const Dwg_Object* object = dwg_resolve_handle_silent(&drawing, handle);
    REQUIRE(object != nullptr);
    const auto decoded = libredwgcivil::DecodeSurfaceElevationLabel(
        object->unknown_bits, static_cast<std::size_t>(object->num_unknown_bits));
    REQUIRE(decoded.has_value());
    CHECK(decoded->location.x == Catch::Approx(expected.at("x").get<double>()).margin(1.e-6));
    CHECK(decoded->location.y == Catch::Approx(expected.at("y").get<double>()).margin(1.e-6));
    CHECK(decoded->location.z == Catch::Approx(expected.at("z").get<double>()).margin(1.e-9));
  }
  const auto collectorNameFromEntity = [&](const Dwg_Object& entity) -> std::string {
    const std::size_t prefix = entity.common_size + entity.bitsize_pos;
    if (entity.bitsize < prefix) return {};
    const auto refs = libredwgcivil::DecodeHandleList(entity.unknown_bits, entity.num_unknown_bits,
                                                      entity.bitsize - prefix, entity.handle.value);
    for (uint64_t handle : refs) {
      const Dwg_Object* collector = dwg_resolve_handle_silent(&drawing, handle);
      if (collector == nullptr || collector->type < 500) continue;
      const char* className = drawing.dwg_class[collector->type - 500].dxfname;
      if (className == nullptr || std::strcmp(className, "AECC_LABEL_COLLECTOR_STYLE") != 0) continue;
      const std::size_t collectorPrefix = collector->common_size + collector->bitsize_pos;
      const std::size_t trailer = collector->stringstream_size >= 32768 ? 33 : 17;
      if (!collector->has_strings ||
          collector->bitsize < collectorPrefix + trailer + collector->stringstream_size)
        continue;
      const std::size_t strings =
          collector->bitsize - collectorPrefix - trailer - collector->stringstream_size;
      const auto decoded = libredwgcivil::DecodeLabelStyle(collector->unknown_bits,
                                                           collector->num_unknown_bits, strings,
                                                           collector->stringstream_size);
      if (!decoded.has_value() || decoded->name.empty()) continue;
      return libredwgcad_detail::DecodeDwgString(decoded->name.c_str(), true);
    }
    return {};
  };
  for (const auto& expected : labels) {
    const auto handle = std::stoull(expected.at("handle").get<std::string>(), nullptr, 16);
    const Dwg_Object* object = dwg_resolve_handle_silent(&drawing, handle);
    REQUIRE(object != nullptr);
    CHECK(collectorNameFromEntity(*object) == expected.at("style").get<std::string>());
  }
  const Dwg_Object* first = dwg_resolve_handle_silent(&drawing, 0x30f65);
  REQUIRE(first != nullptr);
  const std::size_t bits = first->num_unknown_bits;
  CHECK_FALSE(libredwgcivil::DecodeSurfaceElevationLabel(nullptr, bits).has_value());
  CHECK_FALSE(libredwgcivil::DecodeSurfaceElevationLabel(first->unknown_bits, 800).has_value());
  std::vector<unsigned char> copy(first->unknown_bits, first->unknown_bits + (bits + 7) / 8);
  copy[1] ^= 0x01;  // revision mismatch
  CHECK_FALSE(libredwgcivil::DecodeSurfaceElevationLabel(copy.data(), bits).has_value());
  copy[1] ^= 0x01;
  copy[44] ^= 0xff;  // the raw (x, y) copy no longer agrees with the compact point
  CHECK_FALSE(libredwgcivil::DecodeSurfaceElevationLabel(copy.data(), bits).has_value());
  dwg_free(&drawing);

  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d.dwg").c_str(), log,
                             /*asDxf=*/false));
  const auto elevationOnlyStyle = std::find_if(state.drawing.surveyPointLabelStyles.begin(),
                                                 state.drawing.surveyPointLabelStyles.end(),
                                                 [](const SurveyPointLabelStyleDefinition& value) {
                                                   return value.name == "Elevation Only";
                                                 });
  REQUIRE(elevationOnlyStyle != state.drawing.surveyPointLabelStyles.end());
  CHECK(elevationOnlyStyle->fontFamily != "Arial");
  for (const auto& expected : labels) {
    const std::string text = expected.at("text").get<std::string>();
    const double localX = expected.at("x").get<double>() - state.drawing.worldDocumentOriginX;
    const double localY = expected.at("y").get<double>() - state.drawing.worldDocumentOriginY;
    const auto annotation = std::find_if(state.drawing.cadAnnotations.begin(), state.drawing.cadAnnotations.end(),
        [&](const CadAnnotation& value) {
          return value.text == text && std::fabs(value.insX - (localX + 2.5)) < 0.01 &&
                 std::fabs(value.insY - localY) < 0.01;
        });
    INFO(text);
    REQUIRE(annotation != state.drawing.cadAnnotations.end());
    CHECK(annotation->mtextAttach == 4);
    CHECK(annotation->plottedHeightInches * state.drawing.modelUnitsPerPlottedInch ==
          Catch::Approx(expected.at("textHeight").get<double>()).margin(1.e-4));
    bool markerFound = false;
    for (std::size_t i = 0; i + 3 < state.drawing.userCirclesCxCyZR.size(); i += 4)
      markerFound |= std::fabs(state.drawing.userCirclesCxCyZR[i] - localX) < 1.e-3 &&
                     std::fabs(state.drawing.userCirclesCxCyZR[i + 1] - localY) < 1.e-3 &&
                     std::fabs(state.drawing.userCirclesCxCyZR[i + 3] - expected.at("markerRadius").get<double>()) < 1.e-9;
    CHECK(markerFound);
    CHECK_FALSE(annotation->fontFamily.empty());
    CHECK(annotation->fontFamily == elevationOnlyStyle->fontFamily);
  }
}

TEST_CASE("Civil 3D surface contour labels decode and import as elevation text",
          "[dwg][libredwg][civil3d][req479][surface][labels]") {
  std::ifstream file(SamplePath("rapides-contour-label-reference.json"));
  REQUIRE(file.good());
  const auto reference = nlohmann::json::parse(file);
  const auto& labels = reference.at("labels");
  REQUIRE(labels.size() == 44);
  REQUIRE(reference.at("emptyGroups").size() == 6);

  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("rapides-substation-civil3d.dwg").c_str(), &drawing) < DWG_ERR_CRITICAL);
  const auto decode = [&](const Dwg_Object* object) {
    return libredwgcivil::DecodeSurfaceContourLabel(object->unknown_bits,
        static_cast<std::size_t>(object->num_unknown_bits), object->tio.entity->preview,
        static_cast<std::size_t>(object->tio.entity->preview_size));
  };
  for (const auto& expected : labels) {
    const auto handle = std::stoull(expected.at("handle").get<std::string>(), nullptr, 16);
    const Dwg_Object* object = dwg_resolve_handle_silent(&drawing, handle);
    REQUIRE(object != nullptr);
    const auto decoded = decode(object);
    REQUIRE(decoded.has_value());
    CHECK(decoded->x == Catch::Approx(expected.at("x").get<double>()).margin(1.e-6));
    CHECK(decoded->y == Catch::Approx(expected.at("y").get<double>()).margin(1.e-6));
    CHECK(decoded->z == Catch::Approx(expected.at("z").get<double>()).margin(1.e-9));
  }
  for (const auto& handleText : reference.at("emptyGroups")) {
    const Dwg_Object* object = dwg_resolve_handle_silent(&drawing, std::stoull(handleText.get<std::string>(), nullptr, 16));
    REQUIRE(object != nullptr);
    CHECK_FALSE(decode(object).has_value());
  }
  const Dwg_Object* first = dwg_resolve_handle_silent(&drawing, 0x30fb1);
  REQUIRE(first != nullptr);
  const std::size_t bits = first->num_unknown_bits;
  CHECK_FALSE(libredwgcivil::DecodeSurfaceContourLabel(nullptr, bits, first->tio.entity->preview,
      static_cast<std::size_t>(first->tio.entity->preview_size)).has_value());
  CHECK_FALSE(libredwgcivil::DecodeSurfaceContourLabel(first->unknown_bits, bits, nullptr, 0).has_value());
  std::vector<unsigned char> copy(first->unknown_bits, first->unknown_bits + (bits + 7) / 8);
  copy[1] ^= 0x01;  // revision mismatch
  CHECK_FALSE(libredwgcivil::DecodeSurfaceContourLabel(copy.data(), bits, first->tio.entity->preview,
      static_cast<std::size_t>(first->tio.entity->preview_size)).has_value());
  copy[1] ^= 0x01;
  copy[100] ^= 0xff;  // stored x no longer agrees with the outline's centre
  CHECK_FALSE(libredwgcivil::DecodeSurfaceContourLabel(copy.data(), bits, first->tio.entity->preview,
      static_cast<std::size_t>(first->tio.entity->preview_size)).has_value());
  dwg_free(&drawing);

  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d.dwg").c_str(), log,
                             /*asDxf=*/false));
  const double pi = 3.14159265358979323846;
  for (const auto& expected : labels) {
    const std::string text = expected.at("text").get<std::string>();
    const double localX = expected.at("x").get<double>() - state.drawing.worldDocumentOriginX;
    const double localY = expected.at("y").get<double>() - state.drawing.worldDocumentOriginY;
    const auto annotation = std::find_if(state.drawing.cadAnnotations.begin(), state.drawing.cadAnnotations.end(),
        [&](const CadAnnotation& value) {
          return value.text == text && std::fabs(value.insX - localX) < 0.01 && std::fabs(value.insY - localY) < 0.01;
        });
    INFO(expected.at("handle").get<std::string>() << " " << text);
    REQUIRE(annotation != state.drawing.cadAnnotations.end());
    CHECK(annotation->mtextAttach == 5);
    CHECK(annotation->plottedHeightInches * state.drawing.modelUnitsPerPlottedInch ==
          Catch::Approx(expected.at("textHeight").get<double>()).margin(1.e-4));
    // Rotation follows the contour, derived from the surface: within 15 degrees of Civil's (text
    // direction is equivalent modulo 180 degrees).
    double difference = std::fmod(std::fabs(annotation->rotationRad - expected.at("rotation").get<double>()), pi);
    difference = (std::min)(difference, pi - difference);
    CHECK(difference < 15.0 * pi / 180.0);
    CHECK_FALSE(annotation->fontFamily.empty());
  }
  // Groups without a label (and the 7,464 parcels) no longer leave their empty-label box at the
  // world origin, three million feet from the site.
  for (std::size_t i = 0; i + 2 < state.drawing.userPolylineVerts.size(); i += 3) {
    const double worldX = state.drawing.userPolylineVerts[i] + state.drawing.worldDocumentOriginX;
    const double worldY = state.drawing.userPolylineVerts[i + 1] + state.drawing.worldDocumentOriginY;
    const bool atOrigin = worldY >= -1.e-6 && worldY <= 0.12 && worldX >= 0.0 && worldX <= 1.5;
    CHECK_FALSE(atOrigin);
  }
}

TEST_CASE("Civil 3D point descriptions and point groups import with the points",
          "[dwg][libredwg][civil3d][req479][points]") {
  std::ifstream file(SamplePath("rapides-point-reference.json"));
  REQUIRE(file.good());
  const auto reference = nlohmann::json::parse(file);
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d-pointtables.dwg").c_str(), log,
                             /*asDxf=*/false));
  REQUIRE(state.drawing.surveyPoints.size() == 353);

  // Literal descriptions and Civil's predefined CP string token both match the source API.
  std::size_t described = 0;
  for (const auto& expected : reference.at("points")) {
    const int number = expected.at("number").get<int>();
    const auto point = std::find_if(state.drawing.surveyPoints.begin(), state.drawing.surveyPoints.end(),
                                    [&](const SurveyPoint& value) { return value.id == number; });
    REQUIRE(point != state.drawing.surveyPoints.end());
    INFO("point " << number);
    CHECK(point->rawDescription == expected.at("rawDescription").get<std::string>());
    CHECK(point->description == point->rawDescription);
    ++described;
  }
  CHECK(described == 353);

  // Point groups: all 25 import by name with the stored membership. One group (WATER, which holds
  // no points) has a layout whose list cannot be verified and is imported empty and reported.
  REQUIRE(reference.at("groups").size() == 25);
  CHECK(state.drawing.pointGroups.size() == 25);
  // The Prospector lists groups in Civil's order, which the API reports as the reference order.
  for (std::size_t i = 0; i < 25 && i < state.drawing.pointGroups.size(); ++i)
    CHECK(state.drawing.pointGroups[i].name == reference.at("groups")[i].at("name").get<std::string>());
  for (const auto& expected : reference.at("groups")) {
    const std::string name = expected.at("name").get<std::string>();
    const auto group = std::find_if(state.drawing.pointGroups.begin(), state.drawing.pointGroups.end(),
                                    [&](const PointGroup& value) { return value.name == name; });
    INFO(name);
    REQUIRE(group != state.drawing.pointGroups.end());
    std::vector<int> want = expected.at("members").get<std::vector<int>>();
    std::vector<int> got = group->rule.explicitIds;
    std::sort(want.begin(), want.end());
    std::sort(got.begin(), got.end());
    CHECK(got == want);
  }
  CHECK(std::any_of(log.begin(), log.end(), [](const std::string& line) {
    return line.find("Civil point groups decoded: 25") != std::string::npos; }));
}

TEST_CASE("Civil point node and group decoders refuse layouts they cannot verify",
          "[dwg][libredwg][civil3d][req479][points]") {
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("rapides-substation-civil3d-pointtables.dwg").c_str(), &drawing) < DWG_ERR_CRITICAL);
  const Dwg_Object* node = nullptr;
  for (BITCODE_BL i = 0; i < drawing.num_objects && node == nullptr; ++i) {
    const Dwg_Object& object = drawing.object[i];
    if (object.type >= 500 && object.type - 500 < drawing.num_classes &&
        std::string_view(drawing.dwg_class[object.type - 500].dxfname) == "AECC_POINT_NODE")
      node = &object;
  }
  REQUIRE(node != nullptr);
  const std::size_t prefix = node->common_size + node->bitsize_pos;
  const std::size_t trailer = node->stringstream_size >= 32768 ? 33 : 17;
  const std::size_t strings = node->bitsize - prefix - trailer - node->stringstream_size;
  const auto decoded = libredwgcivil::DecodePointNodeDescriptions(
      node->unknown_bits, node->num_unknown_bits, strings, node->stringstream_size);
  REQUIRE(decoded.has_value());
  CHECK(decoded->size() == 353);
  CHECK_FALSE(libredwgcivil::DecodePointNodeDescriptions(nullptr, 100, 50, 10).has_value());
  CHECK_FALSE(libredwgcivil::DecodePointNodeDescriptions(node->unknown_bits, node->num_unknown_bits,
                                                         strings, node->stringstream_size - 400).has_value());
  CHECK_FALSE(libredwgcivil::DecodePointNodeDescriptions(node->unknown_bits, node->num_unknown_bits,
                                                         strings - 64, node->stringstream_size).has_value());

  const std::unordered_set<int> none;
  CHECK_FALSE(libredwgcivil::DecodePointGroup(nullptr, 100, 50, 10, none).has_value());
  dwg_free(&drawing);
}

TEST_CASE("Civil point-group display priority supplies styles without replacing point overrides",
          "[dwg][libredwg][civil3d][req479][points]") {
  for (const bool explicitStyles : {false, true}) {
    AppCommandState state;
    std::vector<std::string> log;
    REQUIRE(ImportLibreCadFile(state, SamplePath(explicitStyles
        ? "rapides-substation-civil3d-pointtables.dwg" : "rapides-substation-civil3d.dwg").c_str(),
        log, false));
    REQUIRE(state.drawing.surveyPoints.size() == 353);
    CHECK(state.drawing.modelUnitsPerPlottedInch == Catch::Approx(20.f));
    for (const auto& point : state.drawing.surveyPoints) {
      INFO("point " << point.id << ", explicit overrides " << explicitStyles);
      CHECK(point.styleName == (explicitStyles ? "Basic" : "no points"));
      CHECK(point.labelStyleName == "no points");
      CHECK(SurveyPointMarkerVisible(point, state.drawing.surveyPointStyles) == explicitStyles);
    }
    CHECK(std::none_of(log.begin(), log.end(), [](const std::string& line) {
      return line.find("member list could not be verified") != std::string::npos;
    }));
  }
}

TEST_CASE("Civil point label collections retain source visibility and component expressions",
          "[dwg][libredwg][civil3d][req479][points][styles]") {
  std::ifstream file(SamplePath("rapides-point-label-style-reference.json"));
  REQUIRE(file.good());
  const auto reference = nlohmann::json::parse(file);
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d-pointtables.dwg").c_str(), log, false));
  REQUIRE(state.drawing.surveyPointLabelStyles.size() == 10);
  for (const auto& expected : reference.at("styles")) {
    const auto style = std::find_if(state.drawing.surveyPointLabelStyles.begin(), state.drawing.surveyPointLabelStyles.end(),
        [&](const SurveyPointLabelStyleDefinition& value) { return value.name == expected.at("name"); });
    INFO(expected.at("name"));
    REQUIRE(style != state.drawing.surveyPointLabelStyles.end());
    CHECK(style->visible == expected.at("visible").get<bool>());
    if (expected.at("components").size() > 0 && expected.at("components")[0].contains("height"))
      CHECK(style->textHeightPlottedInches ==
            Catch::Approx(expected.at("components")[0].at("height").get<double>() * 12.0));
    CHECK_FALSE(style->fontFamily.empty());
    REQUIRE(style->civilTextContents.size() == expected.at("components").size());
    for (std::size_t i = 0; i < style->civilTextContents.size(); ++i) {
      std::string content = style->civilTextContents[i];
      // Independent API reference uses readable property names. DWG expressions use stable
      // numeric property/modifier IDs and escape an MTEXT paragraph slash a second time.
      for (const auto& [encoded, readable] : std::vector<std::pair<std::string, std::string>>{
          {"16797697", "Point Number"}, {"33574914", "Point Elevation"},
          {"67129348", "Full Description"}, {"33574917", "Northing"}, {"33574918", "Easting"},
          {"2097", "Uft"}, {"2387", "P2"}, {"2388", "P3"}, {"2433", "RN"},
          {"2593", "Sn"}, {"2609", "OF"}, {"2657", "AP"}, {"2449", "CP"}, {"\\\\P", "\\P"}}) {
        for (std::size_t p = 0; (p = content.find(encoded, p)) != std::string::npos; p += readable.size())
          content.replace(p, encoded.size(), readable);
      }
      CHECK(content == expected.at("components")[i].at("content").get<std::string>());
    }
  }
  for (const auto& point : state.drawing.surveyPoints)
    CHECK_FALSE(SurveyPointNamedLabelVisible(point, state.drawing.surveyPointLabelStyles));
  CHECK(std::none_of(log.begin(), log.end(), [](const std::string& line) {
    return line.find("point text content not decoded") != std::string::npos ||
           line.find("point label visibility not decoded") != std::string::npos;
  }));
}

TEST_CASE("Native DWG point markers retain custom geometry color and hidden labels",
          "[dwg][libredwg][req479][points][styles]") {
  ScratchDir dir("styled-point-export");
  const auto path = (dir.path / "points.dwg").string();
  AppCommandState state;
  state.drawing.modelUnitsPerPlottedInch = 20.f;
  SurveyPointStyleDefinition style;
  style.name = "White Plus";
  style.hasExplicitMarkerGeometry = true;
  style.customMarker = 2;
  style.crossSpanPlottedInches = .1f;
  style.color = "ACI:7";
  state.drawing.surveyPointStyles.push_back(style);
  SurveyPointLabelStyleDefinition label;
  label.name = "Hidden labels";
  label.visible = false;
  state.drawing.surveyPointLabelStyles.push_back(label);
  SurveyPoint point;
  point.id = 17;
  point.easting = 3254400.123;
  point.northing = 313800.456;
  point.elevation = 83.2;
  point.styleName = style.name;
  point.labelStyleName = label.name;
  point.description = "CONTROL";
  state.drawing.surveyPoints.push_back(point);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(state, path.c_str(), log));
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(path.c_str(), &drawing) < DWG_ERR_CRITICAL);
  int lines = 0, circles = 0, attributes = 0;
  for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
    const auto& object = drawing.object[i];
    if (object.fixedtype == DWG_TYPE_LINE) {
      ++lines;
      const auto* line = object.tio.entity->tio.LINE;
      CHECK(std::hypot(line->end.x - line->start.x, line->end.y - line->start.y) == Catch::Approx(2.0));
    }
    if (object.fixedtype == DWG_TYPE_CIRCLE) ++circles;
    if (object.fixedtype == DWG_TYPE_ATTRIB) {
      ++attributes;
      CHECK((object.tio.entity->tio.ATTRIB->flags & 1u) != 0);
      CHECK(object.tio.entity->tio.ATTRIB->mtext_type == 1);
      CHECK(object.tio.entity->entmode == 0);
      REQUIRE(object.tio.entity->ownerhandle != nullptr);
      const auto* owner = dwg_resolve_handle_silent(&drawing, object.tio.entity->ownerhandle->absolute_ref);
      REQUIRE(owner != nullptr);
      CHECK(owner->fixedtype == DWG_TYPE_INSERT);
    }
    if (object.fixedtype == DWG_TYPE_ATTDEF) {
      CHECK(object.tio.entity->tio.ATTDEF->width_factor == Catch::Approx(1.0));
      CHECK(object.tio.entity->tio.ATTDEF->mtext_type == 1);
    }
    if (object.fixedtype == DWG_TYPE_INSERT) {
      const auto* insert = object.tio.entity->tio.INSERT;
      for (BITCODE_BL j = 0; j < insert->num_owned; ++j)
        CHECK(insert->attribs[j]->handleref.code == 3);
    }
  }
  CHECK(lines == 2);
  CHECK(circles == 0);
  CHECK(attributes == 2);
  dwg_free(&drawing);
}

TEST_CASE("Civil point table segments retain row offsets insertion and exact group reference",
          "[dwg][libredwg][civil3d][req479][tables]") {
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("rapides-substation-civil3d-pointtables.dwg").c_str(), &drawing) < DWG_ERR_CRITICAL);
  unsigned segments = 0;
  for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
    const auto& object = drawing.object[i];
    if (object.type < 500 || object.type - 500 >= drawing.num_classes ||
        std::string_view(drawing.dwg_class[object.type - 500].dxfname) != "AECC_POINT_TABLE") continue;
    INFO("table handle " << object.handle.value);
    const std::size_t prefix = object.common_size + object.bitsize_pos;
    const std::size_t strings = object.bitsize - prefix - 17 - object.stringstream_size;
    const auto decoded = libredwgcivil::DecodePointTable(object.unknown_bits, object.num_unknown_bits, strings);
    REQUIRE(decoded.has_value());
    CHECK(decoded->maximumRows == 20);
    CHECK(decoded->firstRow == segments * 20);
    const auto preview = libredwgcivil::DecodeProxyGraphicPolylines(object.tio.entity->preview,
                                                                   object.tio.entity->preview_size);
    REQUIRE(preview.has_value());
    REQUIRE(preview->size() == 1);
    REQUIRE(preview->front().size() == 5);
    CHECK(decoded->transform[3] == Catch::Approx((*preview)[0][3].x));
    CHECK(decoded->transform[7] == Catch::Approx((*preview)[0][3].y));
    if (segments == 0) {
      const auto handles = libredwgcivil::DecodeHandleList(object.unknown_bits, object.num_unknown_bits,
                                                          object.bitsize - prefix, object.handle.value);
      REQUIRE_FALSE(handles.empty());
      const auto* group = dwg_resolve_handle_silent(&drawing, handles.back());
      REQUIRE(group != nullptr);
      REQUIRE(group->type >= 500);
      CHECK(std::string_view(drawing.dwg_class[group->type - 500].dxfname) == "AECC_POINT_PG");
    }
    CHECK_FALSE(libredwgcivil::DecodePointTable(object.unknown_bits, strings - 1, strings).has_value());
    ++segments;
  }
  CHECK(segments == 18);
  CHECK_FALSE(libredwgcivil::DecodePointTable(nullptr, 4000, 3000).has_value());
  dwg_free(&drawing);
}

TEST_CASE("Civil point table styles decode drawing columns expressions and text sizes",
          "[dwg][libredwg][civil3d][req479][tables]") {
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("rapides-substation-civil3d-pointtables.dwg").c_str(), &drawing) < DWG_ERR_CRITICAL);
  const std::array<uint64_t, 4> handles = {0x1973, 0x19a2, 0x1a6bd, 0x2f9b4};
  const std::array<std::u16string, 4> names = {u"Latitude and Longitude", u"PNEZD format", u"Standard", u"NCRS N-E-LAT-LON"};
  for (std::size_t i = 0; i < handles.size(); ++i) {
    const auto* object = dwg_resolve_handle_silent(&drawing, handles[i]);
    REQUIRE(object != nullptr);
    const auto prefix = object->common_size + object->bitsize_pos;
    const auto strings = object->bitsize - prefix - 17 - object->stringstream_size;
    const auto style = libredwgcivil::DecodeTableStyle(object->unknown_bits, object->num_unknown_bits,
                                                      strings, object->stringstream_size);
    REQUIRE(style.has_value());
    CHECK(style->name == names[i]);
    CHECK(style->columns.size() == (i == 3 ? 6 : 5));
    CHECK(style->columns.front().expression == u"<[16797697]>");
    if (i != 2) CHECK(style->columns.back().expression == u"<[167792643(2449)]>");
    else CHECK(style->columns[1].expression == u"<[167792643(2449)]>");
    CHECK(style->dataTextHeight == Catch::Approx(i == 3 ? .006666666666666666 : .008333333333333333));
    CHECK(style->headerTextHeight == Catch::Approx(style->dataTextHeight));
    CHECK(style->titleTextHeight == Catch::Approx(i < 2 ? .0125 : style->dataTextHeight));
    for (const auto& column : style->columns) CHECK(column.width == 0);
    CHECK_FALSE(libredwgcivil::DecodeTableStyle(object->unknown_bits, strings - 1,
                                               strings, object->stringstream_size).has_value());
    if (handles[i] == 0x19a2) {
      CHECK(style->displayComponents[0].color == 0xc0000000u);
      CHECK(style->displayComponents[7].color == 0xc0000000u);
      CHECK(style->displayComponents[10].color == 0xc0000000u);
    }
  }
  dwg_free(&drawing);
}

TEST_CASE("Civil point tables import editable rows from their drawing-owned group and style",
          "[dwg][libredwg][civil3d][req479][tables]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d-pointtables.dwg").c_str(), log, false));
  REQUIRE(state.drawing.cadTables.size() == 18);
  REQUIRE(state.drawing.cadTableAttrs.size() == 18);
  const auto& first = state.drawing.cadTables.front();
  CHECK(first.styleName == "PNEZD format");
  CHECK(first.cols == 5);
  REQUIRE(first.cells.size() == 110);
  CHECK(first.cells[0] == "Point Table");
  CHECK(first.cells[5] == "Point #");
  CHECK(first.cells[6] == "Elevation");
  CHECK(first.cells[10] == "65");
  CHECK(first.cells[15] == "1");
  CHECK(first.cells[19] == "CP");
  // The column proportions come from SHX glyph metrics, which exist only where an Autodesk font folder is installed.
  const auto* measuringFont = Shx::Resolve(first.fontFamily);
  const bool measuredWithShx = measuringFont != nullptr && measuringFont->valid();
  if (measuredWithShx) CHECK(first.width == Catch::Approx(93.4285714286));
  else CHECK(first.width > 0.f);
  CHECK(first.height == Catch::Approx(135.6666666667));
  CHECK(first.plottedHeightInches == Catch::Approx(.1));
  CHECK(first.mergeTitleRow);
  CHECK(first.surveyPointDataRows);
  REQUIRE(first.columnWeights.size() == 5);
  // Civil point-table styles keep oracle grid/border/data colors when components decode as ByLayer.
  const auto pnezd = std::find_if(state.drawing.tableStyles.begin(), state.drawing.tableStyles.end(),
                                     [](const CadTableStyle& style) {
                                       return style.civilStyleName == "PNEZD format";
                                     });
  REQUIRE(pnezd != state.drawing.tableStyles.end());
  CHECK(pnezd->gridLineColor == "1");
  CHECK(pnezd->borderColor == "5");
  CHECK((pnezd->dataTextColor == "150" || pnezd->dataTextColor == "#007FFF"));
  REQUIRE(first.columnWeights.size() == 5);
  if (measuredWithShx) CHECK(first.columnWeights[4] > first.columnWeights[0]);
  CHECK(state.drawing.cadTableAttrs.front().layer == "V-NODE-TABL");
  CHECK(state.drawing.cadTables.back().cells.size() == 75);
  unsigned styles = 0;
  for (const auto& style : state.drawing.tableStyles) if (!style.civilStyleName.empty()) ++styles;
  CHECK(styles == 4);
}

TEST_CASE("AutoCAD-authored R2018 attributes keep their exact binary field boundary",
          "[dwg][libredwg][attributes]") {
  Dwg_Data drawing{};
  const int error = dwg_read_file(SamplePath("autocad-r2018-point-attributes.dwg").c_str(), &drawing);
  REQUIRE(error < DWG_ERR_CRITICAL);
  CHECK(error == 0);
  auto checkBody = [](const Dwg_Data& data, std::size_t definitionBits) {
    unsigned attributes = 0;
    unsigned definitions = 0;
    for (BITCODE_BL i = 0; i < data.num_objects; ++i) {
      const auto& object = data.object[i];
      if (object.fixedtype != DWG_TYPE_ATTRIB && object.fixedtype != DWG_TYPE_ATTDEF) continue;
      const std::size_t body = object.bitsize - object.common_size - object.bitsize_pos -
                               object.stringstream_size - 17;
      if (object.fixedtype == DWG_TYPE_ATTRIB) {
        CHECK(body == 229);
        ++attributes;
      } else {
        CHECK(body == definitionBits);
        ++definitions;
      }
    }
    CHECK(attributes == 1);
    CHECK(definitions == 1);
  };
  checkBody(drawing, 243);
  ScratchDir dir("autocad-attribute-boundary");
  const auto path = (dir.path / "roundtrip.dwg").string();
  REQUIRE(dwg_write_file(path.c_str(), &drawing) == 0);
  dwg_free(&drawing);
  REQUIRE(dwg_read_file(path.c_str(), &drawing) < DWG_ERR_CRITICAL);
  // The writer uses the one-bit default normal instead of the source's explicit
  // seven-bit (0,0,1) normal. ATTDEF otherwise retains its eight-bit trailing field.
  checkBody(drawing, 237);
  dwg_free(&drawing);
}

TEST_CASE("R2018 MTEXT constructors use the native embedded-object class defaults",
          "[dwg][libredwg][mtext][req479]") {
  Dwg_Data reference{};
  REQUIRE(dwg_read_file(SamplePath("autocad-r2018-block-mtext.dwg").c_str(), &reference) == 0);
  const Dwg_Entity_MTEXT* native = nullptr;
  for (BITCODE_BL i = 0; i < reference.num_objects; ++i)
    if (reference.object[i].fixedtype == DWG_TYPE_MTEXT) native = reference.object[i].tio.entity->tio.MTEXT;
  REQUIRE(native != nullptr);
  Dwg_Data* drawing = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(drawing != nullptr);
  const dwg_point_3d insertion{0, 0, 0};
  auto* text = dwg_add_MTEXT(dwg_model_space_object(drawing)->tio.object->tio.BLOCK_HEADER,
                            &insertion, 4, "FO");
  REQUIRE(text != nullptr);
  CHECK(text->is_not_annotative == native->is_not_annotative);
  CHECK(text->class_version == native->class_version);
  CHECK(text->default_flag == native->default_flag);
  CHECK(text->ignore_attachment == native->ignore_attachment);
  text->attachment = 5;
  ScratchDir dir("mtext-embedded-attachment");
  const auto path = (dir.path / "center.dwg").string();
  REQUIRE(dwg_write_file(path.c_str(), drawing) == 0);
  Dwg_Data centered{};
  REQUIRE(dwg_read_file(path.c_str(), &centered) == 0);
  for (BITCODE_BL i = 0; i < centered.num_objects; ++i) {
    if (centered.object[i].fixedtype != DWG_TYPE_MTEXT) continue;
    const auto* value = centered.object[i].tio.entity->tio.MTEXT;
    CHECK(value->attachment == 5);
    CHECK(value->ignore_attachment == 5);
  }
  dwg_free(&centered);
  dwg_free(drawing);
  free(drawing);
  dwg_free(&reference);
}

TEST_CASE("AutoCAD R2018 entity material flags precede shadow and plot-style flags",
          "[dwg][libredwg][material][req479]") {
  const bool noShadows = GENERATE(false, true);
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath(noShadows ? "autocad-r2018-material-shadow-flags.dwg" :
      "autocad-r2018-mesh-material.dwg").c_str(), &drawing) == 0);
  unsigned hosts = 0;
  for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
    const auto& object = drawing.object[i];
    if (object.fixedtype != DWG_TYPE_POLYLINE_PFACE) continue;
    const auto* entity = object.tio.entity;
    CHECK(entity->material_flags == 3);
    CHECK(entity->shadow_flags == (noShadows ? 3 : 0));
    CHECK(entity->plotstyle_flags == 0);
    REQUIRE(entity->material != nullptr);
    const auto* material = dwg_resolve_handle_silent(&drawing, entity->material->absolute_ref);
    REQUIRE(material != nullptr);
    CHECK(material->fixedtype == DWG_TYPE_MATERIAL);
    ++hosts;
  }
  CHECK(hosts == 1);
  dwg_free(&drawing);
}

TEST_CASE("AutoCAD R2018 multileader omits the legacy arrowhead array",
          "[dwg][libredwg][multileader][req479]") {
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("autocad-r2018-mleader.dwg").c_str(), &drawing) == 0);
  unsigned count = 0;
  for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
    if (drawing.object[i].fixedtype != DWG_TYPE_MULTILEADER) continue;
    const auto* leader = drawing.object[i].tio.entity->tio.MULTILEADER;
    CHECK(leader->num_blocklabels == 0);
    CHECK(leader->scale_factor == Catch::Approx(1.0));
    CHECK(leader->ctx.num_leaders == 1);
    CHECK(leader->ctx.has_content_txt == 1);
    // Native storage keeps the head in the line and its tail in the leader cluster.
    REQUIRE(leader->ctx.leaders[0].lines[0].num_points == 1);
    CHECK(leader->ctx.leaders[0].lines[0].points[0].x == 0);
    CHECK(leader->ctx.leaders[0].lines[0].points[0].y == 0);
    CHECK(leader->ctx.leaders[0].lastleaderlinepoint.x == 3);
    CHECK(leader->ctx.leaders[0].lastleaderlinepoint.y == 4);
    ++count;
  }
  CHECK(count == 1);
  dwg_free(&drawing);
}

TEST_CASE("AutoCAD R2018 multileader survives LibreDWG write and reread",
          "[dwg][libredwg][multileader][req479][issue993]") {
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("autocad-r2018-mleader.dwg").c_str(), &drawing) == 0);
  ScratchDir dir("r2018-mleader-roundtrip");
  const auto path = (dir.path / "roundtrip.dwg").string();
  REQUIRE(dwg_write_file(path.c_str(), &drawing) == 0);
  dwg_free(&drawing);
  Dwg_Data again{};
  const int error = dwg_read_file(path.c_str(), &again);
  REQUIRE(error < DWG_ERR_CRITICAL);
  CHECK(error == 0);
  unsigned count = 0;
  for (BITCODE_BL i = 0; i < again.num_objects; ++i) {
    if (again.object[i].fixedtype != DWG_TYPE_MULTILEADER) continue;
    const auto* leader = again.object[i].tio.entity->tio.MULTILEADER;
    REQUIRE(leader != nullptr);
    CHECK(leader->num_blocklabels == 0);
    CHECK(leader->num_arrowheads == 0);
    CHECK(leader->scale_factor == Catch::Approx(1.0));
    ++count;
  }
  CHECK(count == 1);
  dwg_free(&again);
}

TEST_CASE("Rapides multileaders export as decodable R2018 MULTILEADER entities",
          "[dwg][libredwg][multileader][req479][issue993]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d.dwg").c_str(), log, false));
  REQUIRE(state.drawing.cadMultileaders.size() == 3);
  state.dwgExportVersion = DwgSaveVersion::R2018;
  ScratchDir dir("rapides-mleader-export");
  const auto path = (dir.path / "export.dwg").string();
  REQUIRE(ExportLibreCadFile(state, path.c_str(), log, false));
  Dwg_Data exported{};
  const int error = dwg_read_file(path.c_str(), &exported);
  REQUIRE(error < DWG_ERR_CRITICAL);
  CHECK(error == 0);
  unsigned leaders = 0;
  for (BITCODE_BL i = 0; i < exported.num_objects; ++i) {
    if (exported.object[i].fixedtype != DWG_TYPE_MULTILEADER) continue;
    const auto* leader = exported.object[i].tio.entity->tio.MULTILEADER;
    REQUIRE(leader != nullptr);
    CHECK(leader->num_blocklabels == 0);
    CHECK(leader->num_arrowheads == 0);
    CHECK(leader->scale_factor == Catch::Approx(1.0));
    ++leaders;
  }
  CHECK(leaders == 3);
  dwg_free(&exported);
}

TEST_CASE("Write multileader audit fixtures for accoreconsole", "[.][mleader-audit]") {
  const char* root = std::getenv("GOSURVEY_ORACLE_DIR");
  REQUIRE(root != nullptr);
  const std::filesystem::path out(root);
  std::filesystem::create_directories(out);
  const auto nativeControl = SamplePath("autocad-r2018-mleader.dwg");
  std::filesystem::copy_file(nativeControl, out / "control-mleader-native.dwg",
                            std::filesystem::copy_options::overwrite_existing);
  AppCommandState leadersOnly;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(leadersOnly, SamplePath("rapides-substation-civil3d.dwg").c_str(), log, false));
  REQUIRE(leadersOnly.drawing.cadMultileaders.size() == 3);
  leadersOnly.dwgExportVersion = DwgSaveVersion::R2018;
  const auto leadersOut = (out / "rapides-three-mleaders.dwg").string();
  REQUIRE(ExportLibreCadFile(leadersOnly, leadersOut.c_str(), log, false));
  AppCommandState mapped;
  log.clear();
  REQUIRE(ImportLibreCadFile(mapped, SamplePath("rapides-substation-civil3d.dwg").c_str(), log, false));
  mapped.dwgExportVersion = DwgSaveVersion::R2018;
  const auto mappedOut = (out / "rapides-full-mapped.dwg").string();
  REQUIRE(ExportLibreCadFile(mapped, mappedOut.c_str(), log, false));
}

TEST_CASE("Write full Rapides mapped export for accoreconsole AUDIT", "[req479][full-baseline-audit]") {
  const char* root = std::getenv("GOSURVEY_ORACLE_DIR");
  const std::filesystem::path out = root ? std::filesystem::path(root) :
      std::filesystem::path(GOSURVEY_SAMPLES_DIR).parent_path() / "build" / "artifacts" / "full-baseline-audit";
  std::filesystem::create_directories(out);
  AppCommandState mapped;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(mapped, SamplePath("rapides-substation-civil3d.dwg").c_str(), log, false));
  mapped.dwgExportVersion = DwgSaveVersion::R2018;
  const auto mappedOut = (out / "rapides-full-mapped.dwg").string();
  REQUIRE(ExportLibreCadFile(mapped, mappedOut.c_str(), log, false));
}

TEST_CASE("Native annotative multileader scale records contain their complete context",
          "[dwg][libredwg][multileader][req384][req479]") {
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(SamplePath("autocad-r2018-annotative-mleader.dwg").c_str(), &drawing) == 0);
  unsigned count = 0;
  for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
    if (drawing.object[i].fixedtype != DWG_TYPE_MLEADEROBJECTCONTEXTDATA) continue;
    const auto* record = drawing.object[i].tio.object->tio.MLEADEROBJECTCONTEXTDATA;
    CHECK(record->class_version == 4);
    CHECK(record->is_default == 1);
    REQUIRE(record->ctx.num_leaders == 1);
    CHECK(record->ctx.text_height == Catch::Approx(1));
    CHECK(record->ctx.has_content_txt == 1);
    CHECK(libredwgcad_detail::DecodeDwgString(record->ctx.content.txt.default_text, true) == "Control");
    CHECK(record->ctx.leaders[0].lastleaderlinepoint.x == 3);
    ++count;
  }
  CHECK(count == 1);
  dwg_free(&drawing);
}

TEST_CASE("LibreDWG retains Civil 3D class names in same-version raw rewrite",
          "[dwg][libredwg][civil3d][raw-roundtrip]") {
  const std::string source = SamplePath("rapides-substation-civil3d.dwg");
  ScratchDir dir("civil3d-raw-roundtrip");
  const auto output = (dir.path / "roundtrip.dwg").string();
  Dwg_Data sourceDwg{};
  REQUIRE(dwg_read_file(source.c_str(), &sourceDwg) < DWG_ERR_CRITICAL);
  REQUIRE(sourceDwg.num_classes == 721);
  REQUIRE(dwg_write_file(output.c_str(), &sourceDwg) == 0);
  dwg_free(&sourceDwg);

  Dwg_Data result{};
  REQUIRE(dwg_read_file(output.c_str(), &result) < DWG_ERR_CRITICAL);
  size_t cogo = 0, surfaces = 0, parcels = 0;
  REQUIRE(result.num_classes == 721);
  bool hasCogoClass = false, hasSurfaceClass = false, hasParcelClass = false;
  for (BITCODE_BL i = 0; i < result.num_classes; ++i)
    {
      const char* name = result.dwg_class[i].dxfname;
      hasCogoClass |= name && std::string_view(name) == "AECC_COGO_POINT";
      hasSurfaceClass |= name && std::string_view(name) == "AECC_TIN_SURFACE";
      hasParcelClass |= name && std::string_view(name) == "AECC_PARCEL";
    }
  CHECK(hasCogoClass);
  CHECK(hasSurfaceClass);
  CHECK(hasParcelClass);
  for (BITCODE_BL i = 0; i < result.num_objects; ++i) {
    const Dwg_Object& object = result.object[i];
    if (object.type < 500 || object.type - 500 >= result.num_classes)
      continue;
    const char* name = result.dwg_class[object.type - 500].dxfname;
    if (name == nullptr) continue;
    if (std::string_view(name) == "AECC_COGO_POINT") ++cogo;
    if (std::string_view(name) == "AECC_TIN_SURFACE") ++surfaces;
    if (std::string_view(name) == "AECC_PARCEL") ++parcels;
  }
  CHECK(cogo == 353);
  CHECK(surfaces == 1);
  CHECK(parcels == 7464);

  // Class counts alone can hide payload loss. Compare every AECC record by stable DWG handle,
  // including its uninterpreted custom bits and, for entities, proxy graphics. This exercises the
  // in-process pass-through layer independently of the GoSurvey domain importer/exporter.
  struct RawRecord {
    std::string className;
    std::uint32_t bitCount = 0;
    std::string bits;
    std::string preview;
    bool operator==(const RawRecord& other) const {
      return className == other.className && bitCount == other.bitCount && bits == other.bits &&
             preview == other.preview;
    }
  };
  auto collectCivilRecords = [](const Dwg_Data& drawing) {
    std::map<std::uint64_t, RawRecord> records;
    for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
      const Dwg_Object& object = drawing.object[i];
      if (object.type < 500 || object.type - 500 >= drawing.num_classes)
        continue;
      const char* className = drawing.dwg_class[object.type - 500].dxfname;
      if (className == nullptr || std::string_view(className).rfind("AECC_", 0) != 0)
        continue;
      RawRecord record;
      record.className = className;
      record.bitCount = object.num_unknown_bits;
      const size_t bitBytes = (static_cast<size_t>(object.num_unknown_bits) + 7) / 8;
      if (object.unknown_bits != nullptr && bitBytes != 0)
        record.bits.assign(reinterpret_cast<const char*>(object.unknown_bits), bitBytes);
      if (object.supertype == DWG_SUPERTYPE_ENTITY && object.tio.entity != nullptr &&
          object.tio.entity->preview != nullptr && object.tio.entity->preview_size > 0) {
        record.preview.assign(reinterpret_cast<const char*>(object.tio.entity->preview),
                              static_cast<size_t>(object.tio.entity->preview_size));
      }
      records.emplace(object.handle.value, std::move(record));
    }
    return records;
  };
  Dwg_Data original{};
  REQUIRE(dwg_read_file(source.c_str(), &original) < DWG_ERR_CRITICAL);
  const auto originalCivilRecords = collectCivilRecords(original);
  dwg_free(&original);
  const auto rewrittenCivilRecords = collectCivilRecords(result);
  REQUIRE(originalCivilRecords.size() >= 8000);
  CHECK(rewrittenCivilRecords == originalCivilRecords);
  dwg_free(&result);
}

TEST_CASE("GoSurvey exports mapped Civil 3D data as editable ordinary DWG entities",
          "[dwg][libredwg][civil3d][req479]") {
  const std::string source = SamplePath("rapides-substation-civil3d.dwg");
  ScratchDir dir("civil3d-app-preservation");
  const auto outputPath = (dir.path / "mapped.dwg").string();
  auto readBytes = [](const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  };

  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(state, source.c_str(), log));
  REQUIRE_FALSE(state.drawing.surveyPoints.empty());
  state.drawing.surveyPoints.front().rawDescription = "EDITED";
  state.drawing.surveyPoints.front().description = "EDITED";
  REQUIRE(ExportDwgFile(state, outputPath.c_str(), log));

  const std::string outputBytes = readBytes(outputPath);
  std::string trailer;
  REQUIRE(TryGoSurveyDwgPayloadFromBytes(outputBytes, trailer));
  CHECK(trailer.find("EDITED") != std::string::npos);
  Dwg_Data output{};
  REQUIRE(dwg_read_file(outputPath.c_str(), &output) < DWG_ERR_CRITICAL);
  CHECK(output.num_objects > 0);
  dwg_free(&output);
}

// GitHub issue #391 / REQ-312 — the DWG ARC writer never set `extrusion`, so a tilted arc
// (`CadArc::nx/ny/nz` not world +Z) exported flat and silently. It must now write the normal as the
// ARC's extrusion and the centre in the OCS frame that normal implies, matching how DxfIo.cpp's
// `ocsPointOf` writes DXF groups 210/220/230. A flat arc must be byte-for-byte unchanged.
TEST_CASE("DWG export writes a tilted ARC's extrusion and OCS centre (issue #391)",
          "[dwg][libredwg][req312][issue391]") {
  ScratchDir dir("tiltedarc");
  const auto p = (dir.path / "arc.dwg").string();

  AppCommandState st;
  // A flat arc — extrusion +Z, centre unchanged.
  CadArc flat{};
  flat.cx = 5.f; flat.cy = 5.f; flat.z = 0.f; flat.r = 3.f;
  flat.startRad = 0.f; flat.sweepRad = 1.2f;
  flat.nx = 0.f; flat.ny = 0.f; flat.nz = 1.f;
  // A tilted arc — normal pointing world +Y.
  CadArc tilt{};
  tilt.cx = 10.f; tilt.cy = 0.f; tilt.z = 4.f; tilt.r = 2.f;
  tilt.startRad = 0.f; tilt.sweepRad = 1.5f;
  tilt.nx = 0.f; tilt.ny = 1.f; tilt.nz = 0.f;
  st.drawing.userArcs = {flat, tilt};
  st.drawing.userArcAttrs = {EntityAttributes{}, EntityAttributes{}};

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  // The OCS centre a reader reconstructs for the tilted arc — same frame the writer used.
  ucs::Ucs frame;
  REQUIRE(ucs::FromNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, &frame));
  const ray3d::Vec3 tiltOcs = ucs::WorldToUcs(frame, {10.0, 0.0, 4.0});

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);

  const Dwg_Entity_ARC* flatArc = nullptr;
  const Dwg_Entity_ARC* tiltArc = nullptr;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype != DWG_TYPE_ARC || o->tio.entity == nullptr || o->tio.entity->tio.ARC == nullptr)
      continue;
    const Dwg_Entity_ARC* e = o->tio.entity->tio.ARC;
    if (e->radius == Catch::Approx(3.0).margin(1e-6))
      flatArc = e;
    else if (e->radius == Catch::Approx(2.0).margin(1e-6))
      tiltArc = e;
  }
  REQUIRE(flatArc != nullptr);
  REQUIRE(tiltArc != nullptr);

  // Flat arc: extrusion is the default +Z and the centre is the world centre, unchanged.
  CHECK(flatArc->extrusion.x == Catch::Approx(0.0).margin(1e-9));
  CHECK(flatArc->extrusion.y == Catch::Approx(0.0).margin(1e-9));
  CHECK(flatArc->extrusion.z == Catch::Approx(1.0).margin(1e-9));
  CHECK(flatArc->center.x == Catch::Approx(5.0).margin(1e-6));
  CHECK(flatArc->center.y == Catch::Approx(5.0).margin(1e-6));
  CHECK(flatArc->center.z == Catch::Approx(0.0).margin(1e-6));

  // Tilted arc: extrusion carries the normal, centre is the OCS point.
  CHECK(tiltArc->extrusion.x == Catch::Approx(0.0).margin(1e-9));
  CHECK(tiltArc->extrusion.y == Catch::Approx(1.0).margin(1e-9));
  CHECK(tiltArc->extrusion.z == Catch::Approx(0.0).margin(1e-9));
  CHECK(tiltArc->center.x == Catch::Approx(tiltOcs.x).margin(1e-6));
  CHECK(tiltArc->center.y == Catch::Approx(tiltOcs.y).margin(1e-6));
  CHECK(tiltArc->center.z == Catch::Approx(tiltOcs.z).margin(1e-6));
  // The OCS centre is genuinely different from the world centre (not a no-op path).
  CHECK(std::fabs(tiltArc->center.z - 4.0) > 0.5);

  dwg_free(&dwg);
}

// GitHub issue #435 / REQ-312 — the DWG importer never read an ARC's or CIRCLE's
// extrusion, so a tilted curve landed flat and misplaced with no message. Import must
// convert the OCS centre via ucs::FromNormal + UcsToWorld and store the normal.
TEST_CASE("DWG import reads a tilted ARC's extrusion and OCS centre (issue #435)",
          "[dwg][libredwg][req312][issue435]") {
  ScratchDir dir("tiltedarc-import");
  const auto p = (dir.path / "arc-import.dwg").string();

  // Build a DWG directly via LibreDWG with a tilted ARC: normal (0,1,0), centre in OCS.
  ucs::Ucs frame;
  REQUIRE(ucs::FromNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, &frame));
  const ray3d::Vec3 worldC{10.0, 0.0, 4.0};
  const ray3d::Vec3 ocs = ucs::WorldToUcs(frame, worldC);

  {
    Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
    REQUIRE(dwg != nullptr);
    Dwg_Object_BLOCK_HEADER* hdr = nullptr;
    {
      Dwg_Object* m = dwg_model_space_object(dwg);
      REQUIRE(m != nullptr);
      hdr = m->tio.object->tio.BLOCK_HEADER;
      REQUIRE(hdr != nullptr);
    }
    dwg_point_3d c{ocs.x, ocs.y, ocs.z};
    Dwg_Entity_ARC* e = dwg_add_ARC(hdr, &c, 2.0, 0.0, 1.5);
    REQUIRE(e != nullptr);
    e->extrusion.x = 0.0;
    e->extrusion.y = 1.0;
    e->extrusion.z = 0.0;
    REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
    dwg_free(dwg);
    std::free(dwg);
  }

  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userArcs.size() == 1);
  const CadArc& a = in.drawing.userArcs[0];
  // Centre recovered to world, normal stored, angles untouched.
  CHECK(a.cx + in.drawing.worldDocumentOriginX == Catch::Approx(10.0).margin(1e-4));
  CHECK(a.cy + in.drawing.worldDocumentOriginY == Catch::Approx(0.0).margin(1e-4));
  CHECK(a.z == Catch::Approx(4.0).margin(1e-4));
  CHECK(a.nx == Catch::Approx(0.f).margin(1e-6));
  CHECK(a.ny == Catch::Approx(1.f).margin(1e-6));
  CHECK(a.nz == Catch::Approx(0.f).margin(1e-6));
  CHECK(a.startRad == Catch::Approx(0.f).margin(1e-6));
  CHECK(a.sweepRad == Catch::Approx(1.5f).margin(1e-6));
  // Log must not contain a degenerate refusal.
  for (const auto& l : log)
    CHECK(l.find("zero-length") == std::string::npos);
}

TEST_CASE("DWG import reads a tilted CIRCLE's extrusion and OCS centre (issue #435)",
          "[dwg][libredwg][req312][issue435]") {
  ScratchDir dir("tiltedcircle-import");
  const auto p = (dir.path / "circle-import.dwg").string();

  ucs::Ucs frame;
  REQUIRE(ucs::FromNormal({0.0, 0.0, 0.0}, {0.6, 0.0, 0.8}, &frame));
  const ray3d::Vec3 worldC{7.0, -3.0, 12.0};
  const ray3d::Vec3 ocs = ucs::WorldToUcs(frame, worldC);

  {
    Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
    REQUIRE(dwg != nullptr);
    Dwg_Object* m = dwg_model_space_object(dwg);
    REQUIRE(m != nullptr);
    auto* hdr = m->tio.object->tio.BLOCK_HEADER;
    REQUIRE(hdr != nullptr);
    dwg_point_3d c{ocs.x, ocs.y, ocs.z};
    Dwg_Entity_CIRCLE* e = dwg_add_CIRCLE(hdr, &c, 5.0);
    REQUIRE(e != nullptr);
    e->extrusion.x = 0.6;
    e->extrusion.y = 0.0;
    e->extrusion.z = 0.8;
    REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
    dwg_free(dwg);
    std::free(dwg);
  }

  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userCirclesCxCyZR.size() == 4);
  CHECK(in.drawing.userCirclesCxCyZR[0] + in.drawing.worldDocumentOriginX == Catch::Approx(7.0).margin(1e-4));
  CHECK(in.drawing.userCirclesCxCyZR[1] + in.drawing.worldDocumentOriginY == Catch::Approx(-3.0).margin(1e-4));
  CHECK(in.drawing.userCirclesCxCyZR[2] == Catch::Approx(12.0).margin(1e-4));
  float nx = 0, ny = 0, nz = 0;
  CircleNormalAt(in.drawing.userCircleNormals, 0, &nx, &ny, &nz);
  CHECK(nx == Catch::Approx(0.6f).margin(1e-6));
  CHECK(ny == Catch::Approx(0.0f).margin(1e-6));
  CHECK(nz == Catch::Approx(0.8f).margin(1e-6));
}

TEST_CASE("DWG import refuses a zero-length extrusion (issue #435, REQ-201)",
          "[dwg][libredwg][req312][issue435][req201]") {
  ScratchDir dir("degenerate");
  const auto p = (dir.path / "deg.dwg").string();
  {
    Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
    REQUIRE(dwg != nullptr);
    Dwg_Object* m = dwg_model_space_object(dwg);
    REQUIRE(m != nullptr);
    auto* hdr = m->tio.object->tio.BLOCK_HEADER;
    REQUIRE(hdr != nullptr);
    dwg_point_3d c{1.0, 2.0, 3.0};
    // LibreDWG's own bit_write_BE/bit_read_BE (third_party/libredwg/src/bits.c) normalizes any
    // extrusion with x==0 && y==0 to a unit +-Z vector on both write and read, so a literal
    // (0,0,0) never survives a round trip through dwg_write_file/dwg_read_file. A vector whose
    // x component underflows to 0 only on squaring (1e-300) skips that normalization (x != 0.0
    // bit-for-bit) yet is still degenerate once ucs::FromNormal normalizes it, so it still
    // exercises the reader's zero-length guard.
    Dwg_Entity_ARC* e = dwg_add_ARC(hdr, &c, 2.0, 0.0, 1.0);
    REQUIRE(e != nullptr);
    e->extrusion.x = 1e-300;
    e->extrusion.y = 0.0;
    e->extrusion.z = 0.0;
    Dwg_Entity_CIRCLE* ce = dwg_add_CIRCLE(hdr, &c, 1.0);
    REQUIRE(ce != nullptr);
    ce->extrusion.x = 1e-300;
    ce->extrusion.y = 0.0;
    ce->extrusion.z = 0.0;
    REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
    dwg_free(dwg);
    std::free(dwg);
  }
  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(in.drawing.userArcs.empty());
  CHECK(in.drawing.userCirclesCxCyZR.empty());
  bool found = false;
  for (const auto& l : log)
    if (l.find("zero-length") != std::string::npos)
      found = true;
  CHECK(found);
}

TEST_CASE("DWG round-trips a tilted ARC via GoSurvey export/import (issue #435)",
          "[dwg][libredwg][req312][issue435]") {
  ScratchDir dir("roundtrip-arc");
  const auto p = (dir.path / "rt.dwg").string();
  AppCommandState st;
  CadArc a{};
  a.cx = 100.f;
  a.cy = -50.f;
  a.z = 25.f;
  a.r = 10.f;
  a.startRad = 0.3f;
  a.sweepRad = 2.1f;
  a.nx = 0.f;
  a.ny = 1.f;
  a.nz = 0.f;
  st.drawing.userArcs.push_back(a);
  st.drawing.userArcAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userArcs.size() == 1);
  const CadArc& b = in.drawing.userArcs[0];
  CHECK(b.cx + in.drawing.worldDocumentOriginX == Catch::Approx(a.cx + st.drawing.worldDocumentOriginX).margin(0.01));
  CHECK(b.cy + in.drawing.worldDocumentOriginY == Catch::Approx(a.cy + st.drawing.worldDocumentOriginY).margin(0.01));
  CHECK(b.z == Catch::Approx(a.z).margin(0.01));
  CHECK(b.nx == Catch::Approx(a.nx).margin(1e-6));
  CHECK(b.ny == Catch::Approx(a.ny).margin(1e-6));
  CHECK(b.nz == Catch::Approx(a.nz).margin(1e-6));
  CHECK(b.startRad == Catch::Approx(a.startRad).margin(1e-4));
  CHECK(b.sweepRad == Catch::Approx(a.sweepRad).margin(1e-4));
}

TEST_CASE("DWG round-trips a tilted CIRCLE via GoSurvey export/import (issue #435)",
          "[dwg][libredwg][req312][issue435]") {
  ScratchDir dir("roundtrip-circle");
  const auto p = (dir.path / "rt-circle.dwg").string();
  AppCommandState st;
  st.drawing.userCirclesCxCyZR = {20.f, 30.f, 15.f, 8.f};
  st.drawing.userCircleAttrs = {EntityAttributes{}};
  st.drawing.userCircleNormals.clear();
  PushCircleNormal(st.drawing.userCircleNormals, 0.6f, 0.f, 0.8f);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userCirclesCxCyZR.size() == 4);
  CHECK(in.drawing.userCirclesCxCyZR[0] + in.drawing.worldDocumentOriginX == Catch::Approx(20.f).margin(0.01));
  CHECK(in.drawing.userCirclesCxCyZR[1] + in.drawing.worldDocumentOriginY == Catch::Approx(30.f).margin(0.01));
  CHECK(in.drawing.userCirclesCxCyZR[2] == Catch::Approx(15.f).margin(0.01));
  float nx = 0, ny = 0, nz = 0;
  CircleNormalAt(in.drawing.userCircleNormals, 0, &nx, &ny, &nz);
  CHECK(nx == Catch::Approx(0.6f).margin(1e-5));
  CHECK(ny == Catch::Approx(0.0f).margin(1e-5));
  CHECK(nz == Catch::Approx(0.8f).margin(1e-5));
}

TEST_CASE("Foreign DWG without payload still imports a LINE (REQ-175)", "[dwg][libredwg][req175]") {
  ScratchDir dir("foreign");
  const auto p = (dir.path / "cad-only.dwg").string();
  AppCommandState st;
  OneLine(st);
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.surveyPoints.empty());
  REQUIRE(in.drawing.userLinesFlat.size() == 6);
  REQUIRE(in.drawing.userLinesFlat[3] == Catch::Approx(10.f).margin(0.05f));
}

// REQ-357: DWG export writes the drawing unit into INSUNITS always, and LUNITS / AUNITS from the
// Drawing Settings when "Set drawing variables to match" is on; import adopts Millimeters (4).
TEST_CASE("DWG export writes INSUNITS, LUNITS and AUNITS from the Drawing Settings (REQ-357)",
          "[dwg][libredwg][req357]") {
  ScratchDir dir("req357");
  const auto p = (dir.path / "units.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.drawingInsUnits = 4;
  st.drawing.drawingSettings.angularUnits = DrawingSettings::AngularUnits::Grads;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  {
    Dwg_Data dwg;
    std::memset(&dwg, 0, sizeof(dwg));
    REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
    CHECK(dwg.header_vars.INSUNITS == 4);
    CHECK(dwg.header_vars.LUNITS == 2);
    CHECK(dwg.header_vars.AUNITS == 2);
    dwg_free(&dwg);
  }
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  CHECK(in.drawing.drawingInsUnits == 4);
}

// REQ-358: the drawing's zone (CS-MAP code) survives DWG save → close → reopen, through the
// ADR-044 trailer — including a code the installed dictionary does not know.
TEST_CASE("The coordinate-system zone survives a DWG round trip (REQ-358)", "[dwg][libredwg][req358]") {
  ScratchDir dir("req358");
  for (const char* code : {"HARN/TX.TX-CF", "SOME.FUTURE-ZONE"}) {
    const auto p = (dir.path / "zone.dwg").string();
    AppCommandState st;
    OneLine(st);
    st.drawing.drawingSettings.zoneCode = code;
    std::vector<std::string> log;
    REQUIRE(ExportDwgFile(st, p.c_str(), log));
    AppCommandState in;
    REQUIRE(ImportDwgFile(in, p.c_str(), log));
    CHECK(in.drawing.drawingSettings.zoneCode == code);
    CHECK(in.drawing.userLinesFlat.size() == 6);
  }
}

// REQ-360: every Transformation setting survives DWG save → close → reopen (ADR-044 trailer).
TEST_CASE("The Transformation settings survive a DWG round trip (REQ-360)", "[dwg][libredwg][req360]") {
  ScratchDir dir("req360");
  const auto p = (dir.path / "transform.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.drawingSettings.zoneCode = "HARN/TX.TX-CF";
  DrawingSettings::Transform& t = st.drawing.drawingSettings.transform;
  t.apply = true;
  t.applySeaLevel = true;
  t.elevation = 594.0;
  t.spheroidRadiusM = 6372000.0;
  t.computation = DrawingSettings::Transform::Computation::UserDefined;
  t.userScaleFactor = 0.99995905;
  t.refLocalX = 3115243.14;
  t.refLocalY = 10077391.26;
  t.refGridE = 3115243.14;
  t.refGridN = 10077391.26;
  t.refPointNumber = 7;
  t.rotation = DrawingSettings::Transform::Rotation::RotationPoint;
  t.rotLocalX = 3116243.14;
  t.rotLocalY = 10077391.26;
  t.rotGridE = 3116243.0;
  t.rotGridN = 10077408.71;
  t.rotPointNumber = 8;
  t.toNorthDeg = 1.336;
  t.localAzimuthDeg = 91.0;
  t.gridAzimuthDeg = 90.0;
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(in.drawing.drawingSettings.transform == t);
  CHECK(in.drawing.userLinesFlat.size() == 6);
}

// REQ-361: the Object Layers table survives DWG save → close → reopen (ADR-044 trailer).
TEST_CASE("The Object Layers table survives a DWG round trip (REQ-361)", "[dwg][libredwg][req361]") {
  ScratchDir dir("req361");
  const auto p = (dir.path / "objectlayers.dwg").string();
  AppCommandState st;
  OneLine(st);
  ObjectLayerRow& surf = st.drawing.drawingSettings.objectLayers[static_cast<size_t>(ObjectLayerKind::Surface)];
  surf.layer = "C-TOPO-SURF";
  surf.modifier = ObjectLayerRow::Modifier::Suffix;
  surf.value = "-*";
  surf.locked = true;
  st.drawing.drawingSettings.objectLayers[static_cast<size_t>(ObjectLayerKind::Table)].layer = "G-ANNO-TABL";
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(in.drawing.drawingSettings.objectLayers == st.drawing.drawingSettings.objectLayers);
}

TEST_CASE("The online map choice survives a DWG round trip (REQ-363)", "[dwg][libredwg][req363]") {
  ScratchDir dir("req363");
  const auto p = (dir.path / "onlinemap.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.drawingSettings.zoneCode = "HARN/TX.TX-CF";
  st.drawing.drawingSettings.onlineMap = DrawingSettings::OnlineMap::UsgsImageryTopo;
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(in.drawing.drawingSettings.onlineMap == DrawingSettings::OnlineMap::UsgsImageryTopo);
}

TEST_CASE("A captured map area survives a DWG round trip, bytes intact (REQ-364)", "[dwg][libredwg][req364]") {
  ScratchDir dir("req364");
  const auto p = (dir.path / "captured.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.drawingSettings.zoneCode = "HARN/TX.TX-CF";
  DrawingSettings::CapturedArea a;
  a.map = DrawingSettings::OnlineMap::UsgsImagery;
  a.level = 16;
  std::string bytes;
  for (int i = 0; i < 1000; ++i)
    bytes.push_back(static_cast<char>(i * 37));  // every byte value, including NUL
  a.tiles.push_back({14977, 26984, std::make_shared<const std::string>(bytes)});
  a.tiles.push_back({14978, 26984, std::make_shared<const std::string>(bytes.substr(1))});
  st.drawing.drawingSettings.capturedAreas.push_back(a);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(in.drawing.drawingSettings.capturedAreas == st.drawing.drawingSettings.capturedAreas);
}

// REQ-359 item 3 / D-2026-09-29-e: a Position Marker reopens ONCE from a GoSurvey DWG (the trailer),
// while the DWG / DXF body carries a CIRCLE, two LINEs and an MTEXT for other programs.
TEST_CASE("A Position Marker survives DWG save and is written as circle, lines and MTEXT (REQ-359)",
          "[dwg][libredwg][req359]") {
  ScratchDir dir("req359");
  const auto p = (dir.path / "marker.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.drawingSettings.zoneCode = "HARN/TX.TX-CF";
  st.drawing.worldDocumentOriginX = 3115000.0;
  st.drawing.worldDocumentOriginY = 10077000.0;
  CadPositionMarker m;
  m.x = 243.14;
  m.y = 391.26;
  m.latitudeDeg = 30.28625;
  m.longitudeDeg = -97.7394;
  m.label.kind = CadAnnotation::Kind::Mtext;
  m.label.text = "UT Tower\nAG9976";
  m.label.boxMinX = 250.f;
  m.label.boxMaxX = 300.f;
  m.label.boxMinY = 395.f;
  m.label.boxMaxY = 400.f;
  st.drawing.cadPositionMarkers.push_back(m);
  st.drawing.cadPositionMarkerAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadPositionMarkers.size() == 1);  // once: not also rebuilt from the loose pieces
  CHECK(in.drawing.cadPositionMarkers[0].x == m.x);
  CHECK(in.drawing.cadPositionMarkers[0].label.text == m.label.text);
  CHECK(in.drawing.userLinesFlat.size() == 6);          // the one real line, no cross arms
  CHECK(in.drawing.userCirclesCxCyZR.empty());
  CHECK(in.drawing.cadAnnotations.empty());

  // The CAD body alone (what another program reads): circle + 2 lines + MTEXT at WORLD coordinates.
  AppCommandState body;
  REQUIRE(ImportLibreCadFile(body, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(body.drawing.userCirclesCxCyZR.size() == 4);
  CHECK(body.drawing.userCirclesCxCyZR[0] + body.drawing.worldDocumentOriginX == Catch::Approx(3115243.14).margin(0.01));
  CHECK(body.drawing.userCirclesCxCyZR[1] + body.drawing.worldDocumentOriginY == Catch::Approx(10077391.26).margin(0.01));
  CHECK(body.drawing.userLinesFlat.size() == 3 * 6);
  bool labelFound = false;
  for (const CadAnnotation& a : body.drawing.cadAnnotations)
    labelFound = labelFound || a.text.find("AG9976") != std::string::npos;
  CHECK(labelFound);

  // DXF export writes the same pieces.
  const auto dxf = (dir.path / "marker.dxf").string();
  REQUIRE(ExportDxfFile(st, dxf.c_str(), log));
  std::ifstream f(dxf);
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  CHECK(text.find("AcDbCircle") != std::string::npos);
  CHECK(text.find("UT Tower\\PAG9976") != std::string::npos);
  CHECK(text.find("3115243.14") != std::string::npos);
}

// Issue #590: AutoCAD refused every GoSurvey DWG (eDwgCRCDoesNotMatch) because LibreDWG left
// `nolinks` = 1 on the last entity of model space — "my next entity is handle + 1", which does not
// exist. Every entity must carry explicit links: first prev null, last next null.
namespace {
struct EntityLink {
  BITCODE_HV handle = 0;
  BITCODE_HV prev = 0;
  BITCODE_HV next = 0;
  int nolinks = -1;
};

std::vector<EntityLink> ModelSpaceLinks(const std::string& path) {
  std::vector<EntityLink> links;
  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  if (dwg_read_file(path.c_str(), &dwg) >= DWG_ERR_CRITICAL) {
    dwg_free(&dwg);
    return links;
  }
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object& obj = dwg.object[i];
    // R2000 stores no owner handle for model-space entities: entmode 2 says "model space".
    // The block's own BLOCK / ENDBLK markers are not in its entity chain.
    if (obj.supertype != DWG_SUPERTYPE_ENTITY || obj.tio.entity->entmode != 2 ||
        obj.fixedtype == DWG_TYPE_BLOCK || obj.fixedtype == DWG_TYPE_ENDBLK)
      continue;
    const Dwg_Object_Entity* ent = obj.tio.entity;
    EntityLink link;
    link.handle = obj.handle.value;
    link.prev = ent->prev_entity != nullptr ? ent->prev_entity->absolute_ref : 0;
    link.next = ent->next_entity != nullptr ? ent->next_entity->absolute_ref : 0;
    link.nolinks = ent->nolinks;
    links.push_back(link);
  }
  dwg_free(&dwg);
  return links;
}

void CheckExplicitChain(const std::vector<EntityLink>& links) {
  for (size_t i = 0; i < links.size(); ++i) {
    INFO("entity " << i << " handle " << links[i].handle);
    CHECK(links[i].nolinks == 0);
    CHECK(links[i].prev == (i > 0 ? links[i - 1].handle : 0));
    CHECK(links[i].next == (i + 1 < links.size() ? links[i + 1].handle : 0));
  }
}
}  // namespace

TEST_CASE("The minimal LibreDWG R2000 file links its only entity explicitly (issue #590)",
          "[dwg][libredwg][issue590]") {
  ScratchDir dir("links-minimal");
  const auto p = (dir.path / "line.dwg").string();
  REQUIRE(LibreDwgWriteMinimalR2000(p.c_str()));

  const std::vector<EntityLink> links = ModelSpaceLinks(p);
  REQUIRE(links.size() == 1);
  CheckExplicitChain(links);
}

TEST_CASE("DWG export links every model-space entity explicitly (issue #590)", "[dwg][libredwg][issue590]") {
  ScratchDir dir("links-export");
  const auto p = (dir.path / "mixed.dwg").string();

  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2000;
  st.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f, 10.f, 0.f, 0.f, 10.f, 10.f, 0.f};
  st.drawing.userLineAttrs = {EntityAttributes{}, EntityAttributes{}};
  st.drawing.userCirclesCxCyZR = {5.f, 5.f, 0.f, 2.f};
  st.drawing.userCircleAttrs = {EntityAttributes{}};
  CadArc arc{};
  arc.cx = 20.f; arc.cy = 0.f; arc.r = 3.f;
  arc.startRad = 0.f; arc.sweepRad = 1.5f;
  arc.nz = 1.f;
  st.drawing.userArcs = {arc};
  st.drawing.userArcAttrs = {EntityAttributes{}};
  st.drawing.userPolylineVerts = {0.f, 20.f, 0.f, 10.f, 20.f, 0.f, 10.f, 30.f, 0.f};
  st.drawing.userPolylineOffsets = {0, 3};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs = {EntityAttributes{}};

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  const std::vector<EntityLink> links = ModelSpaceLinks(p);
  REQUIRE(links.size() == 5);
  CheckExplicitChain(links);

  // The explicit links still read back as the same drawing.
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(in.drawing.userLinesFlat.size() == 12);
  CHECK(in.drawing.userCirclesCxCyZR.size() == 4);
  CHECK(in.drawing.userArcs.size() == 1);
  CHECK(in.drawing.userPolylineOffsets.size() == 2);
}

// REQ-325 / ADR-053 increment 4 (GitHub issue #437) — DWG export splits a
// tilted curved polyline segment onto its own ARC, the DWG mirror of
// DxfIo.cpp's split. A flat-only polyline stays one LWPOLYLINE unchanged.
TEST_CASE("DWG export splits a tilted curved polyline segment onto its own ARC (issue #437)",
          "[dwg][libredwg][req325][issue437]") {
  ScratchDir dir("dwg-tilted-poly-split");
  const auto p = (dir.path / "tilted-poly.dwg").string();

  auto makeTiltedPolyline = []() -> AppCommandState {
    AppCommandState st;
    st.drawing.worldDocumentOriginX = 0.0;
    st.drawing.worldDocumentOriginY = 0.0;
    // 3-vertex open polyline: v0(0,0,0) -> v1(10,0,0) -> v2(10,0,10)
    // Segment v1->v2 is tilted (plane y=0, normal (0,1,0)) and curved.
    st.drawing.userPolylineOffsets = {0, 3};
    st.drawing.userPolylineVerts = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f, 10.f, 0.f, 10.f};
    st.drawing.userPolylineVertsBulge = {0.f, 0.4f, 0.f};
    st.drawing.userPolylineVertsNormal = {0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
    st.drawing.userPolylineClosed = {0};
    st.drawing.userPolylineAttrs = {EntityAttributes{}};
    return st;
  };
  AppCommandState st = makeTiltedPolyline();
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int nLw = 0, nArc = 0;
  const Dwg_Entity_LWPOLYLINE* lw = nullptr;
  const Dwg_Entity_ARC* arc = nullptr;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype == DWG_TYPE_LWPOLYLINE && o->tio.entity && o->tio.entity->tio.LWPOLYLINE)
      { ++nLw; lw = o->tio.entity->tio.LWPOLYLINE; }
    if (o->fixedtype == DWG_TYPE_ARC && o->tio.entity && o->tio.entity->tio.ARC)
      { ++nArc; arc = o->tio.entity->tio.ARC; }
  }
  CHECK(nLw == 1);
  CHECK(nArc == 1);
  if (lw) {
    CHECK(lw->num_points == 2);
    // The flat run must not carry the tilted bulge.
    if (lw->bulges == nullptr)
      CHECK(lw->num_bulges == 0);
    else {
      bool anyTiltedBulge = false;
      for (BITCODE_BL i = 0; i < lw->num_bulges; ++i)
        if (lw->bulges[i] != 0.0) anyTiltedBulge = true;
      CHECK(!anyTiltedBulge);
    }
  }
  if (arc) {
    CHECK(arc->extrusion.x == Catch::Approx(0.0).margin(1e-9));
    CHECK(arc->extrusion.y == Catch::Approx(1.0).margin(1e-9));
    CHECK(arc->extrusion.z == Catch::Approx(0.0).margin(1e-9));
    // The ARC's centre is stored in OCS, so it differs from world (10,0,10) etc.
    // Verify it is not the naive world centre taken as flat.
    CHECK((std::fabs(arc->center.x - 10.0) > 0.5 || std::fabs(arc->center.z - 10.0) > 0.5));
  }
  dwg_free(&dwg);

  // ExportDwgFile also embeds the GoSurvey document as an ADR-044 trailer, and ImportDwgFile
  // prefers that trailer over the LibreDWG entities when it is present (DwgIo.cpp's
  // TryGoSurveyDwgPayloadFromBytes check) — so GoSurvey reopening its OWN file recovers the
  // original, unsplit polyline exactly, not the flat-run-plus-ARC a foreign reader sees above.
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(in.drawing.userPolylineOffsets.size() == 2);
  if (in.drawing.userPolylineOffsets.size() == 2) {
    const int nv = in.drawing.userPolylineOffsets[1] - in.drawing.userPolylineOffsets[0];
    CHECK(nv == 3);
  }
  CHECK(in.drawing.userArcs.empty());
}

TEST_CASE("DWG export keeps a flat-only polyline as one LWPOLYLINE (issue #437)",
          "[dwg][libredwg][req325][issue437]") {
  ScratchDir dir("dwg-flat-poly");
  const auto p = (dir.path / "flat-poly.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 0.0;
  st.drawing.worldDocumentOriginY = 0.0;
  st.drawing.userPolylineOffsets = {0, 4};
  st.drawing.userPolylineVerts = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f, 10.f, 10.f, 0.f, 0.f, 10.f, 0.f};
  st.drawing.userPolylineVertsBulge = {0.f, 0.5f, 0.f, 0.f};
  st.drawing.userPolylineVertsNormal = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
  st.drawing.userPolylineClosed = {1};
  st.drawing.userPolylineAttrs = {EntityAttributes{}};
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int nLw = 0, nArc = 0;
  const Dwg_Entity_LWPOLYLINE* lw = nullptr;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype == DWG_TYPE_LWPOLYLINE && o->tio.entity && o->tio.entity->tio.LWPOLYLINE)
      { ++nLw; lw = o->tio.entity->tio.LWPOLYLINE; }
    if (o->fixedtype == DWG_TYPE_ARC && o->tio.entity && o->tio.entity->tio.ARC)
      ++nArc;
  }
  CHECK(nLw == 1);
  CHECK(nArc == 0);
  if (lw) {
    CHECK(lw->flag & 512); // closed preserved
    CHECK(lw->num_points == 4);
    CHECK(lw->num_bulges == 4);
  }
  dwg_free(&dwg);
}

// REQ-170 / REQ-201, issue #614: the "Export DWG" warning and save log are built from what the
// drawing actually contains, not a fixed list.
TEST_CASE("DWG export loss summary is empty for a drawing of only lines and circles (issue #614)",
          "[dwg][libredwg][req170][req201][issue614]") {
  AppCommandState st;
  OneLine(st);
  st.drawing.userCirclesCxCyZR = {5.f, 5.f, 0.f, 2.f};
  st.drawing.userCircleAttrs = {EntityAttributes{}};
  const std::vector<DwgExportLoss> losses = ComputeDwgExportLosses(st);
  CHECK(losses.empty());
}

TEST_CASE("DWG export loss summary omits exportable solids and pipe runs (issue #612 / #614)",
          "[dwg][libredwg][issue612][req170][req201][issue614]") {
  AppCommandState st;
  OneLine(st);
  brep::Solid box;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::MakeBox(ucs::Ucs{}, 1.0, 1.0, 1.0, &box, &why));
  st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(box)));
  CadPipeRun run;
  run.nominalSize = "4in";
  run.vertsXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  st.drawing.cadPipeRuns.push_back(std::move(run));
  const std::vector<DwgExportLoss> losses = ComputeDwgExportLosses(st);
  for (const DwgExportLoss& l : losses) {
    CHECK(l.label.find("solid") == std::string::npos);
    CHECK(l.label.find("pipe run") == std::string::npos);
  }
}

TEST_CASE("DWG export loss summary lists exactly 5 skipped pipe runs (issue #614 / #616)",
          "[dwg][libredwg][req170][req201][issue614]") {
  AppCommandState st;
  OneLine(st);
  for (int i = 0; i < 5; ++i)
    st.drawing.cadPipeRuns.push_back(CadPipeRun{});
  CadTable t;
  t.cols = 2;
  t.cells = {"A", "B"};
  st.drawing.cadTables.push_back(t);

  const std::vector<DwgExportLoss> losses = ComputeDwgExportLosses(st);
  REQUIRE(losses.size() == 1);
  CHECK(losses[0].label.find("pipe run") != std::string::npos);
  CHECK(losses[0].count == 5);
  for (const DwgExportLoss& l : losses)
    CHECK(l.label.find("table") == std::string::npos);
}

TEST_CASE("DWG export logs every loss the summary names (issue #614)",
          "[dwg][libredwg][req170][req201][issue614]") {
  ScratchDir dir("dwg-loss-log");
  const auto p = (dir.path / "loss.dwg").string();
  AppCommandState st;
  OneLine(st);
  CadTable t;
  t.cols = 2;
  t.cells = {"A", "B"};
  st.drawing.cadTables.push_back(t);

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  bool found = false;
  for (const auto& l : log)
    if (l.find("table") != std::string::npos) found = true;
  CHECK(found);
}

// REQ-365 / D-2026-09-30-f / issue #605: survey points ARE written — a GOSURVEY_POINT block
// INSERT per point with visible NUMBER/DESCRIPTION attributes, so AutoCAD and Civil 3D show them
// (the user's choice: a Civil 3D/Carlson-style point block with attributes, over a plain POINT +
// XDATA + MTEXT label). Elevation is not a third attribute — see LibreDwgCad.cpp's
// EnsureSurveyPointBlockDef for why — but is not lost: it is the INSERT's own Z coordinate.
TEST_CASE("DWG export writes each survey point as a GOSURVEY_POINT block insert (issue #605)",
          "[dwg][libredwg][req365][issue605]") {
  ScratchDir dir("dwg-survey-points");
  const auto p = (dir.path / "points.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 0.0;
  st.drawing.worldDocumentOriginY = 0.0;

  SurveyPoint sp1;
  sp1.id = 501;
  sp1.easting = 1000.25;
  sp1.northing = 2000.75;
  sp1.elevation = 456.125;
  sp1.description = "IPF";
  sp1.rawDescription = "IPF";
  sp1.labelStyle = SurveyPointLabelStyle::None;
  st.drawing.surveyPoints.push_back(sp1);

  SurveyPoint sp2;
  sp2.id = 502;
  sp2.easting = 1010.0;
  sp2.northing = 2010.0;
  sp2.elevation = 460.0;
  sp2.description = "PK NAIL";
  sp2.rawDescription = "PK NAIL";
  sp2.labelStyle = SurveyPointLabelStyle::None;
  st.drawing.surveyPoints.push_back(sp2);

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  // No loss line for survey points, since they are now written.
  for (const auto& l : log)
    CHECK(l.find("survey point") == std::string::npos);

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);

  int nInsert = 0;
  std::vector<std::pair<double, double>> insertXy;
  std::vector<std::string> attrNumbers, attrDescs;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype != DWG_TYPE_INSERT || o->tio.entity == nullptr || o->tio.entity->tio.INSERT == nullptr)
      continue;
    const Dwg_Entity_INSERT* ins = o->tio.entity->tio.INSERT;
    if (ins->block_header == nullptr)
      continue;
    Dwg_Object* blk = dwg_resolve_handle_silent(&dwg, ins->block_header->absolute_ref);
    if (blk == nullptr || blk->tio.object == nullptr)
      continue;
    const Dwg_Object_BLOCK_HEADER* hdr2 = blk->tio.object->tio.BLOCK_HEADER;
    if (hdr2 == nullptr ||
        libredwgcad_detail::DecodeDwgString(hdr2->name, dwg.header.version >= R_2007) != "GOSURVEY_POINT")
      continue;
    ++nInsert;
    insertXy.emplace_back(ins->ins_pt.x, ins->ins_pt.y);
  }
  // Walk every ATTRIB directly rather than through INSERT::attribs[] (round-trip fidelity of that
  // array is not the point of this test).
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype != DWG_TYPE_ATTRIB || o->tio.entity == nullptr || o->tio.entity->tio.ATTRIB == nullptr)
      continue;
    const Dwg_Entity_ATTRIB* att = o->tio.entity->tio.ATTRIB;
    const std::string tag = libredwgcad_detail::DecodeDwgString(att->tag, dwg.header.version >= R_2007);
    const std::string val = libredwgcad_detail::DecodeDwgString(att->text_value, dwg.header.version >= R_2007);
    if (tag == "NUMBER") attrNumbers.push_back(val);
    if (tag == "DESCRIPTION") attrDescs.push_back(val);
  }
  CHECK(nInsert == 2);
  REQUIRE(insertXy.size() == 2);
  CHECK(insertXy[0].first == Catch::Approx(1000.25).margin(1e-6));
  CHECK(insertXy[0].second == Catch::Approx(2000.75).margin(1e-6));
  REQUIRE(attrNumbers.size() == 2);
  CHECK((attrNumbers[0] == "501" || attrNumbers[1] == "501"));
  REQUIRE(attrDescs.size() == 2);
  CHECK((attrDescs[0] == "IPF" || attrDescs[1] == "IPF"));
  dwg_free(&dwg);
}

// REQ-057 / D-2026-10-01-a, issue #603: a flat polyline at a non-zero elevation round-trips that
// elevation (LWPOLYLINE's own `elevation` field was never set before this fix — always 0).
TEST_CASE("DWG export writes a flat polyline's elevation (issue #603)",
          "[dwg][libredwg][req057][issue603]") {
  ScratchDir dir("dwg-poly-elevation");
  const auto p = (dir.path / "elev.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 0.0;
  st.drawing.worldDocumentOriginY = 0.0;
  st.drawing.userPolylineOffsets = {0, 3};
  st.drawing.userPolylineVerts = {0.f, 0.f, 100.f, 10.f, 0.f, 100.f, 10.f, 10.f, 100.f};
  st.drawing.userPolylineVertsBulge = {0.f, 0.f, 0.f};
  st.drawing.userPolylineVertsNormal = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs = {EntityAttributes{}};
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int nLw = 0;
  double elevation = -1.0;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype == DWG_TYPE_LWPOLYLINE && o->tio.entity && o->tio.entity->tio.LWPOLYLINE) {
      ++nLw;
      elevation = o->tio.entity->tio.LWPOLYLINE->elevation;
    }
  }
  CHECK(nLw == 1);
  CHECK(elevation == Catch::Approx(100.0).margin(1e-6));
  dwg_free(&dwg);
}

// REQ-057 / D-2026-10-01-a, issue #603: a polyline whose vertices have different Z values writes
// as POLYLINE_3D (real per-vertex Z) instead of a flattened LWPOLYLINE.
TEST_CASE("DWG export writes a varying-Z polyline as POLYLINE_3D (issue #603)",
          "[dwg][libredwg][req057][issue603]") {
  ScratchDir dir("dwg-poly-3d");
  const auto p = (dir.path / "p3d.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 0.0;
  st.drawing.worldDocumentOriginY = 0.0;
  st.drawing.userPolylineOffsets = {0, 4};
  st.drawing.userPolylineVerts = {0.f, 0.f, 0.f, 10.f, 0.f, 5.f, 10.f, 10.f, 10.f, 0.f, 10.f, 2.f};
  st.drawing.userPolylineVertsBulge = {0.f, 0.f, 0.f, 0.f};
  st.drawing.userPolylineVertsNormal = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs = {EntityAttributes{}};
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  // No "flattened" loss line for this drawing (no bulge, so nothing degrades).
  for (const auto& l : log)
    CHECK(l.find("flattened") == std::string::npos);

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int nLw = 0, nPoly3d = 0;
  std::vector<double> vertZ;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype == DWG_TYPE_LWPOLYLINE)
      ++nLw;
    if (o->fixedtype == DWG_TYPE_POLYLINE_3D)
      ++nPoly3d;
    if (o->fixedtype == DWG_TYPE_VERTEX_3D && o->tio.entity && o->tio.entity->tio.VERTEX_3D)
      vertZ.push_back(o->tio.entity->tio.VERTEX_3D->point.z);
  }
  CHECK(nLw == 0);
  CHECK(nPoly3d == 1);
  REQUIRE(vertZ.size() == 4);
  CHECK(vertZ[0] == Catch::Approx(0.0).margin(1e-6));
  CHECK(vertZ[1] == Catch::Approx(5.0).margin(1e-6));
  CHECK(vertZ[2] == Catch::Approx(10.0).margin(1e-6));
  CHECK(vertZ[3] == Catch::Approx(2.0).margin(1e-6));
  dwg_free(&dwg);
}

// REQ-057 / D-2026-10-01-a, issue #603: a feature line writes as a POLYLINE_3D with its name and
// description preserved as GOSURVEY-appid XDATA (the user's choice over a plain polyline with no
// identity data at all).
TEST_CASE("DWG export writes a feature line as POLYLINE_3D with XDATA identity (issue #603)",
          "[dwg][libredwg][req057][issue603]") {
  ScratchDir dir("dwg-featureline");
  const auto p = (dir.path / "fl.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 0.0;
  st.drawing.worldDocumentOriginY = 0.0;
  st.drawing.featureLineOffsets = {0, 3};
  st.drawing.featureLineVerts = {0.0, 0.0, 100.0, 10.0, 0.0, 101.5, 20.0, 0.0, 103.0};
  st.drawing.featureLineClosed = {0};
  CadFeatureLineInfo info;
  info.name = "Top of Curb";
  info.description = "North run";
  st.drawing.featureLineInfo = {info};
  st.drawing.featureLineAttrs = {EntityAttributes{}};

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  for (const auto& l : log)
    CHECK(l.find("feature line") == std::string::npos);

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int nPoly3d = 0;
  std::vector<double> vertZ;
  std::vector<std::string> eedStrings;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype == DWG_TYPE_POLYLINE_3D && o->tio.entity) {
      ++nPoly3d;
      Dwg_Object_Entity* ent = o->tio.entity;
      for (BITCODE_BL j = 0; j < ent->num_eed; ++j) {
        if (ent->eed[j].data != nullptr && ent->eed[j].data->code == 0)
          eedStrings.push_back(libredwgcad_detail::DecodeDwgString(ent->eed[j].data->u.eed_0.string,
              ent->eed[j].data->u.eed_0.is_tu != 0));
      }
    }
    if (o->fixedtype == DWG_TYPE_VERTEX_3D && o->tio.entity && o->tio.entity->tio.VERTEX_3D)
      vertZ.push_back(o->tio.entity->tio.VERTEX_3D->point.z);
  }
  CHECK(nPoly3d == 1);
  REQUIRE(vertZ.size() == 3);
  CHECK(vertZ[1] == Catch::Approx(101.5).margin(1e-6));
  REQUIRE(eedStrings.size() == 2);
  CHECK(eedStrings[0] == "Top of Curb");
  CHECK(eedStrings[1] == "North run");
  dwg_free(&dwg);
}

// REQ-170 / REQ-044, issue #604: TEXT keeps its rotation and its named style, and the degree
// sign (the character issue #604 calls out — "almost every survey bearing") round-trips via
// AutoCAD's codepage-independent %%d control code rather than a raw UTF-8 byte ANSI misreads.
TEST_CASE("DWG export writes TEXT rotation, style, and the degree sign (issue #604)",
          "[dwg][libredwg][req170][req044][issue604]") {
  ScratchDir dir("dwg-text-rotation");
  const auto p = (dir.path / "text.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 0.0;
  st.drawing.worldDocumentOriginY = 0.0;
  TextStyle ts;
  ts.name = "Survey";
  ts.fontFamily = "Arial";
  ts.heightInches = 0.1f;
  st.drawing.textStyles.push_back(ts);

  CadAnnotation an;
  an.kind = CadAnnotation::Kind::Text;
  an.insX = 5.f;
  an.insY = 10.f;
  an.insZ = 0.f;
  an.plottedHeightInches = 0.1f;
  an.rotationRad = 0.5f;
  an.text = "N 45\xC2\xB0 30' E";  // UTF-8 degree sign
  an.styleName = "Survey";
  st.drawing.cadAnnotations.push_back(an);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int nText = 0;
  double rotation = -1.0;
  std::string text, styleName;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype != DWG_TYPE_TEXT || o->tio.entity == nullptr || o->tio.entity->tio.TEXT == nullptr)
      continue;
    ++nText;
    const Dwg_Entity_TEXT* t = o->tio.entity->tio.TEXT;
    rotation = t->rotation;
    text = libredwgcad_detail::DecodeDwgString(t->text_value, dwg.header.version >= R_2007);
    if (t->style != nullptr) {
      Dwg_Object* sObj = dwg_resolve_handle_silent(&dwg, t->style->absolute_ref);
      if (sObj != nullptr && sObj->tio.object != nullptr && sObj->tio.object->tio.STYLE != nullptr)
        styleName = libredwgcad_detail::DecodeDwgString(sObj->tio.object->tio.STYLE->name, dwg.header.version >= R_2007);
    }
  }
  CHECK(nText == 1);
  CHECK(rotation == Catch::Approx(0.5).margin(1e-6));
  CHECK(text.find("%%d") != std::string::npos);
  CHECK(styleName == "Survey");
  dwg_free(&dwg);
}

// REQ-170 / REQ-044, issue #604: MTEXT keeps its rotation, attachment, height and style.
TEST_CASE("DWG export writes MTEXT rotation, attachment, height, and style (issue #604)",
          "[dwg][libredwg][req170][req044][issue604]") {
  ScratchDir dir("dwg-mtext-attach");
  const auto p = (dir.path / "mtext.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 0.0;
  st.drawing.worldDocumentOriginY = 0.0;
  TextStyle ts;
  ts.name = "Survey";
  ts.fontFamily = "Arial";
  ts.heightInches = 0.1f;
  st.drawing.textStyles.push_back(ts);

  CadAnnotation an;
  an.kind = CadAnnotation::Kind::Mtext;
  an.insX = 0.f;
  an.insY = 0.f;
  an.insZ = 0.f;
  an.plottedHeightInches = 0.1f;
  an.rotationRad = 1.5707963267948966f;  // 90 degrees
  an.text = "Middle Center";
  an.boxMinX = 0.f;
  an.boxMinY = 0.f;
  an.boxMaxX = 10.f;
  an.boxMaxY = 4.f;
  an.mtextAttach = 5;  // middle-center
  an.styleName = "Survey";
  st.drawing.cadAnnotations.push_back(an);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int nMtext = 0;
  double insX = -1.0, insY = -1.0, textHeight = -1.0;
  int attachment = -1;
  double axX = 0.0, axY = 0.0;
  std::string styleName;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype != DWG_TYPE_MTEXT || o->tio.entity == nullptr || o->tio.entity->tio.MTEXT == nullptr)
      continue;
    ++nMtext;
    const Dwg_Entity_MTEXT* m = o->tio.entity->tio.MTEXT;
    insX = m->ins_pt.x;
    insY = m->ins_pt.y;
    textHeight = m->text_height;
    attachment = m->attachment;
    axX = m->x_axis_dir.x;
    axY = m->x_axis_dir.y;
    if (m->style != nullptr) {
      Dwg_Object* sObj = dwg_resolve_handle_silent(&dwg, m->style->absolute_ref);
      if (sObj != nullptr && sObj->tio.object != nullptr && sObj->tio.object->tio.STYLE != nullptr)
        styleName = libredwgcad_detail::DecodeDwgString(sObj->tio.object->tio.STYLE->name, dwg.header.version >= R_2007);
    }
  }
  CHECK(nMtext == 1);
  CHECK(attachment == 5);
  // Middle-center of the 10x4 frame turned 90 deg about its top-left (0, 4): (2, 9) (issue #1667).
  CHECK(insX == Catch::Approx(2.0).margin(1e-5));
  CHECK(insY == Catch::Approx(9.0).margin(1e-5));
  CHECK(textHeight > 0.0);
  CHECK(axX == Catch::Approx(0.0).margin(1e-6));
  CHECK(axY == Catch::Approx(1.0).margin(1e-6));
  CHECK(styleName == "Survey");
  dwg_free(&dwg);
}

// REQ-107, issue #606 (regression for the root cause of D-2026-09-30-f's #605 crash): LibreDWG
// 0.13.4's in_postprocess_SEQEND (encode.c) rebuilt INSERT::first_attrib/last_attrib from
// owned[i]->handleref.value — an OFFSET once dwg_add_handle's own offset-encoding optimization has
// rewritten that ref's handleref.code (which it does whenever two handles are close together,
// i.e. almost always for entities created back-to-back), not the absolute handle. That silently
// corrupted the INSERT's attribute chain on every attribute after the first, with only sometimes
// an immediate crash (page-heap-verified; plain-heap runs could succeed while still corrupted).
// Fixed (vendored copy) to read ->absolute_ref, which dwg_add_handleref always keeps correct
// regardless of that rewriting. Five attributes, not three, so this cannot regress back to "two is
// the safe ceiling" without being caught.
TEST_CASE("DWG export writes an INSERT with five attributes without corruption (issue #606)",
          "[dwg][libredwg][req107][issue606]") {
  ScratchDir dir("dwg-multi-attrib");
  const auto p = (dir.path / "multiattrib.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  auto* hdr = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(hdr != nullptr);

  Dwg_Object_BLOCK_HEADER* blk = dwg_add_BLOCK_HEADER(dwg, "MULTIATTRIB");
  REQUIRE(blk != nullptr);
  dwg_add_BLOCK(blk, "MULTIATTRIB");
  dwg_point_3d c{0.0, 0.0, 0.0};
  dwg_add_CIRCLE(blk, &c, 1.0);
  dwg_add_ENDBLK(blk);

  dwg_point_3d ins{0.0, 0.0, 0.0};
  Dwg_Entity_INSERT* e = dwg_add_INSERT(hdr, &ins, "MULTIATTRIB", 1.0, 1.0, 1.0, 0.0);
  REQUIRE(e != nullptr);
  const char* tags[5] = {"TAG", "SIZE", "MATERIAL", "SPEC", "NOTE"};
  const char* vals[5] = {"T1", "2in", "Steel", "ASTM-A53", "field-verify"};
  for (int i = 0; i < 5; ++i)
    REQUIRE(dwg_add_ATTRIB(e, 0.5, 0, &ins, tags[i], vals[i]) != nullptr);

  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  Dwg_Data rd;
  std::memset(&rd, 0, sizeof(rd));
  REQUIRE(dwg_read_file(p.c_str(), &rd) < DWG_ERR_CRITICAL);
  std::vector<std::pair<std::string, std::string>> attrs;
  for (BITCODE_BL i = 0; i < rd.num_objects; ++i) {
    const Dwg_Object* o = &rd.object[i];
    if (o->fixedtype != DWG_TYPE_ATTRIB || o->tio.entity == nullptr || o->tio.entity->tio.ATTRIB == nullptr)
      continue;
    const Dwg_Entity_ATTRIB* a = o->tio.entity->tio.ATTRIB;
    attrs.emplace_back(libredwgcad_detail::DecodeDwgString(a->tag, rd.header.version >= R_2007),
                       libredwgcad_detail::DecodeDwgString(a->text_value, rd.header.version >= R_2007));
  }
  REQUIRE(attrs.size() == 5);
  for (int i = 0; i < 5; ++i) {
    bool found = false;
    for (const auto& kv : attrs)
      if (kv.first == tags[i] && kv.second == vals[i]) found = true;
    CHECK(found);
  }
  dwg_free(&rd);
}

// REQ-107, issue #606: DWG export writes real BLOCK/INSERT/ATTRIB records — 2 definitions, 5
// inserts (1 with attributes), matching the issue's proposed acceptance.
TEST_CASE("DWG export writes real BLOCK definitions, INSERTs, and attributes (issue #606)",
          "[dwg][libredwg][req107][issue606]") {
  ScratchDir dir("dwg-blocks");
  const auto p = (dir.path / "blocks.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 0.0;
  st.drawing.worldDocumentOriginY = 0.0;

  CadBlockDefinition defA;
  defA.name = "MARKER";
  defA.content.userCirclesCxCyZR = {0.0, 0.0, 0.0, 1.0};
  defA.content.userCircleAttrs = {EntityAttributes{}};
  st.drawing.blockDefs.push_back(defA);

  CadBlockDefinition defB;
  defB.name = "VALVE";
  defB.content.userLinesFlat = {-1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
  defB.content.userLineAttrs = {EntityAttributes{}};
  CadBlockAttrDef ad;
  ad.tag = "TAG";
  ad.height = 0.1f;
  defB.attrDefs.push_back(ad);
  st.drawing.blockDefs.push_back(defB);

  for (int i = 0; i < 4; ++i) {
    CadBlockRef ref;
    ref.defName = "MARKER";
    ref.xf.x = static_cast<float>(i) * 10.f;
    ref.xf.y = 0.f;
    st.drawing.cadBlockRefs.push_back(ref);
    st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  }
  CadBlockRef valveRef;
  valveRef.defName = "VALVE";
  valveRef.xf.x = 100.f;
  valveRef.xf.y = 50.f;
  valveRef.xf.rotZ = 0.5f;
  CadBlockAttrValue av;
  av.tag = "TAG";
  av.value = "V-101";
  valveRef.attributes.push_back(av);
  st.drawing.cadBlockRefs.push_back(valveRef);
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  for (const auto& l : log)
    CHECK(l.find("block reference") == std::string::npos);

  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);

  int nBlockDefs = 0, nInserts = 0, nAttribs = 0;
  std::vector<std::string> insertBlockNames;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object* o = &dwg.object[i];
    if (o->fixedtype == DWG_TYPE_BLOCK_HEADER && o->tio.object != nullptr &&
        o->tio.object->tio.BLOCK_HEADER != nullptr) {
      const std::string nm = libredwgcad_detail::DecodeDwgString(o->tio.object->tio.BLOCK_HEADER->name, dwg.header.version >= R_2007);
      if (nm == "MARKER" || nm == "VALVE")
        ++nBlockDefs;
    }
    if (o->fixedtype == DWG_TYPE_INSERT && o->tio.entity != nullptr && o->tio.entity->tio.INSERT != nullptr) {
      ++nInserts;
      const Dwg_Entity_INSERT* ins = o->tio.entity->tio.INSERT;
      if (ins->block_header != nullptr) {
        Dwg_Object* blk = dwg_resolve_handle_silent(&dwg, ins->block_header->absolute_ref);
        if (blk != nullptr && blk->tio.object != nullptr && blk->tio.object->tio.BLOCK_HEADER != nullptr)
          insertBlockNames.push_back(
              libredwgcad_detail::DecodeDwgString(blk->tio.object->tio.BLOCK_HEADER->name, dwg.header.version >= R_2007));
      }
    }
    if (o->fixedtype == DWG_TYPE_ATTRIB && o->tio.entity != nullptr && o->tio.entity->tio.ATTRIB != nullptr)
      ++nAttribs;
  }
  CHECK(nBlockDefs == 2);
  CHECK(nInserts == 5);
  CHECK(nAttribs == 1);
  int nMarker = 0, nValve = 0;
  for (const auto& nm : insertBlockNames) {
    if (nm == "MARKER") ++nMarker;
    if (nm == "VALVE") ++nValve;
  }
  CHECK(nMarker == 4);
  CHECK(nValve == 1);
  dwg_free(&dwg);
}

// REQ-366, issue #607: one DimAligned, one DimLinear, and one DimAngular dimension round-trip
// through DWG save and GoSurvey's own DWG reopen — kind, definition geometry, and measured value
// (via the regenerated label text) all survive.
TEST_CASE("DWG round-trips Aligned, Linear and Angular dimensions (REQ-366, issue #607)",
          "[dwg][libredwg][req366][issue607]") {
  ScratchDir dir("roundtrip-dims");
  const auto p = (dir.path / "rt-dims.dwg").string();
  AppCommandState st;
  st.drawing.activeDimensionStyle = DimensionStyles::Default();
  st.drawing.activeDimensionStyle.name = "GSDIM";
  st.drawing.activeDimensionStyle.textSizeInches = 0.12f;
  st.drawing.activeDimensionStyle.arrowSizeInches = 0.09f;
  st.drawing.activeDimensionStyle.unitPrecision = 3;
  st.drawing.activeDimensionStyle.arrowType = DimArrowType::ClosedBlank;
  st.drawing.activeDimensionStyle.dimLineColor = "ACI:1";
  st.drawing.activeDimensionStyle.extLineColor = "ACI:2";
  st.drawing.activeDimensionStyle.textColor = "ACI:3";
  st.drawing.dimensionStyles = {DimensionStyles::Default(), st.drawing.activeDimensionStyle};
  DimensionStyle archived = DimensionStyles::Default();
  archived.name = "Unused Drawing Style";
  archived.textSizeInches = 0.18f;
  archived.unitPrecision = 4;
  st.drawing.dimensionStyles.push_back(archived);

  CadAnnotation aligned{};
  aligned.kind = CadAnnotation::Kind::DimAligned;
  aligned.dimExt1X = 0.f;   aligned.dimExt1Y = 0.f;
  aligned.dimExt2X = 30.f;  aligned.dimExt2Y = 20.f;
  aligned.dimSignedOffset = 5.f;
  aligned.insZ = 1.f;
  st.drawing.cadAnnotations.push_back(aligned);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  CadAnnotation linear{};
  linear.kind = CadAnnotation::Kind::DimLinear;
  linear.dimExt1X = 0.f;   linear.dimExt1Y = 0.f;
  linear.dimExt2X = 40.f;  linear.dimExt2Y = 7.f;
  linear.dimSignedOffset = 8.f;
  linear.dimLinearRotationRad = 0.0;
  linear.insZ = 2.f;
  st.drawing.cadAnnotations.push_back(linear);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  CadAnnotation vlinear{};
  vlinear.kind = CadAnnotation::Kind::DimLinear;
  vlinear.dimExt1X = 0.f;   vlinear.dimExt1Y = 0.f;
  vlinear.dimExt2X = 3.f;   vlinear.dimExt2Y = 25.f;
  vlinear.dimSignedOffset = 6.f;
  vlinear.dimLinearRotationRad = 1.57079632679489661923;
  vlinear.insZ = 0.f;
  st.drawing.cadAnnotations.push_back(vlinear);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  // A rotated linear dimension (AutoCAD group 50 = 30 degrees, issue #1700).
  CadAnnotation rlinear{};
  rlinear.kind = CadAnnotation::Kind::DimLinear;
  rlinear.dimExt1X = 50.f;  rlinear.dimExt1Y = 0.f;
  rlinear.dimExt2X = 60.f;  rlinear.dimExt2Y = 4.f;
  rlinear.dimSignedOffset = 3.f;
  rlinear.dimLinearRotationRad = 0.52359877559829887;
  st.drawing.cadAnnotations.push_back(rlinear);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  CadAnnotation angular{};
  angular.kind = CadAnnotation::Kind::DimAngular;
  angular.dimAngVertexX = 10.f; angular.dimAngVertexY = 10.f;
  angular.dimExt1X = 20.f; angular.dimExt1Y = 10.f;   // 0 rad from vertex
  angular.dimExt2X = 10.f; angular.dimExt2Y = 20.f;   // pi/2 rad from vertex
  angular.dimSignedOffset = 12.f;                     // arc radius
  st.drawing.cadAnnotations.push_back(angular);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  for (CadAnnotation& a : st.drawing.cadAnnotations)
    DimensionStyles::BakeTextOntoDimension(a, st.drawing.activeDimensionStyle);
  {
    AngleDisplaySettings angleSet{};
    CadDimRefreshMeasurementText(&st.drawing.cadAnnotations[0], st.drawing.activeDimensionStyle, angleSet);
    CadDimRefreshMeasurementText(&st.drawing.cadAnnotations[1], st.drawing.activeDimensionStyle, angleSet);
    CadDimRefreshMeasurementText(&st.drawing.cadAnnotations[2], st.drawing.activeDimensionStyle, angleSet);
    CadDimRefreshMeasurementText(&st.drawing.cadAnnotations[3], st.drawing.activeDimensionStyle, angleSet);
  }

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  bool loggedDims = false;
  for (const auto& l : log)
    if (l.find("REQ-366") != std::string::npos && l.find("export") != std::string::npos)
      loggedDims = true;
  CHECK(loggedDims);

  // Strip the GoSurvey JSON trailer (ADR-044) so the import below is FORCED through the real DWG
  // DIMENSION entities this test exists to verify, not GoSurvey's own lossless trailer shortcut
  // (ImportDwgFile prefers the trailer when present — see DwgIo.cpp / LibreDwgCad.cpp's comments
  // on it). Footer layout: [LibreDWG bytes][JSON][8-byte LE length][16-byte magic] at EOF.
  {
    std::ifstream rf(std::filesystem::u8path(p), std::ios::binary);
    REQUIRE(rf.good());
    std::vector<char> bytes((std::istreambuf_iterator<char>(rf)), std::istreambuf_iterator<char>());
    rf.close();
    constexpr size_t kMagicLen = 16, kLenLen = 8;
    REQUIRE(bytes.size() > kMagicLen + kLenLen);
    uint64_t jsonLen = 0;
    for (int i = 0; i < 8; ++i)
      jsonLen |= static_cast<uint64_t>(static_cast<unsigned char>(bytes[bytes.size() - kMagicLen - kLenLen + i]))
                 << (8 * i);
    const size_t dwgOnlyLen = bytes.size() - kMagicLen - kLenLen - static_cast<size_t>(jsonLen);
    REQUIRE(dwgOnlyLen > 0);
    REQUIRE(dwgOnlyLen < bytes.size());
    std::filesystem::resize_file(std::filesystem::u8path(p), dwgOnlyLen);
  }

  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(DimensionStyles::Find(in.drawing.dimensionStyles, "Unused Drawing Style") != nullptr);
  if (const DimensionStyle* roundTripped = DimensionStyles::Find(in.drawing.dimensionStyles, "Unused Drawing Style")) {
    CHECK(roundTripped->unitPrecision == 4);
    CHECK(roundTripped->textSizeInches == Catch::Approx(0.18f).epsilon(0.02));
  }

  std::vector<const CadAnnotation*> dims;
  for (const CadAnnotation& a : in.drawing.cadAnnotations)
    if (CadAnnotationIsDimension(a))
      dims.push_back(&a);
  REQUIRE(dims.size() == 5);

  auto findLinear = [&](double rotation) -> const CadAnnotation* {
    for (const CadAnnotation* a : dims)
      if (a->kind == CadAnnotation::Kind::DimLinear && std::fabs(a->dimLinearRotationRad - rotation) < 1e-6)
        return a;
    return nullptr;
  };
  auto findKind = [&](CadAnnotation::Kind k, bool vertical) -> const CadAnnotation* {
    if (k == CadAnnotation::Kind::DimLinear)
      return findLinear(vertical ? 1.57079632679489661923 : 0.0);
    for (const CadAnnotation* a : dims)
      if (a->kind == k)
        return a;
    return nullptr;
  };

  const CadAnnotation* ba = findKind(CadAnnotation::Kind::DimAligned, false);
  REQUIRE(ba != nullptr);
  CHECK(ba->dimensionStyleName == "GSDIM");
  CHECK(ba->dimExt1X + in.drawing.worldDocumentOriginX == Catch::Approx(0.0).margin(0.02));
  CHECK(ba->dimExt1Y + in.drawing.worldDocumentOriginY == Catch::Approx(0.0).margin(0.02));
  CHECK(ba->dimExt2X + in.drawing.worldDocumentOriginX == Catch::Approx(30.0).margin(0.02));
  CHECK(ba->dimExt2Y + in.drawing.worldDocumentOriginY == Catch::Approx(20.0).margin(0.02));
  CHECK(!ba->text.empty());

  const CadAnnotation* bl = findKind(CadAnnotation::Kind::DimLinear, false);
  REQUIRE(bl != nullptr);
  CHECK(bl->dimExt1X + in.drawing.worldDocumentOriginX == Catch::Approx(0.0).margin(0.02));
  CHECK(bl->dimExt2X + in.drawing.worldDocumentOriginX == Catch::Approx(40.0).margin(0.02));
  CHECK(bl->dimLinearRotationRad == Catch::Approx(0.0).margin(1e-9));

  const CadAnnotation* bv = findKind(CadAnnotation::Kind::DimLinear, true);
  REQUIRE(bv != nullptr);
  CHECK(bv->dimSignedOffset == Catch::Approx(6.0).margin(0.02));
  CHECK(bv->dimExt2Y + in.drawing.worldDocumentOriginY == Catch::Approx(25.0).margin(0.02));

  const CadAnnotation* br = findLinear(0.52359877559829887);  // group 50 kept exactly
  REQUIRE(br != nullptr);
  CHECK(br->dimSignedOffset == Catch::Approx(3.0).margin(0.02));
  CHECK(br->dimExt2X + in.drawing.worldDocumentOriginX == Catch::Approx(60.0).margin(0.02));

  const CadAnnotation* bg = findKind(CadAnnotation::Kind::DimAngular, false);
  REQUIRE(bg != nullptr);
  CHECK(bg->dimAngVertexX + in.drawing.worldDocumentOriginX == Catch::Approx(10.0).margin(0.02));
  CHECK(bg->dimAngVertexY + in.drawing.worldDocumentOriginY == Catch::Approx(10.0).margin(0.02));
  CHECK(bg->dimExt1X + in.drawing.worldDocumentOriginX == Catch::Approx(20.0).margin(0.02));
  CHECK(bg->dimExt2Y + in.drawing.worldDocumentOriginY == Catch::Approx(20.0).margin(0.02));
  CHECK(bg->dimSignedOffset == Catch::Approx(12.0).margin(0.05));
  CHECK(!bg->text.empty());

  bool loggedImportDims = false;
  for (const auto& l : log)
    if (l.find("REQ-366") != std::string::npos && l.find("import") != std::string::npos)
      loggedImportDims = true;
  CHECK(loggedImportDims);
}

TEST_CASE("Annotate Center Mark and Centerline ribbon commands create drawing geometry", "[issue804][annotate]") {
  AppCommandState mark;
  mark.drawing.userCirclesCxCyZR = {10.0, 20.0, 0.0, 5.0};
  mark.selection.push_back({SelectedEntity::Type::Circle, 0});
  std::vector<std::string> log;
  REQUIRE(DispatchByPrimaryForTest("centermark", mark, log));
  CHECK(mark.drawing.userLinesFlat.size() == 24);
  CHECK(mark.drawing.userLineAttrs.size() == 4);

  AppCommandState line;
  line.drawing.userLinesFlat = {0, 0, 0, 10, 0, 0, 0, 4, 0, 10, 4, 0};
  line.selection.push_back({SelectedEntity::Type::LineSeg, 0});
  line.selection.push_back({SelectedEntity::Type::LineSeg, 1});
  REQUIRE(DispatchByPrimaryForTest("centerline", line, log));
  REQUIRE(line.drawing.userLinesFlat.size() == 18);
  CHECK(line.drawing.userLinesFlat[12] == Catch::Approx(0.0));
  CHECK(line.drawing.userLinesFlat[13] == Catch::Approx(2.0));
  CHECK(line.drawing.userLinesFlat[15] == Catch::Approx(10.0));
  CHECK(line.drawing.userLinesFlat[16] == Catch::Approx(2.0));
  CHECK(line.drawing.userLineAttrs.size() == 1);
}

// REQ-366 statement 3: a DIMENSION subtype GoSurvey does not model (Radius here, hand-built
// directly with LibreDWG's own API so the test does not depend on any GoSurvey writer for it)
// opens without crashing or dropping data: the test only requires that import succeeds and the
// skipped subtype is named exactly once in the log, not once per instance.
TEST_CASE("DWG import falls back an unsupported DIMENSION subtype to a skip log, no crash (REQ-366)",
          "[dwg][libredwg][req366][issue607]") {
  ScratchDir dir("dim-radius-fallback");
  const auto p = (dir.path / "radius.dwg").string();

  Dwg_Data* nd = dwg_new_Document(R_2000, /*imperial=*/0, /*loglevel=*/0);
  REQUIRE(nd != nullptr);
  Dwg_Object* mso = dwg_model_space_object(nd);
  REQUIRE(mso != nullptr);
  REQUIRE(mso->tio.object != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = mso->tio.object->tio.BLOCK_HEADER;
  dwg_point_3d center{5.0, 5.0, 0.0};
  dwg_point_3d chord{10.0, 5.0, 0.0};
  for (int i = 0; i < 2; ++i)
    dwg_add_DIMENSION_RADIUS(hdr, &center, &chord, 2.0);  // two instances -> one aggregated log line
  REQUIRE(dwg_write_file(p.c_str(), nd) == 0);
  dwg_free(nd);
  std::free(nd);

  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));  // must not crash

  int radiusLines = 0;
  for (const auto& l : log)
    if (l.find("Radius") != std::string::npos)
      ++radiusLines;
  CHECK(radiusLines == 1);  // aggregated, not one line per instance
  for (const CadAnnotation& a : in.drawing.cadAnnotations)
    CHECK_FALSE(CadAnnotationIsDimension(a));  // never mapped to a GoSurvey dimension kind
}

static void StripGosurveyDwgTrailer(const std::string& pathUtf8) {
  std::ifstream rf(std::filesystem::u8path(pathUtf8), std::ios::binary);
  REQUIRE(rf.good());
  std::vector<char> bytes((std::istreambuf_iterator<char>(rf)), std::istreambuf_iterator<char>());
  rf.close();
  constexpr size_t kMagicLen = 16, kLenLen = 8;
  REQUIRE(bytes.size() > kMagicLen + kLenLen);
  uint64_t jsonLen = 0;
  for (int i = 0; i < 8; ++i)
    jsonLen |= static_cast<uint64_t>(static_cast<unsigned char>(bytes[bytes.size() - kMagicLen - kLenLen + i]))
               << (8 * i);
  const size_t dwgOnlyLen = bytes.size() - kMagicLen - kLenLen - static_cast<size_t>(jsonLen);
  REQUIRE(dwgOnlyLen > 0);
  REQUIRE(dwgOnlyLen < bytes.size());
  std::filesystem::resize_file(std::filesystem::u8path(pathUtf8), dwgOnlyLen);
}

static CadFilledRegion SquareHatchRegion(float x0, float y0, float size) {
  CadFilledRegion fr;
  fr.loopStart = {0};
  fr.vertsXyz = {x0, y0, 0.0, x0 + size, y0, 0.0, x0 + size, y0 + size, 0.0, x0, y0 + size, 0.0};
  return fr;
}

// REQ-170 / issue #608: solid and pattern hatches round-trip through native DWG entities.
TEST_CASE("DWG round-trips solid and pattern HATCH fills (REQ-170, issue #608)",
          "[dwg][libredwg][req170][issue608]") {
  ScratchDir dir("roundtrip-hatch");
  const auto p = (dir.path / "rt-hatch.dwg").string();
  AppCommandState st;
  st.drawing.cadFilledRegions.push_back(SquareHatchRegion(0.f, 0.f, 10.f));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});

  CadFilledRegion pat = SquareHatchRegion(20.f, 0.f, 8.f);
  pat.patternName = "ANSI31";
  pat.patternAngleDeg = 45.f;
  pat.patternScale = 2.f;
  st.drawing.cadFilledRegions.push_back(std::move(pat));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  bool loggedHatch = false;
  for (const auto& l : log)
    if (l.find("HATCH") != std::string::npos && l.find("608") != std::string::npos)
      loggedHatch = true;
  CHECK(loggedHatch);
  CHECK(ComputeDwgExportLosses(st).empty());

  StripGosurveyDwgTrailer(p);

  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadFilledRegions.size() == 2);

  int nSolid = 0;
  int nPattern = 0;
  for (const CadFilledRegion& fr : in.drawing.cadFilledRegions) {
    if (fr.isSolid())
      ++nSolid;
    else if (fr.patternName == "ANSI31") {
      ++nPattern;
      CHECK(fr.patternAngleDeg == Catch::Approx(45.f).margin(0.05f));
      CHECK(fr.patternScale == Catch::Approx(2.f).margin(0.05f));
    }
    REQUIRE(fr.loopStart.size() == 1);
    CHECK(fr.loopCount(0) == 4);
  }
  CHECK(nSolid == 1);
  CHECK(nPattern == 1);
}

TEST_CASE("DWG keeps a tilted HATCH in its plane: normal and boundary (issue #1700)", "[dwg][libredwg][issue1700]") {
  ScratchDir dir("dwg-hatch-tilted");
  const auto p = (dir.path / "hatch-tilted.dwg").string();
  AppCommandState st;
  CadFilledRegion fr;  // a 10x10 square standing in the plane x = 5
  fr.loopStart = {0};
  fr.vertsXyz = {5.0, 0.0, 0.0, 5.0, 10.0, 0.0, 5.0, 10.0, 10.0, 5.0, 0.0, 10.0};
  fr.patternName = "ANSI31";
  fr.patternAngleDeg = 30.f;
  fr.nx = 1.f;
  fr.ny = 0.f;
  fr.nz = 0.f;
  st.drawing.cadFilledRegions.push_back(fr);
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  StripGosurveyDwgTrailer(p);
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  const CadFilledRegion& back = in.drawing.cadFilledRegions[0];
  CHECK(back.nx == Catch::Approx(1.f));
  CHECK(back.nz == Catch::Approx(0.f).margin(1e-6));
  CHECK(back.patternAngleDeg == Catch::Approx(30.f).margin(0.05f));
  REQUIRE(back.vertsXyz.size() == 12);
  for (size_t i = 0; i + 2 < back.vertsXyz.size(); i += 3)
    CHECK(back.vertsXyz[i] + in.drawing.worldDocumentOriginX == Catch::Approx(5.0).margin(1e-6));  // still on x = 5
  double zMax = 0.0;
  for (size_t i = 2; i < back.vertsXyz.size(); i += 3)
    zMax = std::max(zMax, back.vertsXyz[i]);
  CHECK(zMax == Catch::Approx(10.0).margin(1e-6));
}

namespace {
// A 10x10 square standing in the plane x = 5 (normal +X), with a 30-degree pattern in its OCS.
CadFilledRegion TiltedSquareHatch(const char* pattern) {
  CadFilledRegion fr;
  fr.loopStart = {0};
  fr.vertsXyz = {5.0, 0.0, 0.0, 5.0, 10.0, 0.0, 5.0, 10.0, 10.0, 5.0, 0.0, 10.0};
  fr.patternName = pattern;
  fr.patternAngleDeg = 30.f;
  fr.nx = 1.f;
  fr.ny = 0.f;
  fr.nz = 0.f;
  return fr;
}
}  // namespace

TEST_CASE("DXF keeps a tilted solid HATCH in its plane: groups 30 and 210 (issue #1700)", "[dxf][issue1700]") {
  ScratchDir dir("dxf-hatch-tilted");
  const auto p = (dir.path / "hatch-tilted.dxf").string();
  AppCommandState st;
  st.drawing.cadFilledRegions.push_back(TiltedSquareHatch(""));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  const CadFilledRegion& back = in.drawing.cadFilledRegions[0];
  CHECK(back.nx == Catch::Approx(1.f));
  CHECK(back.ny == Catch::Approx(0.f).margin(1e-6));
  CHECK(back.nz == Catch::Approx(0.f).margin(1e-6));
  REQUIRE(back.vertsXyz.size() == 12);
  double zMax = 0.0;
  for (size_t i = 0; i + 2 < back.vertsXyz.size(); i += 3) {
    CHECK(back.vertsXyz[i] + in.drawing.worldDocumentOriginX == Catch::Approx(5.0).margin(1e-6));  // still on x = 5
    zMax = std::max(zMax, back.vertsXyz[i + 2]);
  }
  CHECK(zMax == Catch::Approx(10.0).margin(1e-6));
}

TEST_CASE("DXF import of a hatch in plan is unchanged by the plane work (issue #1700)", "[dxf][issue1700]") {
  ScratchDir dir("dxf-hatch-flat");
  const auto p = (dir.path / "hatch-flat.dxf").string();
  AppCommandState st;
  st.drawing.cadFilledRegions.push_back(SquareHatchRegion(0.f, 0.f, 12.f));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  CHECK(hatchgeom::IsFlat(in.drawing.cadFilledRegions[0]));
  for (size_t i = 2; i < in.drawing.cadFilledRegions[0].vertsXyz.size(); i += 3)
    CHECK(in.drawing.cadFilledRegions[0].vertsXyz[i] == 0.0);
}

TEST_CASE("DXF keeps a plan hatch's elevation both ways (issue #1700)", "[dxf][issue1700]") {
  ScratchDir dir("dxf-hatch-elev");
  const auto p = (dir.path / "hatch-elev.dxf").string();
  AppCommandState st;
  CadFilledRegion fr = SquareHatchRegion(0.f, 0.f, 12.f);
  for (size_t i = 2; i < fr.vertsXyz.size(); i += 3)
    fr.vertsXyz[i] = 5.0;
  st.drawing.cadFilledRegions.push_back(fr);
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  CHECK(hatchgeom::IsFlat(in.drawing.cadFilledRegions[0]));
  for (size_t i = 2; i < in.drawing.cadFilledRegions[0].vertsXyz.size(); i += 3)
    CHECK(in.drawing.cadFilledRegions[0].vertsXyz[i] == Catch::Approx(5.0));
}

TEST_CASE("DXF keeps a tilted hatch in place at state-plane coordinates (issue #1700)", "[dxf][issue1700]") {
  ScratchDir dir("dxf-hatch-tilted-far");
  const auto p = (dir.path / "hatch-tilted-far.dxf").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 2000000.0;
  st.drawing.worldDocumentOriginY = 700000.0;
  CadFilledRegion fr;  // a vertical square on the plane x = y, normal (0.7071068, -0.7071068, 0)
  fr.loopStart = {0};
  fr.vertsXyz = {0.0, 0.0, 0.0, 10.0, 10.0, 0.0, 10.0, 10.0, 10.0, 0.0, 0.0, 10.0};
  fr.nx = 0.70710678f;
  fr.ny = -0.70710678f;
  fr.nz = 0.f;
  st.drawing.cadFilledRegions.push_back(fr);
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  const CadFilledRegion& back = in.drawing.cadFilledRegions[0];
  REQUIRE(back.vertsXyz.size() == fr.vertsXyz.size());
  for (size_t i = 0; i + 2 < back.vertsXyz.size(); i += 3) {
    CHECK(back.vertsXyz[i] + in.drawing.worldDocumentOriginX == Catch::Approx(fr.vertsXyz[i] + 2000000.0).margin(0.001));
    CHECK(back.vertsXyz[i + 1] + in.drawing.worldDocumentOriginY == Catch::Approx(fr.vertsXyz[i + 1] + 700000.0).margin(0.001));
    CHECK(back.vertsXyz[i + 2] == Catch::Approx(fr.vertsXyz[i + 2]).margin(0.001));
  }
}

TEST_CASE("A hatch stood up before hatches had a plane takes its plane from its boundary (issue #1700)",
          "[gs][issue1700]") {
  AppCommandState st;
  CadFilledRegion fr = TiltedSquareHatch("ANSI31");
  st.drawing.cadFilledRegions.push_back(fr);
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  nlohmann::json doc = nlohmann::json::parse(SerializeGoSurveyJson(st));
  // Find the saved hatch however deep the document nests it, and drop its normal, as an older file.
  int dropped = 0;
  std::function<void(nlohmann::json&)> strip = [&](nlohmann::json& j) {
    if (j.is_object()) {
      if (j.contains("filledRegions") && j["filledRegions"].is_array())
        for (auto& el : j["filledRegions"])
          if (el.is_object() && el.erase("normal") > 0)
            ++dropped;
      for (auto& [k, v] : j.items())
        strip(v);
    } else if (j.is_array()) {
      for (auto& v : j)
        strip(v);
    }
  };
  strip(doc);
  REQUIRE(dropped == 1);
  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(in, doc.dump(), log));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  const CadFilledRegion& back = in.drawing.cadFilledRegions[0];
  CHECK(back.nx == Catch::Approx(1.f));
  CHECK(back.ny == Catch::Approx(0.f).margin(1e-6));
  CHECK(back.nz == Catch::Approx(0.f).margin(1e-6));
  // A hatch in plan stays one: no normal is invented for it.
  AppCommandState flatSt;
  flatSt.drawing.cadFilledRegions.push_back(SquareHatchRegion(0.f, 0.f, 12.f));
  flatSt.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  AppCommandState flatIn;
  REQUIRE(LoadGoSurveyFromJsonUtf8(flatIn, SerializeGoSurveyJson(flatSt), log));
  REQUIRE(flatIn.drawing.cadFilledRegions.size() == 1);
  CHECK(hatchgeom::IsFlat(flatIn.drawing.cadFilledRegions[0]));
}

TEST_CASE("The document file keeps a point cloud's placement, and refuses a malformed one (issue #1700)",
          "[gs][pointcloud][issue1700]") {
  AppCommandState st;
  auto pc = std::make_shared<CadPointCloud>();
  pc->pointsXyz = {0.0, 12.0, -16.0};
  pc->placement.origin[1] = 12.0;
  pc->placement.origin[2] = -16.0;
  pc->placement.xAxis[0] = 0.0;
  pc->placement.xAxis[2] = -1.0;
  pc->placement.zAxis[0] = 1.0;
  pc->placement.zAxis[2] = 0.0;
  st.drawing.cadPointClouds.push_back(pc);
  st.drawing.cadPointCloudAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  const std::string json = SerializeGoSurveyJson(st);
  AppCommandState in;
  REQUIRE(LoadGoSurveyFromJsonUtf8(in, json, log));
  REQUIRE(in.drawing.cadPointClouds.size() == 1);
  const pointcloud::Placement& back = in.drawing.cadPointClouds[0]->placement;
  CHECK(back.origin[1] == 12.0);
  CHECK(back.origin[2] == -16.0);
  CHECK(back.xAxis[2] == -1.0);
  CHECK(back.zAxis[0] == 1.0);

  // An unplaced cloud writes no placement key, so its file is unchanged.
  AppCommandState plain;
  auto pc0 = std::make_shared<CadPointCloud>();
  pc0->pointsXyz = {1.0, 2.0, 3.0};
  plain.drawing.cadPointClouds.push_back(pc0);
  plain.drawing.cadPointCloudAttrs.push_back(EntityAttributes{});
  CHECK(SerializeGoSurveyJson(plain).find("placement") == std::string::npos);

  // A placement with a missing axis is refused with the cloud, and the log says why.
  std::string bad = json;
  const size_t at = bad.find("\"zAxis\"");
  REQUIRE(at != std::string::npos);
  bad.replace(at, 7, "\"zAxiz\"");
  AppCommandState badIn;
  std::vector<std::string> badLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(badIn, bad, badLog));
  CHECK(badIn.drawing.cadPointClouds.empty());
  CHECK(std::any_of(badLog.begin(), badLog.end(),
                    [](const std::string& l) { return l.find("malformed placement") != std::string::npos; }));

  // A placement that is present but not an object is malformed, not "unplaced".
  for (const char* bogus : {"[]", "null", "3"}) {
    nlohmann::json doc = nlohmann::json::parse(json);
    int set = 0;
    std::function<void(nlohmann::json&)> walk = [&](nlohmann::json& j) {
      if (j.is_object()) {
        if (j.contains("pointClouds") && j["pointClouds"].is_array())
          for (auto& el : j["pointClouds"])
            if (el.is_object() && el.contains("placement")) {
              el["placement"] = nlohmann::json::parse(bogus);
              ++set;
            }
        for (auto& [k, v] : j.items())
          walk(v);
      } else if (j.is_array()) {
        for (auto& v : j)
          walk(v);
      }
    };
    walk(doc);
    REQUIRE(set == 1);
    AppCommandState bogusIn;
    std::vector<std::string> bogusLog;
    REQUIRE(LoadGoSurveyFromJsonUtf8(bogusIn, doc.dump(), bogusLog));
    INFO(bogus);
    CHECK(bogusIn.drawing.cadPointClouds.empty());
  }

  // A skipped cloud does not shift the next cloud's layer onto it: the attrs stay with their clouds.
  AppCommandState two;
  auto first = std::make_shared<CadPointCloud>(*pc);
  first->placement.yAxis[1] = 3.0;  // unequal axes: refused
  auto second = std::make_shared<CadPointCloud>();
  second->pointsXyz = {5.0, 6.0, 7.0};
  two.drawing.cadPointClouds = {first, second};
  EntityAttributes a0, a1;
  a0.layer = "SKIPPED";
  a1.layer = "KEPT";
  two.drawing.cadPointCloudAttrs = {a0, a1};
  AppCommandState twoIn;
  std::vector<std::string> twoLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(twoIn, SerializeGoSurveyJson(two), twoLog));
  REQUIRE(twoIn.drawing.cadPointClouds.size() == 1);
  REQUIRE(twoIn.drawing.cadPointCloudAttrs.size() == 1);
  CHECK(twoIn.drawing.cadPointCloudAttrs[0].layer == "KEPT");
  CHECK(twoIn.drawing.cadPointClouds[0]->pointsXyz[0] == 5.0);
}

namespace {
// A TEXT tilted by ROTATE3D X 30 about the origin: in the plane with normal (0,-0.5,0.866), plane
// coordinates (16,12), reading along world +X; height 1 at drawing scale 1.
CadAnnotation TiltedText(CadAnnotation::Kind kind) {
  CadAnnotation a;
  a.kind = kind;
  a.text = "AB";
  a.plottedHeightInches = 1.f;
  a.insX = 16.f;
  a.insY = 12.f;
  a.nx = 0.f;
  a.ny = -0.5f;
  a.nz = 0.8660254f;
  if (kind == CadAnnotation::Kind::Mtext) {
    a.mtextAttach = 1;
    a.boxMinX = 16.f;
    a.boxMaxX = 20.f;
    a.boxMinY = 9.f;
    a.boxMaxY = 12.f;
  }
  return a;
}

void CheckTiltedTextBack(const AppCommandState& in, const CadAnnotation& want) {
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  const CadAnnotation& back = in.drawing.cadAnnotations[0];
  CHECK(back.kind == want.kind);
  CHECK(back.nx == Catch::Approx(want.nx).margin(1e-5));
  CHECK(back.ny == Catch::Approx(want.ny).margin(1e-5));
  CHECK(back.nz == Catch::Approx(want.nz).margin(1e-5));
  const ray3d::Vec3 got = CadAnnotationPlaneToLocal(back, back.insX, back.insY);
  const ray3d::Vec3 exp = CadAnnotationPlaneToLocal(want, want.insX, want.insY);
  CHECK(got.x + in.drawing.worldDocumentOriginX == Catch::Approx(exp.x + 1000.0).margin(1e-3));
  CHECK(got.y + in.drawing.worldDocumentOriginY == Catch::Approx(exp.y + 2000.0).margin(1e-3));
  CHECK(got.z == Catch::Approx(exp.z).margin(1e-3));
  CHECK(std::remainder(static_cast<double>(back.rotationRad - want.rotationRad), 2.0 * 3.14159265358979323846) ==
        Catch::Approx(0.0).margin(1e-4));
}
}  // namespace

TEST_CASE("DXF and DWG keep a tilted TEXT and MTEXT in their plane: group 210 (issue #1700)",
          "[dxf][dwg][issue1700]") {
  for (const CadAnnotation::Kind kind : {CadAnnotation::Kind::Text, CadAnnotation::Kind::Mtext}) {
    for (const bool dxf : {true, false}) {
      INFO((kind == CadAnnotation::Kind::Text ? "TEXT " : "MTEXT ") << (dxf ? "DXF" : "DWG"));
      ScratchDir dir(dxf ? "dxf-text-tilted" : "dwg-text-tilted");
      const auto p = (dir.path / (dxf ? "t.dxf" : "t.dwg")).string();
      AppCommandState st;
      st.drawing.modelUnitsPerPlottedInch = 1.f;
      st.drawing.worldDocumentOriginX = 1000.0;  // plane coordinates are local: the origin must round-trip
      st.drawing.worldDocumentOriginY = 2000.0;
      const CadAnnotation want = TiltedText(kind);
      st.drawing.cadAnnotations.push_back(want);
      st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
      std::vector<std::string> log;
      REQUIRE((dxf ? ExportDxfFile(st, p.c_str(), log) : ExportDwgFile(st, p.c_str(), log)));
      if (!dxf)
        StripGosurveyDwgTrailer(p);  // read the DWG entities, not GoSurvey's own payload
      AppCommandState in;
      in.drawing.modelUnitsPerPlottedInch = 1.f;
      in.drawing.worldDocumentOriginX = 1000.0;
      in.drawing.worldDocumentOriginY = 2000.0;
      REQUIRE((dxf ? ImportDxfFile(in, p.c_str(), log) : ImportDwgFile(in, p.c_str(), log)));
      CheckTiltedTextBack(in, want);
    }
  }
}

TEST_CASE("The document file keeps a tilted text's plane; text in plan saves as before (issue #1700)",
          "[gs][issue1700]") {
  AppCommandState st;
  st.drawing.cadAnnotations.push_back(TiltedText(CadAnnotation::Kind::Text));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  AppCommandState in;
  REQUIRE(LoadGoSurveyFromJsonUtf8(in, SerializeGoSurveyJson(st), log));
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].ny == Catch::Approx(-0.5f));
  CHECK(in.drawing.cadAnnotations[0].nz == Catch::Approx(0.8660254f));
  AppCommandState flat;
  CadAnnotation t = TiltedText(CadAnnotation::Kind::Text);
  t.nx = 0.f;
  t.ny = 0.f;
  t.nz = 1.f;
  flat.drawing.cadAnnotations.push_back(t);
  flat.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  CHECK(SerializeGoSurveyJson(flat).find("\"normal\"") == std::string::npos);
}

TEST_CASE("Picking finds a tilted text where it stands, also edge-on in plan (issue #1700)", "[pick][issue1700]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  st.drawing.cadAnnotations.push_back(TiltedText(CadAnnotation::Kind::Text));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  // Its baseline starts at (16, 10.392, 6); half a height up its plane is (16.3, 10.825, 6.25).
  CHECK(PickCadAnnotationAt(16.3f, 10.825f, st, 1.f, 1000.f) == 0);
  CHECK(PickCadAnnotationAt(16.3f, 12.5f, st, 1.f, 1000.f) == -1);  // where it would be in plan
  // Along a camera ray from the side: it is met in its own plane.
  const ray3d::Ray side{{16.3, 10.825 - 0.5 * 10.0, 6.25 + 0.866 * 10.0}, ray3d::Normalize({0.0, 0.5, -0.866})};
  CHECK(PickCadAnnotationAt(0.f, 0.f, st, 1.f, 1000.f, &side) == 0);

  // Stood upright (ROTATE3D Y 90: the plane x = 0), it is a sliver in plan, picked by its outline.
  AppCommandState up;
  up.drawing.modelUnitsPerPlottedInch = 1.f;
  CadAnnotation u;
  u.kind = CadAnnotation::Kind::Text;
  u.text = "AB";
  u.plottedHeightInches = 1.f;
  u.insX = 12.f;
  u.insY = -16.f;
  u.rotationRad = static_cast<float>(-3.14159265358979323846 / 2.0);
  u.nx = 1.f;
  u.ny = 0.f;
  u.nz = 0.f;
  up.drawing.cadAnnotations.push_back(u);
  up.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  CHECK(PickCadAnnotationAt(0.001f, 12.5f, up, 1.f, 1000.f) == 0);
  CHECK(PickCadAnnotationAt(0.5f, 12.5f, up, 1.f, 1000.f) == -1);

  // A camera ray grazing its face at 2 degrees still meets it inside, and one along the plane
  // itself picks it by its outline.
  const double g = 2.0 * 3.14159265358979323846 / 180.0;
  const ray3d::Vec3 inside{0.0, 12.5, -16.5};  // in the plane x = 0, within the text
  const ray3d::Vec3 graze{std::sin(g), -std::cos(g), 0.0};
  const ray3d::Ray grazing{ray3d::Sub(inside, ray3d::Scale(graze, 20.0)), graze};
  CHECK(PickCadAnnotationAt(0.f, 0.f, up, 1.f, 1000.f, &grazing) == 0);
  const ray3d::Ray along{{0.0, 30.0, -16.5}, {0.0, -1.0, 0.0}};
  CHECK(PickCadAnnotationAt(0.f, 0.f, up, 1.f, 1000.f, &along) == 0);
  const ray3d::Ray beside{{0.5, 30.0, -16.5}, {0.0, -1.0, 0.0}};
  CHECK(PickCadAnnotationAt(0.f, 0.f, up, 1.f, 1000.f, &beside) == -1);
}

TEST_CASE("Rebasing the document origin moves a tilted text with the drawing (issue #1700)", "[issue1700]") {
  AppCommandState st;
  const CadAnnotation t = TiltedText(CadAnnotation::Kind::Mtext);
  st.drawing.cadAnnotations.push_back(t);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  const ray3d::Vec3 before = CadAnnotationPlaneToLocal(t, t.insX, t.insY);
  CadCoord::ShiftAllStorageBy(st, 3.0, -4.0);
  const CadAnnotation& a = st.drawing.cadAnnotations[0];
  const ray3d::Vec3 after = CadAnnotationPlaneToLocal(a, a.insX, a.insY);
  CHECK(after.x == Catch::Approx(before.x + 3.0).margin(1e-4));
  CHECK(after.y == Catch::Approx(before.y - 4.0).margin(1e-4));
  CHECK(after.z == Catch::Approx(before.z).margin(1e-4));
  CHECK(CadMtextFrameWidth(a) == Catch::Approx(CadMtextFrameWidth(t)));
}

TEST_CASE("Rebasing far from the origin keeps a tilted table and text exact (issue #1700)", "[issue1700]") {
  // A plane facing +X stores world X as its elevation: 10,000,000 shifted by -9,999,999.75 is 0.25,
  // which a float shift (rounded to -10,000,000) would lose.
  AppCommandState st;
  CadTable t;
  t.nx = 1.f;
  t.ny = 0.f;
  t.nz = 0.f;
  t.insZ = 10000000.f;
  st.drawing.cadTables.push_back(t);
  st.drawing.cadTableAttrs.push_back(EntityAttributes{});
  CadAnnotation a = TiltedText(CadAnnotation::Kind::Text);
  a.nx = 1.f;
  a.ny = 0.f;
  a.nz = 0.f;
  a.insZ = 10000000.f;
  st.drawing.cadAnnotations.push_back(a);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  CadCoord::ShiftAllStorageBy(st, -9999999.75, 0.0);
  CHECK(CadTablePlaneToLocal(st.drawing.cadTables[0], st.drawing.cadTables[0].insX, st.drawing.cadTables[0].insY).x ==
        Catch::Approx(0.25).margin(1e-6));
  const CadAnnotation& b = st.drawing.cadAnnotations[0];
  CHECK(CadAnnotationPlaneToLocal(b, b.insX, b.insY).x == Catch::Approx(0.25).margin(1e-6));
}

TEST_CASE("A survey point's label stays in plan with its point (issue #1700)", "[issue1700]") {
  CadAnnotation label;
  label.kind = CadAnnotation::Kind::Mtext;
  label.surveyPointLabelForId = 7;
  const auto tilt = GoSurvey::Document::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, 0.5);
  CHECK_FALSE(GoSurvey::Document::SupportsAnnotationTransform(label, tilt));
  CHECK(GoSurvey::Document::SupportsAnnotationTransform(label, GoSurvey::Document::SimilarityTransform::RotationZ(0, 0, 0.5)));
}

TEST_CASE("TEXT reads and writes AutoCAD's baseline insertion in DXF and DWG alike (issue #1700)",
          "[dxf][dwg][issue1700]") {
  // AutoCAD 2025 DXFOUT of `TEXT 10,20 2 0 AB`, and of `TEXT 16,12 1 0 CD` under `UCS X 30`.
  ScratchDir dir("dxf-text-baseline");
  const auto src = (dir.path / "acad.dxf").string();
  {
    std::ofstream out(src, std::ios::binary);
    out << "  0\nSECTION\n  2\nENTITIES\n"
           "  0\nTEXT\n  5\n8BFF\n100\nAcDbEntity\n  8\n0\n100\nAcDbText\n 10\n10.0\n 20\n20.0\n 30\n0.0\n 40\n2.0\n"
           "  1\nAB\n100\nAcDbText\n"
           "  0\nTEXT\n  5\n8C00\n100\nAcDbEntity\n  8\n0\n100\nAcDbText\n 10\n16.0\n 20\n12.0\n 30\n0.0\n 40\n1.0\n"
           "  1\nCD\n210\n0.0\n220\n-0.5\n230\n0.8660254037844387\n100\nAcDbText\n"
           "  0\nENDSEC\n  0\nEOF\n";
  }
  std::vector<std::string> log;
  AppCommandState acad;
  acad.drawing.modelUnitsPerPlottedInch = 1.f;
  REQUIRE(ImportDxfFile(acad, src.c_str(), log));
  REQUIRE(acad.drawing.cadAnnotations.size() == 2);
  // A model TEXT's insertion is its baseline, where AutoCAD's group 10 is.
  const CadAnnotation& flat = acad.drawing.cadAnnotations[0];
  CHECK(flat.insX == Catch::Approx(10.f));
  CHECK(flat.insY == Catch::Approx(20.f));
  const CadAnnotation& tilted = acad.drawing.cadAnnotations[1];
  REQUIRE(CadAnnotationTilted(tilted));
  CHECK(tilted.insX == Catch::Approx(16.f).margin(1e-4));
  CHECK(tilted.insY == Catch::Approx(12.f).margin(1e-4));

  // Written back, to DXF and to DWG, and read again: each lands where AutoCAD put it.
  for (const bool dxf : {true, false}) {
    INFO((dxf ? "DXF" : "DWG"));
    const auto p = (dir.path / (dxf ? "back.dxf" : "back.dwg")).string();
    REQUIRE((dxf ? ExportDxfFile(acad, p.c_str(), log) : ExportDwgFile(acad, p.c_str(), log)));
    if (!dxf)
      StripGosurveyDwgTrailer(p);
    AppCommandState in;
    in.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE((dxf ? ImportDxfFile(in, p.c_str(), log) : ImportDwgFile(in, p.c_str(), log)));
    REQUIRE(in.drawing.cadAnnotations.size() == 2);
    CHECK(in.drawing.cadAnnotations[0].insY == Catch::Approx(20.f).margin(1e-4));
    CHECK(in.drawing.cadAnnotations[1].insY == Catch::Approx(12.f).margin(1e-4));
  }
}

TEST_CASE("A sheet TEXT keeps its top-left and writes its baseline in DXF and DWG (issue #1700)",
          "[dxf][dwg][paper][issue1700]") {
  // A sheet TEXT's insertion is its top-left; the file's group 10 is one height down its own Y axis.
  for (const bool dxf : {true, false}) {
    INFO((dxf ? "DXF" : "DWG"));
    ScratchDir dir(dxf ? "dxf-sheet-text" : "dwg-sheet-text");
    const auto p = (dir.path / (dxf ? "s.dxf" : "s.dwg")).string();
    AppCommandState st;
    st.drawing.modelUnitsPerPlottedInch = 1.f;
    PaperLayout L;
    L.name = "Sheet";
    for (const float rot : {0.f, static_cast<float>(3.14159265358979323846 / 2.0)}) {
      CadAnnotation t;
      t.kind = CadAnnotation::Kind::Text;
      t.text = "AB";
      t.plottedHeightInches = 0.25f;
      t.insX = 5.f;
      t.insY = 8.f;
      t.rotationRad = rot;
      L.paperTexts.push_back(t);
      L.paperTextAttrs.push_back(EntityAttributes{});
    }
    st.drawing.paperLayouts.push_back(L);
    std::vector<std::string> log;
    REQUIRE((dxf ? ExportDxfFile(st, p.c_str(), log) : ExportDwgFile(st, p.c_str(), log)));
    if (dxf) {
      std::ifstream f(p, std::ios::binary);
      const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      CHECK(text.find("\n7.75") != std::string::npos);   // upright: the baseline is 0.25 lower
      CHECK(text.find("\n5.25") != std::string::npos);   // turned 90 degrees: 0.25 to its right
    } else {
      StripGosurveyDwgTrailer(p);
    }
    AppCommandState in;
    in.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE((dxf ? ImportDxfFile(in, p.c_str(), log) : ImportDwgFile(in, p.c_str(), log)));
    const PaperLayout* back = nullptr;
    for (const PaperLayout& l : in.drawing.paperLayouts)
      if (l.name == "Sheet")
        back = &l;
    REQUIRE(back != nullptr);
    REQUIRE(back->paperTexts.size() == 2);
    for (const CadAnnotation& t : back->paperTexts) {
      CHECK(t.insX == Catch::Approx(5.f).margin(1e-3));
      CHECK(t.insY == Catch::Approx(8.f).margin(1e-3));
    }
  }
}

namespace {
// The oracle's MLEADER 16,12 -> 19,14 after ROTATE3D Y 90 about the origin: the leader in the plane
// x = 0 and its label standing in it (normal (1,0,0)), reading along -Z.
CadMultileader TiltedMultileader() {
  CadDrawingEntityStore store;
  CadMultileader ml;
  ml.pathXyz = {16.f, 12.f, 0.f, 19.f, 14.f, 0.f};
  ml.arrowSizeWorld = 0.18f;
  ml.labelWidthWorld = 2.f;
  ml.labelHeightWorld = 0.18f;
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.text = "ML";
  ml.label.mtextAttach = 1;
  ml.label.plottedHeightInches = 0.18f;
  ml.label.insX = 19.45f;
  ml.label.insY = 14.09f;
  CadMtextPlaceFrame(ml.label, 2.f, 0.18f);
  store.cadMultileaders.push_back(ml);
  store.cadMultileaderAttrs.push_back(EntityAttributes{});
  REQUIRE(GoSurvey::Document::TransformEntity(
      store, {GoSurvey::Document::EntityKind::Multileader, 0},
      GoSurvey::Document::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, 3.14159265358979323846 / 2.0)));
  return store.cadMultileaders[0];
}

void CheckTiltedMultileaderBack(const CadMultileader& back, const CadMultileader& want, double ox, double oy) {
  REQUIRE(back.pathXyz.size() >= 6);
  CHECK(back.pathXyz[0] + ox == Catch::Approx(want.pathXyz[0] + 1000.0).margin(1e-3));
  CHECK(back.pathXyz[1] + oy == Catch::Approx(want.pathXyz[1] + 2000.0).margin(1e-3));
  CHECK(back.pathXyz[2] == Catch::Approx(want.pathXyz[2]).margin(1e-3));
  REQUIRE(CadAnnotationTilted(back.label));
  CHECK(back.label.nx == Catch::Approx(1.f).margin(1e-5));
  const ray3d::Vec3 got = CadAnnotationPlaneToLocal(back.label, back.label.insX, back.label.insY);
  const ray3d::Vec3 exp = CadAnnotationPlaneToLocal(want.label, want.label.insX, want.label.insY);
  CHECK(got.x + ox == Catch::Approx(exp.x + 1000.0).margin(1e-3));
  CHECK(got.y + oy == Catch::Approx(exp.y + 2000.0).margin(1e-3));
  CHECK(got.z == Catch::Approx(exp.z).margin(1e-3));
  CHECK(std::remainder(static_cast<double>(back.label.rotationRad - want.label.rotationRad), 2.0 * 3.14159265358979323846) ==
        Catch::Approx(0.0).margin(1e-4));
  // At its own size and frame, though it reads along Z.
  CHECK(back.labelWidthWorld == Catch::Approx(want.labelWidthWorld).margin(1e-4));
  CHECK(back.labelHeightWorld == Catch::Approx(want.labelHeightWorld).margin(1e-4));
  CHECK(CadMtextFrameWidth(back.label) == Catch::Approx(CadMtextFrameWidth(want.label)).margin(1e-4));
  CHECK(CadMtextFrameHeight(back.label) == Catch::Approx(CadMtextFrameHeight(want.label)).margin(1e-4));
}
}  // namespace

TEST_CASE("DWG and the document file keep a tilted multileader's label in its plane (issue #1700)",
          "[dwg][gs][mleader][issue1700]") {
  // (DXF has no multileader writer yet, tilted or not.)
  const CadMultileader want = TiltedMultileader();
  for (const int format : {0, 2}) {
    INFO((format == 0 ? "DWG" : format == 1 ? "DXF" : ".gs"));
    ScratchDir dir(format == 0 ? "dwg-mleader-tilted" : format == 1 ? "dxf-mleader-tilted" : "gs-mleader-tilted");
    AppCommandState st;
    st.drawing.modelUnitsPerPlottedInch = 1.f;
    st.drawing.worldDocumentOriginX = 1000.0;
    st.drawing.worldDocumentOriginY = 2000.0;
    st.drawing.cadMultileaders.push_back(want);
    st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
    std::vector<std::string> log;
    AppCommandState in;
    in.drawing.modelUnitsPerPlottedInch = 1.f;
    in.drawing.worldDocumentOriginX = 1000.0;
    in.drawing.worldDocumentOriginY = 2000.0;
    if (format == 2) {
      REQUIRE(LoadGoSurveyFromJsonUtf8(in, SerializeGoSurveyJson(st), log));
    } else {
      const auto p = (dir.path / (format == 0 ? "m.dwg" : "m.dxf")).string();
      REQUIRE((format == 0 ? ExportDwgFile(st, p.c_str(), log) : ExportDxfFile(st, p.c_str(), log)));
      if (format == 0)
        StripGosurveyDwgTrailer(p);  // read the DWG entities, not GoSurvey's own payload
      REQUIRE((format == 0 ? ImportDwgFile(in, p.c_str(), log) : ImportDxfFile(in, p.c_str(), log)));
    }
    REQUIRE(in.drawing.cadMultileaders.size() == 1);
    CheckTiltedMultileaderBack(in.drawing.cadMultileaders[0], want, in.drawing.worldDocumentOriginX,
                               in.drawing.worldDocumentOriginY);
  }
}

TEST_CASE("A tilted multileader is picked by its label where it stands, and STRETCH moves it in its plane (issue #1700)",
          "[pick][mleader][issue1700]") {
  CadMultileader ml = TiltedMultileader();
  // Edge-on in plan: the label is a sliver along x = 0 (y 13.91..14.09), picked by its outline.
  double d2 = 0.0;
  CHECK(GoSurvey::Document::CadMultileaderHit(ml, 0.001, 14.05, 0.01f, &d2));
  CHECK_FALSE(GoSurvey::Document::CadMultileaderHit(ml, 0.5, 14.05, 0.01f, &d2));
  // Its plan box spans where it stands, not its plane coordinates.
  float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
  CadMultileaderLocalBox(ml, &mnX, &mnY, &mxX, &mxY);
  CHECK(mnX == Catch::Approx(0.f).margin(1e-3));
  CHECK(mxX == Catch::Approx(0.f).margin(1e-3));
  CHECK(mxY == Catch::Approx(14.09f).margin(1e-3));

  // STRETCH with the landing inside moves the label with it, along the world delta.
  const ray3d::Vec3 before = CadAnnotationPlaneToLocal(ml.label, ml.label.insX, ml.label.insY);
  {
    CadDrawingEntityStore store;
    store.cadMultileaders.push_back(ml);
    store.cadMultileaderAttrs.push_back(EntityAttributes{});
    GoSurvey::Document::StretchWindow w;
    w.contains = [](const ray3d::Vec3& p) { return p.z < -18.0; };  // the landing (0,14,-19), not the tip
    w.delta = {2.0, 0.0, -1.0};
    REQUIRE(GoSurvey::Document::StretchEntity(store, {GoSurvey::Document::EntityKind::Multileader, 0}, w));
    const CadAnnotation& l = store.cadMultileaders[0].label;
    const ray3d::Vec3 after = CadAnnotationPlaneToLocal(l, l.insX, l.insY);
    CHECK(after.x == Catch::Approx(before.x + 2.0).margin(1e-4));
    CHECK(after.y == Catch::Approx(before.y).margin(1e-4));
    CHECK(after.z == Catch::Approx(before.z - 1.0).margin(1e-4));
    CHECK(store.cadMultileaders[0].pathXyz[0] == Catch::Approx(ml.pathXyz[0]));  // the tip stays
  }
  // A move (CadMultileaderTranslate) carries the label the same way.
  {
    CadMultileader moved = ml;
    CadMultileaderTranslate(&moved, 0.0, 3.0, 4.0);
    const ray3d::Vec3 after = CadAnnotationPlaneToLocal(moved.label, moved.label.insX, moved.label.insY);
    CHECK(after.x == Catch::Approx(before.x).margin(1e-4));
    CHECK(after.y == Catch::Approx(before.y + 3.0).margin(1e-4));
    CHECK(after.z == Catch::Approx(before.z + 4.0).margin(1e-4));
  }
  // A sheet is flat: pasted onto one, the label lies where it shows from above.
  CadAnnotation flat = ml.label;
  CadAnnotationFlattenToPlan(flat);
  CHECK_FALSE(CadAnnotationTilted(flat));
}

TEST_CASE("A multileader label turned 90 degrees in plan is picked and bounded along its frame (issue #1700)",
          "[pick][mleader][issue1700]") {
  // A 4 x 0.5 label at (10,10), top-left attachment, reading along +Y: it spans x 10..10.5 and
  // y 10..14 in plan (its frame), not the stored box read as x 10..14.
  CadMultileader ml;
  ml.pathXyz = {0.f, 0.f, 0.f, 10.f, 10.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.mtextAttach = 1;
  ml.label.insX = 10.f;
  ml.label.insY = 10.f;
  ml.label.rotationRad = static_cast<float>(3.14159265358979323846 / 2.0);
  CadMtextPlaceFrame(ml.label, 4.f, 0.5f);
  float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
  CadMultileaderLabelPlanBox(ml, &mnX, &mnY, &mxX, &mxY);
  CHECK(mnX == Catch::Approx(10.f).margin(1e-4));
  CHECK(mxX == Catch::Approx(10.5f).margin(1e-4));
  CHECK(mnY == Catch::Approx(10.f).margin(1e-4));
  CHECK(mxY == Catch::Approx(14.f).margin(1e-4));
  double d2 = 0.0;
  CHECK(GoSurvey::Document::CadMultileaderHit(ml, 10.25, 13.0, 0.01f, &d2));        // on the label
  CHECK_FALSE(GoSurvey::Document::CadMultileaderHit(ml, 13.0, 10.25, 0.01f, &d2));  // empty space
}

TEST_CASE("A tilted table keeps its plane in the document file, writes its grid in 3D to DWG, and keeps CONVERT out (issue #1700)",
          "[gs][dwg][table][issue1700]") {
  CadTable t;
  t.insX = 16.f;
  t.insY = 12.f;
  t.width = 5.f;
  t.height = 2.f;
  t.cols = 2;
  t.cells = {"A", "B"};
  CadDrawingEntityStore store;
  store.cadTables.push_back(t);
  store.cadTableAttrs.push_back(EntityAttributes{});
  REQUIRE(GoSurvey::Document::TransformEntity(
      store, {GoSurvey::Document::EntityKind::Table, 0},
      GoSurvey::Document::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, 3.14159265358979323846 / 2.0)));
  const CadTable tilted = store.cadTables[0];

  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  st.drawing.cadTables.push_back(tilted);
  st.drawing.cadTableAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  AppCommandState in;
  REQUIRE(LoadGoSurveyFromJsonUtf8(in, SerializeGoSurveyJson(st), log));
  REQUIRE(in.drawing.cadTables.size() == 1);
  CHECK(in.drawing.cadTables[0].nx == Catch::Approx(1.f));
  const ray3d::Vec3 at = CadTableLocalToPoint3(in.drawing.cadTables[0], 0.f, 0.f);
  CHECK(at.x == Catch::Approx(0.0).margin(1e-4));
  CHECK(at.z == Catch::Approx(-16.0).margin(1e-4));

  // DWG has no TABLE writer: its grid goes out as LINEs, here standing in the plane x = 0.
  ScratchDir dir("dwg-table-tilted");
  const auto p = (dir.path / "t.dwg").string();
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int lines = 0, inPlane = 0;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object& o = dwg.object[i];
    if (o.fixedtype != DWG_TYPE_LINE || o.tio.entity == nullptr || o.tio.entity->tio.LINE == nullptr)
      continue;
    ++lines;
    const Dwg_Entity_LINE* l = o.tio.entity->tio.LINE;
    if (std::fabs(l->start.x) < 1e-4 && std::fabs(l->end.x) < 1e-4 && l->start.z <= 1e-4 && l->end.z <= 1e-4)
      ++inPlane;
  }
  dwg_free(&dwg);
  CHECK(lines > 0);
  CHECK(inPlane == lines);

  // CONVERT moves plan coordinates, so a tilted table keeps it out; a sheet lays it flat.
  const std::vector<std::string> kinds = UnconvertibleKinds(st, false);
  CHECK(std::find(kinds.begin(), kinds.end(), "1 table in a tilted plane") != kinds.end());
  CadTable flat = tilted;
  CadTableFlattenToPlan(flat);
  CHECK_FALSE(CadTableTilted(flat));
  CHECK(flat.insX == Catch::Approx(0.f).margin(1e-4));
  CHECK(flat.insY == Catch::Approx(12.f).margin(1e-4));

  // Facing down (MIRROR3D across XY): laid flat, its body stays on the side it shows from above.
  CadDrawingEntityStore down;
  down.cadTables.push_back(t);
  down.cadTableAttrs.push_back(EntityAttributes{});
  REQUIRE(GoSurvey::Document::TransformEntity(
      down, {GoSurvey::Document::EntityKind::Table, 0},
      GoSurvey::Document::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, {0, 0, 1})));
  CadTable facingDown = down.cadTables[0];
  const ray3d::Vec3 before0 = CadTableLocalToPoint3(facingDown, 0.f, 0.f);
  const ray3d::Vec3 beforeBody = CadTableLocalToPoint3(facingDown, 0.f, 1.f);
  const ray3d::Vec3 beforeEdge = CadTableLocalToPoint3(facingDown, 1.f, 0.f);
  CadTableFlattenToPlan(facingDown);
  CHECK_FALSE(CadTableTilted(facingDown));
  const ray3d::Vec3 after0 = CadTableLocalToPoint3(facingDown, 0.f, 0.f);
  const ray3d::Vec3 afterBody = CadTableLocalToPoint3(facingDown, 0.f, 1.f);
  const ray3d::Vec3 afterEdge = CadTableLocalToPoint3(facingDown, 1.f, 0.f);
  CHECK(after0.x == Catch::Approx(before0.x).margin(1e-4));
  CHECK(after0.y == Catch::Approx(before0.y).margin(1e-4));
  CHECK(afterBody.x - after0.x == Catch::Approx(beforeBody.x - before0.x).margin(1e-4));
  CHECK(afterBody.y - after0.y == Catch::Approx(beforeBody.y - before0.y).margin(1e-4));
  CHECK(afterEdge.x - after0.x == Catch::Approx(beforeEdge.x - before0.x).margin(1e-4));
  CHECK(afterEdge.y - after0.y == Catch::Approx(beforeEdge.y - before0.y).margin(1e-4));
}

TEST_CASE("DWG and the document file keep a tilted linear, aligned and angular dimension in its plane (issue #1700)",
          "[dwg][gs][dimension][issue1700]") {
  for (const CadAnnotation::Kind kind :
       {CadAnnotation::Kind::DimLinear, CadAnnotation::Kind::DimAligned, CadAnnotation::Kind::DimAngular}) {
    CadAnnotation d;
    d.kind = kind;
    d.dimExt1X = 16.0;
    d.dimExt1Y = 12.0;
    d.dimExt2X = 20.0;
    d.dimExt2Y = 12.0;
    if (kind == CadAnnotation::Kind::DimAngular) {  // a right angle at (16,10)
      d.dimAngVertexX = 16.0;
      d.dimAngVertexY = 10.0;
      d.dimExt1X = 20.0;
      d.dimExt1Y = 10.0;
      d.dimExt2X = 16.0;
      d.dimExt2Y = 14.0;
    }
    d.dimSignedOffset = 2.0;
    d.insX = 18.f;
    d.insY = 14.f;
    d.plottedHeightInches = 0.1f;
    CadDrawingEntityStore store;
    store.cadAnnotations.push_back(d);
    store.cadAnnotationAttrs.push_back(EntityAttributes{});
    REQUIRE(GoSurvey::Document::TransformEntity(
        store, {GoSurvey::Document::EntityKind::Annotation, 0},
        GoSurvey::Document::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, 3.14159265358979323846 / 2.0)));
    const CadAnnotation want = store.cadAnnotations[0];
    REQUIRE(CadAnnotationTilted(want));
    for (const bool dwg : {true, false}) {
      INFO((kind == CadAnnotation::Kind::DimLinear ? "linear " : kind == CadAnnotation::Kind::DimAligned ? "aligned " : "angular ")
           << (dwg ? "DWG" : ".gs"));
      AppCommandState st;
      st.drawing.modelUnitsPerPlottedInch = 1.f;
      st.drawing.worldDocumentOriginX = 1000.0;
      st.drawing.worldDocumentOriginY = 2000.0;
      st.drawing.cadAnnotations.push_back(want);
      st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
      std::vector<std::string> log;
      AppCommandState in;
      in.drawing.modelUnitsPerPlottedInch = 1.f;
      in.drawing.worldDocumentOriginX = 1000.0;
      in.drawing.worldDocumentOriginY = 2000.0;
      if (dwg) {
        ScratchDir dir("dwg-dim-tilted");
        const auto p = (dir.path / "d.dwg").string();
        REQUIRE(ExportDwgFile(st, p.c_str(), log));
        StripGosurveyDwgTrailer(p);  // read the DIMENSION entity, not GoSurvey's own payload
        REQUIRE(ImportDwgFile(in, p.c_str(), log));
      } else {
        REQUIRE(LoadGoSurveyFromJsonUtf8(in, SerializeGoSurveyJson(st), log));
      }
      REQUIRE(in.drawing.cadAnnotations.size() == 1);
      const CadAnnotation& back = in.drawing.cadAnnotations[0];
      CHECK(back.kind == kind);
      REQUIRE(CadAnnotationTilted(back));
      CHECK(back.nx == Catch::Approx(1.f).margin(1e-5));
      for (const int e : {1, 2}) {
        const ray3d::Vec3 got = CadAnnotationPlaneToLocal(back, e == 1 ? back.dimExt1X : back.dimExt2X,
                                                          e == 1 ? back.dimExt1Y : back.dimExt2Y);
        const ray3d::Vec3 exp = CadAnnotationPlaneToLocal(want, e == 1 ? want.dimExt1X : want.dimExt2X,
                                                          e == 1 ? want.dimExt1Y : want.dimExt2Y);
        // In world coordinates: a DWG read sets its own document origin.
        CHECK(got.x + in.drawing.worldDocumentOriginX == Catch::Approx(exp.x + 1000.0).margin(1e-3));
        CHECK(got.y + in.drawing.worldDocumentOriginY == Catch::Approx(exp.y + 2000.0).margin(1e-3));
        CHECK(got.z == Catch::Approx(exp.z).margin(1e-4));
      }
      CHECK(back.dimSignedOffset == Catch::Approx(want.dimSignedOffset).margin(1e-4));
      if (kind == CadAnnotation::Kind::DimAngular) {  // its vertex (group 15) through the plane too
        const ray3d::Vec3 gv = CadAnnotationPlaneToLocal(back, back.dimAngVertexX, back.dimAngVertexY);
        const ray3d::Vec3 ev = CadAnnotationPlaneToLocal(want, want.dimAngVertexX, want.dimAngVertexY);
        CHECK(gv.x + in.drawing.worldDocumentOriginX == Catch::Approx(ev.x + 1000.0).margin(1e-3));
        CHECK(gv.y + in.drawing.worldDocumentOriginY == Catch::Approx(ev.y + 2000.0).margin(1e-3));
        CHECK(gv.z == Catch::Approx(ev.z).margin(1e-4));
      }
      if (kind == CadAnnotation::Kind::DimLinear)
        CHECK(std::remainder(back.dimLinearRotationRad - want.dimLinearRotationRad, 2.0 * 3.14159265358979323846) ==
              Catch::Approx(0.0).margin(1e-4));
    }
  }
}

TEST_CASE("A dimension standing upright is picked in plan by its extension line, not only its label (issue #1700)",
          "[pick][dimension][issue1700]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  CadAnnotation d;
  d.kind = CadAnnotation::Kind::DimLinear;
  d.dimExt1X = 16.0;
  d.dimExt1Y = 12.0;
  d.dimExt2X = 20.0;
  d.dimExt2Y = 12.0;
  d.dimSignedOffset = 2.0;
  d.insX = 18.f;
  d.insY = 14.f;
  d.plottedHeightInches = 0.1f;
  CadDrawingEntityStore store;
  store.cadAnnotations.push_back(d);
  store.cadAnnotationAttrs.push_back(EntityAttributes{});
  REQUIRE(GoSurvey::Document::TransformEntity(
      store, {GoSurvey::Document::EntityKind::Annotation, 0},
      GoSurvey::Document::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, 3.14159265358979323846 / 2.0)));
  st.drawing.cadAnnotations = store.cadAnnotations;
  st.drawing.cadAnnotationAttrs = store.cadAnnotationAttrs;
  // It stands in the plane x = 0: its first extension line runs (0,12,-16) to (0,14,-16), a sliver in plan.
  CHECK(PickCadAnnotationAt(0.001f, 12.6f, st, 1.f, 1000.f) == 0);
  CHECK(PickCadAnnotationAt(0.5f, 12.6f, st, 1.f, 1000.f) == -1);
}

TEST_CASE("Moving the document origin moves every kind of object with it (issue #1700)", "[issue1700]") {
  AppCommandState st;
  const double dx = -1234.5, dy = 987.25;
  const CadMultileader flat = [] {
    CadMultileader m;
    m.pathXyz = {16.f, 12.f, 1.f, 19.f, 14.f, 2.f};
    m.extraLeaderPaths = {{1.f, 2.f, 3.f, 19.f, 14.f, 2.f}};
    m.label.kind = CadAnnotation::Kind::Mtext;
    m.label.insX = 19.f;
    m.label.insY = 14.f;
    CadMtextPlaceFrame(m.label, 3.f, 1.f);
    return m;
  }();
  st.drawing.cadMultileaders = {flat, TiltedMultileader()};
  st.drawing.cadMultileaderAttrs.resize(2);
  CadSpline sp;
  sp.degree = 1;
  sp.knots = {0, 0, 1, 1};
  sp.ctrl = {{1, 2, 3}, {4, 5, 6}};
  st.drawing.cadSplines = {sp};
  st.drawing.cadSplineAttrs.resize(1);
  st.drawing.cadPoints.push_back(CadPoint{7.0, 8.0, 9.0});
  st.drawing.cadPointAttrs.resize(1);
  CadBlockRef ref;
  ref.defName = "B";
  ref.xf.x = 3;
  ref.xf.y = 4;
  ref.xf.z = 5;
  st.drawing.cadBlockRefs = {ref};
  st.drawing.cadBlockRefAttrs.resize(1);
  CadPositionMarker pm;
  pm.x = 10.0;
  pm.y = 20.0;
  st.drawing.cadPositionMarkers = {pm};
  st.drawing.cadPositionMarkerAttrs.resize(1);
  PdfAttachment att;
  att.insertX = 5.f;
  att.insertY = 6.f;
  st.drawing.pdfAttachments.push_back(att);
  auto cloud = std::make_shared<CadPointCloud>();
  cloud->placement.origin[0] = 100.0;
  cloud->placement.origin[1] = 200.0;
  cloud->pointsXyz = {1.0, 2.0, 3.0};
  st.drawing.cadPointClouds.push_back(cloud);
  const ray3d::Vec3 label = CadAnnotationPlaneToLocal(st.drawing.cadMultileaders[1].label, st.drawing.cadMultileaders[1].label.insX,
                                                      st.drawing.cadMultileaders[1].label.insY);
  const float tiltedTipX = st.drawing.cadMultileaders[1].pathXyz[0];

  CadCoord::ShiftAllStorageBy(st, dx, dy);

  const CadMultileader& m = st.drawing.cadMultileaders[0];
  CHECK(m.pathXyz[0] == Catch::Approx(16.0 + dx));
  CHECK(m.pathXyz[4] == Catch::Approx(14.0 + dy));
  CHECK(m.pathXyz[5] == 2.f);  // elevations never carry the origin
  CHECK(m.extraLeaderPaths[0][1] == Catch::Approx(2.0 + dy));
  CHECK(m.label.insX == Catch::Approx(19.0 + dx));
  CHECK(CadMtextFrameWidth(m.label) == Catch::Approx(3.f));
  const CadMultileader& tm = st.drawing.cadMultileaders[1];
  const ray3d::Vec3 moved = CadAnnotationPlaneToLocal(tm.label, tm.label.insX, tm.label.insY);
  CHECK(moved.x == Catch::Approx(label.x + dx).margin(1e-3));
  CHECK(moved.y == Catch::Approx(label.y + dy).margin(1e-3));
  CHECK(moved.z == Catch::Approx(label.z).margin(1e-3));
  CHECK(tm.pathXyz[0] == Catch::Approx(tiltedTipX + dx).margin(1e-3));
  CHECK(st.drawing.cadSplines[0].ctrl[1].x == Catch::Approx(4.0 + dx));
  CHECK(st.drawing.cadSplines[0].ctrl[1].z == Catch::Approx(6.0));
  CHECK(st.drawing.cadPoints[0].y == Catch::Approx(8.0 + dy));
  CHECK(st.drawing.cadBlockRefs[0].xf.x == Catch::Approx(3.0 + dx));
  CHECK(st.drawing.cadBlockRefs[0].xf.z == Catch::Approx(5.0));
  CHECK(st.drawing.cadPositionMarkers[0].x == Catch::Approx(10.0 + dx));
  CHECK(st.drawing.pdfAttachments[0].insertX == Catch::Approx(5.0 + dx));
  CHECK(st.drawing.cadPointClouds[0]->placement.origin[1] == Catch::Approx(200.0 + dy));
  CHECK(st.drawing.cadPointClouds[0]->pointsXyz[0] == Catch::Approx(1.0 + dx));
  CHECK(cloud->pointsXyz[0] == 1.0);  // the shared cloud itself is untouched
}

TEST_CASE("A tilted multileader's arrowhead lies in its plane (issue #1700)", "[mleader][issue1700]") {
  // Flat, then turned by ROTATE3D Y 90: the arrowhead turns with the leader, point for point.
  CadMultileader flat;
  flat.pathXyz = {16.f, 12.f, 0.f, 19.f, 14.f, 0.f};
  flat.label.kind = CadAnnotation::Kind::Mtext;
  const CadLeaderArrowHead f = CadMultileaderArrow(flat, flat.pathXyz, 0.5f);
  REQUIRE(f.valid);
  const CadMultileader tilted = TiltedMultileader();
  const CadLeaderArrowHead t = CadMultileaderArrow(tilted, tilted.pathXyz, 0.5f);
  REQUIRE(t.valid);
  const auto turned = [](float x, float y, float z) { return ray3d::Vec3{z, y, -x}; };
  const ray3d::Vec3 b1 = turned(f.b1x, f.b1y, f.b1z), b2 = turned(f.b2x, f.b2y, f.b2z), tip = turned(f.tipX, f.tipY, f.tipZ);
  CHECK(t.tipZ == Catch::Approx(tip.z).margin(1e-4));
  CHECK(t.b1x == Catch::Approx(b1.x).margin(1e-4));
  CHECK(t.b1y == Catch::Approx(b1.y).margin(1e-4));
  CHECK(t.b1z == Catch::Approx(b1.z).margin(1e-4));
  CHECK(t.b2x == Catch::Approx(b2.x).margin(1e-4));
  CHECK(t.b2y == Catch::Approx(b2.y).margin(1e-4));
  CHECK(t.b2z == Catch::Approx(b2.z).margin(1e-4));
  // A leader standing straight up, a point in plan, still has an arrowhead.
  CadMultileader up = tilted;
  up.pathXyz = {0.f, 12.f, -16.f, 0.f, 12.f, -19.f};
  CHECK(CadMultileaderArrow(up, up.pathXyz, 0.5f).valid);
}

TEST_CASE("A table whose rows run up writes each cell's text inside its cell to DWG and DXF (issue #1700)",
          "[dwg][dxf][table][issue1700]") {
  for (const double deg : {0.0, 60.0}) {
    INFO("rotation " << deg);
    AppCommandState st;
    st.drawing.modelUnitsPerPlottedInch = 1.f;
    CadTable t;
    t.insX = 10.f;
    t.insY = 20.f;
    t.width = 8.f;
    t.height = 4.f;
    t.cols = 2;
    t.cells = {"AA", "BB", "CC", "DD"};
    t.plottedHeightInches = 0.5f;
    t.rotationRad = static_cast<float>(deg * 3.14159265358979323846 / 180.0);
    t.localYFlipped = true;
    st.drawing.cadTables.push_back(t);
    st.drawing.cadTableAttrs.push_back(EntityAttributes{});
    std::vector<std::string> log;
    ScratchDir dir("table-up");
    for (const bool dwg : {true, false}) {
      INFO((dwg ? "DWG" : "DXF"));
      const auto p = (dir.path / (dwg ? "t.dwg" : "t.dxf")).string();
      REQUIRE((dwg ? ExportDwgFile(st, p.c_str(), log) : ExportDxfFile(st, p.c_str(), log)));
      if (dwg)
        StripGosurveyDwgTrailer(p);
      AppCommandState in;
      in.drawing.modelUnitsPerPlottedInch = 1.f;
      REQUIRE((dwg ? ImportDwgFile(in, p.c_str(), log) : ImportDxfFile(in, p.c_str(), log)));
      int seen = 0;
      for (const CadAnnotation& a : in.drawing.cadAnnotations) {
        const auto it = std::find(t.cells.begin(), t.cells.end(), a.text);
        if (it == t.cells.end())
          continue;
        ++seen;
        const CadTableCellRect r = CadTableLocalCellRect(t, static_cast<int>(it - t.cells.begin()));
        // The middle of the text's height just inside its start, in the table's own coordinates.
        const double along = 0.05, up = a.kind == CadAnnotation::Kind::Text ? 0.25 : -0.25;
        const double cs = std::cos(a.rotationRad), sn = std::sin(a.rotationRad);
        const double wx = a.insX + in.drawing.worldDocumentOriginX + along * cs - up * sn;
        const double wy = a.insY + in.drawing.worldDocumentOriginY + along * sn + up * cs;
        float lx = 0.f, ly = 0.f;
        CadTableWorldToLocal(t, static_cast<float>(wx), static_cast<float>(wy), &lx, &ly);
        INFO(a.text << " at " << lx << "," << ly << " cell " << r.x0 << ".." << r.x1 << " " << r.y0 << ".." << r.y1);
        CHECK(lx > r.x0);
        CHECK(lx < r.x1);
        CHECK(ly > r.y0);
        CHECK(ly < r.y1);
        CHECK(ly > 0.5f * (r.y0 + r.y1));  // in its upper half on the page
      }
      CHECK(seen == 4);
    }
  }
}

TEST_CASE("A tilted text lands flat on a sheet and keeps CONVERT out (issue #1700)", "[paste][convert][issue1700]") {
  CadAnnotation t = TiltedText(CadAnnotation::Kind::Text);
  CadAnnotationFlattenToPlan(t);
  CHECK_FALSE(CadAnnotationTilted(t));
  CHECK(t.insX == Catch::Approx(16.f));
  CHECK(t.insY == Catch::Approx(10.3923f).margin(1e-3));  // where it stands, seen from above
  CHECK(t.insZ == Catch::Approx(6.f).margin(1e-3));
  CHECK(t.rotationRad == Catch::Approx(0.f).margin(1e-6));  // its baseline shows along +X

  AppCommandState st;
  st.drawing.cadAnnotations.push_back(TiltedText(CadAnnotation::Kind::Mtext));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  const std::vector<std::string> kinds = UnconvertibleKinds(st, false);
  CHECK(std::find(kinds.begin(), kinds.end(), "1 annotation in a tilted plane") != kinds.end());
}

namespace {
// TEXT and MTEXT made in a UCS turned 60 about X, blocked with base (1,2,3) in AutoCAD 2025: its groups.
CadBlockDefinition TiltedTextBlock() {
  CadBlockDefinition def;
  def.name = "TILTBLK";
  CadAnnotation t;
  t.kind = CadAnnotation::Kind::Text;
  t.text = "TXT";
  t.fontFamily = "Arial";
  t.nx = 0.f;
  t.ny = -0.8660254f;
  t.nz = 0.5f;
  t.insX = 15.f;
  t.insY = 8.40192f;
  t.insZ = 0.23205f;
  t.rotationRad = 0.5235988f;
  t.plottedHeightInches = 1.f;
  CadAnnotation m = t;
  m.kind = CadAnnotation::Kind::Mtext;
  m.text = "MTX";
  m.mtextAttach = 5;
  const ucs::Point2D at = CadAnnotationLocalToPlane(m, {19.0, 1.0, 2.19615});
  m.insX = static_cast<float>(at.x);
  m.insY = static_cast<float>(at.y);
  m.insZ = static_cast<float>(ray3d::Dot({19.0, 1.0, 2.19615}, CadAnnotationPlaneAxes(m).zAxis));
  m.rotationRad = 0.3490659f;
  CadMtextPlaceFrame(m, 8.f, 1.f);
  def.content.cadAnnotations = {t, m};
  def.content.cadAnnotationAttrs.resize(2);
  return def;
}

void CheckTiltedTextBlock(const CadBlockDefinition& def) {
  REQUIRE(def.content.cadAnnotations.size() == 2);
  for (const CadAnnotation& a : def.content.cadAnnotations) {
    CHECK(a.nx == Catch::Approx(0.f).margin(1e-5));
    CHECK(a.ny == Catch::Approx(-0.8660254f).margin(1e-4));
    CHECK(a.nz == Catch::Approx(0.5f).margin(1e-4));
    const ray3d::Vec3 q = CadAnnotationPlaneToLocal(a, a.insX, a.insY);
    if (a.kind == CadAnnotation::Kind::Text) {
      CHECK(a.insX == Catch::Approx(15.f).margin(1e-3));
      CHECK(a.insY == Catch::Approx(8.40192f).margin(1e-3));
      CHECK(a.insZ == Catch::Approx(0.23205f).margin(1e-3));
      CHECK(a.rotationRad == Catch::Approx(0.5235988f).margin(1e-4));
    } else {
      CHECK(a.mtextAttach == 5);
      CHECK(q.x == Catch::Approx(19.0).margin(1e-3));
      CHECK(q.y == Catch::Approx(1.0).margin(1e-3));
      CHECK(q.z == Catch::Approx(2.19615).margin(1e-3));
      CHECK(a.rotationRad == Catch::Approx(0.3490659f).margin(1e-4));
      CHECK(CadMtextFrameWidth(a) == Catch::Approx(8.f).margin(1e-3));
    }
  }
}
}  // namespace

TEST_CASE("Tilted text in a block definition round-trips through DWG and DXF (issue #1700)", "[dwg][dxf][block][issue1700]") {
  for (const bool dxf : {false, true}) {
    INFO((dxf ? "DXF" : "DWG"));
    ScratchDir dir(dxf ? "tiltblk-dxf" : "tiltblk-dwg");
    const std::string path = (dir.path / (dxf ? "b.dxf" : "b.dwg")).string();
    AppCommandState st;
    st.drawing.modelUnitsPerPlottedInch = 1.f;
    st.drawing.blockDefs.push_back(TiltedTextBlock());
    CadBlockRef ref;
    ref.defName = "TILTBLK";
    st.drawing.cadBlockRefs.push_back(ref);
    st.drawing.cadBlockRefAttrs.resize(1);
    std::vector<std::string> log;
    REQUIRE((dxf ? ExportDxfFile(st, path.c_str(), log) : ExportDwgFile(st, path.c_str(), log)));
    AppCommandState in;
    in.drawing.modelUnitsPerPlottedInch = 1.f;
    REQUIRE((dxf ? ImportDxfFile(in, path.c_str(), log) : ImportDwgFile(in, path.c_str(), log)));
    const int di = CadBlockFindDef(in.drawing.blockDefs, "TILTBLK");
    REQUIRE(di >= 0);
    CheckTiltedTextBlock(in.drawing.blockDefs[static_cast<std::size_t>(di)]);
  }
}

TEST_CASE("Tilted text in an insert stands where AutoCAD 2025 explodes it (issue #1700)", "[block][issue1700]") {
  CadBlockRef ref;
  ref.defName = "TILTBLK";
  ref.xf.x = 50.0;
  ref.xf.y = 20.0;
  ref.xf.z = 5.0;
  ref.xf.sx = ref.xf.sy = ref.xf.sz = 2.f;
  ref.xf.rotZ = 30.0 * 3.14159265358979323846 / 180.0;
  const std::vector<CadBlockDefinition> defs{TiltedTextBlock()};
  std::vector<CadAnnotation> out;
  CadBlockCollectWorldAnnotations(defs, ref, &out);
  REQUIRE(out.size() == 2);
  for (const CadAnnotation& a : out) {
    CHECK(a.nx == Catch::Approx(0.43301f).margin(1e-4));
    CHECK(a.ny == Catch::Approx(-0.75f).margin(1e-4));
    CHECK(a.nz == Catch::Approx(0.5f).margin(1e-4));
    CHECK(a.plottedHeightInches == Catch::Approx(2.f).margin(1e-4));
    if (a.kind == CadAnnotation::Kind::Text) {
      CHECK(a.insX == Catch::Approx(83.30127f).margin(1e-3));
      CHECK(a.insY == Catch::Approx(17.29423f).margin(1e-3));
      CHECK(a.insZ == Catch::Approx(9.61474f).margin(1e-3));
      CHECK(a.rotationRad == Catch::Approx(0.5236f).margin(1e-4));
    } else {
      const ray3d::Vec3 q = CadAnnotationPlaneToLocal(a, a.insX, a.insY);
      CHECK(q.x == Catch::Approx(81.90897).margin(1e-3));
      CHECK(q.y == Catch::Approx(40.73205).margin(1e-3));
      CHECK(q.z == Catch::Approx(9.39230).margin(1e-3));
      CHECK(a.rotationRad == Catch::Approx(0.34907f).margin(1e-4));
      CHECK(CadMtextFrameWidth(a) == Catch::Approx(16.f).margin(1e-3));
    }
  }
}

TEST_CASE("An insert turned out of plan carries its text with it, and back (issue #1700)", "[block][issue1700]") {
  CadBlockDefinition def;
  def.name = "B";
  CadAnnotation t;
  t.kind = CadAnnotation::Kind::Text;
  t.text = "T";
  t.insX = 4.f;
  t.insY = 2.f;
  t.plottedHeightInches = 1.f;
  def.content.cadAnnotations = {t};
  def.content.cadAnnotationAttrs.resize(1);
  CadBlockRef ref;
  ref.defName = "B";
  ref.xf.rotX = 1.5707964f;
  std::vector<CadAnnotation> out;
  CadBlockCollectWorldAnnotations({def}, ref, &out);
  REQUIRE(out.size() == 1);
  CHECK(out[0].ny == Catch::Approx(-1.f).margin(1e-5));
  const ray3d::Vec3 q = CadAnnotationPlaneToLocal(out[0], out[0].insX, out[0].insY);
  CHECK(q.x == Catch::Approx(4.0).margin(1e-5));
  CHECK(q.y == Catch::Approx(0.0).margin(1e-5));
  CHECK(q.z == Catch::Approx(2.0).margin(1e-5));
  // An attribute stands with the text beside it.
  CadBlockAttrDef attribute;
  attribute.tag = "TAG";
  attribute.defaultValue = "V";
  attribute.localX = 4.f;
  attribute.localY = 2.f;
  attribute.height = 1.f;
  CadBlockDefinition withAttribute = def;
  withAttribute.attrDefs.push_back(attribute);
  std::vector<CadAnnotation> pair;
  CadBlockCollectWorldAnnotations({withAttribute}, ref, &pair);
  REQUIRE(pair.size() == 2);
  CHECK(pair[1].text == "V");
  CHECK(pair[1].ny == Catch::Approx(pair[0].ny));
  CHECK(pair[1].insX == Catch::Approx(pair[0].insX).margin(1e-5));
  CHECK(pair[1].insY == Catch::Approx(pair[0].insY).margin(1e-5));
  // A block whose text stands upright, laid down by its insert: text in plan again, exactly.
  def.content.cadAnnotations = {out[0]};
  ref.xf.rotX = -1.5707964f;
  std::vector<CadAnnotation> flat;
  CadBlockCollectWorldAnnotations({def}, ref, &flat);
  REQUIRE(flat.size() == 1);
  CHECK_FALSE(CadAnnotationTilted(flat[0]));
  CHECK(flat[0].insX == Catch::Approx(4.f).margin(1e-5));
  CHECK(flat[0].insY == Catch::Approx(2.f).margin(1e-5));
}

TEST_CASE("The cursor is met in a tilted annotation's own plane (issue #1700)", "[grips][issue1700]") {
  const CadAnnotation t = TiltedText(CadAnnotation::Kind::Mtext);
  const ray3d::Vec3 want = CadAnnotationPlaneToLocal(t, 7.0, 3.0);
  ray3d::Ray ray;
  ray.dir = {0.2, 0.5, -1.0};
  ray.origin = ray3d::Sub(want, ray3d::Scale(ray.dir, 40.0));
  double x = 0.0, y = 0.0;
  REQUIRE(CadAnnotationRayInPlane(t, ray, &x, &y));
  CHECK(x == Catch::Approx(7.0).margin(1e-6));
  CHECK(y == Catch::Approx(3.0).margin(1e-6));
  ray.dir = CadAnnotationPlaneAxes(t).xAxis;  // edge-on
  CHECK_FALSE(CadAnnotationRayInPlane(t, ray, &x, &y));
  // An annotation table has no plane of its own: its grips are its box's, on the datum.
  CadAnnotation table = t;
  table.kind = CadAnnotation::Kind::Table;
  CHECK_FALSE(CadAnnotationTilted(table));
}

TEST_CASE("CONVERT keeps a plan hatch's pattern angle in AutoCAD's (-180, 180] (issue #1700)", "[convert][issue1700]") {
  AppCommandState st;
  CadFilledRegion flat = SquareHatchRegion(0.f, 0.f, 12.f);
  flat.patternName = "ANSI31";
  flat.patternAngleDeg = 15.f;
  st.drawing.cadFilledRegions.push_back(flat);
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  geo::Similarity t;
  t.rotationRad = 185.0 * 3.14159265358979323846 / 180.0;
  std::vector<std::string> log;
  ApplyDrawingConversion(st, t, log);
  CHECK(st.drawing.cadFilledRegions[0].patternAngleDeg == Catch::Approx(-160.f).margin(1e-3));  // as ROTATE 185
}

TEST_CASE("CONVERT turns a tilted hatch's plane and re-measures its pattern (issue #1700)", "[convert][issue1700]") {
  AppCommandState st;
  st.drawing.cadFilledRegions.push_back(TiltedSquareHatch("ANSI31"));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  CadFilledRegion flat = SquareHatchRegion(0.f, 0.f, 12.f);
  flat.patternName = "ANSI31";
  flat.patternAngleDeg = 30.f;
  st.drawing.cadFilledRegions.push_back(flat);
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  // The pattern direction of the tilted hatch, in world, before the turn.
  ucs::Ucs before;
  REQUIRE(hatchgeom::Ocs(st.drawing.cadFilledRegions[0], &before));
  const double a0 = 30.0 * 3.14159265358979323846 / 180.0;
  const ray3d::Vec3 dir0 = ray3d::Add(ray3d::Scale(before.xAxis, std::cos(a0)), ray3d::Scale(before.yAxis, std::sin(a0)));

  geo::Similarity t;
  t.rotationRad = 3.14159265358979323846 / 2.0;  // a quarter turn about +Z
  std::vector<std::string> log;
  ApplyDrawingConversion(st, t, log);

  const CadFilledRegion& r = st.drawing.cadFilledRegions[0];
  CHECK(r.nx == Catch::Approx(0.f).margin(1e-6));  // +X turns to +Y
  CHECK(r.ny == Catch::Approx(1.f));
  CHECK(r.nz == Catch::Approx(0.f).margin(1e-6));
  // The pattern is the same world direction turned with the drawing, read in the new OCS.
  ucs::Ucs after;
  REQUIRE(hatchgeom::Ocs(r, &after));
  const ray3d::Vec3 dir1{-dir0.y, dir0.x, dir0.z};
  const double a1 = std::atan2(ray3d::Dot(dir1, after.yAxis), ray3d::Dot(dir1, after.xAxis)) * 180.0 / 3.14159265358979323846;
  CHECK(r.patternAngleDeg == Catch::Approx(a1).margin(1e-3));
  for (size_t i = 0; i + 2 < r.vertsXyz.size(); i += 3)
    CHECK(r.vertsXyz[i + 1] + st.drawing.worldDocumentOriginY == Catch::Approx(5.0).margin(1e-6));  // now on y = 5
  // A hatch in plan still adds the turn to its angle and stays in plan.
  CHECK(hatchgeom::IsFlat(st.drawing.cadFilledRegions[1]));
  CHECK(st.drawing.cadFilledRegions[1].patternAngleDeg == Catch::Approx(120.f));
}

TEST_CASE("Annotative HATCH path flag round-trips on R2018 DWG (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-hatch-annotative");
  const auto p = (dir.path / "hatch-anno.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadFilledRegion pat = SquareHatchRegion(0.f, 0.f, 12.f);
  pat.patternName = "ANSI31";
  pat.patternScale = 1.5f;
  pat.annotative = true;
  st.drawing.cadFilledRegions.push_back(std::move(pat));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  bool sawAnnoPath = false;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype != DWG_TYPE_HATCH || dwg.object[i].tio.entity == nullptr ||
        dwg.object[i].tio.entity->tio.HATCH == nullptr)
      continue;
    const Dwg_Entity_HATCH* h = dwg.object[i].tio.entity->tio.HATCH;
    if (h->paths != nullptr) {
      for (BITCODE_BL pi = 0; pi < h->num_paths; ++pi) {
        if ((h->paths[pi].flag & 0x200) != 0)
          sawAnnoPath = true;
      }
    }
  }
  dwg_free(&dwg);
  REQUIRE(sawAnnoPath);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  CHECK(in.drawing.cadFilledRegions[0].annotative);
}

TEST_CASE("GOSURVEY annoVisScales EED round-trips on annotative block INSERT (issue #622)",
          "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-anno-vis-block");
  const auto p = (dir.path / "vis-blk.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadBlockDefinition def;
  def.name = "SYM";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "SYM";
  ref.annotative = true;
  ref.annotativeVisibleScaleNames = {"1:20"};
  ref.xf.x = 5.f;
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  REQUIRE(in.drawing.cadBlockRefs[0].annotativeVisibleScaleNames.size() == 1);
  CHECK(in.drawing.cadBlockRefs[0].annotativeVisibleScaleNames[0] == "1:20");
}

TEST_CASE("GOSURVEY annoVisScales EED round-trips on annotative HATCH (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-anno-vis-hatch");
  const auto p = (dir.path / "vis-hatch.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadFilledRegion fr = SquareHatchRegion(0.f, 0.f, 8.f);
  fr.annotative = true;
  fr.annotativeVisibleScaleNames = {"1:20", "1:50"};
  st.drawing.cadFilledRegions.push_back(std::move(fr));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  REQUIRE(in.drawing.cadFilledRegions[0].annotativeVisibleScaleNames.size() == 2);
  CHECK(in.drawing.cadFilledRegions[0].annotativeVisibleScaleNames[0] == "1:20");
  CHECK(in.drawing.cadFilledRegions[0].annotativeVisibleScaleNames[1] == "1:50");
}

TEST_CASE("GOSURVEY annoVisScales EED round-trips on annotative MULTILEADER (issue #622)",
          "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-anno-vis-ml");
  const auto p = (dir.path / "vis-ml.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadMultileader ml{};
  ml.pathXyz = {0.f, 0.f, 0.f, 8.f, 0.f, 0.f, 10.f, 1.f, 0.f};
  ml.annotative = true;
  ml.annotativeVisibleScaleNames = {"1:20"};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.insX = 10.f;
  ml.label.insY = 1.f;
  ml.label.text = "Callout";
  ml.label.boxMinX = 10.f;
  ml.label.boxMinY = 0.f;
  ml.label.boxMaxX = 18.f;
  ml.label.boxMaxY = 2.f;
  st.drawing.cadMultileaders.push_back(std::move(ml));
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadMultileaders.size() == 1);
  REQUIRE(in.drawing.cadMultileaders[0].annotativeVisibleScaleNames.size() == 1);
  CHECK(in.drawing.cadMultileaders[0].annotativeVisibleScaleNames[0] == "1:20");
}

TEST_CASE("GOSURVEY annoVisScales EED round-trips on annotative dimension (issue #622)",
          "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-anno-vis-dim");
  const auto p = (dir.path / "vis-dim.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  st.drawing.activeDimensionStyle = DimensionStyles::Default();
  CadAnnotation aligned{};
  aligned.kind = CadAnnotation::Kind::DimAligned;
  aligned.annotative = true;
  aligned.annotativeVisibleScaleNames = {"1:20"};
  aligned.dimExt1X = 0.f;
  aligned.dimExt1Y = 0.f;
  aligned.dimExt2X = 15.f;
  aligned.dimExt2Y = 0.f;
  aligned.dimSignedOffset = 3.f;
  aligned.insZ = 0.f;
  DimensionStyles::BakeTextOntoDimension(aligned, st.drawing.activeDimensionStyle);
  AngleDisplaySettings angleSet{};
  CadDimRefreshMeasurementText(&aligned, st.drawing.activeDimensionStyle, angleSet);
  st.drawing.cadAnnotations.push_back(std::move(aligned));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  REQUIRE(in.drawing.cadAnnotations[0].annotativeVisibleScaleNames.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].annotativeVisibleScaleNames[0] == "1:20");
}

TEST_CASE("AcadAnnotative EED imports annotative aligned dimension (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-acad-annotative-dim");
  const auto exported = (dir.path / "both.dwg").string();
  const auto acadOnly = (dir.path / "acad-only.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  st.drawing.activeDimensionStyle = DimensionStyles::Default();
  CadAnnotation aligned{};
  aligned.kind = CadAnnotation::Kind::DimAligned;
  aligned.annotative = true;
  aligned.dimExt1X = 0.f;
  aligned.dimExt1Y = 0.f;
  aligned.dimExt2X = 20.f;
  aligned.dimExt2Y = 0.f;
  aligned.dimSignedOffset = 4.f;
  aligned.insZ = 0.f;
  DimensionStyles::BakeTextOntoDimension(aligned, st.drawing.activeDimensionStyle);
  AngleDisplaySettings angleSet{};
  CadDimRefreshMeasurementText(&aligned, st.drawing.activeDimensionStyle, angleSet);
  st.drawing.cadAnnotations.push_back(std::move(aligned));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, exported.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(exported.c_str(), &dwg) < DWG_ERR_CRITICAL);
  StripGosurveyAnnotativeEed(dwg);
  REQUIRE(DwgHasAcadAnnotativeDataEed(dwg));
  REQUIRE(dwg_write_file(acadOnly.c_str(), &dwg) == 0);
  dwg_free(&dwg);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, acadOnly.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].kind == CadAnnotation::Kind::DimAligned);
  CHECK(in.drawing.cadAnnotations[0].annotative);
}

TEST_CASE("Block definition annotative MTEXT writes AcadAnnotative EED (issue #622)", "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-block-mtext-anno");
  const auto p = (dir.path / "blk.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadBlockDefinition def;
  def.name = "LBL";
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.insX = 0.f;
  m.insY = 0.f;
  m.plottedHeightInches = 0.125f;
  m.text = "In block";
  m.boxMinX = 0.f;
  m.boxMinY = -0.2f;
  m.boxMaxX = 2.f;
  m.boxMaxY = 0.f;
  def.content.cadAnnotations.push_back(std::move(m));
  def.content.cadAnnotationAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "LBL";
  ref.xf.x = 5.f;
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  bool sawAnnoEed = false;
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    if (dwg.object[oi].fixedtype != DWG_TYPE_MTEXT || dwg.object[oi].tio.entity == nullptr)
      continue;
    const Dwg_Object_Entity* ent = dwg.object[oi].tio.entity;
    if (ent->eed == nullptr)
      continue;
    for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
      if (EedCode0Equals(ent->eed[i].data, "AnnotativeData")) {
        sawAnnoEed = true;
        break;
      }
    }
  }
  dwg_free(&dwg);
  REQUIRE(sawAnnoEed);
}

TEST_CASE("GOSURVEY annoVisScales EED round-trips on block-definition MTEXT (issue #622)",
          "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-block-mtext-vis");
  const auto p = (dir.path / "blk-vis.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadBlockDefinition def;
  def.name = "LBL";
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.annotativeVisibleScaleNames = {"1:20"};
  m.insX = 0.f;
  m.insY = 0.f;
  m.plottedHeightInches = 0.125f;
  m.text = "Scaled label";
  m.boxMinX = 0.f;
  m.boxMinY = -0.2f;
  m.boxMaxX = 2.f;
  m.boxMaxY = 0.f;
  def.content.cadAnnotations.push_back(std::move(m));
  def.content.cadAnnotationAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "LBL";
  ref.xf.x = 1.f;
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.blockDefs.size() == 1);
  REQUIRE(in.drawing.blockDefs[0].content.cadAnnotations.size() == 1);
  REQUIRE(in.drawing.blockDefs[0].content.cadAnnotations[0].annotativeVisibleScaleNames.size() == 1);
  CHECK(in.drawing.blockDefs[0].content.cadAnnotations[0].annotativeVisibleScaleNames[0] == "1:20");
}

TEST_CASE("AcadAnnotative EED imports annotative HATCH without path flag (issue #622)",
          "[dwg][libredwg][issue622]") {
  ScratchDir dir("dwg-acad-annotative-hatch");
  const auto exported = (dir.path / "both.dwg").string();
  const auto acadOnly = (dir.path / "acad-only.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadFilledRegion pat = SquareHatchRegion(0.f, 0.f, 10.f);
  pat.patternName = "ANSI31";
  pat.annotative = true;
  st.drawing.cadFilledRegions.push_back(std::move(pat));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, exported.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(exported.c_str(), &dwg) < DWG_ERR_CRITICAL);
  StripGosurveyAnnotativeEed(dwg);
  ClearHatchPathAnnotativeFlags(dwg);
  REQUIRE(DwgHasAcadAnnotativeDataEed(dwg));
  REQUIRE(dwg_write_file(acadOnly.c_str(), &dwg) == 0);
  dwg_free(&dwg);
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, acadOnly.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  CHECK(in.drawing.cadFilledRegions[0].annotative);
}

// REQ-170, issue #609: explicit entity lineweight and layer-table lineweight survive DWG save/open.
TEST_CASE("DWG round-trips entity and layer lineweight (REQ-170, issue #609)",
          "[dwg][libredwg][req170][issue609]") {
  ScratchDir dir("roundtrip-lw");
  const auto p = (dir.path / "rt-lw.dwg").string();
  AppCommandState st;
  CadLayerRow lyr;
  lyr.name = "Heavy";
  lyr.lineweightMm = 0.35f;
  st.drawing.drawingLayerTable.push_back(lyr);

  EntityAttributes explicitLw;
  explicitLw.lineweightMm = 0.50f;
  st.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f, 20.f, 0.f, 0.f, 30.f, 0.f, 0.f};
  st.drawing.userLineAttrs.push_back(explicitLw);

  EntityAttributes byLayerLw;
  byLayerLw.layer = "Heavy";
  byLayerLw.lineweightMm = -1.f;
  st.drawing.userLineAttrs.push_back(byLayerLw);

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  StripGosurveyDwgTrailer(p);

  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.userLineAttrs.size() == 2);
  CHECK(in.drawing.userLineAttrs[0].lineweightMm == Catch::Approx(0.50f).margin(0.02f));
  CHECK(in.drawing.userLineAttrs[1].lineweightMm < 0.f);
  CHECK(in.drawing.userLineAttrs[1].layer == "Heavy");

  const CadLayerRow* heavy = nullptr;
  for (const CadLayerRow& row : in.drawing.drawingLayerTable) {
    if (row.name == "Heavy")
      heavy = &row;
  }
  REQUIRE(heavy != nullptr);
  CHECK(heavy->lineweightMm == Catch::Approx(0.35f).margin(0.02f));
}

TEST_CASE("DWG import preserves a full-sheet 36 by 48 inch paper viewport (REQ-113, issue #1012)",
          "[dwg][libredwg][req113][issue1012]") {
  ScratchDir dir("dwg-large-paper-viewport");
  const auto path = (dir.path / "large-paper-viewport.dwg").string();
  AppCommandState state;
  PaperLayout layout;
  layout.name = "Large Sheet";
  layout.portraitWidthIn = 36.f;
  layout.portraitHeightIn = 48.f;
  layout.landscape = false;
  Viewport viewport;
  viewport.paperWIn = 36.f;
  viewport.paperHIn = 48.f;
  viewport.paperXIn = 0.f;
  viewport.paperYIn = 0.f;
  viewport.scaleModelPerPaperIn = 240.f;
  layout.viewports.push_back(viewport);
  state.drawing.paperLayouts.push_back(layout);

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(state, path.c_str(), log));
  StripGosurveyDwgTrailer(path);

  AppCommandState imported;
  REQUIRE(ImportDwgFile(imported, path.c_str(), log));
  REQUIRE(imported.drawing.paperLayouts.size() == 1);
  CHECK(imported.drawing.paperLayouts[0].name == "Large Sheet");
  REQUIRE(imported.drawing.paperLayouts[0].viewports.size() == 1);
  const Viewport& result = imported.drawing.paperLayouts[0].viewports[0];
  CHECK(result.paperXIn == Catch::Approx(0.f).margin(0.01f));
  CHECK(result.paperYIn == Catch::Approx(0.f).margin(0.01f));
  CHECK(result.paperWIn == Catch::Approx(36.f).margin(0.01f));
  CHECK(result.paperHIn == Catch::Approx(48.f).margin(0.01f));
}

// REQ-037 / REQ-170, issue #610: paper layouts, sheet lines, and viewport scales survive DWG save/open.
TEST_CASE("DWG round-trips paper layouts and viewport scales (REQ-170, issue #610)",
          "[dwg][libredwg][req170][issue610]") {
  ScratchDir dir("roundtrip-paper");
  const auto p = (dir.path / "rt-paper.dwg").string();
  AppCommandState st;
  st.drawing.annotationScales = {{"1:50", 1.f, 50.f}, {"1:100", 1.f, 100.f}};
  st.currentAnnotationScaleIndex = 0;
  // Ordinary model entities share the DXF file with the native viewport records. This exercises
  // the established DXF reader's entity coverage while the LibreDWG overlay restores viewport state.
  st.drawing.userLinesFlat = {100.0, 200.0, 0.0, 300.0, 400.0, 0.0};
  st.drawing.userCirclesCxCyZR = {50.0, 60.0, 0.0, 5.0};

  PaperLayout sheetA;
  sheetA.name = "Plot A";
  sheetA.paperLines = {0.5f, 0.5f, 0.f, 10.f, 0.5f, 0.f};
  Viewport vp20;
  vp20.paperXIn = 0.5f;
  vp20.paperYIn = 1.f;
  vp20.paperWIn = 4.f;
  vp20.paperHIn = 3.f;
  vp20.scaleModelPerPaperIn = 240.f;
  vp20.annotationScaleName = "1:100"; // deliberately independent from the viewport zoom
  vp20.camAzimuthDeg = 32.f;
  vp20.camElevationDeg = 55.f;
  vp20.camPerspective = true;
  vp20.camFovDeg = 62.f;
  vp20.activeUcs.origin = {12.0, 15.0, 3.0};
  vp20.activeUcs.xAxis = {0.0, 1.0, 0.0};
  vp20.activeUcs.yAxis = {-1.0, 0.0, 0.0};
  vp20.activeUcs.zAxis = {0.0, 0.0, 1.0};
  SetViewportLayerColor(vp20, "Roads", "#12AB34");
  vp20.modelCenterX = 100.0;
  vp20.modelCenterY = 50.0;
  Viewport vp50;
  vp50.paperXIn = 5.f;
  vp50.paperYIn = 1.f;
  vp50.paperWIn = 4.f;
  vp50.paperHIn = 3.f;
  vp50.scaleModelPerPaperIn = 600.f;
  vp50.modelCenterX = 200.0;
  vp50.modelCenterY = 75.0;
  sheetA.viewports.push_back(vp20);
  sheetA.viewports.push_back(vp50);

  PaperLayout sheetB;
  sheetB.name = "Plot B";
  sheetB.paperLines = {1.f, 1.f, 0.f, 1.f, 10.f, 0.f};

  st.drawing.paperLayouts.push_back(sheetA);
  st.drawing.paperLayouts.push_back(sheetB);

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  StripGosurveyDwgTrailer(p);

  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 2);
  const PaperLayout* plotA = nullptr;
  const PaperLayout* plotB = nullptr;
  for (const PaperLayout& L : in.drawing.paperLayouts) {
    if (L.name == "Plot A")
      plotA = &L;
    if (L.name == "Plot B")
      plotB = &L;
  }
  REQUIRE(plotA != nullptr);
  REQUIRE(plotB != nullptr);
  REQUIRE(plotA->viewports.size() == 2);
  CHECK(plotA->paperLines.size() == 6);
  CHECK(plotA->viewports[0].scaleModelPerPaperIn == Catch::Approx(240.f).margin(1.f));
  CHECK(plotA->viewports[0].annotationScaleName == "1:100");
  CHECK(plotA->viewports[0].camAzimuthDeg == Catch::Approx(32.f).margin(0.01f));
  CHECK(plotA->viewports[0].camElevationDeg == Catch::Approx(55.f).margin(0.01f));
  CHECK(plotA->viewports[0].camPerspective);
  CHECK(plotA->viewports[0].camFovDeg == Catch::Approx(62.f).margin(0.1f));
  CHECK(ucs::FramesMatch(plotA->viewports[0].activeUcs, vp20.activeUcs, 0.01));
  REQUIRE(ViewportLayerColorOverride(plotA->viewports[0], "Roads") != nullptr);
  CHECK(*ViewportLayerColorOverride(plotA->viewports[0], "Roads") == "#12AB34");
  CHECK(plotA->viewports[1].scaleModelPerPaperIn == Catch::Approx(600.f).margin(1.f));
  CHECK(plotA->viewports[0].modelCenterX == Catch::Approx(100.0).margin(0.01));
  CHECK(plotB->paperLines.size() == 6);

  const auto dxfPath = (dir.path / "rt-paper.dxf").string();
  REQUIRE(ExportDxfFile(st, dxfPath.c_str(), log));
  {
    std::ifstream dxf(dxfPath, std::ios::binary);
    const std::string header((std::istreambuf_iterator<char>(dxf)), {});
    CHECK(header.find("AC1032") != std::string::npos);  // DXF always uses R2018.
    CHECK(header.find("ASDK_XREC_ANNOTATION_SCALE_INFO") != std::string::npos);
    CHECK(header.find("ADSK_XREC_LAYER_COLOR_OVR") != std::string::npos);
  }
  AppCommandState dxfIn;
  REQUIRE(ImportDxfFile(dxfIn, dxfPath.c_str(), log));
  REQUIRE(dxfIn.drawing.userLinesFlat.size() == 6);
  CHECK(dxfIn.drawing.userLinesFlat[0] == Catch::Approx(100.0));
  CHECK(dxfIn.drawing.userLinesFlat[4] == Catch::Approx(400.0));
  REQUIRE(dxfIn.drawing.userCirclesCxCyZR.size() == 4);
  CHECK(dxfIn.drawing.userCirclesCxCyZR[0] == Catch::Approx(50.0));
  CHECK(dxfIn.drawing.userCirclesCxCyZR[3] == Catch::Approx(5.0));
  REQUIRE(dxfIn.drawing.paperLayouts.size() == 2);
  const PaperLayout* dxfPlotA = nullptr;
  for (const PaperLayout& L : dxfIn.drawing.paperLayouts)
    if (L.name == "Plot A")
      dxfPlotA = &L;
  REQUIRE(dxfPlotA != nullptr);
  REQUIRE(dxfPlotA->viewports.size() == 2);
  CHECK(dxfPlotA->viewports[0].annotationScaleName == "1:100");
  CHECK(dxfPlotA->viewports[0].camPerspective);
  CHECK(dxfPlotA->viewports[0].camFovDeg == Catch::Approx(62.f).margin(0.1f));
  CHECK(ucs::FramesMatch(dxfPlotA->viewports[0].activeUcs, vp20.activeUcs, 0.01));
  REQUIRE(ViewportLayerColorOverride(dxfPlotA->viewports[0], "Roads") != nullptr);
  CHECK(*ViewportLayerColorOverride(dxfPlotA->viewports[0], "Roads") == "#12AB34");
}

TEST_CASE("DXF native camera and UCS import without viewport XRECORDs", "[dxf][dwg][issue1013]") {
  ScratchDir dir("dxf-native-vp-no-xrecords");
  const auto path = (dir.path / "native-vp.dxf").string();
  AppCommandState st;
  PaperLayout layout;
  layout.name = "Camera UCS";
  Viewport vp;
  vp.camPerspective = true;
  vp.camFovDeg = 67.f;
  vp.camAzimuthDeg = 42.f;
  vp.camElevationDeg = 31.f;
  vp.activeUcs.origin = {12.0, 15.0, 3.0};
  vp.activeUcs.xAxis = {0.0, 1.0, 0.0};
  vp.activeUcs.yAxis = {-1.0, 0.0, 0.0};
  vp.activeUcs.zAxis = {0.0, 0.0, 1.0};
  layout.viewports.push_back(vp);
  st.drawing.paperLayouts.push_back(layout);

  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, path.c_str(), log));
  AppCommandState imported;
  REQUIRE(ImportDxfFile(imported, path.c_str(), log));
  REQUIRE(imported.drawing.paperLayouts.size() == 1);
  REQUIRE(imported.drawing.paperLayouts[0].viewports.size() == 1);
  const Viewport& result = imported.drawing.paperLayouts[0].viewports[0];
  CHECK(result.camPerspective);
  CHECK(result.camFovDeg == Catch::Approx(67.f).margin(0.1f));
  CHECK(result.camAzimuthDeg == Catch::Approx(42.f).margin(0.1f));
  CHECK(result.camElevationDeg == Catch::Approx(31.f).margin(0.1f));
  CHECK(ucs::FramesMatch(result.activeUcs, vp.activeUcs, 0.01));
}

TEST_CASE("DXF native viewport detection reports malformed group values", "[dxf][issue1013]") {
  ScratchDir dir("dxf-native-vp-malformed");
  const auto path = (dir.path / "malformed.dxf").string();
  for (const std::string& malformedGroup : {"90\nnot-an-integer", "bad-code\nvalue"}) {
    {
      std::ofstream output(path, std::ios::binary);
      REQUIRE(output.good());
      output << "0\nSECTION\n2\nENTITIES\n0\nVIEWPORT\n" << malformedGroup << "\n";
    }
    std::vector<std::string> log;
    AppCommandState imported;
    CHECK_FALSE(ImportDxfFile(imported, path.c_str(), log));
    const std::string_view expectedDiagnostic =
        malformedGroup == "90\nnot-an-integer" ? "invalid integer for group code 90" : "invalid group code: bad-code";
    CHECK(LogContains(log, expectedDiagnostic));
  }
}

TEST_CASE("R2018 DWG round-trips paper viewport visual style (REQ-371, issue #624)",
          "[dwg][libredwg][issue624][req371]") {
  ScratchDir dir("dwg-vp-visualstyle");
  const auto p = (dir.path / "vp-vs.dwg").string();
  AppCommandState st;
  PaperLayout sheet;
  sheet.name = "Sheet1";
  Viewport vpHidden;
  vpHidden.paperXIn = 1.f;
  vpHidden.paperYIn = 1.f;
  vpHidden.paperWIn = 4.f;
  vpHidden.paperHIn = 3.f;
  vpHidden.scaleModelPerPaperIn = 120.f;
  vpHidden.visualStyle = VisualStyle::Hidden;
  Viewport vpShaded;
  vpShaded.paperXIn = 6.f;
  vpShaded.paperYIn = 1.f;
  vpShaded.paperWIn = 4.f;
  vpShaded.paperHIn = 3.f;
  vpShaded.scaleModelPerPaperIn = 120.f;
  vpShaded.visualStyle = VisualStyle::Shaded;
  sheet.viewports.push_back(vpHidden);
  sheet.viewports.push_back(vpShaded);
  st.drawing.paperLayouts.push_back(std::move(sheet));
  st.dwgExportVersion = DwgSaveVersion::R2018;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  CHECK(CountDwgFixedType(p.c_str(), DWG_TYPE_VISUALSTYLE) >= 1);
  {
    Dwg_Data exported{};
    REQUIRE(dwg_read_file(p.c_str(), &exported) == 0);
    BITCODE_BS visualStyleClass = 0;
    unsigned visualStyleClasses = 0;
    for (BITCODE_BS i = 0; i < exported.num_classes; ++i) {
      const Dwg_Class& klass = exported.dwg_class[i];
      if (klass.dxfname && std::strcmp(klass.dxfname, "VISUALSTYLE") == 0) {
        visualStyleClass = klass.number;
        ++visualStyleClasses;
      }
    }
    CHECK(visualStyleClasses == 1);
    REQUIRE(visualStyleClass != 0);
    bool foundNativeShadedStyle = false;
    for (BITCODE_BL i = 0; i < exported.num_objects; ++i) {
      const Dwg_Object& object = exported.object[i];
      if (object.fixedtype == DWG_TYPE_VISUALSTYLE) {
        CHECK(object.type == visualStyleClass);
        const Dwg_Object_VISUALSTYLE* style = object.tio.object->tio.VISUALSTYLE;
        REQUIRE(style != nullptr);
        if (style->style_type == 27) {
          foundNativeShadedStyle = true;
          CHECK(style->description != nullptr);
          CHECK(style->edge_model == 0);
          CHECK(style->edge_style == 4);
          CHECK(style->display_settings == 5);
          CHECK(style->face_mono_color.index == 7);
          CHECK(style->face_mono_color.method == DWG_COLOR_METHOD_ACI);
          CHECK(style->edge_intersection_color.rgb == 0xC3000007u);
          CHECK(style->edge_obscured_color.method == DWG_COLOR_METHOD_NONE);
        }
      }
      if (object.fixedtype == DWG_TYPE_VIEWPORT && object.tio.entity &&
          object.tio.entity->tio.VIEWPORT) {
        const Dwg_Entity_VIEWPORT* viewport = object.tio.entity->tio.VIEWPORT;
        CHECK(object.tio.entity->has_full_visualstyle == 1);
        const Dwg_Object* baseStyleObject =
            viewport->visualstyle
                ? dwg_resolve_handle_silent(&exported, viewport->visualstyle->absolute_ref)
                : nullptr;
        REQUIRE(baseStyleObject != nullptr);
        REQUIRE(baseStyleObject->tio.object != nullptr);
        REQUIRE(baseStyleObject->tio.object->tio.VISUALSTYLE != nullptr);
        CHECK(baseStyleObject->tio.object->tio.VISUALSTYLE->style_type == 4);
        CHECK(viewport->use_default_lights == 1);
        CHECK(viewport->default_lighting_type == 1);
        CHECK(viewport->ambient_color.index == 250);
        CHECK(viewport->ambient_color.rgb == 0xC2333333u);
        const Dwg_Object* styleObject = object.tio.entity->full_visualstyle
                                            ? dwg_resolve_handle_silent(
                                                  &exported, object.tio.entity->full_visualstyle->absolute_ref)
                                            : nullptr;
        REQUIRE(styleObject != nullptr);
        REQUIRE(styleObject->tio.object != nullptr);
        REQUIRE(styleObject->tio.object->tio.VISUALSTYLE != nullptr);
        CHECK(viewport->render_mode ==
              (styleObject->tio.object->tio.VISUALSTYLE->style_type == 27
                   ? 4
                   : (styleObject->tio.object->tio.VISUALSTYLE->style_type == 6 ? 2 : 0)));
      }
    }
    CHECK(foundNativeShadedStyle);
    dwg_free(&exported);
  }
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  REQUIRE(in.drawing.paperLayouts[0].viewports.size() == 2);
  CHECK(in.drawing.paperLayouts[0].viewports[0].visualStyle == VisualStyle::Hidden);
  CHECK(in.drawing.paperLayouts[0].viewports[1].visualStyle == VisualStyle::Shaded);
}

TEST_CASE("DWG import applies MATERIAL diffuse to POLYLINE_PFACE host (REQ-372, issue #624)",
          "[dwg][libredwg][issue624][req372]") {
  ScratchDir dir("open-mat-pface");
  const auto p = (dir.path / "mat-pface.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(hdr != nullptr);

  const void* matHandle = DwgTestAddDiffuseMaterial(dwg, "RedMat", 0xFF0000u, 1.0);
  REQUIRE(matHandle != nullptr);

  const dwg_point_3d verts[4] = {{0.0, 0.0, 0.0}, {10.0, 0.0, 0.0}, {10.0, 10.0, 0.0}, {0.0, 10.0, 0.0}};
  const dwg_face faces[2] = {{1, 2, 3, 0}, {1, 3, 4, 0}};
  Dwg_Entity_POLYLINE_PFACE* pf = dwg_add_POLYLINE_PFACE(hdr, 4, 2, verts, faces);
  REQUIRE(pf != nullptr);
  Dwg_Object_Entity* ent = pf->parent;
  REQUIRE(ent != nullptr);
  BITCODE_H matRef = static_cast<BITCODE_H>(const_cast<void*>(matHandle));
  REQUIRE(matRef != nullptr);
  Dwg_Object* entObj = &dwg->object[ent->objid];
  ent->material = dwg_add_handleref(dwg, 5, matRef->absolute_ref, entObj);

  EntityAttributes at;
  DwgMaterialImportBegin();
  DwgImportApplyEntityMaterial(dwg, ent, &at);
  CHECK(at.materialDiffuseOverride);
  CHECK(at.materialDiffuseR == Catch::Approx(1.f).margin(0.02f));
  CHECK(at.materialDiffuseG == Catch::Approx(0.f).margin(0.02f));
  CHECK(at.materialDiffuseB == Catch::Approx(0.f).margin(0.02f));
  CHECK(at.materialName == "RedMat");
  float shadedRgba[4] = {0.2f, 0.2f, 0.2f, 1.f};
  ApplyMaterialDiffuseForShaded(at, shadedRgba);
  CHECK(shadedRgba[0] == Catch::Approx(1.f).margin(0.02f));
  std::vector<std::string> matLog;
  DwgMaterialImportAppendLog(matLog);
  REQUIRE(matLog.size() >= 1);
  CHECK(matLog[0].find("REQ-372") != std::string::npos);

  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, p.c_str(), log));
  REQUIRE(st.drawing.cadMeshes.size() == 1);
}

TEST_CASE("R2018 export/import round-trips MATERIAL diffuse on mesh (REQ-372, issue #624)",
          "[dwg][libredwg][issue624][req372][export]") {
  ScratchDir dir("mat-export-mesh");
  const auto p = (dir.path / "mat-mesh.dwg").string();
  AppCommandState st;
  st.drawing.cadMeshes.push_back(MakeUnitSquareMesh());
  EntityAttributes meshAt;
  meshAt.materialDiffuseOverride = true;
  meshAt.materialDiffuseR = 0.2f;
  meshAt.materialDiffuseG = 0.4f;
  meshAt.materialDiffuseB = 0.9f;
  st.drawing.cadMeshAttrs.push_back(meshAt);
  st.dwgExportVersion = DwgSaveVersion::R2018;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  CHECK(CountDwgFixedType(p.c_str(), DWG_TYPE_MATERIAL) >= 1);
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadMeshes.size() == 1);
  REQUIRE(in.drawing.cadMeshAttrs.size() == 1);
  CHECK(in.drawing.cadMeshAttrs[0].materialDiffuseOverride);
  CHECK(in.drawing.cadMeshAttrs[0].materialDiffuseG == Catch::Approx(0.4f).margin(0.03f));
}

TEST_CASE("Mesh MATERIAL diffuse and name persist through GsIo (REQ-372 inc 3, issue #624)",
          "[payload][gsio][issue624][req372]") {
  AppCommandState src;
  src.drawing.cadMeshes.push_back(MakeUnitSquareMesh());
  EntityAttributes at;
  at.materialDiffuseOverride = true;
  at.materialDiffuseR = 0.1f;
  at.materialDiffuseG = 0.5f;
  at.materialDiffuseB = 0.8f;
  at.materialName = "SiteConcrete";
  src.drawing.cadMeshAttrs.push_back(at);
  std::vector<std::string> log;
  AppCommandState back;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(src), log));
  REQUIRE(back.drawing.cadMeshes.size() == 1);
  REQUIRE(back.drawing.cadMeshAttrs.size() == 1);
  CHECK(back.drawing.cadMeshAttrs[0].materialDiffuseOverride);
  CHECK(back.drawing.cadMeshAttrs[0].materialName == "SiteConcrete");
  CHECK(back.drawing.cadMeshAttrs[0].materialDiffuseG == Catch::Approx(0.5f).margin(1e-4f));
}

TEST_CASE("R2018 mesh MATERIAL round-trip; solid material listed in export loss (REQ-372 inc 4)",
          "[dwg][libredwg][issue624][req372][export]") {
  ScratchDir dir("mat-inc4-rt");
  const auto p = (dir.path / "mat-mesh-solid.dwg").string();
  AppCommandState st;
  st.drawing.cadMeshes.push_back(MakeUnitSquareMesh());
  EntityAttributes meshAt;
  meshAt.materialDiffuseOverride = true;
  meshAt.materialDiffuseR = 0.25f;
  meshAt.materialDiffuseG = 0.55f;
  meshAt.materialDiffuseB = 0.15f;
  meshAt.materialName = "MeshMat";
  st.drawing.cadMeshAttrs.push_back(meshAt);
  brep::Solid box;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::MakeBox(ucs::Ucs{}, 3.0, 3.0, 3.0, &box, &why));
  st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(box)));
  EntityAttributes solidAt;
  solidAt.materialDiffuseOverride = true;
  solidAt.materialDiffuseR = 0.9f;
  solidAt.materialDiffuseG = 0.1f;
  solidAt.materialDiffuseB = 0.1f;
  solidAt.materialName = "SolidMat";
  st.drawing.cadSolidAttrs.push_back(solidAt);
  st.dwgExportVersion = DwgSaveVersion::R2018;
  bool sawSolidMatLoss = false;
  for (const DwgExportLoss& loss : ComputeDwgExportLosses(st)) {
    if (loss.label.find("3DSOLID") != std::string::npos) {
      sawSolidMatLoss = true;
      CHECK(loss.count == 1);
    }
  }
  CHECK(sawSolidMatLoss);
  AppCommandState meshExport;
  meshExport.drawing.cadMeshes = st.drawing.cadMeshes;
  meshExport.drawing.cadMeshAttrs = st.drawing.cadMeshAttrs;
  meshExport.dwgExportVersion = DwgSaveVersion::R2018;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(meshExport, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data native{};
  REQUIRE(dwg_read_file(p.c_str(), &native) == 0);
  for (BITCODE_BL i = 0; i < native.num_objects; ++i) {
    if (native.object[i].fixedtype != DWG_TYPE_MATERIAL) continue;
    const auto* material = native.object[i].tio.object->tio.MATERIAL;
    REQUIRE(material != nullptr);
    for (const auto* map : {&material->diffusemap, &material->specularmap, &material->reflectionmap,
                            &material->opacitymap, &material->bumpmap, &material->refractionmap}) {
      REQUIRE(map->transmatrix != nullptr);
      for (std::size_t j = 0; j < 16; ++j) CHECK(map->transmatrix[j] == (j % 5 == 0 ? 1.0 : 0.0));
    }
  }
  dwg_free(&native);
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadMeshes.size() == 1);
  CHECK(in.drawing.cadMeshAttrs[0].materialDiffuseOverride);
  CHECK(in.drawing.cadMeshAttrs[0].materialDiffuseG == Catch::Approx(0.55f).margin(0.04f));
}

TEST_CASE("R2018 DWG round-trips model-space visual style on VPORT *Active (REQ-371, issue #624)",
          "[dwg][libredwg][issue624][req371][model]") {
  ScratchDir dir("dwg-model-vs");
  const auto p = (dir.path / "model-vs.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.display.viewportVisualStyle = VisualStyle::Hidden;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  CHECK(in.drawing.display.viewportVisualStyle == VisualStyle::Hidden);
}

// REQ-170, issue #613: SPLINE and trimmed ELLIPSE import as polylines instead of being skipped.
TEST_CASE("DWG import maps SPLINE and trimmed ELLIPSE to polylines (REQ-170, issue #613)",
          "[dwg][libredwg][req170][issue613]") {
  ScratchDir dir("open-spline-ellipse");
  const auto p = (dir.path / "spline-ellipse.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(hdr != nullptr);

  const dwg_point_3d fitPts[3] = {{0.0, 0.0, 0.0}, {5.0, 5.0, 0.0}, {10.0, 0.0, 0.0}};
  const dwg_point_3d tan0{1.0, 0.0, 0.0};
  const dwg_point_3d tan1{1.0, 0.0, 0.0};
  REQUIRE(dwg_add_SPLINE(hdr, 3, fitPts, &tan0, &tan1) != nullptr);

  const dwg_point_3d center{20.0, 0.0, 0.0};
  Dwg_Entity_ELLIPSE* ell = dwg_add_ELLIPSE(hdr, &center, 5.0, 0.5);
  REQUIRE(ell != nullptr);
  ell->start_angle = 0.0;
  ell->end_angle = 1.5707963267948966;

  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, p.c_str(), log));
  REQUIRE(st.drawing.userPolylineOffsets.size() >= 2);
  CHECK(st.drawing.userPolylineVerts.size() >= 12);
}

TEST_CASE("DWG import maps POINT LEADER SOLID 3DFACE and mesh (REQ-170, issue #613)",
          "[dwg][libredwg][req170][issue613]") {
  ScratchDir dir("open-misc-entities");
  const auto p = (dir.path / "misc.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(hdr != nullptr);

  const dwg_point_3d pt{1.0, 2.0, 0.0};
  REQUIRE(dwg_add_POINT(hdr, &pt) != nullptr);

  const dwg_point_3d mtextPt{8.0, 8.0, 0.0};
  Dwg_Entity_MTEXT* mt = dwg_add_MTEXT(hdr, &mtextPt, 3.0, "Leader note");
  REQUIRE(mt != nullptr);
  mt->attachment = 6;  // middle-right insertion point, as used by the MESSER callouts
  mt->text_height = 0.25;
  mt->rect_width = 3.0;
  mt->x_axis_dir = {0.0, 1.0, 0.0};
  Dwg_Object_DIMSTYLE* dimStyle = dwg_add_DIMSTYLE(dwg, "Standard");
  REQUIRE(dimStyle != nullptr);
  dimStyle->DIMASZ = 0.25;
  const dwg_point_3d lpts[2] = {{0.0, 0.0, 0.0}, {8.0, 8.0, 0.0}};
  Dwg_Entity_LEADER* leader = dwg_add_LEADER(hdr, 2, lpts, mt, 0);
  REQUIRE(leader != nullptr);
  BITCODE_H dimStyleRef = dwg_find_tablehandle(dwg, "Standard", "DIMSTYLE");
  REQUIRE(dimStyleRef != nullptr);
  leader->dimstyle = dwg_add_handleref(dwg, 5, dimStyleRef->absolute_ref, nullptr);

  const dwg_point_3d s1{10.0, 0.0, 0.0};
  const dwg_point_2d s2{15.0, 0.0};
  const dwg_point_2d s3{15.0, 5.0};
  const dwg_point_2d s4{10.0, 5.0};
  REQUIRE(dwg_add_SOLID(hdr, &s1, &s2, &s3, &s4) != nullptr);

  const dwg_point_3d f1{0.0, 10.0, 0.0};
  const dwg_point_3d f2{5.0, 10.0, 0.0};
  const dwg_point_3d f3{5.0, 15.0, 0.0};
  const dwg_point_3d f4{0.0, 15.0, 0.0};
  REQUIRE(dwg_add_3DFACE(hdr, &f1, &f2, &f3, &f4) != nullptr);

  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, p.c_str(), log));
  REQUIRE(st.drawing.cadPoints.size() == 1);
  CHECK(st.drawing.cadPoints[0].x == Catch::Approx(1.0).margin(0.01));
  CHECK(st.drawing.cadPoints[0].y == Catch::Approx(2.0).margin(0.01));
  CHECK(st.drawing.cadPositionMarkers.empty());
  CHECK(st.drawing.cadFilledRegions.size() >= 1);
  REQUIRE(st.drawing.cadMeshes.size() >= 1);
  CHECK(st.drawing.cadMeshes[0]->triangleCount() >= 2);
  REQUIRE(st.drawing.cadMultileaders.size() >= 1);
  CHECK(st.drawing.cadMultileaders[0].label.text.find("Leader note") != std::string::npos);
  CHECK(st.drawing.cadMultileaders[0].pathXyz.size() >= 6);
  CHECK(st.drawing.cadMultileaders[0].label.mtextAttach == 6);
  CHECK_FALSE(st.drawing.cadMultileaders[0].label.fontFamily.empty());
  CHECK(st.drawing.cadMultileaders[0].arrowSizeWorld == Catch::Approx(0.25f));
  CHECK(st.drawing.cadMultileaders[0].labelWidthWorld == Catch::Approx(3.0f));
  CHECK(st.drawing.cadMultileaders[0].labelHeightWorld == Catch::Approx(0.25f));
  // The label reads along +Y from its middle-right insertion: in plan it covers x 7.875..8.125,
  // y 5..8. It is kept as its MTEXT frame (3 x 0.25), which every transform reads.
  float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
  CadMultileaderLabelPlanBox(st.drawing.cadMultileaders[0], &mnX, &mnY, &mxX, &mxY);
  CHECK(mnX == Catch::Approx(7.875f));
  CHECK(mnY == Catch::Approx(5.0f));
  CHECK(mxX == Catch::Approx(8.125f));
  CHECK(mxY == Catch::Approx(8.0f));
  CHECK(CadMtextFrameWidth(st.drawing.cadMultileaders[0].label) == Catch::Approx(3.0f));
  CHECK(CadMtextFrameHeight(st.drawing.cadMultileaders[0].label) == Catch::Approx(0.25f));
}

TEST_CASE("DWG import maps POLYLINE_PFACE to CadMesh (REQ-170, issue #613)",
          "[dwg][libredwg][req170][issue613]") {
  ScratchDir dir("open-pface");
  const auto p = (dir.path / "pface.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* m = dwg_model_space_object(dwg);
  REQUIRE(m != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = m->tio.object->tio.BLOCK_HEADER;
  REQUIRE(hdr != nullptr);

  const dwg_point_3d verts[4] = {{0.0, 0.0, 0.0}, {10.0, 0.0, 0.0}, {10.0, 10.0, 0.0}, {0.0, 10.0, 0.0}};
  const dwg_face faces[2] = {{1, 2, 3, 0}, {1, 3, 4, 0}};
  REQUIRE(dwg_add_POLYLINE_PFACE(hdr, 4, 2, verts, faces) != nullptr);

  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  Dwg_Data chk;
  std::memset(&chk, 0, sizeof(chk));
  REQUIRE(dwg_read_file(p.c_str(), &chk) < DWG_ERR_CRITICAL);
  int pfaceCount = 0;
  for (BITCODE_BL i = 0; i < chk.num_objects; ++i) {
    if (chk.object[i].fixedtype == DWG_TYPE_POLYLINE_PFACE)
      ++pfaceCount;
  }
  dwg_free(&chk);
  REQUIRE(pfaceCount >= 1);

  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, p.c_str(), log));
  REQUIRE(st.drawing.cadMeshes.size() == 1);
  CHECK(st.drawing.cadMeshes[0]->triangleCount() == 2);
  CHECK(st.drawing.cadMeshes[0]->vertexCount() == 4);
}

TEST_CASE("Annotative MTEXT export writes annotation context objects (REQ-384 inc 2, issue #688)",
          "[dwg][libredwg][issue688][req384]") {
  ScratchDir dir("anno-mtext-context");
  const auto p = (dir.path / "anno.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale scale1;
  scale1.name = "1:1";
  scale1.paperUnits = 1.f;
  scale1.drawingUnits = 1.f;
  CadAnnotationScale scale2;
  scale2.name = "1:20";
  scale2.paperUnits = 1.f;
  scale2.drawingUnits = 20.f;
  st.drawing.annotationScales.push_back(scale1);
  st.drawing.annotationScales.push_back(scale2);
  st.currentAnnotationScaleIndex = 0;
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.text = "Scale me";
  m.insX = 1.f;
  m.insY = 2.f;
  m.boxMinX = 0.f;
  m.boxMaxX = 10.f;
  m.boxMinY = 0.f;
  m.boxMaxY = 2.f;
  st.drawing.cadAnnotations.push_back(std::move(m));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  CHECK(DwgAnnotContextCountObjects(&dwg) >= 3);
  dwg_free(&dwg);
}

TEST_CASE("Annotative TEXT, INSERT, and DIMENSION export annotation context (REQ-384 inc 3, issue #688)",
          "[dwg][libredwg][issue688][req384]") {
  ScratchDir dir("anno-text-blk-dim-context");
  const auto p = (dir.path / "anno.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale scale1;
  scale1.name = "1:1";
  scale1.paperUnits = 1.f;
  scale1.drawingUnits = 1.f;
  CadAnnotationScale scale2;
  scale2.name = "1:20";
  scale2.paperUnits = 1.f;
  scale2.drawingUnits = 20.f;
  st.drawing.annotationScales.push_back(scale1);
  st.drawing.annotationScales.push_back(scale2);
  st.currentAnnotationScaleIndex = 0;

  CadAnnotation t{};
  t.kind = CadAnnotation::Kind::Text;
  t.annotative = true;
  t.insX = 0.f;
  t.insY = 0.f;
  t.plottedHeightInches = 0.125f;
  t.text = "Label";
  st.drawing.cadAnnotations.push_back(std::move(t));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  CadBlockDefinition def;
  def.name = "PIN";
  def.content.userLinesFlat = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f};
  def.content.userLineAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(std::move(def));
  CadBlockRef ref;
  ref.defName = "PIN";
  ref.annotative = true;
  ref.xf.x = 5.f;
  ref.xf.y = 5.f;
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});

  CadAnnotation dim{};
  dim.kind = CadAnnotation::Kind::DimAligned;
  dim.annotative = true;
  dim.dimExt1X = 0.f;
  dim.dimExt1Y = 0.f;
  dim.dimExt2X = 10.f;
  dim.dimExt2Y = 0.f;
  dim.dimSignedOffset = 2.f;
  dim.insX = 5.f;
  dim.insY = 2.f;
  DimensionStyles::BakeTextOntoDimension(dim, st.drawing.activeDimensionStyle);
  AngleDisplaySettings angleSet{};
  CadDimRefreshMeasurementText(&dim, st.drawing.activeDimensionStyle, angleSet);
  st.drawing.cadAnnotations.push_back(std::move(dim));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int textCtx = 0;
  int blkCtx = 0;
  int aldimCtx = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    switch (dwg.object[i].fixedtype) {
    case DWG_TYPE_TEXTOBJECTCONTEXTDATA:
      ++textCtx;
      break;
    case DWG_TYPE_BLKREFOBJECTCONTEXTDATA:
      ++blkCtx;
      break;
    case DWG_TYPE_ALDIMOBJECTCONTEXTDATA:
      ++aldimCtx;
      break;
    default:
      break;
    }
  }
  CHECK(textCtx >= 2);
  CHECK(blkCtx >= 2);
  CHECK(aldimCtx >= 2);
  CHECK(DwgAnnotContextCountObjects(&dwg) >= 9);
  dwg_free(&dwg);
}

TEST_CASE("Annotative MULTILEADER and HATCH export annotation context (REQ-384 inc 4, issue #688)",
          "[dwg][libredwg][issue688][req384]") {
  ScratchDir dir("anno-ml-hatch-context");
  const auto p = (dir.path / "anno.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale scale1;
  scale1.name = "1:1";
  scale1.paperUnits = 1.f;
  scale1.drawingUnits = 1.f;
  CadAnnotationScale scale2;
  scale2.name = "1:20";
  scale2.paperUnits = 1.f;
  scale2.drawingUnits = 20.f;
  st.drawing.annotationScales.push_back(scale1);
  st.drawing.annotationScales.push_back(scale2);
  st.currentAnnotationScaleIndex = 0;

  CadMultileader ml{};
  ml.annotative = true;
  ml.pathXyz = {0.f, 0.f, 0.f, 12.f, 0.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.insX = 12.f;
  ml.label.insY = 0.f;
  ml.label.text = "Callout";
  ml.label.boxMinX = 12.f;
  ml.label.boxMinY = -1.f;
  ml.label.boxMaxX = 24.f;
  ml.label.boxMaxY = 1.f;
  st.drawing.cadMultileaders.push_back(std::move(ml));
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});

  CadFilledRegion fr = SquareHatchRegion(0.f, 0.f, 10.f);
  fr.annotative = true;
  st.drawing.cadFilledRegions.push_back(std::move(fr));
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int mleaderCtx = 0;
  int hatchScaleCtx = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype == DWG_TYPE_MLEADEROBJECTCONTEXTDATA) {
      ++mleaderCtx;
      const auto* context = dwg.object[i].tio.object->tio.MLEADEROBJECTCONTEXTDATA;
      REQUIRE(context->ctx.num_leaders == 1);
      CHECK(context->ctx.has_content_txt == 1);
      CHECK(libredwgcad_detail::DecodeDwgString(context->ctx.content.txt.default_text, true) == "Callout");
      REQUIRE(dwg.object[i].tio.object->ownerhandle != nullptr);
      const auto* owner = dwg_resolve_handle_silent(&dwg, dwg.object[i].tio.object->ownerhandle->absolute_ref);
      REQUIRE(owner != nullptr);
      CHECK(owner->fixedtype == DWG_TYPE_DICTIONARY);
    }
    if (dwg.object[i].fixedtype == DWG_TYPE_ANNOTSCALEOBJECTCONTEXTDATA)
      ++hatchScaleCtx;
  }
  CHECK(mleaderCtx >= 2);
  CHECK(hatchScaleCtx >= 2);
  dwg_free(&dwg);
}

TEST_CASE("DWG import reports annotation context and keeps annotative MTEXT (REQ-384 inc 4, issue #688)",
          "[dwg][libredwg][issue688][req384]") {
  ScratchDir dir("anno-mtext-import-merge");
  const auto p = (dir.path / "anno.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale scale1;
  scale1.name = "1:1";
  scale1.paperUnits = 1.f;
  scale1.drawingUnits = 1.f;
  CadAnnotationScale scale2;
  scale2.name = "1:20";
  scale2.paperUnits = 1.f;
  scale2.drawingUnits = 20.f;
  st.drawing.annotationScales.push_back(scale1);
  st.drawing.annotationScales.push_back(scale2);
  st.currentAnnotationScaleIndex = 0;
  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.text = "Merged";
  m.insX = 3.f;
  m.insY = 4.f;
  m.boxMinX = 3.f;
  m.boxMaxX = 13.f;
  m.boxMinY = 3.f;
  m.boxMaxY = 5.f;
  st.drawing.cadAnnotations.push_back(std::move(m));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  bool sawContextLog = false;
  for (const std::string& line : log) {
    if (line.find("annotation context") != std::string::npos)
      sawContextLog = true;
  }
  CHECK(sawContextLog);
  REQUIRE(in.drawing.cadAnnotations.size() == 1);
  CHECK(in.drawing.cadAnnotations[0].annotative);
  CHECK(in.drawing.cadAnnotations[0].text == "Merged");
}

TEST_CASE("R2018 export re-read preserves MTEXT and DIMENSION annotation context (REQ-384 inc 5, issue #688)",
          "[dwg][libredwg][issue688][req384]") {
  ScratchDir dir("anno-mtext-dim-ctx-rt");
  const auto p = (dir.path / "roundtrip.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale scale1;
  scale1.name = "1:1";
  scale1.paperUnits = 1.f;
  scale1.drawingUnits = 1.f;
  CadAnnotationScale scale2;
  scale2.name = "1:20";
  scale2.paperUnits = 1.f;
  scale2.drawingUnits = 20.f;
  st.drawing.annotationScales.push_back(scale1);
  st.drawing.annotationScales.push_back(scale2);
  st.currentAnnotationScaleIndex = 0;

  CadAnnotation m{};
  m.kind = CadAnnotation::Kind::Mtext;
  m.annotative = true;
  m.text = "Scale note";
  m.insX = 0.f;
  m.insY = 0.f;
  m.boxMinX = 0.f;
  m.boxMaxX = 12.f;
  m.boxMinY = -1.f;
  m.boxMaxY = 1.f;
  st.drawing.cadAnnotations.push_back(std::move(m));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  CadAnnotation dim{};
  dim.kind = CadAnnotation::Kind::DimAligned;
  dim.annotative = true;
  dim.dimExt1X = 0.f;
  dim.dimExt1Y = 0.f;
  dim.dimExt2X = 15.f;
  dim.dimExt2Y = 0.f;
  dim.dimSignedOffset = 3.f;
  dim.insX = 7.f;
  dim.insY = 3.f;
  DimensionStyles::BakeTextOntoDimension(dim, st.drawing.activeDimensionStyle);
  AngleDisplaySettings angleSet{};
  CadDimRefreshMeasurementText(&dim, st.drawing.activeDimensionStyle, angleSet);
  st.drawing.cadAnnotations.push_back(std::move(dim));
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  int mtextCtx = 0;
  int aldimCtx = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype == DWG_TYPE_MTEXTOBJECTCONTEXTDATA)
      ++mtextCtx;
    if (dwg.object[i].fixedtype == DWG_TYPE_ALDIMOBJECTCONTEXTDATA)
      ++aldimCtx;
  }
  CHECK(mtextCtx >= 2);
  CHECK(aldimCtx >= 2);
  CHECK(DwgAnnotContextCountObjects(&dwg) >= 6);
  dwg_free(&dwg);
}

TEST_CASE("DWG export loss names annotative hatch context gap (REQ-384 inc 5, issue #688)",
          "[dwg][libredwg][issue688][req384][issue614]") {
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadFilledRegion fr = SquareHatchRegion(0.f, 0.f, 8.f);
  fr.annotative = true;
  st.drawing.cadFilledRegions.push_back(std::move(fr));
  bool sawHatchContextLoss = false;
  for (const DwgExportLoss& l : ComputeDwgExportLosses(st)) {
    if (l.label.find("hatch") != std::string::npos && l.label.find("context") != std::string::npos)
      sawHatchContextLoss = true;
  }
  CHECK(sawHatchContextLoss);
}

TEST_CASE("Annotation context scan and import log (REQ-384 inc 1, issue #688)",
          "[dwg][libredwg][issue688][req384]") {
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  REQUIRE(DwgTestAddBareMtextContextObject(dwg));
  CHECK(DwgAnnotContextCountObjects(dwg) >= 1);
  DwgAnnotContextImportBegin();
  DwgAnnotContextImportScan(dwg);
  std::vector<std::string> log;
  DwgAnnotContextImportAppendLog(log);
  REQUIRE_FALSE(log.empty());
  CHECK(log.back().find("annotation context") != std::string::npos);
  dwg_free(dwg);
  std::free(dwg);
}

TEST_CASE("DWG LIGHT export from preserved state (REQ-385, issue #624)",
          "[dwg][libredwg][issue624][req385]") {
  AppCommandState st;
  CadDwgImportedLight l;
  l.name = "KeyLight";
  l.type = 2;
  l.on = true;
  l.posX = 10.0;
  l.posY = 20.0;
  l.posZ = 30.0;
  l.targetX = 10.0;
  l.targetY = 21.0;
  l.targetZ = 30.0;
  st.dwgImportedLights.push_back(l);

  ScratchDir dir("light-export");
  const auto out = (dir.path / "lights-out.dwg").string();
  st.dwgExportVersion = DwgSaveVersion::R2018;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, out.c_str(), log, /*asDxf=*/false));
  bool sawLightLog = false;
  for (const std::string& line : log) {
    if (line.find("LIGHT entit") != std::string::npos)
      sawLightLog = true;
  }
  CHECK(sawLightLog);

  Dwg_Data reread{};
  REQUIRE(dwg_read_file(out.c_str(), &reread) < DWG_ERR_CRITICAL);
  CHECK(DwgLightListCountObjects(&reread) >= 1);
  dwg_free(&reread);
}

TEST_CASE("DWG LIGHTLIST import capture and export round-trip (REQ-386, issue #715)",
          "[dwg][libredwg][issue715][req386]") {
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* mspace = dwg_model_space_object(dwg);
  REQUIRE(mspace != nullptr);
  REQUIRE(mspace->tio.object != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = mspace->tio.object->tio.BLOCK_HEADER;
  REQUIRE(DwgTestAddPointLight(dwg, static_cast<void*>(hdr), "KeyLight", 1.0, 2.0, 3.0));
  REQUIRE(DwgTestAddLightListForLights(dwg, "Default"));
  REQUIRE(DwgLightListCountObjects(dwg) >= 1);
  AppCommandState imported;
  DwgLightImportScanForTests(dwg, imported);
  CHECK(imported.dwgImportedLightListPresent);
  REQUIRE(imported.dwgImportedLights.size() == 1);
  REQUIRE(imported.dwgImportedLightList.entries.size() == 1);

  ScratchDir dir("lightlist-export");
  const auto out = (dir.path / "lightlist-out.dwg").string();
  imported.dwgExportVersion = DwgSaveVersion::R2018;
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(imported, out.c_str(), log, /*asDxf=*/false));

  Dwg_Data reread{};
  REQUIRE(dwg_read_file(out.c_str(), &reread) < DWG_ERR_CRITICAL);
  CHECK(DwgLightListCountObjects(&reread) >= 1);
  CHECK(DwgLightListRegistryEntryCount(&reread) >= 1);
  dwg_free(&reread);
  dwg_free(dwg);
  std::free(dwg);
}

TEST_CASE("Hand-built LIGHT helper encodes in memory (REQ-385, issue #624)",
          "[dwg][libredwg][issue624][req385]") {
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object* mspace = dwg_model_space_object(dwg);
  REQUIRE(mspace != nullptr);
  REQUIRE(mspace->tio.object != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = mspace->tio.object->tio.BLOCK_HEADER;
  REQUIRE(DwgTestAddPointLight(dwg, static_cast<void*>(hdr), "KeyLight", 1.0, 2.0, 3.0));
  CHECK(DwgLightCountEntities(dwg) >= 1);
  dwg_free(dwg);
  std::free(dwg);
}

TEST_CASE("DWG export loss names LIGHT/SUN below R2010 (REQ-385, issue #624)",
          "[dwg][libredwg][issue624][req385][issue614]") {
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2000;
  CadDwgImportedLight l;
  l.name = "L1";
  st.dwgImportedLights.push_back(l);
  st.dwgImportedSunPresent = true;
  st.dwgImportedLightListPresent = true;
  bool sawLoss = false;
  for (const DwgExportLoss& loss : ComputeDwgExportLosses(st)) {
    if (loss.label.find("LIGHT/SUN") != std::string::npos)
      sawLoss = true;
  }
  CHECK(sawLoss);
}

TEST_CASE("DWG export loss counts LIGHTLIST below R2010 (REQ-386, issue #715)",
          "[dwg][libredwg][issue715][req386][issue614]") {
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2000;
  st.dwgImportedLightListPresent = true;
  CHECK(DwgExportCountLightSunLosses(st) >= 1);
}

// REQ-113 / issue #765 — paper-space content through DXF export and DWG import.
namespace {

// Lists DXF entities that carry group 67 = 1 as (type, owner block-record handle).
std::vector<std::pair<std::string, std::string>> DxfPaperEntities(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::vector<std::pair<std::string, std::string>> pairs;
  std::string code, val;
  while (std::getline(in, code) && std::getline(in, val)) {
    while (!code.empty() && (code.back() == '\r' || code.back() == ' '))
      code.pop_back();
    while (!val.empty() && val.back() == '\r')
      val.pop_back();
    pairs.emplace_back(code, val);
  }
  std::vector<std::pair<std::string, std::string>> out;  // (type, layout name)
  bool inEntities = false;
  for (size_t i = 0; i < pairs.size(); ++i) {
    if (pairs[i].first == "2" && (pairs[i].second == "ENTITIES" || pairs[i].second == "BLOCKS"))
      inEntities = true;
    if (pairs[i].first == "0" && pairs[i].second == "ENDSEC")
      inEntities = false;
    if (!inEntities || pairs[i].first != "0")
      continue;
    bool paper = false;
    std::string layout;
    for (size_t j = i + 1; j < pairs.size() && pairs[j].first != "0"; ++j) {
      if (pairs[j].first == "67" && pairs[j].second == "1")
        paper = true;
      if (pairs[j].first == "330")
        layout = pairs[j].second;
    }
    if (paper)
      out.emplace_back(pairs[i].second, layout);
  }
  return out;
}

int DxfEntityIntGroup(const std::string& dxf, const std::string& entityType, int groupCode) {
  std::istringstream input(dxf);
  std::string code, value;
  std::vector<std::pair<std::string, std::string>> pairs;
  while (std::getline(input, code) && std::getline(input, value)) {
    while (!code.empty() && (code.front() == ' ' || code.front() == '\t' || code.front() == '\r'))
      code.erase(code.begin());
    while (!code.empty() && (code.back() == ' ' || code.back() == '\t' || code.back() == '\r'))
      code.pop_back();
    if (!value.empty() && value.back() == '\r') value.pop_back();
    pairs.emplace_back(code, value);
  }
  int combined = -1;
  for (size_t i = 0; i + 1 < pairs.size(); ++i) {
    if (pairs[i].first != "0" || pairs[i].second != entityType)
      continue;
    for (size_t j = i + 1; j + 1 < pairs.size() && pairs[j].first != "0"; ++j) {
      if (pairs[j].first == std::to_string(groupCode)) {
        try {
          const int parsed = std::stoi(pairs[j].second);
          combined = combined < 0 ? parsed : (combined | parsed);
        } catch (...) {
        }
        break;
      }
    }
  }
  return combined;
}

std::pair<size_t, size_t> DxfBlockDefinitionRange(const std::string& dxf, const std::string& name) {
  struct Pair {
    std::string code;
    std::string value;
    size_t offset;
  };
  std::istringstream input(dxf);
  std::vector<Pair> pairs;
  std::string code, value;
  size_t offset = 0;
  while (std::getline(input, code) && std::getline(input, value)) {
    const size_t pairOffset = offset;
    offset += code.size() + 1 + value.size() + 1;
    auto trim = [](std::string& s) {
      const size_t first = s.find_first_not_of(" \t\r");
      if (first == std::string::npos) {
        s.clear();
        return;
      }
      s = s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
    };
    trim(code);
    trim(value);
    pairs.push_back({std::move(code), std::move(value), pairOffset});
  }
  for (size_t i = 0; i + 1 < pairs.size(); ++i) {
    if (pairs[i].code != "0" || pairs[i].value != "BLOCK")
      continue;
    size_t headerEnd = i + 1;
    bool matches = false;
    while (headerEnd < pairs.size() && pairs[headerEnd].code != "0") {
      if (pairs[headerEnd].code == "2" && pairs[headerEnd].value == name)
        matches = true;
      ++headerEnd;
    }
    if (!matches) continue;
    for (size_t end = headerEnd; end < pairs.size(); ++end) {
      if (pairs[end].code == "0" && pairs[end].value == "ENDBLK")
        return {pairs[i].offset, pairs[end].offset};
    }
  }
  return {std::string::npos, std::string::npos};
}

PaperLayout MakePaperLayoutWithEveryType(const char* name) {
  PaperLayout L;
  L.name = name;
  L.paperLines = {1.f, 1.f, 0.f, 5.f, 1.f, 0.f};
  L.paperLineAttrs.resize(1);
  L.paperCircles = {3.f, 3.f, 0.5f};
  L.paperCircleAttrs.resize(1);
  CadArc arc{};
  arc.cx = 4.0;
  arc.cy = 4.0;
  arc.r = 1.0;
  arc.startRad = 0.0;
  arc.sweepRad = 1.5;
  L.paperArcs.push_back(arc);
  L.paperArcAttrs.resize(1);
  CadEllipse el{};
  el.cx = 6.0;
  el.cy = 2.0;
  el.majVx = 1.f;
  el.majVy = 0.f;
  el.ratio = 0.5f;
  L.paperEllipses.push_back(el);
  L.paperEllAttrs.resize(1);
  L.paperPolyOffsets = {0, 3};
  L.paperPolyVerts = {1.f, 6.f, 0.f, 2.f, 7.f, 0.f, 3.f, 6.f, 0.f};
  L.paperPolyClosed = {1};
  L.paperPolyAttrs.resize(1);
  CadAnnotation t{};
  t.kind = CadAnnotation::Kind::Text;
  t.insX = 2.f;
  t.insY = 8.f;
  t.plottedHeightInches = 0.125f;
  t.text = "TITLE";
  L.paperTexts.push_back(t);
  CadAnnotation m = t;
  m.kind = CadAnnotation::Kind::Mtext;
  m.insY = 9.f;
  m.boxMinX = 2.f;
  m.boxMaxX = 5.f;
  m.text = "NOTES";
  L.paperTexts.push_back(m);
  L.paperTextAttrs.resize(2);
  Viewport vp;
  L.viewports.push_back(vp);
  return L;
}

}  // namespace

TEST_CASE("DXF export writes every paper-space entity type tagged with its layout (issue #765)",
          "[dxf][paperspace][issue765]") {
  ScratchDir dir("p765dxf");
  const auto p = (dir.path / "paper.dxf").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.paperLayouts.push_back(MakePaperLayoutWithEveryType("Sheet A"));
  st.drawing.paperLayouts.push_back(MakePaperLayoutWithEveryType("Sheet B"));
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));

  const auto ents = DxfPaperEntities(p);
  std::vector<std::string> owners;  // one block record per layout
  for (const auto& e : ents)
    if (std::find(owners.begin(), owners.end(), e.second) == owners.end())
      owners.push_back(e.second);
  REQUIRE(owners.size() == 2);
  for (const std::string& owner : owners) {
    for (const char* type :
         {"LINE", "CIRCLE", "ARC", "ELLIPSE", "LWPOLYLINE", "TEXT", "MTEXT", "VIEWPORT"}) {
      INFO(owner << " " << type);
      CHECK(std::count(ents.begin(), ents.end(), std::make_pair(std::string(type), owner)) == 1);
    }
  }
  CHECK(ents.size() == 16);
  // The model-space line is still model space (no group 67).
  const std::string text = [&] {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
  }();
  CHECK(text.find("\r\n*Paper_Space0\r\n") != std::string::npos);  // second layout's own block
  CHECK(text.find("\r\nACAD_LAYOUT\r\n") != std::string::npos);
  CHECK(text.find("\r\nSheet B\r\n") != std::string::npos);
}

TEST_CASE("DXF import restores paper entity types into the matching layouts (issue #781)",
          "[dxf][paperspace][issue781]") {
  ScratchDir dir("issue781paperimport");
  const auto path = (dir.path / "paper-import.dxf").string();
  AppCommandState source;
  OneLine(source);
  PaperLayout first = MakePaperLayoutWithEveryType("Import A");
  PaperLayout second = MakePaperLayoutWithEveryType("Import B");
  second.paperLines[0] += 20.f;
  second.paperCircles[0] += 20.f;
  second.paperArcs[0].cx += 20.f;
  second.paperEllipses[0].cx += 20.f;
  second.paperPolyVerts[0] += 20.f;
  second.paperTexts[0].insX += 20.f;
  source.drawing.paperLayouts = {first, second};

  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(source, path.c_str(), log));
  {
    std::ifstream input(path, std::ios::binary);
    std::string text(std::istreambuf_iterator<char>(input), {});
    const size_t entities = text.find("2\r\nENTITIES\r\n");
    REQUIRE(entities != std::string::npos);
    const size_t endEntities = text.find("0\r\nENDSEC\r\n", entities);
    REQUIRE(endEntities != std::string::npos);
    text.insert(endEntities, "0\r\n3DSOLID\r\n5\r\nF00DBEEF\r\n67\r\n1\r\n410\r\nImport A\r\n8\r\n0\r\n");
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    REQUIRE(output.good());
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
  }
  AppCommandState imported;
  REQUIRE(ImportDxfFile(imported, path.c_str(), log));
  CHECK(std::any_of(log.begin(), log.end(), [](const std::string& entry) {
    return entry.find("paper-space \"3DSOLID\" × 1") != std::string::npos;
  }));
  REQUIRE(imported.drawing.paperLayouts.size() == 2);

  const auto checkLayout = [&](const PaperLayout& actual, const PaperLayout& expected) {
    INFO("layout " << expected.name);
    CHECK(actual.name == expected.name);
    REQUIRE(actual.paperLines.size() == expected.paperLines.size());
    CHECK(actual.paperLines[0] == Catch::Approx(expected.paperLines[0]).margin(0.001f));
    CHECK(actual.paperLines[3] == Catch::Approx(expected.paperLines[3]).margin(0.001f));
    REQUIRE(actual.paperCircles.size() == expected.paperCircles.size());
    CHECK(actual.paperCircles[0] == Catch::Approx(expected.paperCircles[0]).margin(0.001f));
    REQUIRE(actual.paperArcs.size() == 1);
    CHECK(actual.paperArcs[0].cx == Catch::Approx(expected.paperArcs[0].cx).margin(0.001f));
    REQUIRE(actual.paperEllipses.size() == 1);
    CHECK(actual.paperEllipses[0].cx == Catch::Approx(expected.paperEllipses[0].cx).margin(0.001f));
    REQUIRE(actual.paperPolyOffsets.size() == expected.paperPolyOffsets.size());
    CHECK(actual.paperPolyVerts[0] == Catch::Approx(expected.paperPolyVerts[0]).margin(0.001f));
    REQUIRE(actual.paperTexts.size() >= 2);
    CHECK(actual.paperTexts[0].text == expected.paperTexts[0].text);
    CHECK(actual.paperTexts[0].insX == Catch::Approx(expected.paperTexts[0].insX).margin(0.001f));
    CHECK(std::any_of(actual.paperTexts.begin(), actual.paperTexts.end(), [&](const CadAnnotation& text) {
      return text.kind == CadAnnotation::Kind::Mtext && text.text == "NOTES";
    }));
    REQUIRE(actual.viewports.size() == 1);
    CHECK(actual.viewports[0].paperWIn == Catch::Approx(expected.viewports[0].paperWIn).margin(0.001f));
  };
  checkLayout(imported.drawing.paperLayouts[0], first);
  checkLayout(imported.drawing.paperLayouts[1], second);
}

TEST_CASE("DXF export writes block definitions and model/paper INSERT references (issue #780)",
          "[dxf][paperspace][block][issue780]") {
  ScratchDir dir("issue780blk");
  const auto p = (dir.path / "blocks.dxf").string();
  AppCommandState st;
  OneLine(st);
  CadBlockDefinition def;
  def.id = 7;
  def.name = "TitleBlock";
  def.baseX = 1.f;
  def.baseY = 2.f;
  def.content.userLinesFlat = {1.0, 2.0, 0.0, 11.0, 2.0, 0.0};
  def.content.userLineAttrs.resize(1);
  def.content.cadAnnotations.push_back(CadAnnotation{});
  def.content.cadAnnotations.back().kind = CadAnnotation::Kind::Text;
  def.content.cadAnnotations.back().text = "SHEET A";
  def.content.cadAnnotations.back().insX = 3.f;
  def.content.cadAnnotations.back().insY = 4.f;
  def.content.cadAnnotations.back().plottedHeightInches = 0.25f;
  def.content.cadAnnotationAttrs.resize(1);
  def.content.userCirclesCxCyZR = {5.0, 6.0, 0.0, 2.0};
  def.content.userCircleNormals = {0.f, 1.f, 0.f};
  st.drawing.blockDefs.push_back(def);
  CadBlockRef modelRef;
  modelRef.defName = "TitleBlock";
  modelRef.xf.x = 100.f;
  modelRef.xf.y = 200.f;
  modelRef.xf.sx = 2.f;
  modelRef.xf.sy = 3.f;
  modelRef.xf.rotX = 0.2f;
  modelRef.xf.rotY = -0.35f;
  modelRef.xf.rotZ = 0.5f;
  st.drawing.cadBlockRefs.push_back(modelRef);
  EntityAttributes modelRefAttr;
  modelRefAttr.layer = "MODEL_INSERTS";
  st.drawing.cadBlockRefAttrs.push_back(modelRefAttr);
  PaperLayout first = MakePaperLayoutWithEveryType("Sheet A");
  CadBlockRef paperRef;
  paperRef.defName = "TitleBlock";
  paperRef.xf.x = 5.f;
  paperRef.xf.y = 6.f;
  paperRef.xf.rotX = -0.15f;
  paperRef.xf.rotY = 0.27f;
  first.paperBlockRefs.push_back(paperRef);
  EntityAttributes paperRefAttr;
  paperRefAttr.layer = "SHEET_INSERTS";
  first.paperBlockRefAttrs.push_back(paperRefAttr);
  // Identical block transforms are still distinct source entities when their attributes differ.
  first.paperBlockRefs.push_back(paperRef);
  EntityAttributes duplicatePaperRefAttr;
  duplicatePaperRefAttr.layer = "SHEET_INSERTS_ALT";
  first.paperBlockRefAttrs.push_back(duplicatePaperRefAttr);
  st.drawing.paperLayouts.push_back(first);
  PaperLayout second;
  second.name = "Sheet B";
  paperRef.xf.x = 15.f;
  second.paperBlockRefs.push_back(paperRef);
  second.paperBlockRefAttrs.push_back(EntityAttributes{});
  st.drawing.paperLayouts.push_back(second);

  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  CHECK(LogContains(log, "1 unsupported block member(s)"));
  if (const char* fixturePath = std::getenv("GOSURVEY_ISSUE780_FIXTURE"); fixturePath && *fixturePath) {
    const std::filesystem::path fixture(fixturePath);
    std::error_code ec;
    std::filesystem::create_directories(fixture.parent_path(), ec);
    REQUIRE_FALSE(ec);
    std::filesystem::copy_file(p, fixture, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE_FALSE(ec);
  }
  const auto entities = DxfPaperEntities(p);
  CHECK(std::count_if(entities.begin(), entities.end(), [](const auto& e) { return e.first == "INSERT"; }) == 3);
  CHECK_FALSE(LogContains(log, "no matching block definition"));

  std::ifstream file(p, std::ios::binary);
  std::string text(std::istreambuf_iterator<char>(file), {});
  CHECK(text.find("\r\nTitleBlock\r\n") != std::string::npos);
  CHECK(text.find("\r\nSHEET A\r\n") != std::string::npos);
  CHECK(text.find("\r\n*Paper_Space0\r\n") != std::string::npos);
  CHECK(text.find("\r\nSheet B\r\n") != std::string::npos);

  // A SOLID HATCH inside a block cannot be represented by CadBlockContent today. Import must report
  // the unsupported fill rather than silently dropping it.
  const auto [titleBlock, endBlock] = DxfBlockDefinitionRange(text, "TitleBlock");
  REQUIRE(titleBlock != std::string::npos);
  REQUIRE(endBlock != std::string::npos);
  CHECK(text.substr(titleBlock, endBlock - titleBlock).find("\r\nCIRCLE\r\n") == std::string::npos);
  const std::string linearSpline =
      "0\r\nSPLINE\r\n100\r\nAcDbEntity\r\n8\r\n0\r\n100\r\nAcDbSpline\r\n"
      "70\r\n0\r\n71\r\n1\r\n72\r\n4\r\n73\r\n2\r\n74\r\n0\r\n"
      "40\r\n0\r\n40\r\n0\r\n40\r\n1\r\n40\r\n1\r\n"
      "10\r\n0\r\n20\r\n0\r\n30\r\n0\r\n10\r\n1\r\n20\r\n1\r\n30\r\n0\r\n";
  text.insert(endBlock, linearSpline);
  const std::string solidHatch =
      "0\r\nHATCH\r\n100\r\nAcDbEntity\r\n8\r\n0\r\n100\r\nAcDbHatch\r\n2\r\nSOLID\r\n"
      "70\r\n1\r\n71\r\n0\r\n91\r\n1\r\n92\r\n2\r\n72\r\n0\r\n73\r\n1\r\n93\r\n4\r\n"
      "10\r\n0\r\n20\r\n0\r\n10\r\n10\r\n20\r\n0\r\n10\r\n10\r\n20\r\n10\r\n"
      "10\r\n0\r\n20\r\n10\r\n97\r\n0\r\n75\r\n0\r\n76\r\n1\r\n98\r\n0\r\n";
  text.insert(endBlock, solidHatch);
  REQUIRE(text.find(solidHatch, titleBlock) != std::string::npos);
  {
    std::ofstream output(p, std::ios::binary | std::ios::trunc);
    REQUIRE(output.good());
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
  }

  AppCommandState imported;
  REQUIRE(ImportDxfFile(imported, p.c_str(), log));
  CHECK(LogContains(log, "block definition 'TitleBlock' skipped 2 unsupported entity/entities (HATCH × 1, SPLINE × 1)"));
  REQUIRE(imported.drawing.blockDefs.size() == 1);
  CHECK(imported.drawing.blockDefs[0].name == "TitleBlock");
  REQUIRE(imported.drawing.cadBlockRefs.size() == 1);
  CHECK(imported.drawing.cadBlockRefs[0].defName == "TitleBlock");
  CHECK(imported.drawing.cadBlockRefs[0].xf.x == Catch::Approx(100.f).margin(0.001f));
  CHECK(imported.drawing.cadBlockRefs[0].xf.y == Catch::Approx(200.f).margin(0.001f));
  CHECK(imported.drawing.cadBlockRefs[0].xf.sx == Catch::Approx(2.f).margin(0.001f));
  CHECK(imported.drawing.cadBlockRefs[0].xf.sy == Catch::Approx(3.f).margin(0.001f));
  CHECK((imported.drawing.cadBlockRefs[0].xf.rotX == Catch::Approx(0.2f).margin(0.001f) &&
         imported.drawing.cadBlockRefs[0].xf.rotY == Catch::Approx(-0.35f).margin(0.001f) &&
         imported.drawing.cadBlockRefs[0].xf.rotZ == Catch::Approx(0.5f).margin(0.001f)));
  REQUIRE(imported.drawing.cadBlockRefAttrs.size() == 1);
  CHECK(imported.drawing.cadBlockRefAttrs[0].layer == "MODEL_INSERTS");
  REQUIRE(imported.drawing.paperLayouts.size() == 2);
  REQUIRE(imported.drawing.paperLayouts[0].paperBlockRefs.size() == 2);
  REQUIRE(imported.drawing.paperLayouts[1].paperBlockRefs.size() == 1);
  REQUIRE(imported.drawing.paperLayouts[0].paperBlockRefAttrs.size() == 2);
  CHECK(imported.drawing.paperLayouts[0].paperBlockRefAttrs[0].layer == "SHEET_INSERTS");
  CHECK(imported.drawing.paperLayouts[0].paperBlockRefs[0].xf.x == Catch::Approx(5.f).margin(0.001f));
  CHECK((imported.drawing.paperLayouts[0].paperBlockRefs[0].xf.rotX == Catch::Approx(-0.15f).margin(0.001f) &&
         imported.drawing.paperLayouts[0].paperBlockRefs[0].xf.rotY == Catch::Approx(0.27f).margin(0.001f) &&
         imported.drawing.paperLayouts[0].paperBlockRefs[0].xf.rotZ == Catch::Approx(0.f).margin(0.001f)));
  CHECK(imported.drawing.paperLayouts[0].paperBlockRefs[1].xf.x == Catch::Approx(5.f).margin(0.001f));
  CHECK(imported.drawing.paperLayouts[0].paperBlockRefAttrs[1].layer == "SHEET_INSERTS_ALT");
  CHECK(imported.drawing.paperLayouts[1].paperBlockRefs[0].xf.x == Catch::Approx(15.f).margin(0.001f));
}

TEST_CASE("DXF export preserves nested block references and skips missing or cyclic nested references (issue #780)",
          "[dxf][block][issue780]") {
  ScratchDir dir("issue780nested");
  const auto p = (dir.path / "nested.dxf").string();
  AppCommandState st;
  OneLine(st);

  CadBlockDefinition outer;
  outer.id = 1;
  outer.name = "Outer";
  CadBlockNested innerRef;
  innerRef.defName = "Inner";
  innerRef.xf.x = 2.f;
  innerRef.xf.y = 3.f;
  innerRef.xf.sx = 1.5f;
  innerRef.xf.sy = 0.75f;
  innerRef.xf.rotX = 0.4f;
  innerRef.xf.rotY = -0.3f;
  innerRef.xf.rotZ = 0.25f;
  innerRef.attrs.layer = "NESTED_INSERTS";
  innerRef.attrs.color = "#12AB34";
  innerRef.attrs.linetype = "DASHED";
  outer.content.nested.push_back(innerRef);
  CadBlockNested missingRef;
  missingRef.defName = "Missing";
  outer.content.nested.push_back(missingRef);

  CadBlockDefinition inner;
  inner.id = 2;
  inner.name = "Inner";
  inner.content.userLinesFlat = {0., 0., 0., 1., 0., 0.};
  inner.content.userLineAttrs.resize(1);
  CadBlockNested cycleRef;
  cycleRef.defName = "Outer";
  inner.content.nested.push_back(cycleRef);
  st.drawing.blockDefs = {outer, inner};
  std::vector<std::string> log;
  AppCommandState jsonRoundTrip;
  REQUIRE(LoadGoSurveyFromJsonUtf8(jsonRoundTrip, SerializeGoSurveyJson(st), log));
  REQUIRE(jsonRoundTrip.drawing.blockDefs.size() == 2);
  REQUIRE(jsonRoundTrip.drawing.blockDefs[0].content.nested.size() == 2);
  CHECK((jsonRoundTrip.drawing.blockDefs[0].content.nested[0].attrs.layer == "NESTED_INSERTS" &&
         jsonRoundTrip.drawing.blockDefs[0].content.nested[0].attrs.color == "#12AB34"));
  CadBlockRef root;
  root.defName = "Outer";
  st.drawing.cadBlockRefs.push_back(root);
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  CadBlockRef missingRoot;
  missingRoot.defName = "MissingRoot";
  st.drawing.cadBlockRefs.push_back(missingRoot);
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  CadBlockRef invalidRoot;
  invalidRoot.defName = "Outer";
  invalidRoot.xf.x = std::nanf("");
  st.drawing.cadBlockRefs.push_back(invalidRoot);
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});

  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  CHECK(LogContains(log, "skipped 2 model-space and 0 paper-space INSERT(s)"));
  CHECK(LogContains(log, "1 nested INSERT(s) with missing definitions, 1 cyclic nested INSERT(s)"));

  AppCommandState imported;
  REQUIRE(ImportDxfFile(imported, p.c_str(), log));
  REQUIRE(imported.drawing.cadBlockRefs.size() == 1);
  REQUIRE(imported.drawing.blockDefs.size() == 2);
  const auto outerIt = std::find_if(imported.drawing.blockDefs.begin(), imported.drawing.blockDefs.end(),
                                    [](const CadBlockDefinition& def) { return def.name == "Outer"; });
  const auto innerIt = std::find_if(imported.drawing.blockDefs.begin(), imported.drawing.blockDefs.end(),
                                    [](const CadBlockDefinition& def) { return def.name == "Inner"; });
  REQUIRE(outerIt != imported.drawing.blockDefs.end());
  REQUIRE(innerIt != imported.drawing.blockDefs.end());
  REQUIRE(outerIt->content.nested.size() == 1);
  CHECK(outerIt->content.nested[0].defName == "Inner");
  CHECK(outerIt->content.nested[0].xf.x == Catch::Approx(2.f).margin(0.001f));
  CHECK(outerIt->content.nested[0].xf.y == Catch::Approx(3.f).margin(0.001f));
  CHECK(outerIt->content.nested[0].xf.sx == Catch::Approx(1.5f).margin(0.001f));
  CHECK(outerIt->content.nested[0].xf.sy == Catch::Approx(0.75f).margin(0.001f));
  CHECK((outerIt->content.nested[0].xf.rotX == Catch::Approx(0.4f).margin(0.001f) &&
         outerIt->content.nested[0].xf.rotY == Catch::Approx(-0.3f).margin(0.001f) &&
         outerIt->content.nested[0].xf.rotZ == Catch::Approx(0.25f).margin(0.001f)));
  CHECK((outerIt->content.nested[0].attrs.layer == "NESTED_INSERTS" &&
         outerIt->content.nested[0].attrs.color == "#12AB34" &&
         outerIt->content.nested[0].attrs.linetype == "DASHED"));
  CHECK(innerIt->content.nested.empty());
}

TEST_CASE("DXF export without paper layouts writes no paper-space entities (issue #765)",
          "[dxf][paperspace][issue765]") {
  ScratchDir dir("p765none");
  const auto p = (dir.path / "none.dxf").string();
  AppCommandState st;
  OneLine(st);
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  if (const char* fixturePath = std::getenv("GOSURVEY_ISSUE780_BASELINE_FIXTURE"); fixturePath && *fixturePath) {
    const std::filesystem::path fixture(fixturePath);
    std::error_code ec;
    std::filesystem::create_directories(fixture.parent_path(), ec);
    REQUIRE_FALSE(ec);
    std::filesystem::copy_file(p, fixture, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE_FALSE(ec);
  }
  CHECK(DxfPaperEntities(p).empty());
}

TEST_CASE("DWG import names each skipped paper-space type on a real sheet (issue #765)",
          "[dwg][libredwg][paperspace][issue765]") {
  const std::string p = SamplePath("duke-main-clean-r2018.dwg");
  REQUIRE(std::filesystem::exists(p));
  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  size_t texts = 0, curves = 0, polys = 0, lines = 0;
  for (const PaperLayout& L : in.drawing.paperLayouts) {
    texts += L.paperTexts.size();
    curves += L.paperCircles.size() / 3 + L.paperArcs.size() + L.paperEllipses.size();
    polys += L.paperPolyAttrs.size();
    lines += L.paperLines.size() / 6;
    CHECK(L.paperCircleAttrs.size() == L.paperCircles.size() / 3);
    CHECK(L.paperTextAttrs.size() == L.paperTexts.size());
    CHECK(L.paperPolyAttrs.size() == (L.paperPolyOffsets.empty() ? 0 : L.paperPolyOffsets.size() - 1));
  }
  INFO("lines=" << lines << " texts=" << texts << " curves=" << curves << " polys=" << polys);
  // Issue #768: the sheet's fills now import as paper fills (they used to be skipped by name);
  // whatever is still outside the set (points, a table) stays named by type (REQ-201).
  size_t fills = 0;
  for (const PaperLayout& L : in.drawing.paperLayouts)
    fills += L.paperFilledRegions.size();
  CHECK(lines > 0);
  CHECK(fills > 0);
  // REQ-113 acceptance 2: the sheet's own text, curves and polylines now arrive (the reader used to
  // drop every paper-space entity it flagged as sheet content).
  CHECK(texts + curves + polys > 0);
  for (const std::string& l : log)
    CHECK(l.find("unsupported type HATCH") == std::string::npos);
}

// The Duke sheet has only LINE/VIEWPORT/INSERT plus HATCH/POINT/table on its paper space, so it cannot
// exercise the new readers. The DWG exporter now writes the whole paper-space set, so this is a real
// GoSurvey -> DWG -> GoSurvey round trip of every type.
TEST_CASE("DWG round-trips every paper-space entity type (issue #765)",
          "[dwg][libredwg][paperspace][issue765]") {
  ScratchDir dir("p765dwg");
  const auto p = (dir.path / "paper.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.paperLayouts.push_back(MakePaperLayoutWithEveryType("Sheet A"));
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  AppCommandState in;
  log.clear();
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  std::string allLog;
  for (const std::string& l : log)
    allLog += l + " | ";
  INFO(allLog);
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  const PaperLayout& L = in.drawing.paperLayouts[0];
  CHECK(L.name == "Sheet A");
  CHECK(L.paperLines.size() == 6);
  REQUIRE(L.paperCircles.size() == 3);
  CHECK(L.paperCircles[0] == Catch::Approx(3.f).margin(0.01f));
  CHECK(L.paperCircles[1] == Catch::Approx(3.f).margin(0.01f));
  CHECK(L.paperCircles[2] == Catch::Approx(0.5f).margin(0.01f));
  REQUIRE(L.paperArcs.size() == 1);
  CHECK(L.paperArcs[0].cx == Catch::Approx(4.0).margin(0.01));
  CHECK(L.paperArcs[0].r == Catch::Approx(1.0).margin(0.01));
  CHECK(L.paperArcs[0].sweepRad == Catch::Approx(1.5).margin(0.01));
  REQUIRE(L.paperEllipses.size() == 1);
  CHECK(L.paperEllipses[0].cx == Catch::Approx(6.0).margin(0.01));
  CHECK(L.paperEllipses[0].ratio == Catch::Approx(0.5).margin(0.01));
  REQUIRE(L.paperPolyAttrs.size() == 1);
  CHECK(L.paperPolyOffsets.back() == 3);
  CHECK(L.paperPolyClosed[0] == 1);
  CHECK(L.paperPolyVerts[4] == Catch::Approx(7.f).margin(0.01f));
  REQUIRE(L.paperTexts.size() == 2);
  bool sawText = false, sawMtext = false;
  for (const CadAnnotation& a : L.paperTexts) {
    if (a.kind == CadAnnotation::Kind::Text) {
      sawText = true;
      CHECK(a.text == "TITLE");
      CHECK(a.plottedHeightInches == Catch::Approx(0.125f).margin(0.001f));
    } else {
      sawMtext = true;
      CHECK(a.text.find("NOTES") != std::string::npos);
    }
  }
  CHECK(sawText);
  CHECK(sawMtext);
  CHECK(L.viewports.size() == 1);
  // Nothing landed in model space by mistake.
  CHECK(in.drawing.userCirclesCxCyZR.empty());
  CHECK(in.drawing.userArcs.empty());
  CHECK(in.drawing.cadAnnotations.empty());
  CHECK(L.paperCircleAttrs.size() == 1);
  CHECK(L.paperTextAttrs.size() == 2);
}

TEST_CASE("A DXF with paper space still re-imports (issue #765)", "[dxf][libredwg][paperspace][issue765]") {
  ScratchDir dir("p765re");
  const auto p = (dir.path / "paper.dxf").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.paperLayouts.push_back(MakePaperLayoutWithEveryType("Sheet A"));
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  AppCommandState in;
  log.clear();
  const bool ok = ImportDxfFile(in, p.c_str(), log);
  for (const std::string& l : log)
    UNSCOPED_INFO(l);
  REQUIRE(ok);
  CHECK(in.drawing.userLinesFlat.size() == 6);
}

// Issue #768 / REQ-113 (D-2026-10-20-a): paper-space fills and multileaders reach the DWG's own
// paper-space entities and read back onto the same layout.
TEST_CASE("Paper-space HATCH and MULTILEADER round-trip through DWG (issue #768)",
          "[dwg][libredwg][req113][issue768]") {
  for (const DwgSaveVersion ver : {DwgSaveVersion::R2018, DwgSaveVersion::R2000}) {
    ScratchDir dir("dwg-paper-fill-leader");
    const auto p = (dir.path / "paper-fill-leader.dwg").string();
    AppCommandState st;
    st.dwgExportVersion = ver;
    PaperLayout sheet;
    sheet.name = "Sheet1";
    sheet.paperFilledRegions.push_back(SquareHatchRegion(1.f, 1.f, 2.f));
    sheet.paperFilledRegionAttrs.push_back(EntityAttributes{});
    CadMultileader ml{};
    ml.pathXyz = {1.f, 5.f, 0.f, 3.f, 5.f, 0.f};
    ml.label.kind = CadAnnotation::Kind::Mtext;
    ml.label.insX = 3.f;
    ml.label.insY = 5.f;
    ml.label.text = "SEE NOTE 4";
    ml.label.plottedHeightInches = 0.1f;
    ml.label.boxMinX = 3.f;
    ml.label.boxMinY = 4.9f;
    ml.label.boxMaxX = 6.f;
    ml.label.boxMaxY = 5.1f;
    sheet.paperMultileaders.push_back(ml);
    sheet.paperMultileaderAttrs.push_back(EntityAttributes{});
    st.drawing.paperLayouts.push_back(std::move(sheet));
    std::vector<std::string> log;
    REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
    AppCommandState in;
    REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
    REQUIRE(in.drawing.paperLayouts.size() == 1);
    const PaperLayout& back = in.drawing.paperLayouts[0];
    for (const std::string& l : log) UNSCOPED_INFO(l);
    UNSCOPED_INFO("hatch objs=" << CountDwgFixedType(p.c_str(), DWG_TYPE_HATCH));
    REQUIRE(back.paperFilledRegions.size() == 1);
    CHECK(back.paperFilledRegions[0].vertsXyz.size() >= 12);
    CHECK(back.paperFilledRegions[0].vertsXyz[0] == Catch::Approx(1.0).margin(0.001));
    REQUIRE(back.paperMultileaders.size() == 1);
    CHECK(back.paperMultileaders[0].pathXyz[0] == Catch::Approx(1.f).margin(0.001f));
    CHECK(back.paperMultileaders[0].pathXyz[1] == Catch::Approx(5.f).margin(0.001f));
    CHECK(back.paperMultileaders[0].label.text.find("SEE NOTE") != std::string::npos);
    CHECK(in.drawing.cadFilledRegions.empty());
    CHECK(in.drawing.cadMultileaders.empty());
  }
}

// Issue #768 / REQ-113 (D-2026-10-20-a): the sheet's size and orientation and each viewport's view
// direction, frozen layers, lock and on/off survive DWG save then open.
TEST_CASE("Paper size, orientation and viewport state round-trip through DWG (issue #768)",
          "[dwg][libredwg][req113][issue768]") {
  ScratchDir dir("dwg-paper-setup");
  const auto p = (dir.path / "paper-setup.dwg").string();
  AppCommandState st;
  CadLayerRow walls;
  walls.name = "Walls";
  st.drawing.drawingLayerTable.push_back(walls);
  st.drawing.annotationScales = {{"1:50", 1.f, 50.f}};
  PaperLayout sheet;
  sheet.name = "Big";
  sheet.portraitWidthIn = 60.f;  // a custom 60 x 80 in landscape sheet, not a preset
  sheet.portraitHeightIn = 80.f;
  sheet.landscape = true;
  sheet.presetIdx = -1;
  Viewport vp;
  vp.paperXIn = 5.f;
  vp.paperYIn = 5.f;
  vp.paperWIn = 60.f;  // wider than 50 in: used to be dropped as "chrome"
  vp.paperHIn = 40.f;
  vp.scaleModelPerPaperIn = 20.f;
  vp.annotationScaleName = "1:50";
  vp.camAzimuthDeg = 30.f;
  vp.camElevationDeg = 40.f;
  vp.camRollDeg = 10.f;
  vp.frozenLayers = {"Walls"};
  vp.clipBoundary = {{2.f, 2.f, 0.25f}, {12.f, 2.f, 0.f}, {5.f, 10.f, 0.f}};
  vp.locked = true;
  vp.on = false;
  sheet.viewports.push_back(vp);
  st.drawing.paperLayouts.push_back(std::move(sheet));
  PaperLayout portrait;
  portrait.name = "Tall";
  portrait.portraitWidthIn = 8.5f;
  portrait.portraitHeightIn = 11.f;
  portrait.landscape = false;
  portrait.presetIdx = 0;
  st.drawing.paperLayouts.push_back(std::move(portrait));
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.paperLayouts.size() == 2);
  const PaperLayout& big = in.drawing.paperLayouts[0];
  CHECK(big.sheetWidthIn() == Catch::Approx(80.f).margin(0.01f));
  CHECK(big.sheetHeightIn() == Catch::Approx(60.f).margin(0.01f));
  CHECK(big.landscape);
  UNSCOPED_INFO("VIEWPORT objs=" << CountDwgFixedType(p.c_str(), DWG_TYPE_VIEWPORT));
  REQUIRE(big.viewports.size() == 1);
  const Viewport& v = big.viewports[0];
  CHECK(v.paperWIn == Catch::Approx(60.f).margin(0.01f));
  CHECK(v.camAzimuthDeg == Catch::Approx(30.f).margin(0.01f));
  CHECK(v.camElevationDeg == Catch::Approx(40.f).margin(0.01f));
  CHECK(v.camRollDeg == Catch::Approx(10.f).margin(0.01f));
  CHECK(v.locked);
  CHECK_FALSE(v.on);
  REQUIRE(v.clipBoundary.size() == 3);
  CHECK(v.clipBoundary[0].xIn == Catch::Approx(2.f).margin(0.01f));
  CHECK(v.clipBoundary[0].yIn == Catch::Approx(2.f).margin(0.01f));
  CHECK(v.clipBoundary[0].bulge == Catch::Approx(0.25f).margin(0.001f));
  REQUIRE(v.frozenLayers.size() == 1);
  CHECK(v.frozenLayers[0] == "Walls");
  const PaperLayout& tall = in.drawing.paperLayouts[1];
  CHECK_FALSE(tall.landscape);
  CHECK(tall.sheetWidthIn() == Catch::Approx(8.5f).margin(0.01f));
  CHECK(tall.sheetHeightIn() == Catch::Approx(11.f).margin(0.01f));
  CHECK(tall.presetIdx == 0);
}

// Issue #768 / REQ-113 (D-2026-10-20-a): the DXF path (DxfIo, the app's own DXF reader and writer)
// carries the whole paper-space set: fills, sheet size and orientation, viewport state, and layouts
// beyond the first. Its paper-space multileader comes back as a LEADER plus its label.
TEST_CASE("DXF round-trips paper-space fills, sheet setup and viewport state (issue #768)",
          "[dxf][req113][issue768]") {
  ScratchDir dir("dxf-paper-768");
  const auto p = (dir.path / "paper-768.dxf").string();
  AppCommandState st;
  CadLayerRow walls;
  walls.name = "Walls";
  st.drawing.drawingLayerTable.push_back(walls);
  st.drawing.annotationScales = {{"1:50", 1.f, 50.f}};
  PaperLayout sheet;
  sheet.name = "Big";
  sheet.portraitWidthIn = 24.f;
  sheet.portraitHeightIn = 36.f;
  sheet.landscape = true;
  sheet.presetIdx = -1;
  sheet.paperFilledRegions.push_back(SquareHatchRegion(1.f, 1.f, 2.f));
  sheet.paperFilledRegionAttrs.push_back(EntityAttributes{});
  CadMultileader ml{};
  ml.pathXyz = {1.f, 5.f, 0.f, 3.f, 5.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.insX = 3.f;
  ml.label.insY = 5.f;
  ml.label.text = "SEE NOTE 4";
  ml.label.plottedHeightInches = 0.1f;
  ml.label.boxMinX = 3.f;
  ml.label.boxMinY = 4.9f;
  ml.label.boxMaxX = 6.f;
  ml.label.boxMaxY = 5.1f;
  sheet.paperMultileaders.push_back(ml);
  sheet.paperMultileaderAttrs.push_back(EntityAttributes{});
  Viewport vp;
  vp.paperXIn = 2.f;
  vp.paperYIn = 2.f;
  vp.paperWIn = 20.f;
  vp.paperHIn = 12.f;
  vp.scaleModelPerPaperIn = 20.f;
  vp.annotationScaleName = "1:50";
  vp.camAzimuthDeg = 30.f;
  vp.camElevationDeg = 40.f;
  vp.camRollDeg = 10.f;
  vp.frozenLayers = {"Walls"};
  vp.clipBoundary = {{2.f, 2.f, 0.25f}, {12.f, 2.f, 0.f}, {5.f, 10.f, 0.f}};
  vp.locked = true;
  vp.on = false;
  sheet.viewports.push_back(vp);
  st.drawing.paperLayouts.push_back(std::move(sheet));
  PaperLayout second;
  second.name = "Tall";
  second.portraitWidthIn = 8.5f;
  second.portraitHeightIn = 11.f;
  second.landscape = false;
  second.presetIdx = 0;
  second.paperCircles = {2.f, 3.f, 1.f};
  second.paperCircleAttrs.push_back(EntityAttributes{});
  st.drawing.paperLayouts.push_back(std::move(second));
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  {
    std::ifstream input(p, std::ios::binary);
    const std::string dxf(std::istreambuf_iterator<char>(input), {});
    const int status = DxfEntityIntGroup(dxf, "VIEWPORT", 90);
    REQUIRE(status >= 0);
    CHECK((status & 65536) != 0);  // enables nonrectangular clipping in external CAD readers
  }
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 2);
  const PaperLayout& big = in.drawing.paperLayouts[0];
  CHECK(big.name == "Big");
  CHECK(big.sheetWidthIn() == Catch::Approx(36.f).margin(0.01f));
  CHECK(big.sheetHeightIn() == Catch::Approx(24.f).margin(0.01f));
  CHECK(big.landscape);
  REQUIRE(big.paperFilledRegions.size() == 1);
  CHECK(big.paperFilledRegions[0].vertsXyz[0] == Catch::Approx(1.f).margin(0.001f));
  CHECK(big.paperLines.empty());
  REQUIRE(big.paperMultileaders.size() == 1);
  CHECK(big.paperMultileaders[0].pathXyz.size() == 6);
  bool hasLabel = false;
  for (const CadAnnotation& a : big.paperTexts)
    hasLabel = hasLabel || a.text.find("SEE NOTE") != std::string::npos;
  CHECK(hasLabel);
  REQUIRE(big.viewports.size() == 1);
  const Viewport& v = big.viewports[0];
  CHECK(v.paperWIn == Catch::Approx(20.f).margin(0.01f));
  CHECK(v.camAzimuthDeg == Catch::Approx(30.f).margin(0.05f));
  CHECK(v.camElevationDeg == Catch::Approx(40.f).margin(0.05f));
  CHECK(v.camRollDeg == Catch::Approx(10.f).margin(0.05f));
  CHECK(v.locked);
  CHECK_FALSE(v.on);
  REQUIRE(v.clipBoundary.size() == 3);
  CHECK(v.clipBoundary[0].xIn == Catch::Approx(2.f).margin(0.001f));
  CHECK(v.clipBoundary[0].yIn == Catch::Approx(2.f).margin(0.001f));
  CHECK(v.clipBoundary[0].bulge == Catch::Approx(0.25f).margin(0.001f));
  REQUIRE(v.frozenLayers.size() == 1);
  CHECK(v.frozenLayers[0] == "Walls");
  const PaperLayout& tall = in.drawing.paperLayouts[1];
  CHECK(tall.name == "Tall");
  CHECK_FALSE(tall.landscape);
  CHECK(tall.presetIdx == 0);
  REQUIRE(tall.paperCircles.size() == 3);
  CHECK(tall.paperCircles[0] == Catch::Approx(2.f).margin(0.001f));
  CHECK(in.drawing.userCirclesCxCyZR.empty());  // paper entities did not leak into model space
  CHECK(in.drawing.cadFilledRegions.empty());
}

// Issue #768 / REQ-113: a sheet table reaches the DWG the way a model-space table does (LibreDWG has no
// dwg_add_TABLE): grid LINEs plus one MTEXT per cell. It reads back as that geometry and text on the same
// sheet, in paper inches, not on the model.
TEST_CASE("Paper-space table is written to DWG as grid lines and cell text (issue #768)",
          "[dwg][libredwg][req113][issue768]") {
  ScratchDir dir("dwg-paper-table");
  const auto p = (dir.path / "paper-table.dwg").string();
  AppCommandState st;
  PaperLayout sheet;
  sheet.name = "Sheet1";
  CadTable tb;
  tb.insX = 1.f;
  tb.insY = 5.f;
  tb.width = 4.f;
  tb.height = 2.f;
  tb.cols = 2;
  tb.cells = {"ALPHA", "BETA", "GAMMA", "DELTA"};
  tb.plottedHeightInches = 0.1f;
  sheet.paperTables.push_back(tb);
  sheet.paperTableAttrs.push_back(EntityAttributes{});
  st.drawing.paperLayouts.push_back(std::move(sheet));
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  const PaperLayout& back = in.drawing.paperLayouts[0];
  // Outline (4) + one column divider + one row divider = 6 segments.
  CHECK(back.paperLines.size() == size_t{36});
  int found = 0;
  for (const CadAnnotation& a : back.paperTexts)
    for (const char* w : {"ALPHA", "BETA", "GAMMA", "DELTA"})
      if (a.text.find(w) != std::string::npos)
        ++found;
  CHECK(found == 4);
  CHECK(in.drawing.userLinesFlat.empty());  // nothing leaked into model space
}

TEST_CASE("DXF writes a paper-space table as grid lines and cell text (issue #768)",
          "[dxf][req113][issue768]") {
  ScratchDir dir("dxf-paper-table");
  const auto p = (dir.path / "paper-table.dxf").string();
  AppCommandState st;
  PaperLayout sheet;
  sheet.name = "Sheet1";
  CadTable tb;
  tb.insX = 1.f;
  tb.insY = 5.f;
  tb.width = 4.f;
  tb.height = 2.f;
  tb.cols = 2;
  tb.cells = {"ALPHA", "BETA", "GAMMA", "DELTA"};
  tb.plottedHeightInches = 0.1f;
  sheet.paperTables.push_back(tb);
  sheet.paperTableAttrs.push_back(EntityAttributes{});
  st.drawing.paperLayouts.push_back(std::move(sheet));
  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  bool logged = false;
  for (const std::string& l : log)
    logged = logged || l.find("paper-space table") != std::string::npos;
  CHECK(logged);  // the loss of the table identity is named (REQ-201)
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  CHECK(in.drawing.paperLayouts[0].paperLines.size() == size_t{36});
  int found = 0;
  for (const CadAnnotation& a : in.drawing.paperLayouts[0].paperTexts)
    for (const char* w : {"ALPHA", "BETA", "GAMMA", "DELTA"})
      if (a.text.find(w) != std::string::npos)
        ++found;
  CHECK(found == 4);
}

// REQ-113 / issue #1010: a sheet spline is written as a native DWG SPLINE on its layout's paper space and
// read back into that layout. ExportLibreCadFile writes no GoSurvey trailer, so ImportDwgFile must take the
// native path here (a trailer would hide a missing reader).
TEST_CASE("DWG writes and reads a sheet spline natively (REQ-113, issue #1010)",
          "[dwg][libredwg][paperspace][issue1010]") {
  ScratchDir dir("p1010spline");
  const auto p = (dir.path / "sheet-spline.dwg").string();
  AppCommandState st;
  OneLine(st);
  PaperLayout sheet;
  sheet.name = "Sheet S";
  spline::Spline spl;
  // Control-vertex form: LibreDWG reads fit-point SPLINEs back as control polygons, so this is the form
  // the DWG round trip can check exactly (the same choice as the closed CV round trip above).
  REQUIRE(spline::MakeControl({{1, 1, 0}, {4, 5, 0}, {8, 2, 0}, {10, 6, 0}}, false, &spl, nullptr));
  sheet.paperSplines.push_back(spl);
  sheet.paperSplineAttrs.resize(1);
  st.drawing.paperLayouts.push_back(std::move(sheet));
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  AppCommandState in;
  log.clear();
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  const PaperLayout& L = in.drawing.paperLayouts[0];
  REQUIRE(L.paperSplines.size() == 1);
  const spline::Spline& back = L.paperSplines[0];
  CHECK(back.degree == 3);
  CHECK_FALSE(back.isFit());
  REQUIRE(back.ctrl.size() == spl.ctrl.size());
  for (std::size_t i = 0; i < spl.ctrl.size(); ++i) {
    CHECK(back.ctrl[i].x == Catch::Approx(spl.ctrl[i].x).margin(1e-6));
    CHECK(back.ctrl[i].y == Catch::Approx(spl.ctrl[i].y).margin(1e-6));
  }
  CHECK(spline::Length(back) == Catch::Approx(spline::Length(spl)).margin(1e-3));
  CHECK(L.paperSplineAttrs.size() == 1);
  CHECK(in.drawing.cadSplines.empty());
}

// REQ-113 / issue #1010: a sheet dimension is written as a native DWG DIMENSION on its layout and read back
// into that layout's text store with its extension points and text (ExportLibreCadFile writes no trailer).
TEST_CASE("DWG writes and reads a sheet dimension natively (REQ-113, issue #1010)",
          "[dwg][libredwg][paperspace][issue1010]") {
  ScratchDir dir("p1010dim");
  const auto p = (dir.path / "sheet-dim.dwg").string();
  AppCommandState st;
  OneLine(st);
  PaperLayout sheet;
  sheet.name = "Sheet D";
  CadAnnotation lin;
  lin.kind = CadAnnotation::Kind::DimLinear;
  lin.dimExt1X = 2.f;
  lin.dimExt1Y = 2.f;
  lin.dimExt2X = 10.f;
  lin.dimExt2Y = 2.f;
  lin.insX = 6.f;
  lin.insY = 4.f;
  lin.dimSignedOffset = 2.f;
  lin.dimLinearRotationRad = 0.0;
  lin.text = "8.00";
  lin.plottedHeightInches = 0.125f;
  sheet.paperTexts.push_back(lin);
  sheet.paperTextAttrs.resize(1);
  st.drawing.paperLayouts.push_back(std::move(sheet));
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  AppCommandState in;
  log.clear();
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  const PaperLayout& L = in.drawing.paperLayouts[0];
  size_t dims = 0;
  for (const CadAnnotation& a : L.paperTexts) {
    if (!CadAnnotationIsDimension(a))
      continue;
    ++dims;
    CHECK(a.kind == CadAnnotation::Kind::DimLinear);
    CHECK(a.dimExt1X == Catch::Approx(2.0).margin(1e-3));
    CHECK(a.dimExt2X == Catch::Approx(10.0).margin(1e-3));
    CHECK(a.text.find("8") != std::string::npos);
  }
  CHECK(dims == 1);
}

// REQ-456 / issue #1010: a sheet POINT is written as a native DWG POINT on its layout and read back there, never
// as a survey point, and the drawing's point display (PDMODE, PDSIZE) is kept with the drawing.
TEST_CASE("DWG writes and reads sheet points natively (REQ-456, issue #1010)",
          "[dwg][libredwg][paperspace][issue1010]") {
  ScratchDir dir("p1010point");
  const auto p = (dir.path / "sheet-point.dwg").string();
  AppCommandState st;
  OneLine(st);
  st.drawing.pdMode = 3;
  st.drawing.pdSize = 0.1;
  PaperLayout sheet;
  sheet.name = "Sheet P";
  sheet.paperPoints = {CadPoint{3.0, 4.0, 0.0}, CadPoint{7.5, 1.25, 0.0}};
  sheet.paperPointAttrs.resize(2);
  st.drawing.paperLayouts.push_back(std::move(sheet));
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  AppCommandState in;
  log.clear();
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  const PaperLayout& L = in.drawing.paperLayouts[0];
  REQUIRE(L.paperPoints.size() == 2);
  CHECK(L.paperPoints[0].x == Catch::Approx(3.0).margin(1e-4));
  CHECK(L.paperPoints[0].y == Catch::Approx(4.0).margin(1e-4));
  CHECK(L.paperPoints[1].x == Catch::Approx(7.5).margin(1e-4));
  CHECK(L.paperPoints[1].y == Catch::Approx(1.25).margin(1e-4));
  CHECK(L.paperPointAttrs.size() == 2);
  CHECK(in.drawing.surveyPoints.empty());
  CHECK(in.drawing.pdMode == 3);
  CHECK(in.drawing.pdSize == Catch::Approx(0.1).margin(1e-9));
}

// REQ-457 / issue #1010: a sheet raster image is written as a native DWG IMAGE with its IMAGEDEF and read back on
// its layout with the same placement, size and file. A missing file unloads and is logged; a truncated file is refused.
namespace {
std::string RepoIconPath() {
  return std::string(GOSURVEY_SAMPLES_DIR) + "/../resources/icons/Active_File.png";
}
}  // namespace

TEST_CASE("Sheet raster images probe, refuse truncated files, and round-trip (REQ-457, issue #1010)",
          "[dwg][libredwg][paperspace][issue1010]") {
  ScratchDir dir("p1010img");
  const std::string png = RepoIconPath();
  REQUIRE(std::filesystem::exists(png));
  int pw = 0;
  int ph = 0;
  std::string why;
  REQUIRE(ProbeRasterImage(png, &pw, &ph, &why));
  CHECK(pw > 0);
  CHECK(ph > 0);

  // A truncated copy is refused and no image is placed.
  const auto truncated = (dir.path / "truncated.png").string();
  {
    std::ifstream in(png, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::ofstream out(truncated, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size() / 3));
  }
  CHECK_FALSE(ProbeRasterImage(truncated, nullptr, nullptr, &why));
  CadRasterImage refused;
  CHECK_FALSE(MakeSheetRasterImage(truncated, 1.f, 1.f, 3.f, 3.f, 0.f, &refused, &why));
  CHECK(refused.path.empty());

  // Round trip: a copy of the icon placed on a sheet, then deleted before reopening.
  const auto copy = (dir.path / "sheet-image.png").string();
  std::filesystem::copy_file(png, copy);
  AppCommandState st;
  OneLine(st);
  PaperLayout sheet;
  sheet.name = "Sheet I";
  CadRasterImage placed;
  REQUIRE(MakeSheetRasterImage(copy, 2.f, 3.f, 4.f, 2.f, 0.5f, &placed, &why));
  sheet.paperImages.push_back(placed);
  sheet.paperImageAttrs.resize(1);
  st.drawing.paperLayouts.push_back(std::move(sheet));
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, (dir.path / "sheet-image.dwg").string().c_str(), log, /*asDxf=*/false));

  AppCommandState in;
  log.clear();
  REQUIRE(ImportDwgFile(in, (dir.path / "sheet-image.dwg").string().c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  REQUIRE(in.drawing.paperLayouts[0].paperImages.size() == 1);
  const CadRasterImage& back = in.drawing.paperLayouts[0].paperImages[0];
  CHECK(back.path == copy);
  CHECK(back.pixelW == pw);
  CHECK(back.pixelH == ph);
  CHECK(back.insX == Catch::Approx(2.f).margin(1e-3f));
  CHECK(back.insY == Catch::Approx(3.f).margin(1e-3f));
  CHECK(back.width == Catch::Approx(4.f).margin(1e-3f));
  CHECK(back.height == Catch::Approx(2.f).margin(1e-3f));
  CHECK(back.rotationRad == Catch::Approx(0.5f).margin(1e-3f));

  // Missing file on reopen: the image is unloaded, the log says so, and the sheet still loads.
  std::filesystem::remove(copy);
  AppCommandState gone;
  log.clear();
  REQUIRE(ImportDwgFile(gone, (dir.path / "sheet-image.dwg").string().c_str(), log));
  REQUIRE(gone.drawing.paperLayouts.size() == 1);
  CHECK(gone.drawing.paperLayouts[0].paperImages.empty());
  bool logged = false;
  for (const std::string& l : log)
    if (l.find("file is missing") != std::string::npos)
      logged = true;
  CHECK(logged);
}

// Issue #768 / REQ-113 acceptance 7 - hidden fixture writer for the AutoCAD oracle (accoreconsole).
// Run with GOSURVEY_ORACLE_DIR=<dir> GoSurveyTests "[.oracle768]"; it writes <dir>/L<n>_<version>.dwg and
// sheet.dxf. Levels add one feature at a time so a file AutoCAD rejects points at the feature:
// 0 no paper layouts, 1 sheet lines/circle/arc/polyline/text, 2 + plain viewport, 3 + viewport state,
// 4 + fill, leader and table.
static void BuildOracleState(AppCommandState& st, int level) {
  CadLayerRow walls;
  walls.name = "Walls";
  st.drawing.drawingLayerTable.push_back(walls);
  st.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  st.drawing.userLineAttrs.push_back(EntityAttributes{});
  if (level < 1)
    return;
  PaperLayout sheet;
  sheet.name = "Plan";
  sheet.portraitWidthIn = 24.f;
  sheet.portraitHeightIn = 36.f;
  sheet.landscape = true;
  sheet.paperLines = {1.f, 1.f, 0.f, 20.f, 1.f, 0.f};
  sheet.paperLineAttrs.push_back(EntityAttributes{});
  sheet.paperCircles = {5.f, 5.f, 1.f};
  sheet.paperCircleAttrs.push_back(EntityAttributes{});
  CadArc arc{};
  arc.cx = 9.f; arc.cy = 5.f; arc.r = 1.f; arc.startRad = 0.f; arc.sweepRad = 3.14159f;
  sheet.paperArcs.push_back(arc);
  sheet.paperArcAttrs.push_back(EntityAttributes{});
  sheet.paperPolyOffsets = {0, 3};
  sheet.paperPolyVerts = {12.f, 3.f, 0.f, 14.f, 3.f, 0.f, 14.f, 5.f, 0.f};
  sheet.paperPolyClosed = {0};
  sheet.paperPolyAttrs.push_back(EntityAttributes{});
  CadAnnotation text;
  text.kind = CadAnnotation::Kind::Text;
  text.text = "PLAN SHEET";
  text.insX = 2.f; text.insY = 9.f;
  text.plottedHeightInches = 0.3f;
  sheet.paperTexts.push_back(text);
  sheet.paperTextAttrs.push_back(EntityAttributes{});
  if (level >= 2) {
    Viewport vp;
    vp.paperXIn = 8.f; vp.paperYIn = 10.f; vp.paperWIn = 12.f; vp.paperHIn = 8.f;
    vp.scaleModelPerPaperIn = 20.f;
    if (level >= 3) {
      vp.camAzimuthDeg = 30.f; vp.camElevationDeg = 40.f;
      vp.locked = true;
      vp.frozenLayers = {"Walls"};
    }
    sheet.viewports.push_back(vp);
  }
  if (level >= 4) {
    sheet.paperFilledRegions.push_back(SquareHatchRegion(16.f, 3.f, 2.f));
    sheet.paperFilledRegionAttrs.push_back(EntityAttributes{});
    CadMultileader ml{};
    ml.pathXyz = {16.f, 8.f, 0.f, 18.f, 8.f, 0.f};
    ml.label.kind = CadAnnotation::Kind::Mtext;
    ml.label.insX = 18.f; ml.label.insY = 8.f;
    ml.label.text = "SEE NOTE 4";
    ml.label.plottedHeightInches = 0.2f;
    ml.label.boxMinX = 18.f; ml.label.boxMinY = 7.8f; ml.label.boxMaxX = 21.f; ml.label.boxMaxY = 8.2f;
    sheet.paperMultileaders.push_back(ml);
    sheet.paperMultileaderAttrs.push_back(EntityAttributes{});
    CadTable tb;
    tb.insX = 2.f; tb.insY = 14.f; tb.width = 4.f; tb.height = 2.f; tb.cols = 2;
    tb.cells = {"ALPHA", "BETA", "GAMMA", "DELTA"};
    tb.plottedHeightInches = 0.15f;
    sheet.paperTables.push_back(tb);
    sheet.paperTableAttrs.push_back(EntityAttributes{});
    CadAnnotation dim;
    dim.kind = CadAnnotation::Kind::DimLinear;
    dim.dimExt1X = 2.f; dim.dimExt1Y = 2.f;
    dim.dimExt2X = 10.f; dim.dimExt2Y = 2.f;
    dim.insX = 6.f; dim.insY = 4.f;
    dim.dimSignedOffset = 2.f;
    dim.text = "8.00";
    dim.plottedHeightInches = 0.125f;
    sheet.paperTexts.push_back(dim);
    sheet.paperTextAttrs.push_back(EntityAttributes{});
    sheet.paperPoints = {CadPoint{18.0, 12.0, 0.0}, CadPoint{20.0, 13.0, 0.0}};  // REQ-456 sheet points
    sheet.paperPointAttrs.resize(2);
    st.drawing.pdMode = 3;
    CadRasterImage picture;  // REQ-457 sheet image: the repository icon, placed on the sheet
    std::string picWhy;
    if (MakeSheetRasterImage(RepoIconPath(), 26.f, 2.f, 4.f, 2.f, 0.f, &picture, &picWhy)) {
      sheet.paperImages.push_back(picture);
      sheet.paperImageAttrs.push_back(EntityAttributes{});
    }
    st.drawing.pdSize = 0.1;
    spline::Spline wave;
    // Fixed, valid fit points: MakeFit cannot fail here, so its result is deliberately unused.
    (void)spline::MakeFit({{2, 20, 0}, {6, 24, 0}, {10, 20, 0}, {14, 24, 0}}, false, &wave, nullptr);
    sheet.paperSplines.push_back(wave);
    sheet.paperSplineAttrs.push_back(EntityAttributes{});
  }
  st.drawing.paperLayouts.push_back(std::move(sheet));
  PaperLayout tall;
  tall.name = "Tall";
  tall.portraitWidthIn = 8.5f;
  tall.portraitHeightIn = 11.f;
  tall.landscape = false;
  tall.paperCircles = {2.f, 3.f, 1.f};
  tall.paperCircleAttrs.push_back(EntityAttributes{});
  st.drawing.paperLayouts.push_back(std::move(tall));
}

TEST_CASE("Write the paper-space oracle fixtures (issue #768)", "[.][oracle768]") {
  const char* outDir = std::getenv("GOSURVEY_ORACLE_DIR");  // required: where to write the fixtures
  REQUIRE(outDir != nullptr);
  const std::filesystem::path dir = std::filesystem::path(outDir);
  std::filesystem::create_directories(dir);
  const std::pair<const char*, DwgSaveVersion> versions[] = {
      {"R2000", DwgSaveVersion::R2000}, {"R2010", DwgSaveVersion::R2010},
      {"R2018", DwgSaveVersion::R2018}};
  std::vector<std::string> log;
  for (int level = 0; level <= 4; ++level)
    for (const auto& v : versions) {
      AppCommandState st;
      BuildOracleState(st, level);
      st.dwgExportVersion = v.second;
      const std::string name = "L" + std::to_string(level) + "_" + v.first + ".dwg";
      REQUIRE(ExportLibreCadFile(st, (dir / name).string().c_str(), log, /*asDxf=*/false));
    }
  AppCommandState st;
  BuildOracleState(st, 4);
  REQUIRE(ExportDxfFile(st, (dir / "sheet.dxf").string().c_str(), log));
  // Per-object isolation (issue #1010): one sheet holding only a fill, a leader or a table, written at R2000
  // and R2018, so AutoCAD's open check can name the object that a version rejects.
  const auto oneObject = [&](const char* tag, auto addObject) {
    for (const auto& v : versions) {
      AppCommandState one;
      PaperLayout sheet;
      sheet.name = "Plan";
      sheet.portraitWidthIn = 24.f;
      sheet.portraitHeightIn = 36.f;
      sheet.landscape = true;
      addObject(sheet);
      one.drawing.paperLayouts.push_back(std::move(sheet));
      one.dwgExportVersion = v.second;
      REQUIRE(ExportLibreCadFile(one, (dir / (std::string(tag) + "_" + v.first + ".dwg")).string().c_str(), log,
                                 /*asDxf=*/false));
    }
  };
  // Model-space leader for comparison (issue #1010): the same multileader as ONLYLEADER, drawn in model space.
  for (const auto& v : versions) {
    AppCommandState model;
    CadMultileader ml{};
    ml.pathXyz = {16.f, 8.f, 0.f, 18.f, 8.f, 0.f};
    ml.label.kind = CadAnnotation::Kind::Mtext;
    ml.label.insX = 18.f; ml.label.insY = 8.f;
    ml.label.text = "SEE NOTE 4";
    ml.label.plottedHeightInches = 0.2f;
    ml.label.boxMinX = 18.f; ml.label.boxMinY = 7.8f; ml.label.boxMaxX = 21.f; ml.label.boxMaxY = 8.2f;
    model.drawing.cadMultileaders.push_back(ml);
    model.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
    model.dwgExportVersion = v.second;
    REQUIRE(ExportLibreCadFile(model, (dir / (std::string("MODELLEADER_") + v.first + ".dwg")).string().c_str(), log,
                               /*asDxf=*/false));
    if (v.second == DwgSaveVersion::R2018)  // text form of the same entity, to diff against AutoCAD's own
      REQUIRE(ExportLibreCadFile(model, (dir / "MODELLEADER_R2018.dxf").string().c_str(), log, /*asDxf=*/true));
  }
  oneObject("ONLYFILL", [](PaperLayout& sheet) {
    sheet.paperFilledRegions.push_back(SquareHatchRegion(16.f, 3.f, 2.f));
    sheet.paperFilledRegionAttrs.push_back(EntityAttributes{});
  });
  oneObject("ONLYLEADER", [](PaperLayout& sheet) {
    CadMultileader ml{};
    ml.pathXyz = {16.f, 8.f, 0.f, 18.f, 8.f, 0.f};
    ml.label.kind = CadAnnotation::Kind::Mtext;
    ml.label.insX = 18.f; ml.label.insY = 8.f;
    ml.label.text = "SEE NOTE 4";
    ml.label.plottedHeightInches = 0.2f;
    ml.label.boxMinX = 18.f; ml.label.boxMinY = 7.8f; ml.label.boxMaxX = 21.f; ml.label.boxMaxY = 8.2f;
    sheet.paperMultileaders.push_back(ml);
    sheet.paperMultileaderAttrs.push_back(EntityAttributes{});
  });
  oneObject("ONLYTABLE", [](PaperLayout& sheet) {
    CadTable tb;
    tb.insX = 2.f; tb.insY = 14.f; tb.width = 4.f; tb.height = 2.f; tb.cols = 2;
    tb.cells = {"ALPHA", "BETA", "GAMMA", "DELTA"};
    tb.plottedHeightInches = 0.15f;
    sheet.paperTables.push_back(tb);
    sheet.paperTableAttrs.push_back(EntityAttributes{});
  });
  // REQ-457 isolation (issue #1010): one sheet holding only the image, written at R2000 and R2018.
  for (const auto& v : versions) {
    AppCommandState imgOnly;
    PaperLayout sheet;
    sheet.name = "Plan";
    sheet.portraitWidthIn = 24.f;
    sheet.portraitHeightIn = 36.f;
    sheet.landscape = true;
    CadRasterImage picture;
    std::string picWhy;
    REQUIRE(MakeSheetRasterImage(RepoIconPath(), 26.f, 2.f, 4.f, 2.f, 0.f, &picture, &picWhy));
    sheet.paperImages.push_back(picture);
    sheet.paperImageAttrs.push_back(EntityAttributes{});
    imgOnly.drawing.paperLayouts.push_back(std::move(sheet));
    imgOnly.dwgExportVersion = v.second;
    REQUIRE(ExportLibreCadFile(imgOnly, (dir / (std::string("IMGONLY_") + v.first + ".dwg")).string().c_str(), log,
                               /*asDxf=*/false));
  }
  // Isolation fixtures (issue #1010): level 4 without the spline, and the spline alone on level 1's sheet.
  for (const auto& v : versions) {
    AppCommandState noSpline;
    BuildOracleState(noSpline, 4);
    noSpline.drawing.paperLayouts[0].paperSplines.clear();
    noSpline.drawing.paperLayouts[0].paperSplineAttrs.clear();
    noSpline.dwgExportVersion = v.second;
    REQUIRE(ExportLibreCadFile(noSpline, (dir / (std::string("NOSPLINE_") + v.first + ".dwg")).string().c_str(), log,
                               /*asDxf=*/false));
    AppCommandState splineOnly;
    BuildOracleState(splineOnly, 1);
    spline::Spline wave;
    (void)spline::MakeFit({{2, 20, 0}, {6, 24, 0}, {10, 20, 0}, {14, 24, 0}}, false, &wave, nullptr);
    splineOnly.drawing.paperLayouts[0].paperSplines.push_back(wave);
    splineOnly.drawing.paperLayouts[0].paperSplineAttrs.push_back(EntityAttributes{});
    splineOnly.dwgExportVersion = v.second;
    REQUIRE(ExportLibreCadFile(splineOnly, (dir / (std::string("SPLINEONLY_") + v.first + ".dwg")).string().c_str(),
                               log, /*asDxf=*/false));
  }
}

// Issue #1016: isolate a paper viewport with a bulged polygon clip for the AutoCAD file oracle.
// Run with GOSURVEY_ORACLE_DIR=<dir> GoSurveyTests "[.][oracle1016]".
TEST_CASE("Write the clipped paper viewport oracle fixture (issue #1016)", "[.][oracle1016]") {
  const char* outDir = std::getenv("GOSURVEY_ORACLE_DIR");
  REQUIRE(outDir != nullptr);
  const std::filesystem::path dir(outDir);
  std::filesystem::create_directories(dir);
  AppCommandState st;
  BuildOracleState(st, 2);
  REQUIRE(st.drawing.paperLayouts.size() == 2);
  REQUIRE(st.drawing.paperLayouts[0].viewports.size() == 1);
  st.drawing.paperLayouts[0].viewports[0].clipBoundary = {
      {2.f, 2.f, 0.25f}, {12.f, 2.f, 0.f}, {5.f, 10.f, 0.f}};
  std::vector<std::string> log;
  const std::pair<const char*, DwgSaveVersion> versions[] = {
      {"R2000", DwgSaveVersion::R2000}, {"R2010", DwgSaveVersion::R2010},
      {"R2018", DwgSaveVersion::R2018}};
  for (const auto& version : versions) {
    st.dwgExportVersion = version.second;
    const auto path = dir / (std::string("clipped_viewport_") + version.first + ".dwg");
    REQUIRE(ExportLibreCadFile(st, path.string().c_str(), log, /*asDxf=*/false));
  }
  REQUIRE(ExportDxfFile(st, (dir / "clipped_viewport.dxf").string().c_str(), log));
}

// Issue #804 dimension audit (REQ-477, REQ-459). Regression coverage for dimensions picked in the
// reverse direction (text was stored upside down), for angular text placement, and for the value
// after an edit (the refresh path used to drop the active style's unit scale).
TEST_CASE("Dimension text rotation is normalised so text reads upright (REQ-477)", "[dim][issue804]") {
  REQUIRE(CadDimReadableTextRotation(0.f) == Catch::Approx(0.f));
  REQUIRE(CadDimReadableTextRotation(3.14159265f) == Catch::Approx(0.f));
  REQUIRE(CadDimReadableTextRotation(-1.57079633f) == Catch::Approx(1.57079633f));
  REQUIRE(CadDimReadableTextRotation(-2.35619449f) == Catch::Approx(0.78539816f));
  REQUIRE(CadDimReadableTextRotation(0.78539816f) == Catch::Approx(0.78539816f));
}

TEST_CASE("DIMLINEAR picked right to left stores upright text (REQ-477)", "[dim][issue804]") {
  AppCommandState st;
  auto ds = std::make_unique<stepengine::DimSession>(true);
  ds->phase = stepengine::DimPhase::WaitDimLinePt;
  ds->e1x = 10.f; ds->e1y = 0.f; ds->e2x = 0.f; ds->e2y = 0.f;
  ds->linearDraftVertical = false;
  st.activeSession = std::move(ds);
  st.active = AppCommandState::Kind::DimLinear;
  CadAnnotation d{};
  REQUIRE(CadDimLinearBuildDraft(st, 5.f, 5.f, &d));
  REQUIRE(d.rotationRad == Catch::Approx(0.f));
}

TEST_CASE("DIMLINEAR draft adds visible strokes to viewport rubber preview", "[dim][issue804][preview]") {
  AppCommandState st;
  auto ds = std::make_unique<stepengine::DimSession>(true);
  ds->phase = stepengine::DimPhase::WaitDimLinePt;
  ds->e1x = 0.f; ds->e1y = 0.f; ds->e2x = 10.f; ds->e2y = 0.f;
  st.activeSession = std::move(ds);
  st.active = AppCommandState::Kind::DimLinear;
  std::vector<float> rubber;
  AppendCadDraftRubberLines(st, 5.f, 3.f, false, 0., 0., 100.f, 800, rubber);
  REQUIRE_FALSE(rubber.empty());
  REQUIRE(rubber.size() >= 18);
}

TEST_CASE("DIMANGULAR text is horizontal at any bisector direction (REQ-477)", "[dim][issue804]") {
  CadAnnotation a{};
  a.kind = CadAnnotation::Kind::DimAngular;
  a.dimAngVertexX = 0.f;
  a.dimAngVertexY = 0.f;
  a.dimExt1X = -10.f;
  a.dimExt1Y = 0.f;
  a.dimExt2X = 0.f;
  a.dimExt2Y = -10.f;
  a.dimSignedOffset = 4.f;
  a.plottedHeightInches = 0.1f;
  CadDimAngularSyncTextPlacement(&a, 1.f);
  REQUIRE(a.rotationRad == Catch::Approx(0.f));
}

TEST_CASE("Dimension value keeps the style's unit scale after a refresh (REQ-459)", "[dim][issue804]") {
  DimensionStyle sty = DimensionStyles::Default();
  sty.unitScale = 2.0;
  CadAnnotation a{};
  a.kind = CadAnnotation::Kind::DimLinear;
  a.dimExt1X = 0.f;
  a.dimExt1Y = 0.f;
  a.dimExt2X = 10.f;
  a.dimExt2Y = 0.f;
  a.dimSignedOffset = 3.f;
  AngleDisplaySettings angleSet{};
  CadDimRefreshMeasurementText(&a, sty, angleSet);
  REQUIRE(a.text == "20.00");
  sty.unitPrecision = 0;
  CadDimRefreshMeasurementText(&a, sty, angleSet);
  REQUIRE(a.text == "20");
}

// Issue #1014 / REQ-113 acceptance (15): the DXF carries the layout tab order and the current layout
// ($CTAB). A current layout that is missing or names no imported layout activates Model space.
namespace {
AppCommandState ThreeNamedLayouts() {
  AppCommandState st;
  for (const char* name : {"Plan", "Profile", "Detail"}) {
    PaperLayout pl;
    pl.name = name;
    st.drawing.paperLayouts.push_back(std::move(pl));
  }
  return st;
}
}  // namespace

TEST_CASE("DXF round-trips layout order and the current layout (issue #1014)", "[dxf][req113][issue1014]") {
  ScratchDir dir("dxf-layout-order-1014");
  const auto p = (dir.path / "order.dxf").string();
  std::vector<std::string> log;

  AppCommandState st = ThreeNamedLayouts();
  st.activeSpaceIndex = 1;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  AppCommandState in;
  in.activeSpaceIndex = 2;  // stale state from a previous drawing must not survive
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 3);
  CHECK(in.drawing.paperLayouts[0].name == "Plan");
  CHECK(in.drawing.paperLayouts[1].name == "Profile");
  CHECK(in.drawing.paperLayouts[2].name == "Detail");
  CHECK(in.activeSpaceIndex == 1);
  CHECK(in.lastPaperLayoutIndex == 1);

  st.activeSpaceIndex = kModelSpaceIndex;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  AppCommandState inModel;
  inModel.activeSpaceIndex = 0;
  REQUIRE(ImportDxfFile(inModel, p.c_str(), log));
  REQUIRE(inModel.drawing.paperLayouts.size() == 3);
  CHECK(inModel.activeSpaceIndex == kModelSpaceIndex);
}

TEST_CASE("DXF with viewport state (LibreDWG writer) keeps the current layout (issue #1014)",
          "[dxf][req113][issue1014]") {
  ScratchDir dir("dxf-layout-order-1014-vp");
  const auto p = (dir.path / "order-vp.dxf").string();
  std::vector<std::string> log;

  AppCommandState st = ThreeNamedLayouts();
  Viewport vp;
  vp.paperXIn = 1.f;
  vp.paperYIn = 1.f;
  vp.paperWIn = 5.f;
  vp.paperHIn = 4.f;
  vp.locked = true;
  vp.camAzimuthDeg = 30.f;
  vp.camElevationDeg = 40.f;
  st.drawing.paperLayouts[2].viewports.push_back(vp);
  st.activeSpaceIndex = 2;
  REQUIRE(ExportDxfFile(st, p.c_str(), log));
  {
    std::ifstream input(p, std::ios::binary);
    const std::string dxf(std::istreambuf_iterator<char>(input), {});
    CHECK(dxf.find("$CTAB") != std::string::npos);
  }
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 3);
  CHECK(in.drawing.paperLayouts[0].name == "Plan");
  CHECK(in.drawing.paperLayouts[1].name == "Profile");
  CHECK(in.drawing.paperLayouts[2].name == "Detail");
  CHECK(in.activeSpaceIndex == 2);
}

TEST_CASE("DXF import orders layouts by tab value and falls back to Model for an unknown $CTAB (issue #1014)",
          "[dxf][req113][issue1014]") {
  ScratchDir dir("dxf-layout-order-1014-hand");
  const auto p = (dir.path / "hand.dxf").string();
  auto layoutObject = [](const char* name, int tab) {
    return std::string("  0\nLAYOUT\n  5\n") + std::to_string(100 + tab) +
           "\n100\nAcDbPlotSettings\n 44\n11.0\n 45\n8.5\n 72\n0\n 73\n0\n100\nAcDbLayout\n  1\n" + name +
           "\n 70\n1\n 71\n" + std::to_string(tab) + "\n";
  };
  const std::string dxf = std::string("  0\nSECTION\n  2\nHEADER\n  9\n$CTAB\n  1\nNoSuchLayout\n  0\nENDSEC\n") +
                          "  0\nSECTION\n  2\nENTITIES\n  0\nENDSEC\n  0\nSECTION\n  2\nOBJECTS\n" + layoutObject("Model", 0) + layoutObject("Third", 3) +
                          layoutObject("First", 1) + layoutObject("Second", 2) + "  0\nENDSEC\n  0\nEOF\n";
  {
    std::ofstream out(p, std::ios::binary);
    out << dxf;
  }
  AppCommandState in;
  in.activeSpaceIndex = 1;
  std::vector<std::string> log;
  REQUIRE(ImportDxfFile(in, p.c_str(), log));
  REQUIRE(in.drawing.paperLayouts.size() == 3);
  CHECK(in.drawing.paperLayouts[0].name == "First");
  CHECK(in.drawing.paperLayouts[1].name == "Second");
  CHECK(in.drawing.paperLayouts[2].name == "Third");
  CHECK(in.activeSpaceIndex == kModelSpaceIndex);
}

namespace {
// The insert of the AutoCAD 2025 probe behind these numbers: 2x, turned 30 degrees, at (50, 20).
CadBlockDefinition AttributeBlock() {
  CadBlockDefinition def;
  def.name = "ATB";
  def.content.pushLine({0, 0, 0, 16, 0, 0});
  def.content.userLineAttrs.push_back({});
  CadAnnotation t;
  t.kind = CadAnnotation::Kind::Text;
  t.text = "TXT";
  t.insX = 1.f;
  t.insY = 5.f;
  t.plottedHeightInches = 0.2f;
  def.content.cadAnnotations = {t};
  def.content.cadAnnotationAttrs.resize(1);
  CadBlockAttrDef left;
  left.tag = "LEFT";
  left.defaultValue = "DEFL";
  left.localX = 1.f;
  left.localY = 1.f;
  left.height = 0.2f;
  CadBlockAttrDef mid = left;
  mid.tag = "MID";
  mid.localX = 7.14286f;
  mid.localY = 2.5f;
  mid.height = 0.1f;
  CadBlockAttrDef hidden = left;
  hidden.tag = "HID";
  hidden.invisible = true;
  CadBlockAttrDef constant = left;
  constant.tag = "CON";
  constant.defaultValue = "CONST";
  constant.constant = true;
  def.attrDefs = {left, mid, hidden, constant};
  return def;
}

CadBlockRef AttributeRef() {
  CadBlockRef ref;
  ref.defName = "ATB";
  ref.xf.x = 50.0;
  ref.xf.y = 20.0;
  ref.xf.sx = ref.xf.sy = ref.xf.sz = 2.f;
  ref.xf.rotZ = 0.5235987756;
  CadBlockAttrSet(&ref, "LEFT", "A-17");
  CadBlockAttrSet(&ref, "MID", "A LONGER VALUE");
  CadBlockAttrSet(&ref, "HID", "SECRET");
  // Centred, so its own length sets where it starts: from AutoCAD's ATTRIB.
  CadBlockAttrPlace(&ref.attributes[1], ref.xf, {49.97436, 25.75870, 0.0}, {0.0, 0.0, 1.0}, 0.5235987756, 2.0, 10.0);
  return ref;
}

const CadAnnotation* ShownText(const std::vector<CadAnnotation>& texts, const std::string& text) {
  for (const CadAnnotation& a : texts)
    if (a.text == text)
      return &a;
  return nullptr;
}

void CheckShownAttributes(const CadBlockDefinition& def, const CadBlockRef& ref) {
  std::vector<CadAnnotation> texts;
  std::vector<EntityAttributes> attrs;
  CadBlockCollectWorldAnnotations({def}, ref, &texts, {}, &attrs);
  REQUIRE(texts.size() == attrs.size());
  CHECK(texts.size() == 4);
  CHECK(ShownText(texts, "SECRET") == nullptr);
  CHECK(ShownText(texts, "CONST") != nullptr);
  const CadAnnotation* txt = ShownText(texts, "TXT");
  const CadAnnotation* left = ShownText(texts, "A-17");
  const CadAnnotation* mid = ShownText(texts, "A LONGER VALUE");
  REQUIRE(txt != nullptr);
  REQUIRE(left != nullptr);
  REQUIRE(mid != nullptr);
  CHECK(txt->plottedHeightInches == Catch::Approx(0.4f).margin(1e-4));
  CHECK(left->insX == Catch::Approx(50.73205f).margin(1e-3));
  CHECK(left->insY == Catch::Approx(22.73205f).margin(1e-3));
  CHECK(left->plottedHeightInches == Catch::Approx(0.4f).margin(1e-4));
  CHECK(left->rotationRad == Catch::Approx(0.5236f).margin(1e-4));
  CHECK(mid->insX == Catch::Approx(49.97436f).margin(1e-3));
  CHECK(mid->insY == Catch::Approx(25.75870f).margin(1e-3));
  CHECK(mid->plottedHeightInches == Catch::Approx(0.2f).margin(1e-4));
}
}  // namespace

TEST_CASE("An insert shows its text and its own attribute values, where AutoCAD 2025 has them (issue #1732)", "[block][issue1732]") {
  CheckShownAttributes(AttributeBlock(), AttributeRef());
  // An attribute the insert does not carry is not shown, and neither is one left empty.
  CadBlockRef bare = AttributeRef();
  bare.attributes = {};
  CadBlockAttrSet(&bare, "LEFT", "");
  std::vector<CadAnnotation> texts;
  std::vector<EntityAttributes> attrs;
  CadBlockCollectWorldAnnotations({AttributeBlock()}, bare, &texts, {}, &attrs);
  CHECK(texts.size() == 2);  // the TEXT and the constant
  // An attribute has its own layer, colour and font, and one insert's copy its own again, hidden or not.
  CadBlockDefinition own = AttributeBlock();
  own.attrDefs[0].attrs.layer = "ELEV";
  own.attrDefs[0].attrs.color = "Green";
  own.attrDefs[0].fontFamily = "Arial";
  CadBlockRef styled = AttributeRef();
  styled.attributes[1].ownLook = true;
  styled.attributes[1].attrs.layer = "OWN";
  styled.attributes[1].attrs.color = "ByBlock";
  EntityAttributes blue;
  blue.color = "Blue";
  texts.clear();
  attrs.clear();
  CadBlockCollectWorldAnnotations({own}, styled, &texts, blue, &attrs);
  REQUIRE(texts.size() == 4);
  for (std::size_t i = 0; i < texts.size(); ++i) {
    if (texts[i].text == "A-17") {
      CHECK(attrs[i].layer == "ELEV");
      CHECK(attrs[i].color == "Green");
      CHECK(texts[i].fontFamily == "Arial");
    } else if (texts[i].text == "A LONGER VALUE") {
      CHECK(attrs[i].layer == "OWN");
      CHECK(attrs[i].color == "Blue");
    }
  }
  styled.attributes[1].invisible = true;
  texts.clear();
  attrs.clear();
  CadBlockCollectWorldAnnotations({own}, styled, &texts, blue, &attrs);
  CHECK(ShownText(texts, "A LONGER VALUE") == nullptr);
  styled.attributes[1].placed = false;  // hidden whether or not its place was read
  texts.clear();
  attrs.clear();
  CadBlockCollectWorldAnnotations({own}, styled, &texts, blue, &attrs);
  CHECK(ShownText(texts, "A LONGER VALUE") == nullptr);
  // A nested block's text shows through the block that holds it.
  CadBlockDefinition host;
  host.name = "HOST";
  CadBlockNested nested;
  nested.defName = "ATB";
  nested.xf.x = 100.0;
  host.content.nested = {nested};
  CadBlockRef hostRef;
  hostRef.defName = "HOST";
  EntityAttributes insert;
  insert.layer = "L";
  insert.color = "Red";
  texts.clear();
  attrs.clear();
  CadBlockCollectWorldAnnotations({host, AttributeBlock()}, hostRef, &texts, insert, &attrs);
  REQUIRE(texts.size() == 2);
  REQUIRE(ShownText(texts, "TXT") != nullptr);
  CHECK(ShownText(texts, "TXT")->insX == Catch::Approx(101.f));
  CHECK(attrs[0].layer == "L");
  CHECK(attrs[0].color == "Red");
  CHECK(CadBlocksWithText({host, AttributeBlock()}) == std::vector<bool>{true, true});
  CHECK(CadBlocksWithText({host}) == std::vector<bool>{false});
}

TEST_CASE("A mirrored insert mirrors its text, as AutoCAD 2025 does its ATTRIBs (issue #1732)", "[block][issue1732]") {
  CadBlockRef ref;
  ref.defName = "ATB";
  ref.xf.x = 90.0;
  ref.xf.y = 20.0;
  ref.xf.sx = -1.f;
  CadBlockAttrSet(&ref, "LEFT", "A-17");
  std::vector<CadAnnotation> texts;
  std::vector<EntityAttributes> attrs;
  CadBlockCollectWorldAnnotations({AttributeBlock()}, ref, &texts, {}, &attrs);
  const CadAnnotation* left = ShownText(texts, "A-17");
  REQUIRE(left != nullptr);
  CHECK(left->nz == Catch::Approx(-1.f).margin(1e-6));
  CHECK(left->insX == Catch::Approx(-89.f).margin(1e-4));
  CHECK(left->insY == Catch::Approx(21.f).margin(1e-4));
  CHECK(left->rotationRad == Catch::Approx(0.f).margin(1e-5));
  // EXPLODE still leaves it readable.
  texts.clear();
  CadBlockCollectWorldAnnotations({AttributeBlock()}, ref, &texts);
  for (const CadAnnotation& a : texts)
    CHECK_FALSE(CadAnnotationTilted(a));
  // The file's own place for it reads back to where the definition has it.
  CadBlockAttrValue value;
  CadBlockAttrPlace(&value, ref.xf, {-89.0, 21.0, 0.0}, {0.0, 0.0, -1.0}, 0.0, 2.0, 10.0);
  CHECK(value.placed);
  CHECK(value.localX == Catch::Approx(1.f).margin(1e-5));
  CHECK(value.localY == Catch::Approx(1.f).margin(1e-5));
  CHECK(value.rotationRad == Catch::Approx(0.f).margin(1e-5));
  CHECK(value.height == Catch::Approx(0.2f).margin(1e-5));
}

TEST_CASE("Text and attributes on uneven and mirrored inserts stand as AutoCAD 2025 has them (issue #1732)", "[dwg][block][issue1732]") {
  // AutoCAD 2025: inserted 2 by 1 at 20 degrees, texts at 0, 30 and 90 degrees in the block; and one mirrored by
  // MIRROR with MIRRTEXT 0, which leaves its attributes readable.
  CadBlockDefinition def;
  def.name = "NUB";
  def.content.pushLine({0, 0, 0, 16, 0, 0});
  def.content.userLineAttrs.push_back({});
  struct Row { const char* tag; float x, y, deg; double ax, ay, height, rot; };
  const Row texts[] = {{"TXT", 1, 5, 0, 50.16928, 25.38250, 2.0, 0.34907},
                       {"VERT", 1, 8, 90, 49.14322, 28.20158, 4.0, 1.91986},
                       {"SLANT", 1, 11, 30, 48.11716, 31.02066, 2.21880, 0.63010}};
  const Row attribs[] = {{"LEFT", 1, 1, 0, 51.53737, 21.62373, 2.0, 0.34907},
                         {"SL", 4, 1, 30, 57.17552, 23.67585, 2.21880, 0.63010},
                         {"VE", 8, 1, 90, 64.69306, 26.41201, 4.0, 1.91986}};
  const Row mirrored[] = {{"LEFT", 1, 1, 0, 132.33333, 21.0, 2.0, 0.0},
                          {"SL", 4, 1, 30, 131.62863, 23.52381, 2.0, 5.75959},
                          {"VE", 8, 1, 90, 134.0, 21.0, 2.0, 1.57080}};
  for (const Row& r : texts) {
    CadAnnotation t;
    t.kind = CadAnnotation::Kind::Text;
    t.text = r.tag;
    t.insX = r.x;
    t.insY = r.y;
    t.rotationRad = r.deg * 0.01745329252f;
    t.plottedHeightInches = 0.2f;
    def.content.cadAnnotations.push_back(t);
    def.content.cadAnnotationAttrs.emplace_back();
  }
  for (const Row& r : attribs) {
    CadBlockAttrDef d;
    d.tag = r.tag;
    d.localX = r.x;
    d.localY = r.y;
    d.rotationRad = r.deg * 0.01745329252f;
    d.height = 0.2f;
    def.attrDefs.push_back(d);
  }
  CadBlockRef uneven;
  uneven.defName = "NUB";
  uneven.xf.x = 50.0;
  uneven.xf.y = 20.0;
  uneven.xf.sx = 2.f;
  uneven.xf.rotZ = 0.3490658504;
  CadBlockRef mirror;
  mirror.defName = "NUB";
  mirror.xf.x = 140.0;
  mirror.xf.y = 20.0;
  mirror.xf.sx = -1.f;
  for (const Row& r : attribs)
    CadBlockAttrSet(&uneven, r.tag, r.tag);
  for (const Row& r : mirrored)
    CadBlockAttrSet(&mirror, r.tag, r.tag);
  const auto check = [](const CadBlockDefinition& d, const CadBlockRef& ref, const Row& r) {
    INFO(r.tag);
    std::vector<CadAnnotation> shown;
    std::vector<EntityAttributes> attrs;
    CadBlockCollectWorldAnnotations({d}, ref, &shown, {}, &attrs);
    const CadAnnotation* a = ShownText(shown, r.tag);
    REQUIRE(a != nullptr);
    CHECK_FALSE(CadAnnotationTilted(*a));
    CHECK(a->insX == Catch::Approx(r.ax).margin(1e-3));
    CHECK(a->insY == Catch::Approx(r.ay).margin(1e-3));
    CHECK(a->plottedHeightInches * 10.f == Catch::Approx(r.height).margin(1e-3));
    CHECK(std::cos(a->rotationRad - r.rot) == Catch::Approx(1.0).margin(1e-6));
  };
  for (const Row& r : texts)
    check(def, uneven, r);
  for (const Row& r : attribs)  // from the definition
    check(def, uneven, r);
  for (std::size_t i = 0; i < 3; ++i) {  // and each placed where its file has it
    const Row &a = attribs[i], &m = mirrored[i];
    CadBlockAttrPlace(&uneven.attributes[i], uneven.xf, {a.ax, a.ay, 0.0}, {0.0, 0.0, 1.0}, a.rot, a.height, 10.0);
    CadBlockAttrPlace(&mirror.attributes[i], mirror.xf, {m.ax, m.ay, 0.0}, {0.0, 0.0, 1.0}, m.rot, m.height, 10.0);
    CHECK(mirror.attributes[i].nz == -1.f);
    check(def, uneven, a);
    check(def, mirror, m);
  }
  // Through DWG and back.
  ScratchDir dir("unevenblk");
  const std::string path = (dir.path / "u.dwg").string();
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 10.f;
  st.drawing.blockDefs = {def};
  st.drawing.cadBlockRefs = {uneven, mirror};
  st.drawing.cadBlockRefAttrs.resize(2);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, path.c_str(), log));
  AppCommandState in;
  in.drawing.modelUnitsPerPlottedInch = 10.f;
  REQUIRE(ImportDwgFile(in, path.c_str(), log));
  REQUIRE(in.drawing.cadBlockRefs.size() == 2);
  const int di = CadBlockFindDef(in.drawing.blockDefs, "NUB");
  REQUIRE(di >= 0);
  for (std::size_t k = 0; k < 2; ++k) {
    CadBlockRef ref = in.drawing.cadBlockRefs[k];
    ref.xf.x += in.drawing.worldDocumentOriginX;
    ref.xf.y += in.drawing.worldDocumentOriginY;
    for (const Row& r : k == 0 ? attribs : mirrored)
      check(in.drawing.blockDefs[static_cast<std::size_t>(di)], ref, r);
  }
  // An attribute standing upright on a flat insert keeps its plane.
  CadBlockAttrValue upright;
  upright.tag = "LEFT";
  upright.value = "UP";
  CadBlockRef flat;
  flat.defName = "NUB";
  CadBlockAttrPlace(&upright, flat.xf, {3.0, 4.0, 5.0}, {0.0, 1.0, 0.0}, 0.0, 2.0, 10.0);
  flat.attributes = {upright};
  std::vector<CadAnnotation> shown;
  std::vector<EntityAttributes> attrs;
  CadBlockCollectWorldAnnotations({def}, flat, &shown, {}, &attrs);
  const CadAnnotation* up = ShownText(shown, "UP");
  REQUIRE(up != nullptr);
  CHECK(up->ny == Catch::Approx(1.f).margin(1e-5));
  CHECK(up->insX == Catch::Approx(3.f).margin(1e-4));
  CHECK(up->insY == Catch::Approx(4.f).margin(1e-4));
  CHECK(up->insZ == Catch::Approx(5.f).margin(1e-4));
  CHECK(up->plottedHeightInches == Catch::Approx(0.2f).margin(1e-5));
}

TEST_CASE("Block text and attributes round-trip through DWG at their size and place (issue #1732)", "[dwg][block][issue1732]") {
  ScratchDir dir("attrblk");
  const std::string path = (dir.path / "a.dwg").string();
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 10.f;
  st.drawing.blockDefs.push_back(AttributeBlock());
  st.drawing.cadBlockRefs.push_back(AttributeRef());
  st.drawing.cadBlockRefs[0].attributes[1].ownLook = true;
  st.drawing.cadBlockRefs[0].attributes[1].attrs.color = "Green";
  st.drawing.cadBlockRefAttrs.resize(1);
  // The same insert again, its own copy of a visible attribute hidden.
  st.drawing.cadBlockRefs.push_back(st.drawing.cadBlockRefs[0]);
  st.drawing.cadBlockRefs[1].attributes[1].invisible = true;
  st.drawing.cadBlockRefAttrs.resize(2);
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, path.c_str(), log));
  AppCommandState in;
  in.drawing.modelUnitsPerPlottedInch = 10.f;
  REQUIRE(ImportDwgFile(in, path.c_str(), log));
  REQUIRE(in.drawing.cadBlockRefs.size() == 2);
  REQUIRE(in.drawing.cadBlockRefs[0].attributes.size() == 3);
  CHECK(in.drawing.cadBlockRefs[0].attributes[1].attrs.color == "Green");
  CHECK_FALSE(in.drawing.cadBlockRefs[0].attributes[1].invisible);
  CHECK(in.drawing.cadBlockRefs[1].attributes[1].invisible);
  const int di = CadBlockFindDef(in.drawing.blockDefs, "ATB");
  REQUIRE(di >= 0);
  const CadBlockDefinition& def = in.drawing.blockDefs[static_cast<std::size_t>(di)];
  REQUIRE(def.attrDefs.size() == 4);
  CHECK(def.attrDefs[2].invisible);
  CHECK(def.attrDefs[3].constant);
  CadBlockRef ref = in.drawing.cadBlockRefs[0];
  ref.xf.x += in.drawing.worldDocumentOriginX;
  ref.xf.y += in.drawing.worldDocumentOriginY;
  CheckShownAttributes(def, ref);
}

TEST_CASE("A DXF insert's ATTRIBs are read, in model space and on a sheet, and block text keeps its height (issue #1732)",
          "[dxf][block][issue1732]") {
  ScratchDir dir("attrdxf");
  const std::string path = (dir.path / "a.dxf").string();
  const std::string insert = "  0\nINSERT\n  8\n0\n 66\n1\n  2\nATB\n 10\n50.0\n 20\n20.0\n 41\n2.0\n 42\n2.0\n 43\n2.0\n 50\n30.0\n";
  const std::string attrib = "  0\nATTRIB\n  8\n0\n 10\n49.97436\n 20\n25.75870\n 40\n2.0\n  1\nA LONGER VALUE\n  2\nMID\n 70\n0\n 50\n30.0\n"
                             "101\nEmbedded Object\n 10\n0.0\n 40\n9.0\n  1\nEMBEDDED\n 70\n1\n"
                             "  0\nATTRIB\n  8\nELEV\n 10\n50.0\n 20\n20.0\n 40\n2.0\n  1\n45%%d\n  2\nANGLE\n 70\n1\n"
                             "  0\nSEQEND\n  8\n0\n";
  const std::string line = "  0\nLINE\n  8\n0\n 10\n0.0\n 20\n0.0\n 11\n1.0\n 21\n0.0\n";
  std::string sheet = insert + attrib;
  for (std::size_t at = 0; (at = sheet.find("  8\n0\n", at)) != std::string::npos; at += 12)
    sheet.insert(at, " 67\n1\n");
  {
    std::ofstream out(path, std::ios::binary);
    out << "  0\nSECTION\n  2\nBLOCKS\n  0\nBLOCK\n  8\n0\n  2\nATB\n 70\n2\n 10\n3.0\n 20\n0.0\n"  // the base point
        << line << "  0\nTEXT\n  8\n0\n 10\n4.0\n 20\n5.0\n 40\n2.0\n  1\nTXT\n"
        << "  0\nATTDEF\n  8\n0\n 10\n10.14286\n 20\n2.5\n 40\n1.0\n  1\nAB\n  3\np\n  2\nMID\n 70\n0\n"
        << "101\nEmbedded Object\n 70\n1\n"
        << "  0\nATTDEF\n  8\nELEV\n 10\n4.0\n 20\n7.0\n 40\n1.0\n  1\nH\n  3\np\n  2\nHID\n 70\n1\n"
        << "  0\nENDBLK\n  8\n0\n  0\nENDSEC\n  0\nSECTION\n  2\nENTITIES\n" << insert << attrib << line << sheet
        << "  0\nENDSEC\n  0\nEOF\n";
  }
  AppCommandState in;
  in.drawing.modelUnitsPerPlottedInch = 10.f;
  std::vector<std::string> log;
  REQUIRE(ImportDxfFile(in, path.c_str(), log));
  const int di = CadBlockFindDef(in.drawing.blockDefs, "ATB");
  REQUIRE(di >= 0);
  const CadBlockDefinition& def = in.drawing.blockDefs[static_cast<std::size_t>(di)];
  REQUIRE(def.attrDefs.size() == 2);
  CHECK_FALSE(def.attrDefs[0].invisible);
  CHECK(def.attrDefs[1].invisible);
  CHECK(def.attrDefs[1].attrs.layer == "ELEV");
  CHECK(def.attrDefs[0].localX == Catch::Approx(7.14286f));
  CHECK(def.content.line(0).x0 == Catch::Approx(-3.0));
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  REQUIRE(in.drawing.paperLayouts[0].paperBlockRefs.size() == 1);
  for (CadBlockRef ref : {in.drawing.cadBlockRefs[0], in.drawing.paperLayouts[0].paperBlockRefs[0]}) {
    REQUIRE(ref.attributes.size() == 2);
    CHECK(ref.attributes[0].value == "A LONGER VALUE");
    CHECK_FALSE(ref.attributes[0].invisible);
    CHECK(ref.attributes[1].value == "45\xC2\xB0");
    CHECK(ref.attributes[1].invisible);
    CHECK(ref.attributes[1].attrs.layer == "ELEV");
    ref.xf.x = 50.0;
    ref.xf.y = 20.0;
    std::vector<CadAnnotation> texts;
    std::vector<EntityAttributes> attrs;
    CadBlockCollectWorldAnnotations({def}, ref, &texts, {}, &attrs);
    REQUIRE(texts.size() == 2);
    const CadAnnotation* txt = ShownText(texts, "TXT");
    const CadAnnotation* mid = ShownText(texts, "A LONGER VALUE");
    REQUIRE(txt != nullptr);
    REQUIRE(mid != nullptr);
    CHECK(txt->insX == Catch::Approx(50.0 + 2.0 * (std::cos(0.5235988) - 5.0 * std::sin(0.5235988))).margin(1e-3));
    CHECK(txt->plottedHeightInches == Catch::Approx(0.4f).margin(1e-4));
    CHECK(mid->plottedHeightInches == Catch::Approx(0.2f).margin(1e-4));
    CHECK(mid->insX == Catch::Approx(49.97436f).margin(1e-2));
    CHECK(mid->insY == Catch::Approx(25.75870f).margin(1e-2));
  }
  // Written back, the block's text keeps its height in drawing units.
  const std::string again = (dir.path / "b.dxf").string();
  REQUIRE(ExportDxfFile(in, again.c_str(), log));
  AppCommandState back;
  back.drawing.modelUnitsPerPlottedInch = 10.f;
  REQUIRE(ImportDxfFile(back, again.c_str(), log));
  const int bi = CadBlockFindDef(back.drawing.blockDefs, "ATB");
  REQUIRE(bi >= 0);
  REQUIRE(back.drawing.blockDefs[static_cast<std::size_t>(bi)].content.cadAnnotations.size() == 1);
  CHECK(back.drawing.blockDefs[static_cast<std::size_t>(bi)].content.cadAnnotations[0].plottedHeightInches == Catch::Approx(0.2f).margin(1e-4));
}

TEST_CASE("A DWG opens on its own current layer, not a frozen layer 0 (issue #1624)", "[dwg][libredwg][issue1624]") {
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, SamplePath("rapides-substation-civil3d.dwg").c_str(), log, /*asDxf=*/false));
  // Layer 0 is frozen in this drawing; objects drawn on it would show in no box selection.
  CHECK(state.drawing.currentLayer == "0MISCTOPO");
}

TEST_CASE("DWG save preserves linetype embedded text and shapes (issue #1624)", "[dwg][libredwg][issue1624]") {
  ScratchDir dir("ltype-embeds");
  AppCommandState out;
  std::vector<std::string> log;
  CadLinetypeDef gas;
  gas.name = "GAS_LINE";
  gas.elements = {0.5, -0.2, -0.25};
  CadLinetypeEmbed gasText;
  gasText.afterElement = 1;
  gasText.text = "GAS";
  gasText.scale = 0.15;
  gasText.rotationRad = 0.25;
  gasText.absoluteRotation = true;
  gasText.offsetX = -0.1;
  gasText.offsetY = -0.05;
  gas.embeds.push_back(gasText);
  out.drawing.linetypes.push_back(gas);

  CadLinetypeDef batt;
  batt.name = "BATT_SHAPE";
  batt.elements = {0.0, -0.1, -0.1};
  CadLinetypeEmbed battShape;
  battShape.afterElement = 1;
  battShape.shape = 132;
  battShape.scale = 0.2;
  battShape.offsetX = 0.05;
  batt.embeds.push_back(battShape);
  out.drawing.linetypes.push_back(batt);

  CadLayerRow l1;
  l1.name = "GAS";
  l1.linetype = "GAS_LINE";
  out.drawing.drawingLayerTable.push_back(l1);
  CadLayerRow l2;
  l2.name = "BATT";
  l2.linetype = "BATT_SHAPE";
  out.drawing.drawingLayerTable.push_back(l2);

  const std::string path = (dir.path / "ltype-embeds.dwg").string();
  REQUIRE(ExportDwgFile(out, path.c_str(), log));

  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, path.c_str(), log, /*asDxf=*/false));
  const auto findLt = [&](const std::string& name) -> const CadLinetypeDef* {
    for (const auto& def : in.drawing.linetypes)
      if (def.name == name) return &def;
    return nullptr;
  };
  const CadLinetypeDef* gasIn = findLt("GAS_LINE");
  REQUIRE(gasIn != nullptr);
  REQUIRE(gasIn->embeds.size() == 1);
  CHECK(gasIn->embeds[0].afterElement == 1);
  CHECK(gasIn->embeds[0].text == "GAS");
  CHECK(gasIn->embeds[0].scale == Catch::Approx(0.15).margin(1e-4));
  CHECK(gasIn->embeds[0].rotationRad == Catch::Approx(0.25).margin(1e-4));
  CHECK(gasIn->embeds[0].absoluteRotation);
  CHECK(gasIn->embeds[0].offsetX == Catch::Approx(-0.1).margin(1e-4));
  CHECK(gasIn->embeds[0].offsetY == Catch::Approx(-0.05).margin(1e-4));

  const CadLinetypeDef* battIn = findLt("BATT_SHAPE");
  REQUIRE(battIn != nullptr);
  REQUIRE(battIn->embeds.size() == 1);
  CHECK(battIn->embeds[0].afterElement == 1);
  CHECK(battIn->embeds[0].shape == 132);
  CHECK(battIn->embeds[0].scale == Catch::Approx(0.2).margin(1e-4));
  CHECK(battIn->embeds[0].offsetX == Catch::Approx(0.05).margin(1e-4));
}
