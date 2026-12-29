// REQ-376 (issue #696 P3) — project drawings and the shared point database stay in step. Domain only:
// AppCommandState and temp folders, no window.

#include "CadCommands.hpp"
#include "DwgIo.hpp"
#include "GsIo.hpp"
#include "ProjectAddFlow.hpp"
#include "ProjectPoints.hpp"
#include "ProjectSettings.hpp"
#include "ProjectWarnings.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  explicit TempDir(const char* stem) {
    path = fs::temp_directory_path() / (std::string("gosurvey-psync-test-") + stem);
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

SurveyPoint Pt(int id, double e, double n, double z, const char* desc = "EG") {
  SurveyPoint p;
  p.id = id;
  p.easting = e;
  p.northing = n;
  p.elevation = z;
  p.description = desc;
  p.labelStyle = SurveyPointLabelStyle::None;  // no label MTEXT: these tests are about the points
  return p;
}

/// Tabs 1 (active, "EG") and 2 ("FG", held in documents[2]) of one project in \p dir.
void TwoTabProject(AppCommandState& st, const fs::path& dir, bool readOnly = false) {
  AppCommandState::ProjectSession s;
  s.uid = 7;
  s.project.id = "proj-1";
  s.project.name = "Job";
  s.project.layout = gsproj::StandardLayout();
  s.project.file = dir / "Job.gsproj";
  s.readOnly = readOnly;
  fs::create_directories(dir / "Points");
  std::vector<std::string> log;
  OpenProjectPointDb(s, log);
  st.openProjects.push_back(std::move(s));
  st.drawingTabs[1].projectUid = 7;
  st.drawingTabs[1].name = "EG";
  st.drawingTabs.push_back({"FG", 99u, 7u});
  st.documents.emplace_back();
  st.activeDrawingIdx = st.prevDrawingIdx = 1;
}

void SwitchTo(AppCommandState& st, int idx) {
  SaveDocumentToSnapshot(st, st.activeDrawingIdx);
  RestoreDocumentFromSnapshot(st, idx);
  st.activeDrawingIdx = st.prevDrawingIdx = idx;
}

/// One frame; if it raised a REQ-383 question, answers it (delete: \p del, number in use: \p conflict)
/// and runs the frames that carry the answer out. These tests are about the sync, not the dialog.
void SyncAnswering(AppCommandState& st, std::vector<std::string>& log, double now,
                   AppCommandState::PointEditPrompt::Answer del = AppCommandState::PointEditPrompt::Answer::Proceed,
                   AppCommandState::PointEditPrompt::Answer conflict = AppCommandState::PointEditPrompt::Answer::Proceed) {
  SyncProjectPoints(st, log, now);
  for (int guard = 0; st.pointEditPrompt.active && guard < 4; ++guard) {
    const bool conflictTurn = !st.pointEditPrompt.conflicts.empty() &&
                              st.pointEditPrompt.conflictAnswer == AppCommandState::PointEditPrompt::Answer::None;
    AnswerPointEdit(st, !conflictTurn, conflictTurn ? conflict : del);
    SyncProjectPoints(st, log, now);
  }
}

}  // namespace

TEST_CASE("req376 two project drawings stay in sync on add, edit and delete", "[req376]") {
  TempDir d("sync");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  double now = 0.0;

  SyncProjectPoints(st, log, now);  // EG joins (empty), becomes Shared
  CHECK(st.drawingTabs[1].pointsMode == AppCommandState::DrawingTab::PointsMode::Shared);

  // EG adds three points.
  st.drawing.surveyPoints = {Pt(1, 10, 10, 1), Pt(2, 20, 20, 2), Pt(3, 30, 30, 3)};
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.openProjects[0].points->points.size() == 3);
  CHECK(st.openProjects[0].points->points[0].sourceDrawing == "EG");  // unsaved drawing: the tab's name

  // FG sees them.
  SwitchTo(st, 2);
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 3);
  CHECK(st.drawing.surveyPoints[1].elevation == 2.0);

  // FG edits point 2, deletes point 3, adds point 4.
  st.drawing.surveyPoints[1].elevation = 2.5;
  st.drawing.surveyPoints.erase(st.drawing.surveyPoints.begin() + 2);
  st.drawing.surveyPoints.push_back(Pt(4, 40, 40, 4, "FG"));
  SyncAnswering(st, log, now += 0.016);  // the delete asks first (REQ-383); answer: delete from the project
  const auto& db = *st.openProjects[0].points;
  REQUIRE(db.points.size() == 3);
  CHECK(db.points[1].point.elevation == 2.5);
  CHECK(db.points[2].point.id == 4);
  CHECK(db.points[2].sourceDrawing == "FG");  // REQ-376 clause 3

  // Back in EG: edit, delete and add all arrive.
  SwitchTo(st, 1);
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 3);
  CHECK(st.drawing.surveyPoints[0].id == 1);
  CHECK(st.drawing.surveyPoints[1].elevation == 2.5);
  CHECK(st.drawing.surveyPoints[2].id == 4);
  // And settled: another frame changes nothing.
  const auto rev = db.revision;
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(db.revision == rev);
}

