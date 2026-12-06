// Issue #1003 — Import supported LandXML data (REQ-506, sub-issue of #802).
//
// The importer reads what REQ-448's exporter writes, so the round-trip tests export a drawing to a
// real file and import that file into an empty drawing. Other tests write small LandXML documents by
// hand to cover units, point-number conflicts, skipped items and unreadable files.
#include <catch2/catch_test_macros.hpp>

#include "CadCommands.hpp"
#include "io/src/LandXmlIo.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// A scratch folder removed when the test ends.
struct ScratchDir {
  fs::path path;
  explicit ScratchDir(const char* name) {
    path = fs::temp_directory_path() / (std::string("gosurvey-landxml-import-") + name);
    fs::remove_all(path);
    fs::create_directories(path);
  }
  ~ScratchDir() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }
};

bool LogMentions(const std::vector<std::string>& log, const std::string& text) {
  for (const std::string& line : log)
    if (line.find(text) != std::string::npos) return true;
  return false;
}

void WriteText(const fs::path& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary);
  out << text;
}

SurveyPoint MakePoint(int id, double easting, double northing, double elevation, const char* description = "") {
  SurveyPoint point;
  point.id = id;
  point.easting = easting;
  point.northing = northing;
  point.elevation = elevation;
  point.description = description;
  return point;
}

/// A built two-triangle TIN: a unit square at x,y in [0,1], z = 10, 11, 12, 13.
CadSurface MakeSquareSurface(const char* name) {
  auto tin = std::make_shared<CadTin>();
  tin->vertsXyz = {0, 0, 10, 1, 0, 11, 1, 1, 12, 0, 1, 13};
  tin->indices = {0, 1, 2, 0, 2, 3};
  CadSurface surface;
  surface.name = name;
  surface.tin = tin;
  return surface;
}

/// A feature line appended the way the FEATURELINE command stores it.
void AddFeatureLine(AppCommandState& st, const std::vector<double>& xyz, bool closed, const char* name,
                    const char* description = "") {
  if (st.drawing.featureLineOffsets.empty()) st.drawing.featureLineOffsets.push_back(0);
  const int vertices = static_cast<int>(xyz.size() / 3);
  st.drawing.featureLineVerts.insert(st.drawing.featureLineVerts.end(), xyz.begin(), xyz.end());
  st.drawing.featureLineElevPt.insert(st.drawing.featureLineElevPt.end(), static_cast<size_t>(vertices), uint8_t{0});
  st.drawing.featureLineOffsets.push_back(st.drawing.featureLineOffsets.back() + vertices);
  st.drawing.featureLineClosed.push_back(closed ? 1 : 0);
  CadFeatureLineInfo info;
  info.name = name;
  info.description = description;
  st.drawing.featureLineInfo.push_back(info);
}

/// Feature line \p index as its stored local vertices (x,y,z triples).
std::vector<double> FeatureVerts(const AppCommandState& st, size_t index) {
  const int first = st.drawing.featureLineOffsets[index], last = st.drawing.featureLineOffsets[index + 1];
  return std::vector<double>(st.drawing.featureLineVerts.begin() + first * 3, st.drawing.featureLineVerts.begin() + last * 3);
}

/// Imports \p text (written to \p dir/\p name) into \p st and returns the import result.
bool ImportText(AppCommandState& st, const ScratchDir& dir, const char* name, const std::string& text,
                std::vector<std::string>& log) {
  const fs::path file = dir.path / name;
  WriteText(file, text);
  return ImportLandXmlFile(st, file.u8string().c_str(), log);
}

const char* kHeader = R"(<?xml version="1.0" encoding="utf-8"?>
<LandXML xmlns="http://www.landxml.org/schema/LandXML-1.2" version="1.2">)";

}  // namespace

