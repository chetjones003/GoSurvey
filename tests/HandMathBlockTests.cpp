// Issue #1908: what a block places, and what EXPLODE leaves of it, must be where and what hand math says.
// The answers come from HandMathBlocks.py (60-digit decimals), which also compares them with what AutoCAD 2025 left.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "CadBlocks.hpp"
#include "CadCommands.hpp"
#include "CadPropertyEdit.hpp"
#include "DwgIo.hpp"
#include "DxfIo.hpp"
#include "HandMath.hpp"
#include "HandMathJob.hpp"
#include "HandMathShapes.hpp"
#include <GoSurvey/Document/cadblockentities.hpp>

namespace {

using handmath::Tally;
using handmath::Typed;
using ray3d::Vec3;

struct Typing {
  long long e, n, z, sx, sy, sz;
  const char* cw;
  int ry, rx;
};
struct Line {
  Vec3 a, b;
};
struct Curve {
  bool whole, round;
  Vec3 centre;
  double major, minor;
  Vec3 from, to, between;
  double length, area;
};
struct Path {
  bool closed;
  double length, area;
  std::vector<Vec3> corners;
};
struct Case {
  long long e, n, z;
  Typing outer;
  std::vector<Typing> inner;
  std::string then;  ///< The command given to the insert afterwards.
  double reach;      ///< How many times over that command magnifies the last digit of a typed 13,400,000.
  std::vector<Line> lines;
  std::vector<Curve> curves;
  std::vector<Path> paths;
};

const std::vector<Case>& TheKey() {
  static const std::vector<Case> key = [] {
    std::vector<Case> k;
    // A mirror line is only as straight as its ends are typed; an insert many of its lengths away swings that much more.
    const auto ReachOf = [](const Case& c, long long x, long long y, long long x1, long long y1) {
      return std::hypot(static_cast<double>(c.outer.e - x), static_cast<double>(c.outer.n - y)) / std::hypot(static_cast<double>(x1 - x), static_cast<double>(y1 - y));
    };
#define PLACED(e, n, z, x, y, h, sx, sy, sz, cw, ry, rx) k.push_back({e, n, z, {x, y, h, sx, sy, sz, #cw, ry, rx}, {}, "", 1.0, {}, {}, {}});
#define INSIDE(x, y, h, sx, sy, sz, cw, ry, rx) k.back().inner.push_back({x, y, h, sx, sy, sz, #cw, ry, rx});
#define TURNED(x, y, by) k.back().then = "ROTATESEL " + Typed(x) + ", " + Typed(y) + ", " #by;
#define SCALED(x, y, by) k.back().then = "SCALESEL " + Typed(x) + ", " + Typed(y) + ", " + Typed(by);
#define MIRRORED(x, y, x1, y1) k.back().then = "MIRRORSEL " + Typed(x) + ", " + Typed(y) + ", " + Typed(x1) + ", " + Typed(y1), k.back().reach = 1.0 + ReachOf(k.back(), x, y, x1, y1);
#define LINE(...) k.back().lines.push_back(LineOf({__VA_ARGS__}));
#define CURVE(whole, round, ...) k.back().curves.push_back(CurveOf(whole, round, {__VA_ARGS__}));
#define PATH(closed, length, area) k.back().paths.push_back({closed, length, area, {}});
#define CORNER(x, y, z) k.back().paths.back().corners.push_back({x, y, z});
    const auto LineOf = [](const std::vector<double>& v) { return Line{{v[0], v[1], v[2]}, {v[3], v[4], v[5]}}; };
    const auto CurveOf = [](bool whole, bool round, const std::vector<double>& v) {
      return Curve{whole, round, {v[0], v[1], v[2]}, v[3], v[4], {v[5], v[6], v[7]}, {v[8], v[9], v[10]}, {v[11], v[12], v[13]}, v[14], v[15]};
    };
#include "HandMathBlocks.inc"
#undef PLACED
#undef INSIDE
#undef TURNED
#undef SCALED
#undef MIRRORED
#undef LINE
#undef CURVE
#undef PATH
#undef CORNER
    return k;
  }();
  return key;
}

struct Desk {
  AppCommandState st;
  std::vector<std::string> log;

  explicit Desk(bool far) {
    if (far) {
      st.drawing.worldDocumentOriginX = 13400000.0;
      st.drawing.worldDocumentOriginY = 7100000.0;
    }
  }
  void Run(const std::string& text) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", text.c_str());
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
  }
  Vec3 Drawn(long long e, long long n, long long z) const {
    return {static_cast<double>(e) / 1000.0 - st.drawing.worldDocumentOriginX, static_cast<double>(n) / 1000.0 - st.drawing.worldDocumentOriginY,
            static_cast<double>(z) / 1000.0};
  }