TEST_CASE("req376 drawings with different document origins share world coordinates", "[req376]") {
  TempDir d("origin");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  double now = 0.0;

  st.drawing.worldDocumentOriginX = 2300000.0;
  st.drawing.worldDocumentOriginY = 10400000.0;
  SyncProjectPoints(st, log, now);
  st.drawing.surveyPoints = {Pt(1, 123.0, 456.0, 9.0)};  // local to EG's origin
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(st.openProjects[0].points->points[0].point.easting == 2300123.0);

  SwitchTo(st, 2);
  st.drawing.worldDocumentOriginX = 2300100.0;  // FG was started from a different origin
  st.drawing.worldDocumentOriginY = 10400400.0;
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  CHECK(st.drawing.surveyPoints[0].easting == 23.0);
  CHECK(st.drawing.surveyPoints[0].northing == 56.0);
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(st.openProjects[0].points->revision == 1);  // the conversion is not mistaken for an edit
}

TEST_CASE("req376 the database is saved with the project, debounced and atomically", "[req376]") {
  TempDir d("save");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  const fs::path file = projpts::DbPath(d.path, "Points");

  SyncProjectPoints(st, log, 0.0);
  st.drawing.surveyPoints = {Pt(1, 1, 1, 1)};
  SyncProjectPoints(st, log, 1.0);
  CHECK_FALSE(fs::exists(file));  // inside the debounce window
  SyncProjectPoints(st, log, 2.0);
  CHECK(fs::exists(file));
  CHECK_FALSE(st.openProjects[0].points->dirty);

  // A reopened project sees the points: they are not in any DWG.
  AppCommandState::ProjectSession again;
  again.project = st.openProjects[0].project;
  OpenProjectPointDb(again, log);
  REQUIRE(again.points);
  REQUIRE(again.points->points.size() == 1);
  CHECK(again.points->points[0].point.id == 1);

  // An immediate flush (closing the last tab) writes without waiting.
  st.drawing.surveyPoints.push_back(Pt(2, 2, 2, 2));
  SyncProjectPoints(st, log, 2.1);
  CHECK(st.openProjects[0].points->dirty);
  CHECK(FlushProjectPointDb(st.openProjects[0], log));
  CHECK_FALSE(st.openProjects[0].points->dirty);
}

TEST_CASE("req376 a read-only opener sees points but cannot change the database", "[req376]") {
  TempDir d("readonly");
  {
    projpts::Db seed;
    seed.projectId = "proj-1";
    seed.points.push_back({Pt(1, 1, 1, 1), "A"});
    std::string err;
    REQUIRE(projpts::Save(projpts::DbPath(d.path, "Points"), seed, &err));
  }
  AppCommandState st;
  TwoTabProject(st, d.path, /*readOnly=*/true);
  std::vector<std::string> log;
  SyncProjectPoints(st, log, 0.0);
  REQUIRE(st.drawing.surveyPoints.size() == 1);  // viewing works

  st.drawing.surveyPoints.push_back(Pt(2, 2, 2, 2));  // an attempted add
  st.drawing.surveyPoints[0].elevation = 99.0;        // and an attempted edit
  log.clear();
  SyncProjectPoints(st, log, 0.1);
  CHECK(log.size() == 1);  // REQ-201: told
  REQUIRE(st.drawing.surveyPoints.size() == 1);        // undone in the view
  CHECK(st.drawing.surveyPoints[0].elevation == 1.0);
  CHECK(st.openProjects[0].points->points.size() == 1);
  CHECK_FALSE(st.openProjects[0].points->dirty);
}

