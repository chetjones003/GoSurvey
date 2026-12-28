// Object snap over every Document entity kind (issue #1700 phase 5). Each case seeds one entity,
// asks CadSnap::FindBest for one snap kind (the one-pick override, so the persistent toggles do not
// matter) at a cursor near the expected feature, and checks the point it lands on. The cases pin
// what each kind offers, so moving the candidates into Document's per-kind operation cannot change
// them silently.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CadBlocks.hpp"
#include "CadCommands.hpp"
#include "CadCommandsInternal.hpp"  // ComputeSelectionFromRect
#include "CadSnap.hpp"
#include <GoSurvey/Document/cadpiperun.hpp>

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using SnapKind = CadSnap::Kind;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTol = 0.5;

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
  ml.pathXyz = {16.0, 12.0, 0.0, 19.0, 14.0, 0.0};
  ml.label.boxMinX = 19.4;
  ml.label.boxMaxX = 21.0;
  ml.label.boxMinY = 13.8;
  ml.label.boxMaxY = 14.2;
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
  // Asked for by name, it is offered from anywhere on the line; as one running snap among others, only near the foot.
  CheckHit(Snap(st, 18.5, 12.2, SnapKind::Perpendicular), SnapKind::Perpendicular, 14.0, 12.0, 3.4);
  st.objectSnapPerpendicular = true;
  CHECK(CadSnap::FindBest(18.5, 12.2, st, true, kTol).kind != SnapKind::Perpendicular);
}

TEST_CASE("Snap: a circle offers its centre near the centre or rim, and its quadrants", "[snap][issue1700][snap-release]") {
  AppCommandState st;
  st.drawing.pushCircle(CadCircleRecord{16.0, 12.0, 3.0, 2.0});
  st.drawing.userCircleAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 16.2, 12.2, SnapKind::Center), SnapKind::Center, 16.0, 12.0, 3.0);
  CheckHit(Snap(st, 18.0, 12.0, SnapKind::Center), SnapKind::Center, 16.0, 12.0, 3.0);  // hovering the rim acquires center
  CHECK_FALSE(Snap(st, 17.0, 12.0, SnapKind::Center).valid);  // inside the circle, off both center and rim
  CheckHit(Snap(st, 18.05, 12.05, SnapKind::Quadrant), SnapKind::Quadrant, 18.0, 12.0, 3.0);
  CheckHit(Snap(st, 16.05, 9.95, SnapKind::Quadrant), SnapKind::Quadrant, 16.0, 10.0, 3.0);
  CHECK_FALSE(Snap(st, 18.0, 12.0, SnapKind::Endpoint).valid);
  CHECK_FALSE(Snap(st, 30.0, 12.0, SnapKind::Center).valid);  // the cursor is well off the circle
}

TEST_CASE("A running Center snap stacks a cylinder exactly on the front rim centre", "[snap][issue1794]") {
  AppCommandState st;
  std::vector<std::string> log;
  ucs::Ucs frame;
  frame.origin = {16.123456789, 12.987654321, 3.123456789};
  brep::Solid cylinder;
  REQUIRE(brep::MakeCylinder(frame, 2.0, 4.0, &cylinder, nullptr));
  st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(cylinder)));
  st.drawing.cadSolidAttrs.resize(1);
  RefreshSolidDisplayGeometry(st);
  REQUIRE(DispatchByPrimaryForTest("cylinder", st, log));

  const double x = frame.origin.x + 0.0007;
  const double y = frame.origin.y - 0.0007;
  const ray3d::Ray ray{{x, y, 20.0}, {0.0, 0.0, -1.0}};
  const auto hit = CadSnap::FindBest(x, y, st, true, 0.01, {}, &ray);
  CheckHit(hit, SnapKind::Center, frame.origin.x, frame.origin.y, frame.origin.z + 4.0);
  const ray3d::Ray rimRay{{frame.origin.x + 2.0, frame.origin.y, 20.0}, ray.dir};
  const auto center = SnapKind::Center;
  CheckHit(CadSnap::FindBest(rimRay.origin.x, rimRay.origin.y, st, true, 0.01, {}, &rimRay, &center),
           center, hit.x, hit.y, hit.z);
  st.objectSnap3dEnabled = false;
  CheckHit(CadSnap::FindBest(x, y, st, true, 0.01, {}, &ray), SnapKind::Center, hit.x, hit.y, hit.z);

  st.viewportSnapPickValid = true;
  st.viewportSnapPickLocalZ = hit.z;
  SubmitViewportPick(st, hit.x, hit.y, log, false, false, &ray);
  SubmitLine(st, "1", log);
  SubmitLine(st, "2", log);
  SubmitLine(st, "", log);
  REQUIRE(st.drawing.cadSolids.size() == 2);
  const auto& base = st.drawing.cadSolids.back()->recipe.frame.origin;
  CHECK(base.x == hit.x);
  CHECK(base.y == hit.y);
  CHECK(base.z == hit.z);
}

