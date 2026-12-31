#include "LibreDwgCadTestFixtures.hpp"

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
  double nx = 0, ny = 0, nz = 0;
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
  double nx = 0, ny = 0, nz = 0;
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
  st.dwgExportVersion = DwgSaveVersion::R2010;  // Block fallback path (R2018 writes native AECC_COGO_POINT)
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
  st.drawing.drawingLayerTable.emplace_back();
  st.drawing.drawingLayerTable.back().name = "Survey breaklines";
  st.drawing.userPolylineAttrs.front().layer = "Survey breaklines";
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
    if (o->fixedtype == DWG_TYPE_VERTEX_3D && o->tio.entity && o->tio.entity->tio.VERTEX_3D) {
      const auto* vertex = o->tio.entity;
      REQUIRE(vertex->ownerhandle != nullptr);
      const auto* owner = dwg_resolve_handle_silent(&dwg, vertex->ownerhandle->absolute_ref);
      REQUIRE(owner != nullptr);
      REQUIRE(owner->fixedtype == DWG_TYPE_POLYLINE_3D);
      REQUIRE(owner->tio.entity->layer != nullptr);
      const auto* layer = dwg_resolve_handle_silent(&dwg, owner->tio.entity->layer->absolute_ref);
      REQUIRE(layer != nullptr);
      REQUIRE(layer->fixedtype == DWG_TYPE_LAYER);
      CHECK(libredwgcad_detail::DecodeDwgString(layer->tio.object->tio.LAYER->name, dwg.header.version >= R_2007) ==
            "Survey breaklines");
      REQUIRE(vertex->layer != nullptr);
      CHECK(vertex->layer->absolute_ref == owner->tio.entity->layer->absolute_ref);
      vertZ.push_back(o->tio.entity->tio.VERTEX_3D->point.z);
    }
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

TEST_CASE("DWG imports tilted lightweight polylines in world coordinates", "[dwg][libredwg]") {
  ScratchDir dir("dwg-lwpolyline-ocs");
  const auto path = (dir.path / "tilted.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2000, 0, 0);
  REQUIRE(dwg != nullptr);
  auto* model = dwg_model_space_object(dwg)->tio.object->tio.BLOCK_HEADER;
  const dwg_point_2d points[] = {{-4800, 100}, {-4810, 110}};
  auto* polyline = dwg_add_LWPOLYLINE(model, 2, points);
  REQUIRE(polyline != nullptr);
  polyline->flag |= 1 | 8 | 16;  // Extrusion, elevation and bulges.
  polyline->extrusion = {0.0, 0.6, 0.8};
  polyline->elevation = 25;
  polyline->num_bulges = 2;
  polyline->bulges = static_cast<BITCODE_BD*>(std::calloc(2, sizeof(BITCODE_BD)));
  REQUIRE(polyline->bulges != nullptr);
  polyline->bulges[0] = 0.25;
  REQUIRE(dwg_write_file(path.c_str(), dwg) == 0);
  dwg_free(dwg);
  std::free(dwg);

  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(st, path.c_str(), log, /*asDxf=*/false));
  REQUIRE(st.drawing.userPolylineOffsets == std::vector<int>{0, 2});
  CHECK(st.drawing.userPolylineClosed == std::vector<uint8_t>{0});
  const auto first = st.drawing.vertex(0);
  const auto second = st.drawing.vertex(1);
  CHECK(first.x + st.drawing.worldDocumentOriginX == Catch::Approx(4800));
  CHECK(first.y + st.drawing.worldDocumentOriginY == Catch::Approx(-65));
  CHECK(first.z == Catch::Approx(80));
  CHECK(second.x + st.drawing.worldDocumentOriginX == Catch::Approx(4810));
  CHECK(second.y + st.drawing.worldDocumentOriginY == Catch::Approx(-73));
  CHECK(second.z == Catch::Approx(86));
  REQUIRE(st.drawing.userPolylineVertsBulge.size() == 2);
  CHECK(st.drawing.userPolylineVertsBulge[0] == Catch::Approx(0.25));
  REQUIRE(st.drawing.userPolylineVertsNormal.size() == 6);
  CHECK(st.drawing.userPolylineVertsNormal[1] == Catch::Approx(0.6));
  CHECK(st.drawing.userPolylineVertsNormal[2] == Catch::Approx(0.8));
}

