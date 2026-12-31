#include "LibreDwgCadTestFixtures.hpp"
#include "LibreDwgCivilWriter.hpp"
#include "ToolspaceCatalog.hpp"

#include <limits>
#include <memory>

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
  CHECK(basic->color == "White");  // index 7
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

TEST_CASE("Civil 3D feature lines import editable geometry without their proxy boxes",
          "[dwg][libredwg][civil3d][feature-line]") {
  AppCommandState state;
  std::vector<std::string> log;
  const std::string path = SamplePath("civil3d-feature-lines.dwg");
  REQUIRE(ImportLibreCadFile(state, path.c_str(), log, false));

  CAPTURE(log);
  REQUIRE(state.drawing.featureLineInfo.size() == 3);
  CHECK(state.drawing.userPolylineClosed.size() == 6);  // The parcel supplies the remaining proxies.
  CHECK(std::any_of(log.begin(), log.end(), [](const std::string& line) {
    return line.find("AECC_FEATURE_LINE(geometry unavailable; cached preview omitted)\" × 1") !=
           std::string::npos;
  }));
  CHECK(std::any_of(log.begin(), log.end(), [](const std::string& line) {
    return line.find("relative offsets and surface retained; automatic surface updates unavailable") !=
           std::string::npos;
  }));
  CHECK(state.drawing.featureLineOffsets == std::vector<int>{0, 5, 9, 12});
  CHECK(state.drawing.featureLineClosed == std::vector<uint8_t>{0, 0, 1});
  CHECK(state.drawing.featureLineElevPt == std::vector<uint8_t>{0, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0});
  CHECK(state.drawing.featureLineInfo[0].name == "Fixture 0");
  CHECK(state.drawing.featureLineInfo[0].description == "Known feature line");
  CHECK(state.drawing.featureLineInfo[1].bulgeAt(0) == Catch::Approx(0.2360679775));
  CHECK(state.drawing.featureLineInfo[1].bulgeAt(1) == Catch::Approx(0.2360679775));
  CHECK(state.drawing.featureLineAttrs[1].layer == "Feature lines");
  CHECK(state.drawing.featureLineVerts[5] == 103.0);
  CHECK(state.drawing.featureLineVerts[8] == 104.0);
  CHECK(state.drawing.featureLineVerts[11] == 110.0);
  CHECK(state.drawing.featureLineVerts[29] == 95.0);
  const auto& relative = state.drawing.featureLineInfo[2];
  CHECK(relative.relativeSurfaceHandle != 0);
  CHECK(relative.relativeSurfaceName == "Feature terrain");
  REQUIRE(relative.relativeElevations.size() == 3);
  CHECK(relative.relativeElevations[0] == 5.0);
  CHECK_FALSE(relative.relativeElevations[1].has_value());

  std::vector<std::string> toolspace;
  AppendToolspaceProspectorLines(state, &toolspace);
  const auto flHeader = std::find(toolspace.begin(), toolspace.end(), "Feature Lines");
  REQUIRE(flHeader != toolspace.end());
  REQUIRE(std::distance(flHeader, toolspace.end()) >= 4);
  CHECK(flHeader[1] == "Fixture 0");
  CHECK(flHeader[2] == "Fixture 1");
  CHECK(flHeader[3] == "Fixture 2");

  // Elevation table uses arc length along curved segments and supports inserting/deleting
  // an intermediate elevation point on an arc while preserving its total bulge.
  std::vector<FeatureLineElevRow> rows;
  REQUIRE(BuildFeatureLineElevTable(state, 1, &rows));
  REQUIRE(rows.size() == 4);
  const double originalSeg0Len = rows[0].lengthAhead;
  CHECK(originalSeg0Len > 20.0);  // arc length exceeds chord length on the curved segment
  const double originalBulge0 = state.drawing.featureLineInfo[1].bulgeAt(0);
  {
    std::vector<std::string> editLog;
    REQUIRE(InsertFeatureLineElevationPoint(state, 2, originalSeg0Len * 0.5, 102.5f, editLog));
    REQUIRE(state.drawing.featureLineOffsets[2] - state.drawing.featureLineOffsets[1] == 5);
    CHECK(state.drawing.featureLineInfo[1].segmentBulges.size() == 5);
    CHECK(state.drawing.featureLineInfo[1].bulgeAt(0) == Catch::Approx(std::tan(std::atan(originalBulge0) * 0.5)));
    CHECK(state.drawing.featureLineInfo[1].bulgeAt(1) == Catch::Approx(std::tan(std::atan(originalBulge0) * 0.5)));
    REQUIRE(DeleteFeatureLineElevationPoint(state, 2, 2, editLog));
    REQUIRE(state.drawing.featureLineOffsets[2] - state.drawing.featureLineOffsets[1] == 4);
    CHECK(state.drawing.featureLineInfo[1].bulgeAt(0) == Catch::Approx(originalBulge0));
  }

  SelectedEntity picked;
  const double arcX = 1008.81966 - state.drawing.worldDocumentOriginX;
  const double arcY = 2092.63932 - state.drawing.worldDocumentOriginY;
  REQUIRE(PickClosestCadEntity(state, arcX, arcY, 0.05f, &picked, nullptr));
  CHECK(picked.type == SelectedEntity::Type::FeatureLine);
  CHECK(picked.index == 1);

  ScratchDir scratch("civil-feature-line-roundtrip");
  const std::string saved = (scratch.path / "feature-lines.dwg").string();
  REQUIRE(SaveDrawingDocument(state, saved.c_str(), log));
  AppCommandState reopened;
  REQUIRE(OpenDrawingDocument(reopened, saved.c_str(), log));
  REQUIRE(reopened.drawing.featureLineInfo.size() == 3);
  CHECK(reopened.drawing.featureLineInfo[1].segmentBulges == state.drawing.featureLineInfo[1].segmentBulges);
  CHECK(reopened.drawing.featureLineInfo[2].relativeSurfaceHandle == relative.relativeSurfaceHandle);
  CHECK(reopened.drawing.featureLineInfo[2].relativeSurfaceName == relative.relativeSurfaceName);
  CHECK(reopened.drawing.featureLineInfo[2].relativeElevations == relative.relativeElevations);
  CHECK(reopened.drawing.userPolylineClosed.size() == state.drawing.userPolylineClosed.size());
}

TEST_CASE("Civil 3D single-line site graphs preserve segment order with sparse vertex IDs",
          "[dwg][libredwg][civil3d][feature-line]") {
  // Synthetic site graph with vertex storage order 303, 301, 302 and segment order
  // 301 -> 303 -> 302. The coordinates are independent of the reported drawing.
  const unsigned char bytes[] = {
      0x2f, 0x81, 0x60, 0x04, 0x00, 0x02, 0x00, 0x30, 0x01, 0x00, 0x00, 0x40, 0xc2,
      0xf0, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xd1, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x3e, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x0a, 0x10, 0x10, 0x5a, 0x02, 0x00, 0x01, 0x52, 0x0b, 0x80, 0x40, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x94, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x71, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2e, 0x40, 0x52, 0x14,
      0x80, 0xc8, 0x48, 0x60, 0x10, 0x02, 0x00, 0x81, 0xd2, 0x64, 0x16, 0x80, 0x80,
      0x00, 0x20, 0x28, 0x0c, 0x81, 0x05, 0xe0, 0x20, 0x00, 0x08, 0x0a, 0x02, 0x81,
      0x21, 0x41, 0x70, 0x08, 0x00, 0x00,
  };
  const auto decoded = libredwgcivil::DecodeFeatureLineGeometry(bytes, 877, false, true);
  REQUIRE(decoded.has_value());
  REQUIRE(decoded->vertices.size() == 3);
  CHECK_FALSE(decoded->closed);
  CHECK(decoded->vertices[0].point.x == 0);
  CHECK(decoded->vertices[1].point.x == 20);
  CHECK(decoded->vertices[1].point.z == 12);
  CHECK(decoded->vertices[2].point.x == 50);
  CHECK(decoded->vertices[2].point.z == 15);
  CHECK_FALSE(libredwgcivil::DecodeFeatureLineGeometry(bytes, 876, false, true).has_value());
}