TEST_CASE("A one-shot Center snap acquires a frustum centre from its rim", "[snap][issue1794]") {
  AppCommandState st;
  ucs::Ucs frame;
  frame.origin = {16.0, 12.0, 3.0};
  brep::Solid frustum;
  REQUIRE(brep::MakeCone(frame, 2.0, 1.0, 4.0, &frustum, nullptr));
  st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(frustum)));
  st.drawing.cadSolidAttrs.resize(1);
  st.drawing.cadSolidAttrs[0].id = 42;
  st.objectSnapEnabled = false;
  st.objectSnapCenter = false;
  st.objectSnap3dEnabled = false;

  const ray3d::Vec3 rim{16.6, 12.8, 7.0};
  const auto towardCamera = ray3d::Normalize({0.0, -1.0, 2.0});
  const ray3d::Ray ray{ray3d::Add(rim, ray3d::Scale(towardCamera, 10.0)), ray3d::Scale(towardCamera, -1.0)};
  const auto center = SnapKind::Center;
  CheckHit(CadSnap::FindBest(rim.x, rim.y, st, true, 0.00001, {}, &ray, &center), center, 16.0, 12.0, 7.0);
  CHECK_FALSE(CadSnap::FindBest(rim.x, rim.y, st, true, 0.01, {}, &ray).valid);
  CHECK_FALSE(CadSnap::FindBest(16.0, 12.5, st, true, 0.01, {}, nullptr, &center).valid);
  st.hiddenEntityIds = {42};
  CHECK_FALSE(CadSnap::FindBest(rim.x, rim.y, st, true, 0.01, {}, &ray, &center).valid);
}

TEST_CASE("Snap: hovering a circle's outline snaps to its centre and hints it for tracking",
          "[snap][otrack]") {
  AppCommandState st;
  st.drawing.pushCircle(CadCircleRecord{16.0, 12.0, 3.0, 2.0});
  st.drawing.userCircleAttrs.push_back(EntityAttributes{});
  CadSnap::Hit hint;
  const CadSnap::Hit onRim = CadSnap::FindBest(18.3, 12.0, st, true, kTol, {}, nullptr, nullptr, &hint);
  CheckHit(onRim, SnapKind::Center, 16.0, 12.0, 3.0);
  CheckHit(hint, SnapKind::Center, 16.0, 12.0, 3.0);
  // A direct feature on the rim (such as Quadrant when enabled) still beats the rim-acquired centre.
  st.objectSnapQuadrant = true;
  CheckHit(CadSnap::FindBest(18.05, 12.05, st, true, kTol, {}, nullptr, nullptr, &hint),
           SnapKind::Quadrant, 18.0, 12.0, 3.0);
  st.objectSnapQuadrant = false;
  const CadSnap::Hit inside = CadSnap::FindBest(17.0, 12.0, st, true, kTol, {}, nullptr, nullptr, &hint);
  CHECK_FALSE(inside.valid);
  CHECK_FALSE(hint.valid);
  st.objectSnapCenter = false;
  const CadSnap::Hit disabled = CadSnap::FindBest(18.3, 12.0, st, true, kTol, {}, nullptr, nullptr, &hint);
  CHECK_FALSE(disabled.valid);
  CHECK_FALSE(hint.valid);  // no snap or hint for a snap that is turned off
}

TEST_CASE("Snap: OSNAP off turns off every running 2D snap, but not a one-pick override", "[snap][otrack]") {
  AppCommandState st;
  AddLine(st);
  st.objectSnapEnabled = false;
  CHECK_FALSE(CadSnap::FindBest(10.1, 12.1, st, true, kTol).valid);
  CheckHit(Snap(st, 10.1, 12.1, SnapKind::Endpoint), SnapKind::Endpoint, 10.0, 12.0, 3.0);
}

TEST_CASE("Tracking: the cursor locks onto paths through tracking points, and their crossing", "[snap][otrack]") {
  const std::vector<ray3d::Vec3> points{{10.0, 20.0, 1.0}, {30.0, 5.0, 2.0}};
  const CadSnap::TrackingHit none = CadSnap::FindTrackingAlignment(15.0, 12.0, points, 0.5);
  CHECK_FALSE(none.valid);
  const CadSnap::TrackingHit across = CadSnap::FindTrackingAlignment(15.0, 20.3, points, 0.5);
  REQUIRE(across.valid);
  CHECK(across.horizontalFrom == 0);
  CHECK(across.verticalFrom == -1);
  CHECK(across.x == Approx(15.0));
  CHECK(across.y == Approx(20.0));
  CHECK(across.z == Approx(1.0));
  const CadSnap::TrackingHit crossing = CadSnap::FindTrackingAlignment(30.2, 19.8, points, 0.5);
  REQUIRE(crossing.valid);
  CHECK(crossing.horizontalFrom == 0);
  CHECK(crossing.verticalFrom == 1);
  CHECK(crossing.x == Approx(30.0));
  CHECK(crossing.y == Approx(20.0));
}

