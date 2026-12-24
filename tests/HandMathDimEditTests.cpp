// Issue #1908: a dimension must read what hand math gives after it is moved, turned, scaled, mirrored and stretched, and
// STRETCH must leave its line where AutoCAD 2025 does. The answers come from HandMathDimEdits.py (60-digit decimals),
// which holds them to AutoCAD's own (HandMathDimEditsAutoCAD.txt).
#include "HandMathJob.hpp"

#include <memory>

#include <GoSurvey/Document/CadDimGeom.hpp>

#include "paperspace/PaperEntityStore.hpp"

namespace {

using handmath::Tally;

std::string Typed(long long mils) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s%lld.%03lld", mils < 0 ? "-" : "", std::llabs(mils) / 1000, std::llabs(mils) % 1000);
  return buf;
}
std::string Typed(long long x, long long y) { return Typed(x) + "," + Typed(y); }

/// A drawing whose dimensions print four decimals, angles in decimal degrees.
struct Sheet {
  AppCommandState st;
  std::vector<std::string> log;
  Sheet() {
    st.drawing.activeDimensionStyle.unitPrecision = 4;
    st.drawing.dimensionStyles.assign(1, st.drawing.activeDimensionStyle);
    st.angleDisplayType = 0;
    st.angleDisplayPrecision = 4;
  }
  void Cmds(const std::vector<std::string>& lines, bool finish = true) {
    for (const std::string& line : lines) {
      char buf[128];
      std::snprintf(buf, sizeof(buf), "%s", line.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    }
    if (finish) CancelActiveCommand(st, log);
  }
  CadAnnotation& Dim() { return st.drawing.cadAnnotations.at(0); }
  void Pick() { st.selection = {{SelectedEntity::Type::Annotation, 0}}; }
  void Stretch(double x0, double x1, double y0, double y1, double dx, double dy) {
    const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
    Pick();
    ApplyStretchToSelection(st, dx, dy, 0.0, x0 - ox, x1 - ox, y0 - oy, y1 - oy, false, log);
  }
};

/// A right angle at the origin, its arc 30 out: between the arms, or the long way round.
Sheet RightAngle(bool outside) {
  Sheet s;
  s.Cmds({"DIMANGULAR", "0,0", "50,0", "0,50", outside ? "-20,-20" : "20,20"});
  return s;
}

struct Step {
  const char *command, *base, *last;  // no command: STRETCH, by the box and move
  long long box[6];
};
struct Case {
  char kind;  // Aligned, linear across (H) or Up, or angular (V)
  long long points[8];  // the two measured, the one the line goes through, and the vertex
  std::vector<Step> steps;
  const char* value;
  double want[6];
};
const std::vector<Case>& Cases() {
  static const std::vector<Case> all = [] {
    std::vector<Case> c;
    const auto dim = [&](char kind, long long ax, long long ay, long long bx, long long by, long long cx, long long cy,
                         long long vx, long long vy) { c.push_back({kind, {ax, ay, bx, by, cx, cy, vx, vy}, {}, nullptr, {}}); };
    const auto edit = [&](const char* command, const char* base, const char* last) {
      c.back().steps.push_back({command, base, last, {}});
    };
    const auto stretch = [&](long long x0, long long x1, long long y0, long long y1, long long dx, long long dy) {
      c.back().steps.push_back({nullptr, nullptr, nullptr, {x0, x1, y0, y1, dx, dy}});
    };
    const auto reads = [&](const char* value, double ax, double ay, double bx, double by, double x, double y) {
      c.back().value = value;
      const double want[] = {ax, ay, bx, by, x, y};
      std::copy(want, want + 6, c.back().want);
    };
#define DIM(...) dim(__VA_ARGS__);
#define EDIT(...) edit(__VA_ARGS__);
#define STRETCH(...) stretch(__VA_ARGS__);
#define READS(...) reads(__VA_ARGS__);
#include "HandMathDimEdits.inc"
#undef DIM
#undef EDIT
#undef STRETCH
#undef READS
    return c;
  }();
  return all;
}

}  // namespace