TEST_CASE("req376 a drawing that already carries points keeps them and is not shared", "[req376]") {
  TempDir d("detached");
  AppCommandState st;
  TwoTabProject(st, d.path);
  st.drawing.surveyPoints = {Pt(1, 1, 1, 1), Pt(2, 2, 2, 2)};  // arrived with the DWG
  std::vector<std::string> log;
  SyncProjectPoints(st, log, 0.0);
  CHECK(st.drawingTabs[1].pointsMode == AppCommandState::DrawingTab::PointsMode::Detached);
  CHECK(log.size() == 1);
  st.drawing.surveyPoints.push_back(Pt(3, 3, 3, 3));
  SyncProjectPoints(st, log, 1.0);
  CHECK(st.openProjects[0].points->points.empty());  // nothing leaked into the database
  CHECK(st.drawing.surveyPoints.size() == 3);                // nothing taken out of the drawing
  CHECK_FALSE(ProjectOwnsActiveTabPoints(st));       // so the DWG keeps writing them
}

TEST_CASE("req376 a standalone drawing is never touched", "[req376]") {
  AppCommandState st;
  st.drawing.surveyPoints = {Pt(1, 1, 1, 1)};
  std::vector<std::string> log;
  SyncProjectPoints(st, log, 0.0);
  CHECK(st.drawing.surveyPoints.size() == 1);
  CHECK(log.empty());
  CHECK_FALSE(ProjectOwnsActiveTabPoints(st));

  // Inside a project, the standalone tab next to a project tab is still left alone.
  TempDir d("standalone");
  AppCommandState two;
  TwoTabProject(two, d.path);
  two.drawingTabs[2].projectUid = 0;
  SyncProjectPoints(two, log, 0.0);
  two.drawing.surveyPoints = {Pt(1, 1, 1, 1)};
  SyncProjectPoints(two, log, 0.1);
  SwitchTo(two, 2);
  two.drawing.surveyPoints = {Pt(9, 9, 9, 9)};
  SyncProjectPoints(two, log, 0.2);
  CHECK(two.drawing.surveyPoints.size() == 1);
  CHECK(two.drawing.surveyPoints[0].id == 9);
  CHECK(two.openProjects[0].points->points.size() == 1);
}

TEST_CASE("req376 a damaged database is never written over", "[req376]") {
  TempDir d("corrupt");
  fs::create_directories(d.path / "Points");
  {
    std::ofstream f(projpts::DbPath(d.path, "Points"), std::ios::binary);
    f << "{ broken";
  }
  AppCommandState st;
  TwoTabProject(st, d.path);
  CHECK(st.openProjects[0].points == nullptr);
  CHECK_FALSE(st.openProjects[0].pointsError.empty());
  std::vector<std::string> log;
  st.drawing.surveyPoints = {Pt(1, 1, 1, 1)};
  SyncProjectPoints(st, log, 0.0);
  SyncProjectPoints(st, log, 5.0);
  CHECK(st.drawing.surveyPoints.size() == 1);  // the drawing keeps its points
  std::ifstream f(projpts::DbPath(d.path, "Points"), std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  CHECK(text == "{ broken");
}

// ---- REQ-377 (issue #696 P4): per-drawing visibility rules ---------------------------------------

TEST_CASE("req377 two drawings of one database show different subsets", "[req377]") {
  TempDir d("rules");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  double now = 0.0;

  SyncProjectPoints(st, log, now);
  st.drawing.surveyPoints = {Pt(1, 10, 10, 1, "EG"), Pt(2, 20, 20, 2, "EG"), Pt(3, 30, 30, 3, "FG")};
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.openProjects[0].points->points.size() == 3);

  // FG shows only FG-coded points.
  SwitchTo(st, 2);
  st.drawing.pointVisibility.description = "FG";
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  CHECK(st.drawing.surveyPoints[0].id == 3);
  CHECK(st.openProjects[0].points->points.size() == 3);  // the database still holds all three

  // EG, with no rules, still shows everything.
  SwitchTo(st, 1);
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(st.drawing.surveyPoints.size() == 3);
}

TEST_CASE("req377 a point created in a drawing is visible there whatever its filters say", "[req377]") {
  TempDir d("pin");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  double now = 0.0;

  SyncProjectPoints(st, log, now);
  st.drawing.surveyPoints = {Pt(1, 10, 10, 1, "EG")};
  SyncProjectPoints(st, log, now += 0.016);

  SwitchTo(st, 2);  // FG: filter "FG*", then create a point coded "EG"
  st.drawing.pointVisibility.description = "FG*";
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(st.drawing.surveyPoints.empty());
  st.drawing.surveyPoints.push_back(Pt(2, 20, 20, 2, "EG"));
  SyncProjectPoints(st, log, now += 0.016);
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 1);  // still shown in FG
  CHECK(st.drawing.surveyPoints[0].id == 2);
  CHECK(projpts::HasId(st.drawing.pointVisibility.shown, 2));
  CHECK(st.openProjects[0].points->points.size() == 2);

  // EG (no rules) shows both.
  SwitchTo(st, 1);
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(st.drawing.surveyPoints.size() == 2);
}