TEST_CASE("Civil 3D feature-line decoders reject malformed or truncated inputs safely",
          "[dwg][libredwg][civil3d][feature-line]") {
  CHECK_FALSE(libredwgcivil::DecodeFeatureLineText(nullptr, 64, 32, 32).has_value());
  CHECK_FALSE(libredwgcivil::DecodeFeatureLineGeometry(nullptr, 64, false).has_value());
  const std::vector<unsigned char> wrongPrefix = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  CHECK_FALSE(libredwgcivil::DecodeFeatureLineText(wrongPrefix.data(), 64, 32, 32).has_value());
  CHECK_FALSE(libredwgcivil::DecodeFeatureLineText(wrongPrefix.data(), 64, 80, 16).has_value());
  CHECK_FALSE(libredwgcivil::DecodeFeatureLineGeometry(wrongPrefix.data(), 64, false).has_value());
  CHECK_FALSE(libredwgcivil::DecodeFeatureLineGeometry(wrongPrefix.data(), 64, true).has_value());
  const std::vector<unsigned char> validPrefixOnly = {0x2f, 0x81, 0x60, 0x04, 0x00, 0x02, 0x00};
  CHECK_FALSE(libredwgcivil::DecodeFeatureLineGeometry(validPrefixOnly.data(), validPrefixOnly.size() * 8, false).has_value());
}

