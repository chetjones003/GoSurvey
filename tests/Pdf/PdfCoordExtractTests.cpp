// REQ-399 - extract coordinates from a PDF region into survey points or circles. Pure matching,
// no PDF, no window.

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "GoSurvey/Pdf/PdfCoordExtract.hpp"
#include "GoSurvey/Pdf/PdfDocument.hpp"
#include "GoSurvey/Core/ShxFont.hpp"
#include "pdf/src/PdfShxText.hpp"

#include <algorithm>
#include <string_view>

using namespace pdfview;

namespace {

DimText T(const std::string& s, float x0, float y0, float x1, float y1) { return {s, x0, y0, x1, y1}; }

} // namespace

TEST_CASE("PdfCoordExtract single monument block") {
  // REQ-399 clause 4a: "BRASS CAP CONTROL" / N:303267.23 / E:1887764.63 / EL. 99.35
  std::vector<DimText> texts = {
      T("BRASS CAP CONTROL", 10, 90, 150, 100),
      T("N:303267.23", 10, 75, 100, 85),
      T("E:1887764.63", 10, 60, 100, 70),
      T("EL. 99.35", 10, 45, 100, 55),
  };
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 200, 120);
  REQUIRE(r.status == ExtractStatus::Ok);
  REQUIRE(r.candidates.size() == 1);
  const CoordCandidate& c = r.candidates[0];
  CHECK(c.northing == Catch::Approx(303267.23).margin(1e-6));
  CHECK(c.easting == Catch::Approx(1887764.63).margin(1e-6));
  REQUIRE(c.HasElevation());
  CHECK(*c.elevation == Catch::Approx(99.35).margin(1e-6));
  CHECK(c.description == "BRASS CAP CONTROL");
  CHECK(c.IsSurveyPoint());
  CHECK_FALSE(c.pointNumber.has_value());
}

TEST_CASE("PdfCoordExtract bare northing easting pair") {
  std::vector<DimText> texts = {
      T("N303401.741", 10, 80, 100, 90),
      T("E1887631.271", 10, 65, 100, 75),
  };
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 200, 120);
  REQUIRE(r.status == ExtractStatus::Ok);
  REQUIRE(r.candidates.size() == 1);
  const CoordCandidate& c = r.candidates[0];
  CHECK(c.northing == Catch::Approx(303401.741).margin(1e-6));
  CHECK(c.easting == Catch::Approx(1887631.271).margin(1e-6));
  CHECK_FALSE(c.HasElevation());
  CHECK_FALSE(c.HasDescription());
  CHECK_FALSE(c.IsSurveyPoint()); // REQ-399 clause 6: bare pair becomes a circle, not a point
}

TEST_CASE("PdfCoordExtract point table with header columns") {
  // Header: Point # | Description | Elevation | Northing | Easting
  std::vector<DimText> texts = {
      T("Point #", 0, 100, 40, 110),
      T("Description", 45, 100, 100, 110),
      T("Elevation", 105, 100, 150, 110),
      T("Northing", 155, 100, 210, 110),
      T("Easting", 215, 100, 270, 110),

      T("1", 10, 85, 20, 95),
      T("SIDEWALK", 45, 85, 100, 95),
      T("100.12", 115, 85, 145, 95),
      T("303398.59", 160, 85, 205, 95),
      T("1887382.33", 220, 85, 265, 95),

      T("2", 10, 70, 20, 80),
      T("SIDEWALK", 45, 70, 100, 80),
      T("99.94", 115, 70, 145, 80),
      T("303388.42", 160, 70, 205, 80),
      T("1887394.51", 220, 70, 265, 80),
  };
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 300, 120);
  REQUIRE(r.status == ExtractStatus::Ok);
  REQUIRE(r.candidates.size() == 2);

  CHECK(r.candidates[0].pointNumber.value_or(-1) == 1);
  CHECK(r.candidates[0].description == "SIDEWALK");
  CHECK(r.candidates[0].elevation.value_or(0) == Catch::Approx(100.12).margin(1e-6));
  CHECK(r.candidates[0].northing == Catch::Approx(303398.59).margin(1e-6));
  CHECK(r.candidates[0].easting == Catch::Approx(1887382.33).margin(1e-6));
  CHECK(r.candidates[0].IsSurveyPoint());

  CHECK(r.candidates[1].pointNumber.value_or(-1) == 2);
  CHECK(r.candidates[1].northing == Catch::Approx(303388.42).margin(1e-6));
  CHECK(r.candidates[1].easting == Catch::Approx(1887394.51).margin(1e-6));
}