TEST_CASE("req377 hiding a point here keeps it in the database and in other drawings", "[req377]") {
  TempDir d("hide");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  double now = 0.0;

  SyncProjectPoints(st, log, now);
  st.drawing.surveyPoints = {Pt(1, 10, 10, 1), Pt(2, 20, 20, 2), Pt(3, 30, 30, 3)};
  SyncProjectPoints(st, log, now += 0.016);

  st.selectedSurveyPointIndices = {1};
  CHECK(HideSelectedPointsHere(st) == 1);
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 2);
  CHECK(st.drawing.surveyPoints[0].id == 1);
  CHECK(st.drawing.surveyPoints[1].id == 3);
  CHECK(st.openProjects[0].points->points.size() == 3);  // not a delete
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(st.openProjects[0].points->points.size() == 3);

  SwitchTo(st, 2);
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(st.drawing.surveyPoints.size() == 3);  // FG still shows it
  SwitchTo(st, 1);
  SyncProjectPoints(st, log, now += 0.016);
  CHECK(st.drawing.surveyPoints.size() == 2);  // and EG still hides it
}

TEST_CASE("req377 editing or deleting a shown point never touches hidden ones", "[req377]") {
  TempDir d("hidden-safe");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  double now = 0.0;

  SyncProjectPoints(st, log, now);
  st.drawing.surveyPoints = {Pt(1, 10, 10, 1, "EG")};
  SyncProjectPoints(st, log, now += 0.016);
  SwitchTo(st, 2);  // FG creates its own point
  SyncProjectPoints(st, log, now += 0.016);
  st.drawing.surveyPoints.push_back(Pt(2, 20, 20, 2, "FG"));
  SyncProjectPoints(st, log, now += 0.016);
  SwitchTo(st, 1);
  SyncProjectPoints(st, log, now += 0.016);
  st.drawing.pointVisibility.description = "EG";
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 1);

  st.drawing.surveyPoints.clear();  // the user deletes the one point EG shows
  SyncAnswering(st, log, now += 0.016);
  const auto& db = *st.openProjects[0].points;
  REQUIRE(db.points.size() == 1);
  CHECK(db.points[0].point.id == 2);  // FG's point is untouched
}

TEST_CASE("req377 a number hidden here is not overwritten by a new point", "[req377]") {
  TempDir d("collide");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  double now = 0.0;

  SyncProjectPoints(st, log, now);
  st.drawing.surveyPoints = {Pt(1, 10, 10, 1, "EG")};
  SyncProjectPoints(st, log, now += 0.016);
  SwitchTo(st, 2);
  SyncProjectPoints(st, log, now += 0.016);
  st.drawing.surveyPoints.push_back(Pt(2, 20, 20, 2, "FG"));
  SyncProjectPoints(st, log, now += 0.016);
  SwitchTo(st, 1);
  SyncProjectPoints(st, log, now += 0.016);
  st.drawing.pointVisibility.description = "EG";
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 1);

  log.clear();
  st.drawing.surveyPoints.push_back(Pt(2, 99, 99, 99, "EG"));  // number 2 is FG's, hidden here
  SyncAnswering(st, log, now += 0.016, AppCommandState::PointEditPrompt::Answer::Proceed,
                AppCommandState::PointEditPrompt::Answer::Cancel);  // REQ-383: the user cancels
  const auto& db = *st.openProjects[0].points;
  REQUIRE(db.points.size() == 2);
  CHECK(db.points[1].point.elevation == 2.0);  // not overwritten
  CHECK(st.drawing.surveyPoints.size() == 1);          // the refused point is out of the view again
  CHECK_FALSE(log.empty());                     // and the user was told
}

