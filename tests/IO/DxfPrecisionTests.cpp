// DXF coordinate formatting precision and round-trip fixed-point tests (issue #1811).

#include "CadCommands.hpp"
#include "DxfIo.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

struct DxfPrecisionScratchDir {
  std::filesystem::path path;
  explicit DxfPrecisionScratchDir(const char* name) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path = std::filesystem::temp_directory_path() /
           ("gosurvey-" + std::string(name) + "-" + std::to_string(stamp));
    std::filesystem::create_directories(path);
  }
  ~DxfPrecisionScratchDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

std::string ReadBinaryFile(const std::string& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

}  // namespace

TEST_CASE("DXF export preserves full double coordinate precision and stays a byte fixed point",
          "[dxf][precision][issue1811]") {
  DxfPrecisionScratchDir dir("dxf-coord-precision");
  const auto pathA = (dir.path / "a.dxf").string();
  const auto pathB = (dir.path / "b.dxf").string();

  AppCommandState st;
  // LINE at 100.3333337 (issue #1811 acceptance criterion) plus sub-1e-6 coordinates.
  st.drawing.pushLine(CadLineRecord{0.0000015, 0.0000025, 12.3456789, 100.3333337, 50.1234567, -0.0000037});
  st.drawing.userLineAttrs.push_back(EntityAttributes{});

  // CIRCLE with double precision center and radius.
  st.drawing.pushCircle(CadCircleRecord{10.123456789, 20.987654321, 3.14159265, 5.555555555});
  st.drawing.userCircleAttrs.push_back(EntityAttributes{});

  // LWPOLYLINE (flat) with sub-1e-6 vertices.
  st.drawing.userPolylineOffsets = {0, 2};
  st.drawing.pushVertex(CadPolyVertex{1.1111117, 2.2222227, 0.0});
  st.drawing.pushVertex(CadPolyVertex{3.3333337, 4.4444447, 0.0});
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});

  // 3D POLYLINE (4 non-coplanar vertices so it writes POLYLINE/VERTEX/SEQEND, not planar LWPOLYLINE).
  st.drawing.userPolylineOffsets.push_back(6);
  st.drawing.pushVertex(CadPolyVertex{10.1234567, 10.0, 1.1234567});
  st.drawing.pushVertex(CadPolyVertex{20.1234567, 15.0, 2.2345678});
  st.drawing.pushVertex(CadPolyVertex{15.1234567, 25.0, 3.3456789});
  st.drawing.pushVertex(CadPolyVertex{12.9876543, 18.7654321, 9.8765432});
  st.drawing.userPolylineClosed.push_back(0);
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});

  // POINT (CadPoint).
  CadPoint pt{};
  pt.x = 42.123456789;
  pt.y = 84.987654321;
  pt.z = 7.777777777;
  st.drawing.cadPoints.push_back(pt);
  st.drawing.cadPointAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, pathA.c_str(), log));

  AppCommandState in;
  REQUIRE(ImportDxfFile(in, pathA.c_str(), log));
  REQUIRE(in.drawing.lineCount() == 1);
  const CadLineRecord ln = in.drawing.line(0);
  CHECK(ln.x0 + in.drawing.worldDocumentOriginX == 0.0000015);
  CHECK(ln.y0 + in.drawing.worldDocumentOriginY == 0.0000025);
  CHECK(ln.z0 == 12.3456789);
  CHECK(ln.x1 + in.drawing.worldDocumentOriginX == 100.3333337);
  CHECK(ln.y1 + in.drawing.worldDocumentOriginY == 50.1234567);
  CHECK(ln.z1 == -0.0000037);

  REQUIRE(in.drawing.circleCount() == 1);
  const CadCircleRecord circ = in.drawing.circle(0);
  CHECK(circ.cx + in.drawing.worldDocumentOriginX == 10.123456789);
  CHECK(circ.cy + in.drawing.worldDocumentOriginY == 20.987654321);
  CHECK(circ.cz == 3.14159265);
  CHECK(circ.r == 5.555555555);

  REQUIRE(in.drawing.cadPoints.size() == 1);
  CHECK(in.drawing.cadPoints[0].x + in.drawing.worldDocumentOriginX == 42.123456789);
  CHECK(in.drawing.cadPoints[0].y + in.drawing.worldDocumentOriginY == 84.987654321);
  CHECK(in.drawing.cadPoints[0].z == 7.777777777);

  REQUIRE(in.drawing.userPolylineOffsets.size() == 3);
  CHECK(in.drawing.vertex(0).x + in.drawing.worldDocumentOriginX == 1.1111117);
  CHECK(in.drawing.vertex(1).y + in.drawing.worldDocumentOriginY == 4.4444447);
  CHECK(in.drawing.vertex(2).x + in.drawing.worldDocumentOriginX == 10.1234567);
  CHECK(in.drawing.vertex(2).z == 1.1234567);
  CHECK(in.drawing.vertex(4).z == 3.3456789);
  CHECK(in.drawing.vertex(5).x + in.drawing.worldDocumentOriginX == 12.9876543);
  CHECK(in.drawing.vertex(5).z == 9.8765432);

  // First cycle is already a byte-for-byte fixed point (regression-98 invariant).
  REQUIRE(ExportDxfFile(in, pathB.c_str(), log));
  CHECK(ReadBinaryFile(pathA) == ReadBinaryFile(pathB));
}

