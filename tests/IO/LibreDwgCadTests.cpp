#include "LibreDwgCadTestFixtures.hpp"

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
            object->tio.entity->tio.VIEWPORT != nullptr && object->tio.entity->tio.VIEWPORT->id > 1) {  // 1 is the sheet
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
  st.dwgExportVersion = DwgSaveVersion::R2010;  // POLYLINE_PFACE fallback path (R2018 writes native AECC_TIN_SURFACE)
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
  st.dwgExportVersion = DwgSaveVersion::R2010;  // POLYLINE_PFACE / 3DFACE stress path (R2018 writes native AECC_TIN_SURFACE)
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

TEST_CASE("Transparencies set in AutoCAD open, save and reopen unchanged (issue #1957)", "[dwg][dxf][libredwg][issue1957]") {
  // Made in AutoCAD 2026: lines at y = 0 to 3 on PLAIN with 0, 25, 50 and 90 %, and a ByLayer one at y = 4 on T30 (30 %).
  const auto check = [](const AppCommandState& st) {
    REQUIRE(st.drawing.userLineAttrs.size() == 5);
    for (size_t i = 0; i < 5; ++i) {
      const int y = static_cast<int>(std::lround(st.drawing.userLinesFlat[i * 6 + 1] + st.drawing.worldDocumentOriginY));
      INFO("line at y = " << y);
      REQUIRE((y >= 0 && y <= 4));
      constexpr float kExpected[] = {0.f, .25f, .5f, .9f, -1.f};
      CHECK(st.drawing.userLineAttrs[i].transparency == Catch::Approx(kExpected[y]));
    }
    const CadLayerRow* plain = FindDrawingLayerRowCi(st, "PLAIN");
    const CadLayerRow* t30 = FindDrawingLayerRowCi(st, "T30");
    REQUIRE((plain != nullptr && t30 != nullptr));
    CHECK(plain->transparency == 0.f);
    CHECK(t30->transparency == Catch::Approx(.3f));
  };
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, SamplePath("autocad-r2018-transparency.dwg").c_str(), log));
  check(st);

  ScratchDir dir("dwg-acad-transparency");
  for (const DwgSaveVersion version : {DwgSaveVersion::R2004, DwgSaveVersion::R2010, DwgSaveVersion::R2018}) {
    st.dwgExportVersion = version;
    INFO("version: " << DwgSaveVersionDisplayName(version));
    const auto path = (dir.path / (std::string(DwgSaveVersionAcTag(version)) + ".dwg")).string();
    REQUIRE(ExportLibreCadFile(st, path.c_str(), log, /*asDxf=*/false));
    AppCommandState back;
    REQUIRE(ImportLibreCadFile(back, path.c_str(), log, /*asDxf=*/false));
    check(back);
  }
  const auto dxf = (dir.path / "libredwg.dxf").string();
  REQUIRE(ExportLibreCadFile(st, dxf.c_str(), log, /*asDxf=*/true));
  AppCommandState back;
  REQUIRE(ImportDxfFile(back, dxf.c_str(), log));
  check(back);
}

TEST_CASE("A DWG written by GoSurvey 0.9.0 or older keeps its transparency (issue #1957)", "[dwg][libredwg][issue1957]") {
  ScratchDir dir("dwg-legacy-transparency");
  const auto path = (dir.path / "legacy.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  const dwg_point_3d a{0, 0, 0}, b{10, 0, 0};
  Dwg_Entity_LINE* line = dwg_add_LINE(dwg_model_space_object(dwg)->tio.object->tio.BLOCK_HEADER, &a, &b);
  REQUIRE(line != nullptr);
  line->parent->color.index = 256;
  line->parent->color.flag = 0x20;
  line->parent->color.alpha_type = 3;  // what those versions wrote: transparency, not opacity
  line->parent->color.alpha = 64;
  LibreDwgLinkBlockEntities(dwg);
  REQUIRE(dwg_write_file(path.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, path.c_str(), log));
  REQUIRE(st.drawing.userLineAttrs.size() == 1);
  CHECK(st.drawing.userLineAttrs[0].transparency == Catch::Approx(.25f));
}

TEST_CASE("R2018 DWG keeps an object ByLayer on a transparent layer (issue #620)",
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
  CHECK(in.drawing.userLineAttrs[0].transparency == -1.f);
  const CadLayerRow* layer = FindDrawingLayerRowCi(in, "C-TOPO");
  REQUIRE(layer != nullptr);
  CHECK(layer->transparency == Catch::Approx(0.3f));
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
  st.drawing.annotationScales = {{"1:10", 1.f, 10.f}, {"1:50", 1.f, 50.f}};
  st.currentAnnotationScaleIndex = 0;
  CadMultileader ml{};
  ml.annotative = true;
  ml.arrowSizeWorld = 0.25f;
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
  CHECK(in.drawing.cadMultileaders[0].label.ovHeight);
  CHECK(in.drawing.cadMultileaders[0].label.ovFont);
  const auto& reopened = in.drawing.cadMultileaders.front();
  // A DWG without a Civil drawing scale can use CANNOSCALE as its base on import.
  const float baseRatio = in.drawing.modelUnitsPerPlottedInch / st.drawing.modelUnitsPerPlottedInch;
  CHECK(reopened.labelHeightWorld == Catch::Approx(ml.labelHeightWorld * baseRatio));
  CHECK(reopened.arrowSizeWorld == Catch::Approx(ml.arrowSizeWorld * baseRatio));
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
  // tests/fixtures/autocad-r2018-annotative-mtext.dwg, made by AutoCAD 2025: CANNOSCALE 1:20, paper height 0.1,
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
  // tests/fixtures/autocad-r2018-annotative-mtext-at-1-50.dwg: the same AutoCAD MTEXT, made at 1:20 (its default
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
