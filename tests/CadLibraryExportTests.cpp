#include "CadBlocks.hpp"
#include "CadCommands.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

TEST_CASE("LIBEXPORT round-trips transitive fitting geometry", "[issue1660][libexport][blockimport]") {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "gosurvey-libexport-nested";
  fs::create_directories(dir);
  const fs::path dwg = dir / "FITTING.dwg";
  const fs::path sidecar = dir / "FITTING.json";
  fs::remove(dwg);
  fs::remove(sidecar);

  CadBlockDefinition fitting;
  fitting.name = "FITTING";
  fitting.partType = CadPipePartType::Elbow90;
  CadBlockNested bodyRef;
  bodyRef.defName = "body";
  bodyRef.xf.x = 10.0;
  fitting.content.nested.push_back(bodyRef);
  bodyRef.xf.x = 20.0;
  fitting.content.nested.push_back(bodyRef);

  CadBlockDefinition body;
  body.name = "BODY";
  CadBlockNested detailRef;
  detailRef.defName = "DETAIL";
  detailRef.xf.y = 3.0;
  body.content.nested.push_back(detailRef);

  CadBlockDefinition detail;
  detail.name = "DETAIL";
  detail.content.userLinesFlat = {0.f, 0.f, 0.f, 2.f, 0.f, 0.f};
  detail.content.userLineAttrs.resize(1);
  detail.content.lineVis.resize(1);
  CadBlockDefinition unrelated;
  unrelated.name = "UNRELATED";

  AppCommandState st;
  st.drawing.blockDefs = {unrelated, detail, fitting, body};
  std::vector<std::string> log;
  std::istringstream args("FITTING, " + dwg.u8string());

  SECTION("all referenced definitions are present") {
    REQUIRE(CadBlocksTryIdleCommand(st, "libexport", args, log));
    REQUIRE(fs::exists(dwg));

    AppCommandState dest;
    REQUIRE(ImportCadBlocksFromPath(dest, dwg.u8string().c_str(), log));
    const auto& defs = dest.drawing.blockDefs;
    REQUIRE(defs.size() == 3);
    CHECK(CadBlockFindDef(defs, "UNRELATED") < 0);

    CadBlockRef root;
    root.defName = "FITTING";
    std::vector<CadBlockWorldSeg> lines;
    CadBlockCollectWorldLines(defs, root, EntityAttributes{}, &lines);
    REQUIRE(lines.size() == 2);
    std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.x0 < b.x0; });
    CHECK(lines[0].x0 == Catch::Approx(10.0));
    CHECK(lines[0].x1 == Catch::Approx(12.0));
    CHECK(lines[1].x0 == Catch::Approx(20.0));
    CHECK(lines[1].x1 == Catch::Approx(22.0));
    CHECK(lines[0].y0 == Catch::Approx(3.0));
    CHECK(lines[1].y0 == Catch::Approx(3.0));
  }

  SECTION("a transitive reference is missing") {
    st.drawing.blockDefs.erase(st.drawing.blockDefs.begin() + 1);
    REQUIRE(CadBlocksTryIdleCommand(st, "libexport", args, log));
    CHECK_FALSE(fs::exists(dwg));
    CHECK_FALSE(fs::exists(sidecar));
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().find("references missing block \"DETAIL\"") != std::string::npos);
  }
}