TEST_CASE("Dimensions read what hand math gives after every edit", "[handmath][dims][issue1908]") {
  Tally spots("measured points"), lines("dimension line"), texts("text");
  int number = 0, over180 = 0;
  const auto check = [&](Sheet& s, const char* value, const double (&want)[6]) {
    const std::string where = "dimension " + std::to_string(number++);
    const CadAnnotation& d = s.Dim();
    const double ox = s.st.drawing.worldDocumentOriginX, oy = s.st.drawing.worldDocumentOriginY;
    const double reach = 2e-8;  // three edits' worth of what a coordinate 13 million feet out is stored to
    spots.Near(d.dimExt1X + ox, want[0], reach, where + ", first point's easting");
    spots.Near(d.dimExt1Y + oy, want[1], reach, where + ", first point's northing");
    spots.Near(d.dimExt2X + ox, want[2], reach, where + ", second point's easting");
    spots.Near(d.dimExt2Y + oy, want[3], reach, where + ", second point's northing");
    if (d.kind == CadAnnotation::Kind::DimAngular) {
      lines.Near(d.dimSignedOffset, want[4], 2 * reach, where + ", arc radius");
    } else {
      double x1 = 0, y1 = 0, x2 = 0, y2 = 0, tx = 0, ty = 0, nx = 0, ny = 0, length = 0;
      REQUIRE(CadDimAnyGeometry(d, &x1, &y1, &x2, &y2, &tx, &ty, &nx, &ny, &length));
      lines.Near(x2 + ox, want[4], 5 * reach, where + ", line's end, easting");
      lines.Near(y2 + oy, want[5], 5 * reach, where + ", line's end, northing");
    }
    char text[48];
    std::snprintf(text, sizeof(text), "%.4f%s", std::strtod(value, nullptr), d.kind == CadAnnotation::Kind::DimAngular ? "\xC2\xB0" : "");
    over180 += d.dimAngReflex;
    texts.Near(d.text == text ? 0.0 : 1.0, 0.0, 0.5, where + " says " + d.text + ", by hand " + text);
  };
  for (const Case& c : Cases()) {
    const auto sheet = std::make_unique<Sheet>();
    Sheet& s = *sheet;
    const long long* p = c.points;
    if (c.kind == 'V') s.Cmds({"DIMANGULAR", Typed(p[6], p[7]), Typed(p[0], p[1]), Typed(p[2], p[3]), Typed(p[4], p[5])});
    else if (c.kind == 'A') s.Cmds({"DIMALIGNED", Typed(p[0], p[1]), Typed(p[2], p[3]), Typed(p[4], p[5])});
    else {
      s.Cmds({"DIMLINEAR", Typed(p[0], p[1]), Typed(p[2], p[3]), c.kind == 'U' ? "V" : "H", Typed(p[4], p[5])});
    }
    REQUIRE(s.st.drawing.cadAnnotations.size() == 1);
    // The command keeps an arc inside the arms; the key's goes through the spot picked.
    if (c.kind == 'V') s.Dim().dimSignedOffset = std::hypot(static_cast<double>(p[4] - p[6]) / 1000.0, static_cast<double>(p[5] - p[7]) / 1000.0);
    for (const Step& t : c.steps) {
      if (t.command) {
        s.Pick();
        s.Cmds({t.command, t.base, t.last, "Y"});
        REQUIRE(s.st.drawing.cadAnnotations.size() == 1);
      } else {
        double ft[6];
        for (size_t i = 0; i < 6; ++i) ft[i] = static_cast<double>(t.box[i]) / 1000.0;
        s.Stretch(ft[0], ft[1], ft[2], ft[3], ft[4], ft[5]);
      }
    }
    check(s, c.value, c.want);
  }
  spots.Finish(960);
  lines.Finish(400);
  texts.Finish(240);
  CHECK(over180 >= 40);
}

