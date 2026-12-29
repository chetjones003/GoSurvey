#include "CadBlocks.hpp"
#include "CadCommands.hpp"
#include "GsIo.hpp"
#include "GsIoTestSupport.hpp"

#include <GoSurvey/Document/CadPipePorts.hpp>
#include <GoSurvey/Document/StandardPipeParts.hpp>
#include <GoSurvey/Document/cadpiperun.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

using Catch::Approx;

namespace {

/// Routes and finishes a run through \p points at \p size.
void Route(AppCommandState& st, const std::string& size, std::initializer_list<const char*> points,
           std::vector<std::string>& log) {
  StartPipeRunCommand(st, log);
  for (const std::string& line : {size, std::string()})
    HandlePipeRunTextInput(line, st, log);
  for (const char* p : points)
    HandlePipeRunTextInput(p, st, log);
  HandlePipeRunTextInput("", st, log);
}

bool Said(const std::vector<std::string>& log, const std::string& needle) {
  for (const std::string& line : log)
    if (line.find(needle) != std::string::npos)
      return true;
  return false;
}

/// End vertex \p last (else the first) of run \p i.
ray3d::Vec3 End(const AppCommandState& st, std::size_t i, bool last) {
  const std::vector<double>& v = st.drawing.cadPipeRuns.at(i).vertsXyz;
  const std::size_t at = last ? v.size() - 3 : 0;
  return {v[at], v[at + 1], v[at + 2]};
}

void CheckAt(const ray3d::Vec3& got, double x, double y, double z) {
  CHECK(got.x == Approx(x).margin(1e-9));
  CHECK(got.y == Approx(y).margin(1e-9));
  CHECK(got.z == Approx(z).margin(1e-9));
}

/// Arms \p name from the Pipe Fittings window and clicks at (x, y, z).
void PlaceFromPalette(AppCommandState& st, const std::string& name, double x, double y, double z,
                      std::vector<std::string>& log) {
  std::vector<CadBlockLibraryEntry> entries;
  CadBlocksCollectLibraryEntries(st, &entries);
  for (const CadBlockLibraryEntry& e : entries) {
    if (e.name != name)
      continue;
    REQUIRE(CadPipePaletteArmPart(st, e, log));
    CadBlockXform ghost;
    REQUIRE(CadBlockInsertPreviewXform(st, x, y, z, &ghost));
    SubmitInsertBlockPick(st, x, y, z, log);
    REQUIRE_FALSE(st.drawing.cadBlockRefs.empty());
    const CadBlockXform& placed = st.drawing.cadBlockRefs.back().xf;  // the ghost is the placement
    CHECK(ghost.x == Approx(placed.x).margin(1e-9));
    CHECK(ghost.y == Approx(placed.y).margin(1e-9));
    CHECK(ghost.z == Approx(placed.z).margin(1e-9));
    CHECK(ghost.rotZ == Approx(placed.rotZ).margin(1e-9));
    return;
  }
  FAIL("not in the library: " << name);
}

}  // namespace

TEST_CASE("PIPERUN puts a standard elbow at each right-angle and 45 degree bend", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  Route(st, "4in", {"0,0", "10,0", "10,10", "20,20"}, log);
  REQUIRE(st.drawing.cadPipeRuns.size() == 3);
  REQUIRE(st.drawing.cadBlockRefs.size() == 2);
  CHECK(st.drawing.cadBlockRefs[0].defName == "4in_ELBOW_90_LR");
  CHECK(st.drawing.cadBlockRefs[1].defName == "4in_ELBOW_45_LR");
  CheckAt(End(st, 0, true), 9.5, 0.0, 0.0);
  CheckAt(End(st, 1, false), 10.0, 0.5, 0.0);
  CheckAt(End(st, 1, true), 10.0, 10.0 - 2.5 / 12.0, 0.0);
  const double d = 2.5 / 12.0 * std::sqrt(0.5);
  CheckAt(End(st, 2, false), 10.0 + d, 10.0 + d, 0.0);
}

