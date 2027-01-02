#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CadCommands.hpp"
#include "CadPropertyEdit.hpp"
#include "GsIo.hpp"
#include "f2f/CadFieldLegendCommands.hpp"
#include "f2f/CadFieldPhotosCommands.hpp"
#include "f2f/CadFieldToFinishTrees.hpp"
#include "f2f/CadFieldToFinishUtilities.hpp"
#include "modify/CadModifyInternal.hpp"

#include <GoSurvey/Document/EntityKindOps.hpp>
#include <GoSurvey/IO/FieldCodeLibraryIo.hpp>
#include <GoSurvey/IO/JobXmlImportPublic.hpp>
#include <GoSurvey/IO/SurveyCsv.hpp>
#include <GoSurvey/Survey/FieldReplay.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>
#include "TraverseActions.hpp"
#include <GoSurvey/Terrain/surfacequery.hpp>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>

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
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey == "EP:1@1");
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
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey == "EP:1@1");

  // F2FDETACH unlocks the polyline and prevents rebuild from recreating or overwriting it.
  st.selection = {polySel};
  CHECK(DetachSelectedFieldToFinishEntities(st, &log) == 1);
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey.empty());
  CHECK_FALSE(CadEntityFieldToFinishLocked(st, polySel));
  REQUIRE(st.drawing.fieldToFinish.detachedKeys.size() == 1);
  CHECK(st.drawing.fieldToFinish.detachedKeys[0] == "EP:1@1");

  // Rebuilding keeps the detached copy untouched and does not recreate "EP:1@1".
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(PolylineCount(st) == 1);
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey.empty());

  // Re-link restores the managed string alongside the detached drafted polyline.
  RelinkAndRebuildFieldToFinish(st, &log);
  CHECK(st.drawing.fieldToFinish.detachedKeys.empty());
  REQUIRE(PolylineCount(st) == 2);
  CHECK(st.drawing.userPolylineAttrs[1].fieldToFinishKey == "EP:1@1");

  // Changing to an unmatched code resets a previously auto-expanded description back to rawDescription.
  st.drawing.surveyPoints[3].rawDescription = "UNKNOWN_CODE";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(st.drawing.surveyPoints[3].description == "UNKNOWN_CODE");
  // Restore point 4 to MH before round-trip.
  st.drawing.surveyPoints[3].rawDescription = "MH";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(st.drawing.surveyPoints[3].description == "Manhole");

  // Clearing rawDescription removes its auto-expanded description too.
  st.drawing.surveyPoints[3].rawDescription.clear();
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(st.drawing.surveyPoints[3].description.empty());
  st.drawing.surveyPoints[3].rawDescription = "MH";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(st.drawing.surveyPoints[3].description == "Manhole");

  // Renumbering migrates autoExpandedDescriptions so later code edits still update the description.
  st.drawing.surveyPoints[3].id = 40;
  MigrateFieldToFinishPointId(st, 4, 40);
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  st.drawing.surveyPoints[3].rawDescription = "HYD";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(st.drawing.surveyPoints[3].description == "Fire Hydrant");
  // Restore point 40 back to 4 / MH for round-trip check.
  st.drawing.surveyPoints[3].id = 4;
  MigrateFieldToFinishPointId(st, 40, 4);
  st.drawing.surveyPoints[3].rawDescription = "MH";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);

  // JSON drawing save/load round-trip preserves fieldToFinish state and fieldToFinishKey.
  const std::string savedJson = SerializeGoSurveyJson(st);
  AppCommandState loaded;
  std::vector<std::string> loadLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, savedJson, loadLog));
  CHECK(loaded.drawing.fieldToFinish.autoRebuild == st.drawing.fieldToFinish.autoRebuild);
  CHECK(loaded.drawing.fieldToFinish.library == st.drawing.fieldToFinish.library);
  REQUIRE(PolylineCount(loaded) == 2);
  CHECK(loaded.drawing.userPolylineAttrs[1].fieldToFinishKey == "EP:1@1");
}

TEST_CASE("F2F workflow: stable entity IDs across earlier string removal and atomic CSV autoRebuild undo",
          "[f2f][workflow]") {
  AppCommandState st;
  std::vector<std::string> log;
  st.drawing.surveyPoints.push_back(MakeSurveyPt(10, 0.0, 0.0, 100.0, "EP1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(11, 10.0, 0.0, 100.0, "EP1 END"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(20, 0.0, 20.0, 100.0, "EP1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(21, 10.0, 20.0, 100.0, "EP1 END"));
  RebuildFieldToFinish(st, &log);
  REQUIRE(PolylineCount(st) == 2);
  const std::uint64_t secondId = st.drawing.userPolylineAttrs[1].id;
  REQUIRE(secondId != 0);
  CHECK(st.drawing.userPolylineAttrs[1].fieldToFinishKey == "EP:1@20");

  // Removing the first EP1 string must preserve the second string's own entity ID (never steal string 1's ID).
  st.drawing.surveyPoints[0].rawDescription.clear();
  st.drawing.surveyPoints[1].rawDescription.clear();
  RebuildFieldToFinish(st, &log);
  REQUIRE(PolylineCount(st) == 1);
  CHECK(st.drawing.userPolylineAttrs[0].fieldToFinishKey == "EP:1@20");
  CHECK(st.drawing.userPolylineAttrs[0].id == secondId);

  // CSV import autoF2fOverride is committed inside the import's undo transaction.
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path csvPath =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_csv_" + std::to_string(stamp) + ".csv");
  {
    std::ofstream out(csvPath, std::ios::binary);
    out << "100,0,0,50,TBC1 BEG\n101,0,10,50,TBC1 END\n";
  }
  AppCommandState importSt;
  importSt.drawing.fieldToFinish.autoRebuild = true;
  std::snprintf(importSt.surveyImportCsvPath, sizeof(importSt.surveyImportCsvPath), "%s", csvPath.u8string().c_str());
  importSt.surveyImportCsvLayoutIdx = 0;
  importSt.surveyImportCsvSkipFirstRow = false;
  std::vector<std::string> importLog;
  REQUIRE(SurveyCsvImportFile(importSt, importLog, /*autoF2fOverride=*/false));
  CHECK_FALSE(importSt.drawing.fieldToFinish.autoRebuild);
  CHECK(PolylineCount(importSt) == 0);  // autoRebuild was turned off for this import.
  REQUIRE(DoUndo(importSt, importLog));
  CHECK(importSt.drawing.fieldToFinish.autoRebuild);  // Restored by single undo!
  CHECK(importSt.drawing.surveyPoints.empty());

  std::error_code ec;
  std::filesystem::remove(csvPath, ec);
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

  // 4. Overwriting an existing user library file replaces atomically.
  userLib.name = "User Updated";
  REQUIRE(f2fio::SaveLibraryFile(userFile, userLib, &err));
  f2f::FieldCodeLibrary reloaded;
  REQUIRE(f2fio::LoadLibraryFile(userFile, &reloaded, &err));
  CHECK(reloaded.name == "User Updated");

  // 5. Malformed JSON field types return false / nullopt without throwing.
  f2f::FieldCodeLibrary bad;
  CHECK_FALSE(f2fio::LibraryFromJsonString(R"({"name":42,"entries":[]})", &bad, &err));
  CHECK_FALSE(f2fio::LibraryFromJsonString(R"({"entries":[{"code":"EP","blockScale":"large"}]})", &bad, &err));
  CHECK_FALSE(f2fio::ReadProjectLibrary(R"({"fieldToFinishLibrary":{"name":42,"entries":[]}})").has_value());
  CHECK_FALSE(
      f2fio::ReadProjectLibrary(R"({"fieldToFinishLibrary":{"entries":[{"code":"EP","blockScale":"large"}]}})")
          .has_value());
  const f2f::FieldCodeLibrary fallbackSeed =
      f2fio::SeedLibraryForNewDrawing(R"({"fieldToFinishLibrary":{"name":42,"entries":[]}})", userFile);
  CHECK(fallbackSeed.name == "User Updated");

  std::error_code ec;
  std::filesystem::remove_all(tempDir, ec);
}

TEST_CASE("F2F Slice 3: live breaklines and ground points drive TIN surface and follow code edits",
          "[f2f][surface]") {
  AppCommandState st;
  std::vector<std::string> log;

  // 4 corners of a 10x10 square with opposite elevations (10 on diagonal 1-3, 20 on diagonal 2-4),
  // plus an overhead wire (OHW, non-ground) at Z=500 that must NOT spike the surface.
  st.drawing.surveyPoints.push_back(MakeSurveyPt(1, 0.0, 0.0, 10.0, "EP1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(2, 10.0, 0.0, 20.0, "EG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(3, 10.0, 10.0, 10.0, "EP1 END"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(4, 0.0, 10.0, 20.0, "EG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(5, 5.0, 5.0, 500.0, "OHW1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(6, 8.0, 5.0, 500.0, "OHW1 END"));

  REQUIRE(CreateOrLinkFieldToFinishSurface(st, {}, &log));
  REQUIRE(st.drawing.cadSurfaces.size() == 1);
  CadSurface& surf = st.drawing.cadSurfaces[0];
  CHECK(surf.name == "Existing Ground");
  CHECK(surf.fieldToFinishBreaklines);
  CHECK(surf.fieldToFinishPoints);
  REQUIRE(surf.tin != nullptr);
  CHECK(surf.vertexCount() == 4);  // OHW points (5, 6) excluded from ground surface!
  CHECK(SurfaceBreaklineCount(st, surf) == 1);  // EP1; the overhead wire is not a breakline

  // Because EP1 forces breakline edge (0,0,10)-(10,10,10), elevation at center (5,5) must be 10.0!
  double zCenter1 = 0.0;
  REQUIRE(TinSurfaceQuery(surf.tin->vertsXyz, surf.tin->indices).elevationAt(5.0, 5.0, &zCenter1));
  CHECK(zCenter1 == Catch::Approx(10.0).margin(1e-6));

  // Now change codes so EP1 runs across the OTHER diagonal (2-4 at Z=20) instead of (1-3 at Z=10).
  st.drawing.surveyPoints[0].rawDescription = "EG";
  st.drawing.surveyPoints[2].rawDescription = "EG";
  st.drawing.surveyPoints[1].rawDescription = "EP1 BEG";
  st.drawing.surveyPoints[3].rawDescription = "EP1 END";
  RebuildFieldToFinish(st, &log);
  CHECK(surf.builtAtRevision != st.cadGpuRevision);  // Surface is automatically marked dirty for dynamic rebuild!

  REQUIRE(BuildSurfaceFromSources(st, surf, log));
  double zCenter2 = 0.0;
  REQUIRE(TinSurfaceQuery(surf.tin->vertsXyz, surf.tin->indices).elevationAt(5.0, 5.0, &zCenter2));
  CHECK(zCenter2 == Catch::Approx(20.0).margin(1e-6));

  // Round-trip persistence of CadSurface::fieldToFinishBreaklines & fieldToFinishPoints.
  const std::string savedJson = SerializeGoSurveyJson(st);
  AppCommandState loaded;
  std::vector<std::string> loadLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, savedJson, loadLog));
  REQUIRE(loaded.drawing.cadSurfaces.size() == 1);
  CHECK(loaded.drawing.cadSurfaces[0].fieldToFinishBreaklines);
  CHECK(loaded.drawing.cadSurfaces[0].fieldToFinishPoints);
}

TEST_CASE("F2F Slice 4: Field Review detects TIN surface spikes, clears after code/elev fix, and persists dismissals",
          "[f2f][review][surface]") {
  AppCommandState st;
  std::vector<std::string> log;

  // Build a flat 5x5 grid of ground shots at Z=100 (spacing 10 ft), with ONE bad spike shot in the middle at Z=125!
  int id = 1;
  int spikeId = 0;
  for (int gy = 0; gy < 5; ++gy) {
    for (int gx = 0; gx < 5; ++gx) {
      const bool isCenter = (gx == 2 && gy == 2);
      const double z = isCenter ? 125.0 : 100.0;
      if (isCenter) spikeId = id;
      st.drawing.surveyPoints.push_back(MakeSurveyPt(id++, gx * 10.0, gy * 10.0, z, "EG"));
    }
  }

  REQUIRE(CreateOrLinkFieldToFinishSurface(st, "Existing Ground", &log));
  REQUIRE(st.drawing.cadSurfaces.size() == 1);

  std::size_t dismissedCount = 0;
  const auto items = RunFullFieldReview(st, &dismissedCount);
  CHECK(dismissedCount == 0);
  REQUIRE(items.size() == 1);
  CHECK(items[0].kind == f2f::ReviewIssueKind::SurfaceSpike);
  CHECK(items[0].primaryPointId == spikeId);

  // Dismissing hides the item and persists across JSON round-trip.
  const std::string spikeKey = items[0].itemKey;
  REQUIRE(DismissFieldReviewItem(st, spikeKey, &log));
  CHECK(RunFullFieldReview(st, &dismissedCount).empty());
  CHECK(dismissedCount == 1);

  const std::string savedJson = SerializeGoSurveyJson(st);
  AppCommandState loaded;
  std::vector<std::string> loadLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, savedJson, loadLog));
  std::size_t loadedDismissed = 0;
  CHECK(RunFullFieldReview(loaded, &loadedDismissed).empty());
  CHECK(loadedDismissed == 1);

  // Restoring brings the spike back; fixing the bad shot's elevation and rebuilding clears it cleanly.
  CHECK(RestoreDismissedFieldReviewItems(st, &log) == 1);
  REQUIRE(RunFullFieldReview(st).size() == 1);

  const int spikeIdx = SurveyPointIndexForId(st, spikeId);
  REQUIRE(spikeIdx >= 0);
  st.drawing.surveyPoints[static_cast<std::size_t>(spikeIdx)].elevation = 100.0;
  REQUIRE(BuildSurfaceFromSources(st, st.drawing.cadSurfaces[0], log));
  CHECK(RunFullFieldReview(st).empty());
}