TEST_CASE("Curved feature lines keep near-full-circle bulges and rendered-chord picking accuracy",
          "[dwg][libredwg][civil3d][feature-line]") {
  // Boundary 1: deleting an elevation point on a near-full-circle arc (bulge = 1,000,000)
  // reconstructs the original bulge without flattening.
  {
    AppCommandState state;
    state.drawing.featureLineOffsets = {0, 2};
    state.drawing.featureLineVerts = {0.0, 0.0, 10.0, 1.0, 0.0, 12.0};
    state.drawing.featureLineClosed = {0};
    state.drawing.featureLineElevPt = {0, 0};
    CadFeatureLineInfo info;
    info.name = "NearCircle";
    info.segmentBulges = {1000000.0, 0.0};
    state.drawing.featureLineInfo.push_back(std::move(info));
    state.drawing.featureLineAttrs.push_back(EntityAttributes{});

    std::vector<FeatureLineElevRow> rows;
    REQUIRE(BuildFeatureLineElevTable(state, 0, &rows));
    REQUIRE(rows.size() == 2);
    std::vector<std::string> editLog;
    REQUIRE(InsertFeatureLineElevationPoint(state, 1, rows[0].lengthAhead * 0.5, 11.0f, editLog));
    REQUIRE(state.drawing.featureLineInfo[0].segmentBulges.size() == 3);
    REQUIRE(DeleteFeatureLineElevationPoint(state, 1, 2, editLog));
    REQUIRE(state.drawing.featureLineInfo[0].segmentBulges.size() == 2);
    CHECK(state.drawing.featureLineInfo[0].bulgeAt(0) == Catch::Approx(1000000.0).epsilon(1e-6));
  }

  // Boundary 2: a radius-100 semicircle's rendered chord midpoint is selectable within 0.05 tolerance
  // because rendering and picking share PlanBulgeArcSegmentCount.
  {
    AppCommandState state;
    state.drawing.featureLineOffsets = {0, 2};
    state.drawing.featureLineVerts = {0.0, 0.0, 0.0, 200.0, 0.0, 0.0};
    state.drawing.featureLineClosed = {0};
    state.drawing.featureLineElevPt = {0, 0};
    CadFeatureLineInfo info;
    info.name = "Radius100Semi";
    info.segmentBulges = {1.0, 0.0};
    state.drawing.featureLineInfo.push_back(std::move(info));
    state.drawing.featureLineAttrs.push_back(EntityAttributes{});

    const BulgeArcSpan arc = BulgeArc(0.0, 0.0, 200.0, 0.0, 1.0);
    REQUIRE(arc.valid);
    const int nseg = PlanBulgeArcSegmentCount(arc);
    CHECK(nseg > 96);  // finer than fixed 7.5-deg chords (which had ~0.214 sagitta at R=100)
    const double u0 = arc.startAngle;
    const double u1 = arc.startAngle + arc.sweep / static_cast<double>(nseg);
    const double midX = 0.5 * ((arc.cx + arc.radius * std::cos(u0)) + (arc.cx + arc.radius * std::cos(u1)));
    const double midY = 0.5 * ((arc.cy + arc.radius * std::sin(u0)) + (arc.cy + arc.radius * std::sin(u1)));
    SelectedEntity picked;
    REQUIRE(PickClosestCadEntity(state, midX, midY, 0.05f, &picked, nullptr));
    CHECK(picked.type == SelectedEntity::Type::FeatureLine);
    CHECK(picked.index == 0);
  }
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

namespace {

void AppendCivilTestBits(libredwgcivil::CivilGeometryBits& output,
                         const libredwgcivil::CivilGeometryBits& input) {
  for (std::size_t i = 0; i < input.bitCount; ++i) {
    const unsigned char bit = (input.bytes[i / 8] >> (7 - i % 8)) & 1;
    const std::size_t offset = output.bitCount++ % 8;
    if (offset == 0) output.bytes.push_back(0);
    output.bytes.back() |= static_cast<unsigned char>(bit << (7 - offset));
  }
}

}  // namespace

TEST_CASE("Native Civil 3D compact point numbers encode at the bit-long boundary",
          "[dwg][libredwg][civil3d][civil-payload-write]") {
  const int number = GENERATE(1, 255, 256, 65537, (std::numeric_limits<int>::max)());
  const auto encoded = libredwgcivil::EncodeCogoPointNumber(number);
  REQUIRE(encoded);
  CHECK(encoded->bitCount == (number < 256 ? 10 : 34));
  libredwgcivil::CivilGeometryBits record{{0x2f, 0x81, 0}, 18};
  AppendCivilTestBits(record, *encoded);
  CHECK(libredwgcivil::DecodeCogoPointNumber(record.bytes.data(), record.bitCount) == number);
  CHECK_FALSE(libredwgcivil::EncodeCogoPointNumber(0));
}

TEST_CASE("Native COGO point nodes encode shared world coordinates and label visibility",
          "[dwg][libredwg][civil3d][civil-payload-write]") {
  using namespace libredwgcivil;
  std::vector<PointLocation> points{
      {4097, {12.25, 31.75, 4.5}, true},
      {42, {1000000.00025, -1, 0}, false},
  };
  const auto encoded = EncodePointNodeLocations(points);
  REQUIRE(encoded);
  const auto decoded = DecodePointNodeLocations(encoded->bytes.data(), encoded->bitCount);
  REQUIRE(decoded);
  REQUIRE(decoded->size() == points.size());
  for (std::size_t i = 0; i < points.size(); ++i) {
    CHECK((*decoded)[i].number == points[i].number);
    CHECK((*decoded)[i].location.x == points[i].location.x);
    CHECK((*decoded)[i].location.y == points[i].location.y);
    CHECK((*decoded)[i].location.z == points[i].location.z);
    CHECK((*decoded)[i].labelVisible == points[i].labelVisible);
  }
  points.back().number = points.front().number;
  CHECK_FALSE(EncodePointNodeLocations(points));
}

TEST_CASE("Native TIN tables encode visible triangles and the hidden superstructure",
          "[dwg][libredwg][civil3d][civil-payload-write]") {
  using namespace libredwgcivil;
  const std::vector<TinTableVertex> vertices{
      {{-100, -100, 0}}, {{100, -100, 0}}, {{100, 100, 0}}, {{-100, 100, 0}},
      {{1, 2, -2.5}}, {{7, 2, 3.25}}, {{1, 6, 2}},
  };
  std::vector<TinTableTriangle> triangles{
      {{0, 1, 4}, {UINT32_MAX, UINT32_MAX, UINT32_MAX}, 1},
      {{4, 5, 6}},
  };
  const auto encoded = EncodeTinTables(vertices, triangles);
  REQUIRE(encoded);
  CivilGeometryBits record{{0x54, 0x30, 0, 0, 0}, 35};
  AppendCivilTestBits(record, *encoded);
  const auto decoded = DecodeTinSurface(record.bytes.data(), record.bitCount);
  REQUIRE(decoded);
  CHECK(decoded->hiddenTriangles == 1);
  CHECK(decoded->vertsXyz == std::vector<double>{1, 2, -2.5, 7, 2, 3.25, 1, 6, 2});
  CHECK(decoded->indices == std::vector<uint32_t>{0, 1, 2});
  triangles.back().neighbors[1] = 2;
  CHECK_FALSE(EncodeTinTables(vertices, triangles));
}

TEST_CASE("Native alignment sub-entities encode all supported geometry kinds",
          "[dwg][libredwg][civil3d][civil-payload-write]") {
  using namespace libredwgcivil;
  const uint8_t kind = GENERATE(Catch::Generators::range<uint8_t>(0, 15));
  AlignmentSubEntityRecord source;
  source.kind = static_cast<AlignmentSubEntityKind>(kind);
  source.id = 1000;
  source.previous = 1;
  source.next = 2;
  source.ax = 1;
  source.ay = 2;
  source.bx = 3;
  source.by = 4;
  source.cx = 2;
  source.cy = 6;
  source.radius = 125.5;
  source.length = 100.25;
  source.spiralIn = 40.25;
  source.spiralOut = 40.75;
  source.clockwise = false;
  const auto encoded = EncodeAlignmentSubEntity(source);
  REQUIRE(encoded);
  CivilGeometryBits record{std::vector<unsigned char>(45), 354};
  // The 16-bit type signature followed by the 19-bit Civil 3D 2026 revision.
  record.bytes[0] = 0x54;
  record.bytes[1] = 0x25;
  record.bytes[2] = 0x41;
  record.bytes[3] = 0x50;
  record.bytes[4] = 0x80;
  AppendCivilTestBits(record, *encoded);
  AppendCivilTestBits(record, CivilGeometryBits{std::vector<unsigned char>(9), 72});
  const auto decoded = DecodeAlignment(record.bytes.data(), record.bitCount, record.bitCount, 0);
  REQUIRE(decoded);
  REQUIRE(decoded->subEntities.size() == 1);
  const auto& sub = decoded->subEntities.front();
  CHECK(sub.kind == source.kind);
  CHECK(sub.id == source.id);
  CHECK(sub.previous == source.previous);
  CHECK(sub.next == source.next);
  source.next = source.id;
  CHECK_FALSE(EncodeAlignmentSubEntity(source));
}

TEST_CASE("Standalone Civil 3D feature-line topology encodes curves and elevation points",
          "[dwg][libredwg][civil3d][feature-line-topology]") {
  const bool closed = GENERATE(false, true);
  const bool relative = GENERATE(false, true);
  libredwgcivil::FeatureLineRecord record;
  record.closed = closed;
  record.vertices = {
      {{0.0, 1.0, -4.5}, false, std::nullopt, 0.25},
      {{3.25, 2.0, 0.0}, true, std::nullopt, 0.5},
      {{7.0, 4.0, 2.5}, false, std::nullopt, 0.0},
      {{8.0, 4.0, 3.0}, false, std::nullopt, closed ? -0.125 : 0.0},
  };
  if (relative) record.vertices[1].relativeElevation = -0.75;
  const auto encoded = libredwgcivil::EncodeFeatureLineTopology(record, relative);
  REQUIRE(encoded);

  // Supply the version prefix the reader expects before scanning for the topology section.
  std::vector<unsigned char> recordBytes{0x2f, 0x81};
  recordBytes.insert(recordBytes.end(), encoded->bytes.begin(), encoded->bytes.end());
  const auto decoded = libredwgcivil::DecodeFeatureLineGeometry(
      recordBytes.data(), 16 + encoded->bitCount, relative);
  REQUIRE(decoded);
  CHECK(decoded->closed == record.closed);
  REQUIRE(decoded->vertices.size() == record.vertices.size());
  for (std::size_t i = 0; i < record.vertices.size(); ++i) {
    const auto& expected = record.vertices[i];
    const auto& actual = decoded->vertices[i];
    CHECK(actual.point.x == expected.point.x);
    CHECK(actual.point.y == expected.point.y);
    CHECK(actual.point.z == expected.point.z);
    CHECK(actual.bulge == expected.bulge);
    CHECK(actual.elevationPoint == expected.elevationPoint);
    CHECK(actual.relativeElevation == expected.relativeElevation);
  }

  record.vertices.front().elevationPoint = true;
  CHECK_FALSE(libredwgcivil::EncodeFeatureLineTopology(record, relative));
}

TEST_CASE("Standalone DWG export retains native Civil 3D entity classes",
          "[.native-civil-export][dwg][libredwg][civil3d]") {
  const auto fixture = GENERATE(
      (std::array<const char*, 2>{"rapides-substation-civil3d.dwg", "AECC_COGO_POINT"}),
      (std::array<const char*, 2>{"rapides-substation-civil3d.dwg", "AECC_TIN_SURFACE"}),
      (std::array<const char*, 2>{"civil3d-alignment-fixture.dwg", "AECC_ALIGNMENT"}),
      (std::array<const char*, 2>{"civil3d-feature-lines.dwg", "AECC_FEATURE_LINE"}));
  const auto countClass = [&](const std::string& path) {
    Dwg_Data drawing{};
    REQUIRE(dwg_read_file(path.c_str(), &drawing) < DWG_ERR_CRITICAL);
    std::size_t count = 0;
    for (BITCODE_BL i = 0; i < drawing.num_objects; ++i) {
      const Dwg_Object& object = drawing.object[i];
      if (object.supertype != DWG_SUPERTYPE_ENTITY || object.type < 500 ||
          object.type - 500 >= drawing.num_classes) continue;
      const char* name = drawing.dwg_class[object.type - 500].dxfname;
      if (name && std::string_view(name) == fixture[1]) ++count;
    }
    dwg_free(&drawing);
    return count;
  };

  CAPTURE(fixture[0], fixture[1]);
  const std::string input = SamplePath(fixture[0]);
  const std::size_t expected = countClass(input);
  REQUIRE(expected > 0);
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, input.c_str(), log, false));
  state.dwgExportVersion = DwgSaveVersion::R2018;
  ScratchDir dir("native-civil-export");
  const std::string output = (dir.path / "export.dwg").string();
  REQUIRE(ExportDwgFile(state, output.c_str(), log));
  CHECK(countClass(output) == expected);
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
  libredwgcivil::TinSurfaceIdentity identity;
  CHECK_FALSE(libredwgcivil::DecodeTinSurface(surface->unknown_bits, 481000, &identity).has_value());
  REQUIRE(identity.revision);
  CHECK(*identity.revision == 0x718ea);

  std::vector<unsigned char> copy(surface->unknown_bits, surface->unknown_bits + (bits + 7) / 8);
  copy[0] ^= 0x01;  // signature mismatch
  CHECK_FALSE(libredwgcivil::DecodeTinSurface(copy.data(), bits).has_value());
  copy[0] ^= 0x01;
  copy[2] ^= 0x10;  // Different revision with the same table layout.
  const auto compatible = libredwgcivil::DecodeTinSurface(copy.data(), bits);
  REQUIRE(compatible.has_value());
  CHECK(compatible->indices == decoded->indices);
  // This fixture repeats the name in an edit record before the surface metadata.
  // Rename only the edit record and verify the decoder still returns the surface name.
  constexpr std::size_t editNameByte = 593832 / 8;
  REQUIRE(copy[editNameByte] == 'S');
  copy[editNameByte] = 'X';
  const auto renamedEdit = libredwgcivil::DecodeTinSurface(copy.data(), bits);
  REQUIRE(renamedEdit.has_value());
  CHECK(renamedEdit->name == u"Surface");

  // Corrupt the first triangle's vertex index while leaving the name record intact.
  constexpr std::size_t corruptIndexBit = 481665 + 24;
  copy[corruptIndexBit / 8] ^= static_cast<unsigned char>(0x80u >> (corruptIndexBit % 8));
  CHECK_FALSE(libredwgcivil::DecodeTinSurface(copy.data(), bits, &identity).has_value());
  CHECK(identity.name == u"Surface");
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
  state.dwgExportVersion = DwgSaveVersion::R2010;  // Block fallback path (R2018 writes native AECC_COGO_POINT)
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
      if (drawing.header.version >= R_2018)
        CHECK(object.tio.entity->tio.ATTRIB->mtext_type == 1);
      CHECK(object.tio.entity->entmode == 0);
      REQUIRE(object.tio.entity->ownerhandle != nullptr);
      const auto* owner = dwg_resolve_handle_silent(&drawing, object.tio.entity->ownerhandle->absolute_ref);
      REQUIRE(owner != nullptr);
      CHECK(owner->fixedtype == DWG_TYPE_INSERT);
    }
    if (object.fixedtype == DWG_TYPE_ATTDEF) {
      CHECK(object.tio.entity->tio.ATTDEF->width_factor == Catch::Approx(1.0));
      if (drawing.header.version >= R_2018)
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
  CHECK(state.drawing.cadTableAttrs.front().lineweightMm < 0.f);  // Civil 3D draws a table's parts ByLayer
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
  CHECK((error & ~DWG_ERR_UNHANDLEDCLASS) == 0);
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
      std::filesystem::path(GOSURVEY_SAMPLES_DIR).parent_path().parent_path() / "build" / "artifacts" / "full-baseline-audit";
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

TEST_CASE("Civil point label styles keep their text color and read past the previous property's bit",
          "[dwg][libredwg][civil3d][styles]") {
  const std::string sample = SamplePath("rapides-substation-civil3d.dwg");
  AppCommandState state;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(state, sample.c_str(), log, false));
  const auto color = [&](const char* name) {
    for (const auto& style : state.drawing.surveyPointLabelStyles)
      if (style.name == name) return style.color;
    return std::string("missing");
  };
  // As Civil 3D 2026 reports them.
  CHECK(color("Point Number Only") == "#FFFF00");
  CHECK(color("Elevation Only") == "#FF0000");
  CHECK(color("Description Only") == "#00FF00");
  CHECK(color("Northing and Easting") == "ByLayer");

  // A style whose previous property is set has a one just before the visibility header. Reading that
  // bit as part of the header lost the style, and its points fell back to their group's label.
  Dwg_Data drawing{};
  REQUIRE(dwg_read_file(sample.c_str(), &drawing) < DWG_ERR_CRITICAL);
  const Dwg_Object* object = dwg_resolve_handle_silent(&drawing, 0x1909);
  REQUIRE(object != nullptr);
  const std::size_t bits = object->num_unknown_bits;
  const std::size_t strings = object->bitsize - object->common_size - object->bitsize_pos - 17 - object->stringstream_size;
  std::vector<unsigned char> bytes(object->unknown_bits, object->unknown_bits + (bits + 7) / 8);
  const auto bit = [&](std::size_t at) { return (bytes[at / 8] >> (7 - at % 8)) & 1; };
  const std::string header = "1011010";
  const std::string suffix = "100100000000000101100100000000000001000";
  std::size_t found = 0;
  for (std::size_t at = 9; at + suffix.size() <= strings && found == 0; ++at) {
    bool same = true;
    for (std::size_t i = 0; same && i < suffix.size(); ++i) same = bit(at + i) == suffix[i] - '0';
    for (std::size_t i = 0; same && i < header.size(); ++i) same = bit(at - 8 + i) == header[i] - '0';
    if (same) found = at;
  }
  REQUIRE(found != 0);
  for (int flip = 0; flip < 2; ++flip) {
    const auto decoded = libredwgcivil::DecodeLabelStyle(bytes.data(), bits, strings, object->stringstream_size);
    REQUIRE(decoded.has_value());
    CHECK(decoded->name == u"Point Number Only");
    CHECK(decoded->visible);
    bytes[(found - 9) / 8] ^= static_cast<unsigned char>(0x80 >> ((found - 9) % 8));
  }
  CHECK_FALSE(libredwgcivil::DecodeLabelTextColor(nullptr, 64, 64).has_value());
  dwg_free(&drawing);
}

