#include "LibreDwgCadTestFixtures.hpp"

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
          object.tio.entity->tio.VIEWPORT && object.tio.entity->tio.VIEWPORT->id > 1) {  // 1 is the sheet itself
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

// REQ-170, issue #613: a trimmed ELLIPSE is not skipped, and stays what it is: chords in place of it
// read short (issue #1908). A SPLINE holding only its fit points, as here, is still counted as skipped.
TEST_CASE("DWG import keeps a trimmed ELLIPSE (REQ-170, issue #613)",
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
  REQUIRE(st.drawing.userEllipses.size() == 1);
  const CadEllipse& e = st.drawing.userEllipses[0];
  CHECK(e.majVx == Catch::Approx(5.0).margin(1e-12));
  CHECK(e.ratio == Catch::Approx(0.5).margin(1e-12));
  CHECK(e.startRad == Catch::Approx(0.0).margin(1e-12));
  CHECK(e.sweepRad == Catch::Approx(1.5707963267948966).margin(1e-12));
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
  double mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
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

// Issue #1788 — a DWG save of an AutoCAD drawing must not replace its data with LibreDWG defaults.
namespace {

std::string DwgName(const Dwg_Data& dwg, const void* raw) {
  return libredwgcad_detail::DecodeDwgString(raw, dwg.header.version >= R_2007);
}

/// Keys of a named-object dictionary entry, each with the handle it points at.
std::map<std::string, BITCODE_RLL> DictionaryItems(Dwg_Data* dwg, const char* name) {
  std::map<std::string, BITCODE_RLL> items;
  const BITCODE_H ref = dwg_find_dictionary(dwg, name);
  const Dwg_Object* obj = ref != nullptr ? dwg_resolve_handle_silent(dwg, ref->absolute_ref) : nullptr;
  if (obj == nullptr || obj->fixedtype != DWG_TYPE_DICTIONARY)
    return items;
  const Dwg_Object_DICTIONARY* dict = obj->tio.object->tio.DICTIONARY;
  for (BITCODE_BL i = 0; i < dict->numitems; ++i)
    if (dict->texts[i] != nullptr && dict->itemhandles[i] != nullptr)
      items[DwgName(*dwg, dict->texts[i])] = dict->itemhandles[i]->absolute_ref;
  return items;
}

std::string LayerNameOf(Dwg_Data* dwg, BITCODE_H ref) {
  const Dwg_Object* layer = ref != nullptr ? dwg_resolve_handle_silent(dwg, ref->absolute_ref) : nullptr;
  return layer != nullptr && layer->fixedtype == DWG_TYPE_LAYER ? DwgName(*dwg, layer->tio.object->tio.LAYER->name)
                                                                 : std::string{};
}

}  // namespace

TEST_CASE("DWG save keeps an opened drawing's units, limits and current layer (issue #1788)",
          "[dwg][libredwg][issue1788]") {
  ScratchDir dir("dwg-1788-header");
  const auto source = (dir.path / "civil.dwg").string();
  {
    Dwg_Data* dwg = dwg_new_Document(R_2000, /*imperial=*/1, 0);
    REQUIRE(dwg != nullptr);
    dwg->header_vars.INSUNITS = kInsUnitsUsSurveyFeet;
    dwg->header_vars.MEASUREMENT = 0;
    dwg->header_vars.LUNITS = 4;
    dwg->header_vars.LUPREC = 7;
    dwg->header_vars.LIMMIN = {10.0, 20.0};
    dwg->header_vars.LIMMAX = {4000.0, 4000.0};
    REQUIRE(dwg_add_LAYER(dwg, "0 Center Lines") != nullptr);
    const BITCODE_H layer = dwg_find_tablehandle(dwg, "0 Center Lines", "LAYER");
    REQUIRE(layer != nullptr);
    dwg->header_vars.CLAYER = dwg_add_handleref(dwg, 5, layer->absolute_ref, nullptr);
    REQUIRE(dwg_write_file(source.c_str(), dwg) == 0);
    dwg_free(dwg);
    std::free(dwg);
  }
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, source.c_str(), log));
  CHECK(st.drawing.drawingInsUnits == 2);  // US survey feet open as Feet
  CHECK(st.drawing.currentLayer == "0 Center Lines");

  const auto saved = (dir.path / "saved.dwg").string();
  REQUIRE(ExportDwgFile(st, saved.c_str(), log));
  Dwg_Data out{};
  REQUIRE(dwg_read_file(saved.c_str(), &out) < DWG_ERR_CRITICAL);
  CHECK(out.header_vars.INSUNITS == kInsUnitsUsSurveyFeet);
  CHECK(out.header_vars.MEASUREMENT == 0);
  CHECK(out.header_vars.LUNITS == 4);
  CHECK(out.header_vars.LUPREC == 7);
  CHECK(out.header_vars.LIMMIN.x == Catch::Approx(10.0));
  CHECK(out.header_vars.LIMMIN.y == Catch::Approx(20.0));
  CHECK(out.header_vars.LIMMAX.x == Catch::Approx(4000.0));
  CHECK(out.header_vars.LIMMAX.y == Catch::Approx(4000.0));
  CHECK(LayerNameOf(&out, out.header_vars.CLAYER) == "0 Center Lines");
  dwg_free(&out);

  // Reopening uses the GoSurvey payload. Source header values still apply on the next save.
  AppCommandState reopened;
  REQUIRE(ImportDwgFile(reopened, saved.c_str(), log));
  const auto roundtrip = (dir.path / "roundtrip.dwg").string();
  REQUIRE(ExportDwgFile(reopened, roundtrip.c_str(), log));
  Dwg_Data again{};
  REQUIRE(dwg_read_file(roundtrip.c_str(), &again) < DWG_ERR_CRITICAL);
  CHECK(again.header_vars.INSUNITS == kInsUnitsUsSurveyFeet);
  CHECK(again.header_vars.MEASUREMENT == 0);
  CHECK(again.header_vars.LUNITS == 4);
  CHECK(again.header_vars.LUPREC == 7);
  CHECK(again.header_vars.LIMMAX.x == Catch::Approx(4000.0));
  dwg_free(&again);

  // A unit the user picks after opening wins over the file's own.
  reopened.drawing.drawingInsUnits = 6;
  const auto metres = (dir.path / "metres.dwg").string();
  REQUIRE(ExportDwgFile(reopened, metres.c_str(), log));
  Dwg_Data changed{};
  REQUIRE(dwg_read_file(metres.c_str(), &changed) < DWG_ERR_CRITICAL);
  CHECK(changed.header_vars.INSUNITS == 6);
  dwg_free(&changed);
}