TEST_CASE("PIPERUN bends the pipe where no elbow is made or the switch is off", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  SECTION("a bend that is not 45 or 90 degrees") { Route(st, "4in", {"0,0", "10,0", "15,8.66"}, log); }
  SECTION("a bend a little off square") { Route(st, "4in", {"0,0", "10,0", "10.5,10"}, log); }
  SECTION("too short a leg") { Route(st, "4in", {"0,0", "10,0", "10,0.4"}, log); }
  SECTION("switched off") {
    st.pipeRunAutoFittings = false;
    Route(st, "4in", {"0,0", "10,0", "10,10"}, log);
  }
  CHECK(st.drawing.cadPipeRuns.size() == 1);
  CHECK(st.drawing.cadBlockRefs.empty());
}

TEST_CASE("PIPERUN's Fittings option turns the automatic fittings off and on", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  StartPipeRunCommand(st, log);
  for (const char* line : {"4in", "", "fittings"})
    HandlePipeRunTextInput(line, st, log);
  CHECK_FALSE(st.pipeRunAutoFittings);
  HandlePipeRunTextInput("F", st, log);
  CHECK(st.pipeRunAutoFittings);
}

TEST_CASE("A run that meets the side of another gets a tee, a reducing tee or an olet", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  SECTION("same size: a tee") {
    Route(st, "4in", {"0,0", "20,0"}, log);
    Route(st, "4in", {"10,0", "10,8"}, log);
    REQUIRE(st.drawing.cadPipeRuns.size() == 3);
    REQUIRE(st.drawing.cadBlockRefs.size() == 1);
    CHECK(st.drawing.cadBlockRefs[0].defName == "4in_TEE");
    const double c = 4.12 / 12.0;
    CheckAt(End(st, 0, true), 10.0 - c, 0.0, 0.0);
    CheckAt(End(st, 1, false), 10.0 + c, 0.0, 0.0);
    CheckAt(End(st, 1, true), 20.0, 0.0, 0.0);
    CheckAt(End(st, 2, false), 10.0, c, 0.0);
  }
  SECTION("smaller, ending on the pipe's surface: a reducing tee") {
    Route(st, "4in", {"0,0", "20,0"}, log);
    Route(st, "2in", {"10,-8", "10,-0.1875"}, log);
    REQUIRE(st.drawing.cadBlockRefs.size() == 1);
    CHECK(st.drawing.cadBlockRefs[0].defName == "4in_x_2in_TEE");
    CheckAt(End(st, 2, true), 10.0, -3.5 / 12.0, 0.0);
    CHECK(st.drawing.cadPipeRuns[2].nominalSize == "2in");
    CHECK(st.drawing.cadPipeRuns[1].nominalSize == "4in");
  }
  SECTION("smaller than any tee: a weldolet, and the run stays whole") {
    Route(st, "8in", {"0,0", "20,0"}, log);
    Route(st, "2in", {"10,0,0", "10,0,8"}, log);
    REQUIRE(st.drawing.cadPipeRuns.size() == 2);
    REQUIRE(st.drawing.cadBlockRefs.size() == 1);
    CHECK(st.drawing.cadBlockRefs[0].defName == "8in_x_2in_WELDOLET");
    CheckAt(End(st, 1, false), 10.0, 0.0, 0.5 * 8.625 / 12.0 + 38.1 / 304.8);
  }
  SECTION("no fitting: a larger branch, a slanted one, and the switch off") {
    Route(st, "4in", {"0,0", "20,0"}, log);
    Route(st, "6in", {"5,0", "5,8"}, log);
    CHECK(Said(log, "does not fit on 4in pipe"));
    Route(st, "4in", {"10,0", "14,8"}, log);
    st.pipeRunAutoFittings = false;
    Route(st, "4in", {"15,0", "15,8"}, log);
    CHECK(st.drawing.cadPipeRuns.size() == 4);
    CHECK(st.drawing.cadBlockRefs.empty());
  }
}

