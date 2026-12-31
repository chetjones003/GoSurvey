#include "LibreDwgCadTestFixtures.hpp"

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
  // A sheet reads at 1:1, so nothing on it is written as annotative: AutoCAD would hide or shrink it.
  CHECK_FALSE(in.drawing.paperLayouts[0].paperBlockRefs[0].annotative);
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

// Every (group code, value) pair of an ASCII DXF, values with the writer's padding trimmed.
static std::vector<std::pair<int, std::string>> ReadDxfGroups(const std::string& path) {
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

// AutoCAD discarded every GoSurvey DXF that held a survey point ("Premature end of object" in
// ATTRIB). The writer put an AcDbXrecord marker and a 70 MText flag on single-line ATTRIBs, which
// AutoCAD writes only before a multiline attribute's embedded MTEXT. It also wrote the ATTDEF
// MText type into group 70, the attribute flags, so every definition read as invisible.
TEST_CASE("DXF survey point attributes are written the way AutoCAD reads them", "[dxf][libredwg][survey]") {
  ScratchDir dir("dxf-survey-attrib");
  const auto p = (dir.path / "surveypoint.dxf").string();
  AppCommandState st;
  SurveyPoint sp;
  sp.id = 1005;
  sp.easting = 4850.58;
  sp.northing = 4896.05;
  sp.elevation = 105.03;
  sp.description = "NODE";
  sp.rawDescription = "NODE";
  sp.layer = "0";
  st.drawing.surveyPoints.push_back(sp);
  std::vector<std::string> log;
  // The LibreDWG route, which ExportDxfFile takes for a drawing with AutoCAD viewport state.
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, true));

  const auto groups = ReadDxfGroups(p);
  int attribs = 0, attdefs = 0;
  for (size_t i = 0; i < groups.size(); ++i) {
    if (groups[i].first != 0 || (groups[i].second != "ATTRIB" && groups[i].second != "ATTDEF")) continue;
    const bool isAttrib = groups[i].second == "ATTRIB";
    (isAttrib ? attribs : attdefs)++;
    const char* subclass = isAttrib ? "AcDbAttribute" : "AcDbAttributeDefinition";
    bool inSubclass = false;
    int flags = -1;
    for (size_t j = i + 1; j < groups.size() && groups[j].first != 0; ++j) {
      CHECK_FALSE((groups[j].first == 100 && groups[j].second == "AcDbXrecord"));
      if (groups[j].first == 100) inSubclass = groups[j].second == subclass;
      if (inSubclass && groups[j].first == 70 && flags < 0) flags = std::stoi(groups[j].second);
    }
    CHECK(flags == 0);  // visible, not constant, no verify, not preset
  }
  CHECK(attribs == 2);  // NUMBER and DESCRIPTION
  CHECK(attdefs >= 2);
}