TEST_CASE("A new feet drawing saves as an imperial DWG (issue #1788)", "[dwg][libredwg][issue1788]") {
  ScratchDir dir("dwg-1788-new");
  const auto path = (dir.path / "new.dwg").string();
  AppCommandState st;  // drawingInsUnits defaults to Feet
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, path.c_str(), log));
  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(path.c_str(), &dwg) < DWG_ERR_CRITICAL);
  CHECK(dwg.header_vars.INSUNITS == 2);
  CHECK(dwg.header_vars.MEASUREMENT == 0);
  CHECK(dwg.header_vars.LIMMAX.x == Catch::Approx(12.0));
  dwg_free(&dwg);
}

TEST_CASE("DWG save writes AutoCAD's stock visual styles and keys each layout by its name (issue #1788)",
          "[dwg][libredwg][issue1788]") {
  ScratchDir dir("dwg-1788-styles");
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  PaperLayout sheet;
  sheet.name = "11x17";
  Viewport viewport;
  viewport.paperXIn = 1.f;
  viewport.paperYIn = 1.f;
  viewport.paperWIn = 4.f;
  viewport.paperHIn = 3.f;
  viewport.scaleModelPerPaperIn = 120.f;
  sheet.viewports.push_back(viewport);
  st.drawing.paperLayouts.push_back(std::move(sheet));
  const std::vector<std::string> stockNames = {
      "2dWireframe", "3D Hidden", "3dWireframe", "Basic", "Brighten", "ColorChange", "Conceptual",
      "Dim", "EdgeColorOff", "Facepattern", "Flat", "FlatWithEdges", "Gouraud", "GouraudWithEdges",
      "Hidden", "JitterOff", "Linepattern", "OverhangOff", "Realistic", "Shaded", "Shaded with edges",
      "Shades of Gray", "Sketchy", "Thicken", "Wireframe", "X-Ray"};

  // A drawing saved from scratch, then the same drawing opened and saved again.
  std::string path = (dir.path / "scratch.dwg").string();
  for (int pass = 0; pass < 2; ++pass) {
    std::vector<std::string> log;
    if (pass == 1) {
      AppCommandState reopened;
      REQUIRE(ImportDwgFile(reopened, path.c_str(), log));
      reopened.dwgExportVersion = DwgSaveVersion::R2018;
      path = (dir.path / "roundtrip.dwg").string();
      REQUIRE(ExportDwgFile(reopened, path.c_str(), log));
    } else {
      REQUIRE(ExportDwgFile(st, path.c_str(), log));
    }
    INFO("pass " << pass);
    Dwg_Data dwg{};
    REQUIRE(dwg_read_file(path.c_str(), &dwg) < DWG_ERR_CRITICAL);
    const auto styles = DictionaryItems(&dwg, "ACAD_VISUALSTYLE");
    std::vector<std::string> keys;
    for (const auto& item : styles)
      keys.push_back(item.first);
    CHECK(keys == stockNames);

    // The model view's style is AutoCAD's own 2dWireframe record, property for property.
    REQUIRE(styles.count("2dWireframe") == 1);
    const Dwg_Object* wire = dwg_resolve_handle_silent(&dwg, styles.at("2dWireframe"));
    REQUIRE(wire != nullptr);
    REQUIRE(wire->fixedtype == DWG_TYPE_VISUALSTYLE);
    const Dwg_Object_VISUALSTYLE* vs = wire->tio.object->tio.VISUALSTYLE;
    CHECK(DwgName(dwg, vs->description) == "2dWireframe");
    CHECK(vs->style_type == 4);
    CHECK(vs->edge_silhouette_width == 5);
    CHECK(vs->face_mono_color.rgb == 0xc2ffffffu);
    CHECK(vs->edge_silhouette_color.rgb == 0xc3000007u);
    CHECK(vs->b_prop1c == 1);
    CHECK(vs->bl_prop25 == 50);
    CHECK(vs->strokes_int == 1);
    CHECK(vs->c_prop33_int == 0);
    CHECK(DwgName(dwg, vs->strokes) == "strokes_ogs.tif");
    const BITCODE_H vportRef = dwg_find_tablehandle(&dwg, "*Active", "VPORT");
    REQUIRE(vportRef != nullptr);
    const Dwg_Object* vport = dwg_resolve_handle_silent(&dwg, vportRef->absolute_ref);
    REQUIRE(vport != nullptr);
    REQUIRE(vport->tio.object->tio.VPORT->visualstyle != nullptr);
    CHECK(vport->tio.object->tio.VPORT->visualstyle->absolute_ref == styles.at("2dWireframe"));

    const auto layouts = DictionaryItems(&dwg, "ACAD_LAYOUT");
    CHECK(layouts.count("Layout1") == 0);
    REQUIRE(layouts.count("11x17") == 1);
    const Dwg_Object* layout = dwg_resolve_handle_silent(&dwg, layouts.at("11x17"));
    REQUIRE(layout != nullptr);
    REQUIRE(layout->fixedtype == DWG_TYPE_LAYOUT);
    CHECK(DwgName(dwg, layout->tio.object->tio.LAYOUT->layout_name) == "11x17");
    dwg_free(&dwg);
  }
}

