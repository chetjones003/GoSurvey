// Issue #1908: MOVE, COPY, ROTATE, SCALE, MIRROR, ARRAY, ALIGN and OFFSET must put every object where hand math puts it.
// The answers come from HandMathEdits.py (60-digit decimals); HandMathEdits.ps1 confirms them another way.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "PaperSpace.hpp"
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Geometry/spline.hpp>

namespace {

struct Spot {
  int copy, thing;
  char kind;
  double x, y;
};
struct Edit {
  std::string name;
  double e, n;
  int copies;
  std::vector<std::string> typed;
  std::vector<Spot> spots;
};
struct Corner {
  double x, y, size;
};
struct Path {
  bool closed;
  double d;
  std::vector<Corner> corners, moved;
};
struct Oval {
  double cx, cy, ax, ay, ratio, d;
  std::vector<std::pair<double, double>> rim;
};

struct Key {
  std::vector<Edit> edits;
  std::vector<Path> paths;
  std::vector<Oval> ovals;
  Key() {
#define NUM(x) std::strtod(#x, nullptr)
#define EDIT(name, e, n, copies) edits.push_back({name, e / 1000.0, n / 1000.0, copies, {}, {}});
#define TYPE(text) edits.back().typed.push_back(text);
#define SPOT(copy, thing, kind, x, y) edits.back().spots.push_back({copy, thing, kind, NUM(x), NUM(y)});
#define PATH(closed, d) paths.push_back({closed, d / 1000.0, {}, {}});
#define CORNER(x, y, size) paths.back().corners.push_back({x / 1000.0, y / 1000.0, size / 1000000.0});
#define MOVED(x, y, size) paths.back().moved.push_back({NUM(x), NUM(y), NUM(size)});
#define OVAL(e, n, ax, ay, ratio, d) ovals.push_back({e / 1000.0, n / 1000.0, ax / 1000.0, ay / 1000.0, ratio / 1000000.0, d / 1000.0, {}});
#define RIM(x, y) ovals.back().rim.push_back({NUM(x), NUM(y)});
#include "HandMathEdits.inc"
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

/// A coordinate 13 million feet out is only known to about 2e-9 as stored; three edits' worth of that.
constexpr double kSpot = 2e-8;

void Cmd(AppCommandState& st, std::vector<std::string>& log, const std::string& text) {
  char buf[256];
  std::snprintf(buf, sizeof(buf), "%s", text.c_str());
  ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
}

void AddPolyline(std::vector<double>* verts, std::vector<double>* sizes, std::vector<int>* offsets, std::vector<uint8_t>* closed,
                 std::vector<EntityAttributes>* attrs, const std::vector<Corner>& corners, bool isClosed) {
  if (offsets->empty()) offsets->push_back(0);
  for (const Corner& c : corners) {
    verts->insert(verts->end(), {c.x, c.y, 0.0});
    sizes->push_back(c.size);
  }
  offsets->push_back(static_cast<int>(verts->size() / 3));
  closed->push_back(isClosed ? 1 : 0);
  attrs->push_back({});
}

/// The same line, two arcs, circle, ellipse, polyline and survey point the key starts from (see the lists at its top).
void DrawCast(AppCommandState& st, double e, double n) {
  st.documents.resize(2);
  st.activeDrawingIdx = 1;
  auto& d = st.drawing;
  d.pushLine({e + 12.345, n + 67.891, 0.0, e + 312.5, n - 44.125, 0.0});
  d.userLineAttrs.push_back({});
  for (const auto& a : {CadArc{e + 100.5, n + 200.25, 75.125, 0.7, 2.1}, CadArc{e - 60.25, n + 33.125, 410.0, 5.9, -4.0}}) {
    d.userArcs.push_back(a);
    d.userArcAttrs.push_back({});
  }
  d.pushCircle({e + 210.125, n - 90.375, 0.0, 48.75});
  d.userCircleNormals.insert(d.userCircleNormals.end(), {0.0, 0.0, 1.0});
  d.userCircleAttrs.push_back({});
  CadEllipse oval;
  oval.cx = e - 150.25, oval.cy = n - 120.5, oval.majVx = 60.5, oval.majVy = 25.25, oval.ratio = 0.4;
  d.userEllipses.push_back(oval);
  d.userEllAttrs.push_back({});
  AddPolyline(&d.userPolylineVerts, &d.userPolylineVertsBulge, &d.userPolylineOffsets, &d.userPolylineClosed, &d.userPolylineAttrs,
              {{e, n, 0.25}, {e + 150, n + 25, 0}, {e + 140, n + 160, -0.414214}, {e + 20, n + 140, 1.2}, {e - 30, n + 60, 0}}, true);
  for (int i = 0; i < 5; ++i) d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
  SurveyPoint shot;
  shot.id = 1, shot.easting = e + 77.777, shot.northing = n + 88.888;
  d.surveyPoints.push_back(shot);
}

/// How far \p s is from the object it belongs to: from its nearer end or centre for 'E', from the curve itself for 'O'.
double Off(const AppCommandState& st, Spot s) {
  const auto& d = st.drawing;
  s.x -= d.worldDocumentOriginX, s.y -= d.worldDocumentOriginY;  // typing a far-off coordinate moves the drawing's origin
  const auto away = [&](double x, double y) { return std::hypot(x - s.x, y - s.y); };
  const size_t copy = static_cast<size_t>(s.copy);
  if (s.thing == 0) {
    if (copy >= d.lineCount()) return HUGE_VAL;
    const CadLineRecord l = d.line(copy);
    return std::min(away(l.x0, l.y0), away(l.x1, l.y1));
  }
  if (s.thing <= 2) {
    const size_t i = copy * 2 + static_cast<size_t>(s.thing - 1);
    if (i >= d.userArcs.size()) return HUGE_VAL;
    const CadArc& a = d.userArcs[i];
    const auto end = [&](double t) { return away(a.cx + a.r * std::cos(t), a.cy + a.r * std::sin(t)); };
    const double ends = std::min(end(a.startRad), end(a.startRad + a.sweepRad));
    if (s.kind == 'E') return ends;
    double past = std::fmod((a.sweepRad > 0 ? 1 : -1) * (std::atan2(s.y - a.cy, s.x - a.cx) - a.startRad), 6.283185307179586);
    if (past < 0) past += 6.283185307179586;
    return past <= std::fabs(a.sweepRad) ? std::fabs(away(a.cx, a.cy) - a.r) : ends;
  }
  if (s.thing == 3) {
    if (copy >= d.circleCount()) return HUGE_VAL;
    const CadCircleRecord c = d.circle(copy);
    return std::fabs(away(c.cx, c.cy) - (s.kind == 'E' ? 0.0 : c.r));
  }
  if (s.thing == 4) {
    if (copy >= d.userEllipses.size()) return HUGE_VAL;
    const CadEllipse& e = d.userEllipses[copy];
    if (s.kind == 'E') return away(e.cx, e.cy);
    const double a = std::hypot(e.majVx, e.majVy), dx = s.x - e.cx, dy = s.y - e.cy;
    const double u = (dx * e.majVx + dy * e.majVy) / a / a, v = (dy * e.majVx - dx * e.majVy) / a / a / e.ratio;
    return std::fabs(std::hypot(u, v) - 1.0) * a;
  }
  if (s.thing == 5) {
    if (copy + 1 >= d.userPolylineOffsets.size()) return HUGE_VAL;
    const size_t v0 = static_cast<size_t>(d.userPolylineOffsets[copy]), v1 = static_cast<size_t>(d.userPolylineOffsets[copy + 1]);
    double best = HUGE_VAL;
    for (size_t v = v0; v < v1; ++v) {
      const CadPolyVertex a = d.vertex(v), b = d.vertex(v + 1 < v1 ? v + 1 : v0);
      const BulgePoint q = s.kind == 'E' ? BulgePoint{a.x, a.y, 0.0}
                                         : ClosestPointOnBulgeSegment(a.x, a.y, b.x, b.y, d.userPolylineVertsBulge[v], s.x, s.y);
      best = std::min(best, away(q.x, q.y));
    }
    return best;
  }
  if (copy >= d.surveyPoints.size()) return HUGE_VAL;
  return away(d.surveyPoints[copy].easting, d.surveyPoints[copy].northing);
}

struct Paths {
  std::vector<Corner> corners;
  bool closed = false;
};
Paths LastPolyline(AppCommandState& st, bool paper) {
  const auto& L = st.drawing.paperLayouts;
  const std::vector<double>& verts = paper ? L[0].paperPolyVerts : st.drawing.userPolylineVerts;
  const std::vector<double>& sizes = paper ? L[0].paperPolyVertsBulge : st.drawing.userPolylineVertsBulge;
  const std::vector<int>& offsets = paper ? L[0].paperPolyOffsets : st.drawing.userPolylineOffsets;
  Paths out;
  if (offsets.size() < 3) return out;
  for (size_t v = static_cast<size_t>(offsets[offsets.size() - 2]); v < static_cast<size_t>(offsets.back()); ++v)
    out.corners.push_back({verts[v * 3], verts[v * 3 + 1], v < sizes.size() ? sizes[v] : 0.0});
  out.closed = (paper ? L[0].paperPolyClosed : st.drawing.userPolylineClosed).back() != 0;
  return out;
}

double FromPath(const std::vector<Corner>& p, bool closed, double x, double y) {
  double best = HUGE_VAL;
  for (size_t i = 0; i + (closed ? 0 : 1) < p.size(); ++i) {
    const Corner &a = p[i], &b = p[(i + 1) % p.size()];
    const BulgePoint q = ClosestPointOnBulgeSegment(a.x, a.y, b.x, b.y, a.size, x, y);
    best = std::min(best, std::hypot(q.x - x, q.y - y));
  }
  return best;
}

std::string Num(double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.6f", v);
  return buf;
}

}  // namespace

TEST_CASE("Moving, turning, scaling, mirroring, arraying and aligning match hand math", "[handmath][edits][issue1908]") {
  std::vector<Tally> tallies;
  for (const Edit& edit : TheKey().edits) {
    const bool align = edit.name.rfind("ALIGN", 0) == 0;
    auto tally = std::find_if(tallies.begin(), tallies.end(), [&](const Tally& t) { return t.name == edit.name; });
    if (tally == tallies.end()) tally = tallies.insert(tallies.end(), Tally(edit.name));
    AppCommandState st;
    std::vector<std::string> log;
    DrawCast(st, edit.e, edit.n);
    using T = SelectedEntity::Type;
    for (const auto& [type, index] : std::vector<std::pair<T, int>>{{T::LineSeg, 0}, {T::Arc, 0}, {T::Arc, 1}, {T::Circle, 0}, {T::Ellipse, 0}, {T::Polyline, 0}})
      st.selection.push_back({type, index});
    st.selectedSurveyPointIndices = {0};
    Cmd(st, log, align ? "ALIGN" : edit.name);
    std::string typed;
    for (const std::string& line : edit.typed) {
      Cmd(st, log, line);
      typed += " " + line;
    }
    if (align) {
      Cmd(st, log, "");
      ApplyAlignCommand(st, log, edit.name == "ALIGN");
    }
    ApplyCopySurveyDuplicateModalResult(st, true, log);  // "how should the copied points be numbered?": as set
    for (const Spot& s : edit.spots) {
      if (s.thing == 6 && edit.name == "ARRAY" && s.copy > 0) continue;  // ARRAY says it leaves survey points out
      tally->Near(Off(st, s), 0.0, kSpot, edit.name + typed + " copy " + std::to_string(s.copy) + " object " + std::to_string(s.thing) + " " + s.kind);
    }
    CHECK(st.drawing.lineCount() == static_cast<size_t>(edit.copies));
    CHECK(st.drawing.userPolylineVertsBulge.size() == static_cast<size_t>(edit.copies) * 5);
  }
  CHECK(tallies.size() == 8);
  for (const Tally& t : tallies) t.Finish(90);
}

TEST_CASE("ALIGN reports the turn, size and shift hand math gives", "[handmath][edits][issue1908]") {
  AppCommandState st;
  std::vector<std::string> log;
  DrawCast(st, 0.0, 0.0);
  st.drawing.worldDocumentOriginX = 2000000.0, st.drawing.worldDocumentOriginY = 13000000.0;
  // A 3-4-5 course turned a quarter turn clockwise at twice the size.
  for (const char* line : {"ALIGN", "", "2000100,13000100", "2000130,13000140", "2000130,13000140", "2000210,13000080"}) Cmd(st, log, line);
  Cmd(st, log, "");
  REQUIRE(st.alignLastResult.valid);
  CHECK(std::fabs(st.alignLastResult.scale - 2.0) < 1e-12);
  CHECK(std::fabs(st.alignLastResult.rotationCwNorthDeg - 90.0) < 1e-10);
  // x' = 2y + e and y' = -2x + n, between the coordinates as typed.
  CHECK(std::fabs(st.alignLastResult.worldTx - (2000130.0 - 2.0 * 13000100.0)) < 1e-6);
  CHECK(std::fabs(st.alignLastResult.worldTy - (13000140.0 + 2.0 * 2000100.0)) < 1e-6);
  ApplyAlignCommand(st, log, true);
  REQUIRE_FALSE(st.surveyReportTabs.empty());
  const std::string& report = st.surveyReportTabs.back().second;
  CHECK(report.find("2000100.0000    13000100.0000") != std::string::npos);
  CHECK(report.find("90\xC2\xB0") != std::string::npos);
  // No turn reads as none.
  for (const char* line : {"ALIGN", "", "2000100,13000100", "2000200,13000100", "2000300,13000500", "2000400,13000500"}) Cmd(st, log, line);
  Cmd(st, log, "");
  CHECK(st.alignLastResult.rotationCwNorthDeg == 0.0);
}

TEST_CASE("ALIGN waits for the last destination and refuses a fit that has no size", "[handmath][edits][issue1908]") {
  AppCommandState st;
  std::vector<std::string> log;
  DrawCast(st, 0.0, 0.0);
  for (const char* line : {"ALIGN", "", "0,0", "10,10", "100,0", ""}) Cmd(st, log, line);
  CHECK_FALSE(st.showAlignResultsWindow);
  Cmd(st, log, "110,10");
  Cmd(st, log, "");
  CHECK(st.showAlignResultsWindow);
  CHECK(std::fabs(st.alignLastResult.scale - 1.0) < 1e-15);
  AppCommandState flat;
  DrawCast(flat, 0.0, 0.0);
  for (const char* line : {"ALIGN", "", "0,0", "10,10", "100,0", "10,10", ""}) Cmd(flat, log, line);
  CHECK_FALSE(flat.alignLastResult.valid);
}

TEST_CASE("OFFSET keeps every arc and corner of a polyline at the hand-math distance", "[handmath][edits][issue1908]") {
  for (const bool paper : {false, true}) {
    Tally corners("corners"), sizes("arc sizes"), apart("distance from the original");
    size_t number = 0;
    for (const Path& path : TheKey().paths) {
      const std::string what = "path " + std::to_string(number++) + " by " + Num(path.d);
      AppCommandState st;
      std::vector<std::string> log;
      st.documents.resize(2);
      st.activeDrawingIdx = 1;
      if (paper) {
        st.drawing.paperLayouts.resize(1);
        st.activeSpaceIndex = 0;
        PaperLayout& L = st.drawing.paperLayouts[0];
        AddPolyline(&L.paperPolyVerts, &L.paperPolyVertsBulge, &L.paperPolyOffsets, &L.paperPolyClosed, &L.paperPolyAttrs, path.corners, path.closed);
      } else {
        auto& d = st.drawing;
        AddPolyline(&d.userPolylineVerts, &d.userPolylineVertsBulge, &d.userPolylineOffsets, &d.userPolylineClosed, &d.userPolylineAttrs, path.corners, path.closed);
      }
      // Pick the first segment's middle, then a spot just to the side the key moved it.
      const Corner &a = path.corners[0], &b = path.corners[1];
      const BulgePoint mid = PointOnBulgeSegment(a.x, a.y, b.x, b.y, a.size, 0.5);
      const double chord = std::hypot(b.x - a.x, b.y - a.y), side = path.d > 0 ? 0.01 : -0.01;
      Cmd(st, log, "OFFSET");
      Cmd(st, log, Num(std::fabs(path.d)));
      SubmitViewportPick(st, mid.x, mid.y, log);
      SubmitViewportPick(st, mid.x - (b.y - a.y) / chord * side, mid.y + (b.x - a.x) / chord * side, log);
      const Paths got = LastPolyline(st, paper);
      corners.Near(static_cast<double>(got.corners.size()), static_cast<double>(path.moved.size()), 0.0, what + ": how many corners");
      if (got.corners.size() != path.moved.size()) continue;
      corners.Near(got.closed, path.closed, 0.0, what + ": closed");
      for (size_t i = 0; i < got.corners.size(); ++i) {
        const Corner &g = got.corners[i], &w = path.moved[i];
        // Where two pieces run almost into each other the crossing slides along both, so the corner itself is looser;
        // the distance check below is not.
        corners.Near(std::hypot(g.x - w.x, g.y - w.y), 0.0, 1e-6, what + ": corner " + std::to_string(i));
        sizes.Near(g.size, w.size, 1e-7, what + ": arc " + std::to_string(i));
        if (i + 1 == got.corners.size() && !got.closed) break;
        const Corner& next = got.corners[(i + 1) % got.corners.size()];
        const BulgePoint q = PointOnBulgeSegment(g.x, g.y, next.x, next.y, g.size, 0.5);
        const double from = FromPath(path.corners, path.closed, q.x, q.y);
        double nearest = HUGE_VAL;
        for (const Corner& c : path.corners) nearest = std::min(nearest, std::hypot(c.x - q.x, c.y - q.y));
        // A long pointed corner reaches past the end of the original, so there it is farther away, never nearer.
        apart.Near(from > std::fabs(path.d) && nearest <= from + 1e-9 ? std::fabs(path.d) : from, std::fabs(path.d), kSpot,
                   what + ": middle of piece " + std::to_string(i));
      }
    }
    corners.Finish(3000);
    sizes.Finish(3000);
    apart.Finish(3000);
  }
}

TEST_CASE("OFFSET of an ellipse is the typed distance away all the way round", "[handmath][edits][issue1908]") {
  for (const bool paper : {false, true}) {
    Tally rim("rim");
    for (const Oval& o : TheKey().ovals) {
      AppCommandState st;
      std::vector<std::string> log;
      st.documents.resize(2);
      st.activeDrawingIdx = 1;
      CadEllipse e;
      e.cx = o.cx, e.cy = o.cy, e.majVx = o.ax, e.majVy = o.ay, e.ratio = o.ratio;
      if (paper) {
        st.drawing.paperLayouts.resize(1);
        st.activeSpaceIndex = 0;
        st.drawing.paperLayouts[0].paperEllipses.push_back(e);
        st.drawing.paperLayouts[0].paperEllAttrs.push_back({});
      } else {
        st.drawing.userEllipses.push_back(e);
        st.drawing.userEllAttrs.push_back({});
      }
      Cmd(st, log, "OFFSET");
      Cmd(st, log, Num(std::fabs(o.d)));
      SubmitViewportPick(st, o.cx + o.ax, o.cy + o.ay, log);
      const double to = o.d > 0 ? 1.01 : 0.99;
      SubmitViewportPick(st, o.cx + o.ax * to, o.cy + o.ay * to, log);
      const auto& made = paper ? st.drawing.paperLayouts[0].paperSplines : st.drawing.cadSplines;
      rim.Near(static_cast<double>(made.size()), 1.0, 0.0, "a curve was drawn");
      if (made.size() != 1) continue;
      for (const auto& [x, y] : o.rim) {
        double t = 0.0, away = HUGE_VAL;
        spline::Vec3 at;
        spline::ClosestPoint(made[0], {x, y, 0.0}, &t, &at, &away);
        rim.Near(away, 0.0, 2e-6, "ellipse by " + Num(o.d));
      }
    }
    rim.Finish(200);
  }
}

TEST_CASE("OFFSET refuses a distance the shape cannot take", "[handmath][edits][issue1908]") {
  const auto run = [](const std::vector<Corner>& corners, bool closed, const char* distance, double x, double y) {
    AppCommandState st;
    std::vector<std::string> log;
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    auto& d = st.drawing;
    AddPolyline(&d.userPolylineVerts, &d.userPolylineVertsBulge, &d.userPolylineOffsets, &d.userPolylineClosed, &d.userPolylineAttrs, corners, closed);
    Cmd(st, log, "OFFSET");
    Cmd(st, log, distance);
    SubmitViewportPick(st, (corners[0].x + corners[1].x) / 2, corners[0].y, log);
    SubmitViewportPick(st, x, y, log);
    return st.drawing.userPolylineOffsets.size() - 1;
  };
  const std::vector<Corner> square = {{0, 0, 0}, {100, 0, 0}, {100, 100, 0}, {0, 100, 0}};
  CHECK(run(square, true, "49.99", 50, 1) == 2);
  CHECK(run(square, true, "50", 50, 1) == 1);
  CHECK(run(square, true, "60", 50, 1) == 1);
  CHECK(run(square, true, "60", 50, -1) == 2);
  const std::vector<Corner> curb = {{0, 0, 0}, {100, 0, 0.4142135623730951}, {125, 25, 0}, {125, 200, 0}};
  CHECK(run(curb, false, "24.9", 50, 1) == 2);
  CHECK(run(curb, false, "25", 50, 1) == 1);
  // A pick beyond a sharp corner is on its outside, whichever of the two lines it is nearer to.
  const std::vector<Corner> sharp = {{0, 0, 0}, {100, 0, 0}, {0, 5, 0}};
  for (const double y : {0.2, -0.25, -1.0}) {
    AppCommandState st;
    std::vector<std::string> log;
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    auto& d = st.drawing;
    AddPolyline(&d.userPolylineVerts, &d.userPolylineVertsBulge, &d.userPolylineOffsets, &d.userPolylineClosed, &d.userPolylineAttrs, sharp, false);
    Cmd(st, log, "OFFSET");
    Cmd(st, log, "1");
    SubmitViewportPick(st, 50, 0, log);
    SubmitViewportPick(st, 110, y, log);  // inside of the first line, outside of both, inside of the second
    REQUIRE(d.userPolylineOffsets.size() == 3);
    CHECK(std::fabs(d.vertex(3).y + 1.0) < 1e-12);
  }
}

TEST_CASE("Typed numbers and angles are read whole or refused, never cut short", "[handmath][edits][issue1908]") {
  // A line due east from 0,0 turned clockwise by what is typed: its azimuth is 90 degrees plus that.
  const auto turned = [](const std::string& typed) {
    AppCommandState st;
    std::vector<std::string> log;
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    st.drawing.pushLine({0, 0, 0, 100, 0, 0});
    st.drawing.userLineAttrs.push_back({});
    st.selection.push_back({SelectedEntity::Type::LineSeg, 0});
    for (const std::string& line : {std::string("ROTATE"), std::string("0,0"), typed}) Cmd(st, log, line);
    const CadLineRecord l = st.drawing.line(0);
    return -std::atan2(l.y1, l.x1) * 180.0 / 3.14159265358979323846;
  };
  const double exact = 12.0 + 34.0 / 60.0 + 56.7 / 3600.0;
  for (const char* typed : {"12d34m56.7s", "12d34'56.7\"", "12\xC2\xB0" "34'56.7\"", "12-34-56.7", "12 34 56.7", "12:34:56.7", "12D34M56.7S",
                            "12\xC2\xB0 34\xE2\x80\xB2 56.7\xE2\x80\xB3"}) {
    INFO(typed);
    CHECK(std::fabs(turned(typed) - exact) < 1e-12);
    CHECK(std::fabs(turned("-" + std::string(typed)) + exact) < 1e-12);
  }
  CHECK(std::fabs(turned("12d30") - 12.5) < 1e-12);
  CHECK(std::fabs(turned("12-30") - 12.5) < 1e-12);
  CHECK(std::fabs(turned("12.5\xC2\xB0") - 12.5) < 1e-12);
  for (const char* refused : {"12-34-56-7", "12d60m00s", "12d5s", "12.5d30", "12x", "12-", "d", "12d34m56s7"}) {
    INFO(refused);
    CHECK(turned(refused) == 0.0);
  }
  {  // An angle typed at CHAMFER takes a degree sign too.
    AppCommandState st;
    std::vector<std::string> log;
    for (const char* line : {"CHAMFER", "A", "10", "30\xC2\xB0"}) Cmd(st, log, line);
    CHECK(std::fabs(st.chamferAngle - 30.0) < 1e-12);
  }
  // SCALE by a typed point is a distance, not its easting; text that is neither is refused.
  const auto scaled = [](const std::vector<std::string>& lines) {
    AppCommandState st;
    std::vector<std::string> log;
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    st.drawing.pushLine({0, 0, 0, 100, 0, 0});
    st.drawing.userLineAttrs.push_back({});
    st.selection.push_back({SelectedEntity::Type::LineSeg, 0});
    Cmd(st, log, "SCALE");
    Cmd(st, log, "0,0");
    for (const std::string& line : lines) Cmd(st, log, line);
    return st.drawing.line(0).x1;
  };
  CHECK(std::fabs(scaled({"R", "0,0", "100,0", "10,10", "40,50"}) - 50.0) < 1e-12);
  CHECK(std::fabs(scaled({"R", "0,0", "100,0", "250'"}) - 250.0) < 1e-12);
  CHECK(std::fabs(scaled({"R", "0,0", "100,0", "5'6\""}) - 5.5) < 1e-12);
  CHECK(std::fabs(scaled({"R", "0,0", "100,0", "5' 8 1/2\""}) - (5.0 + 8.5 / 12.0)) < 1e-12);
  CHECK(scaled({"R", "0,0", "100,0", "5'8\"x"}) == 100.0);
  CHECK(scaled({"2x"}) == 100.0);
  CHECK(scaled({"2"}) == 200.0);
}

TEST_CASE("ALIGN moves what was selected, whatever it is, and nothing else", "[edits][align]") {
  AppCommandState st;
  std::vector<std::string> log;
  DrawCast(st, 0.0, 0.0);
  const auto sheet = [] { PdfAttachment a; a.insertX = 100.0; a.insertY = 0.0; a.scale = 1.0; return a; };
  st.drawing.pdfAttachments.push_back(sheet());
  st.drawing.pdfAttachments.push_back(sheet());
  CadBlockRef tree;
  tree.xf.x = 100.0, tree.xf.z = 12.5;
  st.drawing.cadBlockRefs.push_back(tree);
  st.drawing.cadBlockRefAttrs.push_back({});
  const auto fit = [&] {  // a quarter turn left at twice the size: x' = -2y, y' = 2x
    for (const char* line : {"0,0", "0,0", "100,0", "0,200", ""}) Cmd(st, log, line);
    REQUIRE(st.alignLastResult.valid);
    ApplyAlignCommand(st, log, true);
  };
  st.selection = {{SelectedEntity::Type::PdfUnderlay, 0}};
  Cmd(st, log, "ALIGN");
  fit();
  CHECK(std::hypot(st.drawing.pdfAttachments[0].insertX, st.drawing.pdfAttachments[0].insertY - 200.0) < 1e-9);
  CHECK(std::fabs(st.drawing.pdfAttachments[0].scale - 2.0) < 1e-12);
  CHECK(std::fabs(st.drawing.pdfAttachments[0].rotationDeg - 90.0) < 1e-9);
  CHECK(st.drawing.pdfAttachments[1].insertX == 100.0);  // not selected
  CHECK(st.drawing.cadBlockRefs[0].xf.x == 100.0);

  st.selection.clear();
  st.selectedSurveyPointIndices.clear();
  Cmd(st, log, "ALIGN");
  Cmd(st, log, "");  // nothing picked: the whole drawing
  fit();
  CHECK(std::hypot(st.drawing.cadBlockRefs[0].xf.x, st.drawing.cadBlockRefs[0].xf.y - 200.0) < 1e-9);
  CHECK(st.drawing.cadBlockRefs[0].xf.z == 12.5);  // the fit is in plan
  CHECK(std::fabs(st.drawing.pdfAttachments[1].insertY - 200.0) < 1e-9);
}

TEST_CASE("ALIGN that changes size keeps elevations", "[edits][align]") {
  AppCommandState st;
  std::vector<std::string> log;
  DrawCast(st, 0.0, 0.0);
  brep::Problem why = brep::Problem::Ok;
  brep::Solid box;
  ucs::Ucs frame;
  frame.origin = {50.0, 0.0, 300.0};
  REQUIRE(brep::MakeBox(frame, 4.0, 2.0, 2.0, &box, &why));
  st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(box));
  st.drawing.cadSolidAttrs.push_back({});
  auto cloud = std::make_shared<CadPointCloud>();
  cloud->pointsXyz = {10.0, 0.0, 410.0, 20.0, 0.0, 400.0};
  st.drawing.cadPointClouds.push_back(cloud);
  st.drawing.cadPointCloudAttrs.push_back({});
  Cmd(st, log, "ALIGN");
  for (const char* line : {"", "0,0", "0,0", "100,0", "200,0", ""}) Cmd(st, log, line);  // twice the size
  REQUIRE(st.alignLastResult.valid);
  ApplyAlignCommand(st, log, true);
  const auto bounds = GoSurvey::Document::SolidBounds(st.drawing, 0);
  CHECK(std::fabs(bounds.min.z - 300.0) < 1e-9);  // still standing where it stood, twice as tall
  CHECK(std::fabs(bounds.max.z - 304.0) < 1e-9);
  CHECK(std::fabs(bounds.min.x - 96.0) < 1e-9);
  CHECK(std::fabs(st.drawing.cadPointClouds[0]->pointsXyz[5] - 400.0) < 1e-9);
  CHECK(std::fabs(st.drawing.cadPointClouds[0]->pointsXyz[3] - 40.0) < 1e-9);
}
