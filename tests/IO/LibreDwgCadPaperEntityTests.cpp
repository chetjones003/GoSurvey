#include "LibreDwgCadTestFixtures.hpp"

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
         {"LINE", "CIRCLE", "ARC", "ELLIPSE", "LWPOLYLINE", "TEXT", "MTEXT"}) {
      INFO(owner << " " << type);
      CHECK(std::count(ents.begin(), ents.end(), std::make_pair(std::string(type), owner)) == 1);
    }
    // The sheet's own viewport and the one on it.
    CHECK(std::count(ents.begin(), ents.end(), std::make_pair(std::string("VIEWPORT"), owner)) == 2);
  }
  CHECK(ents.size() == 18);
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
  CHECK_FALSE(LogContains(log, "unsupported block member(s)"));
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

  // A solid HATCH inside a block is read into it; a SPLINE is not, and import must say so.
  const auto [titleBlock, endBlock] = DxfBlockDefinitionRange(text, "TitleBlock");
  REQUIRE(titleBlock != std::string::npos);
  REQUIRE(endBlock != std::string::npos);
  CHECK(text.substr(titleBlock, endBlock - titleBlock).find("\r\nCIRCLE\r\n") != std::string::npos);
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
  CHECK(LogContains(log, "block definition 'TitleBlock' skipped 1 unsupported entity/entities (SPLINE × 1)"));
  REQUIRE(imported.drawing.blockDefs.size() == 1);
  const CadBlockContent& importedContent = imported.drawing.blockDefs[0].content;
  // The block's tilted circle comes back in its own plane, measured from the block's base point at 1, 2 (issue #1908).
  REQUIRE(importedContent.circleCount() == 1);
  const CadCircleRecord was = st.drawing.blockDefs[0].content.circle(0), now = importedContent.circle(0);
  CHECK(std::fabs(now.cx - (was.cx - 1.0)) + std::fabs(now.cy - (was.cy - 2.0)) + std::fabs(now.cz - was.cz) + std::fabs(now.r - was.r) < 1e-7);
  REQUIRE(importedContent.userCircleNormals.size() == 3);
  CHECK(std::fabs(importedContent.userCircleNormals[1] - 1.0) < 1e-9);
  REQUIRE(importedContent.cadFilledRegions.size() == 1);
  CHECK(importedContent.cadFilledRegions[0].loopCount(0) == 4);
  CHECK(importedContent.cadFilledRegionAttrs.size() == 1);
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
  st.drawing.modelUnitsPerPlottedInch = 50.f;  // neither the model's scale nor its origin moves a sheet's dimension
  st.drawing.worldDocumentOriginX = 1000.0;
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
    CHECK(a.insX == Catch::Approx(6.0).margin(1e-3));
    CHECK(a.insY == Catch::Approx(4.15).margin(0.15));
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
  return std::string(GOSURVEY_SAMPLES_DIR) + "/../resources/icons/app.png";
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
  REQUIRE(CadDimReadableTextRotation(3.14159265358979323846) == Catch::Approx(0.f));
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

