// Object snap over every Document entity kind (issue #1700 phase 5). Each case seeds one entity,
// asks CadSnap::FindBest for one snap kind (the one-pick override, so the persistent toggles do not
// matter) at a cursor near the expected feature, and checks the point it lands on. The cases pin
// what each kind offers, so moving the candidates into Document's per-kind operation cannot change
// them silently.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CadBlocks.hpp"
#include "CadCommands.hpp"
#include "CadSnap.hpp"
#include <GoSurvey/Document/cadpiperun.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using Catch::Approx;
using SnapKind = CadSnap::Kind;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kTol = 0.5f;

CadSnap::Hit Snap(AppCommandState& st, double x, double y, SnapKind kind, CadSnap::SnapExclude exclude = {}) {
  return CadSnap::FindBest(x, y, st, true, kTol, exclude, nullptr, &kind);
}

void CheckHit(const CadSnap::Hit& h, SnapKind kind, double x, double y, double z) {
  INFO("hit valid=" << h.valid << " kind=" << static_cast<int>(h.kind) << " at (" << h.x << ", " << h.y << ", "
                    << h.z << ") expected (" << x << ", " << y << ", " << z << ")");
  REQUIRE(h.valid);
  CHECK(h.kind == kind);
  CHECK(h.x == Approx(x).margin(1e-6));
  CHECK(h.y == Approx(y).margin(1e-6));
  CHECK(h.z == Approx(z).margin(1e-6));
}

void SubmitLine(AppCommandState& st, const std::string& line, std::vector<std::string>& log) {
  char buf[512] = {};
  std::snprintf(buf, sizeof(buf), "%s", line.c_str());
  ProcessCommandLineSubmit(buf, static_cast<int>(sizeof(buf)), st, log);
}

/// A LINE in progress from (\p x, \p y): the reference point Perpendicular measures from.
void StartLineFrom(AppCommandState& st, double x, double y) {
  std::vector<std::string> log;
  REQUIRE(DispatchByPrimaryForTest("line", st, log));
  char pt[64];
  std::snprintf(pt, sizeof(pt), "%g,%g", x, y);
  SubmitLine(st, pt, log);
}

void AddLine(AppCommandState& st) {
  st.drawing.pushLine(CadLineRecord{10.0, 12.0, 3.0, 20.0, 12.0, 4.0});
  st.drawing.userLineAttrs.push_back(EntityAttributes{});
}

void AddBlockRef(AppCommandState& st) {
  CadBlockDefinition def;
  def.name = "UNITBLK";
  def.content.pushLine(CadLineRecord{0.0, 0.0, 0.0, 4.0, 2.0, 0.0});
  def.content.userLineAttrs.push_back(EntityAttributes{});
  def.content.pushCircle(CadCircleRecord{1.0, 1.0, 0.0, 0.5});
  def.content.userCircleAttrs.push_back(EntityAttributes{});
  st.drawing.blockDefs.push_back(def);
  CadBlockRef ref;
  ref.defName = "UNITBLK";
  ref.xf.x = 16.0;
  ref.xf.y = 12.0;
  ref.xf.z = 3.0;
  st.drawing.cadBlockRefs.push_back(ref);
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
}

void AddMultileader(AppCommandState& st) {
  CadMultileader ml;
  ml.pathXyz = {16.f, 12.f, 0.f, 19.f, 14.f, 0.f};
  ml.label.boxMinX = 19.4f;
  ml.label.boxMaxX = 21.f;
  ml.label.boxMinY = 13.8f;
  ml.label.boxMaxY = 14.2f;
  st.drawing.cadMultileaders.push_back(ml);
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
}

}  // namespace

TEST_CASE("Snap: a line offers its endpoints, midpoint, perpendicular foot and nearest point",
          "[snap][issue1700]") {
  AppCommandState st;
  AddLine(st);
  CheckHit(Snap(st, 10.2, 12.1, SnapKind::Endpoint), SnapKind::Endpoint, 10.0, 12.0, 3.0);
  CheckHit(Snap(st, 15.1, 12.1, SnapKind::Midpoint), SnapKind::Midpoint, 15.0, 12.0, 3.5);
  CheckHit(Snap(st, 13.0, 12.2, SnapKind::Nearest), SnapKind::Nearest, 13.0, 12.0, 3.3);
  CHECK_FALSE(Snap(st, 15.0, 12.0, SnapKind::Center).valid);
  StartLineFrom(st, 14.0, 20.0);
  CheckHit(Snap(st, 14.1, 12.1, SnapKind::Perpendicular), SnapKind::Perpendicular, 14.0, 12.0, 3.4);
}