TEST_CASE("A ByBlock Civil point label takes its point's color, not its label layer's", "[dwg][civil3d][styles]") {
  AppCommandState state;
  CadLayerRow pointLayer, labelLayer;
  pointLayer.name = "PILE";
  pointLayer.color = "ACI:6";
  labelLayer.name = "LABEL";
  labelLayer.color = "ACI:11";
  state.drawing.drawingLayerTable = {pointLayer, labelLayer};
  SurveyPointLabelStyleDefinition style;
  style.name = "Point Number Only";
  style.layer = "LABEL";
  style.color = "ByBlock";
  style.civilTextContents = {"<[16797697(2593)]>"};
  state.drawing.surveyPointLabelStyles = {style};
  SurveyPoint point;
  point.id = 5000;
  point.layer = "PILE";
  point.labelStyle = SurveyPointLabelStyle::NumberOnly;
  point.labelStyleName = style.name;
  state.drawing.surveyPoints = {point};
  EnsureSurveyPointLabelMtext(state, 0, nullptr);
  REQUIRE(state.drawing.cadAnnotations.size() == 1);
  CHECK(state.drawing.cadAnnotations[0].text == "5000");
  CHECK(state.drawing.cadAnnotationAttrs[0].layer == "LABEL");
  CHECK(state.drawing.cadAnnotationAttrs[0].color == "ACI:6");
  state.drawing.surveyPoints[0].color = "ACI:3";
  EnsureSurveyPointLabelMtext(state, 0, nullptr);
  CHECK(state.drawing.cadAnnotationAttrs[0].color == "ACI:3");
}