TEST_CASE("A branch on a run in a network is undone in one step", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  Route(st, "4in", {"0,0", "20,0"}, log);
  CadPipingSystem network;
  network.name = "Loop";
  network.pipeRunIndices = {0};
  st.drawing.cadPipingSystems.push_back(network);
  Route(st, "4in", {"10,0", "10,8"}, log);
  CHECK(st.drawing.cadPipingSystems[0].pipeRunIndices == std::vector<int>{0, 1});
  DoUndo(st, log);
  REQUIRE(st.drawing.cadPipeRuns.size() == 1);
  CHECK(st.drawing.cadBlockRefs.empty());
  CheckAt(End(st, 0, true), 20.0, 0.0, 0.0);
}

TEST_CASE("Parts tried and not used never stay in the drawing, nor after undo", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  Route(st, "4in", {"0,0", "20,0"}, log);
  SECTION("undo takes the elbow's block out with the pipe") {
    Route(st, "4in", {"0,50", "10,50", "10,60"}, log);
    REQUIRE(CadBlockFindDef(st.drawing.blockDefs, "4in_ELBOW_90_LR") >= 0);
    DoUndo(st, log);
  }
  SECTION("a bend with no room for its elbow") { Route(st, "4in", {"0,50", "10,50", "10,50.4"}, log); }
  SECTION("a branch with room for neither tee nor olet") {
    Route(st, "4in", {"19.95,0", "19.95,8"}, log);
    CHECK(Said(log, "past the end"));
  }
  SECTION("PIPEFIT where the part does not fit") {
    st.selection.push_back({SelectedEntity::Type::PipeRun, 0});
    StartPipeFitCommand(st, "tee", "", log);
    HandlePipeFitTextInput("0.1,0", st, log);
    CHECK(Said(log, "does not fit"));
  }
  CHECK(st.drawing.blockDefs.empty());
  CHECK(st.drawing.cadBlockRefs.empty());
}

TEST_CASE("A branch too near the run's end for a tee takes an olet of the same size", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  Route(st, "4in", {"0,0", "20,0"}, log);
  Route(st, "4in", {"19.75,0", "19.75,8"}, log);
  REQUIRE(st.drawing.cadBlockRefs.size() == 1);
  CHECK(st.drawing.cadBlockRefs[0].defName == "4in_x_4in_WELDOLET");
  CHECK(st.drawing.blockDefs.size() == 1);  // not the tee that was tried first
}

TEST_CASE("PIPEFIT reads the second size either way round and refuses one that is not a size", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  Route(st, "4in", {"0,0", "20,0"}, log);
  st.selection.push_back({SelectedEntity::Type::PipeRun, 0});
  const auto fit = [&](const char* type, const char* second) {
    StartPipeFitCommand(st, type, second, log);
    HandlePipeFitTextInput("10,0", st, log);
    REQUIRE(st.drawing.cadBlockRefs.size() == 1);
    return st.drawing.cadBlockRefs[0].defName;
  };
  SECTION("a reducer up to a larger pipe") {
    CHECK(fit("reducer", "6in") == "6in_x_4in_REDUCER_CONC");
    CHECK(st.drawing.cadPipeRuns[1].nominalSize == "6in");
  }
  SECTION("a tee whose branch is the run's own size") { CHECK(fit("tee", "4in") == "4in_TEE"); }
  SECTION("an olet of the run's own size") { CHECK(fit("olet", "4") == "4in_x_4in_WELDOLET"); }
  SECTION("not a size") {
    StartPipeFitCommand(st, "reducer", "foo", log);
    CHECK(Said(log, "unknown size \"foo\""));
    CHECK_FALSE(HandlePipeFitTextInput("10,0", st, log));  // nothing was started
  }
}