TEST_CASE("req377 new point numbers skip numbers hidden in this drawing", "[req377]") {
  TempDir d("nextid");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  double now = 0.0;

  SyncProjectPoints(st, log, now);
  st.drawing.surveyPoints = {Pt(1, 1, 1, 1, "EG")};
  SyncProjectPoints(st, log, now += 0.016);
  SwitchTo(st, 2);
  SyncProjectPoints(st, log, now += 0.016);
  st.drawing.surveyPoints.push_back(Pt(50, 2, 2, 2, "FG"));
  SyncProjectPoints(st, log, now += 0.016);
  SwitchTo(st, 1);
  SyncProjectPoints(st, log, now += 0.016);
  st.drawing.pointVisibility.description = "EG";
  st.drawing.createPointsNextId = 1;
  SyncProjectPoints(st, log, now += 0.016);
  REQUIRE(st.drawing.surveyPoints.size() == 1);  // 50 is hidden here ...
  CHECK(st.drawing.createPointsNextId >= 51);    // ... yet its number is not offered again
}

TEST_CASE("req377 rules survive a save and load of the drawing", "[req377]") {
  AppCommandState st;
  st.drawing.pointVisibility.description = "EG*";
  st.drawing.pointVisibility.idRanges = "1-500";
  st.drawing.pointVisibility.useElevation = true;
  st.drawing.pointVisibility.elevMin = 90.5;
  st.drawing.pointVisibility.elevMax = 120.25;
  st.drawing.pointVisibility.group = "Trees";
  st.drawing.pointVisibility.sourceDrawing = "Drawings/EG.dwg";
  for (int i = 1; i <= 100; ++i)
    projpts::AddId(&st.drawing.pointVisibility.shown, i);
  projpts::AddId(&st.drawing.pointVisibility.hidden, 7);
  const std::string json = SerializeGoSurveyJson(st);
  CHECK(json.find("\"1-100\"") != std::string::npos);  // compact, not 100 numbers

  AppCommandState loaded;
  loaded.drawing.pointVisibility.description = "stale";
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, json, log));
  CHECK(loaded.drawing.pointVisibility == st.drawing.pointVisibility);

  // A drawing with default rules writes nothing, and loading it resets the rules.
  AppCommandState plain;
  const std::string plainJson = SerializeGoSurveyJson(plain);
  CHECK(plainJson.find("pointVisibility") == std::string::npos);
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, plainJson, log));
  CHECK(loaded.drawing.pointVisibility.IsDefault());
}

TEST_CASE("req377 a standalone drawing has no rules and no helpers act", "[req377]") {
  AppCommandState st;
  CHECK(ActiveProjectDb(st) == nullptr);
  CHECK(CountProjectPoints(st).total == 0);
  CHECK(ProjectPointSources(st).empty());
  st.drawing.surveyPoints = {Pt(1, 1, 1, 1)};
  st.selectedSurveyPointIndices = {0};
  CHECK(HideSelectedPointsHere(st) == 0);
  CHECK(st.drawing.pointVisibility.hidden.empty());
}

// ---- A project drawing's own point styles and labels ---------------------------------------------

namespace {

/// Tab 1 of \p st holds points 1 and 2 in styles "Tree"/"Boxed", point 1's label dragged off its point.
void StyledPoints(AppCommandState& st, std::vector<std::string>& log) {
  SurveyPointStyleDefinition tree;
  tree.name = "Tree";
  st.drawing.surveyPointStyles.push_back(tree);
  SurveyPointLabelStyleDefinition boxed;
  boxed.name = "Boxed";
  st.drawing.surveyPointLabelStyles.push_back(boxed);
  SyncProjectPoints(st, log, 0.0);
  st.drawing.surveyPoints = {Pt(1, 10, 10, 1), Pt(2, 20, 20, 2)};
  for (size_t i = 0; i < 2; ++i) {
    SurveyPoint& p = st.drawing.surveyPoints[i];
    p.styleName = "Tree";
    p.labelStyleName = "Boxed";
    p.labelStyle = SurveyPointLabelStyle::NumberDesc;
    EnsureSurveyPointLabelMtext(st, i, nullptr);
  }
  CadAnnotation& label = st.drawing.cadAnnotations[0];
  label.surveyLabelHasUserOffset = true;
  label.surveyLabelUserOffsetEast = 7.0;
  label.surveyLabelUserOffsetNorth = -3.0;
  SyncProjectPoints(st, log, 0.1);
}

/// Writes tab 1 and opens it again as a drawing of the same project.
void ReopenTab(AppCommandState& st, std::vector<std::string>& log, double now) {
  const std::string json = SerializeGoSurveyJson(st);
  REQUIRE(LoadGoSurveyFromJsonUtf8(st, json, log));
  st.drawingTabs[1].pointsMode = AppCommandState::DrawingTab::PointsMode::Unattached;
  REQUIRE(st.drawing.surveyPoints.empty());  // they are in the project, not in the drawing
  SyncProjectPoints(st, log, now);
}

/// The project as the next session reads it from disk: no styles in memory from the last one.
void ReloadProjectPoints(AppCommandState& st, std::vector<std::string>& log) {
  REQUIRE(FlushProjectPointDb(st.openProjects[0], log));
  OpenProjectPointDb(st.openProjects[0], log);
  REQUIRE(st.openProjects[0].points);
}

void CheckStyledPoints(const AppCommandState& st) {
  REQUIRE(st.drawing.surveyPoints.size() == 2);
  REQUIRE(st.drawing.cadAnnotations.size() == 2);  // one label each, none doubled
  for (const SurveyPoint& p : st.drawing.surveyPoints) {
    CHECK(p.styleName == "Tree");
    CHECK(p.labelStyleName == "Boxed");
    const int label = FindSurveyLabelAnnIndex(st, p);
    REQUIRE(label >= 0);
    CHECK(st.drawing.cadAnnotations[static_cast<size_t>(label)].surveyPointLabelForId == p.id);
  }
  const int dragged = FindSurveyLabelAnnIndex(st, st.drawing.surveyPoints[0]);
  CHECK(st.drawing.cadAnnotations[static_cast<size_t>(dragged)].surveyLabelHasUserOffset);
  CHECK(st.drawing.cadAnnotations[static_cast<size_t>(dragged)].surveyLabelUserOffsetEast == 7.0);
  CHECK(st.drawing.pointLooks.empty());  // every point carries its own again
}

}  // namespace

