// Issue #486 — a CadPipeRun (path, name, nominal size, pressure class) must survive
// document-payload serialization and loading.
// Linked here (GoSurveySnapTests) because GoSurveyTests cannot link GsIo.cpp.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "GsIo.hpp"
#include "GsIoTestSupport.hpp"

namespace {

std::filesystem::path UniqueGsPath(const char* stem) {
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gosurvey-issue486-gsio";
  std::filesystem::create_directories(dir);
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  return dir / (std::string(stem) + "-" + std::to_string(stamp) + ".gst");
}

} // namespace

TEST_CASE("A named CadPipeRun survives document-payload serialization and loading",
          "[payload][piperun][issue486]") {
  AppCommandState st;
  CadPipeRun run;
  run.name = "Cooling Loop A";
  run.vertsXyz = {0.0, 0.0, 0.0, 10.0, 0.0, 0.0, 10.0, 10.0, 0.0};
  run.nominalSize = "4in";
  run.pressureClassTag = "CS150";
  run.exactBends = true;
  run.measuredOdIn = 4.62;
  run.bendRadiusFt = 0.61;
  st.drawing.cadPipeRuns.push_back(run);
  st.drawing.cadPipeRunAttrs.push_back(EntityAttributes{});

  const std::filesystem::path path = UniqueGsPath("piperun");
  std::vector<std::string> log;
  REQUIRE(SaveGoSurveyDocumentJsonForTest(st, path, log));

  AppCommandState loaded;
  REQUIRE(LoadGoSurveyDocumentJsonForTest(loaded, path, log));
  REQUIRE(loaded.drawing.cadPipeRuns.size() == 1);
  const CadPipeRun& r = loaded.drawing.cadPipeRuns[0];
  CHECK(r.name == "Cooling Loop A");
  CHECK(r.nominalSize == "4in");
  CHECK(r.pressureClassTag == "CS150");
  CHECK(r.exactBends);
  CHECK(r.measuredOdIn == Catch::Approx(4.62));
  CHECK(r.bendRadiusFt == Catch::Approx(0.61));
  REQUIRE(r.vertsXyz.size() == 9);
  CHECK(r.vertsXyz[3] == Catch::Approx(10.0));
  CHECK(r.vertsXyz[7] == Catch::Approx(10.0));
  REQUIRE(loaded.drawing.cadPipeRunAttrs.size() == 1);

  std::filesystem::remove(path);
}

TEST_CASE("A pipe run's wall thickness survives save/load, and an older drawing has none",
          "[payload][piperun][issue486][wall]") {
  // D-2026-09-23-a: `wallThicknessIn` is an additive key, written only when the run states one, so a
  // run left at the schedule-40 default writes no key at all — and a drawing saved before pipes were
  // hollow (which has no key either) loads to the same 0, meaning "build it at the standard wall".
  AppCommandState st;
  CadPipeRun stated;
  stated.vertsXyz = {0.0, 0.0, 0.0, 10.0, 0.0, 0.0};
  stated.nominalSize = "4in";
  stated.wallThicknessIn = 0.5;
  CadPipeRun defaulted;
  defaulted.vertsXyz = {20.0, 0.0, 0.0, 30.0, 0.0, 0.0};
  defaulted.nominalSize = "4in";
  st.drawing.cadPipeRuns = {stated, defaulted};
  st.drawing.cadPipeRunAttrs = {EntityAttributes{}, EntityAttributes{}};

  const std::filesystem::path path = UniqueGsPath("piperun-wall");
  std::vector<std::string> log;
  REQUIRE(SaveGoSurveyDocumentJsonForTest(st, path, log));

  // The key is written for the stated run only.
  {
    std::ifstream in(path);
    REQUIRE(in.good());
    nlohmann::json root;
    in >> root;
    const nlohmann::json& runs = root["document"]["pipeRuns"];
    REQUIRE(runs.is_array());
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].contains("wallThicknessIn"));
    CHECK_FALSE(runs[1].contains("wallThicknessIn"));
  }

  AppCommandState loaded;
  REQUIRE(LoadGoSurveyDocumentJsonForTest(loaded, path, log));
  REQUIRE(loaded.drawing.cadPipeRuns.size() == 2);
  CHECK(loaded.drawing.cadPipeRuns[0].wallThicknessIn == Catch::Approx(0.5));
  CHECK(loaded.drawing.cadPipeRuns[1].wallThicknessIn == 0.0);

  std::filesystem::remove(path);
}

