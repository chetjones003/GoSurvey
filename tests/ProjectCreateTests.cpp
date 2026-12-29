// Creating a project with the files the user already has (#1931): everything or nothing, no point lost, and the
// originals untouched.

#include "CadCommands.hpp"
#include "commands/ProjectAddFlow.hpp"
#include "io/src/DwgIo.hpp"
#include "io/src/Project.hpp"
#include "io/src/ProjectPointDb.hpp"
#include "GoSurvey/IO/SurveyCsv.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using State = NewProjectFile::State;

namespace {

struct TempDir {
  fs::path path;
  explicit TempDir(const char* stem) {
    path = fs::temp_directory_path() / (std::string("gs-newproj-") + stem);
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

std::string WriteText(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f << s;
  return p.u8string();
}

std::string ReadBytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

/// A saved drawing with one line and the survey points \p ids, in \p insUnits.
std::string MakeDrawing(const fs::path& p, const std::vector<int>& ids, int insUnits) {
  fs::create_directories(p.parent_path());
  AppCommandState st;
  st.drawing.drawingInsUnits = insUnits;
  for (int id : ids) {
    SurveyPoint pt;
    pt.id = id;
    pt.easting = 1000.0 + id;
    pt.northing = 2000.0 + id;
    pt.description = "DWG";
    st.drawing.surveyPoints.push_back(pt);
  }
  std::vector<std::string> log;
  REQUIRE(SaveDrawingDocument(st, p.u8string().c_str(), log));
  return p.u8string();
}

NewProjectRequest Request(const fs::path& parent) {
  NewProjectRequest r;
  r.parentFolder = parent.u8string();
  r.name = "Miller Ranch";
  r.details = {"24-118", "Miller Land Co.", "Brazos County"};
  r.settings.insUnits = 2;
  r.settings.hasDefaults = true;
  return r;
}

std::vector<NewProjectFile> Read(const std::vector<std::string>& paths) {
  std::vector<NewProjectFile> files;
  std::vector<std::string> log;
  for (const std::string& path : paths) files.push_back(ReadNewProjectFile(path, log));
  return files;
}

projpts::Db LoadPoints(const std::string& projectFile, const gsproj::Project& p) {
  projpts::Db db;
  std::string err;
  REQUIRE(projpts::Load(projpts::DbPath(fs::u8path(projectFile).parent_path(), "Points"), p.id, &db, &err));
  return db;
}

}  // namespace

TEST_CASE("[issue1931] a new project keeps its details, settings and every file brought in", "[issue1931]") {
  TempDir tmp("all");
  const std::string dwg = MakeDrawing(tmp.path / "in" / "Boundary.dwg", {1, 2}, 2);
  const std::string csv = WriteText(tmp.path / "in" / "field.csv", "2,5002.5,6002.25,10.125,IP\n3,5003,6003,11,EP\n");
  const std::string pdf = WriteText(tmp.path / "in" / "deed.pdf", "%PDF deed");
  const std::string dwgBefore = ReadBytes(dwg);

  auto files = Read({dwg, csv, pdf});
  auto request = Request(tmp.path / "Jobs");
  request.settingsJson = R"({"futureSetting":7})";
  CheckNewProjectFiles(request.settings, &files);
  CHECK(files[0].state == State::Ready);
  CHECK(files[1].state == State::Changed);  // number 2 is taken by the drawing's point

  std::string file, err;
  std::vector<std::string> log;
  REQUIRE(CreateNewProject(request, &files, 0.0, nullptr, &file, &err, log));

  gsproj::Project p;
  REQUIRE(gsproj::Load(fs::u8path(file), &p, &err));
  CHECK(p.name == "Miller Ranch");
  CHECK(p.details.jobNumber == "24-118");
  CHECK(p.details.client == "Miller Land Co.");
  CHECK(p.details.location == "Brazos County");
  CHECK(p.settingsJson.find("futureSetting") != std::string::npos);
  ProjectSettings settings;
  REQUIRE(ParseProjectSettings(p.settingsJson, &settings, &err));
  CHECK(settings.insUnits == 2);
  std::vector<std::string> tracked;
  for (const auto& item : p.items) tracked.push_back(item.path);
  CHECK(tracked == std::vector<std::string>{"Drawings/Boundary.dwg", "PDFs/deed.pdf"});

  // Four points: the drawing's two, the file's 3, and the file's 2 under a free number with its own coordinates.
  const projpts::Db db = LoadPoints(file, p);
  REQUIRE(db.points.size() == 4);
  const auto at = [&](int id) {
    return std::find_if(db.points.begin(), db.points.end(), [id](const auto& e) { return e.point.id == id; });
  };
  REQUIRE(at(2) != db.points.end());
  CHECK(at(2)->point.description == "DWG");
  REQUIRE(at(4) != db.points.end());
  CHECK(at(4)->point.northing == 5002.5);
  CHECK(at(4)->point.easting == 6002.25);
  CHECK(at(4)->point.elevation == 10.125);
  CHECK(at(4)->point.description == "IP");
  CHECK(ReadBytes(dwg) == dwgBefore);
  CHECK(fs::exists(fs::u8path(csv)));
}

TEST_CASE("[issue1931] a project that cannot be finished leaves nothing behind and can be tried again", "[issue1931]") {
  TempDir tmp("undo");
  const std::string dwg = MakeDrawing(tmp.path / "in" / "Boundary.dwg", {1}, 2);
  const std::string pdf = WriteText(tmp.path / "in" / "deed.pdf", "%PDF deed");
  const fs::path job = tmp.path / "Jobs" / "Miller Ranch";
  WriteText(job / "PDFs" / "mine.pdf", "%PDF mine");  // the job folder is already in use

  auto files = Read({dwg, pdf});
  const auto request = Request(tmp.path / "Jobs");
  CheckNewProjectFiles(request.settings, &files);
  fs::remove(fs::u8path(pdf));  // gone between the check and the button
  std::string file, err;
  std::vector<std::string> log;
  CHECK_FALSE(CreateNewProject(request, &files, 0.0, nullptr, &file, &err, log));
  CHECK(err.find("deed.pdf") != std::string::npos);
  std::vector<std::string> left;
  for (const auto& e : fs::recursive_directory_iterator(job)) left.push_back(e.path().lexically_relative(job).generic_u8string());
  std::sort(left.begin(), left.end());
  CHECK(left == std::vector<std::string>{"PDFs", "PDFs/mine.pdf"});

  WriteText(fs::u8path(pdf), "%PDF deed");
  REQUIRE(CreateNewProject(request, &files, 0.0, nullptr, &file, &err, log));
  CHECK(fs::exists(job / "Drawings" / "Boundary.dwg"));
  CHECK(fs::exists(job / "PDFs" / "deed.pdf"));
  CHECK(ReadBytes(job / "PDFs" / "mine.pdf") == "%PDF mine");
  gsproj::Project p;
  REQUIRE(gsproj::Load(fs::u8path(file), &p, &err));
  CHECK(LoadPoints(file, p).points.size() == 1);

  // The same name again is refused before anything is written.
  CHECK_FALSE(CreateNewProject(request, &files, 0.0, nullptr, &file, &err, log));
  CHECK(fs::exists(job / "Drawings" / "Boundary.dwg"));
}

TEST_CASE("[issue1931] a drawing in other units is converted, and points without numbers do not collide", "[issue1931]") {
  TempDir tmp("convert");
  const std::string metric = MakeDrawing(tmp.path / "in" / "Metric.dwg", {1}, 6);
  const std::string a = WriteText(tmp.path / "in" / "a.txt", "100.5,200.5,1\n101.5,201.5,2\n");
  const std::string b = WriteText(tmp.path / "in" / "b.txt", "300.0,400.5,3\n");
  auto files = Read({metric, a, b});
  const auto request = Request(tmp.path);
  CheckNewProjectFiles(request.settings, &files);
  CHECK(files[0].state == State::Changed);
  CHECK(files[2].state == State::Ready);
  std::string file, err;
  std::vector<std::string> log;
  REQUIRE(CreateNewProject(request, &files, 0.0, nullptr, &file, &err, log));
  gsproj::Project p;
  REQUIRE(gsproj::Load(fs::u8path(file), &p, &err));
  const projpts::Db db = LoadPoints(file, p);
  std::vector<int> ids;
  for (const auto& e : db.points) ids.push_back(e.point.id);
  CHECK(ids == std::vector<int>{1, 2, 3, 4});
  CHECK(std::abs(db.points[0].point.easting - 1001.0 / 0.3048006096012192) < 1e-3);
  CHECK(db.points[3].point.northing == 300.0);
}

TEST_CASE("[issue1931] the column order of a point file is guessed from its heading or first row", "[issue1931]") {
  TempDir tmp("guess");
  const auto guess = [&](const std::string& text) {
    SurveyCsvLayout layout{};
    bool header = false;
    SurveyCsvGuessLayout(WriteText(tmp.path / "p.csv", text).c_str(), &layout, &header);
    return std::pair{layout, header};
  };
  CHECK(guess("1,5000.1,6000.2,10,IP\n") == std::pair{SurveyCsvLayout::PENZD_PN, false});
  CHECK(guess("P,N,E,Z,D\n1,2,3,4,x\n") == std::pair{SurveyCsvLayout::PENZD_PN, true});
  CHECK(guess("Point,Easting,Northing,Elev,Desc\n") == std::pair{SurveyCsvLayout::PENZD_PE, true});
  CHECK(guess("E,N,Z\n1,2,3\n") == std::pair{SurveyCsvLayout::ENZ, true});
  CHECK(guess("5000.1,6000.2,10\n") == std::pair{SurveyCsvLayout::NEZ, false});
  CHECK(guess("5000,6000,100\n") == std::pair{SurveyCsvLayout::NEZ, false});
  CHECK(guess("12,5000,6000\n") == std::pair{SurveyCsvLayout::PENZD_PN, false});
  CHECK(guess("Job 24-118\n1,5000.1,6000.2,10,IP\n") == std::pair{SurveyCsvLayout::PENZD_PN, true});
  CHECK(guess("\nP,E,N,Z,D\n1,6000.2,5000.1,10,IP\n") == std::pair{SurveyCsvLayout::PENZD_PE, false});
  CHECK(guess("") == std::pair{SurveyCsvLayout::PENZD_PN, false});
}

TEST_CASE("[issue1931] a number used twice in a point file and text that is not UTF-8 are both kept", "[issue1931]") {
  TempDir tmp("repeat");
  // Windows-1252: 0xB0 is the degree sign and 0x93 a curly quote. The last two rows repeat the first two exactly.
  const std::string csv = WriteText(tmp.path / "in" / "f.csv", "7,10.5,20.5,1,90\xB0 \x93IP\n7,11.5,21.5,2,EP\n7,10.5,20.5,1,90\xB0 \x93IP\n7,11.5,21.5,2,EP\n");
  auto files = Read({csv});
  const auto request = Request(tmp.path);
  CheckNewProjectFiles(request.settings, &files);
  CHECK(files[0].state == State::Changed);
  std::string file, err;
  std::vector<std::string> log;
  REQUIRE(CreateNewProject(request, &files, 0.0, nullptr, &file, &err, log));
  gsproj::Project p;
  REQUIRE(gsproj::Load(fs::u8path(file), &p, &err));
  const projpts::Db db = LoadPoints(file, p);
  REQUIRE(db.points.size() == 2);
  CHECK(db.points[0].point.id == 7);
  CHECK(db.points[0].point.description == "90\xC2\xB0 \xE2\x80\x9CIP");
  CHECK(db.points[1].point.id == 8);
  CHECK(db.points[1].point.northing == 11.5);
}

TEST_CASE("[issue1931] a folder with another project's points is refused, and a scan's cache is rolled back", "[issue1931]") {
  TempDir tmp("folder");
  const std::string old = WriteText(tmp.path / "Miller Ranch" / "Points" / "survey-points.gspdb", "their points");
  auto files = Read({});
  auto request = Request(tmp.path);
  std::string file, err;
  std::vector<std::string> log;
  CHECK_FALSE(CreateNewProject(request, &files, 0.0, nullptr, &file, &err, log));
  CHECK(ReadBytes(fs::u8path(old)) == "their points");
  for (const char* left : {"Points/survey-points.gspdb.tmp", "Third.gsproj.tmp"}) {
    request.name = "Third";
    const std::string kept = WriteText(tmp.path / "Third" / left, "kept");
    CHECK_FALSE(CreateNewProject(request, &files, 0.0, nullptr, &file, &err, log));
    CHECK(ReadBytes(fs::u8path(kept)) == "kept");
    fs::remove(fs::u8path(kept));
  }

  const std::string scan = WriteText(tmp.path / "in" / "scan.e57", "scan");
  WriteText(tmp.path / "in" / "scan.e57.gscloud", "cache");
  const std::string pdf = WriteText(tmp.path / "in" / "deed.pdf", "%PDF");
  files = Read({scan, pdf});
  request.name = "Second";
  const auto removePdf = [&](std::size_t i) { if (i == 1) fs::remove(fs::u8path(pdf)); };
  CHECK_FALSE(CreateNewProject(request, &files, 0.0, removePdf, &file, &err, log));
  CHECK_FALSE(fs::exists(tmp.path / "Second"));
  CHECK(files[1].Blocks());
}

TEST_CASE("[issue1931] a name Windows cannot use is refused before anything is written", "[issue1931]") {
  TempDir tmp("name");
  for (const char* name : {"", "CON", "com1.job", "a:b", "ends.", "tab\there"}) CHECK_FALSE(gsproj::CreateProblem(tmp.path, name).empty());
  CHECK_FALSE(gsproj::CreateProblem(tmp.path, std::string(240, 'x')).empty());
  CHECK(gsproj::CreateProblem(tmp.path, "24-118 Miller Ranch").empty());
  // Length is counted in characters, not in UTF-8 bytes: the longest name that fits is the same in any script.
  const auto longest = [&](const std::string& letter) {
    std::string name;
    int n = 0;
    while (gsproj::CreateProblem(tmp.path, name + letter).empty()) name += letter, ++n;
    return n;
  };
  CHECK(longest("x") > 20);
  CHECK(longest("\xC3\xA9") == longest("x"));
  WriteText(tmp.path / "Bad" / "Bad.gsproj", R"({"formatVersion":"one","id":"x","name":"y"})");
  gsproj::Project p;
  std::string err;
  CHECK_FALSE(gsproj::Load(tmp.path / "Bad" / "Bad.gsproj", &p, &err));  // wrong type: refused, not thrown

  // A detail this version cannot show is still there after a save.
  const fs::path odd = tmp.path / "Odd" / "Odd.gsproj";
  WriteText(odd, R"({"formatVersion":1,"id":"x","name":"Odd","jobNumber":24118,"client":{"name":"Miller"},"location":true})");
  REQUIRE(gsproj::Load(odd, &p, &err));
  CHECK(p.details.jobNumber == "24118");
  CHECK(p.details.client.empty());
  REQUIRE(gsproj::Save(p, &err));
  const std::string saved = ReadBytes(odd);
  CHECK(saved.find("Miller") != std::string::npos);
  CHECK(saved.find("\"location\": true") != std::string::npos);
}
