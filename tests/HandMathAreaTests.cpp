// Issue #1908: areas, perimeters, DIVIDE, MEASURE and every polyline edit must give the hand-math answer, arcs
// included. The answers come from HandMathAreas.py (60-digit decimals); HandMathAreas.ps1 confirms them another way.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "CadField.hpp"
#include "HandMath.hpp"
#include "PaperSpace.hpp"
#include <GoSurvey/Geometry/geom2d.hpp>

namespace {

struct Spot {
  double x, y;
};
struct Corner {
  double x, y, bulge;
};
struct Shape {
  bool closed;
  std::string area, around;
  std::vector<Corner> corners;
  std::vector<Spot> middles, divided, measured;
  int parts = 0;
  long long step = 0;
  [[nodiscard]] double Area() const { return std::strtod(area.c_str(), nullptr); }
  [[nodiscard]] double Around() const { return std::strtod(around.c_str(), nullptr); }
};

std::vector<Shape> Shapes() {
  std::vector<Shape> all;
#define NUM(x) std::strtod(#x, nullptr)
#define SHAPE(closed, area, around) all.push_back({closed, #area, #around, {}, {}, {}, {}});
#define CORNER(e, n, b) all.back().corners.push_back({e / 1000.0, n / 1000.0, b / 1000000.0});
#define MIDDLE(x, y) all.back().middles.push_back({NUM(x), NUM(y)});
#define DIVIDED(n, x, y) all.back().parts = n, all.back().divided.push_back({NUM(x), NUM(y)});
#define MEASURED(s, x, y) all.back().step = s, all.back().measured.push_back({NUM(x), NUM(y)});
#include "HandMathAreas.inc"
#undef SHAPE
#undef CORNER
#undef MIDDLE
#undef DIVIDED
#undef MEASURED
  return all;
}

struct Tally {
  std::string name;
  int checked = 0, wrong = 0;
  double worst = 0.0;
  std::string first;
  explicit Tally(std::string n) : name(std::move(n)) {}
  void Near(double got, double want, double tolerance, const std::string& what) {
    ++checked;
    const double off = std::fabs(got - want);
    worst = std::max(worst, std::isnan(off) ? HUGE_VAL : off);
    if (off <= tolerance) return;
    char buf[160];
    std::snprintf(buf, sizeof(buf), ": got %.10f, by hand %.10f", got, want);
    if (wrong++ < 3) first += "\n  " + what + buf;
  }
  void At(double x, double y, const Spot& want, double tolerance, const std::string& what) {
    Near(std::hypot(x - want.x, y - want.y), 0.0, tolerance, what + " (distance from the right spot)");
  }
  void Text(const std::string& got, const std::string& want, const std::string& what) {
    ++checked;
    if (got != want && wrong++ < 3) first += "\n  " + what + ": shown " + got + ", by hand " + want;
  }
  void Finish(int atLeast) const {
    INFO(name << ": " << wrong << " of " << checked << " wrong, worst " << worst << first);
    CHECK(wrong == 0);
    CHECK(checked >= atLeast);
  }
};

/// Model or paper space holding polylines, driven only by typed commands and clicks.
struct Run {
  AppCommandState st;
  std::vector<std::string> log;
  bool paper;

  explicit Run(bool onPaper = false) : paper(onPaper) {
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    st.displayLinearPrecision = 8;
    if (!paper) return;
    st.drawing.paperLayouts.resize(1);
    st.activeSpaceIndex = 0;
  }
  PaperLayout& Sheet() { return st.drawing.paperLayouts[0]; }
  std::vector<double>& Verts() { return paper ? Sheet().paperPolyVerts : st.drawing.userPolylineVerts; }
  std::vector<double>& Bulge() { return paper ? Sheet().paperPolyVertsBulge : st.drawing.userPolylineVertsBulge; }
  std::vector<int>& Offsets() { return paper ? Sheet().paperPolyOffsets : st.drawing.userPolylineOffsets; }
  std::vector<uint8_t>& Closed() { return paper ? Sheet().paperPolyClosed : st.drawing.userPolylineClosed; }
  std::vector<EntityAttributes>& Attrs() { return paper ? Sheet().paperPolyAttrs : st.drawing.userPolylineAttrs; }