// What AutoCAD needs to show a sheet, checked in the file itself: GoSurvey's own reader forgives all of it.
TEST_CASE("A sheet's DWG opens on the sheet in AutoCAD, with its fills, notes and leaders showing",
          "[dwg][libredwg][paperspace]") {
  ScratchDir dir("dwg-sheet-acad");
  const auto p = (dir.path / "sheet.dwg").string();
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 5.f;
  CadLayerRow frames;
  frames.name = "Frames";
  frames.plottable = false;
  st.drawing.drawingLayerTable.push_back(frames);
  PaperLayout sheet;
  sheet.name = "S1";
  sheet.portraitWidthIn = 11.f;
  sheet.portraitHeightIn = 17.f;
  sheet.landscape = true;
  sheet.presetIdx = -1;
  Viewport view;
  view.paperXIn = view.paperYIn = 1.0;
  view.paperWIn = 10.0;
  view.paperHIn = 8.0;
  sheet.viewports = {view};
  sheet.paperFilledRegions = {SquareHatchRegion(1.f, 1.f, 2.f)};
  sheet.paperFilledRegionAttrs.resize(1);
  CadMultileader leader;
  leader.pathXyz = {1.0, 5.0, 0.0, 3.0, 5.0, 0.0};
  leader.annotative = true;
  leader.labelWidthWorld = 2.0;
  leader.labelHeightWorld = 0.1;
  leader.label.kind = CadAnnotation::Kind::Mtext;
  leader.label.text = "SEE NOTE 4";
  leader.label.insX = 3.15;
  leader.label.insY = 5.05;
  sheet.paperMultileaders = {leader};
  sheet.paperMultileaderAttrs.resize(1);
  CadAnnotation note;
  note.kind = CadAnnotation::Kind::Mtext;
  note.annotative = true;
  note.text = "[[list=number]]FIRST[[/list]]";
  note.plottedHeightInches = 0.1;
  note.insX = note.boxMinX = 12.0;
  note.insY = note.boxMaxY = 9.0;
  note.boxMaxX = 15.0;
  note.boxMinY = 8.0;
  sheet.paperTexts = {note};
  sheet.paperTextAttrs.resize(1);
  CadTable table;
  table.nativeDwgTable = true;
  table.cols = 1;
  table.width = 2.0;
  table.height = 1.0;
  table.insX = 12.0;
  table.insY = 3.0;
  table.cells = {"A", "B"};
  table.cellTextHeightsInches = {0.15, 0.1};
  table.cellAlignments = {5, 0};
  sheet.paperTables = {table};
  sheet.paperTableAttrs.resize(1);
  st.drawing.paperLayouts = {sheet};
  std::vector<std::string> log;
  REQUIRE(ExportLibreCadFile(st, p.c_str(), log, /*asDxf=*/false));

  Dwg_Data dwg{};
  REQUIRE(dwg_read_file(p.c_str(), &dwg) < DWG_ERR_CRITICAL);
  std::vector<const Dwg_Entity_VIEWPORT*> views;
  int fills = 0, leaders = 0, notes = 0;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object& o = dwg.object[i];
    if (o.fixedtype == DWG_TYPE_VIEWPORT) views.push_back(o.tio.entity->tio.VIEWPORT);
    if (o.fixedtype == DWG_TYPE_HATCH) {
      ++fills;
      CHECK(o.tio.entity->tio.HATCH->is_solid_fill == 1);
    }
    if (o.fixedtype == DWG_TYPE_MULTILEADER) {
      ++leaders;
      const Dwg_Entity_MULTILEADER& m = *o.tio.entity->tio.MULTILEADER;
      CHECK(m.is_annotative == 0);
      CHECK(m.ctx.base_vert.y == 1.0);  // the text faces the reader
      REQUIRE(m.ctx.num_leaders == 1);
      CHECK(m.ctx.leaders[0].has_lastleaderlinepoint == 1);
      CHECK(m.ctx.leaders[0].lastleaderlinepoint.x == 3.0);
      CHECK(m.ctx.leaders[0].dogleg_length == Catch::Approx(0.1));
    }
    if (o.fixedtype == DWG_TYPE_MTEXT && o.tio.entity->tio.MTEXT->text_height == 0.1 &&
        o.tio.entity->tio.MTEXT->ins_pt.x == 12.0) {
      ++notes;
      CHECK(o.tio.entity->tio.MTEXT->is_not_annotative == 1);
    }
  }
  REQUIRE(views.size() == 2);
  CHECK(views[0]->center.x == Catch::Approx(8.5));  // the sheet itself comes first
  CHECK(views[0]->center.y == Catch::Approx(5.5));
  CHECK(views[0]->VIEWSIZE >= 11.0);
  CHECK(fills == 1);
  CHECK(leaders == 1);
  CHECK(notes == 1);
  dwg_free(&dwg);

  AppCommandState in;
  REQUIRE(ImportLibreCadFile(in, p.c_str(), log, /*asDxf=*/false));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  const PaperLayout& back = in.drawing.paperLayouts[0];
  for (const CadLayerRow& row : in.drawing.drawingLayerTable)
    CHECK(row.plottable == (row.name != "Frames"));
  CHECK(back.viewports.size() == 1);  // the sheet's own viewport is not one of the user's
  REQUIRE(back.paperMultileaders.size() == 1);
  const std::vector<double>& path = back.paperMultileaders[0].pathXyz;  // with the landing the file gives it
  REQUIRE(path.size() == leader.pathXyz.size() + 3);
  CHECK(std::equal(leader.pathXyz.begin(), leader.pathXyz.end(), path.begin()));
  REQUIRE(back.paperTables.size() == 1);
  REQUIRE(back.paperTables[0].cellTextHeightsInches.size() == 2);
  CHECK(back.paperTables[0].cellAlignments == std::vector<int>{5, 0});
  CHECK(back.paperTables[0].cellTextHeightsInches[0] / back.paperTables[0].cellTextHeightsInches[1] ==
        Catch::Approx(1.5));
}