TEST_CASE("F2F Slice 5: import Carlson .fld and Civil 3D .fdb_x / .f2f_x / Description Key CSV & XML",
          "[f2f][io][import]") {
  SECTION("Carlson delimited .fld with header") {
    const char* fld =
        "Code|Description|Layer|Type|Symbol|Linetype|Color|Breakline\n"
        "EP|Edge of Pavement|V-ROAD-EDGE|3D Polyline|None|Continuous|ByLayer|Yes\n"
        "FNC|Fence Line|V-FENCE|2D Polyline||DASHED|Yellow|No\n"
        "MH|Sanitary Manhole|V-SSWR-STRC|Points Only|MH_BLK|ByLayer|ByLayer|No\n";
    f2fio::CodeLibraryImportResult res;
    std::string err;
    REQUIRE(f2fio::ImportCodeLibraryText(fld, "company.fld", &res, &err));
    CHECK(res.importedCount == 3);
    REQUIRE(res.library.Find("EP") != nullptr);
    CHECK(res.library.Find("EP")->kind == f2f::FeatureKind::Line);
    CHECK(res.library.Find("EP")->connect3d);
    CHECK(res.library.Find("EP")->breakline);
    CHECK(res.library.Find("EP")->layer == "V-ROAD-EDGE");

    REQUIRE(res.library.Find("FNC") != nullptr);
    CHECK(res.library.Find("FNC")->kind == f2f::FeatureKind::Line);
    CHECK_FALSE(res.library.Find("FNC")->connect3d);
    CHECK_FALSE(res.library.Find("FNC")->breakline);
    CHECK(res.library.Find("FNC")->linetype == "DASHED");

    REQUIRE(res.library.Find("MH") != nullptr);
    CHECK(res.library.Find("MH")->kind == f2f::FeatureKind::Point);
    CHECK(res.library.Find("MH")->blockName == "MH_BLK");
  }

  SECTION("Carlson key=value .fld block format") {
    const char* fld =
        "[TBC]\n"
        "DESC=Top Back of Curb\n"
        "LAYER=C-ROAD-CURB\n"
        "ENTITY=3D Polyline\n"
        "BREAKLINE=Yes\n"
        "[TREE]\n"
        "DESC=Tree\n"
        "LAYER=V-SITE-TREE\n"
        "ENTITY=Point\n"
        "SYMBOL=TREE_SYM\n"
        "SCALE=2.5\n";
    f2fio::CodeLibraryImportResult res;
    std::string err;
    REQUIRE(f2fio::ImportCodeLibraryText(fld, "survey.fld", &res, &err));
    CHECK(res.importedCount == 2);
    REQUIRE(res.library.Find("TBC") != nullptr);
    CHECK(res.library.Find("TBC")->breakline);
    CHECK(res.library.Find("TBC")->kind == f2f::FeatureKind::Line);
    REQUIRE(res.library.Find("TREE") != nullptr);
    CHECK(res.library.Find("TREE")->blockName == "TREE_SYM");
    CHECK(res.library.Find("TREE")->blockScale == Catch::Approx(2.5));
  }

  SECTION("Civil 3D Figure Prefix Database (.fdb_x XML)") {
    const char* fdb =
        R"(<?xml version="1.0" encoding="utf-8"?>)"
        R"(<FigurePrefixDatabase Name="Standard">)"
        R"(  <FigurePrefix Name="EP*" Breakline="True" LotLine="False" Layer="V-ROAD-EDGE" Style="Road Edge"/>)"
        R"(  <FigurePrefix Name="BLDG" Breakline="False" LotLine="False" Layer="V-BLDG" Style="Building"/>)"
        R"(</FigurePrefixDatabase>)";
    f2fio::CodeLibraryImportResult res;
    std::string err;
    REQUIRE(f2fio::ImportCodeLibraryText(fdb, "standard.fdb_x", &res, &err));
    CHECK(res.importedCount == 2);
    REQUIRE(res.library.Find("EP") != nullptr);
    CHECK(res.library.Find("EP")->kind == f2f::FeatureKind::Line);
    CHECK(res.library.Find("EP")->breakline);
    CHECK(res.library.Find("EP")->layer == "V-ROAD-EDGE");
    REQUIRE(res.library.Find("BLDG") != nullptr);
    CHECK_FALSE(res.library.Find("BLDG")->breakline);
  }

  SECTION("Civil 3D Description Key Set (CSV and XML) + Merge") {
    const char* csv =
        "Code,Point Style,Point Label Style,Format,Layer,Scale\n"
        "HYD*,HydrantStyle,Standard,Fire Hydrant $*,V-DOMW-HYDR,1.5\n"
        "CB*,StormStyle,Standard,Catch Basin,V-STRM-STRC,1.0\n";
    f2fio::CodeLibraryImportResult csvRes;
    std::string err;
    REQUIRE(f2fio::ImportCodeLibraryText(csv, "desckeys.csv", &csvRes, &err));
    CHECK(csvRes.importedCount == 2);
    REQUIRE(csvRes.library.Find("HYD") != nullptr);
    CHECK(csvRes.library.Find("HYD")->fullDescription == "Fire Hydrant");
    CHECK(csvRes.library.Find("HYD")->pointStyleName == "HydrantStyle");
    CHECK(csvRes.library.Find("HYD")->layer == "V-DOMW-HYDR");

    const char* xml =
        R"(<DescriptionKeySet Name="Client">)"
        R"(  <DescriptionKey Code="PP*" Format="Power Pole $*" Layer="V-POWR-POLE" PointStyle="Pole" Block="POLE_BLK" Scale="1.25"/>)"
        R"(</DescriptionKeySet>)";
    f2fio::CodeLibraryImportResult xmlRes;
    REQUIRE(f2fio::ImportCodeLibraryText(xml, "desckeys.xml", &xmlRes, &err));
    CHECK(xmlRes.importedCount == 1);
    REQUIRE(xmlRes.library.Find("PP") != nullptr);
    CHECK(xmlRes.library.Find("PP")->blockName == "POLE_BLK");
    CHECK(xmlRes.library.Find("PP")->blockScale == Catch::Approx(1.25));

    // Merge Civil 3D Description Keys into GoSurvey default library without losing existing line codes.
    f2f::FieldCodeLibrary merged = f2f::DefaultFieldCodeLibrary();
    CHECK(f2fio::MergeFieldCodeLibraries(merged, csvRes.library) == 2);
    CHECK(merged.Find("EP") != nullptr);
    CHECK(merged.Find("HYD")->pointStyleName == "HydrantStyle");
  }

  SECTION("Civil 3D Linework Code Set (.f2f_x XML)") {
    const char* f2fx =
        R"(<LineworkCodeSet Name="Client LWC" Begin="B" End="E" Close="CLS" BeginCurve="PC" EndCurve="PT"/>)";
    f2fio::CodeLibraryImportResult res;
    std::string err;
    REQUIRE(f2fio::ImportCodeLibraryText(f2fx, "client.f2f_x", &res, &err));
    CHECK(res.importedCount > 0);
    CHECK(!res.warnings.empty());
  }

  SECTION("Empty or malformed input fails cleanly with error message") {
    f2fio::CodeLibraryImportResult res;
    std::string err;
    CHECK_FALSE(f2fio::ImportCodeLibraryText("   ", "empty.fld", &res, &err));
    CHECK(!err.empty());
    err.clear();
    CHECK_FALSE(f2fio::ImportCodeLibraryText("<UnrelatedRoot/>", "bad.xml", &res, &err));
    CHECK(!err.empty());
  }

  SECTION("Excel (.xlsx) and Google Sheets (.csv) template export and import round-trip") {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / ("gosurvey_f2f_templates_" + std::to_string(stamp));
    std::filesystem::create_directories(tempDir);

    f2f::FieldCodeLibrary lib;
    lib.name = "Firm Standard";
    {
      f2f::FieldCodeEntry e;
      e.code = "EP";
      e.fullDescription = "Edge of Pavement";
      e.layer = "V-ROAD-EDGE";
      e.color = "ByLayer";
      e.linetype = "ByLayer";
      e.kind = f2f::FeatureKind::Line;
      e.breakline = true;
      e.connect3d = true;
      lib.entries.push_back(e);
    }
    {
      f2f::FieldCodeEntry e;
      e.code = "OHW";
      e.fullDescription = "Overhead Wire, 2D";
      e.layer = "V-POWR-OHLN";
      e.color = "Yellow";
      e.linetype = "DASHED";
      e.kind = f2f::FeatureKind::Line;
      e.breakline = false;
      e.connect3d = false;
      lib.entries.push_back(e);
    }
    {
      f2f::FieldCodeEntry e;
      e.code = "HYD";
      e.fullDescription = "Fire Hydrant";
      e.layer = "V-DOMW-HYDR";
      e.kind = f2f::FeatureKind::Point;
      e.pointStyleName = "Utility";
      e.blockName = "HYD_SYM";
      e.blockScale = 1.75;
      lib.entries.push_back(e);
    }

    std::string err;
    const std::filesystem::path xlsxPath = tempDir / "firm.xlsx";
    const std::filesystem::path csvPath = tempDir / "firm.csv";
    REQUIRE(f2fio::ExportLibraryToXlsxFile(xlsxPath, lib, &err));
    REQUIRE(f2fio::ExportLibraryToCsvFile(csvPath, lib, &err));

    f2fio::CodeLibraryImportResult xlsxRes;
    REQUIRE(f2fio::ImportCodeLibraryFile(xlsxPath, &xlsxRes, &err));
    CHECK(xlsxRes.importedCount == 3);
    REQUIRE(xlsxRes.library.Find("EP") != nullptr);
    CHECK(xlsxRes.library.Find("EP")->kind == f2f::FeatureKind::Line);
    CHECK(xlsxRes.library.Find("EP")->breakline);
    CHECK(xlsxRes.library.Find("EP")->connect3d);
    REQUIRE(xlsxRes.library.Find("OHW") != nullptr);
    CHECK_FALSE(xlsxRes.library.Find("OHW")->connect3d);
    CHECK(xlsxRes.library.Find("OHW")->fullDescription == "Overhead Wire, 2D");
    REQUIRE(xlsxRes.library.Find("HYD") != nullptr);
    CHECK(xlsxRes.library.Find("HYD")->blockName == "HYD_SYM");
    CHECK(xlsxRes.library.Find("HYD")->blockScale == Catch::Approx(1.75));
    CHECK(xlsxRes.library.Find("HYD")->pointStyleName == "Utility");

    f2fio::CodeLibraryImportResult csvRes;
    REQUIRE(f2fio::ImportCodeLibraryFile(csvPath, &csvRes, &err));
    CHECK(csvRes.importedCount == 3);
    REQUIRE(csvRes.library.Find("OHW") != nullptr);
    CHECK_FALSE(csvRes.library.Find("OHW")->connect3d);
    CHECK(csvRes.library.Find("OHW")->fullDescription == "Overhead Wire, 2D");
    REQUIRE(csvRes.library.Find("HYD") != nullptr);
    CHECK(csvRes.library.Find("HYD")->blockScale == Catch::Approx(1.75));

    // Verify shipped templates in resources/field-code-templates/ parse cleanly if present in source tree.
    const std::filesystem::path shippedDir =
        std::filesystem::path(__FILE__).parent_path().parent_path() / "resources" / "field-code-templates";
    if (std::filesystem::exists(shippedDir / "GoSurvey-Field-Code-Template.xlsx")) {
      f2fio::CodeLibraryImportResult s1, s2, s3;
      REQUIRE(f2fio::ImportCodeLibraryFile(shippedDir / "GoSurvey-Field-Code-Template.xlsx", &s1, &err));
      CHECK(s1.importedCount >= 30);
      CHECK(s1.library.Find("EP") != nullptr);
      CHECK(s1.library.Find("EP")->breakline);
      CHECK(s1.library.Find("OHW") != nullptr);
      CHECK_FALSE(s1.library.Find("OHW")->connect3d);

      REQUIRE(f2fio::ImportCodeLibraryFile(shippedDir / "GoSurvey-Field-Code-Template-Google-Sheets.xlsx", &s2, &err));
      CHECK(s2.importedCount == s1.importedCount);

      REQUIRE(f2fio::ImportCodeLibraryFile(shippedDir / "GoSurvey-Field-Code-Template-Google-Sheets.csv", &s3, &err));
      CHECK(s3.importedCount == s1.importedCount);
      CHECK(s1.library.Find("TBC")->color == "Yellow");
      CHECK(s1.library.Find("CL")->color == "Red");
    }

    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
  }
}

TEST_CASE("F2F workflow: sample site topo CSVs, APWA survey layer colors, and Field Review zoom framing",
          "[f2f][review][workflow]") {
  const std::filesystem::path samplesDir =
      std::filesystem::path(__FILE__).parent_path().parent_path() / "samples";
  const std::filesystem::path cleanCsv = samplesDir / "Lesson 4 Field to Finish" / "topo-site-clean.csv";
  const std::filesystem::path qaCsv = samplesDir / "Lesson 5 Field Review and Raw Data" / "topo-site-field-review-test.csv";
  REQUIRE(std::filesystem::exists(cleanCsv));
  REQUIRE(std::filesystem::exists(qaCsv));

  SECTION("Clean site topo imports with 0 Field Review findings and authentic survey layer colors") {
    AppCommandState st;
    std::vector<std::string> log;
    std::snprintf(st.surveyImportCsvPath, sizeof(st.surveyImportCsvPath), "%s", cleanCsv.u8string().c_str());
    st.surveyImportCsvLayoutIdx = 0;  // P,N,E,Z,D
    st.surveyImportCsvSkipFirstRow = false;
    REQUIRE(SurveyCsvImportFile(st, log, /*autoF2fOverride=*/true));
    CHECK(st.drawing.surveyPoints.size() >= 350);
    CHECK(PolylineCount(st) >= 20);

    // Every point must match a default code and pass Field Review with zero findings.
    const std::vector<f2f::FieldReviewItem> findings = RunFullFieldReview(st);
    INFO("Unexpected finding count: " << findings.size()
         << (findings.empty() ? "" : (" first=" + findings[0].title + " / " + findings[0].reason)));
    CHECK(findings.empty());

    auto layerColor = [&](const char* name) -> std::string {
      for (const CadLayerRow& row : st.drawing.drawingLayerTable) {
        if (row.name == name) return row.color;
      }
      return {};
    };
    CHECK(layerColor("V-ROAD-CURB") == "Yellow");
    CHECK(layerColor("V-ROAD-CNTR") == "Red");
    CHECK(layerColor("V-ROAD-GUTR") == "Cyan");
    CHECK(layerColor("V-TOPO-BRKL") == "#C68B59");
    CHECK(layerColor("V-BLDG") == "#F59E0B");
    CHECK(layerColor("V-POWR-OHLN") == "Red");
    CHECK(layerColor("V-SITE-TREE") == "#22C55E");
    CHECK(layerColor("V-DOMW-HYDR") == "#3B82F6");

    // Updating a code color and applying with syncLayerStyles=true updates the existing layer color.
    for (f2f::FieldCodeEntry& e : st.drawing.fieldToFinish.library.entries) {
      if (e.code == "TBC") e.color = "Magenta";
    }
    RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true, /*syncLayerStyles=*/true);
    CHECK(layerColor("V-ROAD-CURB") == "Magenta");
  }

  SECTION("Field Review QA site topo triggers every review category and frames issues cleanly") {
    AppCommandState st;
    std::vector<std::string> log;
    std::snprintf(st.surveyImportCsvPath, sizeof(st.surveyImportCsvPath), "%s", qaCsv.u8string().c_str());
    st.surveyImportCsvLayoutIdx = 0;
    st.surveyImportCsvSkipFirstRow = false;
    REQUIRE(SurveyCsvImportFile(st, log, /*autoF2fOverride=*/true));
    REQUIRE(CreateOrLinkFieldToFinishSurface(st, "Existing Ground", &log));

    const std::vector<f2f::FieldReviewItem> findings = RunFullFieldReview(st);
    REQUIRE(!findings.empty());

    auto countKind = [&](f2f::ReviewIssueKind k) -> std::size_t {
      std::size_t n = 0;
      for (const f2f::FieldReviewItem& it : findings) {
        if (it.kind == k) ++n;
      }
      return n;
    };
    CHECK(countKind(f2f::ReviewIssueKind::UnknownCode) >= 1);
    CHECK(countKind(f2f::ReviewIssueKind::RodHeightBust) >= 1);
    CHECK(countKind(f2f::ReviewIssueKind::ZigZag) >= 1);
    CHECK(countKind(f2f::ReviewIssueKind::CrossingBreaklines) >= 1);
    CHECK(countKind(f2f::ReviewIssueKind::OpenBegin) >= 1);
    CHECK(countKind(f2f::ReviewIssueKind::DuplicatePoint) >= 1);
    CHECK(countKind(f2f::ReviewIssueKind::SurfaceSpike) >= 1);

    // Verify FocusFieldReviewItem frames a CrossingBreaklines item comfortably at the crossing,
    // and centers directly on the requested shot when focusPointId > 0.
    const f2f::FieldReviewItem* xing = nullptr;
    for (const f2f::FieldReviewItem& it : findings) {
      if (it.kind == f2f::ReviewIssueKind::CrossingBreaklines) {
        xing = &it;
        break;
      }
    }
    REQUIRE(xing != nullptr);
    REQUIRE(FocusFieldReviewItem(st, *xing, 1.6f, 0));
    CHECK(st.viewportPanX == Catch::Approx(xing->x).margin(0.01));
    CHECK(st.viewportPanY == Catch::Approx(xing->y).margin(0.01));
    CHECK(st.viewportZoom > 0.5f);
    CHECK(st.viewportZoom < 4.0f);  // Never the old pinhole zoom=15!
    CHECK(!st.selection.empty());   // Offending F2F polyline is highlighted.

    REQUIRE(xing->primaryPointId > 0);
    const int ptIdx = SurveyPointIndexForId(st, xing->primaryPointId);
    REQUIRE(ptIdx >= 0);
    const SurveyPoint& targetPt = st.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)];
    REQUIRE(FocusFieldReviewItem(st, *xing, 1.6f, xing->primaryPointId));
    CHECK(st.viewportPanX == Catch::Approx(targetPt.easting).margin(0.01));
    CHECK(st.viewportPanY == Catch::Approx(targetPt.northing).margin(0.01));
    CHECK(st.viewportZoom > 0.5f);
    CHECK(st.viewportZoom < 4.0f);
    REQUIRE(!st.selectedSurveyPointIndices.empty());
    CHECK(st.selectedSurveyPointIndices[0] == ptIdx);

    // End-to-end auto-resolution test: applying the #1 suggested fix for every single finding
    // across all 7 categories resolves the entire QA site topo down to 0 findings, and single undo reverts cleanly.
    std::size_t steps = 0;
    while (steps < 30) {
      const std::vector<f2f::FieldReviewItem> cur = RunFullFieldReview(st);
      if (cur.empty()) break;
      const f2f::FieldReviewItem& first = cur.front();
      if (first.kind == f2f::ReviewIssueKind::UnknownCode) {
        const int idx = SurveyPointIndexForId(st, first.primaryPointId);
        REQUIRE(idx >= 0);
        const auto cands = f2f::SuggestFieldCodeCandidates(
            st.drawing.surveyPoints[static_cast<std::size_t>(idx)].rawDescription,
            st.drawing.fieldToFinish.library, 3);
        REQUIRE(!cands.empty());
        f2f::FieldReviewResolution codeFix;
        codeFix.action = f2f::ReviewResolutionAction::SetRawCode;
        codeFix.pointIdA = first.primaryPointId;
        codeFix.newRawCode = cands[0].suggestedRaw;
        codeFix.label = "Fix code to " + cands[0].suggestedRaw;
        REQUIRE(ApplyFieldReviewResolution(st, codeFix, &log));
      } else {
        const auto resolutions = SuggestResolutionsForFieldReviewItem(st, first);
        INFO("No resolution for: " << first.title << " (" << first.reason << ")");
        REQUIRE(!resolutions.empty());
        REQUIRE(ApplyFieldReviewResolution(st, resolutions[0], &log));
      }
      ++steps;
    }
    const std::vector<f2f::FieldReviewItem> remaining = RunFullFieldReview(st);
    INFO("Remaining after " << steps << " fixes: " << remaining.size()
         << (remaining.empty() ? "" : (" first=" + remaining[0].title + " / " + remaining[0].reason)));
    CHECK(remaining.empty());

    // Single undo reverts the last conflict resolution and restores its finding.
    REQUIRE(DoUndo(st, log));
    CHECK(!RunFullFieldReview(st).empty());
  }
}