  void Add(const std::vector<Corner>& corners, bool closed) {
    if (Offsets().empty()) Offsets().push_back(0);
    for (const Corner& c : corners) {
      Verts().insert(Verts().end(), {c.x, c.y, 0.0});
      Bulge().push_back(c.bulge);
      if (!paper) st.drawing.userPolylineVertsNormal.insert(st.drawing.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
    }
    Offsets().push_back(static_cast<int>(Verts().size() / 3));
    Closed().push_back(closed ? 1 : 0);
    EntityAttributes attrs;
    attrs.id = 100 + Attrs().size();
    Attrs().push_back(attrs);
  }
  /// Every segment of polyline \p i as start corner, end corner and bulge.
  struct Leg {
    Corner a, b;
  };
  std::vector<Leg> Legs(size_t i) {
    std::vector<Leg> legs;
    const size_t v0 = static_cast<size_t>(Offsets()[i]), v1 = static_cast<size_t>(Offsets()[i + 1]);
    const auto at = [&](size_t v) { return Corner{Verts()[v * 3], Verts()[v * 3 + 1], v < Bulge().size() ? Bulge()[v] : 0.0}; };
    for (size_t v = v0; v + 1 < v1; ++v) legs.push_back({at(v), at(v + 1)});
    if (Closed()[i]) legs.push_back({at(v1 - 1), at(v0)});
    return legs;
  }
  double Length(size_t i) {
    double total = 0.0;
    for (const Leg& leg : Legs(i)) total += BulgeSegmentLength(leg.a.x, leg.a.y, leg.b.x, leg.b.y, leg.a.bulge);
    return total;
  }
  /// How far \p p is from polyline \p i.
  double Away(size_t i, const Spot& p) {
    double best = HUGE_VAL;
    for (const Leg& leg : Legs(i)) {
      const BulgePoint q = ClosestPointOnBulgeSegment(leg.a.x, leg.a.y, leg.b.x, leg.b.y, leg.a.bulge, p.x, p.y);
      best = std::min(best, std::hypot(q.x - p.x, q.y - p.y));
    }
    return best;
  }
  size_t Count() { return Offsets().empty() ? 0 : Offsets().size() - 1; }

  void Cmd(const std::string& text) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", text.c_str());
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
  }
  void Pick(const Spot& p) { SubmitViewportPick(st, p.x, p.y, log); }
  std::vector<Spot> Points() {
    std::vector<Spot> out;
    for (const CadPoint& p : paper ? Sheet().paperPoints : st.drawing.cadPoints) out.push_back({p.x, p.y});
    return out;
  }
  [[nodiscard]] std::string LastWith(const std::string& needle) const {
    for (size_t i = log.size(); i-- > 0;)
      if (log[i].find(needle) != std::string::npos) return log[i];
    return "(no line has " + needle + "; last: " + (log.empty() ? std::string() : log.back()) + ")";
  }
};

double After(const std::string& line, const std::string& word) {
  const size_t at = line.find(word);
  return at == std::string::npos ? NAN : std::strtod(line.c_str() + at + word.size(), nullptr);
}

/// Coordinates are doubles, so a spot 13 million feet out is only known to about 2e-9; everything below allows for that.
constexpr double kSpot = 1e-8;
double AreaTolerance(const Shape& s) { return s.Around() * 4e-9 + s.Area() * 1e-15; }
std::string Name(size_t i) { return "shape " + std::to_string(i); }

/// A second polyline with arcs, drawn after the one being edited. No edit may touch it.
const std::vector<Corner> kNeighbour = {{-5000.0, -5000.0, 0.5}, {-4900.0, -5000.0, -0.25}, {-4900.0, -4900.0, 0.0}, {-5000.0, -4900.0, 0.125}};

void NeighbourUntouched(Run& r, size_t at, Tally* tally, const std::string& what) {
  const std::vector<Run::Leg> legs = at < r.Count() ? r.Legs(at) : std::vector<Run::Leg>();
  tally->Near(static_cast<double>(legs.size()), 4.0, 0.0, what + ": neighbour's segments");
  for (size_t i = 0; i < legs.size() && i < 4; ++i) {
    tally->Near(legs[i].a.x, kNeighbour[i].x, 0.0, what + ": neighbour's corner");
    tally->Near(legs[i].a.bulge, kNeighbour[i].bulge, 0.0, what + ": neighbour's arc");
  }
}

/// Polyline \p i still runs through the middle of every one of the shape's segments and is just as long.
void SamePath(Run& r, size_t i, const Shape& s, Tally* tally, const std::string& what) {
  tally->Near(r.Length(i), s.Around(), s.Around() * 1e-12 + kSpot, what + ": length");
  for (const Spot& m : s.middles) tally->Near(r.Away(i, m), 0.0, 1e-7, what + ": middle of a segment");
}

}  // namespace

