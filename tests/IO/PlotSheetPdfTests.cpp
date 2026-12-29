// REQ-445: the PDF plot honours the Page Setup options, checked on the file it writes.
//
// Each case plots a real layout with one 2-inch line on it, then reads the drawn path back from the PDF with PDFium.
// The placement rules themselves are in PlotSheetTests.cpp.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "commands/CadCommands.hpp"
#include "commands/PaperSpace.hpp"
#include "io/src/PdfPlot.hpp"
#include "io/src/PlotSheetTransform.hpp"
#include "io/src/PlotStyleTable.hpp"

#include <fpdf_edit.h>
#include <fpdf_transformpage.h>
#include <fpdfview.h>
#include <miniz.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>
#include <fstream>

using Catch::Matchers::WithinAbs;

namespace {

constexpr float kSheetW = 11.f;  // a landscape 8.5 x 11 sheet is 11 x 8.5 inches
constexpr float kSheetH = 8.5f;
constexpr float kPt = 72.f;
// Path bounds reach past a line by its stroke, so its measured edge is off by up to the default 0.25 mm (0.71 pt).
constexpr double kLineEdge = 0.75;

struct Bounds {
  float left = 0.f, bottom = 0.f, right = 0.f, top = 0.f;  // points
};

// Plots one 2-inch line from (1,1) to (3,1) on a landscape sheet with the given Page Setup plot options and returns
// the bounds of the path PDFium reads back from the written file.
Bounds PlotLineBounds(const plotsheet::Settings& settings, const std::string& tag) {
  AppCommandState st;
  PaperLayout L;
  L.name = "Sheet";
  L.landscape = true;
  L.portraitWidthIn = kSheetH;  // landscape: sheet width = portraitHeightIn = 11, height = portraitWidthIn = 8.5
  L.portraitHeightIn = kSheetW;
  L.fitToPaper = settings.fitToPaper;
  L.scaleModelPerPaperIn = settings.plotRatio;
  L.offsetXIn = settings.offsetXIn;
  L.offsetYIn = settings.offsetYIn;
  L.centerPlot = settings.centerPlot;
  L.paperLines = {1.f, 1.f, 0.f, 3.f, 1.f, 0.f};
  L.paperLineAttrs.resize(1);
  st.drawing.paperLayouts.push_back(L);

  const std::filesystem::path path = std::filesystem::temp_directory_path() / ("gosurvey-plotsheet-" + tag + ".pdf");
  std::vector<std::string> log;
  // PDFium must be initialised before the plot creates its document (the app does this at start-up).
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));

  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);

  Bounds out;
  bool found = false;
  const int count = FPDFPage_CountObjects(page);
  for (int i = 0; i < count && !found; ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_PATH)
      continue;
    found = FPDFPageObj_GetBounds(obj, &out.left, &out.bottom, &out.right, &out.top) != 0;
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  REQUIRE(found);
  return out;
}

int PlotSurfaceSegmentCount(bool reducedLod, const std::string& tag) {
  AppCommandState st;
  PaperLayout layout;
  layout.name = "Sheet";
  layout.landscape = true;
  layout.portraitWidthIn = kSheetH;
  layout.portraitHeightIn = kSheetW;
  Viewport viewport;
  viewport.modelCenterX = 50.0;
  viewport.modelCenterY = 50.0;
  viewport.scaleModelPerPaperIn = 50.f;
  layout.viewports.push_back(viewport);
  st.drawing.paperLayouts.push_back(layout);

  CadSurface surface;
  surface.name = "EG";
  surface.reducedDisplayLod = reducedLod;
  auto tin = std::make_shared<CadTin>();
  tin->vertsXyz = {0.0, 0.0, 2.0, 100.0, 0.0, 12.0, 100.0, 100.0, 12.0, 0.0, 100.0, 2.0};
  tin->indices = {0, 1, 2, 0, 2, 3};
  surface.tin = std::move(tin);
  st.drawing.cadSurfaces.push_back(std::move(surface));
  st.drawing.cadSurfaceAttrs.push_back(EntityAttributes{});
  st.drawing.cadSurfaceAttrs.back().linetype = "DASHED";
  REQUIRE_FALSE(st.drawing.surfaceStyles.empty());
  st.drawing.surfaceStyles.front().triangles.visible = true;
  st.drawing.surfaceStyles.front().slopeArrowsOn = true;
  EnsureEntityIds(st);

  const auto path = std::filesystem::temp_directory_path() / ("gosurvey-surface-lod-" + tag + ".pdf");
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
  FPDF_DOCUMENT document = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(document != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(document, 0);
  REQUIRE(page != nullptr);
  int segments = 0;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(object) == FPDF_PAGEOBJ_PATH)
      segments += FPDFPath_CountSegments(object);
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(document);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  return segments;
}

}  // namespace

TEST_CASE("Page Setup default plot leaves the line where the layout puts it (REQ-445 no regression, measured)",
          "[plot][req445]") {
  const Bounds b = PlotLineBounds({}, "default");
  CHECK_THAT(b.left, WithinAbs(1.f * kPt, kLineEdge));
  CHECK_THAT(b.right, WithinAbs(3.f * kPt, kLineEdge));
  CHECK_THAT(b.bottom, WithinAbs(1.f * kPt, kLineEdge));
}

TEST_CASE("PDF sheet fills preserve entity and ByLayer opacity", "[plot][hatch][issue1672]") {
  AppCommandState st;
  CadLayerRow layer;
  layer.name = "Hatches";
  layer.color = "#00ff00";
  layer.transparency = 0.25f;
  st.drawing.drawingLayerTable.push_back(layer);

  PaperLayout layout;
  layout.name = "Sheet";
  for (int i = 0; i < 4; ++i) {
    const float x = 1.f + 2.f * i;
    CadFilledRegion fill;
    fill.loopStart = {0};
    fill.vertsXyz = {x, 1.f, 0.f, x + 1.f, 1.f, 0.f, x + 1.f, 2.f, 0.f, x, 2.f, 0.f};
    layout.paperFilledRegions.push_back(std::move(fill));
  }
  // Leave the 4th region without attributes to check the opaque default fallback.
  layout.paperFilledRegionAttrs.resize(3);
  for (auto& attrs : layout.paperFilledRegionAttrs)
    attrs.layer = "hatches";
  layout.paperFilledRegionAttrs[0].color = "#ff0000";
  layout.paperFilledRegionAttrs[0].transparency = 0.60f;
  layout.paperFilledRegionAttrs[2].transparency = 0.f;
  st.drawing.paperLayouts.push_back(std::move(layout));

  const auto path = std::filesystem::temp_directory_path() / "gosurvey-plotsheet-hatch-opacity.pdf";
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);

  std::vector<std::array<unsigned int, 4>> fills;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    int fillMode = 0;
    FPDF_BOOL stroke = 0;
    if (FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_PATH ||
        !FPDFPath_GetDrawMode(obj, &fillMode, &stroke) || fillMode != FPDF_FILLMODE_ALTERNATE)
      continue;
    std::array<unsigned int, 4> rgba{};
    if (FPDFPageObj_GetFillColor(obj, &rgba[0], &rgba[1], &rgba[2], &rgba[3]))
      fills.push_back(rgba);
  }

  // Render at 10 px/in onto white to confirm the saved PDF blends fill opacity, not just metadata.
  constexpr int kPpi = 10;
  const int bw = static_cast<int>(std::lround(FPDF_GetPageWidthF(page) / kPt * kPpi));
  const int bh = static_cast<int>(std::lround(FPDF_GetPageHeightF(page) / kPt * kPpi));
  REQUIRE(bw > 8 * kPpi);
  REQUIRE(bh > 2 * kPpi);
  std::vector<uint8_t> bgra(static_cast<size_t>(bw) * static_cast<size_t>(bh) * 4u, 0xffu);
  FPDF_BITMAP bm = FPDFBitmap_CreateEx(bw, bh, FPDFBitmap_BGRA, bgra.data(), bw * 4);
  REQUIRE(bm != nullptr);
  FPDFBitmap_FillRect(bm, 0, 0, bw, bh, 0xFFFFFFFFu);
  FPDF_RenderPageBitmap(bm, page, 0, 0, bw, bh, 0, 0);
  FPDFBitmap_Destroy(bm);

  auto sampleRgb = [&](float xIn, float yIn) -> std::array<int, 3> {
    const int px = static_cast<int>(std::lround(xIn * kPpi));
    const int py = bh - 1 - static_cast<int>(std::lround(yIn * kPpi));
    const size_t off = (static_cast<size_t>(py) * static_cast<size_t>(bw) + static_cast<size_t>(px)) * 4u;
    return {bgra[off + 2], bgra[off + 1], bgra[off + 0]};
  };
  const auto red60 = sampleRgb(1.5f, 1.5f);    // 40% red over white -> ~(255, 153, 153)
  const auto green25 = sampleRgb(3.5f, 1.5f);  // 75% green over white -> ~(64, 255, 64)
  const auto green0 = sampleRgb(5.5f, 1.5f);   // opaque green -> (0, 255, 0)

  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);

  const std::vector<std::array<unsigned int, 4>> expected = {
      {255u, 0u, 0u, 102u}, {0u, 255u, 0u, 191u}, {0u, 255u, 0u, 255u}, {216u, 216u, 216u, 255u}};
  CHECK(fills == expected);
  CHECK(red60[0] == 255);
  CHECK(std::abs(red60[1] - 153) <= 2);
  CHECK(std::abs(red60[2] - 153) <= 2);
  CHECK(std::abs(green25[0] - 64) <= 2);
  CHECK(green25[1] == 255);
  CHECK(std::abs(green25[2] - 64) <= 2);
  CHECK(green0 == std::array<int, 3>{0, 255, 0});
}

TEST_CASE("Page Setup offset changes the PDF output by the stated amount (REQ-445 a, measured)", "[plot][req445]") {
  plotsheet::Settings s;
  s.offsetXIn = 2.f;
  const Bounds moved = PlotLineBounds(s, "offset");
  CHECK_THAT(moved.left, WithinAbs(3.f * kPt, kLineEdge));
  CHECK_THAT(moved.bottom, WithinAbs(1.f * kPt, kLineEdge));
}

TEST_CASE("Page Setup centre changes the PDF output to the sheet middle (REQ-445 b, measured)", "[plot][req445]") {
  plotsheet::Settings s;
  s.centerPlot = true;
  const Bounds b = PlotLineBounds(s, "centre");
  // The line's middle is x = 2 inches, which must land at the sheet middle x = 5.5 inches.
  CHECK_THAT((b.left + b.right) * 0.5f, WithinAbs(kSheetW * 0.5f * kPt, 0.5));
}

TEST_CASE("Page Setup fit changes the PDF output to fill the sheet (REQ-445 c, measured)", "[plot][req445]") {
  plotsheet::Settings s;
  s.fitToPaper = true;
  const Bounds b = PlotLineBounds(s, "fit");
  CHECK_THAT(b.left, WithinAbs(0.f, kLineEdge));
  CHECK_THAT(b.right, WithinAbs(kSheetW * kPt, kLineEdge));
}

namespace {

// Plots \p L on the sheet and returns the bounds of every page object of type \p wantType (points).
std::vector<Bounds> PlotObjectBounds(AppCommandState& st, int wantType, const std::string& tag) {
  const std::filesystem::path path = std::filesystem::temp_directory_path() / ("gosurvey-plotsheet-" + tag + ".pdf");
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));

  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);
  std::vector<Bounds> out;
  const int count = FPDFPage_CountObjects(page);
  for (int i = 0; i < count; ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(obj) != wantType)
      continue;
    Bounds b;
    if (FPDFPageObj_GetBounds(obj, &b.left, &b.bottom, &b.right, &b.top))
      out.push_back(b);
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  return out;
}

