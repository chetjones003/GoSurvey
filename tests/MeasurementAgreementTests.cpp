// Every readout of a distance or direction gives the hand-calculated answer, so they all agree (issue #1906).
//
// tests/HandMathCourses.inc holds 512 courses typed to thousandths: every whole degree of the circle, all four axes,
// exact distances in every quadrant, courses a thousandth off an axis, 0.001 to 98,765 ft long, starting at
// local and at state-plane coordinates. Text is compared character for character.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "annotation/CadLineLabels.hpp"
#include "CadCommands.hpp"
#include "CadCoordinateFrame.hpp"
#include "CadDynInput.hpp"
#include "HandMath.hpp"

namespace {

using handmath::Course;
using handmath::Typed;

struct Run {
  AppCommandState st;
  std::vector<std::string> log;

  Run() {
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
  }
  void Cmd(const std::string& text) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", text.c_str());
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
  }
  void Cmds(std::initializer_list<std::string> lines) {
    for (const std::string& line : lines) Cmd(line);
  }
  [[nodiscard]] std::string LastWith(const std::string& needle) const {
    for (size_t i = log.size(); i-- > 0;)
      if (log[i].find(needle) != std::string::npos) return log[i];
    return "(no line has " + needle + "; last: " + (log.empty() ? std::string() : log.back()) + ")";
  }
};

std::string From(const Course& c) { return Typed(c.e) + "," + Typed(c.n); }
std::string To(const Course& c) { return Typed(c.e + c.dE) + "," + Typed(c.n + c.dN); }

/// Counts mismatches per readout and prints the first few, so one bad readout does not hide another.
struct Tally {
  std::string name;
  int checked = 0, wrong = 0;
  std::string first;

  explicit Tally(std::string n) : name(std::move(n)) {}
  void Has(const Course& c, const std::string& shown, const std::string& expected) {
    ++checked;
    if (shown.find(expected) != std::string::npos) return;
    if (++wrong <= 4) first += "\n  " + From(c) + " to " + To(c) + "\n    shown    " + shown + "\n    expected " + expected;
  }
  void Finish() const {
    INFO(name << ": " << wrong << " of " << checked << " wrong" << first);
    CHECK(checked > 0);
    CHECK(wrong == 0);
  }
};

const Course& Previous(size_t i) { return handmath::kCourses[i - 1]; }

}  // namespace

TEST_CASE("INVERSE and DIST match hand math", "[precision][handmath][issue1906]") {
  Tally inverse("INVERSE"), degrees("INVERSE decimal degrees"), dms("INVERSE deg-min-sec"), bearing("INVERSE bearing"),
      dist("DIST"), grade("DIST horizontal");
  for (const Course& c : handmath::kCourses) {
    for (int places = 0; places <= 5; ++places) {
      const auto run = [&](const char* command, int angleType, int anglePlaces) {
        Run r;
        r.st.displayLinearPrecision = places;
        r.st.angleDisplayType = angleType;
        r.st.angleDisplayPrecision = anglePlaces;
        r.Cmds({command, From(c), To(c)});
        return r;
      };
      const std::string dE = handmath::RoundedMils(c.dE, places), dN = handmath::RoundedMils(c.dN, places);
      const std::string length = handmath::Rounded(c.distance, places);
      const std::string dd = run("INVERSE", 0, std::min(places, 4)).log.back();
      inverse.Has(c, dd, "\xCE\x94" "E = " + dE + "  \xCE\x94" "N = " + dN + "  horiz dist = " + length + "  bearing");
      degrees.Has(c, dd, "bearing = " + handmath::Degrees(c, std::min(places, 4)));
      if (places <= 1) {
        dms.Has(c, run("INVERSE", 1, places).log.back(), "bearing = " + handmath::DegMinSec(c, places));
        bearing.Has(c, run("INVERSE", 2, places).log.back(), "bearing = " + handmath::Bearing(c, places));
      }
      const Run d = run("DIST", 0, 4);
      dist.Has(c, d.LastWith("dX"), "dX = " + dE + "  dY = " + dN + "  dZ = " + handmath::RoundedMils(0, places) +
                                        "  slope dist = " + length);
      grade.Has(c, d.log.back() + " ", "horiz " + length + " ");
    }
  }
  for (const Tally* t : {&inverse, &degrees, &dms, &bearing, &dist, &grade}) t->Finish();
}