TEST_CASE("AREA and area fields match hand math on shapes with arcs", "[handmath][areas][issue1908]") {
  const std::vector<Shape> shapes = Shapes();
  for (const bool paper : {false, true}) {
    Tally area("AREA"), around("AREA perimeter"), shown("AREA text"), field("Area field"), lengthField("Length field"), total("AREA total");
    for (size_t i = 0; i < shapes.size(); ++i) {
      const Shape& s = shapes[i];
      if (!s.closed) continue;
      Run r(paper);
      r.Add(s.corners, true);
      r.Cmd("AREA");
      r.Cmd("O");
      r.Pick(s.middles[0]);
      area.Near(After(r.LastWith("AREA"), "area "), s.Area(), AreaTolerance(s), Name(i));
      around.Near(After(r.LastWith("AREA"), "perimeter "), s.Around(), s.Around() * 1e-12 + kSpot, Name(i));
      for (const int places : {0, 1, 2, 3}) {
        if (s.Area() * std::pow(10.0, places) > 1e13 || AreaTolerance(s) > std::pow(10.0, -places) / 1000) continue;
        r.st.displayLinearPrecision = places;
        r.Cmd("AREA");
        r.Cmd("O");
        r.Pick(s.middles[0]);
        shown.Text(r.LastWith("AREA"), "AREA \xE2\x80\x94 area " + handmath::Rounded(s.area, places) + "  perimeter " +
                                           handmath::Rounded(s.around, places), Name(i));
      }
      if (!paper) {
        const auto read = [&](const char* prop) {
          return std::strtod(CadFieldEvaluateWire(r.st, CadFieldMakeGoSurveyWire(100, prop, ".8f"), {}).c_str(), nullptr);
        };
        field.Near(read("Area"), s.Area(), AreaTolerance(s), Name(i));
        lengthField.Near(read("Length"), s.Around(), s.Around() * 1e-12 + kSpot, Name(i));
      }
      // The shape, plus a 100 x 100 square with a half circle on one side, less a 10 x 10 square.
      Run sum(paper);
      sum.Add(s.corners, true);
      sum.Add({{-900.0, -900.0, 1.0}, {-800.0, -900.0, 0.0}, {-800.0, -800.0, 0.0}, {-900.0, -800.0, 0.0}}, true);
      sum.Add({{-700.0, -700.0, 0.0}, {-690.0, -700.0, 0.0}, {-690.0, -690.0, 0.0}, {-700.0, -690.0, 0.0}}, true);
      sum.Cmd("AREA");
      sum.Cmd("A");
      sum.Cmd("O");
      sum.Pick(s.middles[0]);
      sum.Cmd("O");
      sum.Pick({-800.0, -850.0});
      sum.Cmd("S");
      sum.Cmd("O");
      sum.Pick({-690.0, -695.0});
      total.Near(After(sum.LastWith("AREA total"), "total "), s.Area() + 10000.0 + 3926.99081698724154808 - 100.0,
                 AreaTolerance(s) + 1e-7, Name(i));
    }
    for (const Tally* t : {&area, &around, &total}) t->Finish(122);
    shown.Finish(250);
    if (!paper) field.Finish(122), lengthField.Finish(122);
  }
}