TEST_CASE("F2F Issue #1862: Fix All preserves rawDescription, persists remembered aliases, and auto-maps on re-import",
          "[f2f][review][workflow][issue1862]") {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path tempDir =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_1862_" + std::to_string(stamp));
  std::filesystem::create_directories(tempDir);
  const std::filesystem::path userLibFile = tempDir / "gosurvey-field-codes.json";
  const std::filesystem::path csvPath = tempDir / "typos.csv";
  {
    std::ofstream out(csvPath, std::ios::binary);
    out << "1,1000,2000,100.0,EPP1 BEG\n"
        << "2,1010,2000,100.1,EPP1\n"
        << "3,1020,2000,100.2,EPP1 END\n"
        << "4,1000,2020,100.0,TCB1 BEG\n"
        << "5,1020,2020,100.2,TCB1 END\n";
  }

  AppCommandState st;
  std::vector<std::string> log;
  std::snprintf(st.surveyImportCsvPath, sizeof(st.surveyImportCsvPath), "%s", csvPath.u8string().c_str());
  st.surveyImportCsvLayoutIdx = 0;
  st.surveyImportCsvSkipFirstRow = false;
  REQUIRE(SurveyCsvImportFile(st, log, /*autoF2fOverride=*/true));
  CHECK(PolylineCount(st) == 0);
  CHECK(RunFullFieldReview(st).size() == 5);

  // Fix All on EPP -> EP with rememberAlias=true fixes all 3 shots in ONE undo step without mutating rawDescription.
  CHECK(FixAllTypoCodeOccurrences(st, "EPP", "EP", /*rememberAlias=*/true, &log) == 3);
  CHECK(PolylineCount(st) == 1);
  CHECK(st.drawing.surveyPoints[0].rawDescription == "EPP1 BEG");
  CHECK(st.drawing.surveyPoints[1].rawDescription == "EPP1");
  CHECK(st.drawing.surveyPoints[2].rawDescription == "EPP1 END");
  CHECK(st.drawing.fieldToFinish.pointCodeOverrides.at(1) == "EP1 BEG");
  CHECK(st.drawing.fieldToFinish.pointCodeOverrides.at(2) == "EP1");
  CHECK(st.drawing.fieldToFinish.pointCodeOverrides.at(3) == "EP1 END");
  REQUIRE(st.drawing.fieldToFinish.library.FindAlias("EPP") != nullptr);
  CHECK(st.drawing.fieldToFinish.library.FindAlias("EPP")->toCode == "EP");

  // Single undo cleanly restores the pre-Fix-All state and flags pending alias sync for external stores.
  st.pendingF2fAliasSync = false;
  REQUIRE(DoUndo(st, log));
  CHECK(PolylineCount(st) == 0);
  CHECK(st.drawing.fieldToFinish.pointCodeOverrides.empty());
  CHECK(st.drawing.fieldToFinish.library.FindAlias("EPP") == nullptr);
  CHECK(st.pendingF2fAliasSync);

  // Explicit empty code override clears active linework on a shot while preserving rawDescription & round-tripping JSON.
  REQUIRE(ApplyFieldCodeOverride(st, 1, "", "", "", &log));
  REQUIRE(st.drawing.fieldToFinish.pointCodeOverrides.count(1) == 1);
  CHECK(st.drawing.fieldToFinish.pointCodeOverrides.at(1).empty());
  CHECK(st.drawing.surveyPoints[0].rawDescription == "EPP1 BEG");
  {
    const std::string emptyOvJson = SerializeGoSurveyJson(st);
    AppCommandState reloaded;
    std::vector<std::string> reloadLog;
    REQUIRE(LoadGoSurveyFromJsonUtf8(reloaded, emptyOvJson, reloadLog));
    REQUIRE(reloaded.drawing.fieldToFinish.pointCodeOverrides.count(1) == 1);
    CHECK(reloaded.drawing.fieldToFinish.pointCodeOverrides.at(1).empty());
  }
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.fieldToFinish.pointCodeOverrides.empty());

  // Re-apply Fix All for both EPP -> EP and TCB -> TBC and verify JSON drawing round-trip preserves overrides & aliases.
  CHECK(FixAllTypoCodeOccurrences(st, "EPP", "EP", /*rememberAlias=*/true, &log) == 3);
  CHECK(FixAllTypoCodeOccurrences(st, "TCB", "TBC", /*rememberAlias=*/true, &log) == 2);
  CHECK(PolylineCount(st) == 2);

  const std::string savedJson = SerializeGoSurveyJson(st);
  AppCommandState loaded;
  std::vector<std::string> loadLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, savedJson, loadLog));
  CHECK(loaded.drawing.surveyPoints[0].rawDescription == "EPP1 BEG");
  CHECK(loaded.drawing.fieldToFinish.pointCodeOverrides.size() == 5);
  REQUIRE(loaded.drawing.fieldToFinish.library.FindAlias("EPP") != nullptr);
  REQUIRE(loaded.drawing.fieldToFinish.library.FindAlias("TCB") != nullptr);

  // Save library (with remembered aliases) to user default and re-import the same CSV into a brand-new drawing.
  std::string err;
  REQUIRE(f2fio::SaveLibraryFile(userLibFile, st.drawing.fieldToFinish.library, &err));

  AppCommandState fresh;
  fresh.drawing.fieldToFinish.library = f2fio::SeedLibraryForNewDrawing("{}", userLibFile);
  std::snprintf(fresh.surveyImportCsvPath, sizeof(fresh.surveyImportCsvPath), "%s", csvPath.u8string().c_str());
  fresh.surveyImportCsvLayoutIdx = 0;
  fresh.surveyImportCsvSkipFirstRow = false;
  REQUIRE(SurveyCsvImportFile(fresh, log, /*autoF2fOverride=*/true));
  // Both strings build automatically on re-import while raw descriptions remain untouched!
  CHECK(PolylineCount(fresh) == 2);
  CHECK(fresh.drawing.surveyPoints[0].rawDescription == "EPP1 BEG");
  CHECK(fresh.drawing.surveyPoints[3].rawDescription == "TCB1 BEG");
  // Auto-mapped notices appear transparently in Field Review (zero UnknownCode items).
  const auto freshReview = RunFullFieldReview(fresh);
  CHECK(freshReview.size() == 5);
  for (const auto& item : freshReview) {
    CHECK(item.kind == f2f::ReviewIssueKind::AutoMappedCode);
  }

  // Deleting a remembered alias reverts its shots back to UnknownCode cleanly.
  REQUIRE(RemoveRememberedTypoAlias(fresh, "EPP", &log));
  CHECK(PolylineCount(fresh) == 1);
  int unknownCount = 0;
  for (const auto& item : RunFullFieldReview(fresh)) {
    if (item.kind == f2f::ReviewIssueKind::UnknownCode) ++unknownCount;
  }
  CHECK(unknownCount == 3);

  std::error_code ec;
  std::filesystem::remove_all(tempDir, ec);
}

TEST_CASE("F2F Issue #1861: RW5 raw observations recompute points, live linework, TIN surface, audit trail, hand-edit guard, and undo",
          "[f2f][rawobs][workflow][issue1861]") {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path tempDir =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_1861_" + std::to_string(stamp));
  std::filesystem::create_directories(tempDir);
  const std::filesystem::path rw5Path = tempDir / "site_raw.rw5";
  {
    std::ofstream out(rw5Path, std::ios::binary);
    out << "JB,NMSITE_1861,DT12-26-2026,TM09:00:00\n"
        << "MO,AD0,UN0,SF1.00000000,EC0,EO0.0,AU0\n"
        << "SP,PN100,N 1000.000,E 2000.000,EL100.000,--CTRL\n"
        << "SP,PN101,N 1200.000,E 2000.000,EL100.000,--CTRL\n"
        << "OC,OP100,N 1000.000,E 2000.000,EL100.000\n"
        << "BK,OP100,BP101,BS0.0000,BC0.0000\n"
        << "LS,HI5.000,HR6.500\n"
        << "SS,OP100,FP201,AR90.0000,ZE90.0000,SD50.000,--EP1 BEG\n"
        << "SS,OP100,FP202,AR60.0000,ZE90.0000,SD80.000,--EP1\n"
        << "SS,OP100,FP203,AR40.0000,ZE90.0000,SD110.000,--EP1 END\n"
        << "SS,OP100,FP299,AR120.0000,ZE90.0000,SD60.000,--TBC1 BEG\n"
        << "SS,OP100,FP300,AR130.0000,ZE90.0000,SD80.000,--TBC1\n"
        << "SS,OP100,FP301,AR140.0000,ZE90.0000,SD100.000,--TBC1\n"
        << "SS,OP100,FP302,AR150.0000,ZE90.0000,SD120.000,--TBC1 END\n";
  }

  AppCommandState st;
  st.drawing.drawingInsUnits = 2;  // Feet
  std::vector<std::string> log;
  std::string err;

  REQUIRE(ImportRw5RawObservations(st, rw5Path.u8string(), /*runAutoF2f=*/true, &log, &err));
  CHECK(err.empty());
  REQUIRE(st.drawing.fieldToFinish.rawObservations.setups.size() == 1);
  REQUIRE(st.drawing.fieldToFinish.rawObservations.shots.size() == 7);
  // Both EP1 and TBC1 polylines are built automatically from the RW5 field codes!
  CHECK(PolylineCount(st) == 2);

  // Create a live Field-to-Finish TIN surface so we verify surface Z follows raw rod-height fixes.
  REQUIRE(CreateOrLinkFieldToFinishSurface(st, "Existing Ground", &log));
  REQUIRE(st.drawing.cadSurfaces.size() == 1);
  REQUIRE(st.drawing.cadSurfaces[0].tin != nullptr);

  auto findPt = [&](int id) -> SurveyPoint* {
    for (SurveyPoint& p : st.drawing.surveyPoints) {
      if (p.id == id) return &p;
    }
    return nullptr;
  };
  auto findPolyZAt = [&](std::string_view keyPrefix, std::size_t vertIdx) -> double {
    const std::size_t polyCount =
        st.drawing.userPolylineOffsets.size() > 1 ? st.drawing.userPolylineOffsets.size() - 1 : 0;
    for (std::size_t pi = 0; pi < polyCount && pi < st.drawing.userPolylineAttrs.size(); ++pi) {
      if (st.drawing.userPolylineAttrs[pi].fieldToFinishKey.rfind(keyPrefix, 0) == 0) {
        const int off = st.drawing.userPolylineOffsets[pi];
        return st.drawing.userPolylineVerts[static_cast<std::size_t>(off + static_cast<int>(vertIdx)) * 3 + 2];
      }
    }
    return -9999.0;
  };

  REQUIRE(findPt(201)->elevation == Catch::Approx(98.5).margin(1e-6));
  REQUIRE(findPt(299)->elevation == Catch::Approx(98.5).margin(1e-6));
  REQUIRE(findPt(300)->elevation == Catch::Approx(98.5).margin(1e-6));
  REQUIRE(findPt(301)->elevation == Catch::Approx(98.5).margin(1e-6));
  REQUIRE(findPt(302)->elevation == Catch::Approx(98.5).margin(1e-6));
  CHECK(findPolyZAt("TBC:1@", 1) == Catch::Approx(98.5).margin(1e-6));

  // Hand-edit Pt 301 before the range fix to verify hand-edit protection.
  findPt(301)->elevation = 105.0;

  // Fix rod height from 6.5 -> 2.0 on range Pt 300..302 with overwriteHandEdited=false:
  // Pt 300 and Pt 302 move by exact +4.50 ft (98.5 -> 103.0), Pt 301 stays 105.0 (preserved),
  // and untouched shots (201..203, 299) stay at 98.500000!
  RawObsRecomputeSummary sum;
  REQUIRE(EditRawShotRodHeightRange(st, 300, 302, 2.0, /*overwriteHandEdited=*/false, "Alice", &log, &sum));
  CHECK(sum.shotsUpdated == 3);
  CHECK(sum.pointsMoved == 2);
  CHECK(sum.skippedHandEdited == 1);
  CHECK(sum.maxDeltaZ == Catch::Approx(4.5).margin(1e-6));

  CHECK(findPt(201)->elevation == Catch::Approx(98.5).margin(1e-9));
  CHECK(findPt(299)->elevation == Catch::Approx(98.5).margin(1e-9));
  CHECK(findPt(300)->elevation == Catch::Approx(103.0).margin(1e-6));
  CHECK(findPt(301)->elevation == Catch::Approx(105.0).margin(1e-6));
  CHECK(findPt(302)->elevation == Catch::Approx(103.0).margin(1e-6));
  // Live F2F 3D polyline vertex Z on TBC1 followed immediately!
  CHECK(findPolyZAt("TBC:1@", 1) == Catch::Approx(103.0).margin(1e-6));
  CHECK(findPolyZAt("TBC:1@", 3) == Catch::Approx(103.0).margin(1e-6));
  // Linked TIN surface rebuilt with elevated vertices!
  double maxTinZ = -1e9;
  const auto& tinV = st.drawing.cadSurfaces[0].tin->vertsXyz;
  for (std::size_t i = 2; i < tinV.size(); i += 3) maxTinZ = std::max(maxTinZ, tinV[i]);
  CHECK(maxTinZ >= 103.0 - 1e-4);

  // Audit trail recorded original=6.5, new=2.0, user="Alice", timestamp, and 3 affected points (1 skipped).
  // Skipped hand-edited point (Pt 301: manual Z=105.0, corrected raw Z=103.0) reports prospective dZ = -2.0!
  REQUIRE(st.drawing.fieldToFinish.rawObservations.auditTrail.size() == 1);
  const auto& ae = st.drawing.fieldToFinish.rawObservations.auditTrail[0];
  CHECK(ae.userName == "Alice");
  CHECK(!ae.timestampIso.empty());
  CHECK(ae.field == "Rod Height (HR)");
  CHECK(ae.originalValue == Catch::Approx(6.5).margin(1e-6));
  CHECK(ae.newValue == Catch::Approx(2.0).margin(1e-6));
  REQUIRE(ae.affectedPoints.size() == 3);
  for (const auto& d : ae.affectedPoints) {
    CHECK(d.hasPreviousHeight);
    CHECK(d.previousHeight == Catch::Approx(6.5).margin(1e-6));
    if (d.pointId == 301) {
      CHECK(d.skippedHandEdited);
      CHECK(d.dZ == Catch::Approx(-2.0).margin(1e-6));
    }
  }

  // Unrelated manually moved point (Pt 201) is NEVER overwritten even when overwriteHandEdited=true on Pt 300..302!
  findPt(201)->elevation = 111.25;
  REQUIRE(DoUndo(st, log));
  CHECK(findPt(300)->elevation == Catch::Approx(98.5).margin(1e-6));
  CHECK(findPt(302)->elevation == Catch::Approx(98.5).margin(1e-6));
  CHECK(findPolyZAt("TBC:1@", 1) == Catch::Approx(98.5).margin(1e-6));
  CHECK(st.drawing.fieldToFinish.rawObservations.auditTrail.empty());

  // Re-apply with overwriteHandEdited=true while Pt 201 is manually moved:
  // Pt 301 recomputes to 103.0, while unrelated Pt 201 keeps its manual 111.25!
  findPt(201)->elevation = 111.25;
  RawObsRecomputeSummary sumForced;
  REQUIRE(EditRawShotRodHeightRange(st, 300, 302, 2.0, /*overwriteHandEdited=*/true, "Bob", &log, &sumForced));
  CHECK(sumForced.pointsMoved == 3);
  CHECK(sumForced.skippedHandEdited == 0);
  CHECK(findPt(301)->elevation == Catch::Approx(103.0).margin(1e-6));
  CHECK(findPt(201)->elevation == Catch::Approx(111.25).margin(1e-6));
  findPt(201)->elevation = 98.5;  // Restore Pt 201 for Setup HI test below.

  // Importing a second RW5 file appends cleanly without wiping out earlier observations or audit trail!
  const std::filesystem::path rw5Path2 = tempDir / "extra_raw.rw5";
  {
    std::ofstream out2(rw5Path2, std::ios::binary);
    out2 << "MO,AD0,UN0,SF1.00000000,EC0,EO0.0,AU0\n"
         << "OC,OP500,N 1500.000,E 2500.000,EL100.000\n"
         << "BK,OP500,BP501,BS0.0000,BC0.0000\n"
         << "LS,HI5.000,HR5.000\n"
         << "SS,OP500,FP502,AR90.0000,ZE90.0000,SD30.000,--MH\n";
  }
  REQUIRE(ImportRw5RawObservations(st, rw5Path2.u8string(), /*runAutoF2f=*/true, &log, &err));
  CHECK(st.drawing.fieldToFinish.rawObservations.setups.size() == 2);
  CHECK(st.drawing.fieldToFinish.rawObservations.shots.size() == 8);
  CHECK(st.drawing.fieldToFinish.rawObservations.auditTrail.size() == 1);
  REQUIRE(DoUndo(st, log));  // Undo second import cleanly before Setup HI check.
  CHECK(st.drawing.fieldToFinish.rawObservations.setups.size() == 1);
  CHECK(st.drawing.fieldToFinish.rawObservations.shots.size() == 7);

  // Setup HI edit lifts every shot on Setup 1 by +0.50 ft (5.0 -> 5.5).
  RawObsRecomputeSummary hiSum;
  REQUIRE(EditRawSetupInstrumentHeight(st, 0, 5.5, /*overwriteHandEdited=*/true, "Bob", &log, &hiSum));
  CHECK(hiSum.pointsMoved == 7);
  CHECK(findPt(201)->elevation == Catch::Approx(99.0).margin(1e-6));
  CHECK(findPt(300)->elevation == Catch::Approx(103.5).margin(1e-6));
  CHECK(st.drawing.fieldToFinish.rawObservations.auditTrail.size() == 2);

  // GoSurvey JSON save/load preserves raw observations, edited HI/HR, and audit trail intact.
  const std::string savedJson = SerializeGoSurveyJson(st);
  AppCommandState loaded;
  std::vector<std::string> loadLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, savedJson, loadLog));
  CHECK(loaded.drawing.fieldToFinish.rawObservations.setups.size() == 1);
  CHECK(loaded.drawing.fieldToFinish.rawObservations.shots.size() == 7);
  CHECK(loaded.drawing.fieldToFinish.rawObservations.auditTrail.size() == 2);
  CHECK(loaded.drawing.fieldToFinish.rawObservations.setups[0].instrumentHeight == Catch::Approx(5.5).margin(1e-6));

  // Verify the tests/fixtures/topo-site-raw.rw5 file imports cleanly, catches the Pt 300 rod-height bust
  // in Field Review, and resolves it cleanly in one EditRawShotRodHeightRange call.
  const std::filesystem::path sampleRw5 =
      std::filesystem::path(__FILE__).parent_path().parent_path() / "tests" / "fixtures" / "topo-site-raw.rw5";
  if (std::filesystem::exists(sampleRw5)) {
    AppCommandState sampleSt;
    sampleSt.drawing.drawingInsUnits = 2;
    std::vector<std::string> sampleLog;
    std::string sampleErr;
    REQUIRE(ImportRw5RawObservations(sampleSt, sampleRw5.u8string(), /*runAutoF2f=*/true, &sampleLog, &sampleErr));
    CHECK(sampleErr.empty());
    CHECK(sampleSt.drawing.fieldToFinish.rawObservations.setups.size() == 2);
    const auto beforeReview = RunFullFieldReview(sampleSt);
    bool sawRodBustAt300 = false;
    for (const auto& item : beforeReview) {
      if (item.kind == f2f::ReviewIssueKind::RodHeightBust && item.primaryPointId == 300) sawRodBustAt300 = true;
    }
    CHECK(sawRodBustAt300);

    RawObsRecomputeSummary sampleSum;
    REQUIRE(EditRawShotRodHeightRange(sampleSt, 300, 303, 2.0, false, "Surveyor", &sampleLog, &sampleSum));
    CHECK(sampleSum.pointsMoved == 4);
    CHECK(sampleSum.maxDeltaZ == Catch::Approx(4.5).margin(1e-6));
    const auto afterReview = RunFullFieldReview(sampleSt);
    bool stillHasRodBust = false;
    for (const auto& item : afterReview) {
      if (item.kind == f2f::ReviewIssueKind::RodHeightBust) stillHasRodBust = true;
    }
    CHECK_FALSE(stillHasRodBust);
  }

  std::error_code ec;
  std::filesystem::remove_all(tempDir, ec);
}