  /// CONTENT in HandMathBlocks.py, or only the part of it the inner blocks have, drawn about \p at and selected.
  void Draw(const long long (&at)[3], bool part) {
    constexpr double kDeg = 3.14159265358979323846 / 180.0;
    DrawingContent& d = st.drawing;
    const auto put = [&](long long x, long long y, long long z) { return Drawn(at[0] + x, at[1] + y, at[2] + z); };
    const auto select = [&](SelectedEntity::Type type, size_t index) { st.selection.push_back({type, static_cast<int>(index)}); };
    st.selection.clear();
    const auto line = [&](const Vec3& a, const Vec3& b) {
      d.pushLine({a.x, a.y, a.z, b.x, b.y, b.z});
      d.userLineAttrs.push_back(handmath::Attrs(1));
      select(SelectedEntity::Type::LineSeg, d.lineCount() - 1);
    };
    const auto arc = [&](const Vec3& c, double r, double from, double turn) {
      CadArc a;
      a.cx = c.x, a.cy = c.y, a.z = c.z, a.r = r, a.startRad = from * kDeg, a.sweepRad = turn * kDeg;
      d.userArcs.push_back(a);
      d.userArcAttrs.push_back(handmath::Attrs(2));
      select(SelectedEntity::Type::Arc, d.userArcs.size() - 1);
    };
    const auto oval = [&](const Vec3& c, double x, double y, double ratio, double from, double turn) {
      CadEllipse a;
      a.cx = c.x, a.cy = c.y, a.z = c.z, a.majVx = x, a.majVy = y, a.ratio = ratio, a.startRad = from * kDeg, a.sweepRad = turn * kDeg;
      d.userEllipses.push_back(a);
      d.userEllAttrs.push_back(handmath::Attrs(3));
      select(SelectedEntity::Type::Ellipse, d.userEllipses.size() - 1);
    };
    struct At { long long x, y; double bulge; };
    const auto path = [&](bool closed, long long z, const std::vector<At>& corners) {
      if (d.userPolylineOffsets.empty()) d.userPolylineOffsets.push_back(0);
      for (const At& c : corners) {
        const Vec3 p = put(c.x, c.y, z);
        d.pushVertex({p.x, p.y, p.z});
        d.userPolylineVertsBulge.push_back(c.bulge);
        d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
      }
      d.userPolylineOffsets.push_back(static_cast<int>(d.vertexCount()));
      d.userPolylineClosed.push_back(closed ? 1 : 0);
      d.userPolylineAttrs.push_back(handmath::Attrs(4));
      select(SelectedEntity::Type::Polyline, d.userPolylineClosed.size() - 1);
    };
    line(put(-4250, 1375, 2500), put(7125, -3625, -1750));
    if (!part) {
      line(put(0, 0, 0), put(10000, 0, 0));
    }
    {
      const Vec3 c = put(2000, 3000, 1250);
      d.pushCircle({c.x, c.y, c.z, 5.5});
      d.userCircleAttrs.push_back(handmath::Attrs(5));
      select(SelectedEntity::Type::Circle, d.circleCount() - 1);
    }
    arc(put(-6000, 4125, 0), 3.375, 30, 200);
    if (!part) arc(put(8000, -2000, 750), 7.25, 300, -110);
    if (!part) oval(put(1000, -7000, 0), 6.0, 2.5, 0.4, 0, 360);
    oval(put(-3000, -5000, 500), -1.5, 4.0, 0.625, 40, 170);
    path(true, 0, {{0, 0, 0}, {12000, 1000, 0.414}, {11000, 9000, 0}, {5000, 11000, -0.25}, {-1000, 8000, 1.2}});
    // A hatch over that outline's corners, its lines along the block's own X.
    CadFilledRegion fill;
    fill.loopStart = {0};
    for (size_t v = d.vertexCount() - 5; v < d.vertexCount(); ++v) fill.vertsXyz.insert(fill.vertsXyz.end(), {d.vertex(v).x, d.vertex(v).y, d.vertex(v).z});
    fill.patternName = "ANSI31";
    fill.patternScale = 3.0;
    d.cadFilledRegions.push_back(fill);
    d.cadFilledRegionAttrs.push_back(handmath::Attrs(6));
    select(SelectedEntity::Type::FilledRegion, d.cadFilledRegions.size() - 1);
    if (part) return;
    path(false, 1500, {{-9000, -9000, 0}, {-2000, -11000, 0}, {3000, -8500, 0.333}, {9000, -9500, 0}});
    path(true, 0, {{20000, 0, 0}, {26000, 0, 0}, {26000, 4000, 0}, {20000, 4000, 0}});
  }

  void Block(const std::string& name, const long long (&at)[3], const char* mode) {
    Run("BLOCK " + name + ", " + Typed(at[0]) + ", " + Typed(at[1]) + ", " + mode + ", " + Typed(at[2]));
    REQUIRE(st.drawing.blockDefs.back().name == name);
  }