TEST_CASE("DIVIDE and MEASURE place points where hand math puts them", "[handmath][areas][issue1908]") {
  const std::vector<Shape> shapes = Shapes();
  for (const bool paper : {false, true}) {
    Tally divide("DIVIDE"), measure("MEASURE");
    for (size_t i = 0; i < shapes.size(); ++i) {
      const Shape& s = shapes[i];
      const auto place = [&](const char* command, const std::string& value, const std::vector<Spot>& want, Tally* tally,
                             bool fromEnd = false) {
        Run r(paper);
        r.Add(s.corners, s.closed);
        r.Cmd(command);
        const Corner& near = fromEnd ? s.corners.back() : s.corners[0];
        r.Pick({near.x, near.y});  // an open path is measured from the end that is picked
        r.Cmd(value);
        const std::vector<Spot> got = r.Points();
        tally->Near(static_cast<double>(got.size()), static_cast<double>(want.size()), 0.0, Name(i) + ": number of points");
        for (size_t k = 0; k < std::min(got.size(), want.size()); ++k)
          tally->At(got[k].x, got[k].y, want[k], kSpot, Name(i) + " point " + std::to_string(k));
      };
      place("DIVIDE", std::to_string(s.parts), s.divided, &divide);
      place("MEASURE", handmath::Typed(s.step), s.measured, &measure);
      if (!s.closed) place("DIVIDE", std::to_string(s.parts), {s.divided.rbegin(), s.divided.rend()}, &divide, true);
    }
    divide.Finish(1000);
    measure.Finish(980);
  }
  // A whole circle, R 100: the quarter points, and one radian along its edge from the pick.
  for (const bool paper : {false, true}) {
    Run r(paper);
    if (paper) {
      r.Sheet().paperCircles = {500.0, 600.0, 100.0};
      r.Sheet().paperCircleAttrs.resize(1);
    } else {
      r.st.drawing.pushCircle({500.0, 600.0, 0.0, 100.0});
      r.st.drawing.userCircleAttrs.resize(1);
    }
    Tally circle("circle");
    r.Cmd("DIVIDE");
    r.Pick({600.0, 600.0});
    r.Cmd("4");
    r.Cmd("MEASURE");
    r.Pick({600.0, 600.0});
    r.Cmd("100");
    const std::vector<Spot> got = r.Points();
    REQUIRE(got.size() == 10);
    const Spot want[] = {{600, 600}, {500, 700}, {400, 600}, {500, 500}, {554.03023058681397, 684.14709848078965}};
    for (size_t k = 0; k < 5; ++k) circle.At(got[k].x, got[k].y, want[k], kSpot, "point " + std::to_string(k));
    circle.Finish(5);
  }
}

