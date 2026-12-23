// Point-marker block symbols: listing the library, reading a symbol file without touching the
// drawing, and copying a chosen block (with what it nests) into the drawing.

#include "blocks/CadPointMarkerLibrary.hpp"
#include "CadCommands.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;

void AppendMarkerBlocks(std::vector<CadBlockDefinition>& drawing, const std::vector<CadBlockDefinition>& library,
                        const std::string& name) {
  auto blocks = CadBlocksForMarkerImport(drawing, library, name);
  REQUIRE(blocks.has_value());
  for (auto& block : *blocks) drawing.push_back(std::move(block));
}

struct ScratchDir {
  fs::path path;
  explicit ScratchDir(const char* tag) {
    static int counter = 0;
    path = fs::temp_directory_path() / ("gosurvey-markerlib-" + std::string(tag) + "-" + std::to_string(++counter));
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path, ec);
  }
  ~ScratchDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  ScratchDir(const ScratchDir&) = delete;
  ScratchDir& operator=(const ScratchDir&) = delete;
};

void Touch(const fs::path& path, const std::string& text = "0\nEOF\n") {
  fs::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary) << text;
}

/// The same minimal DXF tools/generate_point_marker_symbols.py writes: a circle and a cross.
const char* kSymbolDxf =
    "  0\nSECTION\n  2\nHEADER\n  9\n$ACADVER\n  1\nAC1015\n  9\n$INSUNITS\n 70\n0\n  0\nENDSEC\n"
    "  0\nSECTION\n  2\nENTITIES\n"
    "  0\nCIRCLE\n  8\n0\n 10\n0\n 20\n0\n 30\n0\n 40\n0.5\n"
    "  0\nLINE\n  8\n0\n 10\n-0.5\n 20\n0\n 30\n0\n 11\n0.5\n 21\n0\n 31\n0\n"
    "  0\nLINE\n  8\n0\n 10\n0\n 20\n-0.5\n 30\n0\n 11\n0\n 21\n0.5\n 31\n0\n"
    "  0\nENDSEC\n  0\nEOF\n";

const char* kSymbolTextDxf =
    "  0\nSECTION\n  2\nHEADER\n  9\n$ACADVER\n  1\nAC1015\n  9\n$INSUNITS\n 70\n0\n  0\nENDSEC\n"
    "  0\nSECTION\n  2\nENTITIES\n"
    "  0\nCIRCLE\n  8\n0\n 10\n0\n 20\n0\n 30\n0\n 40\n0.5\n"
    "  0\nTEXT\n  8\n0\n 10\n0\n 20\n0\n 30\n0\n 40\n0.25\n  1\nBM\n"
    "  0\nENDSEC\n  0\nEOF\n";

CadBlockDefinition Def(const std::string& name, std::vector<std::string> nested = {}) {
  CadBlockDefinition definition;
  definition.name = name;
  for (auto& child : nested) {
    CadBlockNested ref;
    ref.defName = child;
    definition.content.nested.push_back(ref);
  }
  return definition;
}

}  // namespace

TEST_CASE("Point marker library lists bundled categories, then user files", "[pointstyle][blocklibrary]") {
  ScratchDir dir("list");
  const fs::path bundled = dir.path / "bundled";
  const fs::path user = dir.path / "user";
  Touch(bundled / "Vegetation" / "Shrub.dxf");
  Touch(bundled / "survey" / "Benchmark.DWG");
  Touch(bundled / "Survey" / "notes.txt");  // not a symbol file (Windows folds survey/Survey together)
  Touch(bundled / "Loose.dxf");             // files outside a category folder are not symbols
  Touch(user / "zeta.dwg");
  Touch(user / "Alpha.dxf");

  const auto files = CadPointMarkerLibraryFilesIn(bundled, user);
  REQUIRE(files.size() == 4);
  CHECK(files[0].category == "survey");
  CHECK(files[0].label == "Benchmark");
  CHECK(files[0].singleSymbol);
  CHECK(files[1].category == "Vegetation");
  CHECK(files[1].label == "Shrub");
  CHECK(files[2].category == kCadUserSymbolsCategory);
  CHECK(files[2].label == "Alpha");
  CHECK_FALSE(files[2].singleSymbol);
  CHECK(files[3].label == "zeta");

  CHECK(CadPointMarkerLibraryFilesIn(dir.path / "missing", fs::path()).empty());
}

