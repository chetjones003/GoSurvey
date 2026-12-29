#include "LibreDwgCadTestFixtures.hpp"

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

// LibreDWG encodes an LWPOLYLINE's elevation and extrusion only when flag bits 8 and 1 say so.
// The hatch's boundary objects set the values without the bits, so they landed flat at Z 0.
TEST_CASE("DWG writes a hatch's boundary polylines in the hatch's plane", "[dwg][libredwg][issue1700]") {
  ScratchDir dir("dwg-hatch-boundary-plane");
  for (const bool tilted : {false, true}) {
    const auto p = (dir.path / (tilted ? "tilted.dwg" : "raised.dwg")).string();
    AppCommandState st;
    CadFilledRegion fr = SquareHatchRegion(0.f, 0.f, 10.f);
    if (tilted) {  // the vertical plane x = y, normal (0.7071068, -0.7071068, 0)
      fr.vertsXyz = {0.0, 0.0, 0.0, 10.0, 10.0, 0.0, 10.0, 10.0, 10.0, 0.0, 0.0, 10.0};
      fr.nx = 0.70710678f;
      fr.ny = -0.70710678f;
      fr.nz = 0.f;
    } else {
      for (size_t i = 2; i < fr.vertsXyz.size(); i += 3) fr.vertsXyz[i] = 5.0;
    }
    st.drawing.cadFilledRegions.push_back(fr);
    st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
    std::vector<std::string> log;
    REQUIRE(ExportDwgFile(st, p.c_str(), log));

    Dwg_Data dwg;
    std::memset(&dwg, 0, sizeof(dwg));
    REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
    int boundaries = 0;
    for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
      const Dwg_Object* o = &dwg.object[i];
      if (o->fixedtype != DWG_TYPE_LWPOLYLINE || o->tio.entity == nullptr || o->tio.entity->invisible == 0) continue;
      ++boundaries;
      const Dwg_Entity_LWPOLYLINE* lw = o->tio.entity->tio.LWPOLYLINE;
      if (tilted) {
        CHECK(lw->extrusion.x == Catch::Approx(0.70710678).margin(1e-6));
        CHECK(lw->extrusion.y == Catch::Approx(-0.70710678).margin(1e-6));
        CHECK(lw->extrusion.z == Catch::Approx(0.0).margin(1e-6));
      } else {
        CHECK(lw->elevation == Catch::Approx(5.0));
        CHECK((lw->flag & 1) == 0);  // a plan boundary carries no extrusion
      }
    }
    CHECK(boundaries == 1);
    dwg_free(&dwg);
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
  double mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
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
  double mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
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
  const double tiltedTipX = st.drawing.cadMultileaders[1].pathXyz[0];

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
        double lx = 0.f, ly = 0.f;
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

TEST_CASE("A hatch inside a block survives DWG and .gs saves", "[dwg][libredwg][block][hatch]") {
  ScratchDir dir("roundtrip-block-hatch");
  const auto p = (dir.path / "rt-block-hatch.dwg").string();
  AppCommandState st;
  CadBlockDefinition def;
  def.name = "ARROW";
  def.content.cadFilledRegions.push_back(SquareHatchRegion(1.f, 2.f, 3.f));
  def.content.cadFilledRegionAttrs.resize(1);
  def.content.cadFilledRegionAttrs[0].color = "ByBlock";
  def.content.cadFilledRegionAttrs[0].lineweightMm = kLineweightByBlockMm;
  st.drawing.blockDefs.push_back(def);
  CadBlockRef ref;
  ref.defName = "ARROW";
  st.drawing.cadBlockRefs.push_back(ref);
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});

  const auto check = [&](const AppCommandState& back) {
    const int di = CadBlockFindDef(back.drawing.blockDefs, "ARROW");
    REQUIRE(di >= 0);
    const CadBlockContent& c = back.drawing.blockDefs[static_cast<size_t>(di)].content;
    REQUIRE(c.cadFilledRegions.size() == 1);
    REQUIRE(c.cadFilledRegionAttrs.size() == 1);
    CHECK(CadBlockEqCi(c.cadFilledRegionAttrs[0].color, "ByBlock"));
    CHECK(c.cadFilledRegionAttrs[0].lineweightMm == kLineweightByBlockMm);
    EntityAttributes insert;
    insert.lineweightMm = 0.05f;
    CHECK(CadBlockResolveAttr(c.cadFilledRegionAttrs[0], insert).lineweightMm == 0.05f);
    CHECK(c.cadFilledRegions[0].isSolid());
    CHECK(c.cadFilledRegions[0].loopStart == def.content.cadFilledRegions[0].loopStart);
    REQUIRE(c.cadFilledRegions[0].vertsXyz.size() == def.content.cadFilledRegions[0].vertsXyz.size());
    for (size_t i = 0; i < c.cadFilledRegions[0].vertsXyz.size(); ++i)
      CHECK(c.cadFilledRegions[0].vertsXyz[i] == Catch::Approx(def.content.cadFilledRegions[0].vertsXyz[i]).margin(1e-9));
  };
  std::vector<std::string> log;
  AppCommandState json;
  REQUIRE(LoadGoSurveyFromJsonUtf8(json, SerializeGoSurveyJson(st), log));
  check(json);

  REQUIRE(ExportDwgFile(st, p.c_str(), log));
  StripGosurveyDwgTrailer(p);
  AppCommandState in;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  check(in);
}

TEST_CASE("A block's hatch turns, mirrors and scales with its insert", "[block][hatch]") {
  std::vector<CadBlockDefinition> defs(1);
  defs[0].name = "B";
  CadFilledRegion fill = SquareHatchRegion(0.f, 0.f, 1.f);
  fill.patternName = "ANSI31";
  fill.patternAngleDeg = 10.0;
  fill.patternScale = 1.5;
  defs[0].content.cadFilledRegions.push_back(fill);
  CadBlockRef ref;
  ref.defName = "B";
  ref.xf.x = 100.0;
  ref.xf.y = 50.0;
  ref.xf.rotZ = 1.5707963267948966;
  ref.xf.sx = ref.xf.sy = ref.xf.sz = 2.0;
  EntityAttributes insert;
  insert.layer = "NORTH";
  const auto placed = [&] {
    std::vector<CadFilledRegion> out;
    std::vector<EntityAttributes> attrs;
    CadBlockCollectWorldFills(defs, ref, insert, &out, &attrs);
    REQUIRE(out.size() == 1);
    REQUIRE(attrs.size() == 1);
    CHECK(attrs[0].layer == "NORTH");
    CHECK(out[0].nz == 1.0);
    return out[0];
  };
  const CadFilledRegion turned = placed();
  for (size_t i = 0; i < fill.vertsXyz.size(); i += 3) {
    CHECK(turned.vertsXyz[i] == Catch::Approx(100.0 - 2.0 * fill.vertsXyz[i + 1]));
    CHECK(turned.vertsXyz[i + 1] == Catch::Approx(50.0 + 2.0 * fill.vertsXyz[i]));
  }
  CHECK(turned.patternAngleDeg == Catch::Approx(100.0));
  CHECK(turned.patternScale == Catch::Approx(3.0));
  ref.xf.rotZ = 0.0;
  ref.xf.sx = -2.0;
  CHECK(placed().patternAngleDeg == Catch::Approx(170.0));
}