namespace {

AppCommandState MakeAllFourCivil3dObjectsState() {
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  st.drawing.worldDocumentOriginX = 1000.0;
  st.drawing.worldDocumentOriginY = 2000.0;

  CadLayerRow nodeLayer;
  nodeLayer.name = "V-NODE";
  nodeLayer.color = "ACI:3";
  CadLayerRow topoLayer;
  topoLayer.name = "C-TOPO";
  topoLayer.color = "ACI:2";
  CadLayerRow alignLayer;
  alignLayer.name = "C-ROAD-CNTR";
  alignLayer.color = "ACI:1";
  CadLayerRow flLayer;
  flLayer.name = "C-GRAD-FRLN";
  flLayer.color = "ACI:5";
  st.drawing.drawingLayerTable.push_back(nodeLayer);
  st.drawing.drawingLayerTable.push_back(topoLayer);
  st.drawing.drawingLayerTable.push_back(alignLayer);
  st.drawing.drawingLayerTable.push_back(flLayer);

  // 1. COGO points (3 points, one with empty raw description)
  auto addPt = [&](int id, double worldX, double worldY, double z, const char* desc, const char* layer) {
    SurveyPoint sp;
    sp.id = id;
    sp.easting = worldX - st.drawing.worldDocumentOriginX;
    sp.northing = worldY - st.drawing.worldDocumentOriginY;
    sp.elevation = z;
    sp.rawDescription = desc;
    sp.description = desc;
    sp.layer = layer;
    st.drawing.surveyPoints.push_back(sp);
  };
  addPt(1, 1100.5, 2200.25, 15.75, "IP FOUND", "V-NODE");
  addPt(2, 1150.0, 2210.0, 16.5, "EP", "V-NODE");
  addPt(10, 1125.0, 2250.0, 18.25, "", "V-NODE");

  // 2. TIN surfaces: one convex (5 verts, 4 tris) + one concave L-shape (6 verts, 4 tris)
  auto addSurface = [&](const char* name, std::vector<double> worldXyz, std::vector<uint32_t> tris, const char* layer) {
    auto tin = std::make_shared<CadTin>();
    tin->vertsXyz.reserve(worldXyz.size());
    for (std::size_t i = 0; i + 2 < worldXyz.size(); i += 3) {
      tin->vertsXyz.push_back(worldXyz[i] - st.drawing.worldDocumentOriginX);
      tin->vertsXyz.push_back(worldXyz[i + 1] - st.drawing.worldDocumentOriginY);
      tin->vertsXyz.push_back(worldXyz[i + 2]);
    }
    tin->indices = std::move(tris);
    CadSurface surf;
    surf.name = name;
    surf.tin = std::move(tin);
    st.drawing.cadSurfaces.push_back(std::move(surf));
    EntityAttributes attr;
    attr.layer = layer;
    st.drawing.cadSurfaceAttrs.push_back(attr);
  };
  addSurface("EG_Ground",
             {1000.0, 2000.0, 10.0,
              1100.0, 2000.0, 12.0,
              1100.0, 2100.0, 14.0,
              1000.0, 2100.0, 11.0,
              1050.0, 2050.0, 15.5},
             {0, 1, 4,  1, 2, 4,  2, 3, 4,  3, 0, 4},
             "C-TOPO");
  addSurface("FG_LShape",
             {1200.0, 2000.0, 20.0,
              1300.0, 2000.0, 20.5,
              1300.0, 2050.0, 21.0,
              1250.0, 2050.0, 21.2,
              1250.0, 2100.0, 21.5,
              1200.0, 2100.0, 20.8},
             {0, 1, 3,  1, 2, 3,  0, 3, 5,  3, 4, 5},
             "C-TOPO");
  addSurface("FG_RingHole",
             {1400.0, 2000.0, 30.0,
              1500.0, 2000.0, 30.0,
              1500.0, 2100.0, 30.0,
              1400.0, 2100.0, 30.0,
              1430.0, 2030.0, 32.0,
              1470.0, 2030.0, 32.0,
              1470.0, 2070.0, 32.0,
              1430.0, 2070.0, 32.0},
             {0, 1, 5,  0, 5, 4,
              1, 2, 6,  1, 6, 5,
              2, 3, 7,  2, 7, 6,
              3, 0, 4,  3, 4, 7},
             "C-TOPO");

  // 3. Alignments: Line + Arc + Line, plus Line + SpiralIn + Arc + SpiralOut + Line (FreeScs)
  {
    alignment::Alignment al;
    al.name = "CL_Main";
    al.layer = "C-ROAD-CNTR";
    al.startingStation = 100.0;
    const double eastAz = 3.14159265358979323846 * 0.5;
    REQUIRE(al.AppendTangent({0.0, 0.0}, eastAz, 100.0));
    REQUIRE(al.AppendCurveByDelta(50.0, 3.14159265358979323846 * 0.5, /*right=*/false));
    REQUIRE(al.AppendTangent(100.0));
    st.drawing.alignments.push_back(std::move(al));
  }
  {
    alignment::Alignment al;
    al.name = "CL_Spiral";
    al.layer = "C-ROAD-CNTR";
    al.startingStation = 500.0;
    const double eastAz = 3.14159265358979323846 * 0.5;
    REQUIRE(al.AppendTangent({0.0, 300.0}, eastAz, 120.0));
    REQUIRE(al.AppendSpiral(40.0, 0.0, 100.0, /*right=*/false));
    REQUIRE(al.AppendCurveByDelta(100.0, 0.6, /*right=*/false));
    REQUIRE(al.AppendSpiral(40.0, 100.0, 0.0, /*right=*/false));
    REQUIRE(al.AppendTangent(120.0));
    st.drawing.alignments.push_back(std::move(al));
  }

  // 4. Feature lines: open (with elevation point + bulge) and closed (with bulge)
  {
    st.drawing.featureLineOffsets = {0, 4, 8};
    st.drawing.featureLineVerts = {
        // FL_Open (local coords relative to worldDocumentOrigin)
        0.0,   -100.0, 10.0,
        50.0,  -100.0, 11.25,
        100.0, -100.0, 12.5,
        140.0, -60.0,  14.0,
        // FL_Closed
        200.0, -100.0, 20.0,
        260.0, -100.0, 20.0,
        260.0, -40.0,  21.0,
        200.0, -40.0,  21.0,
    };
    st.drawing.featureLineElevPt = {0, 1, 0, 0, 0, 0, 0, 0};
    st.drawing.featureLineClosed = {0, 1};
    CadFeatureLineInfo openInfo;
    openInfo.name = "FL_Open";
    openInfo.description = "Swale";
    openInfo.segmentBulges = {0.0, 0.0, 0.25, 0.0};
    CadFeatureLineInfo closedInfo;
    closedInfo.name = "FL_Closed";
    closedInfo.description = "Pad";
    closedInfo.segmentBulges = {0.0, 0.2, 0.0, 0.0};
    st.drawing.featureLineInfo = {openInfo, closedInfo};
    EntityAttributes flAttr;
    flAttr.layer = "C-GRAD-FRLN";
    st.drawing.featureLineAttrs = {flAttr, flAttr};
  }
  return st;
}

}  // namespace