TEST_CASE("LandXML import restores points, a surface and feature lines from a REQ-448 export",
          "[landxml][issue1003][roundtrip]") {
  ScratchDir dir("roundtrip");
  AppCommandState source;
  source.drawing.worldDocumentOriginX = 2196000;
  source.drawing.worldDocumentOriginY = 1400000;
  source.drawing.drawingInsUnits = 6;  // meters
  // Survey points are stored local (world = local + origin), so these are local values.
  source.drawing.surveyPoints = {MakePoint(42, 0.125, 12.25, 98.125, "Control & <benchmark> \"north\""),
                         MakePoint(43, -5.5, 12.25, 98.125, "Tree")};
  source.drawing.surveyPoints[0].rawDescription = "CP1";
  source.drawing.cadSurfaces.push_back(MakeSquareSurface("Ground"));
  AddFeatureLine(source, {0, 0, 5, 10, 0, 6, 10, 10, 7}, false, "Top of curb", "Back & face");
  AddFeatureLine(source, {0, 0, 1, 4, 0, 2, 4, 3, 3}, true, "Pond rim");
  const fs::path exported = dir.path / "export.xml";
  std::vector<std::string> exportLog;
  REQUIRE(ExportLandXmlFile(source, exported.u8string().c_str(), exportLog));

  AppCommandState target;
  target.drawing.worldDocumentOriginX = 2196000;
  target.drawing.worldDocumentOriginY = 1400000;
  target.drawing.drawingInsUnits = 6;
  std::vector<std::string> log;
  REQUIRE(ImportLandXmlFile(target, exported.u8string().c_str(), log));

  REQUIRE(target.drawing.surveyPoints.size() == 2);
  CHECK(target.drawing.surveyPoints[0].id == 42);
  CHECK(target.drawing.surveyPoints[0].description == "Control & <benchmark> \"north\"");
  CHECK(target.drawing.surveyPoints[0].rawDescription == "CP1");
  CHECK(target.drawing.surveyPoints[0].easting == 0.125);
  CHECK(target.drawing.surveyPoints[0].northing == 12.25);
  CHECK(target.drawing.surveyPoints[0].elevation == 98.125);
  CHECK(target.drawing.surveyPoints[1].easting == -5.5);
  CHECK(target.pendingLandXmlConflictPoints.empty());

  REQUIRE(target.drawing.cadSurfaces.size() == 1);
  CHECK(target.drawing.cadSurfaces[0].name == "Ground");
  CHECK(target.drawing.cadSurfaces[0].importedFixedTin);
  REQUIRE(target.drawing.cadSurfaces[0].tin != nullptr);
  CHECK(target.drawing.cadSurfaces[0].tin->indices == source.drawing.cadSurfaces[0].tin->indices);

  REQUIRE(target.drawing.featureLineInfo.size() == 2);
  CHECK(target.drawing.featureLineInfo[0].name == "Top of curb");
  CHECK(target.drawing.featureLineInfo[0].description == "Back & face");
  CHECK(target.drawing.featureLineClosed[0] == 0);
  CHECK(FeatureVerts(target, 0) == FeatureVerts(source, 0));
  CHECK(target.drawing.featureLineInfo[1].name == "Pond rim");
  CHECK(target.drawing.featureLineClosed[1] == 1);
  CHECK(FeatureVerts(target, 1) == FeatureVerts(source, 1));
}

TEST_CASE("LandXML import keeps world coordinates exact far from the origin", "[landxml][issue1003][origin]") {
  ScratchDir dir("origin");
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 2196000.1;
  st.drawing.worldDocumentOriginY = 1400000.2;
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "origin.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"9\">1400000.7 2196000.3 55.5</CgPoint></CgPoints></LandXML>", log));
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  // The file holds world northing 1400000.7 and easting 2196000.3; the store keeps local = world - origin.
  CHECK(st.drawing.surveyPoints[0].northing == 1400000.7 - 1400000.2);
  CHECK(st.drawing.surveyPoints[0].easting == 2196000.3 - 2196000.1);
  CHECK(st.drawing.surveyPoints[0].elevation == 55.5);
}

TEST_CASE("LandXML import converts a US survey foot file into a meter drawing", "[landxml][issue1003][units]") {
  ScratchDir dir("units");
  AppCommandState st;
  st.drawing.drawingInsUnits = 6;  // meters
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "feet.xml", std::string(kHeader) +
      "<Units><Imperial linearUnit=\"USSurveyFoot\"/></Units>"
      "<CgPoints><CgPoint name=\"1\">1000 2000 100</CgPoint></CgPoints></LandXML>", log));
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  const double metersPerFoot = 1200.0 / 3937.0;
  CHECK(std::fabs(st.drawing.surveyPoints[0].northing - 1000.0 * metersPerFoot) < 1e-9);
  CHECK(std::fabs(st.drawing.surveyPoints[0].easting - 2000.0 * metersPerFoot) < 1e-9);
  CHECK(std::fabs(st.drawing.surveyPoints[0].elevation - 100.0 * metersPerFoot) < 1e-9);
}