std::vector<std::array<float, 2>> PlotPathPoints(AppCommandState& st, const std::string& tag) {
  const std::filesystem::path path = std::filesystem::temp_directory_path() / ("gosurvey-plotsheet-" + tag + ".pdf");
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);
  std::vector<std::array<float, 2>> points;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_PATH)
      continue;
    for (int si = 0; si < FPDFPath_CountSegments(obj); ++si) {
      FPDF_PATHSEGMENT segment = FPDFPath_GetPathSegment(obj, si);
      float x = 0.f, y = 0.f;
      if (FPDFPathSegment_GetPoint(segment, &x, &y))
        points.push_back({x, y});
    }
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  return points;
}

}  // namespace

TEST_CASE("CTB and STB tables load and resolve their defined plot styles (REQ-485)", "[plot][req485]") {
  const auto writeTable = [](const std::string& extension, const std::string& contents) {
    const auto path = std::filesystem::temp_directory_path() / ("gosurvey-req485" + extension);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << contents;
    file.close();
    return path;
  };
  const auto ctbPath = writeTable(".ctb",
    "PIAFILEVERSION_2.0,CTBVER1\ncustom_lineweight_display_units=0\n"
    "custom_lineweight_table {\n1=0.5\n}\nplot_style {\n6 {\ncolor_policy=4\ncolor=1\nlineweight=1\nscreen=50\n}\n}\n");
  plotstyle::Table ctb;
  std::string error;
  REQUIRE(plotstyle::Load(ctbPath, &ctb, &error));
  REQUIRE(ctb.colorDependent);
  const auto* ctbStyle = plotstyle::Find(ctb, 7, "Normal");
  REQUIRE(ctbStyle != nullptr);
  CHECK(plotstyle::ApplyColor(ctb, ctbStyle, 0x000000u) == 0xFE7F7Fu);
  CHECK_THAT(static_cast<float>(plotstyle::LineweightMm(ctb, ctbStyle, 0.25)), WithinAbs(0.5f, 0.001f));
  std::error_code ec;
  std::filesystem::remove(ctbPath, ec);

  const auto stbPath = writeTable(".stb",
    "PIAFILEVERSION_2.0,STBVER1\nplot_style {\n0 {\nname=Normal\n}\n1 {\nname=Heavy\nlineweight=1\n}\n}\n"
    "custom_lineweight_table {\n1=0.7\n}\n");
  plotstyle::Table stb;
  REQUIRE(plotstyle::Load(stbPath, &stb, &error));
  REQUIRE_FALSE(stb.colorDependent);
  const auto* stbStyle = plotstyle::Find(stb, 1, "Heavy");
  REQUIRE(stbStyle != nullptr);
  CHECK_THAT(static_cast<float>(plotstyle::LineweightMm(stb, stbStyle, 0.25)), WithinAbs(0.7f, 0.001f));
  CHECK(plotstyle::Find(stb, 1, "Missing")->name == "Normal");
  std::filesystem::remove(stbPath, ec);

  const std::string compressedBody = "custom_lineweight_display_units=0\nplot_style {\n0 {\nname=Normal\n}\n}\n";
  std::vector<unsigned char> compressed(mz_compressBound(static_cast<mz_ulong>(compressedBody.size())));
  mz_ulong compressedSize = static_cast<mz_ulong>(compressed.size());
  REQUIRE(mz_compress(compressed.data(), &compressedSize,
                      reinterpret_cast<const unsigned char*>(compressedBody.data()),
                      static_cast<mz_ulong>(compressedBody.size())) == MZ_OK);
  const auto compressedPath = std::filesystem::temp_directory_path() / "gosurvey-req485-compressed.stb";
  {
    std::ofstream file(compressedPath, std::ios::binary | std::ios::trunc);
    file << "PIAFILEVERSION_2.0,STBVER1,compress\r\npmzlibcodec";
    const char tableHeader[8]{};
    file.write(tableHeader, sizeof(tableHeader));
    file.write(reinterpret_cast<const char*>(compressed.data()), static_cast<std::streamsize>(compressedSize));
  }
  plotstyle::Table compressedStb;
  REQUIRE(plotstyle::Load(compressedPath, &compressedStb, &error));
  CHECK(plotstyle::Find(compressedStb, 7, "Normal") != nullptr);
  std::filesystem::remove(compressedPath, ec);

  const std::filesystem::path autodeskStyles =
      "C:/Program Files/Autodesk/AutoCAD 2025/UserDataCache/Plotters/Plot Styles";
  if (std::filesystem::exists(autodeskStyles / "acad.ctb")) {
    plotstyle::Table actualCtb;
    REQUIRE(plotstyle::Load(autodeskStyles / "acad.ctb", &actualCtb, &error));
    CHECK(actualCtb.colorDependent);
    CHECK(plotstyle::Find(actualCtb, 7, "Normal") != nullptr);
  }
  if (std::filesystem::exists(autodeskStyles / "acad.stb")) {
    plotstyle::Table actualStb;
    REQUIRE(plotstyle::Load(autodeskStyles / "acad.stb", &actualStb, &error));
    CHECK_FALSE(actualStb.colorDependent);
    CHECK(plotstyle::Find(actualStb, 7, "Normal") != nullptr);
  }
}

TEST_CASE("A missing configured plot-style table fails before writing PDF (REQ-485)", "[plot][req485]") {
  AppCommandState state;
  PaperLayout layout;
  layout.plotStyleTablePath = (std::filesystem::temp_directory_path() / "gosurvey-no-such-table.ctb").string();
  layout.paperLines = {1.f, 1.f, 0.f, 3.f, 1.f, 0.f};
  layout.paperLineAttrs.resize(1);
  state.drawing.paperLayouts.push_back(layout);
  const auto output = std::filesystem::temp_directory_path() / "gosurvey-req485-invalid.pdf";
  std::vector<std::string> log;
  CHECK_FALSE(PlotLayoutsToPdf(state, {0}, output.string().c_str(), log));
  CHECK_FALSE(std::filesystem::exists(output));
  REQUIRE_FALSE(log.empty());
  CHECK(log.back().find("No PDF was written") != std::string::npos);
}

TEST_CASE("STB styles apply to both pages of a vector PDF batch (REQ-485)", "[plot][req485]") {
  const auto table = std::filesystem::temp_directory_path() / "gosurvey-req485-batch.stb";
  {
    std::ofstream file(table, std::ios::binary | std::ios::trunc);
    file << "PIAFILEVERSION_2.0,STBVER1\nplot_style {\n0 {\nname=Normal\n}\n"
            "1 {\nname=Red Pen\ncolor_policy=4\ncolor=1\n}\n"
            "2 {\nname=Blue Pen\ncolor_policy=4\ncolor=5\n}\n}\n";
  }
  AppCommandState state;
  for (const auto& [name, style] : {std::pair<std::string, std::string>{"Red sheet", "Red Pen"},
                                    {"Blue sheet", "Blue Pen"}}) {
    PaperLayout layout;
    layout.name = name;
    layout.plotStyleTablePath = table.string();
    layout.paperLines = {1.f, 1.f, 0.f, 3.f, 1.f, 0.f};
    EntityAttributes attr;
    attr.plotStyleName = style;
    layout.paperLineAttrs.push_back(attr);
    state.drawing.paperLayouts.push_back(layout);
  }
  const auto output = std::filesystem::temp_directory_path() / "gosurvey-req485-batch.pdf";
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(state, {0, 1}, output.string().c_str(), log));
  FPDF_DOCUMENT document = FPDF_LoadDocument(output.string().c_str(), nullptr);
  REQUIRE(document != nullptr);
  REQUIRE(FPDF_GetPageCount(document) == 2);
  std::vector<uint32_t> colors;
  for (int i = 0; i < 2; ++i) {
    FPDF_PAGE page = FPDF_LoadPage(document, i);
    REQUIRE(page != nullptr);
    bool found = false;
    for (int j = 0; j < FPDFPage_CountObjects(page); ++j) {
      FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, j);
      if (FPDFPageObj_GetType(object) != FPDF_PAGEOBJ_PATH) continue;
      unsigned int r = 0, g = 0, b = 0, a = 0;
      if (!FPDFPageObj_GetStrokeColor(object, &r, &g, &b, &a)) continue;
      colors.push_back((r << 16) | (g << 8) | b);
      found = true;
      break;
    }
    CHECK(found);
    FPDF_ClosePage(page);
  }
  CHECK(colors == std::vector<uint32_t>{0xFF0000u, 0x0000FFu});
  FPDF_CloseDocument(document);
  std::error_code ec;
  std::filesystem::remove(table, ec);
  std::filesystem::remove(output, ec);
}

TEST_CASE("Fit ignores sheet lines on a non-plottable layer (REQ-445 c, measured)", "[plot][req445]") {
  AppCommandState st;
  CadLayerRow hidden;
  hidden.name = "Hidden";
  hidden.on = true;
  hidden.frozen = false;
  hidden.plottable = false;
  st.drawing.drawingLayerTable.push_back(hidden);

  PaperLayout L;
  L.name = "Sheet";
  L.landscape = true;
  L.portraitWidthIn = kSheetH;
  L.portraitHeightIn = kSheetW;
  L.fitToPaper = true;
  // A visible 2-inch line at y = 1 and a far-away line on the hidden layer, which must not count towards the fit.
  L.paperLines = {1.f, 1.f, 0.f, 3.f, 1.f, 0.f, 1.f, 7.f, 0.f, 9.f, 7.f, 0.f};
  L.paperLineAttrs.resize(2);
  L.paperLineAttrs[1].layer = "Hidden";
  st.drawing.paperLayouts.push_back(L);

  const std::vector<Bounds> paths = PlotObjectBounds(st, FPDF_PAGEOBJ_PATH, "hidden-layer");
  REQUIRE(!paths.empty());
  // Visible line only: fitted across the sheet width, so it runs from the left edge to the right edge.
  CHECK_THAT(paths.front().left, WithinAbs(0.f, kLineEdge));
  CHECK_THAT(paths.front().right, WithinAbs(kSheetW * kPt, kLineEdge));
}

TEST_CASE("Page Setup plot ratio changes the PDF output to the stated scale (REQ-445 d, measured)", "[plot][req445]") {
  plotsheet::Settings s;
  s.plotRatio = 2.f;
  const Bounds b = PlotLineBounds(s, "ratio");
  // Half size: the 2-inch line from x = 1 to x = 3 becomes 1 inch long at x = 0.5 to x = 1.5. PDFium's path bounds
  // include the stroke (0.7 pt) around the geometry, so the measured width is about 1 pt longer than the line.
  CHECK_THAT(b.left, WithinAbs(0.5f * kPt, 1.0));
  CHECK_THAT(b.right - b.left, WithinAbs(1.f * kPt, 1.5));
}