TEST_CASE("Snap: a circle offers its centre from anywhere over it, and its quadrants", "[snap][issue1700]") {
  AppCommandState st;
  st.drawing.pushCircle(CadCircleRecord{16.0, 12.0, 3.0, 2.0});
  st.drawing.userCircleAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 17.5, 12.2, SnapKind::Center), SnapKind::Center, 16.0, 12.0, 3.0);
  CheckHit(Snap(st, 18.05, 12.05, SnapKind::Quadrant), SnapKind::Quadrant, 18.0, 12.0, 3.0);
  CheckHit(Snap(st, 16.05, 9.95, SnapKind::Quadrant), SnapKind::Quadrant, 16.0, 10.0, 3.0);
  CHECK_FALSE(Snap(st, 18.0, 12.0, SnapKind::Endpoint).valid);
  CHECK_FALSE(Snap(st, 30.0, 12.0, SnapKind::Center).valid);  // the cursor is well off the circle
}

TEST_CASE("Snap: an arc offers its ends, the quadrants inside its sweep and its chord midpoints",
          "[snap][issue1700]") {
  AppCommandState st;
  CadArc a;
  a.cx = 16.0;
  a.cy = 12.0;
  a.z = 3.0;
  a.r = 2.0;
  a.startRad = 0.f;
  a.sweepRad = static_cast<float>(0.5 * kPi);
  st.drawing.userArcs.push_back(a);
  st.drawing.userArcAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 18.1, 12.1, SnapKind::Endpoint), SnapKind::Endpoint, 18.0, 12.0, 3.0);
  CheckHit(Snap(st, 16.1, 14.1, SnapKind::Endpoint), SnapKind::Endpoint, 16.0, 14.0, 3.0);
  CheckHit(Snap(st, 16.05, 14.05, SnapKind::Quadrant), SnapKind::Quadrant, 16.0, 14.0, 3.0);
  CHECK_FALSE(Snap(st, 14.0, 12.0, SnapKind::Quadrant).valid);  // outside the sweep
  // Midpoint answers the midpoint of the sampled chord nearest the cursor (24 chords over the sweep).
  const double t0 = 11.0 / 24.0 * 0.5 * kPi, t1 = 12.0 / 24.0 * 0.5 * kPi;
  const double mx = 16.0 + 0.5 * 2.0 * (std::cos(t0) + std::cos(t1));
  const double my = 12.0 + 0.5 * 2.0 * (std::sin(t0) + std::sin(t1));
  CheckHit(Snap(st, mx - 0.01, my + 0.01, SnapKind::Midpoint), SnapKind::Midpoint, mx, my, 3.0);
}

TEST_CASE("Snap: an ellipse offers its centre from anywhere over it", "[snap][issue1700]") {
  AppCommandState st;
  CadEllipse el;
  el.cx = 16.0;
  el.cy = 12.0;
  el.z = 3.0;
  el.majVx = 3.f;
  el.majVy = 0.f;
  el.ratio = 0.5f;
  st.drawing.userEllipses.push_back(el);
  st.drawing.userEllAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 18.0, 12.3, SnapKind::Center), SnapKind::Center, 16.0, 12.0, 3.0);
  CHECK_FALSE(Snap(st, 16.0, 16.0, SnapKind::Center).valid);
}

TEST_CASE("Snap: a closed polyline offers its vertices, edge midpoints and geometric centre",
          "[snap][issue1700]") {
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 4};
  for (const CadPolyVertex& v : {CadPolyVertex{0.0, 0.0, 1.0}, CadPolyVertex{4.0, 0.0, 1.0},
                                 CadPolyVertex{4.0, 4.0, 1.0}, CadPolyVertex{0.0, 4.0, 1.0}})
    st.drawing.pushVertex(v);
  st.drawing.userPolylineVertsBulge = {0.f, 0.f, 0.f, 0.f};
  st.drawing.userPolylineVertsNormal = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
  st.drawing.userPolylineClosed = {1};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 3.9, 0.1, SnapKind::Endpoint), SnapKind::Endpoint, 4.0, 0.0, 1.0);
  CheckHit(Snap(st, 2.1, 0.1, SnapKind::Midpoint), SnapKind::Midpoint, 2.0, 0.0, 1.0);
  CheckHit(Snap(st, 0.1, 2.1, SnapKind::Midpoint), SnapKind::Midpoint, 0.0, 2.0, 1.0);  // the closing edge
  CheckHit(Snap(st, 3.0, 3.0, SnapKind::GeometricCenter), SnapKind::GeometricCenter, 2.0, 2.0, 1.0);
  CheckHit(Snap(st, 1.0, 0.2, SnapKind::Nearest), SnapKind::Nearest, 1.0, 0.0, 1.0);
}

