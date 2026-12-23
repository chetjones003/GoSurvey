// Issue #1908: TRIM and EXTEND must end every object where hand math does, whatever cuts it and however it is picked.
// The answers come from HandMathTrims.py (60-digit decimals), which also compares them with what AutoCAD 2025 drew.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "PaperSpace.hpp"
#include "modify/CadModifyRestSessions.hpp"
#include <GoSurvey/Geometry/curveintersect.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Geometry/spline.hpp>

namespace {

struct Corner {
  double x, y, size;
};
/// An object as drawn ('P': its corners, else its numbers), or a kept piece (its start, middle and end).
struct Shape {
  char kind;
  bool closed = false;
  std::vector<double> v;
  std::vector<Corner> path;
};
struct Case {
  int number;
  bool trim;
  double x, y;
  bool cuts, cutsItself;
  std::vector<Shape> given, cutters, kept, keptByItself;
};

struct Key {
  std::vector<Case> cases;
  std::vector<Shape>* into = nullptr;
  Key() {
#define CASE(n, op, x, y, cuts) cases.push_back({n, op[0] == 'T', x, y, cuts != 0, cuts != 0, {}, {}, {}, {}}), into = &cases.back().kept;
#define GIVEN(kind, ...) cases.back().given.push_back({kind, false, {__VA_ARGS__}, {}});
#define CUT(kind, ...) cases.back().cutters.push_back({kind, false, {__VA_ARGS__}, {}});
#define KEPT(kind, ...) into->push_back({kind, false, {__VA_ARGS__}, {}});
#define CUTS_ITSELF(cuts) cases.back().cutsItself = cuts != 0, into = &cases.back().keptByItself;
    Shape* path = nullptr;
#define GIVEN_PATH(shut) cases.back().given.push_back({'P', shut != 0, {}, {}}), path = &cases.back().given.back();
#define CUT_PATH(shut) cases.back().cutters.push_back({'P', shut != 0, {}, {}}), path = &cases.back().cutters.back();
#define KEPT_PATH() into->push_back({'P', false, {}, {}}), path = &into->back();
#define AT(x, y, size) path->path.push_back({x, y, size});
#include "HandMathTrims.inc"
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
  void Off(double off, double tolerance, const std::string& what) {
    ++checked;
    worst = std::max(worst, std::isnan(off) ? HUGE_VAL : off);
    if (off <= tolerance) return;
    char buf[80];
    std::snprintf(buf, sizeof(buf), ": off by %.3g", off);
    if (wrong++ < 6) first += "\n  " + what + buf;
  }
  void Finish(int atLeast) const {
    INFO(name << ": wrong " << wrong << " of " << checked << ", worst " << worst << first);
    CHECK(wrong == 0);
    CHECK(checked >= atLeast);
  }
};

/// A drawing or a sheet to trim on, read back as pieces.
struct Table {
  AppCommandState st;
  std::vector<std::string> log;
  bool paper = false;
  double e = 0.0, n = 0.0;

  Table(bool onPaper, double east, double north) : paper(onPaper), e(east), n(north) {
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    st.viewportLastSurveyLayoutOrthoHalfH = 0.01f;  // zoomed in, so a pick means the object it is on
    if (paper) {
      st.drawing.paperLayouts.resize(1);
      st.activeSpaceIndex = 0;
    }
  }
  PaperLayout& Sheet() { return st.drawing.paperLayouts[0]; }