TEST_CASE("A Civil-style tilted lightweight polyline stays in place through open and save (issue #1788)",
          "[dwg][libredwg][issue1788]") {
  // The plates of the issue #1788 drawing: a plane barely off plan, |Nx| < 1/64 < |Ny|.
  const double n[3] = {-0.00044485, 0.0238771, 0.999715};
  const double nLen = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  const double nz[3] = {n[0] / nLen, n[1] / nLen, n[2] / nLen};
  // Arbitrary Axis Algorithm: Ax = Wz x N, as |Nx| and |Ny| are not both below 1/64; Ay = N x Ax.
  double ax[3] = {-nz[1], nz[0], 0.0};
  const double axLen = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1]);
  ax[0] /= axLen;
  ax[1] /= axLen;
  const double ay[3] = {nz[1] * ax[2] - nz[2] * ax[1], nz[2] * ax[0] - nz[0] * ax[2], nz[0] * ax[1] - nz[1] * ax[0]};
  const double elevation = 120.0;
  const dwg_point_2d points[] = {{-4900.0, -4800.0}, {-4890.0, -4800.0}, {-4890.0, -4790.0}};
  auto world = [&](const dwg_point_2d& p, int axis) {
    return p.x * ax[axis] + p.y * ay[axis] + elevation * nz[axis];
  };

  ScratchDir dir("dwg-1788-tilted");
  const auto source = (dir.path / "plates.dwg").string();
  {
    Dwg_Data* dwg = dwg_new_Document(R_2000, 1, 0);
    REQUIRE(dwg != nullptr);
    auto* model = dwg_model_space_object(dwg)->tio.object->tio.BLOCK_HEADER;
    auto* polyline = dwg_add_LWPOLYLINE(model, 3, points);
    REQUIRE(polyline != nullptr);
    polyline->flag |= 1 | 8;  // extrusion and elevation
    polyline->extrusion = {n[0], n[1], n[2]};
    polyline->elevation = elevation;
    REQUIRE(dwg_write_file(source.c_str(), dwg) == 0);
    dwg_free(dwg);
    std::free(dwg);
  }
  std::string path = source;
  for (int pass = 0; pass < 2; ++pass) {
    INFO("pass " << pass);
    AppCommandState st;
    std::vector<std::string> log;
    REQUIRE(ImportLibreCadFile(st, path.c_str(), log, /*asDxf=*/false));
    REQUIRE(st.drawing.userPolylineOffsets.size() == 2);
    REQUIRE(st.drawing.userPolylineOffsets[1] - st.drawing.userPolylineOffsets[0] == 3);
    for (int i = 0; i < 3; ++i) {
      const auto v = st.drawing.vertex(st.drawing.userPolylineOffsets[0] + i);
      CHECK(v.x + st.drawing.worldDocumentOriginX == Catch::Approx(world(points[i], 0)).margin(1e-3));
      CHECK(v.y + st.drawing.worldDocumentOriginY == Catch::Approx(world(points[i], 1)).margin(1e-3));
      CHECK(v.z == Catch::Approx(world(points[i], 2)).margin(1e-3));
    }
    path = (dir.path / ("saved" + std::to_string(pass) + ".dwg")).string();
    REQUIRE(ExportDwgFile(st, path.c_str(), log));
    // Saved back as the entity it came from: one LWPOLYLINE in the plate's plane, not a 3D polyline.
    Dwg_Data saved{};
    REQUIRE(dwg_read_file(path.c_str(), &saved) < DWG_ERR_CRITICAL);
    int nLw = 0, nPoly3d = 0;
    for (BITCODE_BL o = 0; o < saved.num_objects; ++o) {
      const Dwg_Object& obj = saved.object[o];
      nPoly3d += obj.fixedtype == DWG_TYPE_POLYLINE_3D ? 1 : 0;
      if (obj.fixedtype != DWG_TYPE_LWPOLYLINE)
        continue;
      ++nLw;
      const Dwg_Entity_LWPOLYLINE* lw = obj.tio.entity->tio.LWPOLYLINE;
      CHECK(lw->extrusion.x == Catch::Approx(nz[0]).margin(1e-6));
      CHECK(lw->extrusion.y == Catch::Approx(nz[1]).margin(1e-6));
      CHECK(lw->extrusion.z == Catch::Approx(nz[2]).margin(1e-6));
      CHECK(lw->elevation == Catch::Approx(elevation).margin(1e-6));
      REQUIRE(lw->num_points == 3);
      for (int i = 0; i < 3; ++i) {
        CHECK(lw->points[i].x == Catch::Approx(points[i].x).margin(1e-6));
        CHECK(lw->points[i].y == Catch::Approx(points[i].y).margin(1e-6));
      }
    }
    CHECK(nLw == 1);
    CHECK(nPoly3d == 0);
    dwg_free(&saved);
  }
}