TEST_CASE("PEDIT keeps every arc where it was", "[handmath][areas][issue1908]") {
  const std::vector<Shape> shapes = Shapes();
  for (const bool paper : {false, true}) {
    Tally reverse("Reverse"), spline("Spline"), insert("Insert"), join("Join"), next("neighbour");
    for (size_t i = 0; i < shapes.size(); ++i) {
      const Shape& s = shapes[i];
      const auto edit = [&](std::initializer_list<const char*> lines) {
        Run r(paper);
        r.Add(s.corners, s.closed);
        r.Add(kNeighbour, true);
        r.Cmd("PEDIT");
        r.Pick(s.middles[0]);
        for (const char* line : lines) r.Cmd(line);
        return r;
      };
      Run back = edit({"R"});
      SamePath(back, 0, s, &reverse, Name(i));
      const size_t n = s.corners.size();
      reverse.At(back.Verts()[0], back.Verts()[1], {s.corners[n - 1].x, s.corners[n - 1].y}, 0.0, Name(i) + ": new first corner");
      NeighbourUntouched(back, 1, &next, Name(i) + " reversed");

      Run dense = edit({"S"});
      SamePath(dense, 0, s, &spline, Name(i));
      spline.Near(static_cast<double>(dense.Offsets()[1]), static_cast<double>(2 * n - 1), 0.0, Name(i) + ": corners");
      for (size_t k = 0; k + 1 < n && 2 * k + 1 < dense.Verts().size() / 3; ++k)
        spline.At(dense.Verts()[6 * k + 3], dense.Verts()[6 * k + 4], s.middles[k], 1e-7, Name(i) + ": new corner half way");
      NeighbourUntouched(dense, 1, &next, Name(i) + " densified");

      char at[80];  // typed exactly on the first segment
      std::snprintf(at, sizeof(at), "%.9f,%.9f", s.middles[0].x, s.middles[0].y);
      Run more = edit({"E", "I", at});
      SamePath(more, 0, s, &insert, Name(i));
      insert.Near(static_cast<double>(more.Offsets()[1]), static_cast<double>(n + 1), 0.0, Name(i) + ": corners");
      NeighbourUntouched(more, 1, &next, Name(i) + " with a corner more");

      if (s.closed || n < 4) continue;
      for (int turn = 0; turn < 4; ++turn) {  // the path in two pieces, each drawn either way round
        const auto way = [](std::vector<Corner> c, bool reversed) {
          if (!reversed) return c;
          std::vector<Corner> out(c.rbegin(), c.rend());
          for (size_t k = 0; k + 1 < c.size(); ++k) out[k].bulge = -c[c.size() - 2 - k].bulge;
          out.back().bulge = 0.0;
          return out;
        };
        const auto middle = s.corners.begin() + static_cast<std::ptrdiff_t>(n / 2);
        Run r(paper);
        r.Add(way({s.corners.begin(), middle + 1}, turn & 1), false);
        r.Add(way({middle, s.corners.end()}, turn & 2), false);
        r.Add(kNeighbour, true);
        r.Cmd("PEDIT");
        r.Pick(s.middles[0]);
        r.Cmd("J");
        r.Pick(s.middles.back());
        join.Near(static_cast<double>(r.Count()), 2.0, 0.0, Name(i) + ": polylines left");
        SamePath(r, 0, s, &join, Name(i) + " joined " + std::to_string(turn));
        NeighbourUntouched(r, 1, &next, Name(i) + " joined");
      }
    }
    for (const Tally* t : {&reverse, &spline, &insert, &join, &next}) t->Finish(300);
  }
}

TEST_CASE("BREAK cuts a curved polyline at the right spot", "[handmath][areas][issue1908]") {
  const std::vector<Shape> shapes = Shapes();
  for (const bool paper : {false, true}) {
    Tally cut("BREAK"), next("neighbour");
    for (size_t i = 0; i < shapes.size(); ++i) {
      const Shape& s = shapes[i];
      const size_t count = s.divided.size();
      if (count < 2) continue;
      // Between DIVIDE's first and last points: an open path loses the middle, a closed one what lies between them.
      const Spot from = s.divided[0], to = s.divided[count - 1];
      const double part = s.Around() / s.parts;
      Run r(paper);
      r.Add(s.corners, s.closed);
      r.Add(kNeighbour, true);
      r.Cmd("BREAK");
      r.Pick(from);
      r.Pick(to);
      const double slack = s.Around() * 1e-12 + 1e-7;
      const auto ends = [&](size_t piece, const Spot& a, const Spot& b) {
        const std::vector<Run::Leg> legs = r.Legs(piece);
        if (legs.empty()) return cut.Near(0.0, 1.0, 0.0, Name(i) + ": empty piece");
        cut.At(legs.front().a.x, legs.front().a.y, a, 1e-7, Name(i) + ": start of a piece");
        cut.At(legs.back().b.x, legs.back().b.y, b, 1e-7, Name(i) + ": end of a piece");
      };
      if (s.closed) {
        cut.Near(static_cast<double>(r.Count()), 2.0, 0.0, Name(i) + ": polylines");
        cut.Near(r.Length(0), part, slack, Name(i) + ": length left");
        ends(0, to, from);
        cut.Near(r.Closed()[0], 0.0, 0.0, Name(i) + ": open");
      } else {
        cut.Near(static_cast<double>(r.Count()), 3.0, 0.0, Name(i) + ": polylines");
        if (r.Count() != 3) continue;
        cut.Near(r.Length(0), part, slack, Name(i) + ": first piece");
        cut.Near(r.Length(2), part, slack, Name(i) + ": last piece");
        ends(0, {s.corners.front().x, s.corners.front().y}, from);
        ends(2, to, {s.corners.back().x, s.corners.back().y});
      }
      NeighbourUntouched(r, 1, &next, Name(i));
    }
    cut.Finish(400);
    next.Finish(400);
  }
}