  void Insert(const std::string& name, const Typing& t) {
    if (t.ry != 0 || t.rx != 0) {  // only the Insert dialog asks for these
      constexpr double kDeg = 3.14159265358979323846 / 180.0;
      const Vec3 at = Drawn(t.e, t.n, t.z);
      CadBlockXform xf{at.x, at.y, at.z, t.sx / 1000.0, t.sy / 1000.0, t.sz / 1000.0, t.rx * kDeg, t.ry * kDeg, -std::atof(t.cw) * kDeg};
      REQUIRE(CadBlockPlaceInsert(st, name, xf, false, log));
      return;
    }
    const size_t before = st.drawing.cadBlockRefs.size();
    Run("INSERT " + name + ", " + Typed(t.e) + ", " + Typed(t.n) + ", " + Typed(t.sx) + ", " + Typed(t.sy) + ", " + t.cw + ", " + Typed(t.sz) +
        ", " + Typed(t.z));
    REQUIRE(st.drawing.cadBlockRefs.size() == before + 1);
  }
  void SelectInsert() {
    st.selection = {{SelectedEntity::Type::BlockRef, static_cast<int>(st.drawing.cadBlockRefs.size()) - 1}};
  }
};

double Off(const Vec3& a, const Vec3& b) { return std::max({std::fabs(a.x - b.x), std::fabs(a.y - b.y), std::fabs(a.z - b.z)}); }

/// The wanted piece's nearest match, measured by \p off. A key row with nothing like it is infinitely far off.
template <class T, class Fn>
double Nearest(const std::vector<T>& from, const Fn& off) {
  double best = HUGE_VAL;
  for (const T& t : from) best = std::min(best, off(t));
  return best;
}

struct Held {
  Vec3 centre, x, y;  ///< Half its longer and shorter axes.
  double start, sweep, length, area;
};