TEST_CASE("PdfCoordExtract table skips a non-numeric footer row") {
  std::vector<DimText> texts = {
      T("Point #", 0, 100, 40, 110),
      T("Northing", 45, 100, 100, 110),
      T("Easting", 105, 100, 160, 110),
      T("1", 10, 85, 20, 95),
      T("303398.59", 50, 85, 95, 95),
      T("1887382.33", 110, 85, 155, 95),
      T("POINT TABLE TO BE REVISED", 10, 70, 150, 80),
  };
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 300, 120);
  REQUIRE(r.status == ExtractStatus::Ok);
  REQUIRE(r.candidates.size() == 1);
  CHECK(r.candidates[0].pointNumber.value_or(-1) == 1);
  REQUIRE(r.skippedTableRows.size() == 1);
  CHECK(r.skippedTableRows[0].sourceText.find("REVISED") != std::string::npos);
  CHECK(r.skippedTableRows[0].reason.find("Missing") != std::string::npos);
}

TEST_CASE("PdfCoordExtract LRP layout table with foot marks and drawing columns") {
  // MARK | DRAWING | EQUIPMENT | NORTHING | EASTING — coordinates with trailing foot marks.
  std::vector<DimText> texts = {
      T("MARK", 0, 100, 35, 110),
      T("DRAWING", 40, 100, 95, 110),
      T("EQUIPMENT", 100, 100, 175, 110),
      T("NORTHING", 180, 100, 235, 110),
      T("EASTING", 240, 100, 290, 110),

      T("LRP-1", 5, 85, 35, 95),
      T("102", 45, 85, 65, 95),
      T("01", 70, 85, 85, 95),
      T("FAN EJECTOR", 100, 85, 170, 95),
      T("626.319'", 185, 85, 230, 95),
      T("825.298'", 245, 85, 290, 95),

      T("LRP-2", 5, 70, 35, 80),
      T("103", 45, 70, 65, 80),
      T("01", 70, 70, 85, 80),
      T("PDC E CONTAINER", 100, 70, 170, 80),
      T("738.748'", 185, 70, 230, 80),
      T("781.638'", 245, 70, 290, 80),
  };
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 320, 120);
  REQUIRE(r.status == ExtractStatus::Ok);
  REQUIRE(r.candidates.size() == 2);
  CHECK(r.candidates[0].northing == Catch::Approx(626.319).margin(1e-6));
  CHECK(r.candidates[0].easting == Catch::Approx(825.298).margin(1e-6));
  CHECK(r.candidates[0].description == "FAN EJECTOR");
  CHECK(r.candidates[1].northing == Catch::Approx(738.748).margin(1e-6));
  CHECK(r.candidates[1].easting == Catch::Approx(781.638).margin(1e-6));
  CHECK(r.skippedTableRows.empty());
}

TEST_CASE("PdfCoordExtract empty region explains that no text was found") {
  std::vector<DimText> texts; // nothing in the region
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 100, 100);
  REQUIRE(r.status == ExtractStatus::NoText);
  CHECK(r.message.find("No text") != std::string::npos);
  CHECK(r.message.find("No text or vector text") != std::string::npos);
  CHECK(r.candidates.empty());
}

TEST_CASE("PdfCoordExtract text with no northing or easting is reported unparsed") {
  std::vector<DimText> texts = {T("RIGHT OF WAY LINE", 10, 10, 100, 20)};
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 200, 50);
  REQUIRE(r.status == ExtractStatus::Unparsed);
  CHECK(r.message.find("No coordinates were found here") != std::string::npos);
  CHECK(r.message.find("coordinate table") != std::string::npos);
  CHECK(r.message.find("northing/easting pair") != std::string::npos);
  CHECK(r.candidates.empty());
}