TEST_CASE("DWG save lists the drawing's scales in ACAD_SCALELIST so CANNOSCALE resolves (issue #1788)",
          "[dwg][libredwg][issue1788]") {
  ScratchDir dir("dwg-1788-scales");
  const auto path = (dir.path / "scales.dwg").string();
  AppCommandState st;
  st.dwgExportVersion = DwgSaveVersion::R2018;
  CadAnnotationScale unit;
  unit.name = "1\" = 1'";
  unit.paperUnits = 1.f;
  unit.drawingUnits = 1.f;
  CadAnnotationScale five;
  five.name = "1\" = 5'";
  five.paperUnits = 1.f;
  five.drawingUnits = 5.f;
  st.drawing.annotationScales = {unit, five};
  st.drawing.viewportZoomScales = {five};
  st.currentAnnotationScaleIndex = 1;
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, path.c_str(), log));

  AppCommandState reopened;
  REQUIRE(ImportLibreCadFile(reopened, path.c_str(), log, false));
  reopened.dwgExportVersion = DwgSaveVersion::R2018;
  const auto roundtrip = (dir.path / "roundtrip.dwg").string();
  REQUIRE(ExportDwgFile(reopened, roundtrip.c_str(), log));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(roundtrip.c_str(), &dwg) < DWG_ERR_CRITICAL);
  const BITCODE_H listRef = dwg_find_dictionary(&dwg, "ACAD_SCALELIST");
  REQUIRE(listRef != nullptr);
  const auto items = DictionaryItems(&dwg, "ACAD_SCALELIST");
  REQUIRE(items.size() == 2);
  std::map<std::string, const Dwg_Object_SCALE*> byName;
  for (const auto& item : items) {
    const Dwg_Object* scale = dwg_resolve_handle_silent(&dwg, item.second);
    REQUIRE(scale != nullptr);
    REQUIRE(scale->fixedtype == DWG_TYPE_SCALE);
    REQUIRE(scale->tio.object->ownerhandle != nullptr);
    CHECK(scale->tio.object->ownerhandle->absolute_ref == listRef->absolute_ref);
    byName[DwgName(dwg, scale->tio.object->tio.SCALE->name)] = scale->tio.object->tio.SCALE;
  }
  REQUIRE(byName.count("1\" = 1'") == 1);
  REQUIRE(byName.count("1\" = 5'") == 1);
  CHECK(byName["1\" = 1'"]->is_unit_scale == 1);
  CHECK(byName["1\" = 5'"]->is_unit_scale == 0);
  const char* current = dwg_variable_dict(&dwg, "CANNOSCALE");
  REQUIRE(current != nullptr);
  CHECK(DwgName(dwg, current) == "1\" = 5'");
  const auto zoom = DictionaryItems(&dwg, "GOSURVEY_VIEWPORT_ZOOM_SCALES");
  REQUIRE(zoom.size() == 1);
  const auto* zoomScale = dwg_resolve_handle_silent(&dwg, zoom.begin()->second);
  REQUIRE(zoomScale != nullptr);
  REQUIRE(zoomScale->fixedtype == DWG_TYPE_SCALE);
  CHECK(DwgName(dwg, zoomScale->tio.object->tio.SCALE->name) == "GS_VZ_1\" = 5'");
  dwg_free(&dwg);
}