void Check(const Case& c, const Desk& desk, Tally& place, Tally& size, const std::string& what) {
  const DrawingContent& d = desk.st.drawing;
  const Vec3 origin{d.worldDocumentOriginX, d.worldDocumentOriginY, 0.0};
  const double tolerance = origin.x != 0.0 ? std::max(2e-8, 2e-9 * c.reach) : 1e-8;
  std::vector<Line> lines;
  for (size_t i = 0; i < d.lineCount(); ++i) {
    const CadLineRecord l = d.line(i);
    lines.push_back({ray3d::Add({l.x0, l.y0, l.z0}, origin), ray3d::Add({l.x1, l.y1, l.z1}, origin)});
  }
  std::vector<Held> curves;
  const auto measured = [&](SelectedEntity::Type type, size_t i) { return propedit::PlanLength(d, {type, static_cast<int>(i)}).value_or(NAN); };
  for (size_t i = 0; i < d.circleCount(); ++i) {
    const CadCircleRecord r = d.circle(i);
    double nx = 0, ny = 0, nz = 1;
    CircleNormalAt(d.userCircleNormals, i, &nx, &ny, &nz);
    const ucs::Ucs u = CurvePlane(r.cx, r.cy, r.cz, nx, ny, nz);
    curves.push_back({ray3d::Add(u.origin, origin), ray3d::Scale(u.xAxis, r.r), ray3d::Scale(u.yAxis, r.r), 0.0, 6.28318530717958647692,
                      2 * 3.14159265358979323846 * r.r, 3.14159265358979323846 * r.r * r.r});
  }
  for (size_t i = 0; i < d.userArcs.size(); ++i) {
    const CadArc& a = d.userArcs[i];
    const ucs::Ucs u = CurvePlane(a);
    curves.push_back({ray3d::Add(u.origin, origin), ray3d::Scale(u.xAxis, a.r), ray3d::Scale(u.yAxis, a.r), a.startRad, a.sweepRad,
                      measured(SelectedEntity::Type::Arc, i), -1});
  }
  for (size_t i = 0; i < d.userEllipses.size(); ++i) {
    const CadEllipse& e = d.userEllipses[i];
    const ucs::Ucs u = CurvePlane(e);
    const double major = std::hypot(e.majVx, e.majVy);
    curves.push_back({ray3d::Add(u.origin, origin), ucs::UcsVectorToWorld(u, {e.majVx, e.majVy, 0}),
                      ucs::UcsVectorToWorld(u, {-e.majVy * e.ratio, e.majVx * e.ratio, 0}), e.startRad, e.sweepRad,
                      measured(SelectedEntity::Type::Ellipse, i), EllipseIsFullTurn(e) ? 3.14159265358979323846 * major * major * e.ratio : -1});
  }
  const auto count = [&](size_t got, size_t want, const char* kind) { size.Near(static_cast<double>(got), static_cast<double>(want), 0.0, what + ", " + kind); };
  count(lines.size(), c.lines.size(), "lines");
  count(curves.size(), c.curves.size(), "curves");
  count(d.userPolylineClosed.size(), c.paths.size(), "polylines");
  for (const Line& w : c.lines)
    place.Near(Nearest(lines, [&](const Line& l) { return std::min(std::max(Off(l.a, w.a), Off(l.b, w.b)), std::max(Off(l.a, w.b), Off(l.b, w.a))); }), 0.0,
               tolerance, what + ", line");
  for (const Curve& w : c.curves) {
    const Held* mine = nullptr;
    double best = HUGE_VAL;
    const auto at = [](const Held& h, double t) { return ray3d::Add(h.centre, ray3d::Add(ray3d::Scale(h.x, std::cos(t)), ray3d::Scale(h.y, std::sin(t)))); };
    for (const Held& h : curves) {
      double off = Off(h.centre, w.centre);
      if (!w.whole) {
        const Vec3 a = at(h, h.start), b = at(h, h.start + h.sweep);
        off = std::max(off, std::min(std::max(Off(a, w.from), Off(b, w.to)), std::max(Off(a, w.to), Off(b, w.from))));
      }
      if (off < best) best = off, mine = &h;
    }
    place.Near(best, 0.0, tolerance, what + ", curve");
    if (mine == nullptr) continue;
    const double major = ray3d::Length(mine->x), minor = ray3d::Length(mine->y);
    size.Near(major, w.major, 1e-9, what + ", longer axis");
    size.Near(minor, w.minor, 1e-9, what + ", shorter axis");
    // A point part way along must be on the curve, and on the piece of it that was drawn.
    const Vec3 v = ray3d::Sub(w.between, mine->centre);
    const double t = std::atan2(ray3d::Dot(v, mine->y) / (minor * minor), ray3d::Dot(v, mine->x) / (major * major));
    place.Near(Off(at(*mine, t), w.between), 0.0, 2 * tolerance, what + ", on the curve");
    const double lo = std::min(mine->start, mine->start + mine->sweep);
    double along = std::fmod(t - lo, 6.28318530717958647692);
    if (along < 0) along += 6.28318530717958647692;
    size.Near(along <= std::fabs(mine->sweep) + 1e-9 ? 0.0 : 1.0, 0.0, 0.0, what + ", on the piece drawn");
    size.Near(mine->length, w.length, 1e-7, what + ", length");
    size.Near(mine->area, w.area, 1e-9 * (1.0 + w.area), what + ", area");
  }
  for (const Path& w : c.paths) {
    double best = HUGE_VAL;
    size_t mine = 0;
    for (size_t p = 0; p < d.userPolylineClosed.size(); ++p) {
      const size_t from = static_cast<size_t>(d.userPolylineOffsets[p]), to = static_cast<size_t>(d.userPolylineOffsets[p + 1]);
      if (to - from != w.corners.size() || (d.userPolylineClosed[p] != 0) != w.closed) continue;
      double off = 0.0;
      for (size_t k = from; k < to; ++k)
        off = std::max(off, Off(ray3d::Add({d.vertex(k).x, d.vertex(k).y, d.vertex(k).z}, origin), w.corners[k - from]));
      if (off < best) best = off, mine = p;
    }
    place.Near(best, 0.0, tolerance, what + ", polyline");
    if (c.outer.ry != 0 || c.outer.rx != 0 || best > 1.0) continue;  // Properties measures in plan
    size.Near(measured(SelectedEntity::Type::Polyline, mine), w.length, 1e-7, what + ", polyline length");
    if (w.closed) {
      // Its corners, and the slice between each arc and its chord: bulge is the tangent of a quarter of the turn.
      double area = 0.0;
      const size_t from = static_cast<size_t>(d.userPolylineOffsets[mine]), n = w.corners.size();
      const CadPolyVertex first = d.vertex(from);
      for (size_t k = 0; k < n; ++k) {
        const CadPolyVertex a = d.vertex(from + k), b = d.vertex(from + (k + 1) % n);
        area += ((a.x - first.x) * (b.y - first.y) - (b.x - first.x) * (a.y - first.y)) / 2.0;
        const double bulge = d.userPolylineVertsBulge[from + k], chord = std::hypot(b.x - a.x, b.y - a.y);
        if (bulge == 0.0) continue;
        const double turn = 4.0 * std::atan(bulge), r = chord / (2.0 * std::sin(turn / 2.0));
        area += r * r * (turn - std::sin(turn)) / 2.0;
      }
      size.Near(std::fabs(area), w.area, 1e-7 * (1.0 + w.area), what + ", polyline area");
    }
  }
}