TEST_CASE("Fit includes a polyline bulge that bows past its end points (REQ-445 c, measured)", "[plot][req445]") {
  AppCommandState st;
  PaperLayout L;
  L.name = "Sheet";
  L.landscape = true;
  L.portraitWidthIn = kSheetH;
  L.portraitHeightIn = kSheetW;
  L.fitToPaper = true;
  // A semicircle from (1,1) to (3,1). A positive bulge bows it down to y = 0, so the fit must lift that point to the
  // sheet's bottom edge rather than let it fall below the page.
  L.paperPolyOffsets = {0, 2};
  L.paperPolyVerts = {1.f, 1.f, 0.f, 3.f, 1.f, 0.f};
  L.paperPolyVertsBulge = {1.f, 0.f};
  L.paperPolyClosed = {0};
  L.paperPolyAttrs.resize(1);
  st.drawing.paperLayouts.push_back(L);

  const std::vector<Bounds> paths = PlotObjectBounds(st, FPDF_PAGEOBJ_PATH, "bulge");
  REQUIRE(!paths.empty());
  float bottom = paths.front().bottom, top = paths.front().top;
  for (const Bounds& b : paths) {
    bottom = std::min(bottom, b.bottom);
    top = std::max(top, b.top);
  }
  // Fit scales by 11 / 2 (width-limited), so the arc's top at y = 1 lands at 5.5 inches and its bottom at the page edge.
  CHECK_THAT(bottom, WithinAbs(0.f, 1.0));
  CHECK_THAT(top, WithinAbs(5.5f * kPt, 1.0));
}

TEST_CASE("Page Setup plot ratio scales native text in the PDF (REQ-445 d, measured)", "[plot][req445]") {
  // The same 0.5-inch text at 1 : 1 and at 1 : 2. The ratio halves its size and scales its position about the sheet's
  // lower-left corner, so the measured height and left edge both halve (the glyph side bearing scales with the text).
  auto plotText = [](float ratio, const std::string& tag) {
    AppCommandState st;
    PaperLayout L;
    L.name = "Sheet";
    L.landscape = true;
    L.portraitWidthIn = kSheetH;
    L.portraitHeightIn = kSheetW;
    L.scaleModelPerPaperIn = ratio;
    CadAnnotation text;
    text.text = "PLOT";
    text.insX = 1.f;
    text.insY = 1.f;
    text.plottedHeightInches = 0.5f;
    L.paperTexts.push_back(text);
    st.drawing.paperLayouts.push_back(L);
    const std::vector<Bounds> objs = PlotObjectBounds(st, FPDF_PAGEOBJ_TEXT, tag);
    REQUIRE(!objs.empty());
    return objs.front();
  };
  const Bounds full = plotText(1.f, "text-1to1");
  const Bounds half = plotText(2.f, "text-1to2");
  const float fullH = full.top - full.bottom, halfH = half.top - half.bottom;
  REQUIRE(fullH > 0.f);
  CHECK_THAT(halfH, WithinAbs(fullH * 0.5f, 1.0));
  CHECK_THAT(half.left, WithinAbs(full.left * 0.5f, 1.0));
}

TEST_CASE("Fit measures an arc as sheet content (REQ-445 c, measured)", "[plot][req445]") {
  AppCommandState st;
  PaperLayout L;
  L.name = "Sheet";
  L.landscape = true;
  L.portraitWidthIn = kSheetH;
  L.portraitHeightIn = kSheetW;
  L.fitToPaper = true;
  // A semicircle of radius 1 inch centred at (2,2), running from (1,2) through the bottom to (3,2). Its only content
  // is the arc, so without arcs in the extent the sheet would not be fitted and the arc would stay 2 inches wide.
  CadArc arc;
  arc.cx = 2.f;
  arc.cy = 2.f;
  arc.r = 1.f;
  arc.startRad = 3.14159265f;
  arc.sweepRad = 3.14159265f;
  L.paperArcs.push_back(arc);
  st.drawing.paperLayouts.push_back(L);

  const std::vector<Bounds> paths = PlotObjectBounds(st, FPDF_PAGEOBJ_PATH, "arc-fit");
  REQUIRE(!paths.empty());
  // PDFium's path bounds include the stroke (about 0.7 pt), so the edges allow 1 pt.
  CHECK_THAT(paths.front().left, WithinAbs(0.f, 1.0));
  CHECK_THAT(paths.front().right, WithinAbs(kSheetW * kPt, 1.0));
}

TEST_CASE("Closed-polyline viewport boundary clips plotted model strokes as vector paths (REQ-490)",
          "[plot][req490]") {
  AppCommandState st;
  PaperLayout layout;
  layout.name = "Sheet";
  layout.landscape = true;
  layout.portraitWidthIn = 8.5f;
  layout.portraitHeightIn = 11.f;
  Viewport viewport;
  viewport.paperXIn = 2.f;
  viewport.paperYIn = 2.f;
  viewport.paperWIn = 10.f;
  viewport.paperHIn = 8.f;
  viewport.modelCenterX = 0.0;
  viewport.modelCenterY = 0.0;
  viewport.scaleModelPerPaperIn = 1.f;
  viewport.clipBoundary = {{2.f, 2.f, 0.f}, {12.f, 2.f, 0.f}, {5.f, 10.f, 0.f}};
  layout.viewports.push_back(viewport);
  st.drawing.paperLayouts.push_back(layout);
  // This horizontal model line maps to paper x=[0,14], y=4; the triangle intersects it at x=3.25..10.75.
  st.drawing.userLinesFlat = {-7.f, -2.f, 0.f, 7.f, -2.f, 0.f};
  st.drawing.userLineAttrs.resize(1);
  const auto points = PlotPathPoints(st, "req480-viewport-clip");
  bool clippedLineFound = false;
  for (size_t i = 0; i + 1 < points.size(); ++i) {
    const float x0 = points[i][0] / kPt, x1 = points[i + 1][0] / kPt;
    const float y0 = points[i][1] / kPt, y1 = points[i + 1][1] / kPt;
    if (std::fabs(x0 - 2.75f) < 0.02f && std::fabs(x1 - 10.25f) < 0.02f &&
        std::fabs(y0 - 4.f) < 0.02f && std::fabs(y1 - 4.f) < 0.02f)
      clippedLineFound = true;
  }
  CHECK(clippedLineFound);
}

TEST_CASE("Two-vertex bulge viewport clips plotted model strokes to its curved boundary (REQ-490)",
          "[plot][req490]") {
  AppCommandState st;
  PaperLayout layout;
  layout.name = "Sheet";
  layout.landscape = true;
  layout.portraitWidthIn = 8.5f;
  layout.portraitHeightIn = 11.f;
  Viewport viewport;
  viewport.paperXIn = 2.f;
  viewport.paperYIn = 2.f;
  viewport.paperWIn = 4.f;
  viewport.paperHIn = 4.f;
  viewport.scaleModelPerPaperIn = 1.f;
  // Two semicircles form a circle centred at (4,4), with radius 2 inches.
  viewport.clipBoundary = {{2.f, 4.f, 1.f}, {6.f, 4.f, 1.f}};
  layout.viewports.push_back(viewport);
  st.drawing.paperLayouts.push_back(layout);
  st.drawing.userLinesFlat = {-7.f, -1.5f, 0.f, 7.f, -1.5f, 0.f};
  st.drawing.userLineAttrs.resize(1);

  const auto points = PlotPathPoints(st, "req490-two-bulge-clip");
  float minX = std::numeric_limits<float>::infinity();
  float maxX = -minX;
  for (const auto& point : points) {
    if (std::fabs(point[1] / kPt - 2.5f) > 0.03f) continue;
    minX = std::min(minX, point[0] / kPt);
    maxX = std::max(maxX, point[0] / kPt);
  }
  REQUIRE(std::isfinite(minX));
  CHECK_THAT(minX, WithinAbs(4.f - std::sqrt(4.f - 2.25f), 0.03));
  CHECK_THAT(maxX, WithinAbs(4.f + std::sqrt(4.f - 2.25f), 0.03));
}

TEST_CASE("Reduced LOD does not change plotted TIN edge detail", "[plot][req508]") {
  CHECK(PlotSurfaceSegmentCount(true, "reduced") == PlotSurfaceSegmentCount(false, "high"));
}

TEST_CASE("PDF viewport and filled-region RGB packing preserves the blue channel", "[plot][req485]") {
  AppCommandState st;
  PaperLayout layout;
  layout.name = "Sheet";
  layout.landscape = true;
  layout.portraitWidthIn = 8.5f;
  layout.portraitHeightIn = 11.f;
  Viewport viewport;
  viewport.paperXIn = 1.f;
  viewport.paperYIn = 1.f;
  viewport.paperWIn = 8.f;
  viewport.paperHIn = 6.f;
  viewport.scaleModelPerPaperIn = 1.f;
  layout.viewports.push_back(viewport);
  CadFilledRegion fill;
  fill.vertsXyz = {1.0, 1.0, 0.0, 3.0, 1.0, 0.0, 2.0, 3.0, 0.0};
  fill.loopStart = {0};
  layout.paperFilledRegions.push_back(fill);
  EntityAttributes fillAttrs;
  fillAttrs.color = "#0000FF";
  layout.paperFilledRegionAttrs.push_back(fillAttrs);
  st.drawing.paperLayouts.push_back(layout);
  st.drawing.userLinesFlat = {-1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
  st.drawing.userLineAttrs.resize(1);
  st.drawing.userLineAttrs[0].color = "#0000FF";

  const auto path = std::filesystem::temp_directory_path() / "gosurvey-req485-blue-channel.pdf";
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
  FPDF_DOCUMENT document = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(document != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(document, 0);
  REQUIRE(page != nullptr);
  bool blueStrokeFound = false;
  bool blueFillFound = false;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(object) != FPDF_PAGEOBJ_PATH) continue;
    unsigned int r = 0, g = 0, b = 0, a = 0;
    if (FPDFPageObj_GetStrokeColor(object, &r, &g, &b, &a))
      blueStrokeFound = blueStrokeFound || (r == 0 && g == 0 && b == 255);
    if (FPDFPageObj_GetFillColor(object, &r, &g, &b, &a))
      blueFillFound = blueFillFound || (r == 0 && g == 0 && b == 255);
  }
  CHECK(blueStrokeFound);
  CHECK(blueFillFound);
  FPDF_ClosePage(page);
  FPDF_CloseDocument(document);
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

TEST_CASE("Off and hide-plot viewports emit no model content to PDF (REQ-482)", "[plot][req482]") {
  AppCommandState state;
  PaperLayout layout;
  layout.name = "Sheet";
  layout.portraitWidthIn = 11.f;
  layout.portraitHeightIn = 17.f;
  Viewport viewport;
  viewport.paperXIn = 1.f;
  viewport.paperYIn = 1.f;
  viewport.paperWIn = 8.f;
  viewport.paperHIn = 6.f;
  viewport.modelCenterX = 0.0;
  viewport.modelCenterY = 0.0;
  viewport.scaleModelPerPaperIn = 1.f;
  layout.viewports.push_back(viewport);
  state.drawing.paperLayouts.push_back(layout);
  state.drawing.userLinesFlat = {-2.f, 0.f, 0.f, 2.f, 0.f, 0.f};
  state.drawing.userLineAttrs.resize(1);

  CHECK_FALSE(PlotPathPoints(state, "req482-viewport-on").empty());
  state.drawing.paperLayouts[0].viewports[0].hidePlot = true;
  CHECK(PlotPathPoints(state, "req482-viewport-hide-plot").empty());
  state.drawing.paperLayouts[0].viewports[0].hidePlot = false;
  state.drawing.paperLayouts[0].viewports[0].on = false;
  CHECK(PlotPathPoints(state, "req482-viewport-off").empty());
}

namespace {

// Plots a landscape sheet and returns the baseline start of every text object, in sheet inches.
std::vector<std::array<double, 2>> PlottedTextBaselines(AppCommandState& st, const std::string& tag) {
  const auto path = std::filesystem::temp_directory_path() / ("gosurvey-text-anchor-" + tag + ".pdf");
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);
  std::vector<std::array<double, 2>> out;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    FS_MATRIX m{};
    if (FPDFPageObj_GetType(obj) == FPDF_PAGEOBJ_TEXT && FPDFPageObj_GetMatrix(obj, &m))
      out.push_back({m.e / kPt, m.f / kPt});
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  return out;
}

AppCommandState LandscapeSheet() {
  AppCommandState st;
  PaperLayout L;
  L.name = "Sheet";
  L.landscape = true;
  L.portraitWidthIn = kSheetH;
  L.portraitHeightIn = kSheetW;
  st.drawing.paperLayouts.push_back(L);
  return st;
}

}  // namespace

