// Issue #1908: FILLET and CHAMFER must cut every corner where hand math does, and LENGTHEN and EXTEND must stay on grade.
// The answers come from HandMathCorners.py (60-digit decimals), which also compares them with what AutoCAD 2025 drew.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "PaperSpace.hpp"
#include <GoSurvey/Geometry/geom2d.hpp>

namespace {

/// A line's ends, or an arc's centre, radius, ends and sweep (negative: clockwise).
struct Part {
  bool line = true;
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0, cx = 0, cy = 0, r = 0, start = 0, sweep = 0;
};
struct Corner {
  double x, y, size;
};
struct Case {
  std::string op;
  double r, s, pick[4];
  std::vector<Part> given, wanted;
  bool closed = false;
  int seg[2] = {-1, -1};
  std::vector<Corner> path, cut;
};

struct Key {
  std::vector<Case> cases;
  Key() {
#define CASE(op, r, s, x1, y1, x2, y2) cases.push_back({op, r, s, {x1, y1, x2, y2}, {}, {}});
#define LINE(a, b, c, d) cases.back().given.push_back({true, a, b, c, d});
#define CURVE(cx, cy, r, start, sweep) \
  cases.back().given.push_back({false, cx + r * std::cos(start), cy + r * std::sin(start), cx + r * std::cos(start + sweep), \
                                cy + r * std::sin(start + sweep), cx, cy, r, start, sweep});
#define KEPT(a, b, c, d) cases.back().wanted.push_back({true, a, b, c, d});
#define ARC(cx, cy, r, a, b, c, d, sweep) cases.back().wanted.push_back({false, a, b, c, d, cx, cy, r, 0, sweep});
#define PATH(op, r, s, closed, e1, e2) cases.push_back({op, r, s, {}, {}, {}, closed != 0, {e1, e2}});
#define AT(x, y) cases.back().path.push_back({x, y, 0.0});
#define PICKS(a, b, c, d) std::copy_n(std::initializer_list<double>{a, b, c, d}.begin(), 4, cases.back().pick);
#define CORNER(x, y, size) cases.back().cut.push_back({x, y, size});
#include "HandMathCorners.inc"
  }
};
const Key& TheKey() {
  static const Key key;
  return key;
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
    if (wrong++ < 4) first += "\n  " + what + buf;
  }
  void Finish(int atLeast) const {
    INFO(name << ": wrong " << wrong << " of " << checked << ", worst " << worst << first);
    CHECK(wrong == 0);
    CHECK(checked >= atLeast);
  }
};

void Cmd(AppCommandState& st, std::vector<std::string>& log, const std::string& text) {
  char buf[256];
  std::snprintf(buf, sizeof(buf), "%s", text.c_str());
  ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
}

std::string Num(double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.6f", v);
  return buf;
}

/// A drawing or a sheet to cut corners on, read back as parts and corners.
struct Table {
  AppCommandState st;
  std::vector<std::string> log;
  bool paper = false;
  double e = 0.0, n = 0.0;