TEST_CASE("F2F Issue #1863: rebuild drawing through a second client standard, preserve points & detached edits, undo, and export side-by-side",
          "[f2f][standard][workflow][issue1863]") {
  AppCommandState st;
  std::vector<std::string> log;
  st.drawing.surveyPoints.push_back(MakeSurveyPt(1, 0.0, 0.0, 100.0, "EP1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(2, 20.0, 0.0, 100.5, "EP1 END"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(3, 0.0, 10.0, 101.0, "FL1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(4, 20.0, 10.0, 101.2, "FL1 END"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(5, 10.0, 5.0, 99.5, "MH"));

  const auto standards = f2f::BuiltInClientStandards();
  REQUIRE(standards.size() >= 3);
  const f2f::FieldCodeLibrary& dotStd = standards[1];   // State DOT / Highway Standard
  const f2f::FieldCodeLibrary& muniStd = standards[2];  // Municipal / Utility Standard

  REQUIRE(RebuildFieldToFinish(st, &log).stringsBuilt == 2);
  REQUIRE(st.drawing.userPolylineAttrs.size() == 2);
  CHECK(st.drawing.userPolylineAttrs[0].layer == "V-ROAD-EDGE");

  // Detach FL1 (simulate a hand-edited polyline) to verify DetachedContentPolicy.
  st.selection = {SelectedEntity{SelectedEntity::Type::Polyline, 1}};
  REQUIRE(DetachSelectedFieldToFinishEntities(st, &log) == 1);
  REQUIRE(st.drawing.fieldToFinish.detachedKeys.size() == 1);
  st.drawing.userPolylineAttrs[1].layer = "HAND-EDITED-LAYER";

  // Snapshot original point coordinates & raw descriptions (must stay bit-for-bit identical!).
  struct PtSnap { int id; double e, n, z; std::string raw; };
  std::vector<PtSnap> origPts;
  for (const auto& p : st.drawing.surveyPoints) origPts.push_back({p.id, p.easting, p.northing, p.elevation, p.rawDescription});

  // 1) Export rejects overwriting the active drawing (both direct path and equivalent relative alias)!
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path tempDir =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_1863_" + std::to_string(stamp));
  std::filesystem::create_directories(tempDir);
  const std::filesystem::path activeDwg = tempDir / "site_active.dxf";
  st.activeDocFilePath = activeDwg.u8string();
  REQUIRE(SaveDrawingDocument(st, activeDwg.u8string().c_str(), log));
  const std::filesystem::path muniOut = tempDir / "site_municipal.dxf";

  StandardRebuildOptions exportOpts;
  exportOpts.detachedPolicy = f2f::DetachedContentPolicy::RelinkAll;
  std::string expErr;
  CHECK_FALSE(ExportDrawingWithCodeLibrary(st, muniStd, exportOpts, activeDwg.u8string(), &log, &expErr));
  CHECK(!expErr.empty());
  const std::filesystem::path relAlias = tempDir / "." / "site_active.dxf";
  expErr.clear();
  CHECK_FALSE(ExportDrawingWithCodeLibrary(st, muniStd, exportOpts, relAlias.u8string(), &log, &expErr));
  CHECK(!expErr.empty());

  // Export a side-by-side deliverable copy using Municipal Standard without touching the active drawing!
  expErr.clear();
  REQUIRE(ExportDrawingWithCodeLibrary(st, muniStd, exportOpts, muniOut.u8string(), &log, &expErr));
  CHECK(expErr.empty());
  CHECK(std::filesystem::exists(muniOut));
  CHECK(std::filesystem::file_size(muniOut) > 100);
  // Active drawing stayed completely untouched on GoSurvey Default!
  CHECK(st.drawing.fieldToFinish.library.name == "GoSurvey Default");

  // 2) Switch active drawing in-place to State DOT Standard with PreserveDetached:
  StandardRebuildOptions preserveOpts;
  preserveOpts.detachedPolicy = f2f::DetachedContentPolicy::PreserveDetached;
  FieldToFinishRebuildSummary dotSum;
  REQUIRE(RebuildDrawingWithCodeLibrary(st, dotStd, preserveOpts, &log, &dotSum));
  CHECK(st.drawing.fieldToFinish.library.name == "State DOT / Highway Standard");
  CHECK(dotSum.stringsBuilt == 1);  // Only live EP1 rebuilt; detached FL1 preserved!
  CHECK(dotSum.symbolsBuilt == 1);  // DOT_MH auto-created and placed!
  REQUIRE(st.drawing.cadBlockRefs.size() == 1);
  CHECK(st.drawing.cadBlockRefs[0].defName == "DOT_MH");
  CHECK(st.drawing.cadBlockRefAttrs[0].layer == "DOT-DRNG-STRC");
  CHECK(st.drawing.surveyPoints[4].labelStyleName == "Elevation and Description");
  // Label style definition must actually be installed in surveyPointLabelStyles with components!
  auto hasLabelStyleDef = [&](const std::string& name) {
    for (const auto& def : st.drawing.surveyPointLabelStyles) {
      if (def.name == name && !def.components.empty()) return true;
    }
    return false;
  };
  CHECK(hasLabelStyleDef("Elevation and Description"));

  bool foundDotEp = false;
  bool foundHandDetached = false;
  for (const auto& a : st.drawing.userPolylineAttrs) {
    if (a.layer == "DOT-RDWY-PAVE") foundDotEp = true;
    if (a.layer == "HAND-EDITED-LAYER" && a.fieldToFinishKey.empty()) foundHandDetached = true;
  }
  CHECK(foundDotEp);
  CHECK(foundHandDetached);

  // Verify every SurveyPoint's ID, E, N, Z, and rawDescription is bit-for-bit identical!
  REQUIRE(st.drawing.surveyPoints.size() == origPts.size());
  for (std::size_t i = 0; i < origPts.size(); ++i) {
    CHECK(st.drawing.surveyPoints[i].id == origPts[i].id);
    CHECK(st.drawing.surveyPoints[i].easting == origPts[i].e);
    CHECK(st.drawing.surveyPoints[i].northing == origPts[i].n);
    CHECK(st.drawing.surveyPoints[i].elevation == origPts[i].z);
    CHECK(st.drawing.surveyPoints[i].rawDescription == origPts[i].raw);
  }

  // 3) Single-step Undo restores GoSurvey Default library, layers, and reverts DOT_MH back to the default utility symbol!
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.fieldToFinish.library.name == "GoSurvey Default");
  REQUIRE(st.drawing.cadBlockRefs.size() == 1);
  CHECK(st.drawing.cadBlockRefs[0].defName == "F2F_UTIL_MH");

  // 4) Switch with RelinkAll replaces the detached hand-edited FL1 (no duplicate!) and installs Municipal label styles!
  StandardRebuildOptions relinkOpts;
  relinkOpts.detachedPolicy = f2f::DetachedContentPolicy::RelinkAll;
  FieldToFinishRebuildSummary muniSum;
  REQUIRE(RebuildDrawingWithCodeLibrary(st, muniStd, relinkOpts, &log, &muniSum));
  CHECK(st.drawing.fieldToFinish.detachedKeys.empty());
  CHECK(st.drawing.fieldToFinish.detachedEntityIds.empty());
  CHECK(muniSum.stringsBuilt == 2);
  CHECK(PolylineCount(st) == 2);  // Detached FL1 was replaced, NOT duplicated!
  for (const auto& a : st.drawing.userPolylineAttrs) {
    CHECK(a.layer != "HAND-EDITED-LAYER");
    CHECK(!a.fieldToFinishKey.empty());
  }
  CHECK(muniSum.symbolsBuilt == 1);
  CHECK(st.drawing.cadBlockRefs[0].defName == "MUNI_MH");
  CHECK(st.drawing.cadBlockRefAttrs[0].layer == "MUNI-SEWER-MH");
  CHECK(st.drawing.surveyPoints[4].labelStyleName == "Point#-Elevation-Description");
  CHECK(hasLabelStyleDef("Point#-Elevation-Description"));

  std::error_code ec;
  std::filesystem::remove_all(tempDir, ec);
}

TEST_CASE("Crossing Field to Finish lines can be settled", "[f2f][surface]") {
  AppCommandState st;
  std::vector<std::string> log;
  st.drawing.surveyPoints = {MakeSurveyPt(1, 0.0, 0.0, 10.0, "EP1 BEG"), MakeSurveyPt(2, 10.0, 10.0, 10.0, "EP1 END"),
                             MakeSurveyPt(3, 10.0, 0.0, 20.0, "EP2 BEG"), MakeSurveyPt(4, 0.0, 10.0, 20.0, "EP2 END")};
  REQUIRE(CreateOrLinkFieldToFinishSurface(st, {}, &log));
  REQUIRE(st.drawing.cadSurfaces[0].breaklines.empty());  // both come from the points
  REQUIRE(SurfaceCrossingRows(st, 0).size() == 1);
  char line[] = "SURFCROSSBL Existing Ground, RESOLVE, 5, 5, HIGHER";
  ProcessCommandLineSubmit(line, sizeof(line), st, log);
  CHECK(SurfaceCrossingRows(st, 0).empty());
  double z = 0.0;
  const CadSurface& surf = st.drawing.cadSurfaces[0];
  REQUIRE(TinSurfaceQuery(surf.tin->vertsXyz, surf.tin->indices).elevationAt(5.0, 5.0, &z));
  CHECK(z == Catch::Approx(20.0).margin(1e-6));
}

TEST_CASE("F2F Issue #1864: automatic arcs are labelled, can be kept straight, and survive undo and save",
          "[f2f][workflow]") {
  AppCommandState st;
  std::vector<std::string> log;
  for (int i = 0; i < 7; ++i) {
    const double a = 15.0 * i * 3.14159265358979323846 / 180.0;
    st.drawing.surveyPoints.push_back(
        MakeSurveyPt(i + 1, 1000.0 + 50.0 * std::cos(a), 2000.0 + 50.0 * std::sin(a), 10.0, "EP1"));
  }
  const auto labelIndex = [](const AppCommandState& s) {
    for (std::size_t i = 0; i < s.drawing.cadAnnotationAttrs.size(); ++i)
      if (s.drawing.cadAnnotationAttrs[i].fieldToFinishKey == "CURVE EP:1@1 1-7") return static_cast<int>(i);
    return -1;
  };
  const auto arcItem = [](const AppCommandState& s) {
    for (const f2f::FieldReviewItem& it : RunFullFieldReview(s))
      if (it.kind == f2f::ReviewIssueKind::FittedArc) return it;
    return f2f::FieldReviewItem{};
  };
  const auto resolve = [&](f2f::ReviewResolutionAction action) {
    for (const auto& r : SuggestResolutionsForFieldReviewItem(st, arcItem(st)))
      if (r.action == action) return ApplyFieldReviewResolution(st, r, &log);
    return false;
  };

  CHECK(RebuildFieldToFinish(st, &log).curvesFitted == 1);
  REQUIRE(labelIndex(st) >= 0);
  CHECK(st.drawing.userPolylineVertsBulge[0] != 0.0);
  const std::uint64_t labelId = st.drawing.cadAnnotationAttrs[labelIndex(st)].id;
  CHECK(st.drawing.cadAnnotations[labelIndex(st)].text == "R=50.00'");
  CHECK(CadEntityFieldToFinishLocked(st, {SelectedEntity::Type::Annotation, labelIndex(st)}));

  // The label follows its setting and keeps its identity.
  st.drawing.fieldToFinish.curveLabels = DrawingContent::CurveLabelContent::RadiusLengthDelta;
  RebuildFieldToFinish(st, &log);
  REQUIRE(labelIndex(st) >= 0);
  CHECK(st.drawing.cadAnnotationAttrs[labelIndex(st)].id == labelId);
  CHECK(st.drawing.cadAnnotations[labelIndex(st)].text == "R=50.00'\nL=78.54'\nD=90\xC2\xB0" "00'00\"");

  // Keep straight: no arc, no label, off the review list; one undo brings all of it back.
  REQUIRE(arcItem(st).relatedPointIds.size() == 7);
  REQUIRE(resolve(f2f::ReviewResolutionAction::KeepStraight));
  CHECK(labelIndex(st) == -1);
  for (const auto b : st.drawing.userPolylineVertsBulge) CHECK(b == 0.0);
  CHECK(arcItem(st).itemKey.empty());

  // The choice is saved with the drawing.
  AppCommandState loaded;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, SerializeGoSurveyJson(st), log));
  CHECK(loaded.drawing.fieldToFinish.straightSpans == st.drawing.fieldToFinish.straightSpans);
  CHECK(loaded.drawing.fieldToFinish.curveLabels == DrawingContent::CurveLabelContent::RadiusLengthDelta);
  CHECK(loaded.drawing.fieldToFinish.library.Find("EP")->arcFit == f2f::ArcFit::HardEdge);
  CHECK(RebuildFieldToFinish(loaded, &log).curvesFitted == 0);

  // Renumbering an end shot keeps the choice.
  loaded.drawing.surveyPoints[6].id = 70;
  MigrateFieldToFinishPointId(loaded, 7, 70);
  CHECK(RebuildFieldToFinish(loaded, &log).curvesFitted == 0);
  CHECK(arcItem(loaded).itemKey.empty());  // and stays off the list

  // So does deleting it, and the choice can still be taken back.
  loaded.drawing.surveyPoints.pop_back();
  CHECK(RebuildFieldToFinish(loaded, &log).curvesFitted == 0);
  CHECK(arcItem(loaded).itemKey.empty());
  RestoreDismissedFieldReviewItems(loaded, &log);
  for (const auto& r : SuggestResolutionsForFieldReviewItem(loaded, arcItem(loaded)))
    CHECK(ApplyFieldReviewResolution(loaded, r, &log));
  CHECK(loaded.drawing.fieldToFinish.straightSpans.empty());

  // Restore dismissed, then draw the arc again.
  RestoreDismissedFieldReviewItems(st, &log);
  REQUIRE(resolve(f2f::ReviewResolutionAction::RestoreArc));
  CHECK(st.drawing.fieldToFinish.straightSpans.empty());
  REQUIRE(labelIndex(st) >= 0);
  REQUIRE(DoUndo(st, log));
  CHECK(labelIndex(st) == -1);
  REQUIRE(DoRedo(st, log));

  // Accept keeps the arc and clears the list.
  REQUIRE(resolve(f2f::ReviewResolutionAction::AcceptArc));
  CHECK(arcItem(st).itemKey.empty());
  CHECK(labelIndex(st) >= 0);

  // The label is locked in Properties, and a pasted copy is ordinary text that leaves the original alone.
  const std::string text = st.drawing.cadAnnotations[labelIndex(st)].text;
  CHECK(propedit::SetTextContent(st, labelIndex(st), "mine").result == propedit::Result::Rejected);
  CHECK(st.drawing.cadAnnotations[labelIndex(st)].text == text);
  const std::uint64_t original = st.drawing.cadAnnotationAttrs[labelIndex(st)].id;
  st.selection = {{SelectedEntity::Type::Annotation, labelIndex(st)}};
  CopySelectionToClipboard(st, log);
  CommitClipboardPasteAt(st, 500.0, 500.0, log);
  const std::size_t withCopy = st.drawing.cadAnnotations.size();
  RebuildFieldToFinish(st, &log);
  CHECK(st.drawing.cadAnnotations.size() == withCopy);
  CHECK(st.drawing.cadAnnotationAttrs[labelIndex(st)].id == original);

  // A detached label is not doubled when its arc grows.
  AppCommandState grown;
  REQUIRE(LoadGoSurveyFromJsonUtf8(grown, SerializeGoSurveyJson(st), log));
  grown.selection = {{SelectedEntity::Type::Annotation, labelIndex(grown)}};
  CHECK(DetachSelectedFieldToFinishEntities(grown, &log) == 1);
  const double next = 105.0 * 3.14159265358979323846 / 180.0;
  grown.drawing.surveyPoints.push_back(
      MakeSurveyPt(8, 1000.0 + 50.0 * std::cos(next), 2000.0 + 50.0 * std::sin(next), 10.0, "EP1"));
  CHECK(RebuildFieldToFinish(grown, &log).curvesFitted == 1);
  for (const EntityAttributes& a : grown.drawing.cadAnnotationAttrs) CHECK(a.fieldToFinishKey.empty());
  grown.drawing.surveyPoints.erase(grown.drawing.surveyPoints.begin());  // now both ends differ
  CHECK(RebuildFieldToFinish(grown, &log).curvesFitted == 1);
  for (const EntityAttributes& a : grown.drawing.cadAnnotationAttrs) CHECK(a.fieldToFinishKey.empty());

  // Detaching the line takes its label along.
  st.selection = {{SelectedEntity::Type::Polyline, 0}};
  DetachSelectedFieldToFinishEntities(st, &log);
  const std::size_t labels = st.drawing.cadAnnotations.size();
  RebuildFieldToFinish(st, &log);
  CHECK(labelIndex(st) == -1);
  CHECK(st.drawing.cadAnnotations.size() == labels);
}