TEST_CASE("A viewport clips glyphs across its custom boundary", "[plot][issue1543]") {
  AppCommandState st = LandscapeSheet();
  auto& layout = st.drawing.paperLayouts[0];
  Viewport vp;
  vp.paperXIn = 2.f;
  vp.paperYIn = 2.f;
  vp.paperWIn = 4.f;
  vp.paperHIn = 4.f;
  vp.scaleModelPerPaperIn = 1.f;
  vp.clipBoundary = {{2.f, 2.f, 0.f}, {6.f, 2.f, 0.f}, {2.f, 6.f, 0.f}};
  layout.viewports.push_back(vp);
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  CadAnnotation text;
  text.kind = CadAnnotation::Kind::Text;
  text.text = "MMMMMMMM";
  bool shx = false;
  SECTION("TrueType") { text.fontFamily = "Arial"; }
  SECTION("SHX") {
    text.fontFamily = "romans.shx";
    shx = true;
  }
  text.plottedHeightInches = 0.5f;
  text.insX = -2.4f;  // baseline starts outside the rectangle and runs through the triangle
  text.insY = -0.75f;
  st.drawing.cadAnnotations.push_back(text);
  text.insX = -20.f;
  st.drawing.cadAnnotations.push_back(text);

  const auto path = std::filesystem::temp_directory_path() /
                    (shx ? "gosurvey-1543-shx-clip.pdf" : "gosurvey-1543-ttf-clip.pdf");
  std::vector<std::string> log;
  FPDF_InitLibrary();
  const bool plotted = PlotLayoutsToPdf(st, {0}, path.string().c_str(), log);
  INFO((log.empty() ? std::string() : log.back()));
  REQUIRE(plotted);
  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page);
  bool found = false;
  int labelObjects = 0;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT form = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(form) != FPDF_PAGEOBJ_FORM)
      continue;
    for (int j = 0; j < FPDFFormObj_CountObjects(form); ++j) {
      FPDF_PAGEOBJECT object = FPDFFormObj_GetObject(form, j);
      if (FPDFPageObj_GetType(object) != (shx ? FPDF_PAGEOBJ_PATH : FPDF_PAGEOBJ_TEXT))
        continue;
      ++labelObjects;
      FPDF_CLIPPATH clip = FPDFPageObj_GetClipPath(object);
      if (!clip)
        continue;
      for (int k = 0; k < FPDFClipPath_CountPaths(clip); ++k)
        found |= FPDFClipPath_CountPathSegments(clip, k) == 4 &&
                 FPDFPathSegment_GetClose(FPDFClipPath_GetPathSegment(clip, k, 3));
    }
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::filesystem::remove(path);
  CHECK(found);
  CHECK(labelObjects == 1);
}

TEST_CASE("Fit ignores a distant off viewport", "[plot][issue1543]") {
  AppCommandState st = LandscapeSheet();
  auto& layout = st.drawing.paperLayouts[0];
  layout.fitToPaper = true;
  layout.paperLines = {1.f, 1.f, 0.f, 3.f, 2.f, 0.f};
  const auto expected = PlotPathPoints(st, "1543-no-viewport");
  REQUIRE_FALSE(expected.empty());
  Viewport vp;
  vp.on = false;
  vp.paperXIn = 100.f;
  vp.paperYIn = 100.f;
  layout.viewports.push_back(vp);
  CHECK(PlotPathPoints(st, "1543-off-viewport") == expected);
}

TEST_CASE("A sheet TEXT plots its baseline one height down its own Y axis, at any angle (issue #1700)", "[plot][issue1700]") {
  for (const double deg : {0.0, 30.0, 90.0, 180.0}) {
    INFO("rotation " << deg);
    const double r = deg * 3.14159265358979323846 / 180.0;
    AppCommandState st = LandscapeSheet();
    CadAnnotation t;
    t.kind = CadAnnotation::Kind::Text;
    t.text = "AB";
    t.fontFamily = "Arial";
    t.plottedHeightInches = 0.5f;
    t.insX = 5.f;
    t.insY = 4.f;
    t.rotationRad = static_cast<float>(r);
    st.drawing.paperLayouts[0].paperTexts = {t};
    st.drawing.paperLayouts[0].paperTextAttrs.resize(1);
    const auto got = PlottedTextBaselines(st, "sheet");
    REQUIRE(got.size() == 1);
    CHECK_THAT(got[0][0], WithinAbs(5.0 + 0.5 * std::sin(r), 0.01));
    CHECK_THAT(got[0][1], WithinAbs(4.0 - 0.5 * std::cos(r), 0.01));
  }
}

TEST_CASE("A model TEXT plots through a viewport on its baseline, where the model draws it (issue #1700)",
          "[plot][issue1700]") {
  AppCommandState st = LandscapeSheet();
  Viewport vp;
  vp.modelCenterX = 0.0;
  vp.modelCenterY = 0.0;
  vp.scaleModelPerPaperIn = 1.f;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  st.drawing.paperLayouts[0].viewports.push_back(vp);
  CadAnnotation t;
  t.kind = CadAnnotation::Kind::Text;
  t.text = "AB";
  t.fontFamily = "Arial";
  t.plottedHeightInches = 0.25f;
  st.drawing.cadAnnotations = {t};  // its baseline at the model point in the viewport's middle
  st.drawing.cadAnnotationAttrs.resize(1);
  const auto got = PlottedTextBaselines(st, "model");
  REQUIRE(got.size() == 1);
  CHECK_THAT(got[0][0], WithinAbs(vp.paperXIn + 0.5 * vp.paperWIn, 0.01));
  CHECK_THAT(got[0][1], WithinAbs(vp.paperYIn + 0.5 * vp.paperHIn, 0.01));
}

TEST_CASE("A table whose rows run up plots each cell's text in its own cell (issue #1700)", "[plot][issue1700]") {
  AppCommandState st = LandscapeSheet();
  CadTable t;
  t.insX = 2.f;
  t.insY = 4.f;
  t.width = 4.f;
  t.height = 2.f;
  t.cols = 1;
  t.cells = {"A", "B"};
  t.fontFamily = "Arial";
  t.plottedHeightInches = 0.25f;
  t.localYFlipped = true;  // rows up from y 4: A in 4..5, B in 5..6
  st.drawing.paperLayouts[0].paperTables = {t};
  st.drawing.paperLayouts[0].paperTableAttrs.resize(1);
  const auto got = PlottedTextBaselines(st, "tableup");
  REQUIRE(got.size() == 2);
  CHECK_THAT(got[0][1], WithinAbs(5.0 - 0.02 - 0.25, 0.01));
  CHECK_THAT(got[1][1], WithinAbs(6.0 - 0.02 - 0.25, 0.01));
  for (const auto& b : got)
    CHECK_THAT(b[0], WithinAbs(2.02, 0.01));
}

namespace {

// A sheet with one viewport centred on model (0,0), 10 model units per sheet inch.
AppCommandState SheetWithViewport(Viewport* vpOut) {
  AppCommandState st = LandscapeSheet();
  Viewport vp;
  vp.modelCenterX = 0.0;
  vp.modelCenterY = 0.0;
  vp.scaleModelPerPaperIn = 10.f;
  st.drawing.modelUnitsPerPlottedInch = 10.f;
  st.drawing.paperLayouts[0].viewports.push_back(vp);
  *vpOut = vp;
  return st;
}

// Every stroked segment's ends on the plotted sheet, in sheet inches.
std::vector<std::array<double, 4>> PlottedSegments(AppCommandState& st, const std::string& tag) {
  const auto path = std::filesystem::temp_directory_path() / ("gosurvey-text-anchor-" + tag + ".pdf");
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);
  std::vector<std::array<double, 4>> out;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_PATH)
      continue;
    float px = 0.f, py = 0.f;
    for (int k = 0; k < FPDFPath_CountSegments(obj); ++k) {
      FPDF_PATHSEGMENT seg = FPDFPath_GetPathSegment(obj, k);
      float x = 0.f, y = 0.f;
      FPDFPathSegment_GetPoint(seg, &x, &y);
      if (FPDFPathSegment_GetType(seg) == FPDF_SEGMENT_LINETO)
        out.push_back({px / kPt, py / kPt, x / kPt, y / kPt});
      px = x;
      py = y;
    }
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  return out;
}

bool HasSegment(const std::vector<std::array<double, 4>>& segs, double x0, double y0, double x1, double y1) {
  const auto close = [](double a, double b) { return std::fabs(a - b) < 0.01; };
  return std::any_of(segs.begin(), segs.end(), [&](const auto& s) {
    return (close(s[0], x0) && close(s[1], y0) && close(s[2], x1) && close(s[3], y1)) ||
           (close(s[2], x0) && close(s[3], y0) && close(s[0], x1) && close(s[1], y1));
  });
}

}  // namespace

TEST_CASE("MTEXT plots along its own axes, line under line, on a sheet and through a viewport (issue #1700)", "[plot][issue1700]") {
  for (const double deg : {0.0, 90.0, 210.0}) {
    INFO("rotation " << deg);
    const double r = deg * 3.14159265358979323846 / 180.0, cr = std::cos(r), sr = std::sin(r);
    Viewport vp;
    AppCommandState st = SheetWithViewport(&vp);
    CadAnnotation m;
    m.kind = CadAnnotation::Kind::Mtext;
    m.text = "one\ntwo";
    m.fontFamily = "Arial";
    m.plottedHeightInches = 0.2f;
    m.mtextAttach = 1;
    m.rotationRad = static_cast<float>(r);
    const bool sheet = deg != 210.0;
    if (sheet) {
      m.insX = 5.f;
      m.insY = 4.f;
      CadMtextPlaceFrame(m, 2.f, 1.f);
      st.drawing.paperLayouts[0].paperTexts = {m};
      st.drawing.paperLayouts[0].paperTextAttrs.resize(1);
    } else {
      CadMtextPlaceFrame(m, 20.f, 10.f);  // top left at model (0,0)
      st.drawing.cadAnnotations = {m};
      st.drawing.cadAnnotationAttrs.resize(1);
    }
    const double ox = sheet ? 5.0 : vp.paperXIn + 0.5 * vp.paperWIn, oy = sheet ? 4.0 : vp.paperYIn + 0.5 * vp.paperHIn;
    const auto got = PlottedTextBaselines(st, "mtext");
    REQUIRE(got.size() == 2);
    for (int line = 0; line < 2; ++line) {
      const double down = 0.2 + 0.28 * line;
      CHECK_THAT(got[static_cast<std::size_t>(line)][0], WithinAbs(ox + down * sr, 0.01));
      CHECK_THAT(got[static_cast<std::size_t>(line)][1], WithinAbs(oy - down * cr, 0.01));
    }
  }
}