TEST_CASE("A reopened project drawing keeps its point styles and labels", "[project][labels]") {
  TempDir d("looks");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  ReloadProjectPoints(st, log);
  ReopenTab(st, log, 1.0);
  CheckStyledPoints(st);

  // Saved again before the project has given its points back, nothing is lost.
  const std::string saved = SerializeGoSurveyJson(st);
  AppCommandState alone;
  REQUIRE(LoadGoSurveyFromJsonUtf8(alone, saved, log));
  CHECK(alone.drawing.surveyPoints.empty());
  CHECK(alone.drawing.pointLooks.size() == 2);
  const std::string resaved = SerializeGoSurveyJson(alone);
  REQUIRE(LoadGoSurveyFromJsonUtf8(st, resaved, log));
  st.drawingTabs[1].pointsMode = AppCommandState::DrawingTab::PointsMode::Unattached;
  SyncProjectPoints(st, log, 2.0);
  CheckStyledPoints(st);
}

TEST_CASE("A project drawing saved without point looks gets its labels back once each", "[project][labels]") {
  TempDir d("looks-old");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  std::string json = SerializeGoSurveyJson(st);
  const size_t key = json.find("\"pointLooks\"");
  REQUIRE(key != std::string::npos);
  json.replace(key, 12, "\"olderFile_\"");
  REQUIRE(LoadGoSurveyFromJsonUtf8(st, json, log));
  st.drawingTabs[1].pointsMode = AppCommandState::DrawingTab::PointsMode::Unattached;
  SyncProjectPoints(st, log, 1.0);
  REQUIRE(st.drawing.surveyPoints.size() == 2);
  REQUIRE(st.drawing.cadAnnotations.size() == 2);
  CHECK(FindSurveyLabelAnnIndex(st, st.drawing.surveyPoints[0]) == 0);
  CHECK(st.drawing.cadAnnotations[0].surveyLabelHasUserOffset);
}

TEST_CASE("Two drawings of a project keep their own point styles", "[project][labels]") {
  TempDir d("looks-two");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);

  SwitchTo(st, 2);
  SyncProjectPoints(st, log, 1.0);
  REQUIRE(st.drawing.surveyPoints.size() == 2);
  st.drawing.surveyPoints[0].styleName = "Shrub";
  st.drawing.surveyPoints[0].labelStyle = SurveyPointLabelStyle::None;  // no label in this drawing
  st.drawing.surveyPoints[1].labelSuppressed = true;
  st.drawing.surveyPoints[1].elevation = 5.0;  // an edit both drawings see
  SyncProjectPoints(st, log, 1.1);

  SwitchTo(st, 1);
  SyncProjectPoints(st, log, 1.2);
  CHECK(st.drawing.surveyPoints[1].elevation == 5.0);
  CheckStyledPoints(st);
  SwitchTo(st, 2);
  SyncProjectPoints(st, log, 1.3);
  CHECK(st.drawing.surveyPoints[0].styleName == "Shrub");
  CHECK(st.drawing.surveyPoints[0].labelStyle == SurveyPointLabelStyle::None);
  CHECK(st.drawing.surveyPoints[1].labelSuppressed);
}