TEST_CASE("F2F Issue #1864: the arc setting round-trips and is off in older files", "[f2f][io]") {
  f2f::FieldCodeLibrary lib = f2f::DefaultFieldCodeLibrary();
  std::string err;
  f2f::FieldCodeLibrary back;
  REQUIRE(f2fio::LibraryFromJsonString(f2fio::LibraryToJsonString(lib), &back, &err));
  CHECK(back == lib);
  REQUIRE(f2fio::LibraryFromJsonString(R"({"entries":[{"code":"EP","kind":"Line"}]})", &back, &err));
  CHECK(back.Find("EP")->arcFit == f2f::ArcFit::Off);

  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path base =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_arc_" + std::to_string(stamp));
  for (const char* ext : {".csv", ".xlsx"}) {
    const std::filesystem::path file = base.string() + ext;
    REQUIRE((std::string(ext) == ".csv" ? f2fio::ExportLibraryToCsvFile(file, lib, &err)
                                         : f2fio::ExportLibraryToXlsxFile(file, lib, &err)));
    f2fio::CodeLibraryImportResult res;
    REQUIRE(f2fio::ImportCodeLibraryFile(file, &res, &err));
    CHECK(res.library.Find("EP")->arcFit == f2f::ArcFit::HardEdge);
    CHECK(res.library.Find("SHLD")->arcFit == f2f::ArcFit::SoftEdge);
    CHECK(res.library.Find("FNC")->arcFit == f2f::ArcFit::Off);
    std::error_code ec;
    std::filesystem::remove(file, ec);
  }
}

TEST_CASE("F2F Issue #1865: squared buildings review, keep-unsquared persistence, undo and RECT polylines",
          "[f2f][workflow]") {
  AppCommandState st;
  std::vector<std::string> log;
  // Slightly noisy 40x25 building.
  st.drawing.surveyPoints.push_back(MakeSurveyPt(101, 0.0, 0.0, 10.0, "BLDG1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(102, 40.0, 0.20, 10.0, "BLDG1"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(103, 39.85, 25.05, 10.0, "BLDG1"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(104, 0.12, 24.90, 10.0, "BLDG1 CLO"));

  const auto bldgItem = [](const AppCommandState& s) {
    for (const f2f::FieldReviewItem& it : RunFullFieldReview(s))
      if (it.kind == f2f::ReviewIssueKind::SquaredBuilding) return it;
    return f2f::FieldReviewItem{};
  };
  const auto resolve = [&](AppCommandState& target, f2f::ReviewResolutionAction action) {
    for (const auto& r : SuggestResolutionsForFieldReviewItem(target, bldgItem(target)))
      if (r.action == action) return ApplyFieldReviewResolution(target, r, &log);
    return false;
  };

  CHECK(RebuildFieldToFinish(st, &log).buildingsSquared == 1);
  REQUIRE(st.drawing.userPolylineVerts.size() == 12);
  // Raw survey points are untouched while the generated polyline corner moved to exact 90 degrees.
  CHECK(st.drawing.surveyPoints[1].northing == Catch::Approx(0.20));
  CHECK(std::fabs(st.drawing.userPolylineVerts[4] - 0.20) > 0.01);

  // Field Review lists the squared building with residuals.
  const f2f::FieldReviewItem reviewIt = bldgItem(st);
  REQUIRE_FALSE(reviewIt.itemKey.empty());
  CHECK(reviewIt.relatedPointIds == std::vector<int>({101, 102, 103, 104}));

  // Keep as surveyed restores raw polyline vertices, clears review item, and persists through JSON save/load.
  REQUIRE(resolve(st, f2f::ReviewResolutionAction::KeepUnsquared));
  CHECK(st.drawing.userPolylineVerts[4] == Catch::Approx(0.20).margin(1e-9));
  CHECK(bldgItem(st).itemKey.empty());

  AppCommandState loaded;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, SerializeGoSurveyJson(st), log));
  CHECK(loaded.drawing.fieldToFinish.unsquaredBuildings == st.drawing.fieldToFinish.unsquaredBuildings);
  CHECK(loaded.drawing.fieldToFinish.library.Find("BLDG")->squareCorners);
  CHECK(RebuildFieldToFinish(loaded, &log).buildingsSquared == 0);

  // Renumbering and deleting a shot preserve the keep-unsquared decision.
  loaded.drawing.surveyPoints[3].id = 404;
  MigrateFieldToFinishPointId(loaded, 104, 404);
  CHECK(RebuildFieldToFinish(loaded, &log).buildingsSquared == 0);
  CHECK(bldgItem(loaded).itemKey.empty());
  loaded.drawing.surveyPoints.pop_back();
  CHECK(RebuildFieldToFinish(loaded, &log).buildingsSquared == 0);

  // Restore dismissed + Restore squaring brings squaring back, and undo/redo toggles it cleanly.
  RestoreDismissedFieldReviewItems(st, &log);
  REQUIRE(resolve(st, f2f::ReviewResolutionAction::RestoreSquaring));
  CHECK(st.drawing.fieldToFinish.unsquaredBuildings.empty());
  CHECK(std::fabs(st.drawing.userPolylineVerts[4] - 0.20) > 0.01);
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.userPolylineVerts[4] == Catch::Approx(0.20).margin(1e-9));
  REQUIRE(DoRedo(st, log));

  // Accept clears the item while keeping the squared polyline.
  REQUIRE(resolve(st, f2f::ReviewResolutionAction::AcceptSquaredBuilding));
  CHECK(bldgItem(st).itemKey.empty());
  CHECK(std::fabs(st.drawing.userPolylineVerts[4] - 0.20) > 0.01);

  // 2-shot RECT produces a closed 4-vertex CAD polyline alongside existing buildings.
  st.drawing.surveyPoints.push_back(MakeSurveyPt(201, 100.0, 0.0, 10.0, "BLDG2 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(202, 130.0, 0.0, 10.0, "BLDG2 RECT 20"));
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  REQUIRE(st.drawing.userPolylineOffsets.size() == 3);
  CHECK(st.drawing.userPolylineClosed[1] == 1u);
  CHECK((st.drawing.userPolylineOffsets[2] - st.drawing.userPolylineOffsets[1]) == 4);
}

TEST_CASE("F2F Issue #1865: squareCorners round-trips across JSON/CSV/XLSX and defaults off in older files",
          "[f2f][io]") {
  f2f::FieldCodeLibrary lib = f2f::DefaultFieldCodeLibrary();
  std::string err;
  f2f::FieldCodeLibrary back;
  REQUIRE(f2fio::LibraryFromJsonString(f2fio::LibraryToJsonString(lib), &back, &err));
  CHECK(back == lib);
  REQUIRE(f2fio::LibraryFromJsonString(R"({"entries":[{"code":"BLDG","kind":"Line"}]})", &back, &err));
  CHECK_FALSE(back.Find("BLDG")->squareCorners);

  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path base =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_square_" + std::to_string(stamp));
  for (const char* ext : {".csv", ".xlsx"}) {
    const std::filesystem::path file = base.string() + ext;
    REQUIRE((std::string(ext) == ".csv" ? f2fio::ExportLibraryToCsvFile(file, lib, &err)
                                         : f2fio::ExportLibraryToXlsxFile(file, lib, &err)));
    f2fio::CodeLibraryImportResult res;
    REQUIRE(f2fio::ImportCodeLibraryFile(file, &res, &err));
    CHECK(res.library.Find("BLDG")->squareCorners);
    CHECK_FALSE(res.library.Find("FNC")->squareCorners);
    std::error_code ec;
    std::filesystem::remove(file, ec);
  }
}

TEST_CASE("F2F Issue #1866: utility structures, 3D pipes, arrows, labels, live table, F2FCONNECTPIPE, and detach",
          "[f2f][workflow]") {
  AppCommandState st;
  std::vector<std::string> log;
  st.drawing.surveyPoints.push_back(MakeSurveyPt(101, 0.0, 0.0, 100.0, "MH INV E 95.0 18RCP / STM1 BEG"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(102, 100.0, 0.0, 99.5, "CB INV W 93.0 18RCP / STM1 END"));
  // Include a non-structure point to test F2FCONNECTPIPE validation.
  st.drawing.surveyPoints.push_back(MakeSurveyPt(103, 50.0, 50.0, 101.0, "GS"));

  const FieldToFinishRebuildSummary sum = RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(sum.utilityStructures == 2);
  CHECK(sum.utilityPipes == 1);

  // Auto-created F2F_UTIL_MH and F2F_UTIL_CB block symbols placed at structure rim elevations.
  REQUIRE(st.drawing.cadBlockRefs.size() == 2);
  CHECK(st.drawing.cadBlockRefs[0].defName == "F2F_UTIL_MH");
  CHECK(st.drawing.cadBlockRefs[1].defName == "F2F_UTIL_CB");
  CHECK(f2f::ParseFieldToFinishKey(st.drawing.cadBlockRefAttrs[0].fieldToFinishKey).isUtilitySymbol);

  // Managed 3D invert-to-invert pipe polyline (Z=95.0 -> Z=93.0) + downhill flow arrow polyline + slope MTEXT label.
  int pipeIdx = -1, arrowIdx = -1;
  const std::size_t polyCount =
      st.drawing.userPolylineOffsets.size() > 1 ? st.drawing.userPolylineOffsets.size() - 1 : 0;
  for (std::size_t i = 0; i < polyCount; ++i) {
    const auto pk = f2f::ParseFieldToFinishKey(st.drawing.userPolylineAttrs[i].fieldToFinishKey);
    if (pk.isUtilityPipe) pipeIdx = static_cast<int>(i);
    if (pk.isUtilityArrow) arrowIdx = static_cast<int>(i);
  }
  REQUIRE(pipeIdx >= 0);
  REQUIRE(arrowIdx >= 0);
  const int pStart = st.drawing.userPolylineOffsets[static_cast<std::size_t>(pipeIdx)];
  CHECK(st.drawing.userPolylineVerts[static_cast<std::size_t>(pStart) * 3 + 2] == Catch::Approx(95.0));
  CHECK(st.drawing.userPolylineVerts[static_cast<std::size_t>(pStart + 1) * 3 + 2] == Catch::Approx(93.0));

  int labelIdx = -1;
  for (std::size_t i = 0; i < st.drawing.cadAnnotations.size(); ++i) {
    if (f2f::ParseFieldToFinishKey(st.drawing.cadAnnotationAttrs[i].fieldToFinishKey).isUtilityLabel) {
      labelIdx = static_cast<int>(i);
    }
  }
  REQUIRE(labelIdx >= 0);
  CHECK(st.drawing.cadAnnotations[static_cast<std::size_t>(labelIdx)].text.find("18\" RCP") != std::string::npos);
  CHECK(st.drawing.cadAnnotations[static_cast<std::size_t>(labelIdx)].text.find("2.00%") != std::string::npos);

  // F2FSTRUCTTABLE places a live CadTable that auto-updates when an invert changes, survives JSON save/load, and undoes cleanly.
  REQUIRE(PlaceUtilityStructureTable(st, "200 100", log));
  REQUIRE(st.drawing.cadTables.size() == 1);
  CHECK(st.drawing.cadTables[0].utilityStructureTable);
  CHECK(st.drawing.cadTables[0].cols == 6);
  const auto tableHasText = [](const CadTable& t, const char* needle) {
    for (const std::string& cell : t.cells)
      if (cell.find(needle) != std::string::npos) return true;
    return false;
  };
  CHECK(tableHasText(st.drawing.cadTables[0], "2.00%"));

  // Update Pt 102 invert -> 94.0 (1.00% slope) and rebuild; live table refreshes automatically.
  st.drawing.surveyPoints[1].rawDescription = "CB INV W 94.0 18RCP / STM1 END";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(tableHasText(st.drawing.cadTables[0], "1.00%"));
  CHECK_FALSE(tableHasText(st.drawing.cadTables[0], "2.00%"));

  // F2FCONNECTPIPE rejects non-structure endpoints, connects two structures, flips via Field Review, and round-trips through JSON.
  CHECK_FALSE(ConnectUtilityPipeCommand(st, "101 103 12PVC", log));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(104, 100.0, 50.0, 100.0, "MH INV S 96.0 12PVC"));
  REQUIRE(ConnectUtilityPipeCommand(st, "102 104 12PVC", log));  // 94.0 -> 96.0 is reverse slope!
  REQUIRE(st.drawing.fieldToFinish.utilityPipeLinks.size() == 1);

  const auto review = RunFullFieldReview(st);
  const f2f::FieldReviewItem* revItem = nullptr;
  for (const f2f::FieldReviewItem& it : review)
    if (it.kind == f2f::ReviewIssueKind::UtilityPipeSlope) revItem = &it;
  REQUIRE(revItem != nullptr);
  const auto res = SuggestResolutionsForFieldReviewItem(st, *revItem);
  REQUIRE_FALSE(res.empty());
  REQUIRE(res[0].action == f2f::ReviewResolutionAction::FlipManualUtilityPipe);
  REQUIRE(ApplyFieldReviewResolution(st, res[0], &log));
  CHECK(st.drawing.fieldToFinish.utilityPipeLinks[0].fromPointId == 104);
  CHECK(st.drawing.fieldToFinish.utilityPipeLinks[0].toPointId == 102);
  CHECK(RunFullFieldReview(st).empty());

  // JSON round-trip preserves utilityStructureTable and manual utilityPipeLinks.
  AppCommandState loaded;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, SerializeGoSurveyJson(st), log));
  REQUIRE(loaded.drawing.cadTables.size() == 1);
  CHECK(loaded.drawing.cadTables[0].utilityStructureTable);
  REQUIRE(loaded.drawing.fieldToFinish.utilityPipeLinks.size() == 1);
  CHECK(loaded.drawing.fieldToFinish.utilityPipeLinks[0].fromPointId == 104);
  CHECK(loaded.drawing.fieldToFinish.utilityPipeLinks[0].material == "PVC");

  // Point renumbering migrates manual pipe link endpoints cleanly.
  loaded.drawing.surveyPoints[3].id = 204;
  MigrateFieldToFinishPointId(loaded, 104, 204);
  CHECK(loaded.drawing.fieldToFinish.utilityPipeLinks[0].fromPointId == 204);
  CHECK(RebuildFieldToFinish(loaded, &log, /*forceEvenIfAutoOff=*/true).utilityPipes == 2);

  // Detaching a pipe polyline detaches its arrow and label together so rebuild doesn't recreate duplicates.
  int detachPipeIdx = -1;
  const std::size_t loadedPolys =
      loaded.drawing.userPolylineOffsets.size() > 1 ? loaded.drawing.userPolylineOffsets.size() - 1 : 0;
  for (std::size_t i = 0; i < loadedPolys; ++i) {
    if (loaded.drawing.userPolylineAttrs[i].fieldToFinishKey == "UTILPIPE:101-102") {
      detachPipeIdx = static_cast<int>(i);
      break;
    }
  }
  REQUIRE(detachPipeIdx >= 0);
  loaded.selection = {{SelectedEntity::Type::Polyline, detachPipeIdx}};
  CHECK(DetachSelectedFieldToFinishEntities(loaded, &log) == 3);  // pipe + arrow + label
  RebuildFieldToFinish(loaded, &log, /*forceEvenIfAutoOff=*/true);
  for (const EntityAttributes& a : loaded.drawing.userPolylineAttrs)
    CHECK(a.fieldToFinishKey != "UTILPIPE:101-102");

  // F2FCONNECTPIPE REMOVE removes the manual pipe link.
  REQUIRE(ConnectUtilityPipeCommand(st, "REMOVE 104 102", log));
  CHECK(st.drawing.fieldToFinish.utilityPipeLinks.empty());

  // Non-feet drawing units (e.g. km=7, unitless=0) format structure table cleanly without false foot marks.
  st.drawing.drawingInsUnits = 7;  // kilometers
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(tableHasText(st.drawing.cadTables[0], " km"));
  CHECK_FALSE(tableHasText(st.drawing.cadTables[0], "'"));

  // Out-of-range sizeInches loaded from JSON is clamped/rejected safely to 0.
  AppCommandState clamped;
  st.drawing.fieldToFinish.utilityPipeLinks.push_back({101, 102, 18.0, "RCP"});
  std::string badJson = SerializeGoSurveyJson(st);
  const std::size_t keyPos = badJson.find("\"sizeInches\"");
  REQUIRE(keyPos != std::string::npos);
  const std::size_t colonPos = badJson.find(':', keyPos);
  const std::size_t endPos = badJson.find_first_of(",}", colonPos + 1);
  REQUIRE(colonPos != std::string::npos);
  REQUIRE(endPos != std::string::npos);
  badJson.replace(colonPos + 1, endPos - (colonPos + 1), " 1e20");
  REQUIRE(LoadGoSurveyFromJsonUtf8(clamped, badJson, log));
  REQUIRE(clamped.drawing.fieldToFinish.utilityPipeLinks.size() == 1);
  CHECK(clamped.drawing.fieldToFinish.utilityPipeLinks[0].sizeInches == Catch::Approx(0.0));
}

