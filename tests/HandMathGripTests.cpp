// Issue #1908: dragging a grip must leave exactly what hand math gives, wherever the cursor wandered on the way, and Esc
// must put back exactly what was there. The answers come from HandMathGrips.py (50-digit decimals), which holds them to
// AutoCAD 2025 moving the same grips (HandMathGripsAutoCAD.txt).
#include "HandMathJob.hpp"

#include <memory>

#include <GoSurvey/Document/CadDimGeom.hpp>

namespace {

using handmath::Tally;
using Type = SelectedEntity::Type;

struct Case {
  long long ox = 0, oy = 0;
  std::string kind;
  std::vector<double> drawn, answer;  // thousandths as typed; feet and radians by hand
  std::vector<std::array<double, 3>> corners, corners_after;
  char dim = 0;
  int which = 0;
  double grip[2] = {}, goes[2] = {};
  std::string text;
};

const std::vector<Case>& Cases() {
  static const std::vector<Case> all = [] {
    std::vector<Case> c;
    const auto draw = [&](const char* kind, std::vector<double> v) { c.back().kind = kind, c.back().drawn = std::move(v); };
#define CASE(e, n) c.push_back({e, n});
#define LINE(...) draw("line", {__VA_ARGS__});
#define CIRCLE(...) draw("circle", {__VA_ARGS__});
#define ARC(...) draw("arc", {__VA_ARGS__});
#define PLINE(closed, faces) draw("polyline", {closed, faces});
#define CORNER(x, y, b) c.back().corners.push_back({x, y, b});
#define DIM(k, a, b, d, e, f, g, w) draw("dimension", {a, b, d, e, f, g}); c.back().dim = k, c.back().which = w;
#define DRAG(gx, gy, x, y) c.back().grip[0] = gx, c.back().grip[1] = gy, c.back().goes[0] = x, c.back().goes[1] = y;
#define IS_LINE(...) c.back().answer = {__VA_ARGS__};
#define IS_CIRCLE(...) c.back().answer = {__VA_ARGS__};
#define IS_ARC(...) c.back().answer = {__VA_ARGS__};
#define IS_PLINE()
#define IS_CORNER(x, y, b) c.back().corners_after.push_back({x, y, b});
#define IS_DIM(a, b, d, e, f, g, h, i, t) c.back().answer = {a, b, d, e, f, g, h, i}, c.back().text = t;
#include "HandMathGrips.inc"
#undef CASE
#undef LINE
#undef CIRCLE
#undef ARC
#undef PLINE
#undef CORNER
#undef DIM
#undef DRAG
#undef IS_LINE
#undef IS_CIRCLE
#undef IS_ARC
#undef IS_PLINE
#undef IS_CORNER
#undef IS_DIM
    return c;
  }();
  return all;
}

void AddArc(AppCommandState& st, const CadArc& a) {
  st.drawing.userArcs.push_back(a);
  st.drawing.userArcAttrs.resize(st.drawing.userArcs.size());
}

void AddPolyline(AppCommandState& st, const std::vector<std::array<double, 3>>& corners, bool closed, double faces = 1.0) {
  auto& d = st.drawing;
  if (d.userPolylineOffsets.empty()) d.userPolylineOffsets.push_back(0);
  for (const auto& p : corners) {
    d.userPolylineVerts.insert(d.userPolylineVerts.end(), {p[0], p[1], 0.0});
    d.userPolylineVertsBulge.push_back(p[2]);
    d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, faces});
  }
  d.userPolylineOffsets.push_back(static_cast<int>(d.vertexCount()));
  d.userPolylineClosed.push_back(closed);
  d.userPolylineAttrs.resize(d.userPolylineClosed.size());
}

/// Every number the drag may touch, to compare bit for bit after Esc.
std::vector<double> Everything(const AppCommandState& st) {
  std::vector<double> v = st.drawing.userLinesFlat;
  for (const auto* more : {&st.drawing.userCirclesCxCyZR, &st.drawing.userPolylineVerts, &st.drawing.userPolylineVertsBulge})
    v.insert(v.end(), more->begin(), more->end());
  for (const CadArc& a : st.drawing.userArcs) v.insert(v.end(), {a.cx, a.cy, a.z, a.r, a.startRad, a.sweepRad});
  for (const CadEllipse& e : st.drawing.userEllipses) v.insert(v.end(), {e.cx, e.cy, e.z, e.majVx, e.majVy, e.ratio});
  return v;
}

}  // namespace