TEST_CASE("A symbol file reads as a block named for the file without touching the drawing",
          "[pointstyle][blocklibrary]") {
  ScratchDir dir("read");
  const fs::path file = dir.path / "Survey" / "Ring Cross.dxf";
  Touch(file, kSymbolDxf);
  std::vector<CadBlockDefinition> library;
  std::vector<std::string> log;
  REQUIRE(CadReadBlockLibraryFile(file.u8string(), 48.f, &library, log));
  REQUIRE(CadBlockFindDef(library, "Ring Cross") >= 0);
  const CadBlockDefinition& symbol = library[static_cast<std::size_t>(CadBlockFindDef(library, "Ring Cross"))];
  CHECK(CadBlockListedAsSymbol(symbol));
  double minX = 0, minY = 0, maxX = 0, maxY = 0;
  CadBlockRef ref;
  ref.defName = symbol.name;
  CadBlockWorldAabb(library, ref, &minX, &minY, &maxX, &maxY);
  CHECK(maxX - minX > 0.9f);
  CHECK(maxY - minY > 0.9f);

  SECTION("an unreadable file is refused") {
    CHECK_FALSE(CadReadBlockLibraryFile((dir.path / "missing.dxf").u8string(), 48.f, &library, log));
    CHECK(library.empty());
  }
}

TEST_CASE("Anonymous and matchline blocks are not offered as symbols", "[pointstyle][blocklibrary]") {
  CHECK(CadBlockListedAsSymbol(Def("Hydrant")));
  CHECK_FALSE(CadBlockListedAsSymbol(Def("*U12")));
  CHECK_FALSE(CadBlockListedAsSymbol(Def("")));
  CadBlockDefinition dynamic = Def("Dyn");
  dynamic.dynamicAnonymous = true;
  CHECK_FALSE(CadBlockListedAsSymbol(dynamic));
  CHECK_FALSE(CadBlockListedAsSymbol(Def("_matchline_EASTING")));
}

TEST_CASE("Importing a symbol brings the blocks it nests and keeps existing ones", "[pointstyle][blocklibrary]") {
  AppCommandState st;
  st.drawing.blockDefs.clear();
  CadBlockDefinition existing = Def("Leaf");
  existing.description = "drawing's own";
  st.drawing.blockDefs.push_back(existing);

  CadBlockDefinition libraryLeaf = Def("Leaf");
  libraryLeaf.description = "library";
  // Top nests Mid and an anonymous block; Mid nests Leaf and (cyclically) Top.
  const std::vector<CadBlockDefinition> library = {Def("Top", {"Mid", "*U3"}), Def("Mid", {"Leaf", "Top"}),
                                                   libraryLeaf, Def("*U3"), Def("Unrelated")};
  AppendMarkerBlocks(st.drawing.blockDefs, library, "top");
  CHECK(CadBlockFindDef(st.drawing.blockDefs, "Top") >= 0);
  CHECK(CadBlockFindDef(st.drawing.blockDefs, "Mid") >= 0);
  CHECK(CadBlockFindDef(st.drawing.blockDefs, "*U3") >= 0);
  CHECK(CadBlockFindDef(st.drawing.blockDefs, "Unrelated") < 0);
  const int leaf = CadBlockFindDef(st.drawing.blockDefs, "Leaf");
  REQUIRE(leaf >= 0);
  CHECK(st.drawing.blockDefs[static_cast<std::size_t>(leaf)].description == "drawing's own");
  CHECK(st.drawing.blockDefs.size() == 4);

  SECTION("importing again adds nothing") {
    const auto blocks = CadBlocksForMarkerImport(st.drawing.blockDefs, library, "Top");
    REQUIRE(blocks.has_value());
    CHECK(blocks->empty());
  }
  SECTION("a name the library lacks is refused") {
    CHECK_FALSE(CadBlocksForMarkerImport(st.drawing.blockDefs, library, "Nope").has_value());
  }
}