TEST_CASE("A model table plots its grid through a viewport, its text at its model size (issue #1700)", "[plot][issue1700]") {
  Viewport vp;
  AppCommandState st = SheetWithViewport(&vp);
  st.drawing.paperLayouts[0].viewports[0].scaleModelPerPaperIn = 20.f;  // half the drawing scale
  CadTable t;
  t.width = 20.f;
  t.height = 8.f;
  t.cols = 2;
  t.cells = {"TITLE", "", "A", "B"};
  t.mergeTitleRow = true;
  t.fontFamily = "Arial";
  t.plottedHeightInches = 0.2f;
  st.drawing.cadTables = {t};
  st.drawing.cadTableAttrs.resize(1);
  const double cx = vp.paperXIn + 0.5 * vp.paperWIn, cy = vp.paperYIn + 0.5 * vp.paperHIn;
  const auto segs = PlottedSegments(st, "tablegrid");
  CHECK(HasSegment(segs, cx, cy, cx + 1.0, cy));                    // top
  CHECK(HasSegment(segs, cx, cy - 0.2, cx + 1.0, cy - 0.2));        // under the title
  CHECK(HasSegment(segs, cx, cy - 0.4, cx + 0.5, cy - 0.4));        // bottom, cell by cell
  CHECK(HasSegment(segs, cx + 0.5, cy - 0.4, cx + 1.0, cy - 0.4));
  CHECK(HasSegment(segs, cx + 0.5, cy - 0.2, cx + 0.5, cy - 0.4));  // between the columns, below the merged title
  CHECK_FALSE(HasSegment(segs, cx + 0.5, cy, cx + 0.5, cy - 0.4));
  const auto text = PlottedTextBaselines(st, "tabletext");
  REQUIRE(text.size() == 3);
  CHECK_THAT(text[0][1], WithinAbs(cy - 0.5 * (0.2 + 0.1), 0.01));  // the title, 0.1 in high here, in the middle of its row
  CHECK(text[0][0] < cx + 0.5);                                     // and centred across it
  CHECK(text[0][0] > cx + 0.2);
  CHECK_THAT(text[1][0], WithinAbs(cx, 0.01));
  CHECK_THAT(text[1][1], WithinAbs(cy - 0.2 - 0.1, 0.01));

  st.drawing.cadTables[0].surveyPointDataRows = true;  // a point table keeps its plotted size, as in Civil 3D
  const auto pointSegs = PlottedSegments(st, "pointtablegrid");
  CHECK(HasSegment(pointSegs, cx, cy, cx + 2.0, cy));
  CHECK(HasSegment(pointSegs, cx, cy - 0.4, cx + 2.0, cy - 0.4));
}

TEST_CASE("A model multileader plots through a viewport: leader, arrowhead and label (issue #1700)", "[plot][issue1700]") {
  Viewport vp;
  AppCommandState st = SheetWithViewport(&vp);
  CadMultileader m;
  m.pathXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  m.arrowSizeWorld = 2.f;
  m.label.kind = CadAnnotation::Kind::Mtext;
  m.label.text = "Note";
  m.label.fontFamily = "Arial";
  m.label.plottedHeightInches = 0.2f;
  m.label.ovHeight = true;
  m.label.insX = 10.f;
  CadMtextPlaceFrame(m.label, 10.f, 2.f);
  st.drawing.cadMultileaders = {m};
  st.drawing.cadMultileaderAttrs.resize(1);
  const double cx = vp.paperXIn + 0.5 * vp.paperWIn, cy = vp.paperYIn + 0.5 * vp.paperHIn;
  const auto segs = PlottedSegments(st, "mleader");
  CHECK(HasSegment(segs, cx, cy, cx + 1.0, cy));
  CHECK(HasSegment(segs, cx, cy, cx + 0.2, cy + 0.2 / 6.0));
  const auto text = PlottedTextBaselines(st, "mleadertext");
  REQUIRE(text.size() == 1);
  CHECK_THAT(text[0][0], WithinAbs(cx + 1.0, 0.01));
  CHECK_THAT(text[0][1], WithinAbs(cy - 0.2, 0.01));
  // Frozen in the viewport, it does not plot.
  st.drawing.cadMultileaderAttrs[0].layer = "NOTES";
  CadLayerRow row;
  row.name = "NOTES";
  st.drawing.drawingLayerTable.push_back(row);
  st.drawing.paperLayouts[0].viewports[0].frozenLayers.push_back("NOTES");
  CHECK(PlottedTextBaselines(st, "mleaderfrozen").empty());
}

TEST_CASE("A dimension plots through a viewport with filled arrowheads and its label centred on its point (issue #1700)", "[plot][issue1700]") {
  Viewport vp;
  AppCommandState st = SheetWithViewport(&vp);
  CadAnnotation d;
  d.kind = CadAnnotation::Kind::DimLinear;
  d.dimExt1X = -10.0;
  d.dimExt2X = 10.0;
  d.dimSignedOffset = 4.0;
  d.insY = 4.f;
  d.text = "20.00";
  d.fontFamily = "Arial";
  d.plottedHeightInches = 0.2f;
  st.drawing.cadAnnotations = {d};
  st.drawing.cadAnnotationAttrs.resize(1);
  const double cx = vp.paperXIn + 0.5 * vp.paperWIn;
  const auto text = PlottedTextBaselines(st, "dimlabel");
  REQUIRE(text.size() == 1);
  CHECK(text[0][0] < cx - 0.05);  // the label starts half its width back of the middle
  CHECK(text[0][0] > cx - 0.5);
  const auto path = std::filesystem::temp_directory_path() / "gosurvey-dim-arrows.pdf";
  std::vector<std::string> log;
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);
  int filled = 0;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    int fill = 0;
    FPDF_BOOL stroke = 0;
    if (FPDFPageObj_GetType(obj) == FPDF_PAGEOBJ_PATH && FPDFPath_GetDrawMode(obj, &fill, &stroke) && fill != 0)
      ++filled;
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  CHECK(filled == 2);
}

TEST_CASE("Text seen through a twisted viewport plots turned with the view (issue #1700)", "[plot][issue1700]") {
  Viewport vp;
  AppCommandState st = SheetWithViewport(&vp);
  CadAnnotation t;
  t.kind = CadAnnotation::Kind::Mtext;
  t.text = "ONE\nTWO";
  t.fontFamily = "Arial";
  t.plottedHeightInches = 0.2f;
  CadMtextPlaceFrame(t, 20.f, 6.f);
  st.drawing.cadAnnotations = {t};
  st.drawing.cadAnnotationAttrs.resize(1);
  const auto plan = PlottedTextBaselines(st, "twistplan");
  st.drawing.paperLayouts[0].viewports[0].camRollDeg = 30.f;
  const auto twisted = PlottedTextBaselines(st, "twisted");
  REQUIRE(plan.size() == 2);
  REQUIRE(twisted.size() == 2);
  // The lines stay one pitch apart, square to the direction they read in.
  const double pitch = plan[0][1] - plan[1][1];
  const double dx = twisted[1][0] - twisted[0][0], dy = twisted[1][1] - twisted[0][1];
  CHECK_THAT(std::hypot(dx, dy), WithinAbs(pitch, 1e-3));
  CHECK_THAT(std::fabs(dx), WithinAbs(pitch * 0.5, 1e-3));
}

TEST_CASE("A table tipped out of plan plots its cell text inside its own cells (issue #1700)", "[plot][issue1700]") {
  Viewport vp;
  AppCommandState st = SheetWithViewport(&vp);
  CadTable t;
  t.width = 20.f;
  t.height = 8.f;
  t.cols = 1;
  t.cells = {"A", "B"};
  t.fontFamily = "Arial";
  t.plottedHeightInches = 0.1f;
  st.drawing.cadTables = {t};
  st.drawing.cadTableAttrs.resize(1);
  REQUIRE(GoSurvey::Document::TransformEntity(st.drawing, {GoSurvey::Document::EntityKind::Table, 0},
                               GoSurvey::Document::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, 1.0471975511965976)));
  const double cy = vp.paperYIn + 0.5 * vp.paperHIn;
  const auto text = PlottedTextBaselines(st, "tilttable");
  REQUIRE(text.size() == 2);
  CHECK_THAT(text[0][1], WithinAbs(cy - 0.05, 0.005));  // one text height down its cell, seen at 60 degrees
  CHECK_THAT(text[1][1], WithinAbs(cy - 0.25, 0.005));
}

TEST_CASE("MTEXT and leader labels stand on their attachment as AutoCAD's do (issue #1700)", "[plot][issue1700]") {
  // -MTEXT exploded in AutoCAD 2025: bottom, the last baseline on the insertion; middle, half the block from
  // the first line's capitals to the last baseline; top, the first baseline one height down.
  for (int attach : {1, 4, 7})
    for (int lines : {1, 2}) {
      INFO("attach " << attach << " lines " << lines);
      Viewport vp;
      AppCommandState st = SheetWithViewport(&vp);
      CadAnnotation m;
      m.kind = CadAnnotation::Kind::Mtext;
      m.text = lines == 1 ? "AB" : "AB\nCD";
      m.fontFamily = "Arial";
      m.plottedHeightInches = 0.2f;
      m.mtextAttach = attach;
      CadMtextPlaceFrame(m, 20.f, 6.f);
      st.drawing.cadAnnotations = {m};
      st.drawing.cadAnnotationAttrs.resize(1);
      CadMultileader ml;
      ml.pathXyz = {0.f, 0.f, 0.f, 5.f, 0.f, 0.f};
      ml.label = m;
      ml.label.ovHeight = ml.label.ovFont = true;
      st.drawing.cadMultileaders = {ml};
      st.drawing.cadMultileaderAttrs.resize(1);
      CadAnnotation sheet = m;
      sheet.insX = 0.5f;
      sheet.insY = 0.5f;
      CadMtextPlaceFrame(sheet, 2.f, 0.6f);
      st.drawing.paperLayouts[0].paperTexts.push_back(sheet);
      st.drawing.paperLayouts[0].paperTextAttrs.push_back({});
      const double cy = vp.paperYIn + 0.5 * vp.paperHIn, h = 0.2, pitch = 1.4 * h;
      const double first = attach == 1 ? -h : attach == 4 ? 0.5 * (h + (lines - 1) * pitch) - h : (lines - 1) * pitch;
      int inViewport = 0, onSheet = 0;
      for (const auto& t : PlottedTextBaselines(st, "attach"))
        for (int l = 0; l < lines; ++l) {
          inViewport += std::fabs(t[1] - (cy + first - l * pitch)) < 0.005;
          onSheet += std::fabs(t[1] - (0.5 + first - l * pitch)) < 0.005;
        }
      CHECK(inViewport == 2 * lines);  // the MTEXT and the leader label
      CHECK(onSheet == lines);
    }
}