TEST_CASE("A drawn line reads its hand-math answer everywhere", "[precision][handmath][issue1906]") {
  Tally box("LINE length box"), boxAngle("LINE angle box"), length("Line label distance"), bearing("Line label bearing"),
      azimuth("Line label azimuth"), list("LIST line"), id("ID"), poly("LIST polyline"), align("Alignment length"),
      alignAz("Alignment azimuth"), moved("Line label after MOVE"), circle("LIST circle radius");
  for (const Course& c : handmath::kCourses) {
    for (int places : {1, 2, 3, 4}) {
      Run r;
      r.st.displayLinearPrecision = places;
      r.st.angleDisplayPrecision = std::min(places, 1);
      r.st.angleDisplayType = 1;
      const std::string shownLength = handmath::Rounded(c.distance, places);
      r.Cmds({"LINE", From(c)});
      const CadDynInputPrompt prompt = CadDynInputPromptFor(r.st);
      const auto live = CadDynInputLive(r.st, prompt, dyninput::Mode::RelativePolar, (c.e + c.dE) / 1000.0,
                                        (c.n + c.dN) / 1000.0, 0.0);
      dyninput::Group g;
      dyninput::Reset(g, dyninput::Mode::RelativePolar, false);
      box.Has(c, "[" + dyninput::ShownText(g, live, 0, places), "[" + shownLength);
      boxAngle.Has(c, "[" + dyninput::ShownText(g, live, 1, places) + "\xC2\xB0", "[" + handmath::Degrees(c, places));
      r.Cmd(To(c));
      CancelActiveCommand(r.st, r.log);
      REQUIRE(r.st.drawing.lineCount() == 1);
      const auto label = [&](LineLabelStyle style) {
        const CadLineRecord l = r.st.drawing.line(0);
        const double a[3] = {l.x0, l.y0, l.z0}, b[3] = {l.x1, l.y1, l.z1};
        return "[" + LineLabelText(r.st, static_cast<int>(style), a, b);
      };
      length.Has(c, label(LineLabelStyle::DistanceOnly), "[" + shownLength);
      bearing.Has(c, label(LineLabelStyle::BearingOnly), "[" + handmath::Bearing(c, std::min(places, 1)));
      azimuth.Has(c, label(LineLabelStyle::GridAzimuthOverDistance), "[" + handmath::DegMinSec(c, std::min(places, 1)));
      const std::string from = "(" + handmath::RoundedMils(c.e, places) + "," + handmath::RoundedMils(c.n, places) + ")";
      const std::string to =
          "(" + handmath::RoundedMils(c.e + c.dE, places) + "," + handmath::RoundedMils(c.n + c.dN, places) + ")";
      r.st.selection = {{SelectedEntity::Type::LineSeg, 0}};
      r.Cmd("LIST");
      list.Has(c, r.log.back(), from + " to " + to);
      r.Cmd("CREATEALIGNMENTFROMOBJECTS A");
      if (c.dE * c.dE + c.dN * c.dN >= 1000000) {  // an alignment needs a real length
        const std::string made = r.LastWith("created \"A\"");
        align.Has(c, made, "length " + shownLength);
        if (!r.st.drawing.alignments.empty()) {
          AngleDisplaySettings angle;
          angle.precision = std::min(places, 1);
          constexpr double kRadToDeg = 180.0 / 3.14159265358979323846;
          alignAz.Has(c, "[" + FormatBearing(r.st.drawing.alignments[0].StartAzimuth() * kRadToDeg, angle),
                      "[" + handmath::DegMinSec(c, std::min(places, 1)));
        }
      }
      r.st.selection = {{SelectedEntity::Type::LineSeg, 0}};
      r.Cmds({"MOVE", "0,0", "123.456,-789.012"});
      CancelActiveCommand(r.st, r.log);
      REQUIRE(std::fabs(CadCoord::WorldXFromLocal(r.st, r.st.drawing.line(0).x0) - (c.e + 123456) / 1000.0) < 1e-8);
      moved.Has(c, label(LineLabelStyle::BearingOverDistance), "[" + handmath::Bearing(c, std::min(places, 1)) + "\n" + shownLength);
      r.st.selection.clear();
      r.Cmds({"ID", To(c)});
      id.Has(c, r.LastWith("ID "), "X = " + handmath::RoundedMils(c.e + c.dE, places) + "  Y = " +
                                       handmath::RoundedMils(c.n + c.dN, places));

      Run p;
      p.st.displayLinearPrecision = places;
      p.Cmds({"POLYLINE", From(c), To(c), ""});
      CancelActiveCommand(p.st, p.log);
      p.st.selection = {{SelectedEntity::Type::Polyline, 0}};
      p.Cmd("LIST");
      poly.Has(c, p.LastWith("POLYLINE  "), from + " to " + to);

      Run o;
      o.st.displayLinearPrecision = places;
      o.Cmds({"CIRCLE", From(c), Typed(std::max(std::llabs(c.dE), std::llabs(c.dN)))});
      o.st.selection = {{SelectedEntity::Type::Circle, 0}};
      o.Cmd("LIST");
      circle.Has(c, o.LastWith("CIRCLE  layer") + " ",
                 from + "  radius " + handmath::RoundedMils(std::max(std::llabs(c.dE), std::llabs(c.dN)), places) + " ");
    }
  }
  for (const Tally* t : {&box, &boxAngle, &length, &bearing, &azimuth, &list, &id, &poly, &align, &alignAz, &moved, &circle})
    t->Finish();
}