TEST_CASE("LandXML import takes values as written for a unitless drawing and logs the unit",
          "[landxml][issue1003][units]") {
  ScratchDir dir("unitless");
  AppCommandState st;
  st.drawing.drawingInsUnits = 0;  // unitless; the default drawing is in feet
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "units.xml", std::string(kHeader) +
      "<Units><Metric linearUnit=\"meter\"/></Units>"
      "<CgPoints><CgPoint name=\"1\">3 4 5</CgPoint></CgPoints></LandXML>", log));
  CHECK(st.drawing.surveyPoints[0].northing == 3.0);
  CHECK(LogMentions(log, "unitless"));
}

TEST_CASE("LandXML import holds point numbers that already exist until the user answers",
          "[landxml][issue1003][conflict]") {
  ScratchDir dir("conflict");
  AppCommandState st;
  st.drawing.surveyPoints = {MakePoint(42, 1, 2, 3, "Existing")};
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "conflict.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"42\">20 10 30</CgPoint>"
      "<CgPoint name=\"44\">21 11 31</CgPoint></CgPoints></LandXML>", log));

  // The new number is written; the existing one is untouched and waits in the conflict list.
  REQUIRE(st.drawing.surveyPoints.size() == 2);
  CHECK(st.drawing.surveyPoints[0].description == "Existing");
  CHECK(st.drawing.surveyPoints[1].id == 44);
  REQUIRE(st.pendingLandXmlConflictPoints.size() == 1);
  CHECK(st.pendingLandXmlConflictPoints[0].id == 42);
  CHECK(st.pendingLandXmlConflictPoints[0].northing == 20.0);
  CHECK(LogMentions(log, "Overwrite or Offset"));

  // Overwrite replaces the existing point (the resolver the Qt question uses).
  std::vector<std::string> answerLog;
  ResolveConflictingWorldSurveyPoints(st, st.pendingLandXmlConflictPoints, true, 0, &answerLog);
  int count42 = 0;
  for (const SurveyPoint& point : st.drawing.surveyPoints)
    if (point.id == 42) {
      ++count42;
      CHECK(point.northing == 20.0);
    }
  CHECK(count42 == 1);

  // Offset keeps both by adding the offset to the imported number.
  AppCommandState offsetState;
  offsetState.drawing.surveyPoints = {MakePoint(42, 1, 2, 3, "Existing")};
  std::vector<std::string> offsetLog;
  REQUIRE(ImportText(offsetState, dir, "conflict2.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"42\">20 10 30</CgPoint></CgPoints></LandXML>", offsetLog));
  ResolveConflictingWorldSurveyPoints(offsetState, offsetState.pendingLandXmlConflictPoints, false, 100, &offsetLog);
  CHECK(offsetState.drawing.surveyPoints.size() == 2);
  CHECK(offsetState.drawing.surveyPoints[1].id == 142);
}

TEST_CASE("LandXML import skips and reports unsupported items and keeps the rest",
          "[landxml][issue1003][skip]") {
  ScratchDir dir("skip");
  AppCommandState st;
  st.drawing.cadSurfaces.push_back(MakeSquareSurface("Ground"));
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "skip.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"CP-A\">1 2 3</CgPoint>"
      "<CgPoint name=\"5\">1 2 3</CgPoint><CgPoint name=\"5\">9 9 9</CgPoint>"
      "<CgPoint name=\"6\">oops</CgPoint></CgPoints>"
      "<Surfaces><Surface name=\"Ground\"><Definition surfType=\"TIN\"><Pnts><P id=\"1\">0 0 1</P></Pnts></Definition></Surface>"
      "<Surface name=\"Grid\"><Definition surfType=\"grid\"/></Surface></Surfaces>"
      "<PlanFeatures><PlanFeature name=\"Mixed\"><CoordGeom>"
      "<Line><Start>0 0 1</Start><End>1 0 1</End></Line>"
      "<Curve rot=\"cw\"><Start>1 0 1</Start><End>2 0 1</End></Curve>"
      "<Line><Start>5 5 1</Start><End>6 5 1</End></Line>"
      "</CoordGeom></PlanFeature></PlanFeatures></LandXML>", log));

  CHECK(st.drawing.surveyPoints.size() == 1);  // only point 5, first occurrence
  CHECK(st.drawing.surveyPoints[0].id == 5);
  CHECK(LogMentions(log, "\"CP-A\""));
  CHECK(LogMentions(log, "repeated in the file"));
  CHECK(LogMentions(log, "coordinates are not three numbers"));
  CHECK(LogMentions(log, "a surface with that name already exists"));
  CHECK(LogMentions(log, "only TIN surfaces"));
  CHECK(LogMentions(log, "curve or other non-line geometry"));
  CHECK(LogMentions(log, "has gaps"));
  CHECK(st.drawing.cadSurfaces.size() == 1);  // the existing square is still the only surface
  CHECK(st.drawing.featureLineInfo.size() == 2);  // the gap splits the line in two
}