TEST_CASE("A drawing with no pipe runs omits the pipeRuns key and still loads cleanly",
          "[payload][piperun][issue486]") {
  AppCommandState st;  // no pipe runs — ADR-020 (d) additive/omitted-when-empty
  const std::filesystem::path path = UniqueGsPath("no-piperun");
  std::vector<std::string> log;
  REQUIRE(SaveGoSurveyDocumentJsonForTest(st, path, log));

  AppCommandState loaded;
  REQUIRE(LoadGoSurveyDocumentJsonForTest(loaded, path, log));
  CHECK(loaded.drawing.cadPipeRuns.empty());

  std::filesystem::remove(path);
}

// --- Piping networks (issue #486 increment B3 / REQ-345) ---------------------------------------

TEST_CASE("A named piping network with runs survives save/load with indices intact",
          "[payload][pipesys][issue486]") {
  AppCommandState st;
  CadPipeRun a; a.vertsXyz = {0.0, 0.0, 0.0, 10.0, 0.0, 0.0}; a.nominalSize = "4in";
  CadPipeRun b; b.vertsXyz = {0.0, 0.0, 0.0, 0.0, 10.0, 0.0}; b.nominalSize = "2in";
  st.drawing.cadPipeRuns = {a, b};
  st.drawing.cadPipeRunAttrs = {EntityAttributes{}, EntityAttributes{}};
  CadPipingSystem sys;
  sys.name = "Cooling Loop 1";
  sys.pipeRunIndices = {0, 1};
  st.drawing.cadPipingSystems.push_back(sys);

  const std::filesystem::path path = UniqueGsPath("pipesys");
  std::vector<std::string> log;
  REQUIRE(SaveGoSurveyDocumentJsonForTest(st, path, log));

  AppCommandState loaded;
  REQUIRE(LoadGoSurveyDocumentJsonForTest(loaded, path, log));
  REQUIRE(loaded.drawing.cadPipingSystems.size() == 1);
  CHECK(loaded.drawing.cadPipingSystems[0].name == "Cooling Loop 1");
  CHECK(loaded.drawing.cadPipingSystems[0].pipeRunIndices == std::vector<int>({0, 1}));

  std::filesystem::remove(path);
}

TEST_CASE("A drawing with no piping networks omits the pipingSystems key and loads cleanly",
          "[payload][pipesys][issue486]") {
  AppCommandState st;
  const std::filesystem::path path = UniqueGsPath("no-pipesys");
  std::vector<std::string> log;
  REQUIRE(SaveGoSurveyDocumentJsonForTest(st, path, log));

  AppCommandState loaded;
  REQUIRE(LoadGoSurveyDocumentJsonForTest(loaded, path, log));
  CHECK(loaded.drawing.cadPipingSystems.empty());

  std::filesystem::remove(path);
}