TEST_CASE("PdfCoordExtract finds several separate bare-pair callouts in one dragged region") {
  // A dense structural sheet: four separate N/E callouts (corners of a dragged region) plus unrelated
  // dimension/elevation callout text scattered between them (e.g. "EL 101'-6"", "HELICAL PILE(TYP)"),
  // exactly like a user dragging a box over a whole busy plan instead of one tight callout.
  std::vector<DimText> texts = {
      // top-left pair
      T("N303401.741", 10, 490, 95, 500),
      T("E1887261.271", 10, 478, 95, 488),
      // unrelated filler well away from any pair
      T("EL 101'-6\"", 200, 470, 260, 480),
      T("HELICAL PILE(TYP)", 150, 380, 260, 390),
      T("4'-3\"", 300, 420, 330, 430),
      // top-right pair
      T("N303413.338", 500, 490, 585, 500),
      T("E1887672.742", 500, 478, 585, 488),
      // bottom-left pair
      T("N303372.448", 10, 40, 95, 50),
      T("E1887639.462", 10, 28, 95, 38),
      // bottom-right pair
      T("N303384.046", 500, 40, 585, 50),
      T("E1887680.934", 500, 28, 585, 38),
  };
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 600, 520);
  REQUIRE(r.status == ExtractStatus::Ok);
  REQUIRE(r.candidates.size() == 4);
  std::vector<double> norths;
  for (const auto& c : r.candidates) {
    norths.push_back(c.northing);
    CHECK_FALSE(c.HasElevation()); // the "EL 101'-6"" dimension text must not attach to any of them
  }
  std::sort(norths.begin(), norths.end());
  CHECK(norths[0] == Catch::Approx(303372.448).margin(1e-3));
  CHECK(norths[1] == Catch::Approx(303384.046).margin(1e-3));
  CHECK(norths[2] == Catch::Approx(303401.741).margin(1e-3));
  CHECK(norths[3] == Catch::Approx(303413.338).margin(1e-3));
}

TEST_CASE("PdfCoordExtract ignores dense unrelated annotation text near real pairs") {
  // A busy structural sheet: four scattered N/E pairs (as on the real test sheet) surrounded by long
  // run-on dimension/annotation callouts that must never be read as a fifth pair, an elevation, or get
  // glued onto a real pair's description.
  std::vector<DimText> texts = {
      T("N303385.313", 10, 900, 95, 910),
      T("E1887572.524", 10, 888, 95, 898),
      T("BLDG COLUMN & (P2) C L HELICAL PILES 2'-2 1/2\" C L HELICAL PILES 5'-3 3/8\" EL. 101'-0\"", 150, 860, 500, 870),

      T("N303401.741", 300, 900, 385, 910),
      T("E1887631.271", 300, 888, 385, 898),

      T("N303429.767", 600, 900, 685, 910),
      T("E1887731.488", 600, 888, 685, 898),
      T("T.O. RAIL EL 100'-0\"", 400, 700, 500, 710),
      T("HELICAL PILE(TYP)", 450, 650, 560, 660),

      T("N303356.020", 10, 100, 95, 110),
      T("E1887580.716", 10, 88, 95, 98),
  };
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 800, 950);
  REQUIRE(r.status == ExtractStatus::Ok);
  REQUIRE(r.candidates.size() == 4);
  for (const auto& c : r.candidates) {
    CHECK_FALSE(c.HasElevation());
    CHECK_FALSE(c.HasDescription());
  }
}

TEST_CASE("PdfCoordExtract only reads text whose box lies inside the picked region") {
  std::vector<DimText> texts = {
      T("N:303267.23", 10, 75, 100, 85),
      T("E:1887764.63", 10, 60, 100, 70),
      T("N:999999.00", 10, 200, 100, 210), // outside the region below
      T("E:111111.00", 10, 215, 100, 225),
  };
  ExtractResult r = ExtractCoordinates(texts, 0, 0, 200, 100);
  REQUIRE(r.status == ExtractStatus::Ok);
  REQUIRE(r.candidates.size() == 1);
  CHECK(r.candidates[0].northing == Catch::Approx(303267.23).margin(1e-6));
}

