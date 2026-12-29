// Issue #1908: a PDF sheet's dimensions, calibration and scale checks must read what hand math gives. The answers come
// from HandMathPdf.py (60-digit decimals); HandMathPdf.ps1 confirms them by other formulas.
#include "HandMathJob.hpp"

#include "GoSurvey/Pdf/PdfAnnotate.hpp"
#include "GoSurvey/Pdf/PdfMeasure.hpp"
#include "GoSurvey/Pdf/PdfScaleCheck.hpp"

using namespace pdfview;
using handmath::Tally;

namespace {

struct Sheet {
  PageScale scale;
  int decimals;
  std::string length, path, area, around, angle;
  std::vector<std::pair<float, float>> spots;
  double stated, says, reads, percent;
  Unit unit;
};
struct Says {
  std::string text;
  Unit unit;
  double value;
};

void Load(std::vector<Sheet>& sheets, std::vector<Says>& said) {
#define SHEET(paper, pu, ground, gu, places, ...)                                                                    \
  sheets.push_back({PageScale{paper, static_cast<Unit>(pu), ground, static_cast<Unit>(gu), {}, {}, 0.0}, places,     \
                    __VA_ARGS__, {}, 0, 0, 0, 0, Unit::Foot});
#define SPOT(x, y) sheets.back().spots.emplace_back((x) / 16.0f, (y) / 16.0f);
#define CHECKED(want, u, states, is, off) \
  sheets.back().stated = want, sheets.back().unit = static_cast<Unit>(u), sheets.back().says = states, sheets.back().reads = is, sheets.back().percent = off;
#define SAYS(what, u, is) said.push_back({what, static_cast<Unit>(u), is});
#include "HandMathPdf.inc"
#undef SHEET
#undef SPOT
#undef CHECKED
#undef SAYS
}

}  // namespace

TEST_CASE("PDF dimensions, calibration and checks read what hand math gives", "[handmath][pdf][issue1908]") {
  std::vector<Sheet> sheets;
  std::vector<Says> said;
  Load(sheets, said);
  Tally texts("printed dimensions"), checks("scale checks"), read("lengths as a drawing writes them");
  int sheet = 0;
  for (const Sheet& s : sheets) {
    const std::string where = "sheet " + std::to_string(sheet++);
    const std::string u = UnitLabel(s.scale.realUnit);
    const auto says = [&](Annot::Kind kind, size_t spots, const PageScale& scale, const std::string& want) {
      Annot a;
      a.kind = kind;
      a.pts.assign(s.spots.begin(), s.spots.begin() + static_cast<long>(spots));
      a.decimals = s.decimals;
      const std::string got = DimensionLabel(a, scale);
      texts.Near(got == want ? 0.0 : 1.0, 0.0, 0.5, where + " says " + got + ", by hand " + want);
    };
    // The scale as it is typed, and as another program reads it back from the file.
    PageScale back;
    std::string why;
    REQUIRE(ParseViewport(BuildViewport(s.scale, 0, 0, 2592, 1728), back, why));
    checks.Near(back.RealPerPoint() / s.scale.RealPerPoint(), 1.0, 1e-9, where + ", scale read back");
    says(Annot::Kind::Length, 2, s.scale, s.length + " " + u);
    says(Annot::Kind::PolyLength, s.spots.size(), s.scale, s.path + " " + u);
    says(Annot::Kind::Area, s.spots.size(), s.scale, "A = " + s.area + " sq " + u + "\nP = " + s.around + " " + u);
    says(Annot::Kind::Angle, 3, s.scale, s.angle + "\xC2\xB0");

    const PageScale set = ScaleFromCalibration(PathLengthPt({s.spots[0], s.spots[1]}, false), s.stated, s.scale.realUnit);
    ScaleCheck c;
    c.x0 = s.spots[1].first, c.y0 = s.spots[1].second, c.x1 = s.spots[2].first, c.y1 = s.spots[2].second;
    c.stated = s.says;
    c.unit = s.unit;
    const CheckResult r = EvaluateCheck(c, set, CheckLimits{});
    checks.Near(r.measured, s.reads, 1e-12 * s.reads, where + ", second line reads");
    checks.Near(r.pct, s.percent, 1e-9, where + ", percent off");
    const CheckResult fixed = EvaluateCheck(c, ApplyFactor(set, FactorMatching(c, set)), CheckLimits{});
    checks.Near(fixed.measured, s.says, 1e-12 * s.says, where + ", corrected to the second line");
  }
  for (const Says& s : said) {
    ParsedLength got;
    std::string why;
    REQUIRE(ParseLength(s.text, got, why));
    CHECK(got.unit == s.unit);
    read.Near(got.value, s.value, 1e-13 * s.value, s.text);
  }
  texts.Finish(1120);
  checks.Finish(1120);
  read.Finish(360);
}