TEST_CASE("DWG import reads every vertex of an R2000 3D polyline (issue #1788)", "[dwg][libredwg][issue1788]") {
  ScratchDir dir("dwg-1788-poly3d-r2000");
  const auto path = (dir.path / "poly3d.dwg").string();
  const dwg_point_3d points[] = {{0.0, 0.0, 1.0}, {10.0, 0.0, 2.0}, {10.0, 10.0, 3.0}, {0.0, 10.0, 4.0}};
  {
    Dwg_Data* dwg = dwg_new_Document(R_2000, 1, 0);
    REQUIRE(dwg != nullptr);
    auto* model = dwg_model_space_object(dwg)->tio.object->tio.BLOCK_HEADER;
    auto* polyline = dwg_add_POLYLINE_3D(model, 4, points);
    REQUIRE(polyline != nullptr);
    polyline->flag |= 1;  // closed
    REQUIRE(dwg_write_file(path.c_str(), dwg) == 0);
    dwg_free(dwg);
    std::free(dwg);
  }
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportLibreCadFile(st, path.c_str(), log, /*asDxf=*/false));
  REQUIRE(st.drawing.userPolylineOffsets.size() == 2);
  REQUIRE(st.drawing.userPolylineOffsets[1] - st.drawing.userPolylineOffsets[0] == 4);
  REQUIRE(st.drawing.userPolylineClosed.size() == 1);
  CHECK(st.drawing.userPolylineClosed[0] == 1);
  for (int i = 0; i < 4; ++i) {
    const auto v = st.drawing.vertex(st.drawing.userPolylineOffsets[0] + i);
    CHECK(v.x + st.drawing.worldDocumentOriginX == Catch::Approx(points[i].x).margin(1e-6));
    CHECK(v.y + st.drawing.worldDocumentOriginY == Catch::Approx(points[i].y).margin(1e-6));
    CHECK(v.z == Catch::Approx(points[i].z).margin(1e-6));
  }
}