TEST_CASE("AutoCAD SHX coordinate extraction preserves plotted values", "[issue1639]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto fixtures = root / "tests/Pdf/fixtures";
  const auto fonts = root / "resources/fonts";
  const auto checkPair = [](const ExtractResult& result) {
    INFO(result.message);
    REQUIRE(result.status == ExtractStatus::Ok);
    REQUIRE(result.candidates.size() == 1);
    CHECK(result.candidates.front().northing == Catch::Approx(123456.789).margin(1e-8));
    CHECK(result.candidates.front().easting == Catch::Approx(987654.321).margin(1e-8));
  };

  for (const char* name : {"arial-oracle.pdf", "romans-comments.pdf", "romans-strokes.pdf"}) {
    INFO(name);
    const auto opened = PdfDocument::Open(fixtures / name);
    REQUIRE(opened.doc != nullptr);
    const auto bare = opened.doc->ExtractPageCoordinates(0, {80, 115, 255, 176}, fonts);
    checkPair(bare);
    CHECK_FALSE(bare.candidates.front().IsSurveyPoint());

    const auto monument = opened.doc->ExtractPageCoordinates(0, {80, 292, 275, 390}, fonts);
    checkPair(monument);
    const auto& point = monument.candidates.front();
    CHECK(point.description == "BRASS CAP CONTROL");
    REQUIRE(point.elevation.has_value());
    CHECK(*point.elevation == Catch::Approx(99.35).margin(1e-8));

    const auto table = opened.doc->ExtractPageCoordinates(0, {80, 225, 450, 275}, fonts);
    checkPair(table);
    REQUIRE(table.candidates.front().pointNumber.has_value());
    CHECK(*table.candidates.front().pointNumber == 1);
  }

  const auto comments = PdfDocument::Open(fixtures / "romans-comments.pdf");
  REQUIRE(comments.doc != nullptr);
  checkPair(comments.doc->ExtractPageCoordinates(0, {285, 440, 337, 530}, fonts));

  const auto strokes = PdfDocument::Open(fixtures / "romans-strokes.pdf");
  REQUIRE(strokes.doc != nullptr);
  const auto table = strokes.doc->ExtractPageCoordinates(0, {80, 203, 450, 275}, fonts);
  checkPair(table);
  REQUIRE(table.skippedTableRows.size() == 1);
  CHECK(table.skippedTableRows.front().reason.find("unreadable SHX") != std::string::npos);

  for (const ObjBox region : {ObjBox{285, 440, 337, 530}, {300, 530, 450, 610}, {400, 610, 525, 670}}) {
    const auto result = strokes.doc->ExtractPageCoordinates(0, region, fonts);
    CHECK(result.candidates.empty());
    CHECK(result.message.find("Vector (SHX) text could not be read") != std::string::npos);
  }

  const auto image = PdfDocument::Open(fixtures / "image-only.pdf");
  REQUIRE(image.doc != nullptr);
  const auto scanned = image.doc->ExtractPageCoordinates(0, {0, 0, 612, 792}, fonts);
  CHECK(scanned.status == ExtractStatus::NoText);
  CHECK(scanned.message.find("unreadable") != std::string::npos);
}

TEST_CASE("An uncertain SHX coordinate cannot create a candidate", "[issue1639]") {
  const std::vector<DimText> runs{
      {"Northing", 20, 30, 70, 40},
      {"Easting", 100, 30, 150, 40},
      {"123.456", 20, 10, 70, 20, 0},
      {"987.654", 100, 10, 150, 20},
  };
  const auto result = ExtractCoordinates(runs, 0, 0, 160, 50);
  CHECK(result.status == ExtractStatus::Ok);
  CHECK(result.candidates.empty());
  REQUIRE(result.skippedTableRows.size() == 1);
  CHECK(result.skippedTableRows.front().reason.find("unreadable SHX") != std::string::npos);
}

