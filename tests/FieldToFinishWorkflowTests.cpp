#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CadCommands.hpp"
#include "GsIo.hpp"
#include "modify/CadModifyInternal.hpp"

#include <GoSurvey/Document/EntityKindOps.hpp>
#include <GoSurvey/IO/FieldCodeLibraryIo.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <chrono>
#include <filesystem>

namespace f2f = GoSurvey::Survey::f2f;
namespace doc = GoSurvey::Document;

namespace {

SurveyPoint MakeSurveyPt(int id, double x, double y, double z, const char* raw) {
  SurveyPoint p;
  p.id = id;
  p.easting = x;
  p.northing = y;
  p.elevation = z;
  p.rawDescription = raw;
  p.description = raw;
  return p;
}

std::size_t PolylineCount(const AppCommandState& st) {
  return st.drawing.userPolylineOffsets.size() > 1 ? st.drawing.userPolylineOffsets.size() - 1 : 0;
}

}  // namespace

TEST_CASE("F2F workflow: live rebuild, stable IDs, single-step undo, lock/detach/relink, and persistence",
          "[f2f][workflow]") {
  AppCommandState st;
  std::vector<std::string> log;

  // Add a block definition so managed block symbol placement is exercised too.
  CadBlockDefinition mhDef;
  mhDef.name = "MH_SYM";
  st.drawing.blockDefs.push_back(mhDef);
  for (f2f::FieldCodeEntry& e : st.drawing.fieldToFinish.library.entries) {
    if (e.code == "MH") {
      e.blockName = "MH_SYM";
      e.blockScale = 1.5;
    }
  }

  st.drawing.surveyPoints.push_back(MakeSurveyPt(1, 0.0, 0.0, 100.0, "EP1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(2, 10.0, 0.0, 101.0, "EP1"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(3, 20.0, 0.0, 102.0, "EP1 END"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(4, 5.0, 5.0, 99.0, "MH"));

  const FieldToFinishRebuildSummary s1 = RebuildFieldToFinish(st, &log);
  CHECK(s1.stringsBuilt == 1);
  CHECK(s1.symbolsBuilt == 1);
  CHECK(s1.pointsStyled == 4);
  REQUIRE(PolylineCount(st) == 1);
  REQUIRE(st.drawing.userPolylineAttrs.size() == 1);
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey == "EP:1#1");
  CHECK(st.drawing.userPolylineAttrs[0].layer == "V-ROAD-EDGE");
  CHECK(st.drawing.surveyPoints[0].layer == "V-ROAD-EDGE");
  CHECK(st.drawing.surveyPoints[0].description == "Edge of Pavement");
  CHECK(st.drawing.surveyPoints[3].description == "Manhole");
  REQUIRE(st.drawing.cadBlockRefs.size() == 1);
  CHECK(st.drawing.cadBlockRefAttrs[0].fieldToFinishKey == "SYM:4:MH");

  const std::uint64_t stablePolyId = st.drawing.userPolylineAttrs[0].id;
  REQUIRE(stablePolyId != 0);

  // Code edit + rebuild in ONE undo step: change point 3 to a different code, then undo.
  PushUndoSnapshot(st, "Edit point 3 code");
  st.drawing.surveyPoints[2].rawDescription = "EG";
  const FieldToFinishRebuildSummary s2 = RebuildFieldToFinish(st, &log);
  CHECK(s2.stringsBuilt == 1);
  REQUIRE(PolylineCount(st) == 1);
  CHECK(st.drawing.userPolylineAttrs[0].id == stablePolyId);  // Stable ID preserved across rebuild!
  CHECK(st.drawing.userPolylineOffsets[1] - st.drawing.userPolylineOffsets[0] == 2);  // Now 2 vertices (pts 1..2).
  CHECK(st.drawing.surveyPoints[2].description == "Existing Ground");

  // Single undo reverts BOTH the code change AND the rebuilt polyline + expanded description.
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.surveyPoints[2].rawDescription == "EP1 END");
  CHECK(st.drawing.surveyPoints[2].description == "Edge of Pavement");
  REQUIRE(PolylineCount(st) == 1);
  CHECK(st.drawing.userPolylineOffsets[1] - st.drawing.userPolylineOffsets[0] == 3);

  // Edit-lock enforcement: grip edit, MOVE, and ERASE must all refuse managed F2F polylines.
  const SelectedEntity polySel{SelectedEntity::Type::Polyline, 0};
  CHECK(CadEntityFieldToFinishLocked(st, polySel));
  CHECK(CadEntityGripEditLocked(st, polySel, &log, "Grip"));

  st.selection = {polySel};
  const double beforeX = st.drawing.vertex(0).x;
  TransformSelection(st, doc::SimilarityTransform::Translation({100.0, 0.0, 0.0}),
                     doc::EntityOp::Move, "MOVE", /*duplicate=*/false, log);
  CHECK(st.drawing.vertex(0).x == Catch::Approx(beforeX));  // Refused to move.

  // COPY is allowed and produces an ordinary detached polyline copy.
  st.selection = {polySel};
  TransformSelection(st, doc::SimilarityTransform::Translation({0.0, 50.0, 0.0}),
                     doc::EntityOp::Copy, "COPY", /*duplicate=*/true, log);
  REQUIRE(PolylineCount(st) == 2);
  CHECK(st.drawing.userPolylineAttrs[1].fieldToFinishKey.empty());

  // Direct ERASE refuses the managed polyline (index 0) while erasing the ordinary copy (index 1).
  st.selection = {polySel, SelectedEntity{SelectedEntity::Type::Polyline, 1}};
  ExecuteDeleteSelection(st, log);
  REQUIRE(PolylineCount(st) == 1);
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey == "EP:1#1");

  // F2FDETACH unlocks the polyline and prevents rebuild from recreating or overwriting it.
  st.selection = {polySel};
  CHECK(DetachSelectedFieldToFinishEntities(st, &log) == 1);
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey.empty());
  CHECK_FALSE(CadEntityFieldToFinishLocked(st, polySel));
  REQUIRE(st.drawing.fieldToFinish.detachedKeys.size() == 1);
  CHECK(st.drawing.fieldToFinish.detachedKeys[0] == "EP:1#1");

  // Rebuilding keeps the detached copy untouched and does not recreate "EP:1#1".
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(PolylineCount(st) == 1);
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey.empty());

  // Re-link restores the managed string alongside the detached drafted polyline.
  RelinkAndRebuildFieldToFinish(st, &log);
  CHECK(st.drawing.fieldToFinish.detachedKeys.empty());
  REQUIRE(PolylineCount(st) == 2);
  CHECK(st.drawing.userPolylineAttrs[1].fieldToFinishKey == "EP:1#1");

  // Changing to an unmatched code resets a previously auto-expanded description back to rawDescription.
  st.drawing.surveyPoints[3].rawDescription = "UNKNOWN_CODE";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(st.drawing.surveyPoints[3].description == "UNKNOWN_CODE");
  // Restore point 4 to MH before round-trip.
  st.drawing.surveyPoints[3].rawDescription = "MH";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(st.drawing.surveyPoints[3].description == "Manhole");

  // JSON drawing save/load round-trip preserves fieldToFinish state and fieldToFinishKey.
  const std::string savedJson = SerializeGoSurveyJson(st);
  AppCommandState loaded;
  std::vector<std::string> loadLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, savedJson, loadLog));
  CHECK(loaded.drawing.fieldToFinish.autoRebuild == st.drawing.fieldToFinish.autoRebuild);
  CHECK(loaded.drawing.fieldToFinish.library == st.drawing.fieldToFinish.library);
  REQUIRE(PolylineCount(loaded) == 2);
  CHECK(loaded.drawing.userPolylineAttrs[1].fieldToFinishKey == "EP:1#1");
}