TEST_CASE("Tracking: a path finds where it crosses an object, and the perpendicular foot", "[snap][otrack]") {
  AppCommandState st;
  st.drawing.pushLine(CadLineRecord{15.0, 10.0, 0.0, 15.0, 30.0, 0.0});
  st.drawing.userLineAttrs.push_back(EntityAttributes{});
  const std::vector<ray3d::Vec3> points{{10.0, 20.0, 0.0}};
  const CadSnap::TrackingHit crossing = CadSnap::FindTrackingAlignment(15.3, 20.2, points, 0.5, &st);
  REQUIRE(crossing.valid);
  CHECK(crossing.onFeature);
  CHECK(crossing.kind == SnapKind::Intersection);
  CHECK(crossing.x == Approx(15.0));
  CHECK(crossing.y == Approx(20.0));
  const CadSnap::TrackingHit plain = CadSnap::FindTrackingAlignment(17.0, 20.2, points, 0.5, &st);
  REQUIRE(plain.valid);
  CHECK_FALSE(plain.onFeature);
  CHECK(plain.x == Approx(17.0));
  StartLineFrom(st, 18.0, 5.0);
  const CadSnap::TrackingHit foot = CadSnap::FindTrackingAlignment(18.3, 20.1, points, 0.5, &st);
  REQUIRE(foot.valid);
  CHECK(foot.onFeature);
  CHECK(foot.kind == SnapKind::Perpendicular);
  CHECK(foot.x == Approx(18.0));
  CHECK(foot.y == Approx(20.0));
  st.objectSnapEnabled = false;
  CHECK_FALSE(CadSnap::FindTrackingAlignment(18.3, 20.1, points, 0.5, &st).onFeature);
}

TEST_CASE("Tracking: path features are ranked from the cursor, not from each other", "[snap][otrack]") {
  AppCommandState st;
  for (const double x : {15.4, 15.7}) {
    st.drawing.pushLine(CadLineRecord{x, 10.0, 0.0, x, 30.0, 0.0});
    st.drawing.userLineAttrs.push_back(EntityAttributes{});
  }
  const std::vector<ray3d::Vec3> points{{10.0, 20.0, 0.0}};
  const CadSnap::TrackingHit hit = CadSnap::FindTrackingAlignment(15.0, 20.1, points, 0.5, &st);
  REQUIRE(hit.onFeature);
  CHECK(hit.x == Approx(15.4));  // 15.7 is 0.7 from the cursor, outside the aperture
}

TEST_CASE("Snap: an arc offers its ends, the quadrants inside its sweep and its chord midpoints",
          "[snap][issue1700]") {
  AppCommandState st;
  CadArc a;
  a.cx = 16.0;
  a.cy = 12.0;
  a.z = 3.0;
  a.r = 2.0;
  a.startRad = 0.0;
  a.sweepRad = 0.5 * kPi;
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

TEST_CASE("Snap: an ellipse offers its centre only near the centre", "[snap][issue1700][snap-release]") {
  AppCommandState st;
  CadEllipse el;
  el.cx = 16.0;
  el.cy = 12.0;
  el.z = 3.0;
  el.majVx = 3.0;
  el.majVy = 0.0;
  el.ratio = 0.5;
  st.drawing.userEllipses.push_back(el);
  st.drawing.userEllAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 16.2, 12.2, SnapKind::Center), SnapKind::Center, 16.0, 12.0, 3.0);
  CHECK_FALSE(Snap(st, 18.0, 12.3, SnapKind::Center).valid);  // inside the ellipse, away from its centre
  CHECK_FALSE(Snap(st, 16.0, 16.0, SnapKind::Center).valid);
}

TEST_CASE("Snap: a closed polyline offers its vertices, edge midpoints and geometric centre",
          "[snap][issue1700]") {
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 4};
  for (const CadPolyVertex& v : {CadPolyVertex{0.0, 0.0, 1.0}, CadPolyVertex{4.0, 0.0, 1.0},
                                 CadPolyVertex{4.0, 4.0, 1.0}, CadPolyVertex{0.0, 4.0, 1.0}})
    st.drawing.pushVertex(v);
  st.drawing.userPolylineVertsBulge = {0.0, 0.0, 0.0, 0.0};
  st.drawing.userPolylineVertsNormal = {0.0, 0.0, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 1.0};
  st.drawing.userPolylineClosed = {1};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
  CheckHit(Snap(st, 3.9, 0.1, SnapKind::Endpoint), SnapKind::Endpoint, 4.0, 0.0, 1.0);
  CheckHit(Snap(st, 2.1, 0.1, SnapKind::Midpoint), SnapKind::Midpoint, 2.0, 0.0, 1.0);
  CheckHit(Snap(st, 0.1, 2.1, SnapKind::Midpoint), SnapKind::Midpoint, 0.0, 2.0, 1.0);  // the closing edge
  CheckHit(Snap(st, 2.2, 2.2, SnapKind::GeometricCenter), SnapKind::GeometricCenter, 2.0, 2.0, 1.0);
  CHECK_FALSE(Snap(st, 3.0, 3.0, SnapKind::GeometricCenter).valid);  // inside the loop, away from its centre
  CheckHit(Snap(st, 1.0, 0.2, SnapKind::Nearest), SnapKind::Nearest, 1.0, 0.0, 1.0);
}