TEST_CASE("DWG preserves the plan model view in native viewport data", "[dwg][libredwg]") {
  ScratchDir dir("dwg-model-view");
  const auto path = (dir.path / "view.dwg").string();
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 4800;
  st.drawing.worldDocumentOriginY = 4900;
  st.viewportPanX = 30;
  st.viewportPanY = -10;
  st.viewportZoom = 2;
  std::vector<std::string> log;
  REQUIRE(ExportDwgFile(st, path.c_str(), log));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(path.c_str(), &dwg) < DWG_ERR_CRITICAL);
  const auto ref = dwg_find_tablehandle(&dwg, "*Active", "VPORT");
  REQUIRE(ref != nullptr);
  const auto* obj = dwg_resolve_handle_silent(&dwg, ref->absolute_ref);
  REQUIRE(obj != nullptr);
  REQUIRE(obj->fixedtype == DWG_TYPE_VPORT);
  const auto* view = obj->tio.object->tio.VPORT;
  CHECK(view->VIEWCTR.x == Catch::Approx(4830));
  CHECK(view->VIEWCTR.y == Catch::Approx(4890));
  CHECK(view->VIEWSIZE == Catch::Approx(50));
  CHECK(view->view_width > 0.0);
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
  st.dwgExportVersion = DwgSaveVersion::R2010;  // POLYLINE_3D fallback path (R2018 writes native AECC_FEATURE_LINE)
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
  angular.dimOverrides = {"#FF0000", "#00FFFF", "ByLayer", 1, 4};  // its own colors and whole seconds
  st.drawing.cadAnnotations.push_back(angular);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  angular.dimAngReflex = true;  // the same arms the long way round, 270 degrees (issue #1908)
  angular.insZ = 7.0;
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

  {  // GoSurvey's own data keeps the angular dimensions' overrides too
    AppCommandState own;
    std::vector<std::string> ownLog;
    REQUIRE(ImportDwgFile(own, p.c_str(), ownLog));
    REQUIRE(own.drawing.cadAnnotations.size() == 6);
    CHECK(own.drawing.cadAnnotations[4].dimOverrides.dimLineColor == "#00FFFF");
    CHECK(own.drawing.cadAnnotations[4].dimOverrides.angularPrecision == 4);
  }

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
  REQUIRE(dims.size() == 6);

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
  CHECK(ba->dimOverrides.textColor.empty());
  CHECK(ba->dimOverrides.angularUnit == -1);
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
  int between = 0, outside = 0;
  for (const CadAnnotation& a : in.drawing.cadAnnotations) {
    if (a.kind != CadAnnotation::Kind::DimAngular)
      continue;
    (a.dimAngReflex ? outside : between)++;
    CHECK(a.text == (a.dimAngReflex ? "270\xC2\xB0" "00'00\"" : "90\xC2\xB0" "00'00\""));
    CHECK(a.dimOverrides.textColor == "#FF0000");
    CHECK(a.dimOverrides.dimLineColor == "#00FFFF");
    CHECK(a.dimOverrides.extLineColor == "ByLayer");
    CHECK(a.dimOverrides.angularUnit == 1);
    CHECK(a.dimOverrides.angularPrecision == 4);
  }
  CHECK(between == 1);
  CHECK(outside == 1);

  bool loggedImportDims = false;
  for (const auto& l : log)
    if (l.find("REQ-366") != std::string::npos && l.find("import") != std::string::npos)
      loggedImportDims = true;
  CHECK(loggedImportDims);
}