TEST_CASE("LandXML import leaves the drawing alone when the file cannot be read",
          "[landxml][issue1003][failure]") {
  ScratchDir dir("failure");
  AppCommandState st;
  st.drawing.surveyPoints = {MakePoint(1, 1, 2, 3)};
  std::vector<std::string> log;

  CHECK_FALSE(ImportText(st, dir, "not-xml.xml", "this is not XML at all <", log));
  CHECK(LogMentions(log, "not a readable XML file"));

  log.clear();
  CHECK_FALSE(ImportText(st, dir, "other.xml", "<Other><CgPoints/></Other>", log));
  CHECK(LogMentions(log, "no LandXML root element"));

  log.clear();
  CHECK_FALSE(ImportLandXmlFile(st, (dir.path / "missing.xml").u8string().c_str(), log));
  CHECK(LogMentions(log, "could not open"));

  CHECK(st.drawing.surveyPoints.size() == 1);
  CHECK(st.pendingLandXmlConflictPoints.empty());
}

TEST_CASE("IMPORTLANDXML reads the file named on the command line", "[landxml][issue1003][command]") {
  ScratchDir dir("command");
  const fs::path target = dir.path / "site plan.xml";
  WriteText(target, std::string(kHeader) +
      "<CgPoints><CgPoint name=\"7\">1 2 3</CgPoint></CgPoints></LandXML>");
  AppCommandState st;
  st.drawingTabs.resize(2);
  st.activeDrawingIdx = 1;

  std::vector<std::string> log;
  std::string command = "IMPORTLANDXML \"" + target.u8string() + "\"";
  std::vector<char> buffer(command.begin(), command.end());
  buffer.push_back('\0');
  ProcessCommandLineSubmit(buffer.data(), static_cast<int>(buffer.size()), st, log);
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  CHECK(st.drawing.surveyPoints[0].id == 7);
  CHECK(LogMentions(log, "imported 1 point(s)"));

  // Bare form names the missing file rather than doing nothing.
  log.clear();
  char bare[] = "IMPORTLANDXML";
  ProcessCommandLineSubmit(bare, sizeof(bare), st, log);
  CHECK(LogMentions(log, "type a file"));
}

TEST_CASE("LandXML import rejects coordinates whose numbers are not separated by white space",
          "[landxml][issue1003][parse]") {
  ScratchDir dir("separators");
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "separators.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"1\">1-2-3</CgPoint><CgPoint name=\"2\">4 5 6</CgPoint>"
      "<CgPoint name=\"3\">7,8,9</CgPoint></CgPoints></LandXML>", log));
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  CHECK(st.drawing.surveyPoints[0].id == 2);
  CHECK(LogMentions(log, "skipped point 1:"));
  CHECK(LogMentions(log, "skipped point 3:"));
}

TEST_CASE("LandXML import skips coordinates that overflow when converted to the drawing unit",
          "[landxml][issue1003][units]") {
  ScratchDir dir("overflow");
  AppCommandState st;
  st.drawing.drawingInsUnits = 4;  // millimeters: a meter value is multiplied by 1000
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "overflow.xml", std::string(kHeader) +
      "<Units><Metric linearUnit=\"meter\"/></Units>"
      "<CgPoints><CgPoint name=\"1\">1e308 0 0</CgPoint><CgPoint name=\"2\">1 2 3</CgPoint></CgPoints></LandXML>", log));
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  CHECK(st.drawing.surveyPoints[0].id == 2);
  CHECK(LogMentions(log, "not finite"));
}