TEST_CASE("Block inserts plot: text through a viewport, and text on a sheet (issue #1732)", "[plot][block][issue1732]") {
  CadBlockDefinition def;
  def.name = "B";
  def.content.pushLine({0, 0, 0, 1, 0, 0});
  def.content.userLineAttrs.push_back({});
  CadAnnotation t;
  t.kind = CadAnnotation::Kind::Text;
  t.text = "AB";
  t.fontFamily = "Arial";
  t.plottedHeightInches = 0.25f;
  t.insX = 0.5f;
  t.insY = 0.25f;
  def.content.cadAnnotations = {t};
  def.content.cadAnnotationAttrs.resize(1);
  CadBlockAttrDef hidden;
  hidden.tag = "H";
  hidden.defaultValue = "H";
  hidden.invisible = true;
  def.attrDefs = {hidden};
  CadBlockRef ref;
  ref.defName = "B";
  CadBlockAttrSet(&ref, "H", "H");

  SECTION("through a viewport, unless its layer is frozen there") {
    AppCommandState st = LandscapeSheet();
    Viewport vp;
    vp.scaleModelPerPaperIn = 1.f;
    const double cx = vp.paperXIn + 0.5 * vp.paperWIn, cy = vp.paperYIn + 0.5 * vp.paperHIn;
    st.drawing.modelUnitsPerPlottedInch = 1.f;
    st.drawing.blockDefs = {def};
    st.drawing.cadBlockRefs = {ref};
    st.drawing.cadBlockRefAttrs.resize(1);
    st.drawing.cadBlockRefAttrs[0].layer = "BLK";
    st.drawing.paperLayouts[0].viewports.push_back(vp);
    const auto got = PlottedTextBaselines(st, "blockvp");
    REQUIRE(got.size() == 1);
    CHECK_THAT(got[0][0], WithinAbs(cx + 0.5, 0.01));
    CHECK_THAT(got[0][1], WithinAbs(cy + 0.25, 0.01));
    // Mirrored: its text runs back from the mirrored point.
    st.drawing.cadBlockRefs[0].xf.sx = -1.f;
    const auto mirrored = PlottedTextBaselines(st, "blockmir");
    REQUIRE(mirrored.size() == 1);
    CHECK_THAT(mirrored[0][0], WithinAbs(cx - 0.5, 0.01));
    CHECK_THAT(mirrored[0][1], WithinAbs(cy + 0.25, 0.01));
    // An insert on a frozen layer hides content on its own layers too.
    st.drawing.blockDefs[0].content.cadAnnotationAttrs[0].layer = "OTHER";
    CHECK(PlottedTextBaselines(st, "blockown").size() == 1);
    st.drawing.paperLayouts[0].viewports[0].frozenLayers = {"BLK"};
    CHECK(PlottedTextBaselines(st, "blockfrz").empty());
  }
  SECTION("on a sheet, at its size in drawing units") {
    AppCommandState st = LandscapeSheet();
    st.drawing.modelUnitsPerPlottedInch = 2.f;
    st.drawing.blockDefs = {def};
    ref.xf.x = 4.0;
    ref.xf.y = 3.0;
    st.drawing.paperLayouts[0].paperBlockRefs = {ref};
    st.drawing.paperLayouts[0].paperBlockRefAttrs.resize(1);
    for (const float sy : {1.f, -1.f}) {
      st.drawing.paperLayouts[0].paperBlockRefs[0].xf.sy = sy;
      const auto got = PlottedTextBaselines(st, "blocksheet");
      REQUIRE(got.size() == 1);
      CHECK_THAT(got[0][0], WithinAbs(4.5, 0.01));
      CHECK_THAT(got[0][1], WithinAbs(3.0 + 0.25 * sy, 0.01));
      const auto texts = CadBlockSheetTexts(st.drawing.blockDefs, st.drawing.paperLayouts[0], 2.f);
      REQUIRE(texts.size() == 1);
      CHECK(texts[0].behind == (sy < 0.f));
      CHECK_THAT(texts[0].text.plottedHeightInches, WithinAbs(0.5, 1e-5));
    }
  }
}

TEST_CASE("A mirrored block's MTEXT frame starts where its top-left corner shows (issue #1732)", "[plot][block][issue1732]") {
  CadBlockDefinition def;
  def.name = "B";
  CadAnnotation m;
  m.kind = CadAnnotation::Kind::Mtext;
  m.text = "AB\nCD";
  m.plottedHeightInches = 0.2f;
  m.insX = 2.f;
  m.insY = 3.f;
  m.mtextAttach = 5;
  CadMtextPlaceFrame(m, 4.f, 2.f);  // its top-left corner at (0, 4)
  def.content.cadAnnotations = {m};
  def.content.cadAnnotationAttrs.resize(1);
  CadBlockRef ref;
  ref.defName = "B";
  ref.xf.sx = -1.f;
  std::vector<CadAnnotation> texts;
  std::vector<EntityAttributes> attrs;
  CadBlockCollectWorldAnnotations({def}, ref, &texts, {}, &attrs);
  REQUIRE(texts.size() == 1);
  CHECK(CadAnnotationFlattenShown(texts[0]));
  CHECK_THAT(texts[0].boxMinX, WithinAbs(0.0, 1e-4));
  CHECK_THAT(texts[0].boxMaxY, WithinAbs(4.0, 1e-4));
  CHECK_THAT(CadMtextFrameWidth(texts[0]), WithinAbs(4.0, 1e-4));
  CHECK_THAT(std::cos(texts[0].rotationRad), WithinAbs(-1.0, 1e-4));
}

TEST_CASE("A block's arcs, ellipses and arc edges are drawn and plot through a viewport (issue #1732)", "[plot][block][issue1732]") {
  CadBlockDefinition def;
  def.name = "B";
  CadArc arc;
  arc.r = 1.0;
  arc.sweepRad = 3.1415927f;
  def.content.userArcs = {arc};
  CadEllipse ellipse;
  ellipse.majVx = 2.f;
  ellipse.ratio = 0.5f;
  def.content.userEllipses = {ellipse};
  def.content.userPolylineOffsets = {0, 2};
  def.content.userPolylineVerts = {-3.0, 0.0, 0.0, 3.0, 0.0, 0.0};
  def.content.userPolylineVertsBulge = {1.f, 0.f};  // a half circle below its chord
  def.content.userPolylineClosed = {0};
  CadBlockRef ref;
  ref.defName = "B";
  std::vector<CadBlockWorldSeg> segs;
  CadBlockCollectWorldLines({def}, ref, {}, &segs);
  double top = 0.0, bottom = 0.0, right = 0.0;
  for (const CadBlockWorldSeg& s : segs) {
    top = std::max(top, s.y1);
    bottom = std::min(bottom, s.y1);
    right = std::max(right, s.x1);
  }
  CHECK_THAT(top, WithinAbs(1.0, 0.01));
  CHECK_THAT(bottom, WithinAbs(-3.0, 0.01));
  CHECK_THAT(right, WithinAbs(3.0, 0.01));
  // A curve's chords offer no snap points but its own ends.
  std::vector<CadBlockWorldPoint> snaps;
  CadBlockCollectSnapPoints({def}, ref, &snaps);
  int ends = 0, middles = 0;
  for (const CadBlockWorldPoint& p : snaps) {
    ends += std::fabs(p.y) < 1e-6 && (std::fabs(std::fabs(p.x) - 1.0) < 1e-6 || std::fabs(std::fabs(p.x) - 3.0) < 1e-6);
    middles += std::fabs(p.x) < 1e-6 && (std::fabs(p.y - 1.0) < 1e-6 || std::fabs(p.y + 3.0) < 1e-6);
  }
  CHECK(snaps.size() == 7);  // the insertion point, and two ends and a middle of the arc and of the bulged edge
  CHECK(ends == 4);
  CHECK(middles == 2);
  AppCommandState st = LandscapeSheet();
  Viewport vp;
  vp.scaleModelPerPaperIn = 4.f;
  st.drawing.paperLayouts[0].viewports.push_back(vp);
  st.drawing.blockDefs = {def};
  const auto plottedSegments = [&](const char* tag) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / (std::string("gosurvey-blk-") + tag + ".pdf");
    std::vector<std::string> log;
    FPDF_InitLibrary();
    REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
    FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
    REQUIRE(doc != nullptr);
    FPDF_PAGE page = FPDF_LoadPage(doc, 0);
    int n = 0;
    for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
      FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
      if (FPDFPageObj_GetType(obj) == FPDF_PAGEOBJ_PATH)
        n += FPDFPath_CountSegments(obj);
    }
    FPDF_ClosePage(page);
    FPDF_CloseDocument(doc);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return n;
  };
  const int before = plottedSegments("none");
  st.drawing.cadBlockRefs = {ref};
  st.drawing.cadBlockRefAttrs.resize(1);
  CHECK(plottedSegments("block") >= before + 2 * static_cast<int>(segs.size()));
}

// A note that runs past its frame prints over the title block, or off the page.
TEST_CASE("A long sheet note plots wrapped inside its frame", "[plot][sheet]") {
  for (const std::string family : {"romans.shx", "Arial"}) {
    CAPTURE(family);
    AppCommandState st;
    PaperLayout sheet;
    sheet.landscape = true;
    sheet.portraitWidthIn = kSheetH;
    sheet.portraitHeightIn = kSheetW;
    CadAnnotation note;
    note.kind = CadAnnotation::Kind::Mtext;
    note.fontFamily = family;
    note.text = "ALL DISTANCES SHOWN ARE GROUND DISTANCES 45Â° UNLESS OTHERWISE NOTED ON THIS SHEET";
    note.plottedHeightInches = 0.1;
    note.boxMinX = 1.0;
    note.boxMaxX = 3.0;
    note.boxMinY = 5.0;
    note.boxMaxY = 7.0;
    sheet.paperTexts = {note};
    sheet.paperTextAttrs.resize(1);
    st.drawing.paperLayouts = {sheet};

    const auto path = std::filesystem::temp_directory_path() / "gosurvey-plot-wrap.pdf";
    std::vector<std::string> log;
    FPDF_InitLibrary();
    REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
    FPDF_DOCUMENT document = FPDF_LoadDocument(path.string().c_str(), nullptr);
    REQUIRE(document != nullptr);
    FPDF_PAGE page = FPDF_LoadPage(document, 0);
    REQUIRE(page != nullptr);
    float left = 1.0e9f, bottom = 1.0e9f, right = 0.f, top = 0.f;
    for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
      float l = 0.f, b = 0.f, r = 0.f, t = 0.f;
      REQUIRE(FPDFPageObj_GetBounds(FPDFPage_GetObject(page, i), &l, &b, &r, &t));
      left = std::min(left, l);
      bottom = std::min(bottom, b);
      right = std::max(right, r);
      top = std::max(top, t);
    }
    FPDF_ClosePage(page);
    FPDF_CloseDocument(document);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    CHECK(left >= 1.f * kPt - 1.f);
    CHECK(right <= 3.f * kPt + 1.f);
    CHECK(top <= 7.f * kPt + 2.f);
    CHECK(top - bottom > 0.3f * kPt);  // more than one line
  }
}