TEST_CASE("Dragging a grip leaves what hand math gives", "[handmath][grips][issue1908]") {
  Tally spots("places"), lengths("radii and lengths"), turns("bulges and arc angles"), texts("dimension text"), undone("after Esc");
  int number = 0;
  for (const Case& c : Cases()) {
    const std::string where = c.kind + " " + std::to_string(number++) + ", ";
    const auto drawing = std::make_unique<AppCommandState>();
    AppCommandState& st = *drawing;
    std::vector<std::string> log;
    st.drawing.worldDocumentOriginX = static_cast<double>(c.ox);
    st.drawing.worldDocumentOriginY = static_cast<double>(c.oy);
    const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
    const auto X = [&](double mils) { return (mils - ox * 1000.0) / 1000.0; };
    const auto Y = [&](double mils) { return (mils - oy * 1000.0) / 1000.0; };
    const std::vector<double>& v = c.drawn;
    const double gx = c.grip[0] - ox, gy = c.grip[1] - oy, tx = X(c.goes[0]), ty = Y(c.goes[1]);
    const double reach = 1e-8;  // what a coordinate 13 million feet out is stored to, and a little

    if (c.kind == "dimension") {
      st.drawing.activeDimensionStyle.unitPrecision = 4;
      st.drawing.dimensionStyles.assign(1, st.drawing.activeDimensionStyle);
      CadAnnotation d;
      d.kind = c.dim == 'A' ? CadAnnotation::Kind::DimAligned : CadAnnotation::Kind::DimLinear;
      d.dimLinearRotationRad = c.dim == 'V' ? 3.14159265358979323846 / 2 : 0.0;
      d.dimExt1X = X(v[0]), d.dimExt1Y = Y(v[1]), d.dimExt2X = X(v[2]), d.dimExt2Y = Y(v[3]);
      REQUIRE(CadDimPutLineThrough(&d, X(v[4]), Y(v[5])));
      CadDimAlignedApplyInsFromLocalOffset(&d, 0.0, 0.0);
      st.drawing.cadAnnotations = {d};
      st.drawing.cadAnnotationAttrs.resize(1);
      REQUIRE(BeginDimGrip(st, 0, c.which, gx, gy));
      for (const double stray : {-7.0, 900.0}) ApplyDimGripPoint(st, gx + stray, gy + 0.3 * stray);
      ApplyDimGripPoint(st, tx, ty);
      const CadAnnotation& is = st.drawing.cadAnnotations[0];
      double x1 = 0, y1 = 0, x2 = 0, y2 = 0, ux = 0, uy = 0, nx = 0, ny = 0, length = 0;
      REQUIRE(CadDimAnyGeometry(is, &x1, &y1, &x2, &y2, &ux, &uy, &nx, &ny, &length));
      const double got[] = {is.dimExt1X + ox, is.dimExt1Y + oy, is.dimExt2X + ox, is.dimExt2Y + oy, x1 + ox, y1 + oy, x2 + ox, y2 + oy};
      for (size_t i = 0; i < 8; ++i) spots.Near(got[i], c.answer[i], reach, where + "number " + std::to_string(i));
      texts.Near(is.text == c.text ? 0.0 : 1.0, 0.0, 0.5, where + "says " + is.text + ", by hand " + c.text);
      ClearDimGripInteraction(st);
      continue;
    }

    Type type = Type::LineSeg;
    if (c.kind == "line") {
      st.drawing.userLinesFlat = {X(v[0]), Y(v[1]), 0.0, X(v[2]), Y(v[3]), 0.0};
      st.drawing.userLineAttrs.resize(1);
    } else if (c.kind == "circle") {
      type = Type::Circle;
      st.drawing.userCirclesCxCyZR = {X(v[0]), Y(v[1]), 0.0, v[2] / 1000.0};
      st.drawing.userCircleAttrs.resize(1);
      st.drawing.userCircleNormals = {0.0, 0.0, 1.0};
    } else if (c.kind == "arc") {
      type = Type::Arc;
      CadArc a;
      a.cx = X(v[0]), a.cy = Y(v[1]), a.r = v[2] / 1000.0, a.startRad = v[3], a.sweepRad = v[4], a.nz = v[5];
      AddArc(st, a);
    } else {
      type = Type::Polyline;
      std::vector<std::array<double, 3>> corners;
      for (const auto& p : c.corners) corners.push_back({X(p[0]), Y(p[1]), p[2]});
      AddPolyline(st, corners, v[0] != 0.0, v[1]);
    }
    st.selection = {{type, 0}};
    const std::vector<double> before = Everything(st);
    for (const bool escape : {true, false}) {
      INFO(where);
      REQUIRE(TryBeginEntityGripAtLocal(st, gx, gy, 0.1, &log));
      for (const double stray : {-7.0, 900.0}) ApplyEntityGripPoint(st, gx + stray, gy + 0.3 * stray, 0.0);
      ApplyEntityGripPoint(st, tx, ty, 0.0);
      if (escape) {
        RestoreEntityGripOriginal(st);
        undone.Near(Everything(st) == before ? 0.0 : 1.0, 0.0, 0.5, where + "not put back");
      }
      ClearEntityGripInteraction(st);
    }
    const std::vector<double>& w = c.answer;
    if (c.kind == "line") {
      const CadLineRecord l = st.drawing.line(0);
      const double got[] = {l.x0 + ox, l.y0 + oy, l.x1 + ox, l.y1 + oy};
      for (size_t i = 0; i < 4; ++i) spots.Near(got[i], w[i], reach, where + "number " + std::to_string(i));
    } else if (c.kind == "circle") {
      const CadCircleRecord r = st.drawing.circle(0);
      spots.Near(r.cx + ox, w[0], reach, where + "centre's easting");
      spots.Near(r.cy + oy, w[1], reach, where + "centre's northing");
      lengths.Near(r.r, w[2], reach, where + "radius");
    } else if (c.kind == "arc") {
      const CadArc& a = st.drawing.userArcs[0];
      ray3d::Vec3 from, to;
      CurveEndpointsWorld(a, &from, &to);
      const double sure = reach * std::max(1.0, w[2] / 100.0);  // a long radius magnifies the last digit
      spots.Near(a.cx + ox, w[0], sure, where + "centre's easting");
      spots.Near(a.cy + oy, w[1], sure, where + "centre's northing");
      lengths.Near(a.r, w[2], sure, where + "radius");
      const double ends[] = {from.x + ox, from.y + oy, to.x + ox, to.y + oy};
      for (size_t i = 0; i < 4; ++i) spots.Near(ends[i], w[3 + i], reach, where + "end " + std::to_string(i));
      turns.Near(a.sweepRad, w[7], 1e-9, where + "arc's angle");
    } else {
      REQUIRE(st.drawing.vertexCount() == c.corners_after.size());
      for (size_t i = 0; i < c.corners_after.size(); ++i) {
        const auto& p = c.corners_after[i];
        const CadPolyVertex got = st.drawing.vertex(i);
        spots.Near(got.x + ox, p[0], reach, where + "corner " + std::to_string(i) + ", easting");
        spots.Near(got.y + oy, p[1], reach, where + "corner " + std::to_string(i) + ", northing");
        turns.Near(st.drawing.userPolylineVertsBulge[i], p[2], 1e-9 * std::max(1.0, p[2] * p[2]), where + "bulge " + std::to_string(i));
      }
    }
  }
  spots.Finish(1700);
  lengths.Finish(80);
  turns.Finish(500);
  texts.Finish(60);
  undone.Finish(210);
}