/// Every object of \p a is in \p b, moved no more than \p tolerance.
void SameContent(const CadEntityStore& a, const CadEntityStore& b, double tolerance) {
  REQUIRE(b.userLinesFlat.size() == a.userLinesFlat.size());
  REQUIRE(b.userCirclesCxCyZR.size() == a.userCirclesCxCyZR.size());
  REQUIRE(b.userArcs.size() == a.userArcs.size());
  REQUIRE(b.userEllipses.size() == a.userEllipses.size());
  REQUIRE(b.userPolylineVerts.size() == a.userPolylineVerts.size());
  double off = 0.0;
  const auto all = [&](const std::vector<double>& p, const std::vector<double>& q) {
    for (size_t i = 0; i < p.size(); ++i) off = std::max(off, std::fabs(p[i] - q[i]));
  };
  all(a.userLinesFlat, b.userLinesFlat);
  all(a.userCirclesCxCyZR, b.userCirclesCxCyZR);
  all(a.userPolylineVerts, b.userPolylineVerts);
  all(a.userPolylineVertsBulge, b.userPolylineVertsBulge);
  for (size_t i = 0; i < a.userArcs.size(); ++i)
    off = std::max(off, Off({a.userArcs[i].cx, a.userArcs[i].cy, a.userArcs[i].z}, {b.userArcs[i].cx, b.userArcs[i].cy, b.userArcs[i].z}));
  for (size_t i = 0; i < a.userEllipses.size(); ++i)
    off = std::max(off, Off({a.userEllipses[i].cx, a.userEllipses[i].cy, a.userEllipses[i].z}, {b.userEllipses[i].cx, b.userEllipses[i].cy, b.userEllipses[i].z}));
  INFO("moved " << off);
  CHECK(off <= tolerance);
}

/// The hatch still covers its outline, and its lines still run along the sides that were along X. The outline itself is
/// held to the key by ef Check.
void CheckHatch(const DrawingContent& d, Tally& place, Tally& size, const std::string& what) {
  REQUIRE(d.cadFilledRegions.size() == 1);
  const CadFilledRegion& f = d.cadFilledRegions[0];
  REQUIRE(f.vertsXyz.size() == 15);
  for (size_t p = 0; p < d.userPolylineClosed.size(); ++p) {
    const size_t from = static_cast<size_t>(d.userPolylineOffsets[p]), n = static_cast<size_t>(d.userPolylineOffsets[p + 1]) - from;
    if (d.userPolylineClosed[p] == 0) continue;
    const auto at = [&](size_t k) { return Vec3{d.vertex(from + k).x, d.vertex(from + k).y, d.vertex(from + k).z}; };
    if (n == 5)
      for (size_t k = 0; k < n; ++k)
        place.Near(Off(at(k), {f.vertsXyz[3 * k], f.vertsXyz[3 * k + 1], f.vertsXyz[3 * k + 2]}), 0.0, 1e-8, what + ", hatch");
    if (n != 4) continue;
    ucs::Ucs plane;
    REQUIRE(ucs::FromNormal({0, 0, 0}, {f.nx, f.ny, f.nz}, &plane));
    const double turn = f.patternAngleDeg * 3.14159265358979323846 / 180.0;
    const Vec3 lines = ucs::UcsVectorToWorld(plane, {std::cos(turn), std::sin(turn), 0}), side = ray3d::Scale(ray3d::Sub(at(1), at(0)), 1.0 / 6.0);
    size.Near(f.patternScale, 3.0 * ray3d::Length(side), 1e-8, what + ", hatch scale");
    size.Near(Off(lines, ray3d::Normalize(side)), 0.0, 1e-8, what + ", hatch angle");
  }
}

} // namespace

TEST_CASE("Blocks place, and EXPLODE leaves, what hand math says", "[handmath][blocks][issue1908]") {
  Tally place("places"), size("sizes");
  REQUIRE(TheKey().size() == 60);
  for (size_t k = 0; k < TheKey().size(); ++k) {
    const Case& c = TheKey()[k];
    INFO("case " << k);
    Desk desk(c.e > 1000000000);
    const long long base[3] = {c.e, c.n, c.z};
    desk.Draw(base, !c.inner.empty());
    const DrawingContent before = desk.st.drawing;
    desk.Block("PARTS", base, k % 2 ? "CONVERT" : "DELETE");
    CHECK(desk.st.drawing.lineCount() == 0);
    CHECK(desk.st.drawing.userPolylineClosed.empty());
    if (k % 2) {  // turned into an insert where they stood, the objects have not moved
      CadEntityStore now;
      CadBlockCollectWorldEntities(desk.st.drawing.blockDefs, desk.st.drawing.cadBlockRefs.at(0), {}, &now);
      SameContent(before, now, 1e-9);
      desk.st.drawing.cadBlockRefs.clear();
      desk.st.drawing.cadBlockRefAttrs.clear();
    }
    std::string name = "PARTS";
    if (!c.inner.empty()) {
      Typing t = c.inner[0];
      t.e += c.e, t.n += c.n, t.z += c.z;
      desk.Insert(name, t);
      desk.SelectInsert();
      name = "AROUND";
      desk.Block(name, base, "DELETE");
      REQUIRE(desk.st.drawing.cadBlockRefs.empty());
    }
    desk.Insert(name, c.outer);
    desk.SelectInsert();
    if (!c.then.empty()) desk.Run(c.then);
    desk.Run("EXPLODE");
    REQUIRE(desk.st.drawing.cadBlockRefs.empty());
    Check(c, desk, place, size, "case " + std::to_string(k));
    CheckHatch(desk.st.drawing, place, size, "case " + std::to_string(k));
  }
  place.Finish(800);
  size.Finish(1500);
}