TEST_CASE("LENGTHEN and EXTEND follow a polyline's arcs", "[handmath][areas][issue1908]") {
  for (const bool paper : {false, true}) {
    Tally t(paper ? "paper" : "model");
    // 100 ft of tangent, then a quarter circle of R 100. Its length is 100 + 50 pi.
    const double kPi = 3.14159265358979323846, quarter = std::tan(kPi / 8.0);
    const std::vector<Corner> bend = {{1000.0, 1000.0, 0.0}, {1100.0, 1000.0, quarter}, {1200.0, 1100.0, 0.0}};
    const auto lengthen = [&](const Spot& end, const char* total) {
      Run r;
      r.Cmd("LENGTHEN");
      r.Cmd("T");
      r.Cmd(total);
      if (paper) {
        const auto mode = r.st.lengthenMode;
        const double value = r.st.lengthenTotalValue;
        r = Run(true);
        r.st.lengthenMode = mode;
        r.st.lengthenTotalValue = value;
        r.st.lengthenModeValueSet = true;
      }
      r.Add(bend, false);
      r.Add(kNeighbour, true);
      if (paper) r.Cmd("LENGTHEN");
      r.Pick(end);
      return r;
    };
    Run half = lengthen({1200.0, 1099.0}, "414.15926535897932");  // on to a half circle, ending above the centre
    t.Near(half.Length(0), 100.0 + 100.0 * kPi, 1e-9, "half circle: length");
    t.At(half.Legs(0).back().b.x, half.Legs(0).back().b.y, {1100.0, 1200.0}, 1e-9, "half circle: end");
    t.Near(half.Legs(0).back().a.bulge, 1.0, 1e-12, "half circle: bulge");
    NeighbourUntouched(half, 1, &t, "half circle");
    Run eighth = lengthen({1200.0, 1099.0}, "178.53981633974483");  // back to an eighth: 45 degrees round
    t.At(eighth.Legs(0).back().b.x, eighth.Legs(0).back().b.y, {1170.71067811865476, 1029.28932188134524}, 1e-9, "eighth");
    Run lead = lengthen({1001.0, 1000.0}, "307.07963267948966");  // 50 ft more tangent at the other end
    t.At(lead.Legs(0)[0].a.x, lead.Legs(0)[0].a.y, {950.0, 1000.0}, 1e-9, "tangent end");

    // EXTEND: to the arc of a closed slot (not its chord), over a gap of 0.05, and an arc on round to a line.
    const std::vector<Corner> slot = {{0.0, 0.0, 0.0}, {300.0, 0.0, 1.0}, {300.0, 50.0, 0.0}, {0.0, 50.0, 1.0}};
    const auto extend = [&](const std::vector<Corner>& object, const std::vector<Corner>& edge, bool edgeClosed, const Spot& on,
                            const Spot& pick) {
      Run r(paper);
      r.Add(object, false);
      r.Add(edge, edgeClosed);
      r.Cmd("EXTEND");
      r.Pick(on);
      r.Cmd("");
      r.Pick(pick);
      return r;
    };
    const auto end = [&](Run r, const Spot& want, const std::string& what) {
      t.At(r.Legs(0).back().b.x, r.Legs(0).back().b.y, want, 1e-8, what);
    };
    end(extend({{100.0, 25.0, 0.0}, {200.0, 25.0, 0.0}}, slot, true, {150.0, 0.0}, {199.0, 25.0}), {325.0, 25.0}, "to an arc");
    end(extend({{100.0, 25.0, 0.0}, {324.95, 25.0, 0.0}}, slot, true, {150.0, 0.0}, {250.0, 25.0}), {325.0, 25.0}, "gap of 0.05");
    end(extend(bend, {{900.0, 1150.0, 0.0}, {1190.0, 1150.0, 0.0}}, false, {1000.0, 1150.0}, {1200.0, 1099.0}),
        {1186.60254037844386, 1150.0}, "arc on to a line");
    t.Finish(17);
  }
}