TEST_CASE("A corner shared by two polylines keeps both arcs through their middles", "[handmath][grips][issue1908]") {
  AppCommandState st;
  std::vector<std::string> log;
  // Half circles of radius 5 either side of (10, 0), dipping to (5, -5) and (15, -5). The corner moves to (10, -5 + 5 sqrt 3).
  AddPolyline(st, {{0, 0, 1}, {10, 0, 0}}, false);
  AddPolyline(st, {{10, 0, 1}, {20, 0, 0}}, false);
  st.selection = {{Type::Polyline, 0}, {Type::Polyline, 1}};
  const std::vector<double> before = Everything(st);
  REQUIRE(TryBeginEntityGripAtLocal(st, 10.0, 0.0, 0.1, &log));
  ApplyEntityGripPoint(st, 10.0, 7.0, 0.0);
  // By the angle seen at the middle: from (0,0), (5,-5) to (10,7) the arms are (-5,5) and (5,12).
  const double by_hand = (std::sqrt(50.0) * 13.0 + (-25.0 + 60.0)) / (5.0 * 5.0 + 12.0 * 5.0);
  CHECK(std::fabs(st.drawing.userPolylineVertsBulge[0] - by_hand) < 1e-12);
  CHECK(std::fabs(st.drawing.userPolylineVertsBulge[2] - by_hand) < 1e-12);
  RestoreEntityGripOriginal(st);
  CHECK(Everything(st) == before);

  // The corner shared with a line, the line picked first so it is what the cursor holds: the same arc.
  AppCommandState joined;
  joined.drawing.userLinesFlat = {10, 0, 0, 30, 0, 0};
  joined.drawing.userLineAttrs.resize(1);
  AddPolyline(joined, {{0, 0, 1}, {10, 0, 0}}, false);
  joined.selection = {{Type::LineSeg, 0}, {Type::Polyline, 0}};
  REQUIRE(TryBeginEntityGripAtLocal(joined, 10.0, 0.0, 0.1, &log));
  REQUIRE(joined.entityGripType == Type::LineSeg);
  ApplyEntityGripPoint(joined, 10.0, 7.0, 0.0);
  CHECK(std::fabs(joined.drawing.userPolylineVertsBulge[0] - by_hand) < 1e-12);
}