  /// Draws \p s and says what a click on it would select. \p backwards draws it from its other end.
  std::pair<SelectedEntity::Type, PaperEntityRef::Type> Draw(const Shape& s, bool backwards = false) {
    using T = SelectedEntity::Type;
    using P = PaperEntityRef::Type;
    const std::vector<double>& v = s.v;
    if (s.kind == 'L') {
      const double ends[6] = {v[0] + e, v[1] + n, 0, v[2] + e, v[3] + n, 0};
      std::vector<double> d(ends, ends + 6);
      if (backwards) std::rotate(d.begin(), d.begin() + 3, d.end());
      if (paper) {
        Sheet().paperLines.insert(Sheet().paperLines.end(), d.begin(), d.end());
        Sheet().paperLineAttrs.push_back({});
      } else {
        st.drawing.pushLine({d[0], d[1], d[2], d[3], d[4], d[5]});
        st.drawing.userLineAttrs.push_back({});
      }
      return {T::LineSeg, P::Line};
    }
    if (s.kind == 'C') {
      if (paper) {
        Sheet().paperCircles.insert(Sheet().paperCircles.end(), {v[0] + e, v[1] + n, v[2]});
        Sheet().paperCircleAttrs.push_back({});
      } else {
        st.drawing.pushCircle({v[0] + e, v[1] + n, 0.0, v[2]});
        st.drawing.userCircleAttrs.push_back({});
      }
      return {T::Circle, P::Circle};
    }
    if (s.kind == 'A') {
      CadArc a;
      a.cx = v[0] + e, a.cy = v[1] + n, a.r = v[2];
      a.startRad = backwards ? v[3] + v[4] : v[3], a.sweepRad = backwards ? -v[4] : v[4];
      (paper ? Sheet().paperArcs : st.drawing.userArcs).push_back(a);
      (paper ? Sheet().paperArcAttrs : st.drawing.userArcAttrs).push_back({});
      return {T::Arc, P::Arc};
    }
    if (s.kind == 'E') {
      CadEllipse a;
      a.cx = v[0] + e, a.cy = v[1] + n, a.majVx = v[2], a.majVy = v[3], a.ratio = v[4];
      if (v[6] != 0.0) a.startRad = v[5], a.sweepRad = v[6];
      (paper ? Sheet().paperEllipses : st.drawing.userEllipses).push_back(a);
      (paper ? Sheet().paperEllAttrs : st.drawing.userEllAttrs).push_back({});
      return {T::Ellipse, P::Ellipse};
    }
    std::vector<Corner> path = s.path;
    if (backwards) {
      std::reverse(path.begin(), path.end());
      for (size_t i = 0; i < path.size(); ++i) path[i].size = -s.path[(2 * path.size() - 2 - i) % path.size()].size;
    }
    auto& verts = paper ? Sheet().paperPolyVerts : st.drawing.userPolylineVerts;
    auto& sizes = paper ? Sheet().paperPolyVertsBulge : st.drawing.userPolylineVertsBulge;
    auto& offsets = paper ? Sheet().paperPolyOffsets : st.drawing.userPolylineOffsets;
    if (offsets.empty()) offsets.push_back(0);
    for (const Corner& c : path) {
      verts.insert(verts.end(), {c.x + e, c.y + n, 0.0});
      sizes.push_back(c.size);
    }
    offsets.push_back(static_cast<int>(verts.size() / 3));
    (paper ? Sheet().paperPolyClosed : st.drawing.userPolylineClosed).push_back(s.closed ? 1 : 0);
    (paper ? Sheet().paperPolyAttrs : st.drawing.userPolylineAttrs).push_back({});
    return {T::Polyline, P::Polyline};
  }