TEST_CASE("F2F Issue #1866: utilityStructure round-trips across JSON/CSV/XLSX and defaults off in older files",
          "[f2f][io]") {
  f2f::FieldCodeLibrary lib = f2f::DefaultFieldCodeLibrary();
  std::string err;
  f2f::FieldCodeLibrary back;
  REQUIRE(f2fio::LibraryFromJsonString(f2fio::LibraryToJsonString(lib), &back, &err));
  CHECK(back == lib);
  REQUIRE(f2fio::LibraryFromJsonString(R"({"entries":[{"code":"MH","kind":"Point"}]})", &back, &err));
  CHECK_FALSE(back.Find("MH")->utilityStructure);

  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path base =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_util_" + std::to_string(stamp));
  for (const char* ext : {".csv", ".xlsx"}) {
    const std::filesystem::path file = base.string() + ext;
    REQUIRE((std::string(ext) == ".csv" ? f2fio::ExportLibraryToCsvFile(file, lib, &err)
                                         : f2fio::ExportLibraryToXlsxFile(file, lib, &err)));
    f2fio::CodeLibraryImportResult res;
    REQUIRE(f2fio::ImportCodeLibraryFile(file, &res, &err));
    CHECK(res.library.Find("MH")->utilityStructure);
    CHECK(res.library.Find("CB")->utilityStructure);
    CHECK_FALSE(res.library.Find("HYD")->utilityStructure);
    std::error_code ec;
    std::filesystem::remove(file, ec);
  }
}

TEST_CASE("F2F Issue #1867: scaled tree symbols, canopy circles, MTEXT labels, live F2FTREETABLE, and detach",
          "[f2f][workflow]") {
  AppCommandState st;
  std::vector<std::string> log;
  st.drawing.surveyPoints.push_back(MakeSurveyPt(301, 0.0, 0.0, 100.0, "TREE 18 LO GOOD"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(302, 60.0, 0.0, 101.0, "TREE 12+10 PN D22 DEAD"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(303, 120.0, 0.0, 102.0, "TREE 24 RareOak"));

  const FieldToFinishRebuildSummary sum = RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(sum.treesBuilt == 3);

  // Auto-created F2F_TREE (deciduous) and F2F_TREE_CONIFER (pine) symbols scaled to trunk DBH.
  REQUIRE(st.drawing.cadBlockRefs.size() == 3);
  CHECK(st.drawing.cadBlockRefs[0].defName == "F2F_TREE");
  CHECK(st.drawing.cadBlockRefs[1].defName == "F2F_TREE_CONIFER");
  CHECK(st.drawing.cadBlockRefs[2].defName == "F2F_TREE");
  CHECK(st.drawing.cadBlockRefs[2].xf.sx == Catch::Approx(24.0 / 18.0 * st.drawing.cadBlockRefs[0].xf.sx));
  CHECK(f2f::ParseFieldToFinishKey(st.drawing.cadBlockRefAttrs[0].fieldToFinishKey).isTreeSymbol);

  // Managed canopy circles: ratio fallback (18', 24') and explicit dripline (22').
  REQUIRE(st.drawing.circleCount() == 3);
  CHECK(st.drawing.circle(0).r == Catch::Approx(18.0));
  CHECK(st.drawing.circle(1).r == Catch::Approx(22.0));
  CHECK(st.drawing.circle(2).r == Catch::Approx(24.0));
  CHECK(f2f::ParseFieldToFinishKey(st.drawing.userCircleAttrs[0].fieldToFinishKey).isTreeCanopy);

  // Managed upright MTEXT tree labels (beside any survey-point label MTEXTs).
  // By default on tree shots, tree labels are ON and main survey-point labels are OFF.
  auto countLabels = [](const AppCommandState& s, int* outTreeLabels, int* outPointLabels) {
    int tl = 0, pl = 0;
    for (std::size_t i = 0; i < s.drawing.cadAnnotations.size(); ++i) {
      if (f2f::ParseFieldToFinishKey(s.drawing.cadAnnotationAttrs[i].fieldToFinishKey).isTreeLabel) ++tl;
      if (s.drawing.cadAnnotations[i].surveyPointLabelForId >= 0) ++pl;
    }
    *outTreeLabels = tl;
    *outPointLabels = pl;
  };
  int treeLblCount = 0, ptLblCount = 0;
  countLabels(st, &treeLblCount, &ptLblCount);
  CHECK(treeLblCount == 3);
  CHECK(ptLblCount == 0);
  CHECK(st.drawing.surveyPoints[0].labelSuppressed);
  CHECK(st.drawing.fieldToFinish.autoSuppressedPointLabels.count(301) == 1);

  std::vector<std::string> treeLabels;
  for (std::size_t i = 0; i < st.drawing.cadAnnotations.size(); ++i) {
    if (f2f::ParseFieldToFinishKey(st.drawing.cadAnnotationAttrs[i].fieldToFinishKey).isTreeLabel) {
      treeLabels.push_back(st.drawing.cadAnnotations[i].text);
    }
  }
  REQUIRE(treeLabels.size() == 3);
  CHECK(treeLabels[0] == "18\" Live Oak (Good)");
  CHECK(treeLabels[1] == "12\"+10\" Pine (Dead)");
  CHECK(treeLabels[2] == "24\" RareOak");

  // Both labels ON -> main survey-point labels return while tree labels stay.
  st.drawing.fieldToFinish.library.treeShowPointLabel = true;
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  countLabels(st, &treeLblCount, &ptLblCount);
  CHECK(treeLblCount == 3);
  CHECK(ptLblCount == 3);
  CHECK_FALSE(st.drawing.surveyPoints[0].labelSuppressed);

  // Tree labels OFF, main point labels ON.
  st.drawing.fieldToFinish.library.treeShowLabel = false;
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  countLabels(st, &treeLblCount, &ptLblCount);
  CHECK(treeLblCount == 0);
  CHECK(ptLblCount == 3);

  // Both labels OFF.
  st.drawing.fieldToFinish.library.treeShowPointLabel = false;
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  countLabels(st, &treeLblCount, &ptLblCount);
  CHECK(treeLblCount == 0);
  CHECK(ptLblCount == 0);
  CHECK(st.drawing.surveyPoints[0].labelSuppressed);

  // Restore default (tree labels ON, main point labels OFF).
  st.drawing.fieldToFinish.library.treeShowLabel = true;
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  countLabels(st, &treeLblCount, &ptLblCount);
  CHECK(treeLblCount == 3);
  CHECK(ptLblCount == 0);

  // F2FTREETABLE places a live CadTable that auto-refreshes when a shot changes, persists in JSON, and undoes cleanly.
  REQUIRE(PlaceTreeTable(st, "200 100", log));
  REQUIRE(st.drawing.cadTables.size() == 1);
  CHECK(st.drawing.cadTables[0].treeTable);
  CHECK(st.drawing.cadTables[0].cols == 5);
  const auto tableHas = [](const CadTable& t, const char* needle) {
    for (const std::string& cell : t.cells)
      if (cell.find(needle) != std::string::npos) return true;
    return false;
  };
  CHECK(tableHas(st.drawing.cadTables[0], "Live Oak"));
  CHECK(tableHas(st.drawing.cadTables[0], "15.6\" eq"));
  CHECK(tableHas(st.drawing.cadTables[0], "RareOak"));

  // Edit Pt 301 to 30" White Oak and rebuild -> live tree table updates automatically.
  st.drawing.surveyPoints[0].rawDescription = "TREE 30 WO PROTECTED";
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(tableHas(st.drawing.cadTables[0], "White Oak"));
  CHECK(tableHas(st.drawing.cadTables[0], "Protected"));
  CHECK_FALSE(tableHas(st.drawing.cadTables[0], "Live Oak"));

  // JSON round-trip preserves treeTable, custom treeSpecies, treeCanopyRatio, label flags, and autoSuppressedPointLabels.
  st.drawing.fieldToFinish.library.treeCanopyRatio = 1.5;
  st.drawing.fieldToFinish.library.treeSpecies.push_back({"ROK", "Rare Custom Oak", false});
  AppCommandState loaded;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, SerializeGoSurveyJson(st), log));
  REQUIRE(loaded.drawing.cadTables.size() == 1);
  CHECK(loaded.drawing.cadTables[0].treeTable);
  CHECK(loaded.drawing.fieldToFinish.library.treeCanopyRatio == Catch::Approx(1.5));
  CHECK(loaded.drawing.fieldToFinish.library.treeShowLabel);
  CHECK_FALSE(loaded.drawing.fieldToFinish.library.treeShowPointLabel);
  CHECK(loaded.drawing.fieldToFinish.autoSuppressedPointLabels.count(301) == 1);
  // Re-coding a tree shot to a non-tree code restores its F2F-suppressed main point label.
  {
    AppCommandState recode;
    REQUIRE(LoadGoSurveyFromJsonUtf8(recode, SerializeGoSurveyJson(st), log));
    recode.drawing.surveyPoints[2].rawDescription = "MH RIM 102";
    RebuildFieldToFinish(recode, &log, /*forceEvenIfAutoOff=*/true);
    CHECK_FALSE(recode.drawing.surveyPoints[2].labelSuppressed);
    CHECK(recode.drawing.fieldToFinish.autoSuppressedPointLabels.count(303) == 0);
  }
  bool foundCustomSpecies = false;
  for (const auto& sp : loaded.drawing.fieldToFinish.library.treeSpecies)
    if (sp.code == "ROK" && sp.fullName == "Rare Custom Oak") foundCustomSpecies = true;
  CHECK(foundCustomSpecies);

  // Detaching a tree symbol detaches its canopy circle and label together (3 entities) so rebuild doesn't duplicate them.
  const std::size_t annBeforeDetach = loaded.drawing.cadAnnotations.size();
  loaded.selection = {{SelectedEntity::Type::BlockRef, 0}};
  CHECK(DetachSelectedFieldToFinishEntities(loaded, &log) == 3);
  RebuildFieldToFinish(loaded, &log, /*forceEvenIfAutoOff=*/true);
  CHECK(loaded.drawing.cadBlockRefs.size() == 3);  // 1 detached + 2 live, no duplicate!
  CHECK(loaded.drawing.circleCount() == 3);
  CHECK(loaded.drawing.cadAnnotations.size() == annBeforeDetach);

  // F2FRELINK clears detached keys and restores live managed symbols for all 3 trees.
  RelinkAndRebuildFieldToFinish(loaded, &log);
  CHECK(loaded.drawing.fieldToFinish.detachedKeys.empty());
  int liveTreeSyms = 0;
  for (const EntityAttributes& a : loaded.drawing.cadBlockRefAttrs)
    if (f2f::ParseFieldToFinishKey(a.fieldToFinishKey).isTreeSymbol) ++liveTreeSyms;
  CHECK(liveTreeSyms == 3);
}

TEST_CASE("F2F Issue #1867: treeFeature, treeSpecies, and treeCanopyRatio round-trip across JSON/CSV/XLSX",
          "[f2f][io]") {
  f2f::FieldCodeLibrary lib = f2f::DefaultFieldCodeLibrary();
  lib.treeCanopyRatio = 1.25;
  lib.treeShowLabel = false;
  lib.treeShowPointLabel = true;
  std::string err;
  f2f::FieldCodeLibrary back;
  REQUIRE(f2fio::LibraryFromJsonString(f2fio::LibraryToJsonString(lib), &back, &err));
  CHECK(back == lib);
  REQUIRE(f2fio::LibraryFromJsonString(R"({"entries":[{"code":"TREE","kind":"Point"}]})", &back, &err));
  CHECK_FALSE(back.Find("TREE")->treeFeature);
  CHECK(back.treeCanopyRatio == Catch::Approx(1.0));
  CHECK(back.treeShowLabel);
  CHECK_FALSE(back.treeShowPointLabel);

  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path base =
      std::filesystem::temp_directory_path() / ("gosurvey_f2f_tree_" + std::to_string(stamp));
  for (const char* ext : {".csv", ".xlsx"}) {
    const std::filesystem::path file = base.string() + ext;
    REQUIRE((std::string(ext) == ".csv" ? f2fio::ExportLibraryToCsvFile(file, lib, &err)
                                         : f2fio::ExportLibraryToXlsxFile(file, lib, &err)));
    f2fio::CodeLibraryImportResult res;
    REQUIRE(f2fio::ImportCodeLibraryFile(file, &res, &err));
    CHECK(res.library.Find("TREE")->treeFeature);
    CHECK_FALSE(res.library.Find("MH")->treeFeature);
    std::error_code ec;
    std::filesystem::remove(file, ec);
  }
}