TEST_CASE("Add Vertex splits a mirrored polyline's arc where it is drawn", "[handmath][grips][issue1908]") {
  for (const double faces : {1.0, -1.0}) {
    AppCommandState st;
    std::vector<std::string> log;
    AddPolyline(st, {{0, 0, 1}, {10, 0, 0}}, false, faces);  // a half circle: down to (5,-5), or up to (5,5) when mirrored
    const std::vector<double> before = Everything(st);
    st.selection = {{Type::Polyline, 0}};
    REQUIRE(CadGripMenuAddPolylineVertex(st, 0, kPolyBulgeGripBase, &log));
    REQUIRE(st.drawing.vertexCount() == 3);
    CHECK(std::fabs(st.drawing.vertex(1).x - 5.0) < 1e-12);
    CHECK(std::fabs(st.drawing.vertex(1).y + 5.0 * faces) < 1e-12);
    // Put down 1 further out, each half still passes its own middle, 5 / sqrt 2 either side of (5, 0).
    ApplyEntityGripPoint(st, 5.0, -6.0 * faces, 0.0);
    const double d = 5.0 / std::sqrt(2.0);
    const double ax = d - 5.0, ay = d, bx = d, by = d - 6.0;  // from that middle to (0,0) and to the new corner, dip taken as up
    const double by_hand = (std::hypot(ax, ay) * std::hypot(bx, by) + ax * bx + ay * by) / std::fabs(ax * by - ay * bx);
    CHECK(std::fabs(st.drawing.userPolylineVertsBulge[0] - by_hand) < 1e-12);
    CHECK(std::fabs(st.drawing.userPolylineVertsBulge[1] - by_hand) < 1e-12);
    RestoreEntityGripOriginal(st);
    CHECK(Everything(st) == before);
  }
}