TEST_CASE("DWG save names the Civil 3D objects and tables of the opened drawing it cannot keep (issue #1788)",
          "[dwg][libredwg][issue1788]") {
  ScratchDir dir("dwg-1788-losses");
  const auto path = (dir.path / "civil.dwg").string();
  AppCommandState st;
  st.drawing.sourceDrawing.present = true;
  st.drawing.sourceDrawing.skippedClasses = {
      {"AECC_FEATURE_LINE", 36}, {"AECC_PARCEL", 4}, {"AEC_VARS_DWG_SETUP", 1}, {"ACAD_TABLE", 1}};

  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, path.c_str(), log));
  CHECK(LogContains(log, "dropped or changed: 36 AECC_FEATURE_LINE"));
  CHECK(LogContains(log, "dropped or changed: 4 AECC_PARCEL"));
  CHECK(LogContains(log, "dropped or changed: 1 AEC_VARS_DWG_SETUP"));
  CHECK(LogContains(log, "dropped or changed: 1 ACAD_TABLE"));
  std::filesystem::remove(path);
  std::ofstream(path, std::ios::binary) << "existing drawing";
  CHECK_FALSE(SaveDrawingDocument(st, path.c_str(), log));
  CHECK(LogContains(log, "choose a new path or confirm overwriting"));
  CHECK(std::filesystem::file_size(path) == std::string_view("existing drawing").size());
  REQUIRE(SaveDrawingDocument(st, path.c_str(), log, true));
  Dwg_Data saved{};
  REQUIRE(dwg_read_file(path.c_str(), &saved) < DWG_ERR_CRITICAL);
  dwg_free(&saved);

  AppCommandState civil;
  const auto original = SamplePath("civil3d-feature-lines.dwg");
  REQUIRE(ImportDwgFile(civil, original.c_str(), log));
  const auto copy = (dir.path / "civil-with-payload.dwg").string();
  REQUIRE(CopyDwgWithGoSurveyPayload(original.c_str(), copy.c_str(), civil, log));
  AppCommandState reopened;
  REQUIRE(ImportDwgFile(reopened, copy.c_str(), log));
  const auto losses = ComputeDwgExportLosses(reopened);
  CHECK(std::any_of(losses.begin(), losses.end(), [](const DwgExportLoss& loss) {
    return loss.label == "AECC_FEATURE_LINE" && loss.count > 0;
  }));
}