TEST_CASE("DXF export preserves INSERT and block base precision beyond six decimals", "[dxf][precision][issue1811]") {
  DxfPrecisionScratchDir dir("dxf-block-base-precision");
  const auto path = (dir.path / "block.dxf").string();

  AppCommandState st;
  CadBlockDefinition blk{};
  blk.name = "BASE_BLK";
  blk.baseX = 0.0000015f;
  blk.baseY = 0.0000025f;
  blk.baseZ = 0.0000035f;
  blk.content.pushLine(CadLineRecord{0.0, 0.0, 0.0, 1.0, 0.0, 0.0});
  blk.content.userLineAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(blk);
  CadBlockRef ref{};
  ref.defName = "BASE_BLK";
  ref.xf.x = 75.1234567;
  ref.xf.y = 25.7654321;
  ref.xf.z = 0.0;
  st.drawing.cadBlockRefs.push_back(ref);
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, path.c_str(), log));
  const std::string content = ReadBinaryFile(path);
  CHECK(content.find("0.000002\r\n") == std::string::npos);
  CHECK(content.find("1.5") != std::string::npos);

  AppCommandState in;
  REQUIRE(ImportDxfFile(in, path.c_str(), log));
  REQUIRE(in.drawing.cadBlockRefs.size() == 1);
  CHECK(in.drawing.cadBlockRefs[0].xf.x + in.drawing.worldDocumentOriginX == 75.1234567);
  CHECK(in.drawing.cadBlockRefs[0].xf.y + in.drawing.worldDocumentOriginY == 25.7654321);
}

TEST_CASE("DXF export and import handle finite subnormal coordinates without throwing",
          "[dxf][precision][issue1811]") {
  DxfPrecisionScratchDir dir("dxf-subnormal");
  const auto path = (dir.path / "subnormal.dxf").string();

  AppCommandState st;
  st.drawing.pushLine(CadLineRecord{1e-310, 0.0, 0.0, 10.0, 0.0, 0.0});
  st.drawing.userLineAttrs.push_back(EntityAttributes{});

  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, path.c_str(), log));

  AppCommandState in;
  REQUIRE(ImportDxfFile(in, path.c_str(), log));
  REQUIRE(in.drawing.lineCount() == 1);
  CHECK(in.drawing.line(0).x0 + in.drawing.worldDocumentOriginX == 1e-310);
  CHECK(in.drawing.line(0).x1 + in.drawing.worldDocumentOriginX == 10.0);
}

TEST_CASE("DXF keeps ByLayer objects and the layer table that colors them", "[dxf][layers]") {
  DxfPrecisionScratchDir dir("dxf-bylayer");
  const auto path = (dir.path / "a.dxf").string();

  AppCommandState st;
  CadLayerRow bldg;
  bldg.name = "C-BLDG";
  bldg.color = "Red";
  bldg.locked = true;
  CadLayerRow notes;
  notes.name = "C-NOTE";
  notes.color = "Cyan";
  notes.on = false;
  notes.frozen = true;
  st.drawing.drawingLayerTable = {bldg, notes};

  EntityAttributes byLayer;
  byLayer.layer = "C-BLDG";
  byLayer.color = "ByLayer";
  EntityAttributes own = byLayer;
  own.color = "#00FF00";
  st.drawing.pushLine(CadLineRecord{0, 0, 0, 10, 0, 0});
  st.drawing.userLineAttrs.push_back(byLayer);
  st.drawing.pushLine(CadLineRecord{0, 5, 0, 10, 5, 0});
  st.drawing.userLineAttrs.push_back(own);

  std::vector<std::string> log;
  REQUIRE(ExportDxfFile(st, path.c_str(), log));
  AppCommandState in;
  REQUIRE(ImportDxfFile(in, path.c_str(), log));

  REQUIRE(in.drawing.userLineAttrs.size() == 2);
  CHECK(in.drawing.userLineAttrs[0].color == "ByLayer");
  CHECK(in.drawing.userLineAttrs[1].color == "#00FF00");
  const auto layer = [&](const char* name) {
    for (const CadLayerRow& r : in.drawing.drawingLayerTable)
      if (r.name == name)
        return r;
    FAIL("missing layer " << name);
    return CadLayerRow{};
  };
  CHECK(layer("C-BLDG").color == "#FF0000");
  CHECK(layer("C-BLDG").locked);
  CHECK(layer("C-BLDG").on);
  CHECK(layer("C-NOTE").color == "#00FFFF");
  CHECK_FALSE(layer("C-NOTE").on);
  CHECK(layer("C-NOTE").frozen);
}