TEST_CASE("A tilted arc dragged in plan moves as AutoCAD's does, at its own height", "[handmath][grips][issue1908]") {
  // AutoCAD 2025, by grips-oracle's own call: centre (5, 5, 0), radius 10, from 0.3 to 2 radians, facing (1, 0, 1); each
  // grip moved (1, 2, 0). Here it stands at 100 and the crosshair is on the work plane, at 0.
  const double root = std::sqrt(0.5);
  struct Move { int which; double x, y, z, r; };
  for (const Move& m : {Move{0, 4.085786437626904, 5.5, 1.9142135623730963, 10.0}, Move{1, 7.471351019065031, 5.011719537260647, -1.4713510190650303, 12.592495395388275},
                        Move{2, 4.365441072063171, 6.811053518993445, 1.63455892793683, 7.859246666389065}}) {
    AppCommandState st;
    std::vector<std::string> log;
    CadArc a;
    a.cx = 5.0, a.cy = 5.0, a.z = 100.0, a.r = 10.0, a.startRad = 0.3, a.sweepRad = 1.7, a.nx = root, a.nz = root;
    AddArc(st, a);
    ray3d::Vec3 grips[3];
    ArcGripPoints(a, grips);
    st.selection = {{Type::Arc, 0}};
    REQUIRE(TryBeginEntityGripAtLocal(st, grips[m.which].x, grips[m.which].y, 0.1, &log));
    ApplyEntityGripPoint(st, grips[m.which].x + 1.0, grips[m.which].y + 2.0, CadGripDragElevation(st, 0.0));
    const CadArc& is = st.drawing.userArcs[0];
    INFO("grip " << m.which << ": centre " << is.cx << ", " << is.cy << ", " << is.z << ", radius " << is.r);
    CHECK(std::fabs(is.r - m.r) < 1e-9);
    if (m.which == 0) {  // on purpose not AutoCAD's: its centre lands away from the cursor, GoSurvey's lands on it
      CHECK(std::fabs(is.cx - 6.0) + std::fabs(is.cy - 7.0) + std::fabs(is.z - 100.0) < 1e-9);
      continue;
    }
    CHECK(std::fabs(is.cx - m.x) < 1e-9);
    CHECK(std::fabs(is.cy - m.y) < 1e-9);
    CHECK(std::fabs(is.z - 100.0 - m.z) < 1e-9);
    ray3d::Vec3 now[3];
    ArcGripPoints(is, now);  // the dragged end is where it was dropped
    CHECK(std::fabs(now[m.which].x - grips[m.which].x - 1.0) < 1e-9);
    CHECK(std::fabs(now[m.which].y - grips[m.which].y - 2.0) < 1e-9);
    CHECK(std::fabs(now[m.which].z - grips[m.which].z) < 1e-9);
    st.viewportSnapPickValid = true;  // a snap has a height of its own
    CHECK(CadGripDragElevation(st, 42.0) == 42.0);
  }
}

TEST_CASE("Dragged into a straight line an arc keeps its last shape and a polyline goes straight", "[handmath][grips][issue1908]") {
  AppCommandState st;
  std::vector<std::string> log;
  CadArc a;  // a quarter of radius 10: through (10,0), (sqrt 50, sqrt 50) and (0,10)
  a.r = 10.0, a.sweepRad = 3.14159265358979323846 / 2;
  AddArc(st, a);
  st.selection = {{Type::Arc, 0}};
  REQUIRE(TryBeginEntityGripAtLocal(st, 10.0, 0.0, 0.1, &log));
  ApplyEntityGripPoint(st, 11.0, 2.0, 0.0);
  const double good = st.drawing.userArcs[0].r;
  const double q = std::sqrt(50.0);
  ApplyEntityGripPoint(st, 2 * q, 2 * q - 10.0, 0.0);  // the middle is halfway between
  CHECK(st.drawing.userArcs[0].r == good);
  ApplyEntityGripPoint(st, 10.0, 0.0, 0.0);
  CHECK(std::fabs(st.drawing.userArcs[0].r - 10.0) < 1e-12);
  CHECK_FALSE(st.entityGripArcTurned);
  ApplyEntityGripPoint(st, -2.0, 18.0, 0.0);  // past the other end, outside: the arc turns inside out
  CHECK(st.entityGripArcTurned);
  ApplyEntityGripPoint(st, 11.0, 2.0, 0.0);
  CHECK_FALSE(st.entityGripArcTurned);
  ClearEntityGripInteraction(st);

  AddPolyline(st, {{0, 0, 1}, {10, 0, 0}}, false);
  st.selection = {{Type::Polyline, 0}};
  REQUIRE(TryBeginEntityGripAtLocal(st, 10.0, 0.0, 0.1, &log));
  ApplyEntityGripPoint(st, 10.0, -10.0, 0.0);  // in line with (0,0) and the middle, (5,-5)
  CHECK(st.drawing.userPolylineVertsBulge[0] == 0.0);
  ApplyEntityGripPoint(st, 10.0, 0.0, 0.0);
  CHECK(std::fabs(st.drawing.userPolylineVertsBulge[0] - 1.0) < 1e-12);
}