TEST_CASE("Rounding, chamfering and cleaning up leave other arcs alone", "[handmath][areas][issue1908]") {
  // A lot with one curved side; the corner at 0,0 is between straight sides.
  const std::vector<Corner> lot = {{0.0, 0.0, 0.0}, {100.0, 0.0, 0.25}, {100.0, 150.0, 0.0}, {0.0, 150.0, 0.0}};
  for (const bool paper : {false, true}) {
    Tally t(paper ? "paper" : "model");
    for (const bool chamfer : {false, true}) {
      Run r(paper);
      r.Add(lot, true);
      r.Add(kNeighbour, true);
      r.st.filletRadius = 10.0;
      r.st.chamferDist1 = r.st.chamferDist2 = 10.0;
      const std::string what = chamfer ? "CHAMFER" : "FILLET";
      r.Cmd(what);
      r.Pick({50.0, 0.0});
      r.Pick({0.0, 75.0});
      INFO(r.log.back());
      const std::vector<Run::Leg> legs = r.Legs(0);
      REQUIRE(legs.size() == 5);
      t.Near(r.Away(0, {10.0, 0.0}), 0.0, 1e-9, what + ": cut along the front");
      t.Near(r.Away(0, {0.0, 10.0}), 0.0, 1e-9, what + ": cut along the side");
      t.Near(r.Away(0, {118.75, 75.0}), 0.0, 1e-9, what + ": middle of the curved side");
      int arcs = 0;
      for (const Run::Leg& leg : legs) arcs += leg.a.bulge != 0.0;
      t.Near(arcs, chamfer ? 1.0 : 2.0, 0.0, what + ": arcs");
      if (!chamfer) t.Near(r.Away(0, {10.0 - std::sqrt(50.0), 10.0 - std::sqrt(50.0)}), 0.0, 1e-9, "FILLET: middle of the rounded corner");
      NeighbourUntouched(r, 1, &t, what);
      // The corner at the curved side is refused, not bent.
      Run no(paper);
      no.Add(lot, true);
      no.st.filletRadius = 10.0;
      no.Cmd(what);
      no.Pick({50.0, 0.0});
      no.Pick({118.75, 75.0});
      t.Near(no.Legs(0).size(), 4.0, 0.0, what + ": arc corner refused");
      t.Near(no.Legs(0)[1].a.bulge, 0.25, 0.0, what + ": arc corner unchanged");
    }
    // OVERKILL on a two-mile site: a doubled corner goes, a 0.4 ft jog and a slight bend stay.
    Run r(paper);
    r.Add({{0.0, 0.0, 0.0}, {100.0, 0.0, 0.0}, {100.0, 0.0, 0.25}, {100.0, 150.0, 0.0}, {100.4, 150.0, 0.0}, {0.0, 150.0, 0.0}}, true);
    r.Add(kNeighbour, true);
    const std::vector<double> lines = {0.0, 200.0, 0.0, 1000.0, 200.0, 0.0,   1000.0, 200.0, 0.0, 2000.0, 200.5, 0.0,
                                       0.0, 300.0, 0.0, 0.4, 300.0, 0.0,      0.0, 400.0, 0.0, 500.0, 400.0, 0.0,
                                       500.0, 400.0, 0.0, 10560.0, 400.0, 0.0};
    if (paper) {
      r.Sheet().paperLines = lines;
      r.Sheet().paperLineAttrs.resize(5);
    } else {
      r.st.drawing.userLinesFlat = lines;
      r.st.drawing.userLineAttrs.resize(5);
    }
    r.Cmd("OVERKILL");
    const std::vector<Run::Leg> legs = r.Legs(0);
    t.Near(legs.size(), 5.0, 0.0, "OVERKILL: corners");
    t.Near(r.Away(0, {118.75, 75.0}), 0.0, 1e-9, "OVERKILL: curved side");
    NeighbourUntouched(r, 1, &t, "OVERKILL");
    t.Near((paper ? r.Sheet().paperLines : r.st.drawing.userLinesFlat).size() / 6, 4.0, 0.0, "OVERKILL: lines (only the straight pair merges)");
    t.Finish(40);
  }
  // JOIN reaches a thousandth, not a share of the drawing: ends 0.4 ft apart are not one corner.
  Run r;
  r.st.drawing.userLinesFlat = {0.0, 0.0, 0.0, 5000.0, 0.0, 0.0, 5000.4, 0.0, 0.0, 5000.4, 5000.0, 0.0};
  r.st.drawing.userLineAttrs.resize(2);
  r.st.selection = {{SelectedEntity::Type::LineSeg, 0}, {SelectedEntity::Type::LineSeg, 1}};
  r.Cmd("JOIN");
  CHECK(r.st.drawing.lineCount() == 2);
  CHECK(r.Count() == 0);
}