TEST_CASE("A weld neck flange is welded to a fitting, not bolted, whichever is placed first", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  const std::string path = std::string(GOSURVEY_SAMPLES_DIR) + "/CJ_4in_WELD_NECK_FLANGE.sat";
  REQUIRE(ImportCadBlocksFromPath(st, path.c_str(), log));
  const std::string flange = "CJ_4in_WELD_NECK_FLANGE";
  CadBlockDefinition& def = st.drawing.blockDefs[static_cast<std::size_t>(CadBlockFindDef(st.drawing.blockDefs, flange))];
  def.partType = CadPipePartType::Flange;
  def.nominalSize = "4in";
  REQUIRE(CadBlockDerivePipePorts(&def));
  const auto portsOf = [&](std::size_t ref) {
    std::vector<CadBlockWorldConnection> ports;
    CadBlockCollectWorldConnections(st.drawing.blockDefs, st.drawing.cadBlockRefs.at(ref), 0, &ports);
    REQUIRE(ports.size() == 2);
    return ports;
  };
  const bool flangeFirst = GENERATE(true, false);
  CadBlockXform at;
  at.x = 5.0;
  REQUIRE(CadBlockPlaceInsert(st, flange, at, false, log));
  if (!flangeFirst)
    st.drawing.cadBlockRefs.clear();
  if (flangeFirst) {
    const CadBlockWorldConnection weld = portsOf(0)[0];
    PlaceFromPalette(st, "4in_ELBOW_90_LR", weld.x, weld.y, weld.z, log);
  } else {
    PlaceFromPalette(st, "4in_ELBOW_90_LR", 5.0, 0.0, 0.0, log);
    const CadBlockWorldConnection open = portsOf(0)[1];
    PlaceFromPalette(st, flange, open.x, open.y, open.z, log);
  }
  const CadBlockWorldConnection weld = portsOf(flangeFirst ? 0 : 1)[0];
  const std::vector<CadBlockWorldConnection> elbow = portsOf(flangeFirst ? 1 : 0);
  const CadBlockWorldConnection& joined = elbow[flangeFirst ? 0 : 1];
  CheckAt({joined.x, joined.y, joined.z}, weld.x, weld.y, weld.z);
  CHECK(joined.nx * weld.nx + joined.ny * weld.ny + joined.nz * weld.nz == Approx(-1.0));
}

TEST_CASE("Standard parts placed by hand go into the run, onto its side or onto its end", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  Route(st, "4in", {"0,0", "20,0"}, log);
  std::vector<CadBlockWorldConnection> ports;
  SECTION("a tee faces its branch towards the click") {
    PlaceFromPalette(st, "4in_TEE", 8.0, -0.2, 0.0, log);
    REQUIRE(st.drawing.cadPipeRuns.size() == 2);
    CadBlockCollectWorldConnections(st.drawing.blockDefs, st.drawing.cadBlockRefs[0], 0, &ports);
    REQUIRE(ports.size() == 3);
    CHECK(ports[2].ny == Approx(-1.0));
    CHECK(ports[2].y == Approx(-4.12 / 12.0));
  }
  SECTION("an olet clicked on the centreline stands on top, even near the end") {
    PlaceFromPalette(st, "4in_x_1in_SOCKOLET", 19.9, 0.0, 0.0, log);
    CHECK(st.drawing.cadPipeRuns.size() == 1);
    CadBlockCollectWorldConnections(st.drawing.blockDefs, st.drawing.cadBlockRefs[0], 0, &ports);
    REQUIRE(ports.size() == 1);
    CHECK(ports[0].nz == Approx(1.0));
    CHECK(ports[0].x == Approx(19.9));
  }
  SECTION("a reducer changes the size beyond it") {
    PlaceFromPalette(st, "4in_x_3in_REDUCER_CONC", 10.0, 0.0, 0.0, log);
    REQUIRE(st.drawing.cadPipeRuns.size() == 2);
    CHECK(st.drawing.cadPipeRuns[0].nominalSize == "4in");
    CHECK(st.drawing.cadPipeRuns[1].nominalSize == "3in");
    CHECK(st.drawing.cadPipeRuns[1].wallThicknessIn == Approx(0.216));
    CheckAt(End(st, 1, false), 10.0 + 2.0 / 12.0, 0.0, 0.0);
  }
  SECTION("a reducer on its small end is turned round") {
    PlaceFromPalette(st, "6in_x_4in_REDUCER_CONC", 10.0, 0.0, 0.0, log);
    REQUIRE(st.drawing.cadPipeRuns.size() == 2);
    CHECK(st.drawing.cadPipeRuns[1].nominalSize == "6in");
  }
  SECTION("a socket-weld coupling lets the pipe in as far as its stop") {
    PlaceFromPalette(st, "4in_SW_COUPLING", 10.0, 0.0, 0.0, log);
    REQUIRE(st.drawing.cadPipeRuns.size() == 2);
    CheckAt(End(st, 0, true), 10.0 - 9.5 / 304.8, 0.0, 0.0);
  }
  SECTION("an elbow on the pipe's end lines up with it") {
    PlaceFromPalette(st, "4in_ELBOW_90_LR", 20.0, 0.0, 0.0, log);
    CHECK(st.drawing.cadPipeRuns.size() == 1);
    CadBlockCollectWorldConnections(st.drawing.blockDefs, st.drawing.cadBlockRefs[0], 0, &ports);
    REQUIRE(ports.size() == 2);
    CHECK(ports[0].x == Approx(20.0));
    CHECK(ports[0].nx == Approx(-1.0));
  }
  SECTION("a cap closes the pipe's end") {
    PlaceFromPalette(st, "4in_CAP", 20.0, 0.0, 0.0, log);
    CadBlockCollectWorldConnections(st.drawing.blockDefs, st.drawing.cadBlockRefs[0], 0, &ports);
    REQUIRE(ports.size() == 1);
    CHECK(ports[0].x == Approx(20.0));
    CHECK(ports[0].nx == Approx(-1.0));
  }
  SECTION("a reducer with no end of the pipe's size is set down there, not joined") {
    PlaceFromPalette(st, "8in_x_6in_REDUCER_CONC", 20.0, 0.0, 0.0, log);
    CHECK(Said(log, "does not join 4in"));
    CHECK_FALSE(Said(log, "snapped to pipe end"));
    CHECK(st.drawing.cadPipeRuns.size() == 1);
  }
}