TEST_CASE("A standing arc and a tilted ellipse take a drag in their own plane, and Esc undoes it", "[handmath][grips][issue1908]") {
  AppCommandState st;
  std::vector<std::string> log;
  CadArc a;  // standing on the X axis, facing south: from (10,0,0) over (0,0,10) to (-10,0,0)
  a.r = 10.0, a.sweepRad = 3.14159265358979323846, a.ny = -1.0, a.nz = 0.0;
  AddArc(st, a);
  ray3d::Vec3 grips[3];
  ArcGripPoints(st.drawing.userArcs[0], grips);
  const std::vector<double> before = Everything(st);
  st.selection = {{Type::Arc, 0}};
  REQUIRE(TryBeginEntityGripAtLocal(st, grips[1].x, grips[1].y, 0.1, &log));
  // Move that end 10 further out, at the same height: with (0,0,10) and the far end the circle is centred at x = 5 s, z = -5.
  const double s = grips[1].x > 0.0 ? 1.0 : -1.0, foot = grips[1].z;
  REQUIRE(std::fabs(std::fabs(grips[1].x) - 10.0) < 1e-12);
  REQUIRE(std::fabs(foot) < 1e-12);
  ApplyEntityGripPoint(st, 20.0 * s, 0.0, 0.0);
  const CadArc& is = st.drawing.userArcs[0];
  CHECK(std::fabs(is.cx - 5.0 * s) < 1e-12);
  CHECK(std::fabs(is.cy) < 1e-12);
  CHECK(std::fabs(is.z + 5.0) < 1e-12);
  CHECK(std::fabs(is.r - std::sqrt(250.0)) < 1e-12);
  RestoreEntityGripOriginal(st);
  CHECK(Everything(st) == before);
  ClearEntityGripInteraction(st);

  CadEllipse e;
  e.z = 3.0, e.majVx = 8.0, e.ny = -1.0, e.nz = 0.0;
  st.drawing.userEllipses = {e};
  st.drawing.userEllAttrs.resize(1);
  st.selection = {{Type::Ellipse, 0}};
  const std::vector<double> both = Everything(st);
  REQUIRE(TryBeginEntityGripAtLocal(st, 0.0, 0.0, 0.1, &log));
  ApplyEntityGripPoint(st, 4.0, 5.0, 6.0);
  RestoreEntityGripOriginal(st);
  CHECK(Everything(st) == both);
}

TEST_CASE("A dimension's points dragged together hold, and a label put somewhere stays", "[handmath][grips][dims][issue1908]") {
  AppCommandState st;
  CadAnnotation d;
  d.kind = CadAnnotation::Kind::DimAligned;
  d.dimExt2X = 10.0, d.dimSignedOffset = 6.0, d.insX = 3.0, d.insY = 6.0, d.dimTextUserPlaced = true;
  st.drawing.cadAnnotations = {d};
  st.drawing.cadAnnotationAttrs.resize(1);
  const CadAnnotation& is = st.drawing.cadAnnotations[0];
  REQUIRE(BeginDimGrip(st, 0, 1, 10.0, 0.0));
  ApplyDimGripPoint(st, 11.0, 2.0);  // AutoCAD leaves this label at (3, 6)
  CHECK(is.insX == 3.0);
  CHECK(is.insY == 6.0);
  ApplyDimGripPoint(st, 0.0, 0.0);
  CHECK(is.dimExt2X == 11.0);
  CHECK(is.dimExt2Y == 2.0);
  CHECK(is.rotationRad != 0.0);
  RestoreDimGripOriginal(st);
  CHECK(is.dimExt2X == 10.0);
  CHECK(is.rotationRad == 0.0);
  CHECK(is.dimSignedOffset == 6.0);
}