// AutoCAD's AUDIT reported "Color Out of Range" on every true-color layer of a GoSurvey DXF: group
// 420 carried the DWG color word with its method byte, and group 62 was 0 (ByBlock).
TEST_CASE("DXF writes a true-color layer the way AutoCAD does", "[dxf][libredwg]") {
  ScratchDir dir("dxf-layer-truecolor");
  const auto p = (dir.path / "layers.dxf").string();
  AppCommandState st;
  CadLayerRow on;
  on.name = "BOLT";
  on.color = "#FF8000";
  CadLayerRow off = on;
  off.name = "BOLT-OFF";
  off.on = false;
  st.drawing.drawingLayerTable = {on, off};
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, true));

  const auto groups = ReadDxfGroups(p);
  std::map<std::string, std::pair<int, long>> colors;  // name -> (62, 420)
  for (size_t i = 0; i < groups.size(); ++i) {
    if (groups[i].first != 0 || groups[i].second != "LAYER") continue;
    std::string name;
    int aci = 0;
    long rgb = -1;
    for (size_t j = i + 1; j < groups.size() && groups[j].first != 0; ++j) {
      if (groups[j].first == 2) name = groups[j].second;
      if (groups[j].first == 62) aci = std::stoi(groups[j].second);
      if (groups[j].first == 420) rgb = std::stol(groups[j].second);
    }
    colors[name] = {aci, rgb};
  }
  REQUIRE(colors.count("BOLT") == 1);
  REQUIRE(colors.count("BOLT-OFF") == 1);
  CHECK(colors["BOLT"].first == 30);  // AutoCAD's nearest ACI to 255,128,0
  CHECK(colors["BOLT"].second == 0xFF8000);
  CHECK(colors["BOLT-OFF"].first == -30);  // negative: the layer is off
  CHECK(colors["BOLT-OFF"].second == 0xFF8000);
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
  CHECK(libredwgcad_detail::ColorToStorage(7, 0xc2, 0) == "White");         // index 7 is black on paper, not true white
  CHECK(libredwgcad_detail::ColorToStorage(7, 0xc3, 0xc3000007u) == "White");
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
// checked against AutoCAD itself. `tests/fixtures/example-piping-system.acad-*.csv` hold AutoCAD 2027's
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
// R_2018) file, committed as tests/fixtures/duke-main-clean-r2018.dwg (a real survey/topo drawing:
// 154 named layers, ~2300 lines, ~1500 polylines). LibreDWG 0.13.4's own encoder cannot produce
// an R2004+ file its decoder can re-read, so a real committed fixture is the only way to run the
// UTF-16LE (BITCODE_TU) name-decode path (IS_FROM_TU_DWG, from_version >= R_2007) end to end
// rather than via the hand-built uint16_t buffer in the DecodeDwgString unit case above.
//
// Fixture path: GOSURVEY_SAMPLES_DIR is defined on this target by CMakeLists.txt.
// Note: this drawing has no off / frozen / locked layers — those flags stay covered by the
// R2000 "multi-layer table end to end" case. AutoCAD-visual verification of the colours is out
// of scope here (no AutoCAD/ODA in the build env; REQ-170).