TEST_CASE("DWG export replaces transparency on a reused layer", "[dwg][libredwg][dwg-review]") {
  const float finalTransparency = GENERATE(0.f, 0.75f);
  AppCommandState src = MakeAllFourCivil3dObjectsState();
  auto& layers = src.drawing.drawingLayerTable;
  layers.front().transparency = 0.25f;
  CadLayerRow updated = layers.front();
  updated.transparency = finalTransparency;
  layers.push_back(updated);

  ScratchDir dir("reused-layer-transparency");
  const auto path = (dir.path / "reused-layer.dwg").string();
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(src, path.c_str(), log, /*asDxf=*/false));
  AppCommandState reloaded;
  REQUIRE(ImportLibreCadFile(reloaded, path.c_str(), log, /*asDxf=*/false));
  const auto& reloadedLayers = reloaded.drawing.drawingLayerTable;
  const auto layer = std::find_if(reloadedLayers.begin(), reloadedLayers.end(),
                                  [&](const CadLayerRow& row) { return row.name == updated.name; });
  REQUIRE(layer != reloadedLayers.end());
  CHECK(layer->transparency == Catch::Approx(finalTransparency));
}

TEST_CASE("Native COGO export rejects a mixed batch before adding points",
          "[dwg][libredwg][civil3d][dwg-review]") {
  auto freeDrawing = [](Dwg_Data* dwg) {
    dwg_free(dwg);
    std::free(dwg);
  };
  std::unique_ptr<Dwg_Data, decltype(freeDrawing)> dwg(libredwgcivil::LoadNativeCivil3dSeedDwg(), freeDrawing);
  REQUIRE(dwg != nullptr);
  auto* model = dwg_model_space_object(dwg.get());
  REQUIRE(model != nullptr);
  const auto count = dwg->num_objects;
  std::vector<libredwgcivil::NativeCogoPointInput> points(2);
  points[0].number = 1;
  points[1].number = 2;
  const double nan = std::numeric_limits<double>::quiet_NaN();
  SECTION("invalid easting") { points[1].worldX = nan; }
  SECTION("invalid northing") { points[1].worldY = nan; }
  SECTION("invalid elevation") { points[1].worldZ = nan; }

  std::vector<std::string> log;
  std::vector<std::pair<std::size_t, uint64_t>> handles;
  CHECK(libredwgcivil::WriteNativeCivil3dCogoPoints(
            dwg.get(), model->tio.object->tio.BLOCK_HEADER, points, log, &handles) == 0);
  CHECK(handles.empty());
  CHECK(dwg->num_objects == count);
}

TEST_CASE("GoSurvey R2018 DWG exports native Civil 3D COGO points, TIN surfaces, alignments, and feature lines",
          "[dwg][libredwg][civil3d][civil-export]") {
  ScratchDir dir("civil3d-native-export-all4");
  const auto path = (dir.path / "all4-native.dwg").string();
  const AppCommandState src = MakeAllFourCivil3dObjectsState();
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(src, path.c_str(), log, /*asDxf=*/false));

  // 1. Inspect raw DWG classes/entities to confirm native AECC_* objects (not legacy fallback blocks/polylines).
  Dwg_Data dwg{};
  const int readErr = dwg_read_file(path.c_str(), &dwg);
  REQUIRE(readErr < DWG_ERR_CRITICAL);
  CHECK((readErr & ~DWG_ERR_UNHANDLEDCLASS) == 0);
  int cogoCount = 0, tinCount = 0, alignCount = 0, flCount = 0, pfaceCount = 0, poly3dCount = 0;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object& o = dwg.object[i];
    if (o.fixedtype == DWG_TYPE_POLYLINE_PFACE) ++pfaceCount;
    if (o.fixedtype == DWG_TYPE_POLYLINE_3D) ++poly3dCount;
    if (o.type >= 500 && o.type - 500 < dwg.num_classes && dwg.dwg_class[o.type - 500].dxfname != nullptr) {
      const std::string_view cls(dwg.dwg_class[o.type - 500].dxfname);
      if (cls == "AECC_COGO_POINT") ++cogoCount;
      else if (cls == "AECC_TIN_SURFACE") ++tinCount;
      else if (cls == "AECC_ALIGNMENT") ++alignCount;
      else if (cls == "AECC_FEATURE_LINE") ++flCount;
    }
  }
  CHECK(cogoCount == 3);
  CHECK(tinCount == 3);
  CHECK(alignCount == 2);
  CHECK(flCount == 2);
  CHECK(pfaceCount == 0);
  CHECK(poly3dCount == 0);
  dwg_free(&dwg);

  // 2. Round-trip back through GoSurvey's pure DWG reader (no GoSurvey trailer).
  AppCommandState reloaded;
  std::vector<std::string> importLog;
  REQUIRE(ImportLibreCadFile(reloaded, path.c_str(), importLog, /*asDxf=*/false));

  // COGO points
  REQUIRE(reloaded.drawing.surveyPoints.size() == 3);
  auto findPoint = [&](int id) -> const SurveyPoint* {
    for (const auto& sp : reloaded.drawing.surveyPoints)
      if (sp.id == id) return &sp;
    return nullptr;
  };
  const SurveyPoint* p1 = findPoint(1);
  const SurveyPoint* p2 = findPoint(2);
  const SurveyPoint* p10 = findPoint(10);
  REQUIRE(p1 != nullptr);
  REQUIRE(p2 != nullptr);
  REQUIRE(p10 != nullptr);
  CHECK(p1->easting + reloaded.drawing.worldDocumentOriginX == Catch::Approx(1100.5).margin(1e-6));
  CHECK(p1->northing + reloaded.drawing.worldDocumentOriginY == Catch::Approx(2200.25).margin(1e-6));
  CHECK(p1->elevation == Catch::Approx(15.75).margin(1e-6));
  CHECK(p1->rawDescription == "IP FOUND");
  CHECK(p2->rawDescription == "EP");
  CHECK(p10->rawDescription.empty());

  // TIN surfaces (convex, concave L-shape, and ring with interior hole)
  REQUIRE(reloaded.drawing.cadSurfaces.size() == 3);
  auto findSurf = [&](const char* name) -> const CadSurface* {
    for (const auto& s : reloaded.drawing.cadSurfaces)
      if (s.name == name) return &s;
    return nullptr;
  };
  const CadSurface* eg = findSurf("EG_Ground");
  const CadSurface* fg = findSurf("FG_LShape");
  const CadSurface* hole = findSurf("FG_RingHole");
  REQUIRE(eg != nullptr);
  REQUIRE(fg != nullptr);
  REQUIRE(hole != nullptr);
  REQUIRE(eg->tin != nullptr);
  REQUIRE(fg->tin != nullptr);
  REQUIRE(hole->tin != nullptr);
  CHECK(eg->tin->vertexCount() == 5);
  CHECK(eg->triangleCount() == 4);
  CHECK(fg->tin->vertexCount() == 6);
  CHECK(fg->triangleCount() == 4);
  CHECK(hole->tin->vertexCount() == 8);
  CHECK(hole->triangleCount() == 8);

  // Alignments (Line+Arc+Line and FreeScs Line+Spiral+Arc+Spiral+Line)
  REQUIRE(reloaded.drawing.alignments.size() == 2);
  auto findAlign = [&](const char* name) -> const alignment::Alignment* {
    for (const auto& a : reloaded.drawing.alignments)
      if (a.name == name) return &a;
    return nullptr;
  };
  const alignment::Alignment* clMain = findAlign("CL_Main");
  const alignment::Alignment* clSpiral = findAlign("CL_Spiral");
  REQUIRE(clMain != nullptr);
  REQUIRE(clSpiral != nullptr);
  CHECK(clMain->startingStation == Catch::Approx(100.0).margin(1e-6));
  CHECK(clMain->Entities().size() == 3);
  CHECK(clMain->Length() == Catch::Approx(src.drawing.alignments[0].Length()).margin(1e-3));
  CHECK(clSpiral->startingStation == Catch::Approx(500.0).margin(1e-6));
  CHECK(clSpiral->Entities().size() == 5);
  CHECK(clSpiral->Length() == Catch::Approx(src.drawing.alignments[1].Length()).margin(1e-2));

  // Feature lines (open with elevation point + bulge, closed with bulge)
  REQUIRE(reloaded.drawing.featureLineInfo.size() == 2);
  auto findFl = [&](const char* name) -> int {
    for (std::size_t i = 0; i < reloaded.drawing.featureLineInfo.size(); ++i)
      if (reloaded.drawing.featureLineInfo[i].name == name) return static_cast<int>(i);
    return -1;
  };
  const int openIdx = findFl("FL_Open");
  const int closedIdx = findFl("FL_Closed");
  REQUIRE(openIdx >= 0);
  REQUIRE(closedIdx >= 0);
  CHECK(reloaded.drawing.featureLineInfo[openIdx].description == "Swale");
  CHECK(reloaded.drawing.featureLineClosed[openIdx] == 0);
  CHECK(reloaded.drawing.featureLineOffsets[openIdx + 1] - reloaded.drawing.featureLineOffsets[openIdx] == 4);
  CHECK(reloaded.drawing.featureLineElevPt[reloaded.drawing.featureLineOffsets[openIdx] + 1] == 1);
  CHECK(reloaded.drawing.featureLineInfo[openIdx].bulgeAt(2) == Catch::Approx(0.25).margin(1e-6));
  CHECK(reloaded.drawing.featureLineInfo[closedIdx].description == "Pad");
  CHECK(reloaded.drawing.featureLineClosed[closedIdx] == 1);
  CHECK(reloaded.drawing.featureLineInfo[closedIdx].bulgeAt(1) == Catch::Approx(0.2).margin(1e-6));

  // 3. DXF export still works cleanly using portable fallback entities (no Civil seed needed).
  const auto dxfPath = (dir.path / "all4-fallback.dxf").string();
  std::vector<std::string> dxfLog;
  REQUIRE(ExportLibreCadFile(src, dxfPath.c_str(), dxfLog, /*asDxf=*/true));
  CHECK(std::filesystem::file_size(dxfPath) > 0);
}