TEST_CASE("Blocks opened again from a DWG or a DXF are where hand math puts them", "[handmath][blocks][files][issue1908]") {
  Tally place("places"), size("sizes");
  // HandMathBlockFiles.ps1 has AutoCAD open the same files; set GOSURVEY_HANDMATH_BLOCK_FILES to a folder to keep them.
  const char* kept = std::getenv("GOSURVEY_HANDMATH_BLOCK_FILES");
  const std::filesystem::path folder =
      kept != nullptr ? std::filesystem::path(kept) : std::filesystem::temp_directory_path() / "gosurvey-handmath-blocks";
  std::filesystem::create_directories(folder);
  for (size_t k = 0; k < TheKey().size(); ++k) {
    const Case& c = TheKey()[k];
    Desk desk(c.e > 1000000000);
    const long long base[3] = {c.e, c.n, c.z};
    desk.Draw(base, !c.inner.empty());
    desk.Block("PARTS", base, "DELETE");
    std::string name = "PARTS";
    if (!c.inner.empty()) {
      Typing t = c.inner[0];
      t.e += c.e, t.n += c.n, t.z += c.z;
      desk.Insert(name, t);
      desk.SelectInsert();
      name = "AROUND";
      desk.Block(name, base, "DELETE");
    }
    desk.Insert(name, c.outer);
    desk.SelectInsert();
    if (!c.then.empty()) desk.Run(c.then);
    for (const bool dxf : {false, true}) {
      const std::string what = "case " + std::to_string(k) + (dxf ? ", DXF" : ", DWG");
      INFO(what);
      const std::string path = (folder / ("block" + std::to_string(k) + (dxf ? ".dxf" : ".dwg"))).string();
      Desk back(false);
      if (dxf) {
        REQUIRE(ExportDxfFile(desk.st, path.c_str(), desk.log));
        REQUIRE(ImportDxfFile(back.st, path.c_str(), back.log));
      } else {
        REQUIRE(ExportDwgFile(desk.st, path.c_str(), desk.log));
        // What any other program reads: GoSurvey's own copy at the end taken off.
        std::ifstream in(path, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()), own;
        in.close();
        REQUIRE(TryGoSurveyDwgPayloadFromBytes(bytes, own));
        std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes.substr(0, bytes.find(own));
        REQUIRE(ImportDwgFile(back.st, path.c_str(), back.log));
      }
      REQUIRE(back.st.drawing.cadBlockRefs.size() == 1);
      back.SelectInsert();
      back.Run("EXPLODE");
      REQUIRE(back.st.drawing.cadBlockRefs.empty());
      Check(c, back, place, size, what);
      if (!dxf) CheckHatch(back.st.drawing, place, size, what);  // a DXF does not carry the hatches in a block
    }
  }
  if (kept == nullptr) std::filesystem::remove_all(folder);
  place.Finish(1600);
  size.Finish(3000);
}

TEST_CASE("A polyline that climbs keeps every corner's height in a saved block", "[handmath][blocks][files][issue1908]") {
  const std::filesystem::path folder = std::filesystem::temp_directory_path() / "gosurvey-handmath-climb";
  std::filesystem::create_directories(folder);
  const std::vector<double> want = {0, 0, 0, 12.125, 3.5, 5.0625, 20, -4, 10, 7, -9.75, -2.5};
  for (const bool closed : {false, true})
    for (const char* name : {"climb.dwg", "climb.dxf"}) {
      CAPTURE(closed, name);
      Desk desk(false);
      DrawingContent& d = desk.st.drawing;
      CadBlockDefinition def;
      def.name = "CLIMB";
      def.content.userPolylineOffsets = {0, 4};
      def.content.userPolylineVerts = want;
      def.content.userPolylineVertsBulge.assign(4, 0.0);
      def.content.userPolylineClosed = {static_cast<std::uint8_t>(closed)};
      def.content.userPolylineAttrs = {{}};
      d.blockDefs.push_back(def);
      CadBlockRef ref;
      ref.defName = "CLIMB";
      d.cadBlockRefs.push_back(ref);
      d.cadBlockRefAttrs.push_back({});
      const std::string path = (folder / name).string();
      Desk back(false);
      if (path.back() == 'f') {
        REQUIRE(ExportDxfFile(desk.st, path.c_str(), desk.log));
        REQUIRE(ImportDxfFile(back.st, path.c_str(), back.log));
      } else {
        REQUIRE(ExportDwgFile(desk.st, path.c_str(), desk.log));
        std::ifstream in(path, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()), own;
        in.close();
        REQUIRE(TryGoSurveyDwgPayloadFromBytes(bytes, own));
        std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes.substr(0, bytes.find(own));
        REQUIRE(ImportDwgFile(back.st, path.c_str(), back.log));
      }
      const int at = CadBlockFindDef(back.st.drawing.blockDefs, "CLIMB");
      REQUIRE(at >= 0);
      const CadBlockContent& got = back.st.drawing.blockDefs[static_cast<size_t>(at)].content;
      CHECK(got.userPolylineVerts == want);
      CHECK(got.userPolylineClosed == def.content.userPolylineClosed);
    }
  std::filesystem::remove_all(folder);
}