TEST_CASE("Snap: a bulged polyline segment offers midpoints along its true arc", "[snap][issue1700]") {
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 2};
  st.drawing.pushVertex(CadPolyVertex{0.0, 0.0, 0.0});
  st.drawing.pushVertex(CadPolyVertex{4.0, 0.0, 0.0});
  st.drawing.userPolylineVertsBulge = {1.f, 0.f};  // a semicircle of radius 2 about (2, 0)
  st.drawing.userPolylineVertsNormal = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
  const CadSnap::Hit h = Snap(st, 2.0, -2.0, SnapKind::Midpoint);  // the bulge swings below the chord
  REQUIRE(h.valid);
  CHECK(std::hypot(h.x - 2.0, h.y) == Approx(2.0).margin(0.02));  // on (a chord just inside) the arc
  CHECK(h.y < -1.9);
  CHECK_FALSE(Snap(st, 2.0, 0.0, SnapKind::Midpoint).valid);  // the straight chord's midpoint is not offered
}

TEST_CASE("Snap: a spline offers its editable points and curve ends", "[snap][issue1700]") {
  AppCommandState st;
  CadSpline sp;
  sp.degree = 1;
  sp.ctrl = {{10.0, 12.0, 3.0}, {20.0, 14.0, 4.0}};
  sp.knots = {0.0, 0.0, 1.0, 1.0};
  st.drawing.cadSplines.push_back(sp);
  st.drawing.cadSplineAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 19.9, 13.9, SnapKind::Endpoint), SnapKind::Endpoint, 20.0, 14.0, 4.0);
  const double t = (5.0 * 10.0 + 1.2 * 2.0) / 104.0;  // the cursor's foot on (10,12,3)-(20,14,4)
  CheckHit(Snap(st, 15.0, 13.2, SnapKind::Nearest), SnapKind::Nearest, 10.0 + 10.0 * t, 12.0 + 2.0 * t, 3.0 + t);
}

TEST_CASE("Snap: a point offers Node and Endpoint", "[snap][issue1700]") {
  AppCommandState st;
  st.drawing.cadPoints.push_back(CadPoint{5.0, 6.0, 2.0});
  st.drawing.cadPointAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 5.1, 6.1, SnapKind::Node), SnapKind::Node, 5.0, 6.0, 2.0);
  CheckHit(Snap(st, 5.1, 6.1, SnapKind::Endpoint), SnapKind::Endpoint, 5.0, 6.0, 2.0);
}

TEST_CASE("Snap: a pipe run offers its end ports", "[snap][issue1700]") {
  AppCommandState st;
  CadPipeRun run;
  run.name = "P1";
  run.nominalSize = "4in";
  run.vertsXyz = {10.0, 12.0, 3.0, 20.0, 12.0, 4.0};
  st.drawing.cadPipeRuns.push_back(run);
  st.drawing.cadPipeRunAttrs.push_back(EntityAttributes{});
  CadPipeRunEndPort start, end;
  REQUIRE(CadPipeRunEndPorts(run, &start, &end));
  CheckHit(Snap(st, end.point.x - 0.1, end.point.y + 0.1, SnapKind::Endpoint), SnapKind::Endpoint, end.point.x,
           end.point.y, end.point.z);
}

TEST_CASE("Snap: a multileader offers its path vertices", "[snap][issue1700]") {
  AppCommandState st;
  AddMultileader(st);
  CheckHit(Snap(st, 18.9, 13.9, SnapKind::Endpoint), SnapKind::Endpoint, 19.0, 14.0, 0.0);
  CheckHit(Snap(st, 16.1, 12.1, SnapKind::Endpoint), SnapKind::Endpoint, 16.0, 12.0, 0.0);
}

TEST_CASE("Snap: an insert offers its insertion point and its block's ends, midpoints and centres",
          "[snap][issue1700]") {
  AppCommandState st;
  AddBlockRef(st);
  CheckHit(Snap(st, 16.1, 11.9, SnapKind::Endpoint), SnapKind::Endpoint, 16.0, 12.0, 3.0);
  CheckHit(Snap(st, 19.9, 13.9, SnapKind::Endpoint), SnapKind::Endpoint, 20.0, 14.0, 3.0);
  CheckHit(Snap(st, 18.1, 13.1, SnapKind::Midpoint), SnapKind::Midpoint, 18.0, 13.0, 3.0);
  CheckHit(Snap(st, 17.1, 13.1, SnapKind::Center), SnapKind::Center, 17.0, 13.0, 3.0);
}