TEST_CASE("Blocks taken apart on opening keep a flip, and turn the blocks inside them (issue #1908)", "[dwg][libredwg][issue1908]") {
  ScratchDir dir("dwg-flipped-exploded");
  const auto p = (dir.path / "flipped.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  auto* ms = dwg_model_space_object(dwg)->tio.object->tio.BLOCK_HEADER;
  dwg_point_3d o{0.0, 0.0, 0.0}, to{10.0, 0.0, 0.0}, up{0.0, 4.0, 0.0};
  Dwg_Object_BLOCK_HEADER* part = dwg_add_BLOCK_HEADER(dwg, "PART");
  dwg_add_BLOCK(part, "PART");
  dwg_add_LINE(part, &o, &to);
  dwg_add_ENDBLK(part);
  Dwg_Object_BLOCK_HEADER* group = dwg_add_BLOCK_HEADER(dwg, "*A1");  // AutoCAD's own name: no block in GoSurvey
  group->anonymous = 1;
  dwg_add_BLOCK(group, "*A1");
  dwg_add_LINE(group, &to, &up);
  Dwg_Entity_INSERT* inside = dwg_add_INSERT(group, &o, "PART", 1.0, 1.0, 1.0, 0.0);
  REQUIRE(inside != nullptr);
  inside->extrusion = {0.0, 0.0, -1.0};
  dwg_add_ENDBLK(group);
  // One turned 30 degrees; one flipped over at 1000 east, 500 north, which its own axes call -1000, 500.
  const double turn = 3.14159265358979323846 / 6.0;
  REQUIRE(dwg_add_INSERT(ms, &o, "*A1", 1.0, 1.0, 1.0, turn) != nullptr);
  dwg_point_3d over{-1000.0, 500.0, 0.0};
  Dwg_Entity_INSERT* flipped = dwg_add_INSERT(ms, &over, "*A1", 1.0, 1.0, 1.0, 0.0);
  REQUIRE(flipped != nullptr);
  flipped->extrusion = {0.0, 0.0, -1.0};
  dwg_point_3d alone{-2000.0, 700.0, 0.0};  // and PART by itself, flipped at 2000 east
  Dwg_Entity_INSERT* named = dwg_add_INSERT(ms, &alone, "PART", 1.0, 1.0, 1.0, 0.0);
  REQUIRE(named != nullptr);
  named->extrusion = {0.0, 0.0, -1.0};
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  REQUIRE(st.drawing.lineCount() == 2);
  const auto isAt = [](double got, double want) { CHECK(std::fabs(got - want) < 1e-9); };
  const CadLineRecord a = st.drawing.line(0), b = st.drawing.line(1);
  isAt(a.x0 + ox, 10.0 * std::cos(turn)), isAt(a.y0 + oy, 5.0);
  isAt(a.x1 + ox, -2.0), isAt(a.y1 + oy, 4.0 * std::cos(turn));
  isAt(b.x0 + ox, 990.0), isAt(b.y0 + oy, 500.0);
  isAt(b.x1 + ox, 1000.0), isAt(b.y1 + oy, 504.0);
  // PART lies flipped in the group, so it runs 10 west; the group's turn carries that round, and its flip back to east.
  REQUIRE(st.drawing.cadBlockRefs.size() == 3);
  const auto end = [&](size_t i) {
    std::vector<CadBlockWorldSeg> segs;
    CadBlockCollectWorldLines(st.drawing.blockDefs, st.drawing.cadBlockRefs[i], EntityAttributes{}, &segs);
    REQUIRE(segs.size() == 1);
    return std::pair<double, double>(segs[0].x1 + ox, segs[0].y1 + oy);
  };
  isAt(end(0).first, -10.0 * std::cos(turn)), isAt(end(0).second, -5.0);
  isAt(end(1).first, 1010.0), isAt(end(1).second, 500.0);
  isAt(end(2).first, 1990.0), isAt(end(2).second, 700.0);
}

TEST_CASE("A polyline somebody hid is still there beside the hatch tied to it (issue #1908)", "[dwg][libredwg][issue1908]") {
  ScratchDir dir("dwg-hidden-outline");
  for (const bool tied : {true, false}) {
    CAPTURE(tied);
    const auto p = (dir.path / (tied ? "tied.dwg" : "loose.dwg")).string();
    Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
    REQUIRE(dwg != nullptr);
    auto* ms = dwg_model_space_object(dwg)->tio.object->tio.BLOCK_HEADER;
    const dwg_point_2d corners[] = {{0.0, 0.0}, {10.0, 0.0}, {10.0, 8.0}, {0.0, 8.0}};
    Dwg_Entity_LWPOLYLINE* outline = dwg_add_LWPOLYLINE(ms, 4, corners);
    REQUIRE(outline != nullptr);
    outline->flag |= 512;
    outline->parent->invisible = 1;
    int err = 0;
    const Dwg_Object* path = dwg_obj_generic_to_object(outline, &err);
    REQUIRE(dwg_add_HATCH(ms, 1, "SOLID", tied, 1, &path) != nullptr);
    REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
    dwg_free(dwg);
    std::free(dwg);
    AppCommandState st;
    std::vector<std::string> log;
    REQUIRE(ImportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
    CHECK(st.drawing.userPolylineClosed.size() == (tied ? 1u : 0u));
    CHECK(st.drawing.cadFilledRegions.size() == 1);
  }
}

TEST_CASE("Only a hatch's own outlines are left out, however many loops it has (issue #1908)", "[dwg][libredwg][issue1908]") {
  ScratchDir dir("dwg-hidden-beside-outlines");
  const auto p = (dir.path / "loops.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  auto* ms = dwg_model_space_object(dwg)->tio.object->tio.BLOCK_HEADER;
  const auto hidden = [&](double x0, double x1) {
    const dwg_point_2d corners[] = {{x0, x0}, {x1, x0}, {x1, x1}, {x0, x1}};
    Dwg_Entity_LWPOLYLINE* line = dwg_add_LWPOLYLINE(ms, 4, corners);
    REQUIRE(line != nullptr);
    line->flag |= 512;
    line->parent->invisible = 1;
    int err = 0;
    return static_cast<const Dwg_Object*>(dwg_obj_generic_to_object(line, &err));
  };
  hidden(50.0, 60.0);  // somebody's own, hidden just before the hatch was drawn
  const Dwg_Object* loops[2];
  loops[0] = hidden(0.0, 10.0);
  loops[1] = hidden(4.0, 6.0);
  loops[0] = &dwg->object[loops[1]->index - 1];  // adding an object can move the ones before it
  REQUIRE(dwg_add_HATCH(ms, 1, "SOLID", false, 2, loops) != nullptr);
  REQUIRE(dwg_write_file(p.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(st.drawing.userPolylineClosed.size() == 1);
  CHECK(std::fabs(st.drawing.vertex(0).x + st.drawing.worldDocumentOriginX - 50.0) < 1e-9);
  CHECK(st.drawing.cadFilledRegions.size() == 1);
}