TEST_CASE("A recovery copy still warns about the Civil 3D objects a save would lose (issue #1913)", "[dwg][issue1913]") {
  AppCommandState st;
  st.drawing.sourceDrawing.present = true;
  st.drawing.sourceDrawing.skippedClasses = {
      {"AECC_COGO_POINT", 12}, {"AECC_POINT_STYLE", 3}, {"AECC_TIN_SURFACE", 1}, {"AEC_VARS_DWG_SETUP", 1},
      {"AECC_DISP_REP_TIN_SURFACE", 1}, {"AECC_SURFACE_CONTOUR_LABEL_GROUP", 5}, {"ACAD_TABLE", 2}};
  std::vector<std::string> log;
  AppCommandState recovered;
  REQUIRE(LoadGoSurveyFromJsonUtf8(recovered, SerializeGoSurveyJson(st, /*preserveNativeDwgObjects=*/true), log));
  const auto losses = ComputeDwgSourceExportLosses(recovered, DwgSaveVersion::R2018);
  CHECK(losses.size() == 7);

  const auto named = DescribeDwgExportLosses(losses);
  REQUIRE(named.size() == 5);  // settings, and how objects are displayed, share one line at the end
  CHECK((named[0].label == "survey points (COGO points)" && named[0].count == 12));
  CHECK((named[1].label == "surfaces" && named[1].count == 1));
  CHECK((named[2].label == "Civil 3D labels" && named[2].count == 5));
  CHECK((named[3].label == "AutoCAD tables" && named[3].count == 2));
  CHECK((named[4].label == "styles, settings and other Civil 3D data" && named[4].count == 5));
  CHECK(DwgLossText({named[1], named[3]}, ", ") == "1 surfaces, 2 AutoCAD tables");
}

TEST_CASE("GoSurvey opens the cells and placement of a native AutoCAD R2018 table",
          "[dwg][libredwg][issue1788][native-table]") {
  const auto path = SamplePath("autocad-r2018-native-table.dwg");
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(st, path.c_str(), log));
  REQUIRE(st.drawing.cadTables.size() == 1);
  const CadTable& table = st.drawing.cadTables.front();
  CHECK(table.insX + st.drawing.worldDocumentOriginX == Catch::Approx(12.5));
  CHECK(table.insY + st.drawing.worldDocumentOriginY == Catch::Approx(23.75));
  CHECK(table.cols == 2);
  CHECK(table.cells.size() == 10);
  CHECK(table.width == Catch::Approx(5.0));
  CHECK(table.height == Catch::Approx(1.893333));
  CHECK(table.mergeTitleRow);
  CHECK(st.drawing.sourceDrawing.skippedClasses.empty());

  ScratchDir dir("dwg-1788-native-table");
  const auto saved = (dir.path / "table.dwg").string();
  st.dwgExportVersion = DwgSaveVersion::R2018;
  st.drawing.cadTables.front().cells[0] = "Reference documents";
  REQUIRE(ExportDwgFile(st, saved.c_str(), log));
  CHECK(LogContains(log, "wrote 1 editable model-space table(s)"));
  AppCommandState reopened;
  REQUIRE(ImportLibreCadFile(reopened, saved.c_str(), log, false));
  REQUIRE(reopened.drawing.cadTables.size() == 1);
  const auto& result = reopened.drawing.cadTables.front();
  CHECK(result.cols == 2);
  REQUIRE(result.cells.size() == 10);
  CHECK(result.cells[0] == "Reference documents");
  CHECK(result.mergeTitleRow);
  CHECK(result.insX + reopened.drawing.worldDocumentOriginX == Catch::Approx(12.5));
  CHECK(result.insY + reopened.drawing.worldDocumentOriginY == Catch::Approx(23.75));

  const auto legacy = ComputeDwgSourceExportLosses(reopened, DwgSaveVersion::R2004);
  REQUIRE(legacy.size() == 1);
  CHECK(legacy.front().label == "ACAD_TABLE (saved as grid and text)");
  CHECK(legacy.front().count == 1);

  PaperLayout sheet;
  sheet.name = "Table sheet";
  sheet.paperTables.push_back(st.drawing.cadTables.front());
  st.drawing.cadTables.clear();
  st.drawing.paperLayouts.clear();
  st.drawing.paperLayouts.push_back(std::move(sheet));
  const auto sheets = (dir.path / "sheet-table.dwg").string();
  REQUIRE(ExportDwgFile(st, sheets.c_str(), log));
  AppCommandState paperView;
  REQUIRE(ImportLibreCadFile(paperView, sheets.c_str(), log, false));
  REQUIRE(paperView.drawing.paperLayouts.size() == 1);
  REQUIRE(paperView.drawing.paperLayouts.front().paperTables.size() == 1);
  CHECK(paperView.drawing.paperLayouts.front().paperTables.front().cells[0] == "Reference documents");
}

// REQ-113 / issue #765 — paper-space content through DXF export and DWG import.