TEST_CASE("Dimensions and AREA match hand math", "[precision][handmath][issue1906]") {
  Tally aligned("DIMALIGNED"), horizontal("DIMLINEAR horizontal"), vertical("DIMLINEAR vertical"), angular("DIMANGULAR"),
      feetInches("DIMALIGNED feet-inches"),
      architectural("DIMALIGNED architectural"), fractional("DIMALIGNED fractional"), area("AREA");
  for (size_t i = 1; i < std::size(handmath::kCourses); ++i) {
    const Course& c = handmath::kCourses[i];
    const auto point = [&](long long dE, long long dN) { return Typed(c.e + dE) + "," + Typed(c.n + dN); };
    const auto text = [](Run& r) {
      return r.st.drawing.cadAnnotations.empty() ? "(no dimension) " + r.log.back()
                                                 : "[" + r.st.drawing.cadAnnotations.back().text + "]";
    };
    for (int places : {0, 1, 2, 3, 4}) {
      const auto dim = [&](std::initializer_list<std::string> lines, DimUnitFormat format = DimUnitFormat::Decimal) {
        Run r;
        r.st.drawing.activeDimensionStyle.unitPrecision = places;
        r.st.drawing.activeDimensionStyle.unitFormat = format;
        if (format == DimUnitFormat::Architectural || format == DimUnitFormat::Engineering)
          r.st.drawing.activeDimensionStyle.unitScale = 12.0;  // the drawing is in feet, these formats take inches
        r.st.drawing.activeDimensionStyle.props["zeroInches"] = "0";  // the expected text spells them out
        r.st.drawing.dimensionStyles.assign(1, r.st.drawing.activeDimensionStyle);
        r.st.angleDisplayType = 0;
        r.st.angleDisplayPrecision = places;
        for (const std::string& line : lines) {
          if (&line == lines.end() - 1) {  // the number shown while the dimension is dragged into place
            double x = 0, y = 0;
            REQUIRE(std::sscanf(line.c_str(), "%lf,%lf", &x, &y) == 2);
            x -= r.st.drawing.worldDocumentOriginX, y -= r.st.drawing.worldDocumentOriginY;
            CadAnnotation shown;
            const std::string& command = *lines.begin();
            if (!(command == "DIMALIGNED"  ? CadDimAlignedBuildDraft(r.st, x, y, &shown)
                  : command == "DIMLINEAR" ? CadDimLinearBuildDraft(r.st, x, y, &shown)
                                           : CadDimAngularBuildDraft(r.st, x, y, &shown)))
              return "(nothing shown while dragging) " + r.log.back();
            r.Cmd(line);
            if ("[" + shown.text + "]" != text(r)) return "(while dragging) " + shown.text;  // no brackets, so it never matches
          } else {
            r.Cmd(line);
          }
        }
        return text(r);
      };
      aligned.Has(c, dim({"DIMALIGNED", From(c), To(c), point(c.dE / 2 - c.dN, c.dN / 2 + c.dE)}),
                  "[" + handmath::Rounded(c.distance, places) + "]");
      const long long away = 3 * (std::llabs(c.dE) + std::llabs(c.dN)) + 1000;
      if (c.dE) horizontal.Has(c, dim({"DIMLINEAR", From(c), To(c), point(c.dE / 2, away)}),
                               "[" + handmath::RoundedMils(std::llabs(c.dE), places) + "]");
      if (c.dN) vertical.Has(c, dim({"DIMLINEAR", From(c), To(c), point(away, c.dN / 2)}),
                             "[" + handmath::RoundedMils(std::llabs(c.dN), places) + "]");
      // The arc goes between the legs. Opposite legs have no between, and measure 180 on either side.
      const long long midE = c.dE + Previous(i).dE, midN = c.dN + Previous(i).dN;
      const std::string between = midE || midN ? point(midE, midN) : point(-c.dN, c.dE);
      if (c.angleSure & (1 << places))
        angular.Has(c, dim({"DIMANGULAR", From(c), To(c), point(Previous(i).dE, Previous(i).dN),
                           between}),
                    "[" + handmath::Rounded(c.angleToPrevious, places) + "\xC2\xB0]");
      if (c.dE == 0 || c.dN == 0) {  // exact in inches: a thousandth of a foot is 12 thousandths of an inch
        const long long mils = 12 * (std::llabs(c.dE) + std::llabs(c.dN));
        std::string total = handmath::RoundedMils(mils, places);
        if (const size_t dot = total.find('.'); dot != std::string::npos) total.erase(dot, 1);
        long long unit = 1;
        for (int p = 0; p < places; ++p) unit *= 10;
        const long long units = std::strtoll(total.c_str(), nullptr, 10);
        char inches[64];
        std::snprintf(inches, sizeof(inches), "%.*f\"]", places, static_cast<double>(units % (12 * unit)) / static_cast<double>(unit));
        const long long feet = units / (12 * unit);
        feetInches.Has(c, dim({"DIMALIGNED", From(c), To(c), point(c.dE / 2 - c.dN, c.dN / 2 + c.dE)}, DimUnitFormat::Engineering),
                       feet ? "[" + std::to_string(feet) + "'-" + inches : "[" + std::string(inches));
        // Halves, quarters, ... to 1/2^places, rounded half up in whole thousandths and reduced.
        const long long den = 1LL << places;
        const auto parts = [&](long long thousandths) { return (2 * thousandths * den + 1000) / 2000; };
        const auto fraction = [&](long long n) {
          long long top = n % den, bottom = den;
          while (top && top % 2 == 0) top /= 2, bottom /= 2;
          const std::string part = top ? std::to_string(top) + "/" + std::to_string(bottom) : std::string();
          if (!top) return std::to_string(n / den);
          return n / den ? std::to_string(n / den) + " " + part : part;
        };
        const auto labelled = [&](DimUnitFormat format) {
          return dim({"DIMALIGNED", From(c), To(c), point(c.dE / 2 - c.dN, c.dN / 2 + c.dE)}, format);
        };
        const long long inchParts = parts(mils), foot = 12 * den;
        architectural.Has(c, labelled(DimUnitFormat::Architectural),
                          "[" + (inchParts >= foot ? std::to_string(inchParts / foot) + "'-" : std::string()) +
                              fraction(inchParts % foot) + "\"]");
        fractional.Has(c, labelled(DimUnitFormat::Fractional), "[" + fraction(parts(mils / 12)) + "]");
      }
    }
    Run r;
    r.st.displayLinearPrecision = 3;
    r.Cmds({"AREA", From(c), To(c), point(Previous(i).dE, Previous(i).dN), ""});
    // Compared as numbers: at state-plane size a coordinate itself is only held to about 0.000000001 ft,
    // and a long triangle multiplies that.
    const std::string line = r.LastWith("AREA ");
    const size_t at = line.find("area ");
    const double shown = at == std::string::npos ? -1.0 : std::strtod(line.c_str() + at + 5, nullptr);
    const double exact = std::strtod(c.areaWithPrevious, nullptr);
    const double feet = std::strtod(c.distance, nullptr) + std::strtod(Previous(i).distance, nullptr);
    area.Has(c, std::fabs(shown - exact) <= 0.00051 + 4e-9 * feet ? "ok" : line, "ok");
  }
  for (const Tally* t : {&aligned, &horizontal, &vertical, &angular, &feetInches, &architectural, &fractional, &area}) t->Finish();
}