TEST_CASE("SHX table strokes read disconnected digits and flag distorted or rotated digits", "[issue1639]") {
  const auto fonts = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "resources/fonts";
  Shx::Font font;
  REQUIRE(font.LoadFromFile(fonts / "romans.shx"));
  std::vector<DimSeg> strokes;
  const float scale = 10.f / font.capHeight();
  const auto add = [&](std::string_view text, float x, float y, int distortIndex = -1, float xScale = 1.f,
                       float yScale = 1.f, float yOffset = 0.f, bool rotate180 = false, float skew = 0.f,
                       bool detachFour = false) {
    for (size_t n = 0; n < text.size(); ++n) {
      const auto* glyph = font.glyph(text[n]);
      REQUIRE(glyph != nullptr);
      const bool target = (distortIndex < 0 && (rotate180 || skew != 0.f)) || static_cast<int>(n) == distortIndex;
      const auto project = [&](const Shx::Vec2& point, size_t polyIndex) {
        const float eps = (detachFour && text[n] == '4') ? static_cast<float>(polyIndex) * 0.005f : 0.f;
        if (target && rotate180)
          return Shx::Vec2{x + (glyph->advance - point.x) * scale, y + (font.capHeight() - point.y) * scale};
        const float sx = target ? xScale : 1.f;
        const float sy = target ? yScale : 1.f;
        const float dy = target ? yOffset : 0.f;
        const float shear = target ? skew * point.y * scale : 0.f;
        return Shx::Vec2{x + point.x * scale * sx + shear + eps, y + point.y * scale * sy + dy};
      };
      for (size_t pi = 0; pi < glyph->strokes.size(); ++pi) {
        const auto& path = glyph->strokes[pi];
        for (size_t i = 1; i < path.size(); ++i) {
          const auto a = project(path[i - 1], pi), b = project(path[i], pi);
          if (a.x != b.x || a.y != b.y)
            strokes.push_back({a.x, a.y, b.x, b.y});
        }
      }
      x += glyph->advance * scale;
    }
  };

  // Surrounding table border and grid dividers must not swallow glyphs or create bogus rows.
  strokes.push_back({10, 10, 290, 10});
  strokes.push_back({290, 10, 290, 340});
  strokes.push_back({290, 340, 10, 340});
  strokes.push_back({10, 340, 10, 10});
  strokes.push_back({140, 10, 140, 340}); // vertical column divider
  strokes.push_back({10, 315, 290, 315}); // horizontal header divider

  add("NORTHING", 30, 320);
  add("EASTING", 160, 320);
  // Disconnected Romans '4' (vertex-split polylines) must still seed a baseline and read exactly.
  add("444.444", 30, 290, -1, 1.f, 1.f, 0.f, false, 0.f, true);
  add("444.444", 160, 290, -1, 1.f, 1.f, 0.f, false, 0.f, true);
  // Upright single-digit 6 and 9 must read cleanly via directed stroke validation.
  add("6", 30, 260);
  add("9", 160, 260);
  // Distorted / displaced digits must invalidate their cell rather than dropping digits.
  add("123.456", 30, 230, 0, 1.f, 2.f);          // leading digit 2x tall
  add("234.567", 160, 230);
  add("123.456", 30, 165, 0, 1.f, 5.f);          // leading digit 5x tall
  add("234.567", 160, 165);
  add("123.456", 30, 130, 0, 0.3f, 0.3f);        // leading digit tiny (0.3x)
  add("234.567", 160, 130);
  add("123.456", 30, 95, 0, 1.f, 1.f, 7.f);      // leading digit raised
  add("234.567", 160, 95);
  add("123.456", 30, 65, 6, 1.f, 1.f, -7.f);     // trailing digit lowered
  add("234.567", 160, 65);
  // All-oblique row (no upright anchors) must still be reported under Skipped table rows.
  add("123.456", 30, 40, -1, 1.f, 1.f, 0.f, false, 0.3f);
  add("234.567", 160, 40, -1, 1.f, 1.f, 0.f, false, 0.3f);
  // Individually 180-degree rotated single-glyph 6 cells must never misread as 9.
  add("6", 30, 15, 0, 1.f, 1.f, 0.f, true);
  add("6", 160, 15, 0, 1.f, 1.f, 0.f, true);

  const auto result = ExtractShxStrokes(strokes, {0, 0, 300, 350}, fonts);
  REQUIRE(result.status == ExtractStatus::Ok);
  REQUIRE(result.candidates.size() == 2);
  CHECK(result.candidates[0].northing == Catch::Approx(444.444).margin(1e-8));
  CHECK(result.candidates[0].easting == Catch::Approx(444.444).margin(1e-8));
  CHECK(result.candidates[1].northing == Catch::Approx(6.0).margin(1e-8));
  CHECK(result.candidates[1].easting == Catch::Approx(9.0).margin(1e-8));
  REQUIRE(result.skippedTableRows.size() == 7);
  for (const auto& row : result.skippedTableRows)
    CHECK(row.reason.find("unreadable SHX") != std::string::npos);

  // A bare pair with a distorted trailing digit must not emit a truncated coordinate.
  std::vector<DimSeg> bareStrokes;
  const auto addBare = [&](std::string_view text, float x, float y, int distortIndex = -1, float s = 1.f) {
    for (size_t n = 0; n < text.size(); ++n) {
      const auto* glyph = font.glyph(text[n]);
      REQUIRE(glyph != nullptr);
      const float m = static_cast<int>(n) == distortIndex ? s : 1.f;
      for (const auto& path : glyph->strokes) {
        for (size_t i = 1; i < path.size(); ++i) {
          const float ax = x + path[i - 1].x * scale * m, ay = y + path[i - 1].y * scale * m;
          const float bx = x + path[i].x * scale * m, by = y + path[i].y * scale * m;
          if (ax != bx || ay != by)
            bareStrokes.push_back({ax, ay, bx, by});
        }
      }
      x += glyph->advance * scale;
    }
  };
  addBare("N123.456", 20, 60, 7, 0.3f); // tiny trailing '6' must not yield N123.45
  addBare("E987.654", 20, 40);
  const auto bareResult = ExtractShxStrokes(bareStrokes, {0, 0, 200, 100}, fonts);
  CHECK(bareResult.candidates.empty());

  // Even in a script font where rotated 6 matches 9 with directed strokes, it must never misread as 9.
  Shx::Font scriptFont;
  REQUIRE(scriptFont.LoadFromFile(fonts / "scriptc.shx"));
  std::vector<DimSeg> scriptStrokes;
  const float scriptScale = 10.f / scriptFont.capHeight();
  const auto addScript = [&](std::string_view text, float x, float y, bool rot180 = false) {
    for (char ch : text) {
      const auto* glyph = scriptFont.glyph(static_cast<unsigned>(ch));
      REQUIRE(glyph != nullptr);
      for (const auto& path : glyph->strokes) {
        for (size_t i = 1; i < path.size(); ++i) {
          const auto proj = [&](const Shx::Vec2& p) {
            return rot180 ? Shx::Vec2{x + (glyph->advance - p.x) * scriptScale,
                                      y + (scriptFont.capHeight() - p.y) * scriptScale}
                          : Shx::Vec2{x + p.x * scriptScale, y + p.y * scriptScale};
          };
          const auto a = proj(path[i - 1]), b = proj(path[i]);
          if (a.x != b.x || a.y != b.y)
            scriptStrokes.push_back({a.x, a.y, b.x, b.y});
        }
      }
      x += glyph->advance * scriptScale;
    }
  };
  addScript("NORTHING", 30, 120);
  addScript("EASTING", 160, 120);
  addScript("6", 30, 80, true);
  addScript("6", 160, 80, true);
  const auto scriptResult = ExtractShxStrokes(scriptStrokes, {0, 0, 300, 160}, fonts);
  CHECK(scriptResult.candidates.empty());
}