  explicit Table(bool onPaper, double east = 0.0, double north = 0.0) : paper(onPaper), e(east), n(north) {
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    st.viewportLastSurveyLayoutOrthoHalfH = 1.f;  // zoomed in: a sheet pick takes the topmost object within reach
    if (paper) {
      st.drawing.paperLayouts.resize(1);
      st.activeSpaceIndex = 0;
    }
  }
  PaperLayout& Sheet() { return st.drawing.paperLayouts[0]; }
  void Line(double x0, double y0, double z0, double x1, double y1, double z1) {
    if (paper) {
      Sheet().paperLines.insert(Sheet().paperLines.end(), {x0 + e, y0 + n, z0, x1 + e, y1 + n, z1});
      Sheet().paperLineAttrs.push_back({});
    } else {
      st.drawing.pushLine({x0 + e, y0 + n, z0, x1 + e, y1 + n, z1});
      st.drawing.userLineAttrs.push_back({});
    }
  }
  /// \p backwards draws the same object from its other end.
  void Draw(const Part& p, bool backwards) {
    if (p.line) {
      if (backwards) Line(p.x1, p.y1, 0, p.x0, p.y0, 0);
      else Line(p.x0, p.y0, 0, p.x1, p.y1, 0);
      return;
    }
    CadArc a;
    a.cx = p.cx + e, a.cy = p.cy + n, a.r = p.r;
    a.startRad = backwards ? p.start + p.sweep : p.start, a.sweepRad = backwards ? -p.sweep : p.sweep;
    (paper ? Sheet().paperArcs : st.drawing.userArcs).push_back(a);
    (paper ? Sheet().paperArcAttrs : st.drawing.userArcAttrs).push_back({});
  }
  void Draw(const std::vector<Corner>& path, bool closed) {
    auto& verts = paper ? Sheet().paperPolyVerts : st.drawing.userPolylineVerts;
    auto& sizes = paper ? Sheet().paperPolyVertsBulge : st.drawing.userPolylineVertsBulge;
    auto& offsets = paper ? Sheet().paperPolyOffsets : st.drawing.userPolylineOffsets;
    if (offsets.empty()) offsets.push_back(0);
    for (const Corner& c : path) {
      verts.insert(verts.end(), {c.x + e, c.y + n, 0.0});
      sizes.push_back(c.size);
    }
    offsets.push_back(static_cast<int>(verts.size() / 3));
    (paper ? Sheet().paperPolyClosed : st.drawing.userPolylineClosed).push_back(closed ? 1 : 0);
    (paper ? Sheet().paperPolyAttrs : st.drawing.userPolylineAttrs).push_back({});
  }
  [[nodiscard]] std::vector<Part> Lines() {
    std::vector<Part> out;
    if (paper) {
      const auto& l = Sheet().paperLines;
      for (size_t k = 0; k + 5 < l.size(); k += 6) out.push_back({true, l[k] - e, l[k + 1] - n, l[k + 3] - e, l[k + 4] - n});
    } else {
      for (size_t i = 0; i < st.drawing.lineCount(); ++i) {
        const CadLineRecord l = st.drawing.line(i);
        out.push_back({true, l.x0 - e, l.y0 - n, l.x1 - e, l.y1 - n});
      }
    }
    return out;
  }
  [[nodiscard]] std::vector<Part> Arcs() {
    std::vector<Part> out;
    for (const CadArc& a : paper ? Sheet().paperArcs : st.drawing.userArcs) {
      const double end = a.startRad + a.sweepRad;
      out.push_back({false, a.cx + a.r * std::cos(a.startRad) - e, a.cy + a.r * std::sin(a.startRad) - n, a.cx + a.r * std::cos(end) - e,
                     a.cy + a.r * std::sin(end) - n, a.cx - e, a.cy - n, a.r, a.startRad, a.sweepRad});
    }
    return out;
  }
  [[nodiscard]] std::vector<Corner> Path() {
    const auto& verts = paper ? Sheet().paperPolyVerts : st.drawing.userPolylineVerts;
    const auto& sizes = paper ? Sheet().paperPolyVertsBulge : st.drawing.userPolylineVertsBulge;
    std::vector<Corner> out;
    for (size_t v = 0; v * 3 + 2 < verts.size(); ++v)
      out.push_back({verts[v * 3] - e, verts[v * 3 + 1] - n, v < sizes.size() ? sizes[v] : 0.0});
    return out;
  }
  void Settings(const std::string& op, double r, double s) {
    st.filletRadius = r;
    st.chamferDist1 = r;
    st.chamferMode = op == "G" ? 1 : 0;
    (op == "G" ? st.chamferAngle : st.chamferDist2) = s;
    Cmd(st, log, op == "F" ? "FILLET" : "CHAMFER");
  }
  void Pick(double x, double y) { SubmitViewportPick(st, x + e, y + n, log); }
  [[nodiscard]] bool Said(const char* text) const {
    return std::any_of(log.begin(), log.end(), [&](const std::string& l) { return l.find(text) != std::string::npos; });
  }
};