TEST_CASE("A part that cannot go into the run leaves the run alone and says why", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  Route(st, "4in", {"0,0", "20,0"}, log);
  const auto refused = [&](const char* name, const char* why) {
    INFO(name);
    const StandardPipePart* part = FindStandardPipePart(name);
    REQUIRE(part);
    CadBlockDefinition def;
    REQUIRE(BuildStandardPipePart(*part, &def, nullptr));
    st.drawing.blockDefs.push_back(def);
    CHECK_FALSE(CadPipeFitNamedAtPick(st, 0, name, {10.0, 0.0, 0.0}, log));
    CHECK(Said(log, why));
    CHECK(st.drawing.cadPipeRuns.size() == 1);
    CHECK(st.drawing.cadBlockRefs.empty());
    log.clear();
  };
  refused("4in_ELBOW_90_LR", "not in line");
  refused("4in_x_3in_REDUCER_ECC", "not in line");
  refused("6in_TEE", "is for 6in pipe");
  refused("8in_x_2in_WELDOLET", "is for 8in pipe");
  refused("4in_CAP", "two connection ports");
}

TEST_CASE("The catalogue offers a standard part only when the user has none that fits", "[fittings]") {
  AppCommandState st;
  std::string name;
  std::vector<std::string> log;
  REQUIRE(CadPipeCatalogFind(st, {CadPipePartType::Elbow90, "6in", CadPipePressureClass::CS150}, &name, log));
  CHECK(name == "6in_ELBOW_90_LR");
  CHECK_FALSE(CadPipeCatalogFind(st, {CadPipePartType::Reducer, "4in"}, &name, log));
  CHECK(Said(log, "small-end size"));
  REQUIRE(CadPipeCatalogFind(st, {CadPipePartType::Reducer, "4in", CadPipePressureClass::None, "2in"}, &name, log));
  CHECK(name == "4in_x_2in_REDUCER_CONC");
  CHECK_FALSE(CadPipeCatalogFind(st, {CadPipePartType::Nozzle, "6in"}, &name, log));
  CHECK(Said(log, "pressure class"));
  REQUIRE(CadPipeCatalogFind(st, {CadPipePartType::Nozzle, "6in", CadPipePressureClass::CS300}, &name, log));
  CHECK(name == "6in_NOZZLE_CS300");

  CadBlockDefinition own;
  own.name = "SHOP ELBOW";
  own.partType = CadPipePartType::Elbow90;
  own.nominalSize = "6in";
  st.drawing.blockDefs.push_back(own);
  REQUIRE(CadPipeCatalogFind(st, {CadPipePartType::Elbow90, "6in"}, &name, log));
  CHECK(name == "SHOP ELBOW");

  // The user's reducing tee wins for its own sizes and no others; its ports say what those are.
  own.name = "SHOP TEE";
  own.partType = CadPipePartType::Tee;
  for (const char* size : {"6in", "6in", "3in"}) {
    CadBlockConnection port;
    port.nominalSize = size;
    own.connections.push_back(port);
  }
  st.drawing.blockDefs.push_back(own);
  const auto tee = [&](const char* branch) {
    REQUIRE(CadPipeCatalogFind(st, {CadPipePartType::Tee, "6in", CadPipePressureClass::None, branch}, &name, log));
    return name;
  };
  CHECK(tee("3in") == "SHOP TEE");
  CHECK(tee("4in") == "6in_x_4in_TEE");
  CHECK(tee("6in") == "6in_TEE");
  own.name = "SHOP EQUAL TEE";
  own.connections.back().nominalSize = "6in";
  st.drawing.blockDefs.push_back(own);
  CHECK(tee("6in") == "SHOP EQUAL TEE");
}