TEST_CASE("Snap: a bulged polyline segment offers midpoints along its true arc", "[snap][issue1700]") {
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 2};
  st.drawing.pushVertex(CadPolyVertex{0.0, 0.0, 0.0});
  st.drawing.pushVertex(CadPolyVertex{4.0, 0.0, 0.0});
  st.drawing.userPolylineVertsBulge = {1.0, 0.0};  // a semicircle of radius 2 about (2, 0)
  st.drawing.userPolylineVertsNormal = {0.0, 0.0, 1.0, 0.0, 0.0, 1.0};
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
    a.sweepRad = kPi;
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
  el.majVx = 4.0;
  el.majVy = 0.0;
  el.ratio = 0.5;
  el.startRad = 0.0;
  el.sweepRad = 0.5 * kPi;  // the first quadrant only
  st.drawing.userEllipses.push_back(el);
  st.drawing.userEllAttrs.push_back(EntityAttributes{});
  CHECK(Snap(st, 2.8, 1.4, SnapKind::Midpoint).valid);         // on the drawn quarter
  CHECK_FALSE(Snap(st, -2.8, -1.4, SnapKind::Midpoint).valid);  // the undrawn three quarters
}

// --- Hit distance (issue #1700 phase 5b): the nearest object a click picks ------------------------

namespace {

SelectedEntity::Type PickedType(AppCommandState& st, double x, double y, int* index = nullptr) {
  SelectedEntity e{};
  double d2 = 0.0;
  if (!PickClosestCadEntity(st, x, y, kTol, &e, &d2))
    return static_cast<SelectedEntity::Type>(255);
  if (index)
    *index = e.index;
  return e.type;
}

constexpr auto kNone = static_cast<SelectedEntity::Type>(255);

}  // namespace

TEST_CASE("Pick: each kind is hit near its drawn path and missed away from it", "[snap][pick][issue1700]") {
  AppCommandState st;
  AddLine(st);                                                             // (10,12)-(20,12)
  st.drawing.pushCircle(CadCircleRecord{40.0, 12.0, 0.0, 2.0});            // rim at x 42
  st.drawing.userCircleAttrs.push_back(EntityAttributes{});
  CadArc a;
  a.cx = 60.0;
  a.cy = 12.0;
  a.r = 2.0;
  a.sweepRad = 0.5 * kPi;  // the quarter from (62,12) to (60,14)
  st.drawing.userArcs.push_back(a);
  st.drawing.userArcAttrs.push_back(EntityAttributes{});
  st.drawing.cadPoints.push_back(CadPoint{80.0, 12.0, 0.0});
  st.drawing.cadPointAttrs.push_back(EntityAttributes{});
  AddMultileader(st);  // path (16,12)-(19,14), label box x 19.4..21
  AddBlockRef(st);     // insertion (16,12,3), segment to (20,14)

  using T = SelectedEntity::Type;
  CHECK(PickedType(st, 12.0, 12.2) == T::LineSeg);
  CHECK(PickedType(st, 42.2, 12.0) == T::Circle);
  CHECK(PickedType(st, 40.0, 12.0) == kNone);  // the circle's middle is not on it
  CHECK(PickedType(st, 61.414, 13.414) == T::Arc);
  CHECK(PickedType(st, 58.0, 12.0) == kNone);  // the rest of the arc's circle
  CHECK(PickedType(st, 80.1, 12.1) == T::Point);
  CHECK(PickedType(st, 20.5, 14.0) == T::Multileader);  // inside the label box
  CHECK(PickedType(st, 21.0, 15.5) == kNone);

  SECTION("isolation hides an object from the pick") {
    st.drawing.userCircleAttrs[0].id = 51;
    st.hiddenEntityIds = {51};
    CHECK(PickedType(st, 42.2, 12.0) == kNone);
  }
}

TEST_CASE("Pick: a bulged polyline is hit on its arc, not its chord", "[snap][pick][issue1700]") {
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 2};
  st.drawing.pushVertex(CadPolyVertex{0.0, 0.0, 0.0});
  st.drawing.pushVertex(CadPolyVertex{4.0, 0.0, 0.0});
  st.drawing.userPolylineVertsBulge = {1.0, 0.0};  // a semicircle of radius 2 about (2, 0), below
  st.drawing.userPolylineVertsNormal = {0.0, 0.0, 1.0, 0.0, 0.0, 1.0};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
  CHECK(PickedType(st, 2.0, -2.1) == SelectedEntity::Type::Polyline);
  CHECK(PickedType(st, 2.0, 0.0) == kNone);
}

// --- Intersection snaps (issue #1700 phase 5b) -------------------------------------------------