TEST_CASE("A block's drawn chords and snaps stand on its real curves", "[handmath][blocks][issue1908]") {
  Tally place("snap points");
  for (size_t k = 0; k < TheKey().size(); ++k) {
    const Case& c = TheKey()[k];
    Desk desk(c.e > 1000000000);
    const long long base[3] = {c.e, c.n, c.z};
    desk.Draw(base, !c.inner.empty());
    desk.Block("PARTS", base, "DELETE");
    std::string name = "PARTS";
    if (!c.inner.empty()) {
      Typing t = c.inner[0];
      t.e += c.e, t.n += c.n, t.z += c.z;
      desk.Insert(name, t);
      desk.SelectInsert();
      name = "AROUND";
      desk.Block(name, base, "DELETE");
    }
    desk.Insert(name, c.outer);
    desk.SelectInsert();
    if (!c.then.empty()) desk.Run(c.then);
    const Vec3 origin{desk.st.drawing.worldDocumentOriginX, desk.st.drawing.worldDocumentOriginY, 0.0};
    std::vector<CadBlockWorldPoint> ends, centres;
    CadBlockCollectSnapPoints(desk.st.drawing.blockDefs, desk.st.drawing.cadBlockRefs.back(), &ends);
    CadBlockCollectWorldCenters(desk.st.drawing.blockDefs, desk.st.drawing.cadBlockRefs.back(), &centres);
    const auto offered = [&](const std::vector<CadBlockWorldPoint>& from, const Vec3& want, const char* what) {
      place.Near(Nearest(from, [&](const CadBlockWorldPoint& p) { return Off(ray3d::Add({p.x, p.y, p.z}, origin), want); }), 0.0, std::max(2e-8, 2e-9 * c.reach),
                 "case " + std::to_string(k) + what);
    };
    for (const Line& l : c.lines) {
      offered(ends, l.a, ", line end");
      offered(ends, l.b, ", line end");
      offered(ends, ray3d::Scale(ray3d::Add(l.a, l.b), 0.5), ", line middle");
    }
    for (const Path& p : c.paths)
      for (const Vec3& q : p.corners) offered(ends, q, ", corner");
    for (const Curve& q : c.curves) {
      // The key lists a stretched polyline's arcs on their own; the drawing still has the polyline.
      const bool arcOfPolyline = Nearest(centres, [&](const CadBlockWorldPoint& p) { return Off(ray3d::Add({p.x, p.y, p.z}, origin), q.centre); }) > 0.001;
      if (!arcOfPolyline) offered(centres, q.centre, ", centre");
      if (!q.whole && q.round) {
        offered(ends, q.from, ", arc end");
        offered(ends, q.to, ", arc end");
      }
    }
  }
  place.Finish(1300);
}