void Compare(Tally& t, const Part& got, const Part& want, bool backwards, double tolerance, const std::string& what) {
  if (got.line != want.line) {
    t.Near(1, 0, 0, what + ": line or arc");
    return;
  }
  const double x0 = backwards ? want.x1 : want.x0, y0 = backwards ? want.y1 : want.y0;
  const double x1 = backwards ? want.x0 : want.x1, y1 = backwards ? want.y0 : want.y1;
  t.Near(std::hypot(got.x0 - x0, got.y0 - y0), 0, tolerance, what + ": first end");
  t.Near(std::hypot(got.x1 - x1, got.y1 - y1), 0, tolerance, what + ": last end");
  if (want.line) return;
  t.Near(std::hypot(got.cx - want.cx, got.cy - want.cy), 0, tolerance, what + ": centre");
  t.Near(got.r, want.r, 1e-12, what + ": radius");
  t.Near(got.r * got.sweep, want.r * (backwards ? -want.sweep : want.sweep), tolerance, what + ": arc length");
}

/// The place a corner is drawn, and how loose an answer may be there. Out at state-plane size a coordinate is stored to
/// about 2e-9 ft; lines that meet at a few degrees multiply that at the corner, which lies far off their ends.
struct Place {
  double e, n, tolerance;
};
constexpr Place kPlaces[] = {{0, 0, 1e-8}, {2134567.891, 13456789.012, 2e-5}};

}  // namespace

TEST_CASE("FILLET and CHAMFER cut two objects where hand math does", "[handmath][corners][issue1908]") {
  for (const Place& place : kPlaces) {
    for (const bool paper : {false, true}) {
      if (paper && place.e != 0) continue;  // a sheet is never that far out
      Tally fillets("fillets"), chamfers("chamfers"), refusals("refusals");
      int number = -1, skipped = 0;
      for (const Case& c : TheKey().cases) {
        ++number;
        if (c.op[0] == 'P') continue;
        for (const bool backwards : {false, true}) {
          const std::string what = "case " + std::to_string(number) + " " + c.op + (backwards ? " backwards" : "") + (paper ? " paper" : "");
          Table t(paper, place.e, place.n);
          for (const Part& p : c.given) t.Draw(p, backwards);
          t.Settings(c.op, c.r, c.s);
          t.Pick(c.pick[0], c.pick[1]);
          t.Pick(c.pick[2], c.pick[3]);
          if (paper && t.Said("select two different objects")) {  // both picks were within reach of the topmost one
            ++skipped;
            continue;
          }
          std::vector<Part> lines = t.Lines(), arcs = t.Arcs(), got;
          size_t line = 0, arc = 0;
          for (const Part& p : c.given) got.push_back(p.line ? lines[line++] : arcs[arc++]);
          got.insert(got.end(), lines.begin() + static_cast<std::ptrdiff_t>(line), lines.end());
          got.insert(got.end(), arcs.begin() + static_cast<std::ptrdiff_t>(arc), arcs.end());
          if (c.wanted.empty()) {
            refusals.Near(t.Said("refused"), 1, 0, what + ": says it refused");
            refusals.Near(static_cast<double>(got.size()), 2, 0, what + ": nothing drawn");
            for (size_t i = 0; i < 2; ++i) Compare(refusals, got[i], c.given[i], backwards, 1e-8, what + ": untouched");
            continue;
          }
          Tally& tally = c.op == "F" ? fillets : chamfers;
          tally.Near(static_cast<double>(got.size()), static_cast<double>(c.wanted.size()), 0, what + ": how many objects");
          for (size_t i = 0; i < std::min(got.size(), c.wanted.size()); ++i)
            Compare(tally, got[i], c.wanted[i], backwards && i < 2, place.tolerance, what + ": object " + std::to_string(i));
        }
      }
      fillets.Finish(4000);
      chamfers.Finish(700);
      refusals.Finish(700);
      CHECK(skipped <= 4);
    }
  }
}