TEST_CASE("Snap: a Position Marker's centre answers the survey-point and Center snaps", "[snap][issue1700]") {
  AppCommandState st;
  CadPositionMarker pm;
  pm.x = 5.0;
  pm.y = 6.0;
  pm.z = 2.0;
  st.drawing.cadPositionMarkers.push_back(pm);
  st.drawing.cadPositionMarkerAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 5.1, 6.1, SnapKind::SurveyCenter), SnapKind::SurveyCenter, 5.0, 6.0, 2.0);
  CheckHit(Snap(st, 5.1, 6.1, SnapKind::Center), SnapKind::Center, 5.0, 6.0, 2.0);
}

TEST_CASE("Snap: an isolated-out or excluded object offers nothing, whatever its kind", "[snap][issue1700]") {
  AppCommandState st;
  AddMultileader(st);
  AddBlockRef(st);
  st.drawing.cadPoints.push_back(CadPoint{5.0, 6.0, 2.0});
  st.drawing.cadPointAttrs.push_back(EntityAttributes{});
  st.drawing.cadMultileaderAttrs[0].id = 41;
  st.drawing.cadBlockRefAttrs[0].id = 42;
  st.drawing.cadPointAttrs[0].id = 43;

  SECTION("isolation hides it") {
    st.hiddenEntityIds = {41, 42, 43};
    CHECK_FALSE(Snap(st, 18.9, 13.9, SnapKind::Endpoint).valid);  // the multileader's vertex
    CHECK_FALSE(Snap(st, 16.1, 11.9, SnapKind::Endpoint).valid);  // the insertion point
    CHECK_FALSE(Snap(st, 5.1, 6.1, SnapKind::Node).valid);        // the point
  }
  SECTION("the exclusion drops just that object") {
    CadSnap::SnapExclude ex;
    ex.valid = true;
    ex.type = SelectedEntity::Type::BlockRef;
    ex.index = 0;
    CHECK_FALSE(Snap(st, 19.9, 13.9, SnapKind::Endpoint, ex).valid);  // the insert's segment end (20, 14)
    CheckHit(Snap(st, 19.9, 13.9, SnapKind::Endpoint), SnapKind::Endpoint, 20.0, 14.0, 3.0);
    CheckHit(Snap(st, 18.9, 13.9, SnapKind::Endpoint, ex), SnapKind::Endpoint, 19.0, 14.0, 0.0);  // others stay
  }
}

TEST_CASE("Snap: Nearest lands only on the drawn path", "[snap][issue1700]") {
  AppCommandState st;
  SECTION("not on an arc's sampled chords, which run inside the curve") {
    CadArc a;
    a.cx = 0.0;
    a.cy = 0.0;
    a.r = 500.0;
    a.sweepRad = static_cast<float>(kPi);
    st.drawing.userArcs.push_back(a);
    st.drawing.userArcAttrs.push_back(EntityAttributes{});
    CHECK_FALSE(Snap(st, 0.0, 499.5, SnapKind::Nearest).valid);
  }
  SECTION("along the cursor ray in an orbited view, on raised geometry") {
    st.drawing.pushLine(CadLineRecord{0.0, 0.0, 50.0, 10.0, 0.0, 50.0});
    st.drawing.userLineAttrs.push_back(EntityAttributes{});
    ray3d::Ray ray;
    ray.origin = {5.0, -10.0, 60.0};
    ray.dir = ray3d::Normalize(ray3d::Vec3{0.0, 10.0, -10.0});  // passes through (5, 0, 50)
    const SnapKind nearest = SnapKind::Nearest;
    const double t = -ray.origin.z / ray.dir.z;  // where the ray meets the work plane z = 0
    const ray3d::Vec3 onPlane = ray.at(t);
    const CadSnap::Hit h = CadSnap::FindBest(onPlane.x, onPlane.y, st, true, kTol, {}, &ray, &nearest);
    CheckHit(h, SnapKind::Nearest, 5.0, 0.0, 50.0);
  }
}

TEST_CASE("Snap: a flat elliptical arc offers midpoints only along the part it is drawn to", "[snap][issue1700]") {
  AppCommandState st;
  CadEllipse el;
  el.cx = 0.0;
  el.cy = 0.0;
  el.majVx = 4.f;
  el.majVy = 0.f;
  el.ratio = 0.5f;
  el.startRad = 0.f;
  el.sweepRad = static_cast<float>(0.5 * kPi);  // the first quadrant only
  st.drawing.userEllipses.push_back(el);
  st.drawing.userEllAttrs.push_back(EntityAttributes{});
  CHECK(Snap(st, 2.8, 1.4, SnapKind::Midpoint).valid);         // on the drawn quarter
  CHECK_FALSE(Snap(st, -2.8, -1.4, SnapKind::Midpoint).valid);  // the undrawn three quarters
}