TEST_CASE("A twisted plan view plots Civil point labels by their plan setting, in the point's color", "[plot][civil3d]") {
  AppCommandState st;
  CadLayerRow pile, node, text;
  pile.name = "PILE";
  pile.color = "#FF00FF";
  node.name = "NODE";
  text.name = "TEXT";
  text.color = "#FF7F7F";
  st.drawing.drawingLayerTable = {pile, node, text};
  SurveyPointStyleDefinition marker;
  marker.name = "Basic";
  marker.hasExplicitMarkerGeometry = true;
  marker.displayComponents[0].layer = "NODE";
  marker.displayComponents[0].color = "ByBlock";
  marker.displayComponents[1].layer = "TEXT";
  marker.displayComponents[3].visible = false;  // the 3D label, which a plan view must not use
  st.drawing.surveyPointStyles = {marker};
  SurveyPointLabelStyleDefinition label;
  label.name = "Point Number Only";
  label.layer = "TEXT";
  label.color = "ByBlock";
  label.fontFamily = "Arial";
  label.civilTextContents = {"<[16797697(2593)]>"};
  st.drawing.surveyPointLabelStyles = {label};
  SurveyPoint point;
  point.id = 5000;
  point.layer = "PILE";
  point.styleName = "Basic";
  point.labelStyle = SurveyPointLabelStyle::NumberOnly;
  point.labelStyleName = label.name;
  st.drawing.surveyPoints = {point};
  EnsureSurveyPointLabelMtext(st, 0, nullptr);

  PaperLayout L;
  L.name = "Sheet";
  L.landscape = true;
  L.portraitWidthIn = kSheetH;
  L.portraitHeightIn = kSheetW;
  Viewport vp;
  vp.paperXIn = 1.f;
  vp.paperYIn = 1.f;
  vp.paperWIn = 8.f;
  vp.paperHIn = 6.f;
  vp.camRollDeg = 58.f;
  L.viewports = {vp};
  st.drawing.paperLayouts.push_back(L);

  const std::filesystem::path path = std::filesystem::temp_directory_path() / "gosurvey-plot-civil-label.pdf";
  // The label's text and how many magenta marker strokes the page has.
  const auto plot = [&](int* strokes) {
    std::vector<std::string> log;
    FPDF_InitLibrary();
    REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
    FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
    REQUIRE(doc != nullptr);
    FPDF_PAGE page = FPDF_LoadPage(doc, 0);
    REQUIRE(page != nullptr);
    int texts = 0;
    *strokes = 0;
    const auto visit = [&](FPDF_PAGEOBJECT object) {
      unsigned int r = 0, g = 0, b = 0, a = 0;
      if (FPDFPageObj_GetType(object) == FPDF_PAGEOBJ_TEXT) {
        REQUIRE(FPDFPageObj_GetFillColor(object, &r, &g, &b, &a));
        CHECK((r == 255 && g == 0 && b == 255));
        ++texts;
      } else if (FPDFPageObj_GetType(object) == FPDF_PAGEOBJ_PATH &&
                 FPDFPageObj_GetStrokeColor(object, &r, &g, &b, &a) && r == 255 && g == 0 && b == 255) {
        ++*strokes;
      }
    };
    for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
      FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
      visit(object);
      if (FPDFPageObj_GetType(object) == FPDF_PAGEOBJ_FORM)
        for (int k = 0; k < FPDFFormObj_CountObjects(object); ++k)
          visit(FPDFFormObj_GetObject(object, static_cast<unsigned long>(k)));
    }
    FPDF_ClosePage(page);
    FPDF_CloseDocument(doc);
    return texts;
  };
  int strokes = 0;
  CHECK(plot(&strokes) == 1);
  CHECK(strokes > 0);
  // Freezing the marker's own layer in the viewport drops the marker and keeps the label.
  st.drawing.paperLayouts[0].viewports[0].frozenLayers = {"NODE"};
  CHECK(plot(&strokes) == 1);
  CHECK(strokes == 0);
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

TEST_CASE("A closed polyline plots its closing edge and its arc edges through a viewport", "[plot][viewport]") {
  Viewport vp;
  AppCommandState st = SheetWithViewport(&vp);  // 10 units to the inch
  st.drawing.userPolylineOffsets = {0, 4};
  st.drawing.userPolylineVerts = {0.0, 0.0, 0.0, 10.0, 0.0, 0.0, 10.0, 5.0, 0.0, 0.0, 5.0, 0.0};
  st.drawing.userPolylineVertsBulge = {0.0, 0.0, 0.0, 0.0};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.resize(1);
  const double cx = vp.paperXIn + 0.5 * vp.paperWIn, cy = vp.paperYIn + 0.5 * vp.paperHIn;
  CHECK_FALSE(HasSegment(PlottedSegments(st, "openpoly"), cx, cy + 0.5, cx, cy));
  st.drawing.userPolylineClosed = {1};
  CHECK(HasSegment(PlottedSegments(st, "closedpoly"), cx, cy + 0.5, cx, cy));

  // The closing edge as a half circle: counter-clockwise about +Z it swells to the left, about -Z to the right.
  st.drawing.userPolylineVertsBulge = {0.0, 0.0, 0.0, 1.0};
  for (const double nz : {1.0, -1.0}) {
    INFO("normal " << nz);
    st.drawing.userPolylineVertsNormal = {0, 0, nz, 0, 0, nz, 0, 0, nz, 0, 0, nz};
    const auto segs = PlottedSegments(st, "arcpoly");
    CHECK_FALSE(HasSegment(segs, cx, cy + 0.5, cx, cy));
    CHECK(std::any_of(segs.begin(), segs.end(), [&](const auto& s) {
      return std::fabs(s[2] - (cx - 0.25 * nz)) < 0.002 && std::fabs(s[3] - (cy + 0.25)) < 0.002;
    }));
  }
}

TEST_CASE("Underlined single-line text plots its underline in either kind of font", "[plot]") {
  for (const char* font : {"romans.shx", "Arial"}) {
    INFO(font);
    AppCommandState st = LandscapeSheet();
    CadAnnotation text;
    text.kind = CadAnnotation::Kind::Text;
    text.text = "TITLE";
    text.fontFamily = font;
    text.plottedHeightInches = 0.2;
    text.insX = 3.f;
    text.insY = 4.f;  // its top
    text.underline = true;
    st.drawing.paperLayouts[0].paperTexts = {text};
    st.drawing.paperLayouts[0].paperTextAttrs.resize(1);
    const auto segs = PlottedSegments(st, "underline");
    double left = 1e9, right = -1e9;  // of the ink a fifth of the height below the baseline
    for (const auto& s : segs)
      if (std::fabs(s[1] - 3.76) < 0.01 && std::fabs(s[3] - 3.76) < 0.01) {
        left = std::min(left, s[0]);
        right = std::max(right, s[2]);
      }
    CHECK_THAT(left, WithinAbs(3.0, 0.05));
    CHECK(right > 3.4);
    CHECK(right < 4.5);
  }
}

TEST_CASE("A solid hatch inside a block on a sheet plots filled", "[plot][block][hatch]") {
  AppCommandState st;
  CadBlockDefinition def;
  def.name = "ARROW";
  CadFilledRegion fill;
  fill.loopStart = {0};
  fill.vertsXyz = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.5, 2.0, 0.0};
  def.content.cadFilledRegions.push_back(fill);
  st.drawing.blockDefs.push_back(def);
  PaperLayout layout;
  layout.name = "Sheet";
  layout.landscape = true;
  layout.portraitWidthIn = kSheetH;
  layout.portraitHeightIn = kSheetW;
  CadBlockRef ref;
  ref.defName = "ARROW";
  ref.xf.x = 3.0;
  ref.xf.y = 4.0;
  layout.paperBlockRefs.push_back(ref);
  st.drawing.paperLayouts.push_back(layout);
  const auto path = std::filesystem::temp_directory_path() / "gosurvey-plotsheet-block-hatch.pdf";
  std::vector<std::string> log;
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), log));
  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);
  int filled = 0;
  Bounds b;
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    int mode = 0;
    FPDF_BOOL stroke = 0;
    if (FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_PATH || !FPDFPath_GetDrawMode(obj, &mode, &stroke) ||
        mode != FPDF_FILLMODE_ALTERNATE)
      continue;
    ++filled;
    FPDFPageObj_GetBounds(obj, &b.left, &b.bottom, &b.right, &b.top);
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  CHECK(filled == 1);
  CHECK_THAT(b.right - b.left, WithinAbs(1.0 * kPt, 0.1));
  CHECK_THAT(b.top - b.bottom, WithinAbs(2.0 * kPt, 0.1));
}

namespace {
struct HatchPlot {
  int fills = 0;                // filled paths, clipped ones included
  unsigned int fillRgb = 0;     // the last one's color
  std::vector<Bounds> strokes;  // stroked paths
  Bounds inkIn;                 // where the page is not white, in inches
  std::vector<std::string> log;
};

HatchPlot PlotHatches(AppCommandState& st, const std::string& tag) {
  HatchPlot out;
  const auto path = std::filesystem::temp_directory_path() / ("gosurvey-hatch-" + tag + ".pdf");
  FPDF_InitLibrary();
  REQUIRE(PlotLayoutsToPdf(st, {0}, path.string().c_str(), out.log));
  FPDF_DOCUMENT doc = FPDF_LoadDocument(path.string().c_str(), nullptr);
  REQUIRE(doc != nullptr);
  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  REQUIRE(page != nullptr);
  const auto visit = [&](FPDF_PAGEOBJECT obj) {
    int mode = 0;
    FPDF_BOOL stroke = 0;
    if (FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_PATH || !FPDFPath_GetDrawMode(obj, &mode, &stroke))
      return;
    if (mode != FPDF_FILLMODE_NONE) {
      ++out.fills;
      unsigned int red = 0, green = 0, blue = 0, alpha = 0;
      FPDFPageObj_GetFillColor(obj, &red, &green, &blue, &alpha);
      out.fillRgb = (red << 16) | (green << 8) | blue;
    }
    Bounds b;
    if (stroke && FPDFPageObj_GetBounds(obj, &b.left, &b.bottom, &b.right, &b.top))
      out.strokes.push_back(b);
  };
  for (int i = 0; i < FPDFPage_CountObjects(page); ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(obj) == FPDF_PAGEOBJ_FORM)
      for (int k = 0; k < FPDFFormObj_CountObjects(obj); ++k)
        visit(FPDFFormObj_GetObject(obj, static_cast<unsigned long>(k)));
    else
      visit(obj);
  }
  constexpr int kDpi = 50;
  const int w = static_cast<int>(kSheetW * kDpi), h = static_cast<int>(kSheetH * kDpi);
  FPDF_BITMAP bitmap = FPDFBitmap_Create(w, h, 0);
  FPDFBitmap_FillRect(bitmap, 0, 0, w, h, 0xffffffff);
  FPDF_RenderPageBitmap(bitmap, page, 0, 0, w, h, 0, 0);
  const auto* pixels = static_cast<const unsigned char*>(FPDFBitmap_GetBuffer(bitmap));
  int x0 = w, y0 = h, x1 = -1, y1 = -1;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      if (pixels[y * FPDFBitmap_GetStride(bitmap) + x * 4] < 128) {
        x0 = std::min(x0, x), x1 = std::max(x1, x);
        y0 = std::min(y0, y), y1 = std::max(y1, y);
      }
  FPDFBitmap_Destroy(bitmap);
  const auto inches = [](int px) { return static_cast<float>(px) / kDpi; };
  out.inkIn = {inches(x0), inches(h - 1 - y1), inches(x1 + 1), inches(h - y0)};
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);
  std::error_code ec;
  std::filesystem::remove(path, ec);
  return out;
}

CadFilledRegion SquareHatch(double x0, double y0, double size, const std::string& pattern) {
  CadFilledRegion fill;
  fill.loopStart = {0};
  fill.vertsXyz = {x0, y0, 0.0, x0 + size, y0, 0.0, x0 + size, y0 + size, 0.0, x0, y0 + size, 0.0};
  fill.patternName = pattern;
  return fill;
}