TEST_CASE("FILLET and CHAMFER put a polyline's corner into the polyline", "[handmath][corners][issue1908]") {
  for (const Place& place : kPlaces) {
    for (const bool paper : {false, true}) {
      if (paper && place.e != 0) continue;
      Tally corners("corners");
      int number = -1, refused = 0;
      for (const Case& c : TheKey().cases) {
        ++number;
        if (c.op[0] != 'P') continue;
        const std::string what = "case " + std::to_string(number) + " " + c.op + (paper ? " paper" : "");
        Table t(paper, place.e, place.n);
        t.Draw(c.path, c.closed);
        t.Settings(c.op.substr(1), c.r, c.s);
        t.Pick(c.pick[0], c.pick[1]);
        t.Pick(c.pick[2], c.pick[3]);
        const std::vector<Corner> got = t.Path(), &want = c.cut.empty() ? c.path : c.cut;
        if (c.cut.empty()) {
          corners.Near(t.Said("refused"), 1, 0, what + ": says it refused");
          ++refused;
        }
        corners.Near(static_cast<double>(t.Lines().size() + t.Arcs().size()), 0, 0, what + ": nothing beside the polyline");
        corners.Near(static_cast<double>(got.size()), static_cast<double>(want.size()), 0, what + ": how many corners");
        for (size_t i = 0; i < std::min(got.size(), want.size()); ++i) {
          corners.Near(std::hypot(got[i].x - want[i].x, got[i].y - want[i].y), 0, place.tolerance, what + ": corner " + std::to_string(i));
          corners.Near(got[i].size, want[i].size, 1e-9, what + ": arc size " + std::to_string(i));
        }
      }
      corners.Finish(500);
      CHECK(refused >= 3);
    }
  }
}

TEST_CASE("Rounding every corner of a rectangle by half its width leaves a full racetrack", "[handmath][corners][issue1908]") {
  // 20 x 10 with radius 5: two half circles 10 apart. Area 100 + 25 pi, perimeter 20 + 10 pi, and no leftover corners.
  constexpr double kPi = 3.14159265358979323846;
  for (const bool paper : {false, true}) {
    Table t(paper);
    t.Draw({{0, 0, 0}, {20, 0, 0}, {20, 10, 0}, {0, 10, 0}}, true);
    const double picks[4][4] = {{10, 0, 20, 5}, {20, 7.5, 10, 10}, {10, 10, 0, 5}, {0, 2.5, 10, 0}};
    for (const auto& p : picks) {
      t.Settings("F", 5.0, 0.0);
      t.Pick(p[0], p[1]);
      t.Pick(p[2], p[3]);
    }
    const std::vector<Corner> got = t.Path();
    double area = 0.0, around = 0.0;
    for (size_t i = 0; i < got.size(); ++i) {
      const Corner &a = got[i], &b = got[(i + 1) % got.size()];
      const double chord = std::hypot(b.x - a.x, b.y - a.y), turn = 4.0 * std::atan(a.size);
      area += 0.5 * (a.x * b.y - b.x * a.y);
      if (a.size == 0.0) {
        around += chord;
        continue;
      }
      const double r = 0.5 * chord / std::sin(0.5 * turn);
      area += 0.5 * r * r * (turn - std::sin(turn));
      around += r * turn;
    }
    CHECK(got.size() == 6);
    CHECK(std::fabs(area - (100.0 + 25.0 * kPi)) < 1e-9);
    CHECK(std::fabs(around - (20.0 + 10.0 * kPi)) < 1e-9);
  }
}