TEST_CASE("DIMANGULAR reads corners of every width, inside and outside", "[precision][handmath][issue1908]") {
  int checked = 0, wrong = 0;
  std::string first;
  const auto corner = [&](long long e, long long n, long long de1, long long dn1, long long de2, long long dn2, const std::string& inside,
                          const std::string& outside) {
    // A point between the legs: each leg brought to about the same length. The other side is straight across.
    const double l1 = std::hypot(static_cast<double>(de1), static_cast<double>(dn1)), l2 = std::hypot(static_cast<double>(de2), static_cast<double>(dn2));
    const long long midE = std::llround(1e6 * (static_cast<double>(de1) / l1 + static_cast<double>(de2) / l2));
    const long long midN = std::llround(1e6 * (static_cast<double>(dn1) / l1 + static_cast<double>(dn2) / l2));
    for (int places = 0; places <= 4; ++places) {
      for (const bool out : {false, true}) {
        Run r;
        r.st.angleDisplayType = 0;
        r.st.angleDisplayPrecision = places;
        const auto point = [&](long long dE, long long dN) { return Typed(e + dE) + "," + Typed(n + dN); };
        r.Cmds({"DIMANGULAR", point(0, 0), point(de1, dn1), point(de2, dn2)});
        const long long x = out ? -midE : midE, y = out ? -midN : midN;
        CadAnnotation shown;
        const bool drawn = CadDimAngularBuildDraft(r.st, static_cast<double>(e + x) / 1000.0 - r.st.drawing.worldDocumentOriginX,
                                                   static_cast<double>(n + y) / 1000.0 - r.st.drawing.worldDocumentOriginY, &shown);
        r.Cmd(point(x, y));
        const std::string want = handmath::Rounded(out ? outside : inside, places) + "\xC2\xB0";
        const std::string placed = r.st.drawing.cadAnnotations.empty() ? "nothing" : r.st.drawing.cadAnnotations.back().text;
        std::string edited = "nothing";  // what an edit writes in its place
        if (!r.st.drawing.cadAnnotations.empty()) {
          CadAnnotation again = r.st.drawing.cadAnnotations.back();
          again.text.clear();
          CadDimRefreshMeasurementText(&again, r.st.drawing.activeDimensionStyle, CadAngleDisplaySettings(r.st));
          edited = again.text;
        }
        ++checked;
        if ((!drawn || shown.text != want || placed != want || edited != want) && ++wrong <= 4)
          first += "\n  by hand " + want + ", while dragging " + shown.text + ", placed " + placed + ", after an edit " + edited;
      }
    }
  };
#define ANGLE(...) corner(__VA_ARGS__);
#include "HandMathAngles.inc"
#undef ANGLE
  INFO(wrong << " of " << checked << " wrong" << first);
  CHECK(wrong == 0);
  CHECK(checked == 4000);
}