TEST_CASE("A point hidden in a drawing comes back in its style", "[project][labels]") {
  TempDir d("looks-hide");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  ReloadProjectPoints(st, log);
  ReopenTab(st, log, 1.0);

  st.selectedSurveyPointIndices = {1};
  REQUIRE(HideSelectedPointsHere(st) == 1);
  SyncProjectPoints(st, log, 1.1);
  CHECK(st.drawing.cadAnnotations.size() == 1);
  ReopenTab(st, log, 2.0);
  CHECK(st.drawing.surveyPoints.size() == 1);
  st.drawing.pointVisibility.hidden.clear();
  SyncProjectPoints(st, log, 2.1);
  CheckStyledPoints(st);
}

TEST_CASE("A point removed from the project while a drawing was closed takes its label with it", "[project][labels]") {
  TempDir d("looks-gone");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  auto& points = st.openProjects[0].points->points;
  points.erase(points.begin());
  ReopenTab(st, log, 1.0);
  REQUIRE(st.drawing.surveyPoints.size() == 1);
  REQUIRE(st.drawing.cadAnnotations.size() == 1);
  CHECK(st.drawing.cadAnnotations[0].surveyPointLabelForId == 2);
  CHECK(st.drawing.pointLooks.empty());
}

TEST_CASE("A point renumbered in the project keeps its style and dragged label", "[project][labels]") {
  TempDir d("looks-renumber");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  SurveyPoint values = st.openProjects[0].points->points[0].point;
  values.id = 50;

  SECTION("in the open drawing") {}
  SECTION("while another drawing of the project is active") { SwitchTo(st, 2); }
  SyncProjectPoints(st, log, 1.0);
  REQUIRE(EditDatabasePoint(st, 1, values, 1.0, log).status == EditDatabasePointStatus::Applied);
  if (st.activeDrawingIdx == 2)
    SwitchTo(st, 1);
  SyncProjectPoints(st, log, 1.1);
  CHECK(st.drawing.surveyPoints[0].id == 50);
  CheckStyledPoints(st);
}

TEST_CASE("Saving a project drawing leaves its shared points out of the DWG copy", "[project][labels]") {
  TempDir d("save-copy");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  const auto copy = CaptureDwgSaveInput(st, DwgSaveVersion{});
  REQUIRE(copy);
  CHECK(ProjectOwnsActiveTabPoints(*copy));
  AppCommandState reopened;
  REQUIRE(LoadGoSurveyFromJsonUtf8(reopened, SerializeGoSurveyJson(*copy), log));
  CHECK(reopened.drawing.surveyPoints.empty());
  CHECK(reopened.drawing.pointLooks.size() == 2);
}

TEST_CASE("A drawing added to a project keeps its point styles and labels", "[project][labels]") {
  TempDir d("looks-add");
  AppCommandState st;
  TwoTabProject(st, d.path);
  auto& session = st.openProjects[0];
  session.settings = std::make_shared<ProjectSettings>();
  session.points->points.push_back({Pt(2, 500, 500, 5), "Drawings/Other.dwg"});  // another point 2
  std::vector<std::string> log;

  AppCommandState source;
  SurveyPointStyleDefinition tree;
  tree.name = "Tree";
  source.drawing.surveyPointStyles.push_back(tree);
  source.drawing.surveyPoints = {Pt(1, 10, 10, 1), Pt(2, 20, 20, 2)};
  for (size_t i = 0; i < 2; ++i) {
    source.drawing.surveyPoints[i].styleName = "Tree";
    source.drawing.surveyPoints[i].labelStyle = SurveyPointLabelStyle::NumberDesc;
    EnsureSurveyPointLabelMtext(source, i, nullptr);
  }
  source.drawing.cadAnnotations[1].surveyLabelHasUserOffset = true;
  source.drawing.cadAnnotations[1].surveyLabelUserOffsetEast = 7.0;
  const std::string file = (d.path / "Topo.dwg").u8string();
  REQUIRE(SaveDrawingDocument(source, file.c_str(), log));

  AddDrawingPlan plan;
  REQUIRE(LoadAddDrawing(file, &plan, log));
  REQUIRE(CheckAddDrawing(st, 7, &plan));
  plan.choices[2] = projadd::Choice::Renumber;
  fs::create_directories(d.path / "Drawings");
  AddDrawingResult added;
  REQUIRE(CommitAddDrawing(st, plan, 1.0, &added, log));
  REQUIRE(added.outcome.renumbered == 1);
  const int renumbered = added.outcome.renumberMap[0].second;

  REQUIRE(OpenDrawingDocument(st, added.destPath.c_str(), log));
  st.drawingTabs[1].pointsMode = AppCommandState::DrawingTab::PointsMode::Unattached;
  SyncProjectPoints(st, log, 2.0);
  REQUIRE(st.drawing.surveyPoints.size() == 2);
  CHECK(st.drawing.cadAnnotations.size() == 2);
  for (const SurveyPoint& p : st.drawing.surveyPoints) {
    CHECK(p.styleName == "Tree");
    const int label = FindSurveyLabelAnnIndex(st, p);
    REQUIRE(label >= 0);
    CHECK(st.drawing.cadAnnotations[static_cast<size_t>(label)].surveyLabelHasUserOffset == (p.id == renumbered));
  }
}