TEST_CASE("A nested anonymous block whose name the drawing already uses is copied under a fresh name",
          "[pointstyle][blocklibrary]") {
  AppCommandState st;
  st.drawing.blockDefs.clear();
  CadBlockDefinition drawingsOwn = Def("*U3");
  drawingsOwn.description = "drawing's own";
  st.drawing.blockDefs.push_back(drawingsOwn);
  st.drawing.blockDefs.push_back(Def("*U1"));

  CadBlockDefinition libraryAnon = Def("*U3");
  libraryAnon.description = "library";
  const std::vector<CadBlockDefinition> library = {Def("MH", {"*U3"}), libraryAnon};
  AppendMarkerBlocks(st.drawing.blockDefs, library, "MH");
  REQUIRE(st.drawing.blockDefs.size() == 4);

  const CadBlockDefinition& kept = st.drawing.blockDefs[static_cast<std::size_t>(CadBlockFindDef(st.drawing.blockDefs, "*U3"))];
  CHECK(kept.description == "drawing's own");
  const int mh = CadBlockFindDef(st.drawing.blockDefs, "MH");
  REQUIRE(mh >= 0);
  const std::string nestedName = st.drawing.blockDefs[static_cast<std::size_t>(mh)].content.nested.at(0).defName;
  CHECK(nestedName == "*U2");
  const int copied = CadBlockFindDef(st.drawing.blockDefs, nestedName);
  REQUIRE(copied >= 0);
  CHECK(st.drawing.blockDefs[static_cast<std::size_t>(copied)].description == "library");

  SECTION("a reference spelled in another case follows the rename") {
    AppCommandState other;
    other.drawing.blockDefs = {drawingsOwn};
    const std::vector<CadBlockDefinition> mixedCase = {Def("Pole", {"*u3"}), libraryAnon};
    AppendMarkerBlocks(other.drawing.blockDefs, mixedCase, "Pole");
    const int pole = CadBlockFindDef(other.drawing.blockDefs, "Pole");
    REQUIRE(pole >= 0);
    const std::string renamedRef = other.drawing.blockDefs[static_cast<std::size_t>(pole)].content.nested.at(0).defName;
    CHECK(renamedRef == "*U1");
    const int renamedDef = CadBlockFindDef(other.drawing.blockDefs, renamedRef);
    REQUIRE(renamedDef >= 0);
    CHECK(other.drawing.blockDefs[static_cast<std::size_t>(renamedDef)].description == "library");
  }
  SECTION("importing again adds nothing, because the drawing has the symbol") {
    const auto blocks = CadBlocksForMarkerImport(st.drawing.blockDefs, library, "MH");
    REQUIRE(blocks.has_value());
    CHECK(blocks->empty());
  }
}

TEST_CASE("Symbol text is scaled for the destination drawing's scale", "[pointstyle][blocklibrary]") {
  ScratchDir dir("textscale");
  const fs::path file = dir.path / "Labelled.dxf";
  Touch(file, kSymbolTextDxf);
  std::vector<CadBlockDefinition> at20, at40;
  std::vector<std::string> log;
  REQUIRE(CadReadBlockLibraryFile(file.u8string(), 20.f, &at20, log));
  REQUIRE(CadReadBlockLibraryFile(file.u8string(), 40.f, &at40, log));
  const int a = CadBlockFindDef(at20, "Labelled");
  const int b = CadBlockFindDef(at40, "Labelled");
  REQUIRE(a >= 0);
  REQUIRE(b >= 0);
  const auto& textA = at20[static_cast<std::size_t>(a)].content.cadAnnotations;
  const auto& textB = at40[static_cast<std::size_t>(b)].content.cadAnnotations;
  REQUIRE(textA.size() == 1);
  REQUIRE(textB.size() == 1);
  // The same model-unit height is twice as many plotted inches at 1"=20' as at 1"=40'.
  CHECK(textA[0].plottedHeightInches == Catch::Approx(2.f * textB[0].plottedHeightInches));
}

// Developer probe, not run by default: GOSURVEY_PROBE_BLOCK_FILE=<dwg/dxf> lists its symbol blocks.
TEST_CASE("Probe a block library file", "[.probe][blocklibrary]") {
  const char* path = std::getenv("GOSURVEY_PROBE_BLOCK_FILE");
  if (path == nullptr || *path == '\0') SKIP("set GOSURVEY_PROBE_BLOCK_FILE");
  std::vector<CadBlockDefinition> library;
  std::vector<std::string> log;
  REQUIRE(CadReadBlockLibraryFile(path, 48.f, &library, log));
  for (const auto& definition : library)
    if (CadBlockListedAsSymbol(definition)) std::cout << "BLOCK " << definition.name << '\n';
}