TEST_CASE("An angular dimension's own unit and precision fill in from its style", "[issue1926][annotate]") {
  CadAnnotation a;
  a.kind = CadAnnotation::Kind::DimAngular;
  a.dimSignedOffset = 5.0;
  a.dimExt1X = 10.0;
  const double radians = (45.0 + 40.0 / 60.0 + 50.0 / 3600.0) * 3.14159265358979323846 / 180.0;
  a.dimExt2X = 10.0 * std::cos(radians);
  a.dimExt2Y = 10.0 * std::sin(radians);
  DimensionStyle style;
  const AngleDisplaySettings drawing{AngleDisplayType::DecimalDegrees, 3};
  const auto shown = [&](int unit, int precision) {
    a.dimOverrides.angularUnit = unit;
    a.dimOverrides.angularPrecision = precision;
    CadDimRefreshMeasurementText(&a, style, drawing);
    return a.text;
  };
  CHECK(shown(-1, -1) == "45.681\xC2\xB0");
  CHECK(shown(1, 0) == "46\xC2\xB0");
  CHECK(shown(1, 1) == "45\xC2\xB0" "41'");
  CHECK(shown(1, 2) == "45\xC2\xB0" "41'");
  CHECK(shown(1, 3) == "45\xC2\xB0" "40'50\"");
  CHECK(shown(1, 5) == "45\xC2\xB0" "40'50.0\"");
  CHECK(shown(-1, 1) == "45.7\xC2\xB0");  // the style says nothing, so the drawing's unit
  CHECK(shown(2, 2) == "50.76g");
  CHECK(shown(3, 4) == "0.7973r");
  style.props["angularFormat"] = "Radians";
  CHECK(shown(-1, 3) == "0.797r");
  style.props["angularFormat"] = "Degrees Minutes Seconds";
  style.props["angularPrecision"] = "0d00'";
  CHECK(shown(-1, -1) == "45.681\xC2\xB0");  // no override: the drawing's format, as before
  CHECK(shown(-1, 4) == "45\xC2\xB0" "40'50\"");
  CHECK(shown(1, -1) == "45\xC2\xB0" "41'");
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

TEST_CASE("A 2-line angular DWG dimension opens as an angular dimension, and turned text keeps reading its way",
          "[dwg][libredwg]") {
  constexpr double kPi = 3.14159265358979323846;
  ScratchDir dir("dim-ang2ln");
  const auto p = (dir.path / "ang.dwg").string();
  Dwg_Data* nd = dwg_new_Document(R_2000, /*imperial=*/0, /*loglevel=*/0);
  REQUIRE(nd != nullptr);
  Dwg_Object_BLOCK_HEADER* hdr = dwg_model_space_object(nd)->tio.object->tio.BLOCK_HEADER;
  // Two crossing lines through (5, 5); the arc point picks the angle between +X and +Y.
  dwg_point_3d a0{0.0, 5.0, 0.0}, a1{8.0, 5.0, 0.0}, b0{5.0, 0.0, 0.0}, b1{5.0, 15.0, 0.0}, text{8.0, 8.0, 0.0};
  Dwg_Entity_DIMENSION_ANG2LN* angular = dwg_add_DIMENSION_ANG2LN(hdr, &b1, &a1, &b1, &text);
  REQUIRE(angular != nullptr);
  angular->xline1start_pt = {a0.x, a0.y, 0.0};
  angular->xline1end_pt = {a1.x, a1.y, 0.0};
  angular->xline2start_pt = {b0.x, b0.y, 0.0};
  angular->xline2end_pt = {b1.x, b1.y, 0.0};
  angular->def_pt.x = 8.0;
  angular->def_pt.y = 9.0;  // radius 5
  // A vertical line dimensioned in a UCS turned 58 degrees: its text runs down the drawing's page.
  dwg_point_3d p1{20.0, 0.0, 0.0}, p2{20.0, 10.0, 0.0}, line{22.0, 0.0, 0.0};
  const double ucsAngle = -58.0 * kPi / 180.0;
  Dwg_Entity_DIMENSION_LINEAR* linear = dwg_add_DIMENSION_LINEAR(hdr, &p1, &p2, &line, kPi / 2.0);
  REQUIRE(linear != nullptr);
  linear->horiz_dir = -ucsAngle;
  REQUIRE(dwg_write_file(p.c_str(), nd) == 0);
  dwg_free(nd);
  std::free(nd);

  AppCommandState in;
  std::vector<std::string> log;
  REQUIRE(ImportDwgFile(in, p.c_str(), log));
  REQUIRE(in.drawing.cadAnnotations.size() == 2);
  const double ox = in.drawing.worldDocumentOriginX, oy = in.drawing.worldDocumentOriginY;
  const CadAnnotation& ang = in.drawing.cadAnnotations[0];
  REQUIRE(ang.kind == CadAnnotation::Kind::DimAngular);
  CHECK(ang.dimAngVertexX + ox == Catch::Approx(5.0));
  CHECK(ang.dimAngVertexY + oy == Catch::Approx(5.0));
  CHECK(ang.dimSignedOffset == Catch::Approx(5.0));
  CHECK(ang.dimExt1X + ox == Catch::Approx(8.0));   // the line stops short of the arc
  CHECK(ang.dimExt2Y + oy == Catch::Approx(10.0));  // the line crosses the arc
  CHECK(std::cos(in.drawing.cadAnnotations[1].rotationRad + kPi / 2.0) == Catch::Approx(1.0));

  const auto again = (dir.path / "again.dwg").string();
  REQUIRE(ExportDwgFile(in, again.c_str(), log));
  AppCommandState back;
  REQUIRE(ImportDwgFile(back, again.c_str(), log));
  bool turned = false;
  for (const CadAnnotation& a : back.drawing.cadAnnotations)
    if (a.kind == CadAnnotation::Kind::DimLinear) turned = std::cos(a.rotationRad + kPi / 2.0) > 0.999;
  CHECK(turned);
}