TEST_CASE("Snap: Intersection uses each kind's exact path and skips hidden objects", "[snap][issue1700]") {
  AppCommandState st;
  st.drawing.pushLine(CadLineRecord{-5.0, -2.0, 0.0, 5.0, -2.0, 0.0});  // y = -2 across everything below
  st.drawing.userLineAttrs.push_back(EntityAttributes{});

  SECTION("a polyline bulge meets the line on its arc, not on its chord") {
    st.drawing.userPolylineOffsets = {0, 2};
    st.drawing.pushVertex(CadPolyVertex{-3.0, 0.0, 0.0});
    st.drawing.pushVertex(CadPolyVertex{3.0, 0.0, 0.0});
    st.drawing.userPolylineVertsBulge = {1.0, 0.0};  // radius 3 about the origin, swinging below
    st.drawing.userPolylineVertsNormal = {0.0, 0.0, 1.0, 0.0, 0.0, 1.0};
    st.drawing.userPolylineClosed = {0};
    st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
    const double x = std::sqrt(9.0 - 4.0);  // where y = -2 meets the radius-3 circle
    CheckHit(Snap(st, x + 0.1, -2.1, SnapKind::Intersection), SnapKind::Intersection, x, -2.0, 0.0);
  }
  SECTION("an elliptical arc meets the line only where it is drawn") {
    CadEllipse el;
    el.majVx = 4.0;
    el.ratio = 0.75;  // minor 3: crosses y = -2 at x = +/-4*sqrt(1 - 4/9)
    el.startRad = 0.0;
    el.sweepRad = kPi;  // the upper half only, so it never reaches y = -2
    st.drawing.userEllipses.push_back(el);
    st.drawing.userEllAttrs.push_back(EntityAttributes{});
    const double x = 4.0 * std::sqrt(1.0 - 4.0 / 9.0);
    CHECK_FALSE(Snap(st, x, -2.0, SnapKind::Intersection).valid);
  }
  SECTION("an isolated-out object takes no part") {
    st.drawing.pushLine(CadLineRecord{0.0, -5.0, 0.0, 0.0, 5.0, 0.0});
    st.drawing.userLineAttrs.push_back(EntityAttributes{});
    CheckHit(Snap(st, 0.1, -2.1, SnapKind::Intersection), SnapKind::Intersection, 0.0, -2.0, 0.0);
    st.drawing.userLineAttrs[1].id = 61;
    st.hiddenEntityIds = {61};
    CHECK_FALSE(Snap(st, 0.1, -2.1, SnapKind::Intersection).valid);
  }
}

TEST_CASE("Pick: ellipses, splines, tables and Position Markers", "[snap][pick][issue1700]") {
  AppCommandState st;
  using T = SelectedEntity::Type;
  SECTION("an ellipse on its curve") {
    CadEllipse el;
    el.majVx = 4.0;
    el.ratio = 0.5;
    st.drawing.userEllipses.push_back(el);
    st.drawing.userEllAttrs.push_back(EntityAttributes{});
    CHECK(PickedType(st, 0.0, 2.1) == T::Ellipse);
    CHECK(PickedType(st, 0.0, 0.0) == kNone);
  }
  SECTION("a spline on its curve") {
    CadSpline sp;
    sp.degree = 1;
    sp.ctrl = {{10.0, 12.0, 3.0}, {20.0, 14.0, 4.0}};
    sp.knots = {0.0, 0.0, 1.0, 1.0};
    st.drawing.cadSplines.push_back(sp);
    st.drawing.cadSplineAttrs.push_back(EntityAttributes{});
    CHECK(PickedType(st, 15.0, 13.1) == T::Spline);
    CHECK(PickedType(st, 15.0, 15.0) == kNone);
  }
  SECTION("a table anywhere inside it") {
    CadTable t;
    t.insX = 16.0;
    t.insY = 12.0;
    t.width = 4.0;
    t.height = 2.0;
    t.cols = 2;
    t.cells = {"A", "B"};
    st.drawing.cadTables.push_back(t);
    st.drawing.cadTableAttrs.push_back(EntityAttributes{});
    CHECK(PickedType(st, 18.0, 11.0) == T::Table);  // the body runs down from the insertion
    CHECK(PickedType(st, 25.0, 11.0) == kNone);
  }
  SECTION("a Position Marker inside its circle") {
    CadPositionMarker pm;
    pm.x = 5.0;
    pm.y = 6.0;
    st.drawing.cadPositionMarkers.push_back(pm);
    st.drawing.cadPositionMarkerAttrs.push_back(EntityAttributes{});
    CHECK(PickedType(st, 5.0, 6.0) == T::PositionMarker);
    CHECK(PickedType(st, 5.0 + PositionMarkerRadiusWorld(st) + 2.0, 6.0) == kNone);
  }
}

TEST_CASE("Pick: an orbited click measures from the cursor ray", "[snap][pick][issue1700]") {
  AppCommandState st;
  st.drawing.pushLine(CadLineRecord{0.0, 0.0, 50.0, 10.0, 0.0, 50.0});
  st.drawing.userLineAttrs.push_back(EntityAttributes{});
  ray3d::Ray ray;
  ray.origin = {5.0, -10.0, 60.0};
  ray.dir = ray3d::Normalize(ray3d::Vec3{0.0, 10.0, -10.0});  // through (5, 0, 50)
  const ray3d::Vec3 onPlane = ray.at(-ray.origin.z / ray.dir.z);
  SelectedEntity e{};
  double d2 = 0.0;
  REQUIRE(PickClosestCadEntity(st, onPlane.x, onPlane.y, kTol, &e, &d2, &ray));
  CHECK(e.type == SelectedEntity::Type::LineSeg);
  CHECK(d2 == Approx(0.0).margin(1e-9));
  CHECK_FALSE(PickClosestCadEntity(st, onPlane.x, onPlane.y, kTol, &e, &d2));  // in plan it is 50 away
}

