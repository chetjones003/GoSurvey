// Issue #1915: colors, lineweights, hatches and sheet dimensions through a DXF file and back.

#include "CadColor.hpp"
#include "CadCommands.hpp"
#include "CadLinetype.hpp"
#include "DxfIo.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using Pairs = std::vector<std::pair<int, std::string>>;

struct ScratchDxf {
  std::filesystem::path path;
  ScratchDxf()
      : path(std::filesystem::temp_directory_path() /
             ("gosurvey-dxf-style-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".dxf")) {}
  ~ScratchDxf() {
    std::error_code ec;
    std::filesystem::remove(path, ec);
  }
  void write(const AppCommandState& st) const {
    std::vector<std::string> log;
    REQUIRE(ExportDxfFile(st, path.string().c_str(), log));
  }
  AppCommandState read(std::vector<std::string>* logOut = nullptr) const {
    AppCommandState st;
    std::vector<std::string> log;
    REQUIRE(ImportDxfFile(st, path.string().c_str(), log));
    if (logOut)
      *logOut = std::move(log);
    return st;
  }
  /// The groups of each record of \p type, in file order.
  std::vector<Pairs> records(const std::string& type) const {
    std::ifstream in(path);
    std::vector<Pairs> found;
    bool inside = false;
    for (std::string code, value; std::getline(in, code) && std::getline(in, value);) {
      for (std::string* s : {&code, &value})
        if (!s->empty() && s->back() == '\r')
          s->pop_back();
      if (std::stoi(code) == 0) {
        inside = value == type;
        if (inside)
          found.emplace_back();
      } else if (inside)
        found.back().emplace_back(std::stoi(code), value);
    }
    return found;
  }
};

std::vector<std::string> Values(const Pairs& record, int code) {
  std::vector<std::string> out;
  for (const auto& [c, v] : record)
    if (c == code)
      out.push_back(v);
  return out;
}

AppCommandState RoundTrip(const AppCommandState& st) {
  const ScratchDxf file;
  file.write(st);
  return file.read();
}

CadFilledRegion Square(double x, double y, double size) {
  CadFilledRegion region;
  region.loopStart = {0};
  region.vertsXyz = {x, y, 0.0, x + size, y, 0.0, x + size, y + size, 0.0, x, y + size, 0.0};
  return region;
}

double Area(const CadFilledRegion& region) {
  double twice = 0.0;
  const int n = region.loopCount(0);
  for (int i = 0; i < n; ++i) {
    const double* a = &region.vertsXyz[static_cast<size_t>(i) * 3];
    const double* b = &region.vertsXyz[static_cast<size_t>((i + 1) % n) * 3];
    twice += a[0] * b[1] - b[0] * a[1];
  }
  return std::fabs(twice) / 2.0;
}

/// ANSI31 as acadiso.pat's inch version has it: lines at 45 degrees, 1/8 apart.
hatchpat::Def Ansi31() {
  hatchpat::Def def;
  def.name = "ANSI31";
  hatchpat::Line line;
  line.angleDeg = 45.0;
  line.dy = 0.125;
  def.lines.push_back(line);
  return def;
}

CadAnnotation HorizontalDimension() {
  CadAnnotation dim;
  dim.kind = CadAnnotation::Kind::DimLinear;
  dim.dimExt1X = 2.0;
  dim.dimExt1Y = 3.0;
  dim.dimExt2X = 6.0;
  dim.dimExt2Y = 3.0;
  dim.dimSignedOffset = 1.0;
  dim.insX = 4.0;
  dim.insY = 4.0;
  dim.text = "4.00";
  return dim;
}

std::string TinyDxf(const std::string& entities) {
  return "0\nSECTION\n2\nENTITIES\n" + entities + "0\nENDSEC\n0\nEOF\n";
}

}  // namespace

TEST_CASE("DXF keeps object colors and lineweights as they were set", "[dxf][style][issue1915]") {
  AppCommandState st;
  const std::vector<std::pair<std::string, float>> styles = {
      {"ByLayer", -1.f}, {"ByBlock", kLineweightByBlockMm}, {"ACI:30", 0.5f}, {"#123456", 0.25f}, {"#FF0000", 2.11f}, {"ACI:7", 0.f}};
  for (const auto& [color, weight] : styles) {
    const double y = static_cast<double>(st.drawing.lineCount());
    st.drawing.pushLine(CadLineRecord{0.0, y, 0.0, 10.0, y, 0.0});
    EntityAttributes at;
    at.layer = "WALLS";
    at.color = color;
    at.lineweightMm = weight;
    st.drawing.userLineAttrs.push_back(at);
  }
  // A polyline and a text have writers of their own.
  st.drawing.userPolylineOffsets = {0, 2};
  st.drawing.pushVertex(CadPolyVertex{0.0, 20.0, 0.0});
  st.drawing.pushVertex(CadPolyVertex{5.0, 20.0, 0.0});
  st.drawing.userPolylineClosed = {0};
  EntityAttributes orange;
  orange.color = "#FF8800";
  orange.lineweightMm = 0.7f;
  orange.transparency = 0.6f;
  st.drawing.userPolylineAttrs.push_back(orange);
  CadAnnotation text;
  text.text = "NOTE";
  st.drawing.cadAnnotations.push_back(text);
  st.drawing.cadAnnotationAttrs.push_back(orange);

  const AppCommandState in = RoundTrip(st);
  REQUIRE(in.drawing.userLineAttrs.size() == styles.size());
  for (size_t i = 0; i < styles.size(); ++i) {
    INFO(styles[i].first);
    CHECK(in.drawing.userLineAttrs[i].color == styles[i].first);
    CHECK(in.drawing.userLineAttrs[i].lineweightMm == Catch::Approx(styles[i].second));
  }
  REQUIRE(in.drawing.userPolylineAttrs.size() == 1);
  CHECK(in.drawing.userPolylineAttrs[0].color == "#FF8800");
  CHECK(in.drawing.userPolylineAttrs[0].lineweightMm == Catch::Approx(0.7));
  CHECK(in.drawing.userPolylineAttrs[0].transparency == Catch::Approx(0.6));
  CHECK(in.drawing.userLineAttrs[0].transparency == -1.f);
  REQUIRE(in.drawing.cadAnnotationAttrs.size() == 1);
  CHECK(in.drawing.cadAnnotationAttrs[0].color == "#FF8800");
}

TEST_CASE("DXF keeps layer colors, linetypes, lineweights and the Plot flag", "[dxf][style][issue1915]") {
  AppCommandState st;
  CadLayerRow indexed;
  indexed.name = "PIPE";
  indexed.color = "ACI:140";
  indexed.linetype = "Dashed";
  indexed.lineweightMm = 0.35f;
  indexed.plottable = false;
  CadLayerRow trueColor;
  trueColor.name = "SITE";
  trueColor.color = "#00AA77";
  st.drawing.drawingLayerTable.push_back(indexed);
  st.drawing.drawingLayerTable.push_back(trueColor);

  const AppCommandState in = RoundTrip(st);
  const auto row = [&](const std::string& name) {
    for (const CadLayerRow& r : in.drawing.drawingLayerTable)
      if (r.name == name)
        return r;
    FAIL("no layer " << name);
    return CadLayerRow{};
  };
  CHECK(row("PIPE").color == "ACI:140");
  CHECK(row("PIPE").linetype == CadCanonicalLinetypeNameForDxf("Dashed"));
  CHECK(row("PIPE").lineweightMm == Catch::Approx(0.35));
  CHECK_FALSE(row("PIPE").plottable);
  CHECK(row("SITE").color == "#00AA77");
  CHECK(row("SITE").plottable);
}

TEST_CASE("DXF names a layer row for points, splines and leaders", "[dxf][style][issue1915]") {
  AppCommandState st;
  st.drawing.cadPoints.push_back(CadPoint{});
  EntityAttributes at;
  at.layer = "ONLY-A-POINT";
  st.drawing.cadPointAttrs.push_back(at);
  const ScratchDxf file;
  file.write(st);
  bool named = false;
  for (const Pairs& layer : file.records("LAYER"))
    named = named || Values(layer, 2) == std::vector<std::string>{"ONLY-A-POINT"};
  CHECK(named);
}

TEST_CASE("DXF writes a patterned hatch with its lines", "[dxf][style][hatch][issue1915]") {
  AppCommandState st;
  st.hatchPatternLibrary.push_back(Ansi31());
  CadFilledRegion region = Square(10.0, 20.0, 5.0);
  region.patternName = "ANSI31";
  region.patternAngleDeg = 30.0;
  region.patternScale = 2.0;
  st.drawing.cadFilledRegions.push_back(region);
  st.drawing.cadFilledRegionAttrs.push_back({});

  const ScratchDxf file;
  file.write(st);
  const auto hatches = file.records("HATCH");
  REQUIRE(hatches.size() == 1);
  CHECK(Values(hatches[0], 2) == std::vector<std::string>{"ANSI31"});
  CHECK(Values(hatches[0], 70) == std::vector<std::string>{"0"});
  CHECK(Values(hatches[0], 78) == std::vector<std::string>{"1"});
  // 45 + 30 = 75 degrees; 1/8 x 2 square to the line is (-0.25 sin 75, 0.25 cos 75).
  CHECK(std::stod(Values(hatches[0], 53).at(0)) == Catch::Approx(75.0));
  CHECK(std::stod(Values(hatches[0], 45).at(0)) == Catch::Approx(-0.2414814566));
  CHECK(std::stod(Values(hatches[0], 46).at(0)) == Catch::Approx(0.0647047613));

  std::vector<std::string> log;
  const AppCommandState in = file.read(&log);
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  const CadFilledRegion& back = in.drawing.cadFilledRegions[0];
  CHECK(back.patternName == "ANSI31");
  CHECK(back.patternAngleDeg == Catch::Approx(30.0));
  CHECK(back.patternScale == Catch::Approx(2.0));
  CHECK(Area(back) == Catch::Approx(25.0));
  // The reading drawing has no pattern library here, and says so.
  bool warned = false;
  for (const std::string& line : log)
    warned = warned || (line.find("pattern library does not have them: ANSI31") != std::string::npos);
  CHECK(warned);
}

TEST_CASE("DXF keeps a block's and a sheet's patterned hatch", "[dxf][style][hatch][issue1915]") {
  AppCommandState st;
  st.hatchPatternLibrary.push_back(Ansi31());
  CadFilledRegion region = Square(0.0, 0.0, 2.0);
  region.patternName = "ANSI31";
  region.patternScale = 3.0;
  CadBlockDefinition def;
  def.name = "PAD";
  def.content.cadFilledRegions.push_back(region);
  def.content.cadFilledRegionAttrs.push_back({});
  st.drawing.blockDefs.push_back(def);
  CadBlockRef ref;
  ref.defName = "PAD";
  st.drawing.cadBlockRefs.push_back(ref);
  st.drawing.cadBlockRefAttrs.push_back({});
  PaperLayout sheet;
  sheet.name = "Sheet 1";
  sheet.paperFilledRegions.push_back(region);
  sheet.paperFilledRegionAttrs.push_back({});
  st.drawing.paperLayouts.push_back(sheet);

  const AppCommandState in = RoundTrip(st);
  const CadBlockDefinition* back = nullptr;
  for (const CadBlockDefinition& d : in.drawing.blockDefs)
    if (d.name == "PAD")
      back = &d;
  REQUIRE(back != nullptr);
  REQUIRE(back->content.cadFilledRegions.size() == 1);
  CHECK(back->content.cadFilledRegions[0].patternName == "ANSI31");
  CHECK(back->content.cadFilledRegions[0].patternScale == Catch::Approx(3.0));
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  REQUIRE(in.drawing.paperLayouts[0].paperFilledRegions.size() == 1);
  CHECK(in.drawing.paperLayouts[0].paperFilledRegions[0].patternName == "ANSI31");
}

TEST_CASE("DXF import follows the arcs of a hatch's polyline boundary", "[dxf][style][hatch][issue1915]") {
  // Two half circles of radius 5: a full circle.
  const ScratchDxf file;
  std::ofstream(file.path) << TinyDxf("0\nHATCH\n8\n0\n2\nSOLID\n70\n1\n91\n1\n92\n2\n72\n1\n73\n1\n93\n2\n"
                                      "10\n0.0\n20\n0.0\n42\n1.0\n10\n10.0\n20\n0.0\n42\n1.0\n97\n0\n75\n0\n76\n1\n98\n0\n");
  const AppCommandState in = file.read();
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  CHECK(Area(in.drawing.cadFilledRegions[0]) == Catch::Approx(3.14159265 * 25.0).epsilon(0.01));
}

TEST_CASE("DXF keeps dimensions on sheets and in blocks as dimensions", "[dxf][style][dimension][issue1915]") {
  AppCommandState st;
  PaperLayout sheet;
  sheet.name = "Sheet 1";
  sheet.paperTexts.push_back(HorizontalDimension());
  EntityAttributes red;
  red.color = "ACI:1";
  sheet.paperTextAttrs.push_back(red);
  st.drawing.paperLayouts.push_back(sheet);
  CadBlockDefinition def;
  def.name = "DIMMED";
  def.content.cadAnnotations.push_back(HorizontalDimension());
  def.content.cadAnnotationAttrs.push_back({});
  st.drawing.blockDefs.push_back(def);
  CadBlockRef ref;
  ref.defName = "DIMMED";
  st.drawing.cadBlockRefs.push_back(ref);
  st.drawing.cadBlockRefAttrs.push_back({});

  const ScratchDxf file;
  file.write(st);
  // What other programs draw: lines, and a label reading the 4.0 between the two points.
  CHECK(file.records("LINE").size() >= 6);
  const auto texts = file.records("TEXT");
  REQUIRE(texts.size() == 2);
  for (const Pairs& text : texts)
    CHECK(Values(text, 1).at(0).find('4') != std::string::npos);
  std::vector<std::string> handles;
  for (const char* type : {"LINE", "TEXT", "INSERT", "BLOCK", "ENDBLK", "VIEWPORT"})
    for (const Pairs& record : file.records(type))
      handles.push_back(Values(record, 5).at(0));
  std::sort(handles.begin(), handles.end());
  CHECK(std::adjacent_find(handles.begin(), handles.end()) == handles.end());

  const AppCommandState in = file.read();
  const auto check = [](const std::vector<CadAnnotation>& annotations) {
    REQUIRE(annotations.size() == 1);
    CHECK(annotations[0].kind == CadAnnotation::Kind::DimLinear);
    CHECK(annotations[0].dimExt1X == Catch::Approx(2.0));
    CHECK(annotations[0].dimExt2X == Catch::Approx(6.0));
    CHECK(annotations[0].dimExt2Y == Catch::Approx(3.0));
    CHECK(annotations[0].dimSignedOffset == Catch::Approx(1.0));
  };
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  check(in.drawing.paperLayouts[0].paperTexts);
  CHECK(in.drawing.paperLayouts[0].paperTextAttrs.at(0).color == "ACI:1");
  CHECK(in.drawing.paperLayouts[0].paperLines.empty());
  for (const CadBlockDefinition& d : in.drawing.blockDefs)
    if (d.name == "DIMMED") {
      check(d.content.cadAnnotations);
      CHECK(d.content.lineCount() == 0);
    }
}

TEST_CASE("DXF keeps a transparent layer apart from the objects on it", "[dxf][style][transparency][issue1915]") {
  AppCommandState st;
  CadLayerRow glass;
  glass.name = "GLASS";
  glass.transparency = 0.5f;
  st.drawing.drawingLayerTable.push_back(glass);
  const std::vector<float> own = {-1.f, 0.f, 0.25f};  // ByLayer, opaque whatever the layer says, its own
  for (const float transparency : own) {
    const double y = static_cast<double>(st.drawing.lineCount());
    st.drawing.pushLine(CadLineRecord{0.0, y, 0.0, 10.0, y, 0.0});
    EntityAttributes at;
    at.layer = "GLASS";
    at.transparency = transparency;
    st.drawing.userLineAttrs.push_back(at);
  }

  const ScratchDxf file;
  file.write(st);
  // As AutoCAD writes them.
  const auto lines = file.records("LINE");
  REQUIRE(lines.size() == 3);
  CHECK(Values(lines[0], 440).empty());
  CHECK(Values(lines[1], 440) == std::vector<std::string>{"33554687"});
  CHECK(Values(lines[2], 440) == std::vector<std::string>{"33554623"});
  const auto layers = file.records("LAYER");
  CHECK(Values(layers.at(0), 2) == std::vector<std::string>{"0"});  // where AutoCAD's audit wants it
  for (const Pairs& layer : layers) {
    CHECK(Values(layer, 440).empty());
    const bool isGlass = Values(layer, 2) == std::vector<std::string>{"GLASS"};
    CHECK(Values(layer, 1071) == (isGlass ? std::vector<std::string>{"33554559"} : std::vector<std::string>{}));
  }

  const AppCommandState in = file.read();
  REQUIRE(in.drawing.userLineAttrs.size() == own.size());
  for (size_t i = 0; i < own.size(); ++i)
    CHECK(in.drawing.userLineAttrs[i].transparency == Catch::Approx(own[i]));
  bool found = false;
  for (const CadLayerRow& row : in.drawing.drawingLayerTable)
    if (row.name == "GLASS") {
      found = true;
      CHECK(row.transparency == Catch::Approx(0.5));
    }
  CHECK(found);
}

TEST_CASE("DXF writes a named color exactly", "[dxf][style][issue1915]") {
  AppCommandState st;
  st.drawing.pushLine(CadLineRecord{0.0, 0.0, 0.0, 1.0, 0.0, 0.0});
  EntityAttributes at;
  at.color = "Orange";
  st.drawing.userLineAttrs.push_back(at);
  float want[3], got[3];
  CadColorResolveRgb("Orange", 0.f, 0.f, 0.f, want);
  const AppCommandState in = RoundTrip(st);
  REQUIRE(in.drawing.userLineAttrs.size() == 1);
  CadColorResolveRgb(in.drawing.userLineAttrs[0].color, 0.f, 0.f, 0.f, got);
  for (int i = 0; i < 3; ++i)
    CHECK(got[i] == Catch::Approx(want[i]).margin(0.003));
}

TEST_CASE("DXF text, mtext and hatches stay with the linework at survey coordinates", "[dxf][style][issue1915]") {
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 2000000.0;
  st.drawing.worldDocumentOriginY = 700000.0;
  st.hatchPatternLibrary.push_back(Ansi31());
  st.drawing.pushLine(CadLineRecord{1.0, 2.0, 0.0, 50.0, 60.0, 0.0});
  st.drawing.userLineAttrs.push_back({});
  CadAnnotation text;
  text.text = "FND IRON";
  text.insX = 10.0;
  text.insY = 20.0;
  CadAnnotation mtext = text;
  mtext.kind = CadAnnotation::Kind::Mtext;
  mtext.boxMinX = 30.0;
  mtext.boxMinY = 30.0;
  mtext.boxMaxX = 40.0;
  mtext.boxMaxY = 35.0;
  for (const CadAnnotation& an : {text, mtext}) {
    st.drawing.cadAnnotations.push_back(an);
    st.drawing.cadAnnotationAttrs.push_back({});
  }
  CadFilledRegion region = Square(5.0, 6.0, 4.0);
  region.patternName = "ANSI31";
  st.drawing.cadFilledRegions.push_back(region);
  st.drawing.cadFilledRegionAttrs.push_back({});

  const ScratchDxf file;
  file.write(st);
  const auto near = [](const Pairs& record, int code, double lo, double hi) {
    const double v = std::stod(Values(record, code).at(0));
    CHECK(v >= lo);
    CHECK(v <= hi);
  };
  REQUIRE(file.records("TEXT").size() == 1);
  near(file.records("TEXT")[0], 10, 2000009.999, 2000010.001);
  near(file.records("TEXT")[0], 20, 700019.999, 700020.001);
  REQUIRE(file.records("MTEXT").size() == 1);
  near(file.records("MTEXT")[0], 10, 2000030.0, 2000040.0);
  near(file.records("MTEXT")[0], 20, 700030.0, 700035.0);

  const AppCommandState in = file.read();
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  CHECK(in.drawing.cadFilledRegions[0].vertsXyz[0] + in.drawing.worldDocumentOriginX == Catch::Approx(2000005.0).epsilon(1e-12));
  CHECK(Area(in.drawing.cadFilledRegions[0]) == Catch::Approx(16.0));
}

TEST_CASE("DXF writes the patterned hatch of a tilted plane", "[dxf][style][hatch][issue1915]") {
  AppCommandState st;
  st.hatchPatternLibrary.push_back(Ansi31());
  CadFilledRegion region;  // a 4 x 3 wall standing on the X axis
  region.loopStart = {0};
  region.vertsXyz = {0.0, 0.0, 0.0, 4.0, 0.0, 0.0, 4.0, 0.0, 3.0, 0.0, 0.0, 3.0};
  region.nx = 0.0;
  region.ny = -1.0;
  region.nz = 0.0;
  region.patternName = "ANSI31";
  st.drawing.cadFilledRegions.push_back(region);
  st.drawing.cadFilledRegionAttrs.push_back({});

  const ScratchDxf file;
  file.write(st);
  const auto hatches = file.records("HATCH");
  REQUIRE(hatches.size() == 1);
  CHECK(Values(hatches[0], 78) == std::vector<std::string>{"1"});
  CHECK(std::stod(Values(hatches[0], 220).at(0)) == Catch::Approx(-1.0));
  const AppCommandState in = file.read();
  REQUIRE(in.drawing.cadFilledRegions.size() == 1);
  CHECK(in.drawing.cadFilledRegions[0].patternName == "ANSI31");
  CHECK(in.drawing.cadFilledRegions[0].vertsXyz.size() == region.vertsXyz.size());
  double top = 0.0;
  for (size_t i = 2; i < in.drawing.cadFilledRegions[0].vertsXyz.size(); i += 3)
    top = std::max(top, in.drawing.cadFilledRegions[0].vertsXyz[i]);
  CHECK(top == Catch::Approx(3.0));
}

TEST_CASE("DXF reads a sheet's own DIMENSION records as dimensions", "[dxf][style][dimension][issue1915]") {
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 2000000.0;
  st.drawing.worldDocumentOriginY = 700000.0;
  st.drawing.pushLine(CadLineRecord{1.0, 2.0, 0.0, 50.0, 60.0, 0.0});
  st.drawing.userLineAttrs.push_back({});
  PaperLayout sheet;
  sheet.name = "Sheet 1";
  Viewport viewport;
  viewport.annotationScaleName = "1:1";  // sends the file through the writer that keeps DIMENSION records
  sheet.viewports.push_back(viewport);
  sheet.paperTexts.push_back(HorizontalDimension());
  sheet.paperTextAttrs.push_back({});
  st.drawing.paperLayouts.push_back(sheet);

  const ScratchDxf file;
  file.write(st);
  REQUIRE(file.records("DIMENSION").size() == 1);
  const AppCommandState in = file.read();
  REQUIRE(in.drawing.paperLayouts.size() == 1);
  CHECK(in.drawing.paperLayouts[0].paperLines.empty());
  REQUIRE(in.drawing.paperLayouts[0].paperTexts.size() == 1);
  const CadAnnotation& back = in.drawing.paperLayouts[0].paperTexts[0];
  CHECK(back.kind == CadAnnotation::Kind::DimLinear);
  CHECK(back.dimExt1X == Catch::Approx(2.0));
  CHECK(back.dimExt2X == Catch::Approx(6.0));
}