TEST_CASE("Write GoSurvey R2018 native Civil 3D export oracle for accoreconsole", "[.][civil3d-export-oracle]") {
  const char* root = std::getenv("GOSURVEY_ORACLE_DIR");
  const std::filesystem::path out =
      root ? std::filesystem::path(root)
           : std::filesystem::path(GOSURVEY_SAMPLES_DIR).parent_path() / "build" / "artifacts" / "native-civil-oracle";
  std::filesystem::create_directories(out);
  const AppCommandState src = MakeAllFourCivil3dObjectsState();
  std::vector<std::string> log;
  const auto dwgPath = (out / "gosurvey-exported-all4.dwg").string();
  REQUIRE(ExportLibreCadFile(src, dwgPath.c_str(), log, /*asDxf=*/false));
}

TEST_CASE("Native Civil 3D export handles edge cases: long point descriptions, INT_MAX numbers, collinear/large-offset TINs, mismatched spirals, entity attributes, and scale overrides",
          "[dwg][libredwg][civil3d][civil-export]") {
  // 1. Extended string stream (> 32,767 bits) in AECC_POINT_NODE + INT_MAX point number wraparound
  {
    ScratchDir dir("civil3d-cogo-edge-cases");
    const auto path = (dir.path / "cogo-edge.dwg").string();
    AppCommandState st;
    st.dwgExportVersion = DwgSaveVersion::R2018;
    constexpr int kMaxInt = (std::numeric_limits<int>::max)();
    auto addPoint = [&](int id, double x, const std::string& desc, const std::string& color = {}) {
      SurveyPoint sp;
      sp.id = id;
      sp.easting = x;
      sp.northing = 50.0;
      sp.elevation = 10.0;
      sp.rawDescription = desc;
      sp.description = desc;
      sp.color = color;
      st.drawing.surveyPoints.push_back(std::move(sp));
    };
    addPoint(kMaxInt, 0.0, "MAX_NUMBER_POINT_WITH_LONG_DESCRIPTION_PADDING_000", "Yellow");
    addPoint(0, 10.0, "ZERO_NUMBER_REASSIGNED_LONG_DESCRIPTION_PADDING_001");
    addPoint(kMaxInt, 20.0, "DUP_MAX_REASSIGNED_LONG_DESCRIPTION_PADDING_002");
    // 100 more points with 40-char descriptions -> > 65,535 bits in AECC_POINT_NODE string stream.
    for (int i = 3; i < 103; ++i) {
      addPoint(1000 + i, 100.0 + i, "LONG_COGO_RAW_DESC_PADDING_VALUE_" + std::to_string(10000 + i));
    }
    // Also test annotation scale ratio override against a seed scale name ("1:10").
    st.drawing.annotationScales = {{"1:1", 1.f, 1.f}, {"1:10", 1.f, 99.f}};
    st.currentAnnotationScaleIndex = 1;

    std::vector<std::string> log;
    REQUIRE(ExportLibreCadFile(st, path.c_str(), log, /*asDxf=*/false));

    Dwg_Data dwg{};
    const int err = dwg_read_file(path.c_str(), &dwg);
    REQUIRE(err < DWG_ERR_CRITICAL);
    CHECK((err & ~DWG_ERR_UNHANDLEDCLASS) == 0);
    bool foundYellowCogo = false;
    bool foundOverriddenScale = false;
    for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
      const Dwg_Object& o = dwg.object[i];
      if (o.type >= 500 && o.type - 500 < dwg.num_classes && dwg.dwg_class[o.type - 500].dxfname != nullptr &&
          std::string_view(dwg.dwg_class[o.type - 500].dxfname) == "AECC_COGO_POINT" &&
          o.tio.entity != nullptr && o.tio.entity->color.index == 2) {
        foundYellowCogo = true;
      }
      if (o.fixedtype == DWG_TYPE_SCALE && o.tio.object != nullptr && o.tio.object->tio.SCALE != nullptr) {
        const auto* sc = o.tio.object->tio.SCALE;
        if (libredwgcad_detail::DecodeDwgString(sc->name, true) == "1:10") {
          CHECK(sc->drawing_units == Catch::Approx(99.0));
          foundOverriddenScale = true;
        }
      }
    }
    CHECK(foundYellowCogo);
    CHECK(foundOverriddenScale);
    dwg_free(&dwg);

    AppCommandState reloaded;
    std::vector<std::string> importLog;
    REQUIRE(ImportLibreCadFile(reloaded, path.c_str(), importLog, /*asDxf=*/false));
    REQUIRE(reloaded.drawing.surveyPoints.size() == 103);
    bool sawMax = false, sawOne = false, sawTwo = false, sawLast = false;
    for (const auto& sp : reloaded.drawing.surveyPoints) {
      if (sp.id == kMaxInt) {
        sawMax = true;
        CHECK(sp.rawDescription == "MAX_NUMBER_POINT_WITH_LONG_DESCRIPTION_PADDING_000");
      } else if (sp.id == 1) {
        sawOne = true;
        CHECK(sp.rawDescription == "ZERO_NUMBER_REASSIGNED_LONG_DESCRIPTION_PADDING_001");
      } else if (sp.id == 2) {
        sawTwo = true;
        CHECK(sp.rawDescription == "DUP_MAX_REASSIGNED_LONG_DESCRIPTION_PADDING_002");
      } else if (sp.id == 1102) {
        sawLast = true;
        CHECK(sp.rawDescription == "LONG_COGO_RAW_DESC_PADDING_VALUE_10102");
      }
    }
    CHECK(sawMax);
    CHECK(sawOne);
    CHECK(sawTwo);
    CHECK(sawLast);
  }

  // 2. TIN collinear boundary vertex + large-offset (1e9) triangle + explicit entity color/transparency
  {
    ScratchDir dir("civil3d-tin-fl-attrs");
    const auto path = (dir.path / "tin-fl.dwg").string();
    AppCommandState st;
    st.dwgExportVersion = DwgSaveVersion::R2018;
    // Square with a collinear midpoint (50, 0) on the bottom edge (5 verts, 3 tris)
    {
      auto tin = std::make_shared<CadTin>();
      tin->vertsXyz = {0.0, 0.0, 10.0,  50.0, 0.0, 10.0,  100.0, 0.0, 10.0,  100.0, 100.0, 12.0,  0.0, 100.0, 12.0};
      tin->indices = {0, 1, 4,  1, 3, 4,  1, 2, 3};
      CadSurface surf;
      surf.name = "CollinearEdge";
      surf.tin = std::move(tin);
      st.drawing.cadSurfaces.push_back(std::move(surf));
      EntityAttributes attr;
      attr.color = "Green";
      st.drawing.cadSurfaceAttrs.push_back(attr);
    }
    // Small 1x1 triangle at (1e9, 1e9) to guard against shoelace area cancellation
    {
      auto tin = std::make_shared<CadTin>();
      constexpr double kBig = 1.0e9;
      tin->vertsXyz = {kBig, kBig, 5.0,  kBig + 1.0, kBig, 5.0,  kBig, kBig + 1.0, 6.0};
      tin->indices = {0, 1, 2};
      CadSurface surf;
      surf.name = "LargeCoordTri";
      surf.tin = std::move(tin);
      st.drawing.cadSurfaces.push_back(std::move(surf));
      st.drawing.cadSurfaceAttrs.push_back(EntityAttributes{});
    }
    // Red feature line with transparency, linetype, and lineweight on a blue layer
    CadLayerRow blueLayer;
    blueLayer.name = "BLUE_FL";
    blueLayer.color = "Blue";
    st.drawing.drawingLayerTable.push_back(blueLayer);
    st.drawing.featureLineOffsets = {0, 2};
    st.drawing.featureLineVerts = {0.0, 0.0, 1.0,  25.0, 0.0, 2.0};
    st.drawing.featureLineClosed = {0};
    CadFeatureLineInfo flInfo;
    flInfo.name = "RedLine";
    st.drawing.featureLineInfo = {flInfo};
    EntityAttributes flAttr;
    flAttr.layer = "BLUE_FL";
    flAttr.color = "Red";
    flAttr.linetype = "DASHED";
    flAttr.lineweightMm = 0.35f;
    flAttr.transparency = 0.5f;
    st.drawing.featureLineAttrs = {flAttr};

    std::vector<std::string> log;
    REQUIRE(ExportLibreCadFile(st, path.c_str(), log, /*asDxf=*/false));

    Dwg_Data dwg{};
    const int err = dwg_read_file(path.c_str(), &dwg);
    REQUIRE(err < DWG_ERR_CRITICAL);
    CHECK((err & ~DWG_ERR_UNHANDLEDCLASS) == 0);
    int tinCount = 0, pfaceCount = 0, greenTin = 0, redFl = 0;
    for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
      const Dwg_Object& o = dwg.object[i];
      if (o.fixedtype == DWG_TYPE_POLYLINE_PFACE) ++pfaceCount;
      if (o.type >= 500 && o.type - 500 < dwg.num_classes && dwg.dwg_class[o.type - 500].dxfname != nullptr) {
        const std::string_view cls(dwg.dwg_class[o.type - 500].dxfname);
        if (cls == "AECC_TIN_SURFACE") {
          ++tinCount;
          if (o.tio.entity != nullptr && o.tio.entity->color.index == 3) ++greenTin;
        } else if (cls == "AECC_FEATURE_LINE" && o.tio.entity != nullptr) {
          if (o.tio.entity->color.index == 1 && o.tio.entity->color.alpha_type == 2 &&
              o.tio.entity->ltype_flags == 3 && o.tio.entity->ltype != nullptr &&
              o.tio.entity->ltype->absolute_ref != 0 && o.tio.entity->linewt > 0)
            ++redFl;
        }
      }
    }
    CHECK(tinCount == 2);
    CHECK(pfaceCount == 0);
    CHECK(greenTin == 1);
    CHECK(redFl == 1);
    dwg_free(&dwg);
  }

  // 3. Mismatched spiral end radius refuses lossy FreeScs and falls back cleanly; oversized >65535-char name safely falls back
  {
    ScratchDir dir("civil3d-guard-fallbacks");
    const auto path = (dir.path / "guards.dwg").string();
    AppCommandState st;
    st.dwgExportVersion = DwgSaveVersion::R2018;
    alignment::Alignment badSpiral;
    badSpiral.name = "MismatchedSpiral";
    constexpr double kEast = 3.14159265358979323846 * 0.5;
    REQUIRE(badSpiral.AppendTangent({0.0, 0.0}, kEast, 100.0));
    REQUIRE(badSpiral.AppendSpiral(40.0, 0.0, 150.0, /*right=*/false));
    REQUIRE(badSpiral.AppendCurveByDelta(100.0, 0.5, /*right=*/false));  // R=100 != spiral end R=150
    REQUIRE(badSpiral.AppendSpiral(40.0, 150.0, 0.0, /*right=*/false));
    REQUIRE(badSpiral.AppendTangent(100.0));
    st.drawing.alignments.push_back(std::move(badSpiral));

    // Oversized > 65,535-char feature line name must not truncate TU length or corrupt DWG
    st.drawing.featureLineOffsets = {0, 2};
    st.drawing.featureLineVerts = {0.0, 0.0, 1.0,  10.0, 0.0, 2.0};
    st.drawing.featureLineClosed = {0};
    CadFeatureLineInfo hugeInfo;
    hugeInfo.name.assign(65536, 'A');
    st.drawing.featureLineInfo = {std::move(hugeInfo)};
    st.drawing.featureLineAttrs = {EntityAttributes{}};

    std::vector<std::string> log;
    REQUIRE(ExportLibreCadFile(st, path.c_str(), log, /*asDxf=*/false));

    Dwg_Data dwg{};
    const int err = dwg_read_file(path.c_str(), &dwg);
    REQUIRE(err < DWG_ERR_CRITICAL);
    int alignCount = 0, flCount = 0, poly3dCount = 0;
    for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
      const Dwg_Object& o = dwg.object[i];
      if (o.fixedtype == DWG_TYPE_POLYLINE_3D) ++poly3dCount;
      if (o.type >= 500 && o.type - 500 < dwg.num_classes && dwg.dwg_class[o.type - 500].dxfname != nullptr) {
        const std::string_view cls(dwg.dwg_class[o.type - 500].dxfname);
        if (cls == "AECC_ALIGNMENT") ++alignCount;
        else if (cls == "AECC_FEATURE_LINE") ++flCount;
      }
    }
    CHECK(alignCount == 0);  // Fell back cleanly instead of writing lossy FreeScs
    CHECK(flCount == 0);     // Fell back cleanly instead of truncating 65,536-char TU length
    CHECK(poly3dCount == 1);
    dwg_free(&dwg);
  }
}