TEST_CASE("Pick: two equally near objects resolve in the order they always did", "[snap][pick][issue1700]") {
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 2};
  st.drawing.pushVertex(CadPolyVertex{0.0, 0.0, 0.0});
  st.drawing.pushVertex(CadPolyVertex{4.0, 0.0, 0.0});
  st.drawing.userPolylineVertsBulge = {0.0, 0.0};
  st.drawing.userPolylineVertsNormal = {0.0, 0.0, 1.0, 0.0, 0.0, 1.0};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
  st.drawing.cadPoints.push_back(CadPoint{0.0, 0.0, 0.0});  // on the polyline's first vertex
  st.drawing.cadPointAttrs.push_back(EntityAttributes{});
  CHECK(PickedType(st, 0.0, 0.1) == SelectedEntity::Type::Point);
}

TEST_CASE("Snap: an object being dragged offers no intersections of its own", "[snap][issue1700]") {
  AppCommandState st;
  st.drawing.pushLine(CadLineRecord{-5.0, 0.0, 0.0, 5.0, 0.0, 0.0});
  st.drawing.pushLine(CadLineRecord{0.0, -5.0, 0.0, 0.0, 5.0, 0.0});
  st.drawing.userLineAttrs.resize(2);
  CadSnap::SnapExclude ex;
  ex.valid = true;
  ex.type = SelectedEntity::Type::LineSeg;
  ex.index = 1;
  CheckHit(Snap(st, 0.1, 0.1, SnapKind::Intersection), SnapKind::Intersection, 0.0, 0.0, 0.0);
  CHECK_FALSE(Snap(st, 0.1, 0.1, SnapKind::Intersection, ex).valid);
}

TEST_CASE("Snap: a grip drag leaves out the polyline it reshapes and the lines joined to it", "[snap]") {
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 3};
  st.drawing.pushVertex(CadPolyVertex{0.0, 10.0, 0.0});
  st.drawing.pushVertex(CadPolyVertex{0.0, 0.0, 0.0});
  st.drawing.pushVertex(CadPolyVertex{10.0, 0.0, 0.0});
  st.drawing.userPolylineVertsBulge = {0.0, 0.0, 0.0};
  st.drawing.userPolylineVertsNormal = {0.0, 0.0, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 1.0};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
  st.drawing.pushLine(CadLineRecord{0.0, 0.0, 0.0, -7.0, -7.0, 0.0});
  st.drawing.userLineAttrs.resize(1);
  st.entityGripMoveActive = true;
  st.entityGripType = SelectedEntity::Type::Polyline;
  st.entityGripEntityIndex = 0;
  st.entityGripWhich = 1;
  CheckHit(Snap(st, 0.1, 0.1, SnapKind::Endpoint), SnapKind::Endpoint, 0.0, 0.0, 0.0);  // the line's own end
  st.entityGripCompanions.push_back({SelectedEntity::Type::LineSeg, 0, 0});
  CHECK_FALSE(Snap(st, 0.1, 0.1, SnapKind::Endpoint).valid);
  CHECK_FALSE(Snap(st, 0.1, 0.1, SnapKind::Intersection).valid);  // where its two segments meet
}

// --- Window and crossing selection (issue #1700 phase 5c) -----------------------------------------

namespace {

/// Box-select from (x0,y0) to (x1,y1) on a fresh selection; returns how many objects it picked.
size_t BoxSelect(AppCommandState& st, double x0, double y0, double x1, double y1, bool window) {
  st.selection.clear();
  ComputeSelectionFromRect(st, x0, y0, 0.0, x1, y1, 0.0, /*subtract=*/false, window);
  return st.selection.size();
}

}  // namespace