TEST_CASE("Corners of sloped lines match AutoCAD and stay on the lines", "[handmath][corners][issue1908]") {
  // Drawn in AutoCAD 2025: (-10,0,0)-(0,0,5) with (0,0,5)-(0,-10,9), FILLET radius 3, then CHAMFER 3 and 4.
  const auto draw = [](const char* op, double r, double s) {
    Table t(false);
    t.Line(-10, 0, 0, 0, 0, 5);
    t.Line(0, 0, 5, 0, -10, 9);
    t.Settings(op, r, s);
    t.Pick(-5, 0);
    t.Pick(0, -5);
    return t;
  };
  Table f = draw("F", 3, 0);
  CadLineRecord a = f.st.drawing.line(0), b = f.st.drawing.line(1);
  CHECK(std::fabs(a.x1 + 2.269129986) < 1e-9);
  CHECK(std::fabs(a.z1 - 3.865435007) < 1e-9);
  CHECK(std::fabs(b.y0 + 2.355512357) < 1e-9);
  CHECK(std::fabs(b.z0 - 5.942204943) < 1e-9);
  REQUIRE(f.st.drawing.userArcs.size() == 1);
  CHECK(std::fabs(std::fabs(f.st.drawing.userArcs[0].sweepRad) - (3.734463508 - 2.330531416)) < 1e-9);
  // The arc's own ends, in its tilted plane, are where the two lines now stop.
  const CadArc& arc = f.st.drawing.userArcs[0];
  const ray3d::Vec3 from = CurvePointAt(CurvePlane(arc), arc.r, arc.startRad);
  const ray3d::Vec3 to = CurvePointAt(CurvePlane(arc), arc.r, arc.startRad + arc.sweepRad);
  const ray3d::Vec3 ends[2] = {{a.x1, a.y1, a.z1}, {b.x0, b.y0, b.z0}};
  const auto gap = [](const ray3d::Vec3& p, const ray3d::Vec3& q) { return ray3d::Length(ray3d::Sub(p, q)); };
  CHECK(std::min(gap(from, ends[0]) + gap(to, ends[1]), gap(from, ends[1]) + gap(to, ends[0])) < 1e-9);
  Table c = draw("D", 3, 4);
  a = c.st.drawing.line(0), b = c.st.drawing.line(1);
  REQUIRE(c.st.drawing.lineCount() == 3);
  CHECK(std::fabs(a.x1 + 2.683281573) < 1e-9);
  CHECK(std::fabs(a.z1 - 3.658359214) < 1e-9);
  CHECK(std::fabs(b.y0 + 3.713906764) < 1e-9);
  CHECK(std::fabs(b.z0 - 6.485562705) < 1e-9);
}