TEST_CASE("A deleted project point that stays in the project keeps its style", "[project][labels]") {
  using Answer = AppCommandState::PointEditPrompt::Answer;
  TempDir d("looks-delete");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  SwitchTo(st, 2);
  SyncProjectPoints(st, log, 0.0);  // the other drawing shows every point, so a delete asks first
  SwitchTo(st, 1);
  StyledPoints(st, log);
  ReloadProjectPoints(st, log);
  ReopenTab(st, log, 1.0);

  Answer answer = Answer::Cancel;
  SECTION("cancelled") {}
  SECTION("hidden in this drawing only") { answer = Answer::HideHere; }
  RemoveSurveyPointAt(st, 1);
  SyncAnswering(st, log, 1.1, answer);
  st.drawing.pointVisibility.hidden.clear();
  SyncProjectPoints(st, log, 1.2);
  CheckStyledPoints(st);
}

TEST_CASE("A point renumbered over another takes its style along", "[project][labels]") {
  TempDir d("looks-overwrite");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  st.drawing.surveyPoints.push_back(Pt(12, 50, 50, 5));
  st.drawing.surveyPoints.back().labelStyle = SurveyPointLabelStyle::NumberDesc;
  EnsureSurveyPointLabelMtext(st, 2, nullptr);
  SyncProjectPoints(st, log, 1.0);
  const bool hidden = GENERATE(false, true);
  if (hidden) {
    st.selectedSurveyPointIndices = {1};
    REQUIRE(HideSelectedPointsHere(st) == 1);
    SyncProjectPoints(st, log, 1.1);
  }
  auto& conflict = st.surveyPointGridConflict;
  conflict.active = true;
  conflict.oldNumber = 2;
  conflict.newNumber = 12;
  conflict.pendingValues = Pt(12, 20, 20, 2);
  ResolveGridNumberConflict(st, GridConflictAnswer::Overwrite, 1.2, log);
  st.drawing.pointVisibility.hidden.clear();
  SyncProjectPoints(st, log, 1.3);
  CheckStyledPoints(st);
  CHECK(st.drawing.surveyPoints[1].id == 12);
}

TEST_CASE("A renumbered point stays in a drawing that lists its points by number", "[project][labels]") {
  TempDir d("looks-list");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  st.drawing.pointVisibility = projadd::RulesShowing({1, 2});
  SyncProjectPoints(st, log, 1.0);
  SurveyPoint values = st.openProjects[0].points->points[0].point;
  values.id = 50;
  REQUIRE(EditDatabasePoint(st, 1, values, 1.0, log).status == EditDatabasePointStatus::Applied);
  SyncProjectPoints(st, log, 1.1);
  CheckStyledPoints(st);
}

TEST_CASE("A new point refused a hidden number leaves that point's style alone", "[project][labels]") {
  using Answer = AppCommandState::PointEditPrompt::Answer;
  TempDir d("looks-refused");
  AppCommandState st;
  TwoTabProject(st, d.path);
  std::vector<std::string> log;
  StyledPoints(st, log);
  st.selectedSurveyPointIndices = {1};
  REQUIRE(HideSelectedPointsHere(st) == 1);
  SyncProjectPoints(st, log, 1.0);
  st.drawing.surveyPoints.push_back(Pt(2, 90, 90, 9));  // in the Standard style
  SyncAnswering(st, log, 1.1, Answer::Proceed, Answer::Cancel);
  st.drawing.pointVisibility.hidden.clear();
  SyncProjectPoints(st, log, 1.2);
  CheckStyledPoints(st);
}