TEST_CASE("An arc through three points is the same anywhere on the map", "[handmath][areas][issue1908]") {
  Tally t("bulge from three points"), closest("closest point");
  for (const Shape& s : Shapes()) {
    for (size_t i = 0; i < s.middles.size(); ++i) {
      const Corner &a = s.corners[i], &b = s.corners[(i + 1) % s.corners.size()];
      const Spot& m = s.middles[i];
      const double chord = std::hypot(b.x - a.x, b.y - a.y);
      // The middle's own rounding moves the arc by about that much of half its chord.
      t.Near(ArcBulgeThrough(a.x, a.y, m.x, m.y, b.x, b.y), a.bulge, 4e-8 / chord * (1.0 + a.bulge * a.bulge) + 1e-12, "bulge");
      const BulgePoint q = ClosestPointOnBulgeSegment(a.x, a.y, b.x, b.y, a.bulge, m.x, m.y);
      closest.At(q.x, q.y, m, kSpot, "closest");
      closest.Near(q.fraction, 0.5, 2e-8 / chord * (1.0 + a.bulge * a.bulge) + 1e-12, "fraction");
    }
  }
  t.Finish(1000);
  closest.Finish(2000);
}

TEST_CASE("Point fields read the point's real coordinates", "[handmath][areas][issue1908]") {
  Run r;
  r.st.drawing.worldDocumentOriginX = 2000000.0;
  r.st.drawing.worldDocumentOriginY = 700000.0;
  SurveyPoint p;
  p.id = 7;
  p.easting = 3403.776;
  p.northing = 1204.0625;
  p.elevation = 101.0625;
  r.st.drawing.surveyPoints.push_back(p);
  const auto read = [&](const char* prop, const char* format) {
    return CadFieldEvaluateWire(r.st, CadFieldMakeGoSurveyPointWire(7, prop, format), {});
  };
  CHECK(read("Easting", ".3f") == "2003403.776");
  CHECK(read("Northing", ".3f") == "701204.063");
  CHECK(read("Elevation", ".3f") == "101.063");
}