TEST_CASE("LandXML import keeps conflicts still waiting from an earlier import", "[landxml][issue1003][conflict]") {
  ScratchDir dir("waiting");
  AppCommandState st;
  st.drawing.surveyPoints = {MakePoint(42, 1, 2, 3, "Existing 42"), MakePoint(43, 1, 2, 3, "Existing 43")};
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "first.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"42\">20 10 30</CgPoint></CgPoints></LandXML>", log));
  REQUIRE(st.pendingLandXmlConflictPoints.size() == 1);

  // A second import with a different conflict must not drop the first one still waiting.
  REQUIRE(ImportText(st, dir, "second.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"43\">21 11 31</CgPoint></CgPoints></LandXML>", log));
  REQUIRE(st.pendingLandXmlConflictPoints.size() == 2);
  CHECK(st.pendingLandXmlConflictPoints[0].id == 42);
  CHECK(st.pendingLandXmlConflictPoints[1].id == 43);

  // A number that is already waiting takes the newer values rather than being listed twice.
  REQUIRE(ImportText(st, dir, "third.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"42\">50 40 60</CgPoint></CgPoints></LandXML>", log));
  REQUIRE(st.pendingLandXmlConflictPoints.size() == 2);
  CHECK(st.pendingLandXmlConflictPoints[0].northing == 50.0);
}

TEST_CASE("LandXML import skips a surface whose points cannot be triangulated",
          "[landxml][issue1003][surface]") {
  ScratchDir dir("degenerate");
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "degenerate.xml", std::string(kHeader) +
      "<Surfaces><Surface name=\"Line only\"><Definition surfType=\"TIN\"><Pnts>"
      "<P id=\"1\">0 0 1</P><P id=\"2\">0 1 1</P><P id=\"3\">0 2 1</P>"
      "</Pnts></Definition></Surface></Surfaces></LandXML>", log));
  CHECK(st.drawing.cadSurfaces.empty());
  CHECK(LogMentions(log, "could not be triangulated"));
  CHECK(LogMentions(log, "imported 0 point(s), 0 surface(s)"));
}

TEST_CASE("LandXML import accepts coordinates written with an explicit plus sign",
          "[landxml][issue1003][parse]") {
  ScratchDir dir("plus");
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "plus.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"3\">+100 +200 +5</CgPoint>"
      "<CgPoint name=\"4\">+-1 2 3</CgPoint></CgPoints></LandXML>", log));
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  CHECK(st.drawing.surveyPoints[0].id == 3);
  CHECK(st.drawing.surveyPoints[0].northing == 100.0);
  CHECK(st.drawing.surveyPoints[0].easting == 200.0);
  CHECK(st.drawing.surveyPoints[0].elevation == 5.0);
  CHECK(LogMentions(log, "skipped point 4:"));
}

TEST_CASE("LandXML imports only the visible faces of a TIN with sparse point IDs", "[landxml][issue1191]") {
  ScratchDir dir("faces");
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "faces.xml", std::string(kHeader) +
      "<Surfaces><Surface name=\"Ground\"><Definition surfType=\"TIN\"><Pnts>"
      "<P id=\"42\">0 0 0</P><P id=\"10\">0 1 0</P>"
      "<P id=\"80\">1 1 2</P><P id=\"99\">1 0 0</P>"
      "</Pnts><Faces><F>42 99 10</F><F i=\"1\">10 80 99</F></Faces>"
      "</Definition></Surface></Surfaces></LandXML>", log));
  REQUIRE(st.drawing.cadSurfaces.size() == 1);
  const auto& surface = st.drawing.cadSurfaces.front();
  CHECK(surface.importedFixedTin);
  REQUIRE(surface.tin);
  CHECK(surface.tin->indices == std::vector<uint32_t>{0, 1, 2});
  CHECK(surface.tin->vertsXyz == std::vector<double>{0, 0, 0, 1, 0, 0, 0, 1, 0});
}

TEST_CASE("LandXML reports a broken face and skips the affected TIN", "[landxml][issue1191]") {
  ScratchDir dir("broken-face");
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(ImportText(st, dir, "broken-face.xml", std::string(kHeader) +
      "<CgPoints><CgPoint name=\"5\">1 2 3</CgPoint></CgPoints>"
      "<Surfaces><Surface name=\"Broken\"><Definition surfType=\"TIN\"><Pnts>"
      "<P id=\"10\">0 0 0</P><P id=\"20\">0 1 0</P><P id=\"30\">1 0 0</P>"
      "</Pnts><Faces><F>10 20 30</F><F>10 20 40</F></Faces>"
      "</Definition></Surface></Surfaces></LandXML>", log));
  CHECK(st.drawing.cadSurfaces.empty());
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  CHECK(LogMentions(log, "skipped surface \"Broken\": its visible faces are missing or invalid"));
}