TEST_CASE("Scanned coordinate tables preserve printed values", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  // Image-only PDFs rendered from the same synthetic Arial table at the named
  // native resolution. The two skew fixtures rotate the raster by +5/-5 degrees.
  for (const char* file : {"ocr-300.pdf", "ocr-200-skew.pdf", "ocr-600-skew.pdf", "ocr-damaged.pdf"}) {
    INFO(file);
    const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures" / file);
    REQUIRE(opened.doc);
    const auto result = opened.doc->ExtractPageCoordinates(0, {12, 24, 350, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
    INFO(result.message);
    REQUIRE(result.status == ExtractStatus::Ok);
    const std::string name = file;
    REQUIRE_FALSE(result.candidates.empty());
    CHECK(result.candidates.size() + result.skippedTableRows.size() == 2);
    if (name == "ocr-300.pdf")
      CHECK(result.candidates.size() == 2);
    if (name == "ocr-damaged.pdf") {
      REQUIRE(result.candidates.size() == 1);
      CHECK(result.candidates.front().northing == 123456.789);
    }
    for (const auto& candidate : result.candidates) {
      if (candidate.northing == 123456.789) {
        CHECK(candidate.easting == 987654.321);
        CHECK(candidate.elevation == 99.35);
      } else {
        CHECK(candidate.northing == 234567.891);
        CHECK(candidate.easting == 876543.219);
        CHECK(candidate.elevation == 88.46);
      }
      REQUIRE(candidate.sourceImage);
      CHECK_FALSE(candidate.sourceImage->bgra.empty());
    }
    for (const auto& row : result.skippedTableRows)
      CHECK(row.reason == "Low-confidence OCR digit");
  }
}

TEST_CASE("Unreadable scans cannot produce coordinates", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  for (const char* file : {"ocr-fax.pdf", "ocr-too-skewed.pdf", "ocr-just-over-skew.pdf"}) {
    INFO(file);
    const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures" / file);
    REQUIRE(opened.doc);
    const auto result = opened.doc->ExtractPageCoordinates(0, {12, 24, 350, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
    CHECK(result.candidates.empty());
    CHECK(result.message.find("unreadable") != std::string::npos);
  }
}

TEST_CASE("A cancelled scan does not return coordinates", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures/ocr-300.pdf");
  REQUIRE(opened.doc);
  int calls = 0;
  const auto result = opened.doc->ExtractPageCoordinates(
      0, {12, 24, 350, 110}, root / "resources/fonts", [&] { return ++calls > 4; }, RasterizeOcrFonts);
  CHECK(calls > 4);
  CHECK(result.candidates.empty());
}

TEST_CASE("A ruled coordinate table is readable on a letter-size scan", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures/ocr-letter-grid.pdf");
  REQUIRE(opened.doc);
  for (const ObjBox area : {ObjBox{7, 700, 350, 776}, ObjBox{0, 0, 612, 792}}) {
    const auto result = opened.doc->ExtractPageCoordinates(0, area, root / "resources/fonts", {}, RasterizeOcrFonts);
    INFO(result.message);
    REQUIRE(result.candidates.size() == 2);
    CHECK(result.candidates[0].northing == 123456.789);
    CHECK(result.candidates[0].easting == 987654.321);
    CHECK(result.candidates[0].elevation == 99.35);
    CHECK(result.candidates[1].northing == 234567.891);
    CHECK(result.candidates[1].easting == 876543.219);
    CHECK(result.candidates[1].elevation == 88.46);
  }
}

TEST_CASE("Handwriting-like table digits cannot become coordinates", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  for (const auto* name : {"ocr-handwriting.pdf", "ocr-script-face.pdf"}) {
    INFO(name);
    const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures" / name);
    REQUIRE(opened.doc);
    const auto result = opened.doc->ExtractPageCoordinates(0, {12, 24, 350, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
    INFO(result.message);
    REQUIRE(result.candidates.size() == 1);
    CHECK(result.candidates[0].northing == 123456.789);
    CHECK(result.candidates[0].easting == 987654.321);
    CHECK(result.candidates[0].elevation == 99.35);
    REQUIRE_FALSE(result.skippedTableRows.empty());
    CHECK(result.skippedTableRows.front().reason == "Low-confidence OCR digit");
  }
}

TEST_CASE("Printed N/E callouts with colon separators preserve zero digits", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures/ocr-callout.pdf");
  REQUIRE(opened.doc);
  const auto result = opened.doc->ExtractPageCoordinates(0, {12, 24, 350, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
  INFO(result.message);
  REQUIRE(result.candidates.size() == 1);
  CHECK(result.candidates[0].northing == 102304.507);
  CHECK(result.candidates[0].easting == 907605.302);
  CHECK(result.candidates[0].elevation == 90.35);
  CHECK(result.candidates[0].sourceText.find("N:102304.507") != std::string::npos);
}

TEST_CASE("A second OCR fragment cannot overwrite a scanned coordinate field", "[issue1640]") {
  const std::vector<DimText> texts{
    {"NORTHING", 10, 70, 42, 80, 1, true},
    {"EASTING", 70, 70, 100, 80, 1, true},
    {"593503.0813", 10, 52, 46, 62, 1, true},
    {"1349847.", 66, 52, 90, 62, 1, true},
    {"5053", 96, 52, 110, 62, 1, true},
    {"593,487.2213", 10, 34, 46, 44, 1, true},
    {"1,349,910.8809", 65, 34, 110, 44, 1, true},
    {"593346.", 10, 16, 46, 26, 1, true},
    {"1349875.7233", 65, 16, 110, 26, 1, true},
  };
  const auto result = ExtractCoordinates(texts, 0, 0, 140, 90);
  REQUIRE(result.candidates.size() == 1);
  CHECK(result.candidates.front().northing == 593487.2213);
  CHECK(result.candidates.front().easting == 1349910.8809);
  REQUIRE(result.skippedTableRows.size() == 2);
  CHECK(result.skippedTableRows[0].reason == "Multiple OCR fragments in a coordinate field");
  CHECK(result.skippedTableRows[1].reason == "Incomplete or invalid OCR coordinate");
}

TEST_CASE("OCR keeps a thin sign and skips an ambiguous decimal mark", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  for (const auto* name : {"ocr-small-punctuation.pdf", "ocr-ambiguous-comma.pdf"}) {
    INFO(name);
    const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures" / name);
    REQUIRE(opened.doc);
    const auto result = opened.doc->ExtractPageCoordinates(0, {12, 24, 350, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
    INFO(result.message);
    REQUIRE(result.candidates.size() == 1);
    CHECK(result.candidates[0].northing == -123456.789);
    CHECK(result.candidates[0].easting == 987654.321);
    REQUIRE(result.skippedTableRows.size() == 1);
    CHECK(result.skippedTableRows[0].reason == "Low-confidence OCR digit");
  }
}

TEST_CASE("OCR rejects a field cut by the selection and runs behind a vector border", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures/ocr-vector-border.pdf");
  REQUIRE(opened.doc);
  const auto full = opened.doc->ExtractPageCoordinates(0, {12, 24, 350, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
  INFO(full.message);
  REQUIRE(full.candidates.size() == 2);
  CHECK(full.candidates[0].easting == 987654.321);
  const auto clipped = opened.doc->ExtractPageCoordinates(0, {12, 24, 196, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
  CHECK(clipped.candidates.empty());
  CHECK_FALSE(clipped.skippedTableRows.empty());
}

TEST_CASE("Unreadable OCR labels and headers cannot hide coordinate fields", "[issue1640]") {
  const std::vector<DimText> callouts{
    {"N:100", 10, 88, 42, 98, 1, true},
    {"E:???", 10, 70, 42, 80, 0, true},
    {"N:???", 70, 53, 102, 63, 0, true},
    {"E:200", 70, 35, 102, 45, 1, true},
  };
  const auto paired = ExtractCoordinates(callouts, 0, 0, 180, 120);
  CHECK(paired.candidates.empty());
  CHECK(paired.skippedTableRows.size() == 2);
  const std::vector<DimText> table{
    {"NORTHING", 10, 70, 42, 80, 1, true},
    {"EASTING", 70, 70, 100, 80, 1, true},
    {"ELEVAT?ON", 120, 70, 160, 80, 0, true},
    {"593503.0813", 10, 52, 46, 62, 1, true},
    {"1349847.5053", 65, 52, 110, 62, 1, true},
    {"???", 120, 52, 150, 62, 0, true},
  };
  const auto rows = ExtractCoordinates(table, 0, 0, 180, 90);
  CHECK(rows.candidates.empty());
  REQUIRE(rows.skippedTableRows.size() == 1);
  CHECK(rows.skippedTableRows[0].reason == "Low-confidence OCR digit");
}

TEST_CASE("A one-pixel sign is never dropped from a scanned coordinate", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures/ocr-single-pixel-sign.pdf");
  REQUIRE(opened.doc);
  const auto result = opened.doc->ExtractPageCoordinates(0, {12, 24, 350, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
  INFO(result.message);
  CHECK(result.candidates.empty());
  REQUIRE(result.skippedTableRows.size() == 2);
  CHECK(result.skippedTableRows[0].reason == "Low-confidence OCR digit");
}

TEST_CASE("A deskewed page-edge coordinate keeps its leading digit in the review crop", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures/ocr-deskew-edge.pdf");
  REQUIRE(opened.doc);
  const auto page = opened.doc->Sizes().front();
  const auto result = opened.doc->ExtractPageCoordinates(0, {0, 0, page.wPt, page.hPt}, root / "resources/fonts", {}, RasterizeOcrFonts);
  REQUIRE_FALSE(result.candidates.empty());
  const auto& first = result.candidates.front();
  CHECK(first.northing == 123456.789);
  REQUIRE(first.sourceImage);
  // The whole first row spans over 1,030 pixels at 300 dpi. Clamping the
  // deskewed x coordinate to the page edge before rotating loses its start.
  CHECK(first.sourceImage->width >= 1030);
}

TEST_CASE("OCR rejects fragmented callout values", "[issue1640]") {
  for (const auto* fragment : {"456", ".456"}) {
    const std::vector<DimText> texts{
      {"N:123", 10, 70, 42, 80, 1, true},
      {fragment, 49, 70, 65, 80, 1, true},
      {"E:789", 10, 50, 42, 60, 1, true},
    };
    const auto result = ExtractCoordinates(texts, 0, 0, 100, 100);
    CHECK(result.candidates.empty());
    REQUIRE(result.skippedTableRows.size() == 1);
    CHECK(result.skippedTableRows.front().reason == "Fragmented OCR callout");
  }
}

TEST_CASE("Scan DPI comes from the image covering the selected table", "[issue1640]") {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto opened = PdfDocument::Open(root / "tests/Pdf/fixtures/ocr-low-dpi-overlay.pdf");
  REQUIRE(opened.doc);
  const auto result = opened.doc->ExtractPageCoordinates(0, {12, 24, 350, 110}, root / "resources/fonts", {}, RasterizeOcrFonts);
  INFO(result.message);
  REQUIRE(result.candidates.size() == 2);
  CHECK(result.candidates[0].northing == 123456.789);
  CHECK(result.candidates[0].easting == 987654.321);
}