TEST_CASE("Fittings meet the port they are joined to from any direction", "[handmath][blocks][issue1908]") {
  // By definition: the two faces touch at one point and look straight at each other.
  Tally place("ports");
  const Vec3 ways[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {-1, 0, 0}, {0, 0, -1}, {1, 1, 1}, {3, -2, 0.02}, {-4, 1, -0.5}, {0.3, 0.2, 5}, {1e-4, 1, 1e-5}, {-1, -1, 2}};
  const auto port = [](const CadBlockXform& xf, const Vec3& v) {
    Vec3 w;
    CadBlockXformDirection(xf, v.x, v.y, v.z, &w.x, &w.y, &w.z);
    return w;
  };
  for (const Vec3& a : ways)
    for (const Vec3& b : ways) {
      const Vec3 u = ray3d::Normalize(a), v = ray3d::Normalize(b);
      CadBlockConnection own;
      own.x = 0.5, own.y = -1.25, own.z = 2.0, own.nx = u.x, own.ny = u.y, own.nz = u.z;
      CadBlockXform xf;
      CadBlockSnapInsertToConnection(own, 510.125, -340.5, 12.75, v.x, v.y, v.z, &xf);
      place.Near(ray3d::Length(ray3d::Add(port(xf, u), v)), 0.0, 1e-12, "facing");
      Vec3 at;
      CadBlockXformPoint(xf, own.x, own.y, own.z, &at.x, &at.y, &at.z);
      place.Near(Off(at, {510.125, -340.5, 12.75}), 0.0, 1e-12, "touching");
      for (const Vec3& c : ways) {  // an elbow, both ends at once
        const Vec3 w = ray3d::Normalize(c);
        const double bend = std::acos(std::clamp(ray3d::Dot(ray3d::Scale(u, -1.0), v), -1.0, 1.0));
        if (bend < 0.01 || bend > 3.13 || ray3d::Length(ray3d::Cross(u, w)) < 0.01) continue;
        // Its far port is turned from its near one just as the line turns.
        const Vec3 side = ray3d::Normalize(ray3d::Cross(ray3d::Cross(u, w), u));
        const Vec3 farPort = ray3d::Add(ray3d::Scale(u, std::cos(bend)), ray3d::Scale(side, std::sin(bend)));
        CadBlockXform two;
        // The line comes in along v's opposite and leaves along u: the near port looks back up it.
        if (!CadBlockOrientTwoPortFitting(u, farPort, u, v, &two)) continue;
        place.Near(ray3d::Length(ray3d::Add(port(two, u), u)), 0.0, 1e-12, "near end of an elbow");
        place.Near(ray3d::Length(ray3d::Sub(port(two, farPort), v)), 0.0, 1e-12, "far end of an elbow");
      }
    }
  place.Finish(1000);
}

TEST_CASE("INSERT says when a block's solids cannot be shown", "[handmath][blocks][issue1908]") {
  // OUTER holds a box and, turned 30 degrees, INNER, which holds another. A solid can neither stretch unevenly nor lean.
  const auto hidden = [](const char* scales) {
    AppCommandState st;
    brep::Solid box;
    brep::Problem why = brep::Problem::Ok;
    REQUIRE(brep::MakeBox({}, 4, 5, 6, &box, &why));
    CadBlockDefinition inner, outer;
    inner.name = "INNER", outer.name = "OUTER";
    for (CadBlockDefinition* d : {&inner, &outer}) {
      d->content.cadSolids.push_back(std::make_shared<const brep::Solid>(box));
      d->content.cadSolidAttrs.push_back({});
    }
    CadBlockNested child;
    child.defName = "INNER";
    child.xf.rotZ = 0.5235987755982988;
    outer.content.nested.push_back(child);
    st.drawing.blockDefs = {inner, outer};
    std::vector<std::string> log;
    char line[96];
    std::snprintf(line, sizeof(line), "INSERT OUTER, 0, 0, %s", scales);
    ProcessCommandLineSubmit(line, sizeof(line), st, log);
    REQUIRE(st.drawing.cadBlockRefs.size() == 1);
    std::vector<CadBlockWorldSolid> shown;
    CadBlockCollectWorldSolids(st.drawing.blockDefs, st.drawing.cadBlockRefs[0], {}, &shown);
    int told = 0;
    for (const std::string& l : log)
      if (l.find("cannot be shown") != std::string::npos) told = std::atoi(l.c_str() + l.find_first_of("0123456789"));
    CHECK(static_cast<int>(shown.size()) + told == 2);
    return told;
  };
  CHECK(hidden("2, 2, 0, 2") == 0);
  CHECK(hidden("2, 1, 0, 1") == 2);
  CHECK(hidden("-1, 1, 0, 1") == 2);
}

TEST_CASE("A turned block inside a stretched one leans as by hand", "[handmath][blocks][issue1908]") {
  // INNER's 10 ft line along X, turned 45 degrees, runs (7.0711, 7.0711); OUTER then doubles X: (14.1421, 7.0711).
  // Its line along Y runs (-7.0711, 7.0711), and then (-14.1421, 7.0711).
  CadBlockDefinition inner, outer;
  inner.name = "INNER", outer.name = "OUTER";
  inner.content.pushLine({0, 0, 0, 10, 0, 0});
  inner.content.pushLine({0, 0, 0, 0, 10, 0});
  inner.content.userLineAttrs.assign(2, {});
  CadBlockNested child;
  child.defName = "INNER";
  child.xf.rotZ = 3.14159265358979323846 / 4;
  outer.content.nested.push_back(child);
  CadBlockRef ref;
  ref.defName = "OUTER";
  ref.xf.sx = 2.0;
  std::vector<CadBlockWorldSeg> segs;
  CadBlockCollectWorldLines({inner, outer}, ref, {}, &segs);
  REQUIRE(segs.size() == 2);
  const double half = 10 * std::sqrt(0.5);
  CHECK(Off({segs[0].x1, segs[0].y1, segs[0].z1}, {2 * half, half, 0}) < 1e-12);
  CHECK(Off({segs[1].x1, segs[1].y1, segs[1].z1}, {-2 * half, half, 0}) < 1e-12);
}