TEST_CASE("Box select: each kind by window (all inside) and crossing (any touching)", "[snap][select][issue1700]") {
  AppCommandState st;
  SECTION("a line") {
    AddLine(st);  // (10,12)-(20,12)
    CHECK(BoxSelect(st, 9, 11, 21, 13, true) == 1);
    CHECK(BoxSelect(st, 9, 11, 15, 13, true) == 0);
    CHECK(BoxSelect(st, 9, 11, 15, 13, false) == 1);
  }
  SECTION("a circle, exactly in plan") {
    st.drawing.pushCircle(CadCircleRecord{0.0, 0.0, 0.0, 2.0});
    st.drawing.userCircleAttrs.push_back(EntityAttributes{});
    CHECK(BoxSelect(st, -2.1, -2.1, 2.1, 2.1, true) == 1);
    CHECK(BoxSelect(st, -1.0, -1.0, 1.0, 1.0, false) == 0);  // inside the hollow circle
    CHECK(BoxSelect(st, 1.5, -0.5, 3.0, 0.5, false) == 1);
  }
  SECTION("an arc by the curve it draws") {
    CadArc a;
    a.r = 2.0;
    a.sweepRad = kPi;  // the upper half
    st.drawing.userArcs.push_back(a);
    st.drawing.userArcAttrs.push_back(EntityAttributes{});
    CHECK(BoxSelect(st, -2.1, -0.1, 2.1, 2.1, true) == 1);
    CHECK(BoxSelect(st, -1.0, -2.0, 1.0, -1.0, false) == 0);  // under it, where its circle would be
  }
  SECTION("a point, a table and an insert") {
    st.drawing.cadPoints.push_back(CadPoint{5.0, 6.0, 0.0});
    st.drawing.cadPointAttrs.push_back(EntityAttributes{});
    CadTable t;
    t.insX = 16.0;
    t.insY = 12.0;
    t.width = 4.0;
    t.height = 2.0;
    t.cols = 2;
    t.cells = {"A", "B"};
    st.drawing.cadTables.push_back(t);
    st.drawing.cadTableAttrs.push_back(EntityAttributes{});
    CHECK(BoxSelect(st, 4, 5, 6, 7, true) == 1);
    CHECK(BoxSelect(st, 15, 9, 21, 13, true) == 1);   // the whole table
    CHECK(BoxSelect(st, 15, 9, 17, 13, false) == 1);  // touching it
    CHECK(BoxSelect(st, 15, 9, 17, 13, true) == 0);
  }
}

TEST_CASE("Lasso select: what counts is the drawn outline, not its bounds", "[snap][select]") {
  AppCommandState st;
  AddLine(st);  // (10,12)-(20,12)
  const auto pick = [&](const std::vector<ray3d::Vec3>& lasso, bool window) {
    st.selection.clear();
    ComputeSelectionFromRect(st, 0, 0, 0, 0, 0, 0, false, window, false, nullptr, 0, 0, &lasso);
    return st.selection.size();
  };
  const std::vector<ray3d::Vec3> around{{9, 11, 0}, {21, 11, 0}, {21, 13, 0}, {9, 13, 0}};
  CHECK(pick(around, true) == 1);
  // A U with its opening upward, both ends of the line in its arms: no window, but a crossing.
  const std::vector<ray3d::Vec3> u{{9, 5, 0}, {21, 5, 0}, {21, 13, 0}, {19, 13, 0}, {19, 7, 0}, {11, 7, 0}, {11, 13, 0}, {9, 13, 0}};
  CHECK(pick(u, true) == 0);
  CHECK(pick(u, false) == 1);
  // The line lies in the corner the triangle leaves out of its bounds.
  const std::vector<ray3d::Vec3> beside{{9, 0, 0}, {30, 0, 0}, {30, 13, 0}};
  CHECK(pick(beside, false) == 0);

  st.drawing.userLinesFlat.clear();
  st.drawing.userLineAttrs.clear();
  st.drawing.pushCircle(CadCircleRecord{0.0, 0.0, 0.0, 2.0});
  st.drawing.userCircleAttrs.push_back(EntityAttributes{});
  CHECK(pick({{-3, -3, 0}, {3, -3, 0}, {3, 3, 0}, {-3, 3, 0}}, true) == 1);
  CHECK(pick({{-3, -3, 0}, {3, -3, 0}, {3, 3, 0}}, true) == 0);   // cut by the lasso's closing side
  CHECK(pick({{-3, -3, 0}, {3, -3, 0}, {3, 3, 0}}, false) == 1);
  CHECK(pick({{-.5, -.5, 0}, {.5, -.5, 0}, {0, .5, 0}}, false) == 0);  // inside the hollow circle
}

TEST_CASE("Box select: a window must enclose a polyline's bulge too", "[snap][select][issue1700]") {
  AppCommandState st;
  st.drawing.userPolylineOffsets = {0, 2};
  st.drawing.pushVertex(CadPolyVertex{0.0, 0.0, 0.0});
  st.drawing.pushVertex(CadPolyVertex{4.0, 0.0, 0.0});
  st.drawing.userPolylineVertsBulge = {1.0, 0.0};  // swings down to y = -2
  st.drawing.userPolylineVertsNormal = {0.0, 0.0, 1.0, 0.0, 0.0, 1.0};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs.push_back(EntityAttributes{});
  CHECK(BoxSelect(st, -0.5, -1.0, 4.5, 1.0, true) == 0);   // both vertices inside, the arc is not
  CHECK(BoxSelect(st, -0.5, -2.5, 4.5, 1.0, true) == 1);
  CHECK(BoxSelect(st, 1.5, -2.5, 2.5, -1.5, false) == 1);  // a crossing box on the bulge alone
}

TEST_CASE("Box select: a tilted circle is selected by the rim it draws, even in plan", "[snap][select][issue1700]") {
  AppCommandState st;
  st.drawing.pushCircle(CadCircleRecord{0.0, 0.0, 0.0, 2.0});
  st.drawing.userCircleAttrs.push_back(EntityAttributes{});
  st.drawing.userCircleNormals = {1.0, 0.0, 0.0};  // standing up: in plan it is the segment x = 0
  CHECK(BoxSelect(st, -0.1, -2.1, 0.1, 2.1, true) == 1);
  CHECK(BoxSelect(st, 1.5, -0.5, 2.5, 0.5, false) == 0);  // where a flat circle's rim would be
}