TEST_CASE("A polyline's corner is cut in the plane its two sides share", "[handmath][corners][issue1952]") {
  const auto draw = [](const std::vector<ray3d::Vec3>& corners) {
    Table t(false);
    std::vector<Corner> plan;
    for (const ray3d::Vec3& c : corners) plan.push_back({c.x, c.y, 0.0});
    t.Draw(plan, false);
    for (size_t i = 0; i < corners.size(); ++i) t.st.drawing.userPolylineVerts[i * 3 + 2] = corners[i].z;
    return t;
  };
  const auto at = [](const Table& t, size_t v) {
    const std::vector<double>& xyz = t.st.drawing.userPolylineVerts;
    return ray3d::Vec3{xyz[v * 3], xyz[v * 3 + 1], xyz[v * 3 + 2]};
  };
  const auto near = [](const ray3d::Vec3& p, const ray3d::Vec3& q) { return ray3d::Length(ray3d::Sub(p, q)) < 1e-8; };
  // The middle of the arc that leaves corner v, from the bulge and its plane.
  const auto middle = [&](const Table& t, size_t v) {
    const CadDrawingEntityStore& d = t.st.drawing;
    const ray3d::Vec3 a = at(t, v), b = at(t, v + 1);
    const ray3d::Vec3 normal{d.userPolylineVertsNormal[v * 3], d.userPolylineVertsNormal[v * 3 + 1], d.userPolylineVertsNormal[v * 3 + 2]};
    const ray3d::Vec3 half = ray3d::Scale(ray3d::Sub(b, a), 0.5);
    return ray3d::Add(ray3d::Add(a, half), ray3d::Scale(ray3d::Cross(half, normal), d.userPolylineVertsBulge[v]));
  };

  // The sloped corner AutoCAD rounded above, drawn as one polyline.
  Table sloped = draw({{-10, 0, 0}, {0, 0, 5}, {0, -10, 9}});
  sloped.Settings("F", 3, 0);
  sloped.Pick(-5, 0);
  sloped.Pick(0, -5);
  REQUIRE(sloped.st.drawing.userPolylineVerts.size() == 12);
  CHECK(near(at(sloped, 1), {-2.269129986, 0, 3.865435007}));
  CHECK(near(at(sloped, 2), {0, -2.355512357, 5.942204943}));

  // Upright, seen from the front, turning up and turning down. Its two sides are one line in plan.
  const double diagonal = 2.0 - std::sqrt(2.0);
  for (const double up : {1.0, -1.0}) {
    const auto seen = [&](Table& t, const char* op, bool trim) {
      t.st.cornerTrimMode = trim ? 1 : 0;
      t.Settings(op, 2, 2);
      for (const ray3d::Vec3 to : {ray3d::Vec3{5, 0, 0}, ray3d::Vec3{10, 0, 4 * up}}) {
        const ray3d::Ray ray{{to.x, -50, to.z}, {0, 1, 0}};
        SubmitViewportPick(t.st, to.x, 0, t.log, false, false, &ray);
      }
    };
    const std::vector<ray3d::Vec3> corner = {{0, 0, 0}, {10, 0, 0}, {10, 0, 8 * up}};
    Table t = draw(corner);
    seen(t, "F", true);
    REQUIRE(t.st.drawing.userPolylineVerts.size() == 12);
    CHECK(near(at(t, 1), {8, 0, 0}));
    CHECK(near(at(t, 2), {10, 0, 2 * up}));
    CHECK(near(middle(t, 1), {10 - diagonal, 0, diagonal * up}));

    Table beveled = draw(corner);
    seen(beveled, "D", true);
    REQUIRE(beveled.st.drawing.userPolylineVerts.size() == 12);
    CHECK(near(at(beveled, 1), {8, 0, 0}));
    CHECK(near(at(beveled, 2), {10, 0, 2 * up}));

    Table loose = draw(corner);
    seen(loose, "F", false);
    CHECK(loose.st.drawing.userPolylineVerts.size() == 9);
    REQUIRE(loose.st.drawing.userArcs.size() == 1);
    const CadArc& arc = loose.st.drawing.userArcs[0];
    CHECK(near(CurvePointAt(CurvePlane(arc), arc.r, arc.startRad + 0.5 * arc.sweepRad), {10 - diagonal, 0, diagonal * up}));
  }

  // An arc under the camera ray is refused as an arc, not taken for the straight side beyond its chord.
  Table curved = draw({{0, 0, 0}, {10, 0, 0}, {10, 0, 1}, {0, 0, 1}});
  curved.st.drawing.userPolylineVertsBulge = {1.0, 0.0, 0.0, 0.0};
  curved.st.drawing.userPolylineVertsNormal = {0, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1};
  curved.Settings("F", 1, 0);
  const ray3d::Vec3 top = middle(curved, 0);
  CHECK(near(top, {5, 0, 5}));
  const ray3d::Ray onArc{{top.x, -50, top.z}, {0, 1, 0}};
  SubmitViewportPick(curved.st, top.x, 0, curved.log, false, false, &onArc);
  CHECK(curved.Said("is an arc"));

  // On a big arc too, with a straight side half a foot outside it where it is picked.
  const double turn = 0.5 * 3.14159265358979323846 + 0.5 * 3.14159265358979323846 / 32.0;
  const ray3d::Vec3 out{std::cos(turn), 0, std::sin(turn)}, side{-out.z, 0, out.x}, centre{1000, 0, 0};
  const auto from = [&](double away, double along) {
    return ray3d::Add(centre, ray3d::Add(ray3d::Scale(out, away), ray3d::Scale(side, along)));
  };
  Table big = draw({{0, 0, 0}, {2000, 0, 0}, from(1000.5, -500), from(1000.5, 500)});
  big.st.drawing.userPolylineVertsBulge = {1.0, 0.0, 0.0, 0.0};
  big.st.drawing.userPolylineVertsNormal = {0, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1};
  big.Settings("F", 1, 0);
  const ray3d::Vec3 picked = from(1000, 0);
  const ray3d::Ray onBigArc{{picked.x, -50, picked.z}, {0, 1, 0}};
  SubmitViewportPick(big.st, picked.x, 0, big.log, false, false, &onBigArc);
  CHECK(big.Said("is an arc"));

  Table inLine = draw({{0, 0, 0}, {0, 0, 5}, {0, 0, 9}});
  inLine.Settings("F", 1, 0);
  for (const double z : {2.0, 7.0}) {
    const ray3d::Ray ray{{0, -50, z}, {0, 1, 0}};
    SubmitViewportPick(inLine.st, 0, 0, inLine.log, false, false, &ray);
  }
  CHECK(inLine.Said("no corner to cut"));
  CHECK(inLine.st.drawing.userPolylineVerts.size() == 9);
}