TEST_CASE("An out-of-range pipeRunIndices entry is dropped rather than trusted",
          "[payload][pipesys][issue486]") {
  // A hand-edited or corrupted file could reference an index past the loaded pipeRuns array;
  // REQ-201 says nothing invalid is ever stored, so the read path must filter it, not crash or
  // carry a dangling index forward.
  AppCommandState st;
  CadPipeRun a; a.vertsXyz = {0.0, 0.0, 0.0, 10.0, 0.0, 0.0}; a.nominalSize = "4in";
  st.drawing.cadPipeRuns = {a};
  st.drawing.cadPipeRunAttrs = {EntityAttributes{}};
  CadPipingSystem sys;
  sys.name = "Loop A";
  sys.pipeRunIndices = {0};
  st.drawing.cadPipingSystems.push_back(sys);

  const std::filesystem::path path = UniqueGsPath("pipesys-corrupt");
  std::vector<std::string> log;
  REQUIRE(SaveGoSurveyDocumentJsonForTest(st, path, log));

  // Hand-corrupt the saved JSON to add an out-of-range index.
  {
    std::ifstream in(path);
    nlohmann::json doc;
    in >> doc;
    in.close();
    REQUIRE(doc.contains("document"));
    REQUIRE(doc["document"].contains("pipingSystems"));
    doc["document"]["pipingSystems"][0]["pipeRunIndices"].push_back(99);
    std::ofstream out(path);
    out << doc.dump(2);
  }

  AppCommandState loaded;
  REQUIRE(LoadGoSurveyDocumentJsonForTest(loaded, path, log));
  REQUIRE(loaded.drawing.cadPipingSystems.size() == 1);
  CHECK(loaded.drawing.cadPipingSystems[0].pipeRunIndices == std::vector<int>({0}));  // 99 dropped

  std::filesystem::remove(path);
}

TEST_CASE("Attribute modes and an insert's own attribute places survive save and load (issue #1732)", "[payload][block][issue1732]") {
  AppCommandState st;
  CadBlockDefinition def;
  def.name = "B";
  CadBlockAttrDef hidden;
  hidden.tag = "H";
  hidden.invisible = true;
  CadBlockAttrDef constant;
  constant.tag = "C";
  constant.constant = true;
  def.attrDefs = {hidden, constant, CadBlockAttrDef{}};
  st.drawing.blockDefs = {def};
  CadBlockRef ref;
  ref.defName = "B";
  CadBlockAttrSet(&ref, "PLAIN", "p");
  CadBlockAttrSet(&ref, "PLACED", "v");
  CadBlockAttrValue& v = ref.attributes[1];
  v.placed = true;
  v.localX = 1.f;
  v.localY = 2.f;
  v.localZ = 3.f;
  v.height = 0.25f;
  v.rotationRad = 0.5f;
  v.nz = -1.f;
  ref.attributes[0].ownLook = true;  // its look without a place
  ref.attributes[0].invisible = true;
  ref.attributes[0].attrs.layer = "L";
  st.drawing.cadBlockRefs = {ref};
  st.drawing.cadBlockRefAttrs.resize(1);
  const std::filesystem::path path = UniqueGsPath("attributes");
  std::vector<std::string> log;
  REQUIRE(SaveGoSurveyDocumentJsonForTest(st, path, log));
  AppCommandState in;
  REQUIRE(LoadGoSurveyDocumentJsonForTest(in, path, log));
  const int di = CadBlockFindDef(in.drawing.blockDefs, "B");
  REQUIRE(di >= 0);
  const auto& defs = in.drawing.blockDefs[static_cast<std::size_t>(di)].attrDefs;
  REQUIRE(defs.size() == 3);
  CHECK(defs[0].invisible);
  CHECK_FALSE(defs[0].constant);
  CHECK(defs[1].constant);
  CHECK_FALSE(defs[2].invisible);
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  const auto& values = in.drawing.cadBlockRefs[0].attributes;
  REQUIRE(values.size() == 2);
  CHECK_FALSE(values[0].placed);
  CHECK(values[1].placed);
  CHECK(values[1].localX == 1.f);
  CHECK(values[1].localY == 2.f);
  CHECK(values[1].localZ == 3.f);
  CHECK(values[1].height == 0.25f);
  CHECK(values[1].rotationRad == 0.5f);
  CHECK(values[1].nz == -1.f);
  CHECK_FALSE(values[1].ownLook);
  CHECK(values[0].ownLook);
  CHECK(values[0].invisible);
  CHECK(values[0].attrs.layer == "L");
  std::filesystem::remove(path);
}
