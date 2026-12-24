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
        s.path.push_back({verts[k * 3] - e, verts[k * 3 + 1] - n, static_cast<size_t>(k) < sizes.size() ? sizes[k] : 0.0});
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
  bool block = false;  ///< What cuts is inside a block.
};
const Place kPlaces[] = {{false, 0, 0, 1e-8}, {false, 2103403.776, 13402957.25, 2e-5}, {true, 0, 0, 1e-8}, {false, 0, 0, 1e-8, true}};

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
  if (place.block) {
    for (size_t i = 0; i < edges.size(); ++i) t.st.selection.push_back({edges[i].first, index(i)});
    char line[] = "BLOCK EDGES, 12.5, -7.25";
    ProcessCommandLineSubmit(line, sizeof(line), t.st, t.log);
    REQUIRE(t.st.drawing.cadBlockRefs.size() == 1);
    t.st.selection.clear();
    edges = {{SelectedEntity::Type::BlockRef, PaperEntityRef::Type::Line}};
  }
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
  for (const Shape& s : place.block ? std::vector<Shape>{} : c.cutters)
    for (const Shape& d : Drawn(s))
      if (d.kind != 'C') want.push_back(d);
  Compare(tally, got, want, place.tolerance, what);
}

void RunAll(bool trim, How how, int atLeast) {
  for (const Place& place : kPlaces) {
    if (place.block && !trim) continue;  // EXTEND does not look inside blocks
    Tally tally(std::string(trim ? "TRIM, " : "EXTEND, ") + Name(how) + (place.paper ? ", sheet" : place.block ? ", by a block" : place.e ? ", far from the origin" : ", model"));
    for (const Case& c : TheKey().cases)
      if (c.trim == trim)
        for (const bool backwards : {false, true}) Run(c, how, backwards, place, tally);
    tally.Finish(place.block ? atLeast * 3 / 4 : atLeast);  // the cutters inside a block are not looked at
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

TEST_CASE("EXTEND never carries an arc round onto itself", "[handmath][trims][issue1908]") {
  // Three quarters of a circle of 10, ending at (0,-10). What it can meet before its own start lies between 270 and 360
  // degrees; a line across it at 135 degrees is met only after a full turn.
  constexpr double kPi = 3.14159265358979323846;
  for (const bool ahead : {true, false}) {
    Table t(false, 0, 0);
    t.Draw({'A', false, {0, 0, 10, 0, 1.5 * kPi}, {}});
    t.Draw({'L', false, ahead ? std::vector<double>{5, -5, 9, -9} : std::vector<double>{-5, 5, -9, 9}, {}});
    CadExtendEntityAt(t.st, -0.5, -std::sqrt(100 - 0.25), t.log);
    CHECK(std::fabs(t.st.drawing.userArcs.at(0).sweepRad - (ahead ? 1.75 : 1.5) * kPi) < 1e-12);
    CHECK((t.log.back().find("does not reach a boundary edge") != std::string::npos) == !ahead);
  }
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
  for (const double turn : {0.0, 0.0075}) for (const double dip : {1e-3, 1e-5, 1e-6}) {  // the turned pair falls between search steps
    const double h = 60 - dip, y = (-h + std::sqrt(4 * h * h + 29700)) / 3, x = 100 * std::sqrt((1 - y / 50) * (1 + y / 50));
    std::vector<curveisect::Hit2> hits;
    const double c = std::cos(turn), s = std::sin(turn);
    curveisect::IntersectConicConic(curveisect::MakeEllipse(0, 0, 100 * c, 100 * s, 0.5), curveisect::MakeCircle(-h * s, h * c, 10), &hits);
    INFO("dip " << dip << ", turned " << turn << ", crossings at x " << x);
    REQUIRE(hits.size() == 2);
    for (const auto& hit : hits) {
      CHECK(std::fabs(std::fabs(hit.p.x * c + hit.p.y * s) - x) < 1e-7);
      CHECK(std::fabs(hit.p.y * c - hit.p.x * s - y) < 1e-9);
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

// ---- EXPLODE, JOIN, OVERKILL and STRETCH ----------------------------------------------------------------------------

namespace {

struct Path {
  Shape shape;
  std::vector<Shape> pieces;  // lines as ends, arcs as centre, radius, start and sweep
  double length = 0.0;
};
struct Stretched {
  double cx, cy, r, start, sweep;
  int end;
  double dx, dy, x, y, radius, from, turn;
};
struct JoinKey {
  std::vector<Path> paths;
  std::vector<Stretched> arcs;
  JoinKey() {
    Shape* path = nullptr;
#define PATH(shut) paths.push_back({{'P', shut != 0, {}, {}}, {}}), path = &paths.back().shape;
#define PIECE(kind, ...) paths.back().pieces.push_back({kind, false, {__VA_ARGS__}, {}});
#define LENGTH(total) paths.back().length = total;
#define STRETCHED(...) arcs.push_back({__VA_ARGS__});
#include "HandMathJoins.inc"
  }
};
const JoinKey& TheJoinKey() {
  static const JoinKey key;
  return key;
}

/// Repeatable odds and ends for shuffling.
struct Dice {
  unsigned state = 1908;
  int Roll(int n) { return static_cast<int>((state = state * 1103515245u + 12345u) >> 16) % n; }
};

} // namespace

TEST_CASE("EXPLODE and JOIN take polylines apart and put them back exactly", "[handmath][trims][issue1908]") {
  REQUIRE(TheJoinKey().paths.size() == 60);
  for (const double far : {0.0, 1.0}) {
    const double e = far * 2103403.776, n = far * 13402957.25, tolerance = far ? 2e-8 : 1e-9;
    Tally apart(far ? "EXPLODE, far from the origin" : "EXPLODE"), together(far ? "JOIN, far from the origin" : "JOIN");
    Dice dice;
    int number = 0;
    for (const Path& p : TheJoinKey().paths) {
      const std::string what = "path " + std::to_string(number++);
      Table t(false, e, n);
      t.Draw(p.shape);
      t.st.selection = {{SelectedEntity::Type::Polyline, 0}};
      CHECK(ExplodeSelectedPolylines(t.st, t.log) == 1);
      std::vector<Shape> want = p.pieces;
      for (Shape& s : want)
        if (s.kind == 'L') s.v = {s.v[0], s.v[1], (s.v[0] + s.v[2]) / 2, (s.v[1] + s.v[3]) / 2, s.v[2], s.v[3]};
        else {
          const std::vector<double> v = s.v;
          s.v.clear();
          for (int k = 0; k < 3; ++k)
            s.v.insert(s.v.end(), {v[0] + v[2] * std::cos(v[3] + v[4] * k / 2), v[1] + v[2] * std::sin(v[3] + v[4] * k / 2)});
        }
      Compare(apart, t.All(), want, far ? 5e-8 : 1e-9, what);

      // The key's pieces, in any order and drawn from either end.
      Table j(false, e, n);
      std::vector<Shape> pieces = p.pieces;
      for (size_t i = pieces.size(); i > 1; --i) std::swap(pieces[i - 1], pieces[static_cast<size_t>(dice.Roll(static_cast<int>(i)))]);
      int lines = 0, arcs = 0;
      for (const Shape& s : pieces) {
        j.Draw(s, dice.Roll(2) == 1);
        j.st.selection.push_back({s.kind == 'L' ? SelectedEntity::Type::LineSeg : SelectedEntity::Type::Arc, s.kind == 'L' ? lines++ : arcs++});
      }
      ExecuteJoinSelection(j.st, j.log);
      const std::vector<Shape> got = j.All();
      together.Off(std::fabs(static_cast<double>(got.size()) - 1.0), pieces.size() > 1 ? 0.0 : 0.0, what + ", number of objects");
      if (got.size() != 1 || got[0].kind != 'P') continue;
      // A closed one may start at any corner.
      double best = HUGE_VAL;
      Shape turned = p.shape;
      for (size_t k = 0; k < turned.path.size(); ++k) {
        best = std::min(best, Apart(got[0], turned));
        if (!turned.closed) break;
        std::rotate(turned.path.begin(), turned.path.begin() + 1, turned.path.end());
      }
      together.Off(best, far ? 5e-8 : tolerance, what);
    }
    apart.Finish(200);
    together.Finish(90);
  }
}

TEST_CASE("JOIN keeps typed corners to the last digit", "[handmath][trims][issue1908]") {
  // An arc drawn first, then the lines that meet it. Its ends are worked out; theirs were typed.
  Table t(false, 0, 0);
  t.Draw({'A', false, {2103403.776, 13402957.25, 250.125, 0.7, 1.9}, {}});
  const double x0 = 2103595.082, y0 = 13403118.385, x1 = 2103189.447, y1 = 13403086.190;
  const double ex = 2103403.776 + 250.125 * std::cos(0.7), ey = 13402957.25 + 250.125 * std::sin(0.7);
  const double fx = 2103403.776 + 250.125 * std::cos(2.6), fy = 13402957.25 + 250.125 * std::sin(2.6);
  REQUIRE(std::hypot(ex - x0, ey - y0) < 1e-3);
  REQUIRE(std::hypot(fx - x1, fy - y1) < 1e-3);
  t.Draw({'L', false, {x0, y0, x0 + 100, y0}, {}});
  t.Draw({'L', false, {x1, y1, x1 - 100, y1}, {}});
  t.st.selection = {{SelectedEntity::Type::Arc, 0}, {SelectedEntity::Type::LineSeg, 0}, {SelectedEntity::Type::LineSeg, 1}};
  ExecuteJoinSelection(t.st, t.log);
  const std::vector<Shape> got = t.All();
  REQUIRE(got.size() == 1);
  REQUIRE(got[0].path.size() == 4);
  const bool forward = got[0].path[0].x == x0 + 100;
  CHECK(got[0].path[forward ? 1 : 2].x == x0);
  CHECK(got[0].path[forward ? 1 : 2].y == y0);
  CHECK(got[0].path[forward ? 2 : 1].x == x1);
  CHECK(got[0].path[forward ? 2 : 1].y == y1);
}

TEST_CASE("A two-arc circle explodes into both halves, and an arc on a slope stays an arc", "[handmath][trims][issue1908]") {
  Table t(false, 0, 0);
  t.Draw({'P', true, {}, {{0, 0, 1}, {20, 0, 1}}});
  t.Draw({'P', false, {}, {{0, 50, 0.5}, {30, 50, 0}}});
  t.st.drawing.vertexComponent(3, CadVertexComponent::Z) = 3.0;
  t.st.selection = {{SelectedEntity::Type::Polyline, 0}, {SelectedEntity::Type::Polyline, 1}};
  CHECK(ExplodeSelectedPolylines(t.st, t.log) == 2);
  REQUIRE(t.st.drawing.userArcs.size() == 3);
  double round = 0.0;
  for (int i = 0; i < 2; ++i) round += t.st.drawing.userArcs[i].r * std::fabs(t.st.drawing.userArcs[i].sweepRad);
  CHECK(std::fabs(round - 20 * 3.14159265358979323846) < 1e-12);
  // Chord 30, a quarter of the turn has tangent 1/2: radius 30(1 + 1/4) / (4 · 1/2) = 18.75.
  CHECK(std::fabs(t.st.drawing.userArcs[2].r - 18.75) < 1e-12);
  CHECK(std::any_of(t.log.begin(), t.log.end(), [](const std::string& s) { return s.find("made level") != std::string::npos; }));
}

TEST_CASE("OVERKILL finds every double and leaves everything else exactly alone", "[handmath][trims][issue1908]") {
  const auto put = [](Table& t, double x0, double y0, double z0, double x1, double y1, double z1) {
    t.st.drawing.pushLine({x0, y0, z0, x1, y1, z1});
    t.st.drawing.userLineAttrs.push_back({});
  };
  SECTION("a clean drawing is not touched, line directions included") {
    Table t(false, 0, 0);
    put(t, 100, 50, 0, 0, 0, 0);          // drawn right to left: its bearing is S 63° W
    put(t, 5, 5, 0, 5, 5, 12);            // upright: no length in plan, 12 ft in space
    put(t, 0, 0, 10, 100, 50, 10);        // over the first one, 10 ft up
    put(t, 0, 0, 0, 0.5, 0, 0);           // half a foot long
    // Forty 2 ft chords of a 100000 ft curve: each is within 0.0001 ft of its neighbour's line, the run is not straight.
    for (int i = 0; i < 40; ++i) {
      const double a = 2e-5 * i, b = 2e-5 * (i + 1);
      put(t, 1e5 * std::sin(a), 1e3 - 2e5 * std::pow(std::sin(a / 2), 2), 0, 1e5 * std::sin(b), 1e3 - 2e5 * std::pow(std::sin(b / 2), 2), 0);
    }
    t.st.drawing.pushCircle({0, 0, 100, 50});
    t.st.drawing.userCircleAttrs.push_back({});
    t.Draw({'A', false, {0, 0, 50, 1, 2}, {}});               // on the circle in plan, 100 ft below it
    t.Draw({'A', false, {9000, 0, 5000, 1, 0.5}, {}});
    t.Draw({'A', false, {9000, 0, 5000, 1.00005, 0.5}, {}});  // a quarter of a foot further round
    t.Draw({'A', false, {9000, 0, 5000, 1.1, 0.3}, {}});      // the same middle, both ends short
    const auto lines = t.st.drawing.userLinesFlat;
    ExecuteOverkill(t.st, t.log);
    // The curve's chords may be paired where two are one line to 0.0001 ft; the curve itself must stay.
    REQUIRE(t.st.drawing.lineCount() >= 4);
    for (size_t i = 0; i < 24; ++i) CHECK(t.st.drawing.userLinesFlat[i] == lines[i]);
    double worst = 0.0;
    for (size_t i = 4; i < t.st.drawing.lineCount(); ++i) {
      const CadLineRecord l = t.st.drawing.line(i);
      const double x = (l.x0 + l.x1) / 2, y = (l.y0 + l.y1) / 2;
      worst = std::max(worst, std::fabs(y - (1e3 - x * x / 2e5)));
    }
    CHECK(worst < 2.1e-4);
    CHECK(t.st.drawing.userArcs.size() == 4);
    CHECK(t.st.drawing.circleCount() == 1);
  }
  SECTION("of lines as long as each other, the first drawn is kept") {
    // Each is 0.00008 ft longer than the one before and the tolerance is 0.0001 ft, so only the longest two tie.
    for (const int n : {2, 3, 30, 31, 32, 33, 64, 65, 500, 501})
      for (const bool longestFirst : {false, true}) {
        Table t(false, 0, 0);
        for (int i = 0; i < n; ++i) {
          const int size = longestFirst ? n - 1 - i : i;
          put(t, 0, 0, 0, 100 + 8e-5 * size, 0, 0);
          t.st.drawing.userLineAttrs.back().layer = std::to_string(size);
        }
        ExecuteOverkill(t.st, t.log);
        INFO(n << (longestFirst ? " lines, longest first" : " lines, shortest first"));
        REQUIRE(t.st.drawing.lineCount() == 1);
        const int kept = longestFirst ? n - 1 : n - 2;
        CHECK(t.st.drawing.userLineAttrs.at(0).layer == std::to_string(kept));
        CHECK(std::fabs(t.st.drawing.line(0).x1 - (100 + 8e-5 * kept)) < 1e-9);
      }
  }
  SECTION("doubles and overlaps go, and the ends that are left are ends that were drawn") {
    Dice dice;
    Tally tally("OVERKILL");
    for (int round = 0; round < 40; ++round) {
      Table t(false, 0, 0);
      // One line from its two ends, cut at typed-looking places along it, some pieces twice or overlapping.
      const double x = 2103000 + dice.Roll(900000) / 1000.0, y = 13402000 + dice.Roll(900000) / 1000.0, z = dice.Roll(50000) / 1000.0;
      const double dx = (dice.Roll(800) - 400) / 8.0, dy = 30 + dice.Roll(400) / 8.0, dz = (dice.Roll(40) - 20) / 8.0;
      const auto part = [&](int from, int to) {
        if (dice.Roll(2)) std::swap(from, to);
        put(t, x + dx * from, y + dy * from, z + dz * from, x + dx * to, y + dy * to, z + dz * to);
      };
      std::vector<std::pair<int, int>> spans = {{0, 3}, {3, 4}, {4, 8}, {2, 5}, {4, 8}, {7, 11}, {11, 12}, {13, 16}};  // a gap at 12-13
      for (size_t i = spans.size(); i > 1; --i) std::swap(spans[i - 1], spans[static_cast<size_t>(dice.Roll(static_cast<int>(i)))]);
      for (const auto& s : spans) part(s.first, s.second);
      ExecuteOverkill(t.st, t.log);
      tally.Off(std::fabs(static_cast<double>(t.st.drawing.lineCount()) - 2.0), 0.0, "round " + std::to_string(round) + ", lines left");
      if (t.st.drawing.lineCount() != 2) continue;
      for (size_t i = 0; i < 2; ++i) {
        CadLineRecord l = t.st.drawing.line(i);
        if (l.y0 > l.y1) std::swap(l.x0, l.x1), std::swap(l.y0, l.y1), std::swap(l.z0, l.z1);
        const int from = l.y0 < y + dy * 6 ? 0 : 13, to = from ? 16 : 12;
        for (const double off : {l.x0 - (x + dx * from), l.y0 - (y + dy * from), l.z0 - (z + dz * from), l.x1 - (x + dx * to),
                                 l.y1 - (y + dy * to), l.z1 - (z + dz * to)})
          tally.Off(std::fabs(off), 0.0, "round " + std::to_string(round));
      }
    }
    tally.Finish(500);
  }
  SECTION("a short steep line through a level one is not a double") {
    Table t(false, 0, 0);
    put(t, 0, 0, 0, 100, 0, 0);
    put(t, 40, 0, -1, 60, 0, 1);  // over the level line in plan, touching it only at 50,0
    const auto lines = t.st.drawing.userLinesFlat;
    ExecuteOverkill(t.st, t.log);
    CHECK(t.st.drawing.userLinesFlat == lines);
  }
  SECTION("the same arc drawn the other way is a double") {
    Table t(false, 0, 0);
    t.Draw({'A', false, {9000, 0, 5000, 1, 0.5}, {}});
    t.Draw({'A', false, {9000, 0, 5000, 1, 0.5}, {}}, true);
    ExecuteOverkill(t.st, t.log);
    CHECK(t.st.drawing.userArcs.size() == 1);
  }
}

TEST_CASE("STRETCH refits an arc through its moved end", "[handmath][trims][issue1908]") {
  REQUIRE(TheJoinKey().arcs.size() == 60);
  for (const double far : {0.0, 1.0}) {
    const double e = far * 2103403.776, n = far * 13402957.25;
    Tally tally(far ? "STRETCH, far from the origin" : "STRETCH");
    int number = 0;
    for (const Stretched& s : TheJoinKey().arcs)
      for (const bool backwards : {false, true}) {
        Table t(false, e, n);
        t.Draw({'A', false, {s.cx, s.cy, s.r, s.start, s.sweep}, {}}, backwards);
        const double a = s.start + s.sweep * s.end, x = s.cx + s.r * std::cos(a) + e, y = s.cy + s.r * std::sin(a) + n;
        t.st.selection = {{SelectedEntity::Type::Arc, 0}};
        ApplyStretchToSelection(t.st, s.dx, s.dy, 0.0, x - 0.5, x + 0.5, y - 0.5, y + 0.5, false, t.log);
        Shape want{'A', false, {}, {}};
        for (int k = 0; k < 3; ++k) {
          const double q = s.from + s.turn * k / 2;
          want.v.insert(want.v.end(), {s.x + s.radius * std::cos(q), s.y + s.radius * std::sin(q)});
        }
        Compare(tally, t.All(), {want}, far ? 5e-8 : 1e-9, "arc " + std::to_string(number / 2));
        tally.Off(std::fabs(t.st.drawing.userArcs[0].r - s.radius), far ? 2e-8 : 1e-9, "arc " + std::to_string(number / 2) + ", radius");
        ++number;
      }
    tally.Finish(300);
  }
}

TEST_CASE("STRETCH keeps the height of the arcs in a polyline or feature line", "[handmath][trims][issue1908]") {
  struct Corner { long long x, y, bulge; };
  struct After { double x, y, bulge; };
  struct Path { bool closed; size_t moved; long long dx, dy; std::vector<Corner> corners; std::vector<After> after; };
  std::vector<Path> key;
#define STRETCH_PATH(closed, moved, dx, dy, ...) key.push_back({(closed) != 0, moved, dx, dy, {__VA_ARGS__}, {}});
#define STRETCHED_PATH(...) key.back().after = {__VA_ARGS__};
#include "HandMathStretches.inc"
#undef STRETCH_PATH
#undef STRETCHED_PATH
  REQUIRE(key.size() == 80);
  double worst = 0.0, worstBulge = 0.0;
  for (const bool far : {false, true})
    for (const Path& p : key) {
      const double e = far ? 2103403.776 : 0.0, n = far ? 13402957.25 : 0.0;
      AppCommandState st;
      std::vector<std::string> log;
      DrawingContent& d = st.drawing;
      d.userPolylineOffsets = {0, static_cast<int>(p.corners.size())};
      d.userPolylineClosed = {static_cast<std::uint8_t>(p.closed)};
      d.userPolylineAttrs = {{}};
      for (const Corner& c : p.corners) {
        d.pushVertex({c.x / 1000.0 + e, c.y / 1000.0 + n, 0.0});
        d.userPolylineVertsBulge.push_back(c.bulge / 1e6);
        d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
      }
      const CadPolyVertex at = d.vertex(p.moved);
      st.selection = {{SelectedEntity::Type::Polyline, 0}};
      ApplyStretchToSelection(st, p.dx / 1000.0, p.dy / 1000.0, 0.0, at.x - 5, at.x + 5, at.y - 5, at.y + 5, false, log);
      REQUIRE(d.vertexCount() == p.after.size());
      for (size_t k = 0; k < p.after.size(); ++k) {
        worst = std::max(worst, std::hypot(d.vertex(k).x - e - p.after[k].x, d.vertex(k).y - n - p.after[k].y));
        if (p.closed || k + 1 < p.after.size()) worstBulge = std::max(worstBulge, std::fabs(d.userPolylineVertsBulge[k] - p.after[k].bulge));
      }
      // A feature line drawn on the same corners goes the same way.
      AppCommandState line;
      DrawingContent& f = line.drawing;
      f.featureLineOffsets = {0, static_cast<int>(p.corners.size())};
      f.featureLineClosed = {static_cast<std::uint8_t>(p.closed)};
      f.featureLineAttrs = {{}};
      f.featureLineInfo.resize(1);
      for (const Corner& c : p.corners) {
        f.featureLineVerts.insert(f.featureLineVerts.end(), {c.x / 1000.0 + e, c.y / 1000.0 + n, 0.0});
        f.featureLineElevPt.push_back(0);
        f.featureLineInfo[0].segmentBulges.push_back(c.bulge / 1e6);
      }
      line.selection = {{SelectedEntity::Type::FeatureLine, 0}};
      ApplyStretchToSelection(line, p.dx / 1000.0, p.dy / 1000.0, 0.0, at.x - 5, at.x + 5, at.y - 5, at.y + 5, false, log);
      for (size_t k = 0; k < p.after.size(); ++k) {
        worst = std::max(worst, std::hypot(f.featureLineVerts[k * 3] - e - p.after[k].x, f.featureLineVerts[k * 3 + 1] - n - p.after[k].y));
        if (p.closed || k + 1 < p.after.size())
          worstBulge = std::max(worstBulge, std::fabs(f.featureLineInfo[0].bulgeAt(k) - p.after[k].bulge));
      }
    }
  CHECK(worst < 1e-8);
  CHECK(worstBulge < 1e-9);
}