TEST_CASE("Parallel lines are capped on the outside, and corners can be left untrimmed", "[handmath][corners][issue1908]") {
  for (const bool paper : {false, true}) {
    Table cap(paper);
    cap.Draw({true, 0, 0, 10, 0}, false);
    cap.Draw({true, 2, 3, 14, 3}, false);
    cap.Settings("F", 1, 0);
    cap.Pick(1, 0);
    cap.Pick(4, 3);
    REQUIRE(cap.Arcs().size() == 1);
    const Part a = cap.Arcs()[0];
    CHECK(std::fabs(a.cx + a.r * std::cos(a.start + 0.5 * a.sweep) + 1.5) < 1e-12);
    CHECK(cap.Lines()[1].x0 == 0.0);
    CHECK(cap.Lines()[1].x1 == 14.0);

    Table keep(paper);
    keep.Draw({{-10, 0, 0}, {0, 0, 0}, {0, -10, 0}}, false);
    keep.st.cornerTrimMode = 0;
    keep.Settings("F", 3, 0);
    keep.Pick(-5, 0);
    keep.Pick(0, -5);
    CHECK(keep.Path().size() == 3);
    REQUIRE(keep.Arcs().size() == 1);
    CHECK(std::fabs(keep.Arcs()[0].cx + 3) < 1e-12);
  }
}

TEST_CASE("LENGTHEN and EXTEND carry a sloped line on at its own grade", "[handmath][corners][issue1908]") {
  // 5 ft of rise in 100 is 1 in 20: 20 ft longer is 1 ft higher, and the crossing 50 ft on is 2.5 ft higher.
  Table t(false);
  t.Line(0, 0, 5, 100, 0, 10);
  t.st.lengthenMode = AppCommandState::LengthenMode::Delta;
  t.st.lengthenDeltaValue = 20.0;
  t.st.lengthenModeValueSet = true;
  Cmd(t.st, t.log, "LENGTHEN");
  t.Pick(99, 0);
  CHECK(t.st.drawing.line(0).x1 == 120.0);
  CHECK(std::fabs(t.st.drawing.line(0).z1 - 11.0) < 1e-12);

  Table e(false);
  e.Line(0, 0, 5, 100, 0, 10);
  e.Line(150, -10, 0, 150, 10, 0);
  auto& d = e.st.drawing;
  e.Draw({{0, 5, 0}, {100, 5, 0}}, false);
  d.userPolylineVerts[2] = 5.0, d.userPolylineVerts[5] = 10.0;
  Cmd(e.st, e.log, "EXTEND");
  e.Pick(150, -5);
  Cmd(e.st, e.log, "");
  e.Pick(99, 0);
  e.Pick(99, 5);
  CHECK(std::fabs(d.line(0).x1 - 150.0) < 1e-9);
  CHECK(std::fabs(d.line(0).z1 - 12.5) < 1e-9);
  CHECK(std::fabs(d.userPolylineVerts[3] - 150.0) < 1e-9);
  CHECK(std::fabs(d.userPolylineVerts[5] - 12.5) < 1e-9);
}