// An 11 x 8.5 sheet with one 4 x 4 inch viewport at (2,2), 1:1, looking at the model origin.
AppCommandState HatchSheet() {
  AppCommandState st;
  SetHatchPatternLibrary(st, "*LINES, horizontal lines\n0, 0,0.02, 0,0.04\n");
  PaperLayout layout;
  layout.name = "Sheet";
  layout.landscape = true;
  layout.portraitWidthIn = kSheetH;
  layout.portraitHeightIn = kSheetW;
  CadLayerRow border;  // keeps the viewport's own border off the plot
  border.name = "BORDER";
  border.on = true;
  border.frozen = false;
  border.plottable = false;
  st.drawing.drawingLayerTable.push_back(border);
  Viewport viewport;
  viewport.layer = "BORDER";
  viewport.paperXIn = 2.f;
  viewport.paperYIn = 2.f;
  viewport.paperWIn = 4.f;
  viewport.paperHIn = 4.f;
  viewport.modelCenterX = 0.0;
  viewport.modelCenterY = 0.0;
  viewport.scaleModelPerPaperIn = 1.f;
  layout.viewports.push_back(viewport);
  st.drawing.paperLayouts.push_back(layout);
  return st;
}
}  // namespace

TEST_CASE("A model hatch plots through a viewport, cut at its edge", "[plot][hatch][viewport]") {
  // Model (0,0) is sheet (4,4); a 5 unit square from there runs past the viewport's edge at 6.
  for (const bool inBlock : {false, true}) {
    for (const std::string pattern : {"SOLID", "LINES"}) {
      CAPTURE(inBlock, pattern);
      AppCommandState st = HatchSheet();
      if (inBlock) {
        CadBlockDefinition def;
        def.name = "PATCH";
        def.content.cadFilledRegions.push_back(SquareHatch(0.0, 0.0, 5.0, pattern));
        st.drawing.blockDefs.push_back(def);
        CadBlockRef ref;
        ref.defName = "PATCH";
        st.drawing.cadBlockRefs.push_back(ref);
        st.drawing.cadBlockRefAttrs.resize(1);
      } else {
        st.drawing.cadFilledRegions.push_back(SquareHatch(0.0, 0.0, 5.0, pattern));
        st.drawing.cadFilledRegionAttrs.resize(1);
        st.drawing.cadFilledRegionAttrs[0].color = "White";
      }
      const HatchPlot plot = PlotHatches(st, "viewport");
      if (pattern == "SOLID")
        CHECK(plot.fills == 1);
      else
        CHECK(plot.fills == 0);
      CHECK_THAT(plot.inkIn.left, WithinAbs(4.0, 0.05));
      CHECK_THAT(plot.inkIn.right, WithinAbs(6.0, 0.05));
      CHECK_THAT(plot.inkIn.bottom, WithinAbs(4.0, 0.05));
      CHECK_THAT(plot.inkIn.top, WithinAbs(6.0, 0.05));
    }
  }
}

TEST_CASE("A model hatch on a layer frozen in the viewport does not plot", "[plot][hatch][viewport]") {
  AppCommandState st = HatchSheet();
  st.drawing.cadFilledRegions.push_back(SquareHatch(0.0, 0.0, 1.0, "SOLID"));
  st.drawing.cadFilledRegionAttrs.resize(1);
  st.drawing.cadFilledRegionAttrs[0].layer = "FILL";
  st.drawing.paperLayouts[0].viewports[0].frozenLayers = {"Fill"};
  CHECK(PlotHatches(st, "frozen").fills == 0);
}

TEST_CASE("Hatches on a frozen or off layer do not plot, whatever the case of its name", "[plot][hatch]") {
  for (const bool frozen : {true, false}) {
    for (const std::string pattern : {"SOLID", "LINES"}) {
      CAPTURE(frozen, pattern);
      AppCommandState st = HatchSheet();
      CadLayerRow layer;
      layer.name = "FILL";
      layer.on = frozen;
      layer.frozen = frozen;
      st.drawing.drawingLayerTable.push_back(layer);
      EntityAttributes attrs;
      attrs.layer = "Fill";
      st.drawing.cadFilledRegions.push_back(SquareHatch(0.0, 0.0, 1.0, pattern));  // through the viewport
      st.drawing.cadFilledRegionAttrs = {attrs};
      st.drawing.paperLayouts[0].paperFilledRegions.push_back(SquareHatch(7.0, 1.0, 1.0, pattern));  // on the sheet
      st.drawing.paperLayouts[0].paperFilledRegionAttrs = {attrs};
      const HatchPlot plot = PlotHatches(st, "hidden-layer");
      CHECK(plot.fills == 0);
      CHECK(plot.strokes.empty());
    }
  }
}

TEST_CASE("A viewport's color for a layer colors the hatches on it", "[plot][hatch][viewport]") {
  AppCommandState st = HatchSheet();
  CadLayerRow layer;
  layer.name = "FILL";
  layer.color = "#00ff00";
  st.drawing.drawingLayerTable.push_back(layer);
  Viewport viewport = st.drawing.paperLayouts[0].viewports[0];
  SetViewportLayerColor(viewport, "FILL", "#ff0000");
  CHECK(ViewportLayerColorOverride(viewport, "Fill") != nullptr);
  CHECK(ViewportLayerColorOverride(viewport, "OTHER") == nullptr);
  st.drawing.paperLayouts[0].viewports[0] = viewport;
  EntityAttributes attrs;
  attrs.layer = "Fill";
  st.drawing.cadFilledRegions.push_back(SquareHatch(0.0, 0.0, 1.0, "SOLID"));
  st.drawing.cadFilledRegionAttrs = {attrs};
  const HatchPlot plot = PlotHatches(st, "viewport-color");
  CHECK(plot.fills == 1);
  CHECK(plot.fillRgb == 0xff0000u);
}

TEST_CASE("A patterned hatch on a sheet plots its lines, not a solid", "[plot][hatch]") {
  AppCommandState st = HatchSheet();
  PaperLayout& layout = st.drawing.paperLayouts[0];
  layout.viewports.clear();
  layout.paperFilledRegions.push_back(SquareHatch(1.0, 1.0, 1.0, "LINES"));
  layout.paperFilledRegionAttrs.resize(1);
  const HatchPlot plot = PlotHatches(st, "sheet");
  CHECK(plot.fills == 0);
  CHECK_FALSE(plot.strokes.empty());
  CHECK_THAT(plot.inkIn.left, WithinAbs(1.0, 0.05));
  CHECK_THAT(plot.inkIn.right, WithinAbs(2.0, 0.05));

  layout.paperFilledRegions[0].patternName = "NOSUCH";
  const HatchPlot unknown = PlotHatches(st, "unknown");
  CHECK(unknown.strokes.empty());
  CHECK(std::any_of(unknown.log.begin(), unknown.log.end(),
                    [](const std::string& line) { return line.find("NOSUCH") != std::string::npos; }));
}

TEST_CASE("A dimension on a sheet plots its lines, arrowheads and value", "[plot][sheet]") {
  AppCommandState st = HatchSheet();
  PaperLayout& layout = st.drawing.paperLayouts[0];
  layout.viewports.clear();
  CadAnnotation dim;
  dim.kind = CadAnnotation::Kind::DimLinear;
  dim.dimExt1X = 2.0;
  dim.dimExt1Y = 3.0;
  dim.dimExt2X = 6.0;
  dim.dimExt2Y = 3.0;
  dim.dimSignedOffset = 1.0;
  dim.text = "4.00";
  layout.paperTexts.push_back(dim);
  layout.paperTextAttrs.resize(1);
  const HatchPlot plot = PlotHatches(st, "sheet-dim");
  CHECK(plot.fills >= 2);  // the arrowheads
  CHECK_FALSE(plot.strokes.empty());
  CHECK_THAT(plot.inkIn.left, WithinAbs(2.0, 0.1));
  CHECK_THAT(plot.inkIn.right, WithinAbs(6.0, 0.1));
  CHECK(plot.inkIn.top > 4.0 - 0.1);
}

TEST_CASE("A survey point label plots its borders and dragged leader", "[plot][labels]") {
  Viewport vp;
  AppCommandState st = SheetWithViewport(&vp);
  SurveyPointLabelStyleDefinition style;
  style.name = "Callout";
  style.fontFamily = "Arial";
  SurveyPointLabelComponent name, elevation, blank;
  name.name = "Name";
  name.contents = "OAK";
  name.textHeightPlottedInches = 0.1f;
  elevation = name;
  elevation.name = "Elevation";
  elevation.contents = "101.5";
  elevation.anchorComponent = "Name";
  elevation.yOffsetInches = -0.5;
  elevation.borderVisible = true;
  elevation.rotationDeg = GENERATE(0.0, 90.0);
  blank = name;
  blank.name = "Blank";
  blank.contents = "";
  blank.borderVisible = true;
  style.components = {name, elevation, blank};
  style.leaderArrowSizeInches = 0.2;
  st.drawing.surveyPointLabelStyles.push_back(style);
  SurveyPoint point;
  point.id = 1;
  point.labelStyle = SurveyPointLabelStyle::NumberDesc;
  point.labelStyleName = "Callout";
  st.drawing.surveyPoints = {point};
  EnsureSurveyPointLabelMtext(st, 0, nullptr);
  REQUIRE(st.drawing.cadAnnotations.size() == 1);
  const double px = vp.paperXIn + 0.5 * vp.paperWIn, py = vp.paperYIn + 0.5 * vp.paperHIn;

  // Only the elevation has a border, round its own text at its own angle.
  const auto parts = PlaceSurveyPointLabelParts(st, point, style, st.drawing.cadAnnotations[0], 0.0);
  REQUIRE(parts.size() == 2);
  const auto& part = parts[1];
  const double alongX = part.rotationDeg == 0.0 ? 0.025 : 0.01, alongY = part.rotationDeg == 0.0 ? 0.01 : 0.025;
  const double x0 = px + part.minX - alongX, x1 = px + part.maxX + alongX;
  const double y0 = py + part.minY - alongY, y1 = py + part.maxY + alongY;
  auto segs = PlottedSegments(st, "callout");
  CHECK(segs.size() >= 4);
  CHECK(HasSegment(segs, x0, y0, x1, y0));
  CHECK(HasSegment(segs, x1, y0, x1, y1));
  CHECK(HasSegment(segs, x1, y1, x0, y1));
  CHECK(HasSegment(segs, x0, y1, x0, y0));
  const size_t bordered = segs.size();

  // Dragged two sheet inches east, it gets a leader back to the point.
  CadAnnotation& label = st.drawing.cadAnnotations[0];
  label.surveyLabelHasUserOffset = true;
  label.surveyLabelUserOffsetEast = 20.0;
  RepositionSurveyLabelMtextForPoint(st, 0);
  const double left = px + label.boxMinX / 10.0, mid = py + 0.5 * (label.boxMinY + label.boxMaxY) / 10.0;
  const double elbow = left - 0.2 / 2.36 * 1.6;
  segs = PlottedSegments(st, "callout-dragged");
  CHECK(HasSegment(segs, left, mid, elbow, mid));
  CHECK(HasSegment(segs, elbow, mid, px, py));

  // The style's switches: a border on every dragged component, and no leader.
  st.drawing.surveyPointLabelStyles.back().leaderVisible = false;
  CHECK(PlottedSegments(st, "callout-noleader").size() == bordered);
  st.drawing.surveyPointLabelStyles.back().draggedBorderVisible = true;
  CHECK(PlottedSegments(st, "callout-allborders").size() > bordered);
}