TEST_CASE("Issue #1868: field photos folder match, Photos/ copy dedup, JSON save/reopen, and point renumbering",
          "[f2f][workflow][photos]") {
  namespace fs = std::filesystem;
  namespace gs_photos = GoSurvey::Survey;

  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const fs::path root = fs::temp_directory_path() / ("gosurvey_photos_1868_" + std::to_string(stamp));
  const fs::path srcDir = root / "crew_camera";
  const fs::path jobDir = root / "job_drawing";
  std::error_code ec;
  fs::create_directories(srcDir, ec);
  fs::create_directories(jobDir, ec);

  auto writeTinyJpeg = [](const fs::path& p, std::uint8_t tagByte) {
    std::ofstream out(p, std::ios::binary);
    const std::uint8_t bytes[] = {0xFF, 0xD8, 0xFF, 0xFE, 0x00, 0x04, 'G', tagByte, 0xFF, 0xD9};
    out.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
  };
  writeTinyJpeg(srcDir / "214.jpg", 'A');
  writeTinyJpeg(srcDir / "PT214_2.jpg", 'B');
  writeTinyJpeg(srcDir / "note_unmatched.jpg", 'C');

  AppCommandState st;
  std::vector<std::string> log;
  st.activeDocFilePath = (jobDir / "site.gs").generic_u8string();
  st.drawing.surveyPoints.push_back(MakeSurveyPt(214, 100.0, 200.0, 50.0, "MH"));
  st.drawing.surveyPoints.push_back(MakeSurveyPt(215, 140.0, 210.0, 51.0, "CB"));

  const std::vector<std::string> scanned = ScanFieldPhotoFolder(srcDir.generic_u8string());
  REQUIRE(scanned.size() == 3);

  const gs_photos::PhotoMatchReport report = MatchFieldPhotoFiles(st, scanned, 25.0);
  CHECK(report.matchedCount == 2);
  CHECK(report.unmatchedCount == 1);

  std::vector<FieldPhotoAssignRequest> reqs;
  for (const auto& e : report.entries) {
    if (e.status == gs_photos::PhotoMatchStatus::Matched) {
      FieldPhotoAssignRequest r;
      r.sourcePath = e.input.sourcePath;
      r.pointId = e.matchedPointId;
      r.matchSource = e.source;
      r.exif = e.input.exif;
      reqs.push_back(std::move(r));
    }
  }

  REQUIRE(AttachFieldPhotos(st, reqs, log) == 2);
  REQUIRE(st.drawing.fieldPhotos.size() == 2);
  CHECK(st.drawing.fieldPhotos[0].relativePath.rfind("Photos/", 0) == 0);
  CHECK(fs::exists(jobDir / fs::u8path(st.drawing.fieldPhotos[0].relativePath)));
  CHECK_FALSE(ResolveFieldPhotoAbsolutePath(st, st.drawing.fieldPhotos[0]).empty());

  // Re-attaching the exact same photo to Pt 214 deduplicates cleanly (0 added).
  CHECK(AttachFieldPhotos(st, {reqs[0]}, log) == 0);
  CHECK(st.drawing.fieldPhotos.size() == 2);

  // Caption edit & JSON save/reopen preserve relative paths and metadata.
  const std::string linkId = st.drawing.fieldPhotos[0].id;
  REQUIRE(UpdateFieldPhotoCaption(st, linkId, "North rim lid", log));

  AppCommandState loaded;
  loaded.activeDocFilePath = st.activeDocFilePath;
  REQUIRE(LoadGoSurveyFromJsonUtf8(loaded, SerializeGoSurveyJson(st), log));
  REQUIRE(loaded.drawing.fieldPhotos.size() == 2);
  CHECK(loaded.drawing.fieldPhotos[0].pointId == 214);
  CHECK(loaded.drawing.fieldPhotos[0].relativePath == st.drawing.fieldPhotos[0].relativePath);
  CHECK(loaded.drawing.fieldPhotos[0].caption == "North rim lid");
  CHECK_FALSE(ResolveFieldPhotoAbsolutePath(loaded, loaded.drawing.fieldPhotos[0]).empty());

  // Reassign, point renumbering migration, and removal work cleanly.
  REQUIRE(ReassignFieldPhoto(loaded, linkId, 215, log));
  CHECK(FieldPhotosForPoint(loaded, 215).size() == 1);
  CHECK(FieldPhotosForPoint(loaded, 214).size() == 1);
  MigrateFieldToFinishPointId(loaded, 215, 299);
  CHECK(FieldPhotosForPoint(loaded, 299).size() == 1);
  REQUIRE(RemoveFieldPhoto(loaded, linkId, log));
  CHECK(loaded.drawing.fieldPhotos.size() == 1);

  // Save-As to a different directory copies existing relative Photos/ files into `<newDir>/Photos/`.
  const fs::path saveAsDir = root / "save_as_copy";
  fs::create_directories(saveAsDir, ec);
  MaterializePendingFieldPhotosForSave(st, (saveAsDir / "site_copy.gs").generic_u8string(), &log);
  CHECK(st.drawing.fieldPhotos[0].relativePath.rfind("Photos/", 0) == 0);
  CHECK(fs::exists(saveAsDir / fs::u8path(st.drawing.fieldPhotos[0].relativePath)));

  // Unsaved drawing materializes pending absolute paths into `<savedDir>/Photos/` on save.
  const fs::path unsavedJob = root / "saved_later";
  fs::create_directories(unsavedJob, ec);
  AppCommandState unsaved;
  unsaved.drawing.surveyPoints.push_back(MakeSurveyPt(214, 0.0, 0.0, 0.0, "MH"));
  REQUIRE(AttachFieldPhotos(unsaved, {reqs[0]}, log) == 1);
  CHECK(fs::u8path(unsaved.drawing.fieldPhotos[0].relativePath).is_absolute());
  MaterializePendingFieldPhotosForSave(unsaved, (unsavedJob / "topo.gs").generic_u8string(), &log);
  CHECK(unsaved.drawing.fieldPhotos[0].relativePath.rfind("Photos/", 0) == 0);
  CHECK(fs::exists(unsavedJob / fs::u8path(unsaved.drawing.fieldPhotos[0].relativePath)));

  // PNG with an eXIf chunk placed AFTER >300 KB of IDAT data is still parsed cleanly via streaming seekg.
  {
    const fs::path pngPath = root / "late_exif.png";
    std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto appendChunk = [&](const char type[4], const std::vector<std::uint8_t>& payload) {
      const auto n = static_cast<std::uint32_t>(payload.size());
      png.push_back(static_cast<std::uint8_t>((n >> 24) & 0xFF));
      png.push_back(static_cast<std::uint8_t>((n >> 16) & 0xFF));
      png.push_back(static_cast<std::uint8_t>((n >> 8) & 0xFF));
      png.push_back(static_cast<std::uint8_t>(n & 0xFF));
      png.insert(png.end(), type, type + 4);
      png.insert(png.end(), payload.begin(), payload.end());
      png.insert(png.end(), {0, 0, 0, 0});  // CRC placeholder
    };
    appendChunk("IDAT", std::vector<std::uint8_t>(300000, 0x42));
    // Minimal little-endian TIFF header + IFD0 with DateTime = "2026:12:28 11:22:33"
    std::vector<std::uint8_t> tiff = {'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0, 0x32, 0x01, 2, 0, 20, 0, 0, 0, 26, 0, 0, 0, 0, 0, 0, 0};
    const char dt[] = "2026:12:28 11:22:33";
    tiff.insert(tiff.end(), dt, dt + sizeof(dt));
    appendChunk("eXIf", tiff);
    appendChunk("IEND", {});
    std::ofstream out(pngPath, std::ios::binary);
    out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    out.close();
    const auto exif = ReadFieldPhotoExifFromFile(pngPath.generic_u8string());
    CHECK(exif.hasExif);
    CHECK(exif.dateTimeOriginal == "2026-12-28 11:22:33");
  }

  fs::remove_all(root, ec);
}

TEST_CASE("Field Day Replay preserves RW5, CSV, and JobXML timestamps across save/reopen (#1869)",
          "[f2f][replay][workflow]") {
  namespace fs = std::filesystem;
  const fs::path root =
      fs::temp_directory_path() / ("gosurvey_replay_1869_" +
                                   std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::error_code ec;
  fs::create_directories(root, ec);

  // 1. RW5 import with JB date, inline TM fields, --Time comment, G0 GNSS timestamp, and out-of-sequence Pt 103.
  const fs::path rw5Path = root / "field_day.rw5";
  {
    std::ofstream out(rw5Path, std::ios::binary);
    out << "JB,NMREPLAY_1869,DT05-14-2026,TM08:00:00\n"
        << "MO,AD0,UN0,SF1.00000000,EC0,EO0.0,AU0\n"
        << "SP,PN1,N 1000.000,E 2000.000,EL100.000,--CTRL\n"
        << "SP,PN2,N 1100.000,E 2000.000,EL100.000,--BS\n"
        << "OC,OP1,N 1000.000,E 2000.000,EL100.000,TM08:05:00,--OCC\n"
        << "LS,HI5.000,HR5.000\n"
        << "BK,OP1,BP2,BS0.0000,BC0.0000\n"
        << "SS,OP1,FP101,AR45.0000,ZE90.0000,SD50.000,TM08:10:00,--EP1 BEG\n"
        << "--Time: 08:12:30\n"
        << "SS,OP1,FP105,AR60.0000,ZE90.0000,SD60.000,--EP1\n"
        << "SS,OP1,FP103,AR75.0000,ZE90.0000,SD65.000,TM08:15:00,--MH\n"
        << "TR,OP1,FP200,AR90.0000,ZE90.0000,SD100.000,TM08:20:00,--TRAV\n"
        << "OC,OP200,TM09:10:00,--SETUP2\n"
        << "BK,OP200,BP1,BS270.0000,BC0.0000\n"
        << "SS,OP200,FP201,AR90.0000,ZE90.0000,SD40.000,TM09:15:00,--EP1 END\n"
        << "G0,05/14/2026 09:20:00,GNSS\n"
        << "GS,PN300,N 1050.000,E 2120.000,EL101.500,--TREE 18 OAK\n";
  }

  AppCommandState st;
  std::vector<std::string> log;
  std::string err;
  REQUIRE(ImportRw5RawObservations(st, rw5Path.generic_u8string(), /*runAutoF2f=*/true, &log, &err));

  auto findPt = [](const AppCommandState& s, int id) -> const SurveyPoint* {
    for (const auto& p : s.drawing.surveyPoints) {
      if (p.id == id) return &p;
    }
    return nullptr;
  };
  REQUIRE(findPt(st, 101) != nullptr);
  CHECK(findPt(st, 101)->capturedAtIso == "2026-05-14 08:10:00");
  CHECK(findPt(st, 101)->setupNumber == 1);
  REQUIRE(findPt(st, 105) != nullptr);
  CHECK(findPt(st, 105)->capturedAtIso == "2026-05-14 08:12:30");
  REQUIRE(findPt(st, 103) != nullptr);
  CHECK(findPt(st, 103)->capturedAtIso == "2026-05-14 08:15:00");
  REQUIRE(findPt(st, 201) != nullptr);
  CHECK(findPt(st, 201)->capturedAtIso == "2026-05-14 09:15:00");
  CHECK(findPt(st, 201)->setupNumber == 2);
  REQUIRE(findPt(st, 300) != nullptr);
  CHECK(findPt(st, 300)->capturedAtIso == "2026-05-14 09:20:00");
  CHECK(findPt(st, 300)->setupNumber == 0);

  // Save/reopen JSON round-trip must preserve timestamps, shotOrder, and setupNumber on points & raw book.
  const std::string savedJson = SerializeGoSurveyJson(st);
  AppCommandState reopened;
  std::vector<std::string> loadLog;
  REQUIRE(LoadGoSurveyFromJsonUtf8(reopened, savedJson, loadLog));
  REQUIRE(findPt(reopened, 101) != nullptr);
  CHECK(findPt(reopened, 101)->capturedAtIso == "2026-05-14 08:10:00");
  CHECK(findPt(reopened, 101)->shotOrder == findPt(st, 101)->shotOrder);
  CHECK(findPt(reopened, 101)->setupNumber == 1);
  REQUIRE(findPt(reopened, 105) != nullptr);
  CHECK(findPt(reopened, 105)->capturedAtIso == "2026-05-14 08:12:30");
  REQUIRE(findPt(reopened, 201) != nullptr);
  CHECK(findPt(reopened, 201)->setupNumber == 2);
  REQUIRE(findPt(reopened, 300) != nullptr);
  CHECK(findPt(reopened, 300)->capturedAtIso == "2026-05-14 09:20:00");

  // Reopened timeline matches raw file order: 101 -> 105 -> 103 (out-of-seq) -> 200 -> [55m gap] -> 201 -> 300.
  const auto tl = GoSurvey::Survey::BuildFieldReplayTimeline(
      reopened.drawing.surveyPoints, &reopened.drawing.fieldToFinish.rawObservations);
  REQUIRE(tl.hasRealTimestamps);
  const int idx101 = GoSurvey::Survey::FindFieldReplayShotByPointId(tl, 101);
  const int idx105 = GoSurvey::Survey::FindFieldReplayShotByPointId(tl, 105);
  const int idx103 = GoSurvey::Survey::FindFieldReplayShotByPointId(tl, 103);
  const int idx201 = GoSurvey::Survey::FindFieldReplayShotByPointId(tl, 201);
  const int idx300 = GoSurvey::Survey::FindFieldReplayShotByPointId(tl, 300);
  REQUIRE(idx101 >= 0);
  REQUIRE(idx105 > idx101);
  REQUIRE(idx103 > idx105);
  REQUIRE(idx201 > idx103);
  REQUIRE(idx300 > idx201);
  CHECK(tl.shots[static_cast<std::size_t>(idx103)].isOutOfSequence);
  CHECK(tl.gaps.size() >= 1);

  // 2. CSV import with optional Timestamp header preserves timestamps & capture order.
  const fs::path csvPath = root / "timed_points.csv";
  {
    std::ofstream out(csvPath, std::ios::binary);
    out << "P,N,E,Z,D,Timestamp\n"
        << "501,100.0,200.0,50.0,EP1,2026-05-14 10:00:00\n"
        << "502,110.0,200.0,50.5,EP1,2026-05-14 10:02:15\n";
  }
  std::vector<SurveyPoint> csvPts;
  int skipped = 0;
  std::string csvErr;
  REQUIRE(SurveyCsvReadPoints(csvPath.generic_u8string().c_str(), SurveyCsvLayout::PENZD_PN, true,
                              &csvPts, &skipped, &csvErr));
  REQUIRE(csvPts.size() == 2);
  CHECK(csvPts[0].capturedAtIso == "2026-05-14 10:00:00");
  CHECK(csvPts[0].shotOrder == 1);
  CHECK(csvPts[1].capturedAtIso == "2026-05-14 10:02:15");
  CHECK(csvPts[1].shotOrder == 2);

  // 2b. CSV without optional Description column (P,N,E,Z,Timestamp) still parses timestamps cleanly.
  const fs::path csvNoDescPath = root / "timed_no_desc.csv";
  {
    std::ofstream out(csvNoDescPath, std::ios::binary);
    out << "P,N,E,Z,Timestamp\n"
        << "601,100.0,200.0,50.0,2026-05-14 10:30:00\n";
  }
  std::vector<SurveyPoint> csvNoDescPts;
  REQUIRE(SurveyCsvReadPoints(csvNoDescPath.generic_u8string().c_str(), SurveyCsvLayout::PENZD_PN, true,
                              &csvNoDescPts, &skipped, &csvErr));
  REQUIRE(csvNoDescPts.size() == 1);
  CHECK(csvNoDescPts[0].capturedAtIso == "2026-05-14 10:30:00");
  CHECK(csvNoDescPts[0].description.empty());

  // 3. Trimble JobXML import carries TimeStamp attributes through to TraverseLeg / TraverseSideShot.
  const fs::path jxlPath = root / "field_day.jxl";
  {
    std::ofstream out(jxlPath, std::ios::binary);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<JOBFile>\n"
        << "  <Reductions>\n"
        << "    <Point><Name>1</Name><Grid><North>100.0</North><East>200.0</East><Elevation>10.0</Elevation></Grid></Point>\n"
        << "    <Point><Name>2</Name><Grid><North>200.0</North><East>200.0</East><Elevation>10.0</Elevation></Grid></Point>\n"
        << "  </Reductions>\n"
        << "  <FieldBook>\n"
        << "    <StationRecord ID=\"S1\" TimeStamp=\"2026-05-14T11:00:00\"><StationName>1</StationName><TheodoliteHeight>1.5</TheodoliteHeight></StationRecord>\n"
        << "    <BackBearingRecord ID=\"BB1\"><StationID>S1</StationID><BackSight>2</BackSight><Face1HorizontalCircle>0.0</Face1HorizontalCircle></BackBearingRecord>\n"
        << "    <PointRecord ID=\"P1\" TimeStamp=\"2026-05-14T11:05:10\"><Name>10</Name><Code>EP</Code><StationID>S1</StationID><BackBearingID>BB1</BackBearingID><Circle><HorizontalCircle>45.0</HorizontalCircle><VerticalCircle>90.0</VerticalCircle><EDMDistance>30.0</EDMDistance></Circle></PointRecord>\n"
        << "    <PointRecord ID=\"P2\" TimeStamp=\"2026-05-14T11:08:25\"><Name>3</Name><Code>TRAV</Code><StationID>S1</StationID><BackBearingID>BB1</BackBearingID><Circle><HorizontalCircle>90.0</HorizontalCircle><VerticalCircle>90.0</VerticalCircle><EDMDistance>50.0</EDMDistance></Circle></PointRecord>\n"
        << "    <StationRecord ID=\"S2\" TimeStamp=\"2026-05-14T11:25:00\"><StationName>3</StationName><TheodoliteHeight>1.5</TheodoliteHeight></StationRecord>\n"
        << "    <BackBearingRecord ID=\"BB2\"><StationID>S2</StationID><BackSight>1</BackSight><Face1HorizontalCircle>0.0</Face1HorizontalCircle></BackBearingRecord>\n"
        << "    <PointRecord ID=\"P3\" TimeStamp=\"2026-05-14T11:30:00\"><Name>11</Name><Code>MH</Code><StationID>S2</StationID><BackBearingID>BB2</BackBearingID><Circle><HorizontalCircle>180.0</HorizontalCircle><VerticalCircle>90.0</VerticalCircle><EDMDistance>25.0</EDMDistance></Circle></PointRecord>\n"
        << "  </FieldBook>\n"
        << "</JOBFile>\n";
  }
  TraverseData jxlTd;
  std::string jxlErr;
  REQUIRE(JobXmlImport(jxlPath.generic_u8string().c_str(), jxlTd, jxlErr));
  REQUIRE(jxlTd.legs.size() == 1);
  CHECK(jxlTd.legs[0].timestampIso == "2026-05-14 11:08:25");
  CHECK(jxlTd.legs[0].setupNumber == 1);
  REQUIRE(jxlTd.sideShots.size() == 2);
  CHECK(jxlTd.sideShots[0].timestampIso == "2026-05-14 11:05:10");
  CHECK(jxlTd.sideShots[0].setupNumber == 1);
  CHECK(jxlTd.sideShots[1].timestampIso == "2026-05-14 11:30:00");
  CHECK(jxlTd.sideShots[1].setupNumber == 2);

  // 4. FIELDREPLAY / REPLAY command activates the dock flag.
  CHECK_FALSE(reopened.showFieldReplayDock);
  char replayCmd[32] = "REPLAY";
  ProcessCommandLineSubmit(replayCmd, sizeof(replayCmd), reopened, log);
  CHECK(reopened.showFieldReplayDock);

  fs::remove_all(root, ec);
}

TEST_CASE("Surface Coverage Map shades sparse region, places legend, and exports boundaries (#1870)",
          "[surface][coverage][workflow]") {
  // Construct a fixture TIN: 3x3 cells with a 10 ft border surrounding a known
  // 80 ft x 80 ft sparse interior square (area = 6400 sq ft, split into 2 poor interior triangles).
  // Grid X = {0, 10, 90, 100}, Y = {0, 10, 90, 100} -> 16 vertices, 18 triangles:
  // - 10 triangles own an outer-hull boundary edge (excluded when excludeOuterHull = true)
  // - 8 interior triangles:
  //   * 2 good (10x10 corner halves, max edge = 14.14 ft, area = 100 sq ft)
  //   * 4 marginal (80x10 side halves, max edge = 80.62 ft, area = 1600 sq ft)
  //   * 2 poor (80x80 center square, max edge = 113.14 ft, area = 6400 sq ft).
  AppCommandState st;
  auto tin = std::make_shared<CadTin>();
  const double xs[4] = {0.0, 10.0, 90.0, 100.0};
  const double ys[4] = {0.0, 10.0, 90.0, 100.0};
  for (int j = 0; j < 4; ++j) {
    for (int i = 0; i < 4; ++i) {
      tin->vertsXyz.push_back(xs[i]);
      tin->vertsXyz.push_back(ys[j]);
      tin->vertsXyz.push_back(100.0);
    }
  }
  auto vid = [](int i, int j) -> std::uint32_t { return static_cast<std::uint32_t>(j * 4 + i); };
  for (int j = 0; j < 3; ++j) {
    for (int i = 0; i < 3; ++i) {
      const std::uint32_t a = vid(i, j);
      const std::uint32_t b = vid(i + 1, j);
      const std::uint32_t c = vid(i + 1, j + 1);
      const std::uint32_t d = vid(i, j + 1);
      tin->indices.insert(tin->indices.end(), {a, b, c, a, c, d});
    }
  }
  CadSurface surf;
  surf.name = "EG_Coverage";
  surf.kind = SurfaceKind::Tin;
  surf.tin = tin;
  st.drawing.cadSurfaces.push_back(std::move(surf));
  AppendNewObjectAttrs(st, st.drawing.cadSurfaceAttrs, st.drawing.cadSurfaces.size(), ObjectLayerKind::Surface, {});
  EnsureAttrCounts(st);
  EnsureEntityIds(st);

  std::vector<std::string> log;
  // 1. Bare command opens dock.
  char openCmd[32] = "SURFCOVERAGE";
  ProcessCommandLineSubmit(openCmd, sizeof(openCmd), st, log);
  CHECK(st.showSurfaceCoverageDock);

  // 2. Command with thresholds shades Good / Marginal / Poor tiers and emits GPU triangle batches.
  char runCmd[128] = "SURFCOVERAGE EG_Coverage, EDGE, 25, 85, EXCLUDEHULL";
  ProcessCommandLineSubmit(runCmd, sizeof(runCmd), st, log);
  REQUIRE(st.surfaceCoverage.active);
  CHECK(st.surfaceCoverage.report.excludedHullTriangles == 10);
  CHECK(st.surfaceCoverage.report.evaluatedTriangles == 8);
  CHECK(st.surfaceCoverage.report.goodTriangles == 2);
  CHECK(st.surfaceCoverage.report.marginalTriangles == 4);
  CHECK(st.surfaceCoverage.report.poorTriangles == 2);
  CHECK(st.surfaceCoverage.report.goodArea == Catch::Approx(100.0));
  CHECK(st.surfaceCoverage.report.marginalArea == Catch::Approx(1600.0));
  CHECK(st.surfaceCoverage.report.poorArea == Catch::Approx(6400.0));
  CHECK(st.surfaceCoverage.report.poorAreaPercent == Catch::Approx(100.0 * 6400.0 / 8100.0));
  CHECK(st.surfaceCoverage.report.poorRegionCount == 1);
  CHECK(st.surfaceCoverage.goodTriVerts.size() == 2u * 9u);
  CHECK(st.surfaceCoverage.marginalTriVerts.size() == 4u * 9u);
  CHECK(st.surfaceCoverage.poorTriVerts.size() == 2u * 9u);
  REQUIRE(st.surfaceDisplayGeometry.bandTriangles.size() == 3u);

  // 3. Place Legend Table creates a formatted CadTable.
  const std::size_t tablesBefore = st.drawing.cadTables.size();
  char legCmd[128] = "SURFCOVERAGE EG_Coverage, LEGEND, 150, 100";
  ProcessCommandLineSubmit(legCmd, sizeof(legCmd), st, log);
  REQUIRE(st.drawing.cadTables.size() == tablesBefore + 1);
  CHECK(st.drawing.cadTables.back().cols == 4);

  // 4. Export Poor Boundaries merges the 2 poor triangles into 1 closed 4-vertex polyline on S-COVERAGE-GAP.
  const std::size_t polysBefore = st.drawing.userPolylineAttrs.size();
  char expCmd[128] = "SURFCOVERAGE EG_Coverage, EXPORT";
  ProcessCommandLineSubmit(expCmd, sizeof(expCmd), st, log);
  REQUIRE(st.drawing.userPolylineAttrs.size() == polysBefore + 1);
  CHECK(st.drawing.userPolylineAttrs.back().layer == "S-COVERAGE-GAP");
  CHECK(st.drawing.userPolylineClosed.back() == 1u);
  const int vStart = st.drawing.userPolylineOffsets[st.drawing.userPolylineOffsets.size() - 2];
  const int vEnd = st.drawing.userPolylineOffsets.back();
  CHECK(vEnd - vStart == 4);

  // 5. Undo removes the exported boundary polyline cleanly.
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.userPolylineAttrs.size() == polysBefore);

  // 6. SURFCOVERAGE OFF clears the live overlay without modifying the surface style.
  char offCmd[32] = "SURFCOVERAGE OFF";
  ProcessCommandLineSubmit(offCmd, sizeof(offCmd), st, log);
  CHECK_FALSE(st.surfaceCoverage.active);
  CHECK(st.surfaceCoverage.poorTriVerts.empty());

  // 7. Small drawing units (km) preserve significant digits instead of rounding nonzero thresholds/areas to 0.
  st.drawing.drawingInsUnits = 7;  // Kilometers
  const SurfaceCoverageSettings kmDef = DefaultSurfaceCoverageSettingsForDrawing(st, SurfaceCoverageMetric::MaxEdgeLength);
  CHECK(kmDef.goodThreshold < 0.02);
  CHECK(kmDef.poorThreshold < 0.04);
  const std::size_t kmTablesBefore = st.drawing.cadTables.size();
  REQUIRE(PlaceSurfaceCoverageLegendTable(st, 0, kmDef, true, 150.0, 100.0, log));
  REQUIRE(st.drawing.cadTables.size() == kmTablesBefore + 1);
  const auto& kmCells = st.drawing.cadTables.back().cells;
  REQUIRE(kmCells.size() >= 18u);
  CHECK(kmCells[9].find("0.0 km") == std::string::npos);
  CHECK(kmCells[17].find("0.0 km") == std::string::npos);
}

TEST_CASE("Automatic Legend builds from active codes, updates live, and supports model/paper placement (#1871)",
          "[f2f][legend][workflow]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 50.0f;

  // Populate shots using only 3 codes from the default library: EP (line), MH (utility symbol), TREE (tree).
  auto addPt = [&](int id, double e, double n, double z, const char* raw) {
    SurveyPoint p;
    p.id = id;
    p.easting = e;
    p.northing = n;
    p.elevation = z;
    p.rawDescription = raw;
    p.description = raw;
    st.drawing.surveyPoints.push_back(std::move(p));
  };
  addPt(1, 0.0, 0.0, 100.0, "EP1 B");
  addPt(2, 40.0, 0.0, 100.2, "EP1");
  addPt(3, 80.0, 0.0, 100.4, "EP1 E");
  addPt(4, 20.0, 25.0, 101.0, "MH RIM 101.0 INV 95.5");
  addPt(5, 60.0, 30.0, 100.8, "TREE 18 OAK");
  RebuildFieldToFinish(st, nullptr, /*forceEvenIfAutoOff=*/true);

  // 1. CollectDrawingLegendEntries contains ONLY the 3 active codes (none of the unused library codes).
  const auto initialEntries = CollectDrawingLegendEntries(st, st.drawing.fieldToFinish.legendOptions);
  REQUIRE(initialEntries.size() == 3u);
  auto hasCode = [](const std::vector<f2f::LegendEntry>& entries, const char* code) {
    for (const auto& e : entries) {
      if (f2f::CodeEqualsIgnoreCase(e.code, code)) return true;
    }
    return false;
  };
  CHECK(hasCode(initialEntries, "EP"));
  CHECK(hasCode(initialEntries, "MH"));
  CHECK(hasCode(initialEntries, "TREE"));
  CHECK_FALSE(hasCode(initialEntries, "TBC"));
  CHECK_FALSE(hasCode(initialEntries, "FNC"));

  // 2. Bare LEGEND opens the configuration dialog.
  std::vector<std::string> log;
  char openCmd[32] = "LEGEND";
  ProcessCommandLineSubmit(openCmd, sizeof(openCmd), st, log);
  CHECK(st.showFieldLegendDialog);

  // 3. LEGEND PLACE in Model Space inserts F2F_AUTO_LEGEND scaled to modelUnitsPerPlottedInch.
  st.activeSpaceIndex = -1;  // Model Space
  char placeCmd[64] = "LEGEND PLACE, 150, 80";
  ProcessCommandLineSubmit(placeCmd, sizeof(placeCmd), st, log);
  REQUIRE(HasPlacedDrawingLegend(st));
  bool foundModelRef = false;
  for (const CadBlockRef& br : st.drawing.cadBlockRefs) {
    if (f2f::CodeEqualsIgnoreCase(br.defName, kAutoLegendBlockName)) {
      foundModelRef = true;
      CHECK(br.xf.sx == Catch::Approx(50.0));
      CHECK(br.xf.sy == Catch::Approx(50.0));
    }
  }
  REQUIRE(foundModelRef);

  auto legendDefContainsText = [&](const char* needle) {
    const int di = CadBlockFindDef(st.drawing.blockDefs, kAutoLegendBlockName);
    if (di < 0) return false;
    for (const CadAnnotation& a : st.drawing.blockDefs[static_cast<std::size_t>(di)].content.cadAnnotations) {
      if (a.text.find(needle) != std::string::npos) return true;
    }
    return false;
  };
  CHECK(legendDefContainsText("(EP)"));
  CHECK(legendDefContainsText("(MH)"));
  CHECK(legendDefContainsText("Oak"));
  CHECK_FALSE(legendDefContainsText("(FNC)"));

  addPt(8, 65.0, 30.0, 100.8, "TREE 16 PINE");
  addPt(9, 70.0, 30.0, 100.8, "TREE 12 oak");
  addPt(10, 75.0, 30.0, 100.8, "TREE 10");
  RebuildFieldToFinish(st, nullptr, /*forceEvenIfAutoOff=*/true);
  CHECK(legendDefContainsText("Pine"));
  CHECK(legendDefContainsText("Tree"));
  const auto speciesEntries = CollectDrawingLegendEntries(st, st.drawing.fieldToFinish.legendOptions);
  CHECK(std::count_if(speciesEntries.begin(), speciesEntries.end(), [](const f2f::LegendEntry& entry) {
    return entry.label == "Oak" && entry.usageCount == 2;
  }) == 1);

  // 4. Live auto-update: adding FNC shots and rebuilding automatically adds FNC to the legend block.
  addPt(6, 0.0, 50.0, 100.0, "FNC1 B");
  addPt(7, 50.0, 50.0, 100.0, "FNC1 E");
  RebuildFieldToFinish(st, nullptr, /*forceEvenIfAutoOff=*/true);
  CHECK(legendDefContainsText("(FNC)"));

  // 5. Removing the last MH shot and rebuilding automatically removes MH from the legend block.
  st.drawing.surveyPoints.erase(
      std::remove_if(st.drawing.surveyPoints.begin(), st.drawing.surveyPoints.end(),
                     [](const SurveyPoint& p) { return p.id == 4; }),
      st.drawing.surveyPoints.end());
  RebuildFieldToFinish(st, nullptr, /*forceEvenIfAutoOff=*/true);
  CHECK_FALSE(legendDefContainsText("(MH)"));
  CHECK(legendDefContainsText("(EP)"));
  CHECK(legendDefContainsText("Oak"));
  CHECK(legendDefContainsText("(FNC)"));

  // 6. Layout option commands update columns, sort order, and title live.
  char colsCmd[32] = "LEGEND COLS 2";
  ProcessCommandLineSubmit(colsCmd, sizeof(colsCmd), st, log);
  CHECK(st.drawing.fieldToFinish.legendOptions.columns == 2);
  char sortCmd[32] = "LEGEND SORT ALPHA";
  ProcessCommandLineSubmit(sortCmd, sizeof(sortCmd), st, log);
  CHECK(st.drawing.fieldToFinish.legendOptions.sortOrder == f2f::LegendSortOrder::Alphabetical);
  char titleCmd[64] = "LEGEND TITLE SITE, LEGEND";
  ProcessCommandLineSubmit(titleCmd, sizeof(titleCmd), st, log);
  CHECK(st.drawing.fieldToFinish.legendOptions.title == "SITE, LEGEND");
  CHECK(legendDefContainsText("SITE, LEGEND"));

  // 7. Optional non-code items (contours + boundary lines) appear only when enabled AND present.
  auto tin = std::make_shared<CadTin>();
  tin->vertsXyz = {0.0, 0.0, 100.0, 50.0, 0.0, 102.0, 0.0, 50.0, 105.0};
  tin->indices = {0, 1, 2};
  CadSurface surf;
  surf.name = "EG";
  surf.kind = SurfaceKind::Tin;
  surf.tin = tin;
  st.drawing.cadSurfaces.push_back(std::move(surf));
  if (st.drawing.surfaceStyles.empty()) st.drawing.surfaceStyles.emplace_back();
  st.drawing.surfaceStyles[0].majorContour.visible = true;
  st.drawing.surfaceStyles[0].minorContour.visible = true;
  st.drawing.userLinesFlat.insert(st.drawing.userLinesFlat.end(), {0.0, 0.0, 0.0, 100.0, 0.0, 0.0});
  EntityAttributes bndAttr;
  bndAttr.layer = "V-PROP-BNDY";
  st.drawing.userLineAttrs.push_back(bndAttr);

  f2f::DrawingLegendOptions withExtras = st.drawing.fieldToFinish.legendOptions;
  withExtras.includeContours = true;
  withExtras.includeBoundaryLines = true;
  REQUIRE(UpdateDrawingLegendOptions(st, withExtras, log));
  CHECK(legendDefContainsText("Major Contour"));
  CHECK(legendDefContainsText("Minor Contour"));
  CHECK(legendDefContainsText("Property / Boundary Line"));

  // 8. Active space Paper Space placement puts F2F_AUTO_LEGEND into paperBlockRefs at 1:1 sheet inches.
  if (st.drawing.paperLayouts.empty()) st.drawing.paperLayouts.emplace_back();
  st.activeSpaceIndex = 0;
  const std::size_t paperRefsBefore = st.drawing.paperLayouts[0].paperBlockRefs.size();
  char paperPlaceCmd[64] = "LEGEND PLACE, 8.5, 4.0";
  ProcessCommandLineSubmit(paperPlaceCmd, sizeof(paperPlaceCmd), st, log);
  REQUIRE(st.drawing.paperLayouts[0].paperBlockRefs.size() == paperRefsBefore + 1u);
  const CadBlockRef& paperRef = st.drawing.paperLayouts[0].paperBlockRefs.back();
  CHECK(f2f::CodeEqualsIgnoreCase(paperRef.defName, kAutoLegendBlockName));
  CHECK(paperRef.xf.sx == Catch::Approx(1.0));
  CHECK(paperRef.xf.x == Catch::Approx(8.5));
  CHECK(paperRef.xf.y == Catch::Approx(4.0));

  // 9. Undo removes the Paper Space legend cleanly.
  REQUIRE(DoUndo(st, log));
  CHECK(st.drawing.paperLayouts[0].paperBlockRefs.size() == paperRefsBefore);
  st.activeSpaceIndex = -1;
  st.drawing.modelUnitsPerPlottedInch = 0.5f;
  char fractionalPlaceCmd[64] = "LEGEND PLACE, 150, 80";
  ProcessCommandLineSubmit(fractionalPlaceCmd, sizeof(fractionalPlaceCmd), st, log);
  CHECK(st.drawing.cadBlockRefs.back().xf.sx == Catch::Approx(0.5));
  CHECK(st.drawing.cadBlockRefs.back().xf.sy == Catch::Approx(0.5));
}