TEST_CASE("The Pipe Fittings window lists reducers by either end and olets on their own tab", "[fittings]") {
  AppCommandState st;
  std::vector<CadBlockLibraryEntry> entries;
  CadBlocksCollectLibraryEntries(st, &entries);
  std::vector<CadBlockLibraryEntry> rows;
  const auto has = [&](const char* name) {
    for (const CadBlockLibraryEntry& e : rows)
      if (e.name == name)
        return true;
    return false;
  };
  CadPipePaletteCollectRows(entries, "3in", CadPipePressureClass::None, CadPipePaletteCategory::Fittings, &rows);
  CHECK(has("3in_x_2in_REDUCER_CONC"));
  CHECK(has("4in_x_3in_REDUCER_CONC"));
  CHECK(has("3in_CAP"));
  CHECK_FALSE(has("4in_x_3in_TEE"));
  CHECK_FALSE(has("3in_x_1in_WELDOLET"));
  CadPipePaletteCollectRows(entries, "3in", CadPipePressureClass::None, CadPipePaletteCategory::Olets, &rows);
  CHECK(has("3in_x_1in_WELDOLET"));
  REQUIRE_FALSE(rows.empty());
  CHECK(rows.front().secondSize == "0.5in");
}

TEST_CASE("A drawing with standard fittings reopens with them whole", "[fittings]") {
  AppCommandState st;
  std::vector<std::string> log;
  Route(st, "8in", {"0,0", "20,0", "20,20"}, log);
  Route(st, "2in", {"10,0,0", "10,0,8"}, log);
  REQUIRE(st.drawing.cadBlockRefs.size() == 2);
  AppCommandState back;
  const std::filesystem::path path = std::filesystem::temp_directory_path() / "gosurvey-standard-fittings.dwg";
  REQUIRE(ExportDwgFile(st, path.string().c_str(), log));
  REQUIRE(ImportDwgFile(back, path.string().c_str(), log));
  std::filesystem::remove(path);
  REQUIRE(back.drawing.cadBlockRefs.size() == 2);
  for (const char* name : {"8in_ELBOW_90_LR", "8in_x_2in_WELDOLET"}) {
    INFO(name);
    const int a = CadBlockFindDef(st.drawing.blockDefs, name);
    const int b = CadBlockFindDef(back.drawing.blockDefs, name);
    REQUIRE(a >= 0);
    REQUIRE(b >= 0);
    const CadBlockDefinition& was = st.drawing.blockDefs[static_cast<std::size_t>(a)];
    const CadBlockDefinition& now = back.drawing.blockDefs[static_cast<std::size_t>(b)];
    CHECK(now.partType == was.partType);
    CHECK(now.connections.front().centreToEnd == Approx(was.connections.front().centreToEnd));
    REQUIRE(now.content.cadSolids.size() == 1);
    CHECK(brep::ComputeMassProperties(*now.content.cadSolids.front()).volume ==
          Approx(brep::ComputeMassProperties(*was.content.cadSolids.front()).volume));
  }
}