TEST_CASE("DIMLINEAR's H and V hold wherever the crosshair goes", "[handmath][dims][issue1908]") {
  // 300 across and 40 up. Off to the side the crosshair alone picks vertical, above it picks horizontal.
  const auto text = [](std::vector<std::string> options, const char* spot, bool crosshairMoves) {
    Sheet s;
    s.Cmds({"DIMLINEAR", "0,0", "300,40"}, false);
    for (const std::string& option : options) {
      s.Cmds({option}, false);
      for (double at : {-900.0, 900.0}) {  // the preview is what watches the crosshair
        CadAnnotation draft;
        if (crosshairMoves) CadDimLinearBuildDraft(s.st, at, 21.0, &draft);
        if (crosshairMoves) CadDimLinearBuildDraft(s.st, 151.0, at, &draft);
      }
    }
    s.Cmds({spot});
    return s.Dim().text;
  };
  for (const bool moves : {false, true}) {
    CHECK(text({}, "900,20", moves) == "40.0000");
    CHECK(text({}, "150,900", moves) == "300.0000");
    CHECK(text({"H"}, "900,20", moves) == "300.0000");
    CHECK(text({"V"}, "150,900", moves) == "40.0000");
    CHECK(text({"H", "V"}, "150,900", moves) == "40.0000");
    CHECK(text({"V", "H"}, "900,20", moves) == "300.0000");
    CHECK(text({"R", "90", "H"}, "900,20", moves) == "300.0000");
    CHECK(text({"H", "R", "90"}, "150,900", moves) == "40.0000");
  }
  // The keyboard shortcut in the drawing window calls this directly; it must drop a rotated angle too.
  Sheet s;
  s.Cmds({"DIMLINEAR", "0,0", "300,40", "R", "90"}, false);
  CadDimLinearApplyHVHotkey(s.st, false, s.log);
  s.Cmds({"900,20"});
  CHECK(s.Dim().text == "300.0000");
  // Points straight above each other have only a vertical distance, and the next dimension starts unlocked.
  Sheet up;
  up.Cmds({"DIMLINEAR", "10,0", "10,40", "H", "50,20"});
  CHECK(up.Dim().text == "40.0000");
  Sheet twice;
  twice.Cmds({"DIMLINEAR", "0,0", "300,40", "H", "900,20", "0,0", "300,40", "900,20"});
  REQUIRE(twice.st.drawing.cadAnnotations.size() == 2);
  CHECK(twice.st.drawing.cadAnnotations[0].text == "300.0000");
  CHECK(twice.st.drawing.cadAnnotations[1].text == "40.0000");
}

TEST_CASE("DIMANGULAR refuses two arms in one direction", "[handmath][dims][issue1908]") {
  for (const char* second : {"50,20", "150,60"})
    for (const char* arc : {"25,10", "-25,-10"}) {
      Sheet s;
      s.Cmds({"DIMANGULAR", "0,0", "50,20", second, arc});
      CHECK(s.st.drawing.cadAnnotations.empty());
    }
}