  /// Everything on the table: pieces as their start, middle and end, polylines as their corners.
  std::vector<Shape> All() {
    std::vector<Shape> out;
    const std::vector<double> lines(paper ? std::vector<double>(Sheet().paperLines.begin(), Sheet().paperLines.end())
                                          : std::vector<double>(st.drawing.userLinesFlat.begin(), st.drawing.userLinesFlat.end()));
    for (size_t i = 0; i + 5 < lines.size(); i += 6) {
      const double a = lines[i] - e, b = lines[i + 1] - n, c = lines[i + 3] - e, d = lines[i + 4] - n;
      out.push_back({'L', false, {a, b, (a + c) / 2, (b + d) / 2, c, d}, {}});
    }
    for (const CadArc& a : paper ? Sheet().paperArcs : st.drawing.userArcs) {
      Shape s{'A', false, {}, {}};
      for (int k = 0; k < 3; ++k) {
        const double t = a.startRad + a.sweepRad * k / 2;
        s.v.insert(s.v.end(), {a.cx - e + a.r * std::cos(t), a.cy - n + a.r * std::sin(t)});
      }
      out.push_back(s);
    }
    for (const CadEllipse& a : paper ? Sheet().paperEllipses : st.drawing.userEllipses) {
      Shape s{'E', false, {}, {}};
      for (int k = 0; k < 3; ++k) {
        const double t = a.startRad + a.sweepRad * k / 2, c = std::cos(t), q = std::sin(t) * a.ratio;
        s.v.insert(s.v.end(), {a.cx - e + a.majVx * c - a.majVy * q, a.cy - n + a.majVy * c + a.majVx * q});
      }
      out.push_back(s);
    }
    const auto& verts = paper ? Sheet().paperPolyVerts : st.drawing.userPolylineVerts;
    const auto& sizes = paper ? Sheet().paperPolyVertsBulge : st.drawing.userPolylineVertsBulge;
    const auto& offsets = paper ? Sheet().paperPolyOffsets : st.drawing.userPolylineOffsets;
    const auto& closed = paper ? Sheet().paperPolyClosed : st.drawing.userPolylineClosed;
    for (size_t i = 0; i + 1 < offsets.size(); ++i) {
      Shape s{'P', closed[i] != 0, {}, {}};
      for (int k = offsets[i]; k < offsets[i + 1]; ++k)
        s.path.push_back({verts[k * 3] - e, verts[k * 3 + 1] - n, sizes[k]});
      out.push_back(s);
    }
    return out;
  }
};

/// The largest gap between two pieces, drawn from either end. A polyline's last size only counts when it is closed.
double Apart(const Shape& a, const Shape& b) {
  if (a.kind != b.kind || a.v.size() != b.v.size() || a.path.size() != b.path.size() || a.closed != b.closed) return HUGE_VAL;
  double same = 0.0, back = 0.0;
  for (size_t i = 0; i < a.v.size(); ++i) {
    same = std::max(same, std::fabs(a.v[i] - b.v[i]));
    back = std::max(back, std::fabs(a.v[i] - b.v[a.v.size() - 2 - i / 2 * 2 + i % 2]));
  }
  const size_t n = a.path.size();
  for (size_t i = 0; i < n; ++i) {
    const Corner &p = a.path[i], &q = b.path[i], &r = b.path[n - 1 - i];
    const bool size = i + 1 < n || a.closed;
    same = std::max({same, std::fabs(p.x - q.x), std::fabs(p.y - q.y), size ? std::fabs(p.size - q.size) : 0.0});
    back = std::max({back, std::fabs(p.x - r.x), std::fabs(p.y - r.y), size ? std::fabs(p.size + b.path[(2 * n - 2 - i) % n].size) : 0.0});
  }
  return std::min(same, back);
}

/// Every wanted piece is there once, and nothing else is.
void Compare(Tally& tally, const std::vector<Shape>& got, const std::vector<Shape>& want, double tolerance, const std::string& what) {
  tally.Off(std::fabs(static_cast<double>(got.size()) - static_cast<double>(want.size())), 0.0, what + ", number of pieces");
  for (const Shape& w : want) {
    double best = HUGE_VAL;
    for (const Shape& g : got) best = std::min(best, Apart(g, w));
    tally.Off(best, tolerance, what);
  }
}

enum class How { Chosen, Click, Along };
const char* Name(How h) { return h == How::Chosen ? "chosen edges" : h == How::Click ? "click" : "drawn line"; }

struct Place {
  bool paper;
  double e, n, tolerance;
};
const Place kPlaces[] = {{false, 0, 0, 1e-8}, {false, 2103403.776, 13402957.25, 2e-5}, {true, 0, 0, 1e-8}};

/// Where the pick's object heads there, to draw a trim line along it.
void Along(const Shape& s, double x, double y, double* dx, double* dy) {
  double best = HUGE_VAL;
  const auto offer = [&](double off, double tx, double ty) {
    if (off < best) best = off, *dx = tx / std::hypot(tx, ty), *dy = ty / std::hypot(tx, ty);
  };
  const auto straight = [&](double ax, double ay, double bx, double by) {
    const double ux = bx - ax, uy = by - ay, t = std::clamp(((x - ax) * ux + (y - ay) * uy) / (ux * ux + uy * uy), 0.0, 1.0);
    offer(std::hypot(ax + ux * t - x, ay + uy * t - y), ux, uy);
  };
  if (s.kind == 'L') straight(s.v[0], s.v[1], s.v[2], s.v[3]);
  else if (s.kind == 'E') {
    const double mx = s.v[2], my = s.v[3], k = s.v[4], m2 = mx * mx + my * my, wx = x - s.v[0], wy = y - s.v[1];
    const double c = (wx * mx + wy * my) / m2, q = (wy * mx - wx * my) / (m2 * k);
    offer(0.0, -mx * q - my * k * c, -my * q + mx * k * c);
  } else if (s.kind != 'P') offer(0.0, s.v[1] - y, x - s.v[0]);
  else
    for (size_t i = 0; i + (s.closed ? 0 : 1) < s.path.size(); ++i) {
      const Corner &a = s.path[i], &b = s.path[(i + 1) % s.path.size()];
      if (a.size == 0.0) straight(a.x, a.y, b.x, b.y);
      else {
        const BulgeArcSpan arc = BulgeArc(a.x, a.y, b.x, b.y, a.size);
        const double t = std::atan2(y - arc.cy, x - arc.cx);
        const double round = std::remainder(t - (arc.startAngle + arc.sweep / 2), 6.283185307179586);
        if (std::fabs(round) <= std::fabs(arc.sweep) / 2 + 1e-9)
          offer(std::fabs(std::hypot(x - arc.cx, y - arc.cy) - arc.radius), arc.cy - y, x - arc.cx);
      }
    }
}

std::vector<Shape> Drawn(const Shape& s) {
  Table t(false, 0, 0);
  t.Draw(s);
  std::vector<Shape> out = t.All();
  if (s.kind == 'C') {
    const double x = s.v[0], y = s.v[1], r = s.v[2];
    out = {{'C', false, {x, y, r}, {}}};
  }
  return out;
}

void Run(const Case& c, How how, bool backwards, const Place& place, Tally& tally) {
  Table t(place.paper, place.e, place.n);
  const auto target = t.Draw(c.given[0], backwards);
  std::vector<std::pair<SelectedEntity::Type, PaperEntityRef::Type>> edges;
  const auto index = [&](size_t i) {
    int k = target.first == edges[i].first ? 1 : 0;
    for (size_t j = 0; j < i; ++j) k += edges[j].first == edges[i].first;
    return k;
  };
  for (const Shape& s : c.cutters) edges.push_back(t.Draw(s));
  const std::vector<Shape> before = t.All();
  const size_t circlesBefore = place.paper ? t.Sheet().paperCircles.size() / 3 : t.st.drawing.circleCount();
  const double x = c.x + place.e, y = c.y + place.n;
  if (c.trim) {
    t.st.trimState = how == How::Chosen ? 1 : 0;
    StartTrimCommand(t.st, t.log);
    auto* trim = t.st.sessionAs<stepengine::TrimSession>();
    REQUIRE(trim);
    if (how == How::Chosen) {
      for (size_t i = 0; i < edges.size(); ++i) {
        if (place.paper) trim->paperCutters.push_back({edges[i].second, index(i)});
        else {
          SelectedEntity s{};
          s.type = edges[i].first, s.index = index(i);
          trim->cutters.push_back(s);
        }
      }
      trim->phase = stepengine::TrimPhase::SelectTrimTargets;
      SubmitTrimViewportPick(t.st, x, y, 1e-5, t.log);
    } else if (how == How::Click) {
      SubmitTrimViewportPick(t.st, x, y, 1e-5, t.log);
    } else {
      double dx = 0, dy = 0;
      Along(c.given[0], c.x, c.y, &dx, &dy);
      trim->phase = stepengine::TrimPhase::CuttingLine_WaitP1;
      SubmitTrimViewportPick(t.st, x - dx * 1e-3, y - dy * 1e-3, 1e-5, t.log);
      SubmitTrimViewportPick(t.st, x + dx * 1e-3, y + dy * 1e-3, 1e-5, t.log);
    }
  } else if (place.paper) {
    for (size_t i = 0; i < edges.size(); ++i) t.st.paperExtendBoundaries.push_back({edges[i].second, index(i)});
    ApplyExtendToPaperEntity(t.st, {target.second, 0}, x, y, t.log);
  } else if (how == How::Chosen) {
    StartExtendCommand(t.st, t.log);
    auto* extend = t.st.sessionAs<stepengine::ExtendSession>();
    REQUIRE(extend);
    for (size_t i = 0; i < edges.size(); ++i) {
      SelectedEntity s{};
      s.type = edges[i].first, s.index = index(i);
      extend->boundaries.push_back(s);
    }
    extend->phase = stepengine::ExtendPhase::SelectTargets;
    HandleExtendViewportPick(t.st, x, y, t.log);
  } else {
    CadExtendEntityAt(t.st, x, y, t.log);
  }
  const bool itself = how != How::Chosen && !(place.paper && !c.trim) && c.given[0].kind == 'P';
  const bool cuts = itself ? c.cutsItself : c.cuts;
  std::vector<Shape> want = itself ? c.keptByItself : c.kept;
  const std::string what = "case " + std::to_string(c.number) + " (" + Name(how) + (backwards ? ", drawn backwards)" : ")");
  std::vector<Shape> got = t.All();
  const int circles = static_cast<int>(circlesBefore) -
                      static_cast<int>(place.paper ? t.Sheet().paperCircles.size() / 3 : t.st.drawing.circleCount());
  // Nothing crosses it: a click erases it; the other ways leave it alone. A closed shape crossed once stays.
  if (!cuts) {
    const bool gone = got.size() + static_cast<size_t>(std::max(0, circles)) < before.size() + (circles > 0 ? 1u : 0u) || circles > 0;
    if (gone) tally.Off(how == How::Click && c.trim ? 0.0 : 1.0, 0.0, what + ", erased");
    else Compare(tally, got, before, 0.0, what + ", left alone");
    return;
  }
  tally.Off(std::fabs(circles - (c.given[0].kind == 'C' ? 1.0 : 0.0)), 0.0, what + ", circles used up");
  for (const Shape& s : c.cutters)
    for (const Shape& d : Drawn(s))
      if (d.kind != 'C') want.push_back(d);
  Compare(tally, got, want, place.tolerance, what);
}

void RunAll(bool trim, How how, int atLeast) {
  for (const Place& place : kPlaces) {
    Tally tally(std::string(trim ? "TRIM, " : "EXTEND, ") + Name(how) + (place.paper ? ", sheet" : place.e ? ", far from the origin" : ", model"));
    for (const Case& c : TheKey().cases)
      if (c.trim == trim)
        for (const bool backwards : {false, true}) Run(c, how, backwards, place, tally);
    tally.Finish(atLeast);
  }
}

} // namespace

TEST_CASE("TRIM with chosen edges ends every object where hand math does", "[handmath][trims][issue1908]") {
  REQUIRE(TheKey().cases.size() == 660);
  RunAll(true, How::Chosen, 3000);
}
TEST_CASE("TRIM by clicking ends every object where hand math does", "[handmath][trims][issue1908]") {
  RunAll(true, How::Click, 3000);
}
TEST_CASE("TRIM with a drawn line ends every object where hand math does", "[handmath][trims][issue1908]") {
  RunAll(true, How::Along, 3000);
}
TEST_CASE("EXTEND carries every object on to where hand math does", "[handmath][trims][issue1908]") {
  RunAll(false, How::Chosen, 1500);
}
TEST_CASE("Shift+click in TRIM extends to where hand math does", "[handmath][trims][issue1908]") {
  RunAll(false, How::Click, 1500);
}

TEST_CASE("TRIM ends exactly on a spline", "[handmath][trims][issue1908]") {
  for (const bool arc : {false, true}) {
    Table t(false, 0, 0);
    spline::Spline s;
    std::string why;
    REQUIRE(spline::MakeControl({{0, -30, 0}, {25, -12, 0}, {-8, 9, 0}, {14, 30, 0}}, false, &s, &why));
    t.st.drawing.cadSplines.push_back(s);
    t.st.drawing.cadSplineAttrs.push_back({});
    if (arc) t.Draw({'A', false, {0, -40, 45, 0.5, 2.0}, {}});
    else t.Draw({'L', false, {-40, 1.25, 40, -3.5}, {}});
    StartTrimCommand(t.st, t.log);
    if (arc) SubmitTrimViewportPick(t.st, 45 * std::cos(0.6), -40 + 45 * std::sin(0.6), 1e-3, t.log);
    else SubmitTrimViewportPick(t.st, 40, -3.5, 1e-3, t.log);
    const std::vector<Shape> left = t.All();
    REQUIRE(left.size() == 1);
    // The cut end is the one that moved: x = -40 stays on the line, the far end on the arc.
    const double x = arc ? left[0].v[0] : left[0].v[4], y = arc ? left[0].v[1] : left[0].v[5];
    double at = 0, off = 1;
    // By hand: the spline is the Bezier curve of its four points; the nearest of its points, by halving.
    double best = HUGE_VAL;
    for (int round = 0; round < 12; ++round) {
      const double wide = 0.5 / std::pow(10.0, round), mid = round ? at : 0.5;
      for (int k = -20; k <= 20; ++k) {
        const double u = std::clamp(mid + wide * k / 20, 0.0, 1.0), w = 1 - u;
        const double px = 3 * w * w * u * 25 + 3 * w * u * u * -8 + u * u * u * 14;
        const double py = w * w * w * -30 + 3 * w * w * u * -12 + 3 * w * u * u * 9 + u * u * u * 30;
        off = std::hypot(px - x, py - y);
        if (off < best) best = off, at = u;
      }
    }
    INFO("arc " << arc << ", end " << x << ", " << y);
    CHECK(best < 1e-9);
  }
}

TEST_CASE("TRIM keeps a sloped line on grade and cuts lines that stand in one upright plane", "[handmath][trims][issue1908]") {
  for (const How how : {How::Click, How::Along}) {
    // 1 up in 4 along; cut in plan at x = 25, where it is 106.25 high.
    Table t(false, 2103403.776, 13402957.25);
    t.st.drawing.pushLine({t.e, t.n, 100, t.e + 40, t.n, 110});
    t.st.drawing.pushLine({t.e + 25, t.n - 5, 0, t.e + 25, t.n + 5, 0});
    t.st.drawing.userLineAttrs.resize(2);
    StartTrimCommand(t.st, t.log);
    if (how == How::Along) t.st.sessionAs<stepengine::TrimSession>()->phase = stepengine::TrimPhase::CuttingLine_WaitP1;
    SubmitTrimViewportPick(t.st, t.e + 30, t.n, 1e-3, t.log);
    if (how == How::Along) SubmitTrimViewportPick(t.st, t.e + 34, t.n, 1e-3, t.log);
    const CadLineRecord cut = t.st.drawing.line(0);
    CHECK(std::fabs(cut.x1 - t.e - 25) < 1e-8);
    CHECK(std::fabs(cut.z1 - 106.25) < 1e-8);
  }
  // A cross drawn on a wall: from above both lines are one. They cross where 1 up in 2 meets 3 down in 4: x = 8, z = 4.
  Table t(false, 0, 0);
  t.st.drawing.pushLine({0, 0, 0, 20, 0, 10});
  t.st.drawing.pushLine({0, 0, 10, 12, 0, 1});
  t.st.drawing.userLineAttrs.resize(2);
  StartTrimCommand(t.st, t.log);
  const ray3d::Ray look{{16, -50, 8}, {0, 1, 0}};
  SubmitTrimViewportPick(t.st, 16, 0, 1e-3, t.log, &look);
  REQUIRE(t.st.drawing.lineCount() == 2);
  CHECK(std::fabs(t.st.drawing.line(0).x1 - 8) < 1e-12);
  CHECK(std::fabs(t.st.drawing.line(0).z1 - 4) < 1e-12);
}

TEST_CASE("Two crossings a hair apart on an ellipse are both found", "[handmath][trims][issue1908]") {
  // The ellipse x²/100² + y²/50² = 1 and a circle of radius 10 centred above its top. By hand: a crossing at height y
  // has 10000(1 - y²/2500) + (y - h)² = 100, so 3y² + 2hy - (h² + 9900) = 0.
  for (const double dip : {1e-3, 1e-5, 1e-6}) {
    const double h = 60 - dip, y = (-h + std::sqrt(4 * h * h + 29700)) / 3, x = 100 * std::sqrt((1 - y / 50) * (1 + y / 50));
    std::vector<curveisect::Hit2> hits;
    curveisect::IntersectConicConic(curveisect::MakeEllipse(0, 0, 100, 0, 0.5), curveisect::MakeCircle(0, h, 10), &hits);
    INFO("dip " << dip << ", crossings at x " << x);
    REQUIRE(hits.size() == 2);
    for (const auto& hit : hits) {
      CHECK(std::fabs(std::fabs(hit.p.x) - x) < 1e-7);
      CHECK(std::fabs(hit.p.y - y) < 1e-9);
    }
  }
}

TEST_CASE("LENGTHEN on a sheet refuses a length the object cannot take", "[handmath][trims][issue1908]") {
  Table t(true, 0, 0);
  t.Draw({'A', false, {0, 0, 10, 0, 1}, {}});
  t.Draw({'P', false, {}, {{0, 0, 0}, {30, 0, 0}, {30, 4, 0}}});
  const std::vector<Shape> before = t.All();
  t.st.lengthenMode = AppCommandState::LengthenMode::Total;
  t.st.lengthenModeValueSet = true;
  t.st.lengthenTotalValue = 63.0;  // more than the 62.83 of the full circle
  CHECK_FALSE(ApplyLengthenToPaperEntity(t.st, {PaperEntityRef::Type::Arc, 0}, 10, 0, t.log));
  t.st.lengthenTotalValue = 29.0;  // shorter than the side that stays
  CHECK_FALSE(ApplyLengthenToPaperEntity(t.st, {PaperEntityRef::Type::Polyline, 0}, 30, 4, t.log));
  for (size_t i = 0; i < 2; ++i) CHECK(Apart(t.All()[i], before[i]) == 0.0);
  t.st.lengthenTotalValue = 40.0;
  CHECK(ApplyLengthenToPaperEntity(t.st, {PaperEntityRef::Type::Polyline, 0}, 30, 4, t.log));
  CHECK(std::fabs(t.All()[1].path[2].y - 10.0) < 1e-12);
}