TEST_CASE("Box select: ellipses, inserts and a circle drawn with a -Z normal", "[snap][select][issue1700]") {
  AppCommandState st;
  SECTION("an ellipse by its curve") {
    CadEllipse el;
    el.majVx = 4.0;
    el.ratio = 0.5;
    st.drawing.userEllipses.push_back(el);
    st.drawing.userEllAttrs.push_back(EntityAttributes{});
    CHECK(BoxSelect(st, -4.1, -2.1, 4.1, 2.1, true) == 1);
    CHECK(BoxSelect(st, -1.0, -1.0, 1.0, 1.0, false) == 0);  // inside the hollow oval
  }
  SECTION("an insert by its block's box") {
    AddBlockRef(st);  // content from (16,12) to (20,14)
    CHECK(BoxSelect(st, 15, 11, 21, 15, true) == 1);
    CHECK(BoxSelect(st, 15, 11, 18, 15, true) == 0);
    CHECK(BoxSelect(st, 15, 11, 18, 15, false) == 1);
  }
  SECTION("a -Z circle keeps the exact plan test") {
    st.drawing.pushCircle(CadCircleRecord{0.0, 0.0, 0.0, 1000.0});
    st.drawing.userCircleAttrs.push_back(EntityAttributes{});
    st.drawing.userCircleNormals = {0.0, 0.0, -1.0};
    // A crossing box just touching the rim between two of a 48-chord rim's vertices.
    const double a = 1000.0 * std::cos(3.75 * kPi / 180.0);
    CHECK(BoxSelect(st, a - 1.0, 999.0 * std::sin(3.75 * static_cast<double>(kPi) / 180.0) - 1.0, a + 5.0,
                    999.0 * std::sin(3.75 * static_cast<double>(kPi) / 180.0) + 1.0, false) == 1);
  }
}

TEST_CASE("Box select: a point at survey coordinates is tested without float rounding", "[snap][select][issue1700]") {
  AppCommandState st;
  st.drawing.cadPoints.push_back(CadPoint{500000.01, 5.0, 0.0});  // rounds to 500000 as a float
  st.drawing.cadPointAttrs.push_back(EntityAttributes{});
  CHECK(BoxSelect(st, 499999.0, 0.0, 500000.0, 10.0, true) == 0);
  CHECK(BoxSelect(st, 499999.0, 0.0, 500000.0, 10.0, false) == 0);
}

TEST_CASE("Box select finds a mirrored PDF underlay where its page is drawn", "[pdf][select][issue1700]") {
  AppCommandState st;
  PdfAttachment pdf;
  pdf.filePath = "test.pdf";
  pdf.insertX = 16.0;
  pdf.insertY = 12.0;
  pdf.pageWidthPts = 4.0;
  pdf.pageHeightPts = 3.0;
  pdf.mirrored = true;  // the page runs left of its insertion: x in [12, 16]
  st.drawing.pdfAttachments.push_back(pdf);
  double px = 0.0, py = 0.0;
  PdfWorldToPage(pdf, 13.0, 13.0, &px, &py);  // inside the drawn page
  CHECK(px == Catch::Approx(3.0));
  CHECK(py == Catch::Approx(1.0));
  CHECK(BoxSelect(st, 11.5, 11.5, 16.5, 15.5, true) == 1);
  CHECK(BoxSelect(st, 16.5, 11.5, 20.5, 15.5, false) == 0);  // where an unmirrored page would be
}

TEST_CASE("Box select: a text standing upright is found where it shows in a side view (issue #1700)",
          "[snap][select][issue1700]") {
  // ROTATE3D Y 90 stands "AB" up in the plane x = 0: it spans y 12..13 and z -16..-17 or so, a sliver
  // in plan, so its plan box is nowhere near where it shows from the side.
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 1.f;
  CadAnnotation u;
  u.kind = CadAnnotation::Kind::Text;
  u.text = "AB";
  u.plottedHeightInches = 1.0;
  u.insX = 12.0;
  u.insY = -16.0;
  u.rotationRad = -3.14159265358979323846 / 2.0;
  u.nx = 1.0;
  u.ny = 0.0;
  u.nz = 0.0;
  st.drawing.cadAnnotations.push_back(u);
  st.drawing.cadAnnotationAttrs.push_back(EntityAttributes{});
  for (const double azimuth : {0.0, 90.0}) {
    INFO("azimuth " << azimuth);
    Camera cam = Camera::Plan(0.0, 12.5, 10.0);
    cam.targetZ = -16.5;
    cam.azimuthDeg = azimuth;
    cam.elevationDeg = 0.f;
    st.selection.clear();
    // A small crossing box around the middle of the text, as seen from the side.
    ComputeSelectionFromRect(st, -0.2, 12.3, -16.7, 0.2, 12.7, -16.3, /*subtract=*/false,
                             /*windowMode=*/false, false, &cam, 1000.0, 1000.0);
    CHECK(st.selection.size() == 1);
  }
}