TEST_CASE("DIMANGULAR measures the side of the arms the arc is put on", "[handmath][dims][issue1908]") {
  CHECK(RightAngle(false).Dim().text == "90.0000\xC2\xB0");
  CHECK(RightAngle(true).Dim().text == "270.0000\xC2\xB0");
  for (const char* outside : {"-20,20", "20,-20", "-1,30", "30,-1"}) {
    Sheet s;
    s.Cmds({"DIMANGULAR", "0,0", "50,0", "0,50", outside});
    CHECK(s.Dim().text == "270.0000\xC2\xB0");
  }
  for (const char* between : {"1,30", "30,1", "0,30", "30,0"}) {  // an arc put on an arm measures between them
    Sheet s;
    s.Cmds({"DIMANGULAR", "0,0", "50,0", "0,50", between});
    CHECK(s.Dim().text == "90.0000\xC2\xB0");
  }
  for (const char* side : {"0,20", "0,-20"}) {  // a straight angle's arc is on the side picked
    Sheet s;
    s.Cmds({"DIMANGULAR", "0,0", "50,0", "-50,0", side});
    CHECK(s.Dim().text == "180.0000\xC2\xB0");
    CHECK((s.Dim().insY > 0.0) == (side[2] != '-'));
  }
  // The arc is drawn round the outside, and the label sits on it.
  Sheet s = RightAngle(true);
  double a1 = 0, a2 = 0, sweep = 0, bx = 0, by = 0, theta = 0;
  REQUIRE(CadDimAngularComputeFrame(s.Dim(), &a1, &a2, &sweep, &bx, &by, &theta));
  CHECK(std::fabs(std::fabs(sweep) - 1.5 * 3.14159265358979323846) < 1e-12);
  CHECK(std::fabs(a1 + sweep / 2 + 0.75 * 3.14159265358979323846) < 1e-12);
  CHECK(s.Dim().insX < 0.0);
  CHECK(s.Dim().insY < 0.0);
}

TEST_CASE("STRETCH moves a dimension's text with its line, or by itself", "[handmath][dims][issue1908]") {
  Sheet s;
  s.Cmds({"DIMLINEAR", "0,0", "100,0", "50,30"});
  const double above = s.Dim().insY - 30.0;
  s.Stretch(99, 101, -1, 1, 20, 0);  // the second point alone
  CHECK(s.Dim().text == "120.0000");
  CHECK(std::fabs(s.Dim().insX - 60.0) < 1e-9);
  CHECK(std::fabs(s.Dim().insY - 30.0 - above) < 1e-9);
  s.Stretch(119, 121, 29, 31, 5, 10);  // the line's end alone: the line goes up, the length stays
  CHECK(s.Dim().text == "120.0000");
  CHECK(std::fabs(s.Dim().insY - 40.0 - above) < 1e-9);
  CHECK(!s.Dim().dimTextUserPlaced);
  s.Stretch(55, 65, 39.5 + above, 40.5 + above, 7, 3);  // the text alone
  CHECK(s.Dim().text == "120.0000");
  CHECK(std::fabs(s.Dim().insX - 67.0) < 1e-9);
  CHECK(s.Dim().dimTextUserPlaced);
  s.Stretch(500, 600, 500, 600, 7, 3);  // nothing in the box
  CHECK(std::fabs(s.Dim().insX - 67.0) < 1e-9);

  s.Dim().dimensionTextOverride = "PLAN";  // text typed over the measurement stays
  s.Dim().text = "PLAN";
  s.Stretch(119, 121, -1, 1, 20, 0);
  CHECK(s.Dim().text == "PLAN");
  CHECK(s.Dim().dimExt2X == 140.0);
}

TEST_CASE("Paper STRETCH re-measures a dimension", "[handmath][dims][paper][issue1908]") {
  Sheet s;
  s.Cmds({"DIMLINEAR", "0,0", "2,0", "1,1"});
  PaperLayout layout;
  layout.paperTexts = {s.Dim()};
  layout.paperTextAttrs.resize(1);
  s.st.drawing.paperLayouts = {layout};
  s.st.activeSpaceIndex = 0;
  s.st.selectedPaperEntities = {{PaperEntityRef::Type::Text, 0}};
  s.st.paperSelBoxLastValid = true;
  s.st.paperSelBoxLastMnXIn = 1.5f;
  s.st.paperSelBoxLastMxXIn = 2.5f;
  s.st.paperSelBoxLastMnYIn = -0.5f;
  s.st.paperSelBoxLastMxYIn = 0.5f;
  ApplyStretchToPaperSelection(s.st, 1.25, 0.0, s.log);
  const CadAnnotation& d = s.st.drawing.paperLayouts[0].paperTexts[0];
  CHECK(d.text == "3.2500");
  CHECK(d.dimExt1X == 0.0);
  CHECK(d.dimExt2X == 3.25);
}