TEST_CASE("FieldCodeLibraryIo seeds Project -> User -> Default and round-trips cleanly", "[f2f][io]") {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path tempDir =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_io_" + std::to_string(stamp));
  std::filesystem::create_directories(tempDir);
  const std::filesystem::path userFile = tempDir / "gosurvey-field-codes.json";

  // 1. Neither project nor user file -> built-in default.
  const f2f::FieldCodeLibrary defSeed = f2fio::SeedLibraryForNewDrawing("{}", userFile);
  CHECK(defSeed.name == "GoSurvey Default");
  CHECK(defSeed.Find("EP") != nullptr);

  // 2. Save user default -> user file wins over built-in default.
  f2f::FieldCodeLibrary userLib;
  userLib.name = "User Custom";
  f2f::FieldCodeEntry ue;
  ue.code = "USR";
  ue.layer = "V-USER";
  ue.kind = f2f::FeatureKind::Line;
  ue.breakline = true;
  userLib.entries.push_back(ue);
  std::string err;
  REQUIRE(f2fio::SaveLibraryFile(userFile, userLib, &err));

  const f2f::FieldCodeLibrary userSeed = f2fio::SeedLibraryForNewDrawing("{}", userFile);
  CHECK(userSeed.name == "User Custom");
  REQUIRE(userSeed.Find("USR") != nullptr);
  CHECK(userSeed.Find("USR")->breakline);

  // 3. Project library in settingsJson wins over user file, while preserving sibling settings keys.
  f2f::FieldCodeLibrary projLib;
  projLib.name = "Project Standard";
  f2f::FieldCodeEntry pe;
  pe.code = "PRJ";
  pe.layer = "V-PROJ";
  pe.kind = f2f::FeatureKind::Line;
  projLib.entries.push_back(pe);

  const std::string projSettings = f2fio::WriteProjectLibrary(R"({"units":2})", projLib);
  CHECK(projSettings.find("\"units\"") != std::string::npos);

  const f2f::FieldCodeLibrary projSeed = f2fio::SeedLibraryForNewDrawing(projSettings, userFile);
  CHECK(projSeed.name == "Project Standard");
  CHECK(projSeed.Find("PRJ") != nullptr);

  std::error_code ec;
  std::filesystem::remove_all(tempDir, ec);
}
