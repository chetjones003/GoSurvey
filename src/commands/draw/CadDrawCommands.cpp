#include "CadCommandsInternal.hpp"
#include "draw/CadDrawInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Document/HatchGeom.hpp>
#include "HatchPattern.hpp"
#include <GoSurvey/Geometry/HatchBoundary.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Geometry/spline.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

bool ComputeCircumcircle(double ax, double ay, double bx, double by, double cx, double cy, double* ox, double* oy,
                         double* r) {
  const double dax = static_cast<double>(ax);
  const double day = static_cast<double>(ay);
  const double dbx = static_cast<double>(bx);
  const double dby = static_cast<double>(by);
  const double dcx = static_cast<double>(cx);
  const double dcy = static_cast<double>(cy);
  const double d = 2.0 * (dax * (dby - dcy) + dbx * (dcy - day) + dcx * (day - dby));
  if (std::fabs(d) < 1e-6)
    return false;
  const double a2 = dax * dax + day * day;
  const double b2 = dbx * dbx + dby * dby;
  const double c2 = dcx * dcx + dcy * dcy;
  const double ux = (a2 * (dby - dcy) + b2 * (dcy - day) + c2 * (day - dby)) / d;
  const double uy = (a2 * (dcx - dbx) + b2 * (dax - dcx) + c2 * (dbx - dax)) / d;
  const double dx = ux - dax;
  const double dy = uy - day;
  *ox = ux;
  *oy = uy;
  *r = std::sqrt(dx * dx + dy * dy);
  return true;
}

/// Place measurement text on the far side of the dimension line from the measured chord (CAD "above" the dim line).

// WorkPlaneAnchoredAt and ActiveDrawPlaneNormal moved to CadCommands.hpp as
// CadWorkPlaneAnchoredAt / CadActiveDrawPlaneNormal (REQ-312). The rubber-band preview has to
// resolve the same plane the commit will, and it lives in another translation unit.

void CommitCircle(AppCommandState& st, double cx, double cy, double cz, double r, double nx, double ny, double nz,
                  std::vector<std::string>& log) {
  // The radius is DERIVED from the distance between two points the user supplied, so it can be out of
  // range while the typed text parsed: a garbage centre at 1e38 gives a 1e38 radius. Issue #59,
  // REQ-204 ("no coordinate is NaN or infinite") and REQ-201 (the refusal is reported, not swallowed).
  //
  // This must come BEFORE the radius-too-small test, which cannot do the job: `inf < 1e-5f` is false
  // and every comparison against NaN is false, so both slipped straight through it into the store.
  if (!CadCoord::IsStorablePoint(cx, cy) || !CadCoord::IsStorableMagnitude(r)) {
    log.push_back("Circle rejected — the center or radius is not a finite number in the supported range.");
    return;
  }
  // The plane gets the same treatment, and for the same reason: a normal that is NaN or zero-length
  // does not fail loudly, it makes `ucs::FromNormal` refuse and every consumer silently fall back to
  // a different plane than the one the user drew on (REQ-201).
  if (!std::isfinite(cz) || !std::isfinite(nx) || !std::isfinite(ny) || !std::isfinite(nz) ||
      (nx * nx + ny * ny + nz * nz) < 1e-12) {
    log.push_back("Circle rejected — the work plane is not a valid plane.");
    return;
  }
  if (r < 1e-5) {
    log.push_back("Circle radius too small.");
    return;
  }
  PushUndoSnapshot(st, "Circle");
  if (PaperLayout* L = ActivePaperGeometryTarget(st)) {
    // Paper-space CIRCLE (REQ-039): centre + radius are paper inches; commit to the layout's
    // paper store, matching the shape CommitPolylineDraft uses for POLYLINE (issue #84/#86).
    // A sheet is 2D (ADR-025 (g)), so the plane never reaches it.
    L->paperCircles.push_back(cx);
    L->paperCircles.push_back(cy);
    L->paperCircles.push_back(r);
    L->paperCircleAttrs.push_back(MakeNewEntityAttrs(st));
  } else {
    // A new circle lands on the active work plane (REQ-058) — the ELEV command moves it.
    st.drawing.pushCircle(CadCircleRecord{cx, cy, cz, r});
    st.drawing.userCircleAttrs.push_back(MakeNewEntityAttrs(st));
    PushCircleNormal(st.drawing.userCircleNormals, nx, ny, nz);
  }
  BumpCadGpuCache(st);
  stepengine::EndSession(st);
  log.push_back("Circle complete.");
}



bool ParseRadiusOrDiameter(const std::string& raw, double* radiusOut, std::vector<std::string>& log,
                           int insUnits = 2, bool usSurveyFoot = false) {
  std::string s = StringUtil::trimCopy(raw);
  if (s.empty())
    return false;
  std::string low = StringUtil::toLowerAsciiCopy(s);
  if (!low.empty() && low[0] == 'd') {
    double dia = 0.0;
    if (!ParseOneFloat(low.substr(1), &dia, insUnits, usSurveyFoot)) {
      log.push_back("Expected diameter after D (e.g. D 40 or D40).");
      return false;
    }
    if (dia <= 0.0) {
      log.push_back("Diameter must be positive.");
      return false;
    }
    *radiusOut = dia * 0.5;
    return true;
  }
  if (!ParseOneFloat(s, radiusOut, insUnits, usSurveyFoot)) {
    log.push_back("Expected a radius (number) or D + diameter.");
    return false;
  }
  if (*radiusOut <= 0.0) {
    log.push_back("Radius must be positive.");
    return false;
  }
  return true;
}

void ExecuteCenterMarkFromSelection(AppCommandState& st, std::vector<std::string>& log) {
  struct Mark { double x, y, z, radius; };
  std::vector<Mark> marks;
  for (const SelectedEntity& entity : st.selection) {
    if (entity.type == SelectedEntity::Type::Circle && entity.index >= 0 &&
        static_cast<std::size_t>(entity.index) < st.drawing.circleCount()) {
      const CadCircleRecord c = st.drawing.circle(static_cast<std::size_t>(entity.index));
      marks.push_back({c.cx, c.cy, c.cz, c.r});
    } else if (entity.type == SelectedEntity::Type::Arc && entity.index >= 0 &&
               static_cast<std::size_t>(entity.index) < st.drawing.userArcs.size()) {
      const CadArc& arc = st.drawing.userArcs[static_cast<std::size_t>(entity.index)];
      marks.push_back({arc.cx, arc.cy, arc.z, arc.r});
    }
  }
  if (marks.empty()) { log.push_back("CENTERMARK — select one or more circles/arcs first, then run CENTERMARK."); return; }
  PushUndoSnapshot(st, "CENTERMARK");
  for (const Mark& mark : marks) {
    const double half = std::max(mark.radius * 0.18, 0.01);
    const double gap = half * 0.16;
    st.drawing.pushLine(CadLineRecord{mark.x - half, mark.y, mark.z, mark.x - gap, mark.y, mark.z});
    st.drawing.pushLine(CadLineRecord{mark.x + gap, mark.y, mark.z, mark.x + half, mark.y, mark.z});
    st.drawing.pushLine(CadLineRecord{mark.x, mark.y - half, mark.z, mark.x, mark.y - gap, mark.z});
    st.drawing.pushLine(CadLineRecord{mark.x, mark.y + gap, mark.z, mark.x, mark.y + half, mark.z});
    for (int i = 0; i < 4; ++i) st.drawing.userLineAttrs.push_back(MakeNewEntityAttrs(st));
  }
  BumpCadGpuCache(st);
  log.push_back("CENTERMARK — center marks created for " + std::to_string(marks.size()) + " selected circle/arc(s).");
}

void ExecuteCenterlineFromSelection(AppCommandState& st, std::vector<std::string>& log) {
  std::vector<const SelectedEntity*> lines;
  for (const SelectedEntity& entity : st.selection)
    if (entity.type == SelectedEntity::Type::LineSeg && entity.index >= 0 &&
        static_cast<std::size_t>(entity.index) < st.drawing.lineCount()) lines.push_back(&entity);
  if (lines.size() != 2) { log.push_back("CENTERLINE — select exactly two lines first, then run CENTERLINE."); return; }
  const CadLineRecord la = st.drawing.line(static_cast<std::size_t>(lines[0]->index));
  CadLineRecord lb = st.drawing.line(static_cast<std::size_t>(lines[1]->index));
  const double same = std::hypot(la.x0 - lb.x0, la.y0 - lb.y0) + std::hypot(la.x1 - lb.x1, la.y1 - lb.y1);
  const double reverse = std::hypot(la.x0 - lb.x1, la.y0 - lb.y1) + std::hypot(la.x1 - lb.x0, la.y1 - lb.y0);
  if (reverse < same) { std::swap(lb.x0, lb.x1); std::swap(lb.y0, lb.y1); std::swap(lb.z0, lb.z1); }
  PushUndoSnapshot(st, "CENTERLINE");
  st.drawing.pushLine(CadLineRecord{(la.x0 + lb.x0) * 0.5, (la.y0 + lb.y0) * 0.5, (la.z0 + lb.z0) * 0.5,
                            (la.x1 + lb.x1) * 0.5, (la.y1 + lb.y1) * 0.5, (la.z1 + lb.z1) * 0.5});
  st.drawing.userLineAttrs.push_back(MakeNewEntityAttrs(st));
  BumpCadGpuCache(st);
  log.push_back("CENTERLINE — centerline created between the two selected lines.");
}


bool HandleCircleTextInput(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log) {
  auto* cs = st.sessionAs<stepengine::CircleSession>();
  if (!cs)
    return false;
  std::string line = StringUtil::trimCopy(lineIn);

  switch (cs->phase) {
  case stepengine::CirclePhase::WaitCenterOrMode: {
    if (StringUtil::toLowerAsciiCopy(line) == "3p") {
      cs->style = stepengine::CircleStyle::ThreePoint;
      cs->phase = stepengine::CirclePhase::ThreeP_WaitP1;
      log.push_back("Three-point circle — specify first point.");
      return true;
    }
    double px = 0.0;
    double py = 0.0;
    if (!ParseStoragePoint(st, line, &px, &py, false, 0.0, 0.0))
      return false;
    cs->cx = px;
    cs->cy = py;
    cs->cz = CadCommitElevation(st);
    cs->phase = stepengine::CirclePhase::WaitRadius;
    log.push_back("Center set — radius (click), type value, or D + diameter.");
    return true;
  }
  case stepengine::CirclePhase::WaitRadius: {
    double rad = 0.0;
    if (!ParseRadiusOrDiameter(line, &rad, log, st.drawing.drawingInsUnits, CadUsSurveyFoot(st)))
      return false;
    double nx = 0.0, ny = 0.0, nz = 1.0;
    const bool flat = CadWorkPlaneIsWorldXy(st);
    if (!flat)
      CadActiveDrawPlaneNormal(st, &nx, &ny, &nz);
    CommitCircle(st, cs->cx, cs->cy, flat ? CadCommitElevation(st) : cs->cz, rad, nx, ny, nz, log);
    return true;
  }
  case stepengine::CirclePhase::ThreeP_WaitP1: {
    double px = 0.0;
    double py = 0.0;
    if (!ParseStoragePoint(st, line, &px, &py, false, 0.0, 0.0))
      return false;
    cs->c3p1x = px;
    cs->c3p1y = py;
    cs->c3p1z = CadCommitElevation(st);
    cs->phase = stepengine::CirclePhase::ThreeP_WaitP2;
    log.push_back("Second point:");
    return true;
  }
  case stepengine::CirclePhase::ThreeP_WaitP2: {
    double px = 0.0;
    double py = 0.0;
    if (!ParseStoragePoint(st, line, &px, &py, false, 0.0, 0.0))
      return false;
    cs->c3p2x = px;
    cs->c3p2y = py;
    cs->c3p2z = CadCommitElevation(st);
    cs->phase = stepengine::CirclePhase::ThreeP_WaitP3;
    log.push_back("Third point:");
    return true;
  }
  case stepengine::CirclePhase::ThreeP_WaitP3: {
    double px = 0.0;
    double py = 0.0;
    if (!ParseStoragePoint(st, line, &px, &py, false, 0.0, 0.0))
      return false;
    if (!CommitCircleThreePoints(st, cs->c3p1x, cs->c3p1y, cs->c3p1z, cs->c3p2x, cs->c3p2y, cs->c3p2z, px, py,
                                 CadCommitElevation(st), log))
      log.push_back("Points are collinear — no circle.");
    return true;
  }
  }
  return false;
}


/// \p segments + 1 world points along the part of an ellipse that is actually DRAWN.
///
/// The counterpart of \ref SampleCurveWorld for the one authored curve that is not circular. Every
/// point comes from \ref EllipseWorldPointAt, so this agrees with the renderer and the snapper by
/// construction rather than by two copies of the same arithmetic staying in step.
///
/// A whole ellipse is a closed chain, its first point repeated last. An elliptical arc is NOT: its
/// two ends are not joined, and a fence that closed it would test a chord nobody drew.
///
/// Until this walked the span through the ellipse's own plane, both selection funnels hunted for a
/// tilted ellipse flat on the ground and a part-drawn one all the way round — a 45-degree section
/// oval of radius 30 was picked for at 42.4 out while it was drawn at 30, a 12.4-unit miss no
/// tolerance could close, and the 141 degrees it does not draw selected it from empty space.
///
/// Replaced `ArcRoughBounds` / `EllipseRoughBounds`, which existed only to give the selection fence
/// a box to test a curve against. Both are gone: a fence tests the CURVE now, and the extents walk
/// (`ComputeWorldExtents`) always had its own sampling.
void SampleEllipseWorld(std::vector<ray3d::Vec3>& out, const CadEllipse& e, int segments) {
  out.clear();
  const double ma = std::hypot(static_cast<double>(e.majVx), static_cast<double>(e.majVy));
  if (ma < 1e-8 || segments < 1)
    return;
  out.reserve(static_cast<size_t>(segments) + 1u);
  for (int i = 0; i <= segments; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(segments);
    out.push_back(EllipseWorldPointAt(e, EllipseSpanAngleAt(e, u)));
  }
}

/// \param toTest Optional world->test-space mapping. Null keeps the historical plan behaviour

// ---------------------------------------------------------------------------------------------
// Curve solvers (REQ-312).
//
// The geometry a set of picks defines, separated from the act of committing it. They live at file
// scope rather than in the anonymous namespace above because the rubber-band preview calls them
// from another translation unit: it has to draw the curve the commit is going to store, and the
// only way to guarantee that is for both to ask the same function.
// ---------------------------------------------------------------------------------------------

CadCircleSolution CadSolveCircleFromRimPick(const AppCommandState& st, double cx, double cy, double cz, double px,
                                            double py, double pz) {
  CadCircleSolution s;
  s.cx = cx;
  s.cy = cy;
  const double dx = px - cx;
  const double dy = py - cy;
  if (CadWorkPlaneIsWorldXy(st)) {
    s.cz = CadCommitElevation(st);
    s.r = std::sqrt(dx * dx + dy * dy);
    return s;
  }
  CadActiveDrawPlaneNormal(st, &s.nx, &s.ny, &s.nz);
  const double dz = pz - cz;
  s.cz = cz;
  s.r = std::sqrt(dx * dx + dy * dy + dz * dz);
  return s;
}

bool CadSolveCircleThreePoints(const AppCommandState& st, double ax, double ay, double az, double bx, double by,
                               double bz, double cx, double cy, double cz, CadCircleSolution* out) {
  if (!out)
    return false;
  CadCircleSolution s;
  double ox = 0.0, oy = 0.0, r = 0.0;
  if (CadWorkPlaneIsWorldXy(st)) {
    if (!ComputeCircumcircle(ax, ay, bx, by, cx, cy, &ox, &oy, &r))
      return false;
    s.cx = ox;
    s.cy = oy;
    s.cz = CadCommitElevation(st);
    s.r = r;
    *out = s;
    return true;
  }
  const ucs::Ucs plane = CadWorkPlaneAnchoredAt(st, ax, ay, az);
  const ucs::Point2D pb = ucs::WorldToPlane(plane, {bx, by, static_cast<double>(bz)});
  const ucs::Point2D pc = ucs::WorldToPlane(plane, {cx, cy, static_cast<double>(cz)});
  if (!ComputeCircumcircle(0.0, 0.0, pb.x, pb.y,
                           static_cast<double>(pc.x), pc.y, &ox, &oy, &r))
    return false;
  const ray3d::Vec3 centre = ucs::PlaneToWorld(plane, {ox, oy});
  s.cx = centre.x;
  s.cy = centre.y;
  s.cz = centre.z;
  s.r = r;
  CadActiveDrawPlaneNormal(st, &s.nx, &s.ny, &s.nz);
  *out = s;
  return true;
}

bool CadSolveArcThreePoints(const AppCommandState& st, double ax, double ay, double az, double bx, double by, double bz,
                            double cx, double cy, double cz, CadArc* out) {
  if (!out)
    return false;
  const bool flat = CadWorkPlaneIsWorldXy(st);
  double ox = 0.0, oy = 0.0, r = 0.0;
  CadArc arc{};

  if (flat) {
    if (!ComputeCircumcircle(ax, ay, bx, by, cx, cy, &ox, &oy, &r) || r < 1e-8)
      return false;
    double sr = 0.;
    double sw = 0.;
    ComputeArcSweepRad(ox, oy, ax, ay, bx, by, cx, cy, &sr, &sw);
    arc.cx = ox;
    arc.cy = oy;
    arc.r = r;
    arc.startRad = sr;
    arc.sweepRad = sw;
    // The work plane's elevation (REQ-058), set here rather than by the caller so the solver hands
    // back a COMPLETE arc -- the rubber preview draws what it returns and has no second chance to
    // remember which field the commit was going to fill in afterwards. Paper space overrides it to
    // zero at the commit, where that boundary belongs (ADR-025 (g)).
    arc.z = CadCommitElevation(st);
  } else {
    // Solve in the work plane's own 2D coordinates, anchored on the first pick so the numbers going
    // into the float circumcircle stay small (REQ-101). The three picks lie in that plane, so the
    // planar maths below is exactly the same maths — it is only the coordinates that change.
    const ucs::Ucs plane = CadWorkPlaneAnchoredAt(st, ax, ay, az);
    const ucs::Point2D pb = ucs::WorldToPlane(plane, {bx, by, static_cast<double>(bz)});
    const ucs::Point2D pc = ucs::WorldToPlane(plane, {cx, cy, static_cast<double>(cz)});
    if (!ComputeCircumcircle(0.0, 0.0, pb.x, pb.y,
                             static_cast<double>(pc.x), pc.y, &ox, &oy, &r) ||
        r < 1e-8)
      return false;
    const ray3d::Vec3 centre = ucs::PlaneToWorld(plane, {ox, oy});

    // startRad and sweepRad are stored in the arc's OWN frame — `ucs::FromNormal(centre, normal)`,
    // the Arbitrary Axis Algorithm (REQ-312) — not in the UCS frame, which is generally rotated
    // about the normal relative to it. Measuring the angles in the storage frame here is what stops
    // the renderer, the DXF writer and this commit from each picking a different zero direction.
    ucs::Ucs frame;
    if (!ucs::FromNormal(centre, plane.zAxis, &frame))
      return false;
    const ucs::Point2D fa = ucs::WorldToPlane(frame, {ax, ay, static_cast<double>(az)});
    const ucs::Point2D fb = ucs::WorldToPlane(frame, {bx, by, static_cast<double>(bz)});
    const ucs::Point2D fc = ucs::WorldToPlane(frame, {cx, cy, static_cast<double>(cz)});
    double sr = 0.;
    double sw = 0.;
    ComputeArcSweepRad(0., 0., fa.x, fa.y, fb.x, fb.y, fc.x, fc.y, &sr, &sw);
    arc.cx = centre.x;
    arc.cy = centre.y;
    arc.r = r;
    arc.startRad = sr;
    arc.sweepRad = sw;
    arc.z = centre.z;
    CadActiveDrawPlaneNormal(st, &arc.nx, &arc.ny, &arc.nz);
  }

  *out = arc;
  return true;
}

// Public surface rollover entry point (REQ-089): the readout for the plan position under the cursor,

void StartLineCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::LineSession>(), /*recordAsLastCommand=*/true);
  log.push_back("LINE — specify first point (click or type X,Y / X Y). ESC to cancel.");
}

void StartCircleCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::CircleSession>(), /*recordAsLastCommand=*/true);
  log.push_back(
      "CIRCLE — center + radius: click/type center, then radius (click edge), type radius, or D + diameter.");
  log.push_back("Or type 3P first for a three-point circle. ESC to cancel.");
}

void StartPolylineCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::PolylineSession>(false), /*recordAsLastCommand=*/true);
  log.push_back("POLYLINE — click points; click the FIRST point to close, Enter to finish open. "
                "(C to close, END still work.) A / 2P bearing lock; ortho; ESC cancels.");
}


void StartPolyline3dCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::PolylineSession>(true), /*recordAsLastCommand=*/false);
  log.push_back("3DPOLY — vertices carry their own elevation: type X,Y,Z (or @dx,dy,dz), or snap. "
                "X,Y alone uses the snapped point's elevation, else ELEV. Click the FIRST point to "
                "close, Enter to finish open. (C to close, END still work.) ESC cancels.");
}

void StartArcCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::ArcSession>(), /*recordAsLastCommand=*/false);
  log.push_back("ARC — three picks: start, point on arc, end. ESC cancels.");
}

void StartEllipseCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::EllipseSession>(), /*recordAsLastCommand=*/false);
  log.push_back("ELLIPSE — center, major axis endpoint, then minor/major ratio (0-1] on command line (Enter=0.5).");
}

void StartSplineCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::SplineSession>(), /*recordAsLastCommand=*/true);
  log.push_back("SPLINE — Fit points (curve passes through them). Type CV for control vertices. Pick or type X,Y; Close / End / Undo:");
}


void StartRectCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::RectSession>(), /*recordAsLastCommand=*/true);
  log.push_back("RECT — pick the first corner (or type X,Y):");
}

namespace stepengine {

bool CadRectCorners(const AppCommandState& st, double x1, double y1, double x2, double y2, double outX[4], double outY[4],
                    double* length, double* width) {
  // Square to the UCS only where one turned about Z is in force; the storage-axis path stays exact.
  const bool turned = !CadUcsIsWorld(st) && CadWorkPlaneIsWorldXy(st) && !ActivePaperGeometryTarget(st);
  if (!turned) {
    const double mnX = std::min(x1, x2);
    const double mxX = std::max(x1, x2);
    const double mnY = std::min(y1, y2);
    const double mxY = std::max(y1, y2);
    const double xs[4] = {mnX, mxX, mxX, mnX};
    const double ys[4] = {mnY, mnY, mxY, mxY};
    std::copy(xs, xs + 4, outX);
    std::copy(ys, ys + 4, outY);
    *length = static_cast<double>(mxX - mnX);
    *width = static_cast<double>(mxY - mnY);
  } else {
    const ucs::Ucs& u = st.activeUcs;
    const ray3d::Vec3 d =
        ucs::WorldVectorToUcs(u, {static_cast<double>(x2) - x1, static_cast<double>(y2) - y1, 0.0});
    const double u0 = std::min(0.0, d.x), u1 = std::max(0.0, d.x);
    const double v0 = std::min(0.0, d.y), v1 = std::max(0.0, d.y);
    const double us[4] = {u0, u1, u1, u0};
    const double vs[4] = {v0, v0, v1, v1};
    for (int i = 0; i < 4; ++i) {
      outX[i] = x1 + u.xAxis.x * us[i] + u.yAxis.x * vs[i];
      outY[i] = y1 + u.xAxis.y * us[i] + u.yAxis.y * vs[i];
    }
    *length = u1 - u0;
    *width = v1 - v0;
  }
  // Under a turned UCS a zero side comes back as the storage rounding of the second corner, not as 0. Each
  // side's share of it is measured along that side, so a large X does not hide a short side along Y.
  const auto degenerate = [&](double side, const ray3d::Vec3& axis) {
    if (!turned)
      return side < 1.e-9;
    const double halfUlp = 0.5 * std::numeric_limits<double>::epsilon();
    const double rounding = halfUlp * (std::abs(axis.x * x2) + std::abs(axis.y * y2));
    return side <= std::max(1.e-7, rounding);
  };
  return !degenerate(*length, st.activeUcs.xAxis) && !degenerate(*width, st.activeUcs.yAxis);
}

}  // namespace stepengine

void CommitRectangle(AppCommandState& st, double x1, double y1, double x2, double y2, double z,
                     std::vector<std::string>& log) {
  double xs[4], ys[4];
  double length = 0.0, width = 0.0;
  if (!stepengine::CadRectCorners(st, x1, y1, x2, y2, xs, ys, &length, &width)) {
    log.push_back("RECT — corners give a zero-width or zero-height rectangle; pick again.");
    if (auto* rs = st.sessionAs<stepengine::RectSession>())
      rs->phase = stepengine::RectPhase::WaitFirstCorner;
    return;
  }

  PushUndoSnapshot(st, "Rectangle");
  if (PaperLayout* L = ActivePaperGeometryTarget(st)) {
    const int baseVert = L->paperPolyOffsets.empty() ? 0 : L->paperPolyOffsets.back();
    for (int i = 0; i < 4; ++i) {
      L->paperPolyVerts.push_back(xs[i]);
      L->paperPolyVerts.push_back(ys[i]);
      L->paperPolyVerts.push_back(0.0);
    }
    if (L->paperPolyOffsets.empty())
      L->paperPolyOffsets.push_back(baseVert);
    L->paperPolyOffsets.push_back(baseVert + 4);
    L->paperPolyClosed.push_back(1u);
    L->paperPolyAttrs.push_back(MakeNewEntityAttrs(st));
  } else {
    if (st.drawing.userPolylineOffsets.empty())
      st.drawing.userPolylineOffsets.push_back(0);
    const int baseVert = st.drawing.userPolylineOffsets.back();
    for (int i = 0; i < 4; ++i)
      st.drawing.pushVertex(CadPolyVertex{xs[i], ys[i], z});
    st.drawing.userPolylineOffsets.push_back(baseVert + 4);
    SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
    SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
    st.drawing.userPolylineClosed.push_back(1u);
    st.drawing.userPolylineAttrs.push_back(MakeNewEntityAttrs(st));
  }

  char msg[128];
  std::snprintf(msg, sizeof(msg), "RECT — %.6g x %.6g rectangle created.", length, width);
  log.push_back(msg);

  stepengine::EndSession(st);
  EnsureAttrCounts(st);
  BumpCadGpuCache(st);
}


void StartHatchCommand(AppCommandState& st, std::vector<std::string>& log) {
  stepengine::BeginSession(st, std::make_unique<stepengine::HatchSession>(), /*recordAsLastCommand=*/true);
  ClearCadSelection(st);
  log.push_back("HATCH — pick an internal point inside a closed area (Esc to cancel).");
}

// Gather every visible model boundary segment into \p out (local coordinates): line segments, polyline
// edges (closing edge when closed), block linework, and tessellated circles/arcs/ellipses/splines, each in
// its own plane. Objects on off or frozen layers, and objects hidden by isolation, bound nothing.
static void CadCollectBoundarySegments(const AppCommandState& st, std::vector<hatchboundary::Seg>* out) {
  const double elevation = CadCommitElevation(st);
  const auto onHatchPlane = [elevation](double z) { return std::fabs(z - elevation) <= 1e-6; };
  std::unordered_map<std::string, bool> layerShown;
  const auto layerVisible = [&](const std::string& name) {
    const auto [it, added] = layerShown.try_emplace(name, true);
    if (added) {
      const CadLayerRow* row = FindDrawingLayerRowCi(st, name);
      it->second = !row || (row->on && !row->frozen);
    }
    return it->second;
  };
  const auto shown = [&](const std::vector<EntityAttributes>& attrs, size_t i) {
    return i >= attrs.size() ||
           (layerVisible(attrs[i].layer) && !CadEntityIdHidden(&st.hiddenEntityIds, attrs[i].id));
  };

  for (size_t li = 0; li < st.drawing.lineCount(); ++li) {
    if (!shown(st.drawing.userLineAttrs, li))
      continue;
    const CadLineRecord ln = st.drawing.line(li);
    if (onHatchPlane(ln.z0) && onHatchPlane(ln.z1))
      out->push_back({ln.x0, ln.y0, ln.x1, ln.y1});
  }

  // A polyline edge with a bulge is an arc: follow it, not its chord, or a rounded corner leaves a sliver
  // outside the hatch (and a chord can cross a neighbour the arc never touches).
  const auto polylineEdge = [&](size_t a, size_t b) {
    if (!onHatchPlane(st.drawing.vertex(a).z) || !onHatchPlane(st.drawing.vertex(b).z))
      return;
    const double x0 = st.drawing.vertex(a).x, y0 = st.drawing.vertex(a).y;
    const double x1 = st.drawing.vertex(b).x, y1 = st.drawing.vertex(b).y;
    const double bulge = a < st.drawing.userPolylineVertsBulge.size() ? st.drawing.userPolylineVertsBulge[a] : 0.0;
    const auto& normals = st.drawing.userPolylineVertsNormal;
    if (std::fabs(bulge) > 1e-6 && a * 3 + 2 < normals.size() &&
        std::hypot(normals[a * 3], normals[a * 3 + 1]) > 1e-6)
      return;
    const BulgeArcSpan span = std::fabs(bulge) > 1e-6 ? BulgeArc(x0, y0, x1, y1, bulge) : BulgeArcSpan{};
    if (!span.valid) {
      out->push_back({x0, y0, x1, y1});
      return;
    }
    const int n = std::clamp(static_cast<int>(std::ceil(std::fabs(span.sweep) / (3.14159265358979323846 / 48.0))), 2, 96);
    double px = x0, py = y0;
    for (int i = 1; i <= n; ++i) {
      const double t = span.startAngle + span.sweep * i / n;
      const double x = i == n ? x1 : span.cx + span.radius * std::cos(t);
      const double y = i == n ? y1 : span.cy + span.radius * std::sin(t);
      out->push_back({px, py, x, y});
      px = x;
      py = y;
    }
  };
  const int nPoly = static_cast<int>(st.drawing.userPolylineOffsets.size() > 0 ? st.drawing.userPolylineOffsets.size() - 1 : 0);
  for (int pi = 0; pi < nPoly; ++pi) {
    if (!shown(st.drawing.userPolylineAttrs, static_cast<size_t>(pi)))
      continue;
    const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
    const int v1 = st.drawing.userPolylineOffsets[(static_cast<size_t>(pi)+ 1)];
    for (int vi = v0; vi + 1 < v1; ++vi)
      polylineEdge(static_cast<size_t>(vi), static_cast<size_t>(vi + 1));
    const bool closed =
        static_cast<size_t>(pi) < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[static_cast<size_t>(pi)];
    if (closed && v1 - v0 >= 2)
      polylineEdge(static_cast<size_t>(v1 - 1), static_cast<size_t>(v0));
  }

  // Linework inside block references bounds areas too (imported drawings put pads and outlines in blocks).
  std::vector<CadBlockWorldSeg> blockSegs;
  for (size_t bi = 0; bi < st.drawing.cadBlockRefs.size(); ++bi) {
    if (!shown(st.drawing.cadBlockRefAttrs, bi))
      continue;
    blockSegs.clear();
    CadBlockCollectWorldLines(st.drawing.blockDefs, st.drawing.cadBlockRefs[bi],
                              bi < st.drawing.cadBlockRefAttrs.size() ? st.drawing.cadBlockRefAttrs[bi] : EntityAttributes{},
                              &blockSegs);
    for (const CadBlockWorldSeg& s : blockSegs)
      if (layerVisible(s.attr.layer) && onHatchPlane(s.z0) && onHatchPlane(s.z1))
        out->push_back({s.x0, s.y0, s.x1, s.y1});
  }

  // \p pointAt takes 0..1 along the curve. A full curve ends exactly where it started.
  const auto tessellate = [&](const auto& pointAt, double sweep, bool full) {
    const int n = std::clamp(static_cast<int>(std::ceil(std::fabs(sweep) / 6.283185307179586 * 96.0)), 4, 96);
    const ray3d::Vec3 start = pointAt(0.0);
    if (!onHatchPlane(start.z))
      return;
    const size_t firstSegment = out->size();
    ray3d::Vec3 prev = start;
    for (int i = 1; i <= n; ++i) {
      const ray3d::Vec3 p = full && i == n ? start : pointAt(static_cast<double>(i) / n);
      if (!onHatchPlane(p.z)) {
        out->resize(firstSegment);
        return;
      }
      out->push_back({prev.x, prev.y, p.x, p.y});
      prev = p;
    }
  };
  constexpr double kTwoPi = 6.283185307179586;
  for (size_t ci = 0; ci < st.drawing.circleCount(); ++ci) {
    if (!shown(st.drawing.userCircleAttrs, ci))
      continue;
    const CadCircleRecord cr = st.drawing.circle(ci);
    double nx = 0.0, ny = 0.0, nz = 1.0;
    if (ci * 3 + 2 < st.drawing.userCircleNormals.size()) {
      nx = st.drawing.userCircleNormals[ci * 3];
      ny = st.drawing.userCircleNormals[ci * 3 + 1];
      nz = st.drawing.userCircleNormals[ci * 3 + 2];
    }
    const ucs::Ucs plane = CurvePlane(cr.cx, cr.cy, cr.cz, nx, ny, nz);
    tessellate([&](double t) { return CurvePointAt(plane, cr.r, kTwoPi * t); }, kTwoPi, true);
  }
  for (size_t ai = 0; ai < st.drawing.userArcs.size(); ++ai) {
    if (!shown(st.drawing.userArcAttrs, ai))
      continue;
    const CadArc& a = st.drawing.userArcs[ai];
    const ucs::Ucs plane = CurvePlane(a);
    const double start = a.startRad, sweep = a.sweepRad;
    tessellate([&](double t) { return CurvePointAt(plane, a.r, start + sweep * t); }, sweep, false);
  }
  for (size_t ei = 0; ei < st.drawing.userEllipses.size(); ++ei) {
    const CadEllipse& el = st.drawing.userEllipses[ei];
    if (!shown(st.drawing.userEllAttrs, ei) ||
        std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy)) < 1e-8)
      continue;
    tessellate([&](double t) { return EllipseWorldPointAt(el, EllipseSpanAngleAt(el, t)); }, el.sweepRad,
               EllipseIsFullTurn(el));
  }
  std::vector<ray3d::Vec3> pts;
  for (size_t si = 0; si < st.drawing.cadSplines.size(); ++si) {
    if (!shown(st.drawing.cadSplineAttrs, si))
      continue;
    pts.clear();
    spline::Tessellate(st.drawing.cadSplines[si], kSplineSampleTolerance, &pts);
    if (!std::all_of(pts.begin(), pts.end(), [&](const auto& p) { return onHatchPlane(p.z); }))
      continue;
    for (size_t i = 1; i < pts.size(); ++i)
      out->push_back({pts[i - 1].x, pts[i - 1].y, pts[i].x, pts[i].y});
  }
}

bool CadHatchTraceAt(const AppCommandState& st, double wx, double wy, CadFilledRegion* out) {
  if (!out)
    return false;
  std::vector<hatchboundary::Seg> segs;
  CadCollectBoundarySegments(st, &segs);
  std::vector<double> outer;
  if (!hatchboundary::TraceEnclosingLoop(segs, wx, wy, &outer))
    return false;
  *out = CadFilledRegion{};
  // The loops are flat local x,y pairs; the store is interleaved x,y,z (ADR-025 (a)). The region lands on
  // the work plane like every other created entity (REQ-058).
  const double z = CadCommitElevation(st);
  const auto addLoop = [&](const std::vector<double>& loop) {
    out->loopStart.push_back(static_cast<int>(out->vertsXyz.size() / 3));
    for (size_t i = 0; i + 1 < loop.size(); i += 2)
      out->vertsXyz.insert(out->vertsXyz.end(), {loop[i], loop[i + 1], z});
  };
  addLoop(outer);
  for (const std::vector<double>& island : hatchboundary::TraceIslands(segs, outer))
    addLoop(island);
  out->patternName = st.hatchPatternName;  // "" / "SOLID" = solid; else a line pattern (ADR-018)
  out->patternAngleDeg = st.hatchAngleDeg;
  out->patternScale = std::max(0.01, st.hatchScale);
  return true;
}

void CadHatchUpdateHover(AppCommandState& st, double wx, double wy) {
  auto* hs = st.sessionAs<stepengine::HatchSession>();
  if (!hs)
    return;
  const bool sameLook = hs->hoverRegion.patternName == st.hatchPatternName &&
                        hs->hoverRegion.patternAngleDeg == st.hatchAngleDeg &&
                        hs->hoverRegion.patternScale == std::max(0.01, st.hatchScale);
  if (hs->hoverRevision == st.cadGpuCacheRevision) {
    if (hs->hoverValid && sameLook && hatchgeom::ContainsPoint(hs->hoverRegion, wx, wy))
      return;
    if (!hs->hoverValid && hs->hoverX == wx && hs->hoverY == wy)
      return;
  }
  // Tracing a large drawing is slow: leave the interface most of the time between traces.
  const auto now = std::chrono::steady_clock::now();
  if (now < hs->hoverNotBefore) {
    if (!hatchgeom::ContainsPoint(hs->hoverRegion, wx, wy)) {
      hs->hoverValid = false;
      hs->hoverRevision = ~0ull;  // this point has not been traced yet
    }
    return;
  }
  hs->hoverX = wx;
  hs->hoverY = wy;
  hs->hoverRevision = st.cadGpuCacheRevision;
  hs->hoverPattern.clear();
  hs->hoverValid = CadHatchTraceAt(st, wx, wy, &hs->hoverRegion);
  if (hs->hoverValid) {
    if (const hatchpat::Def* def = hatchpat::Find(st.hatchPatternLibrary, hs->hoverRegion.patternName))
      hatchpattern::BuildSegmentsInPlane(hs->hoverRegion, *def, &hs->hoverPattern);
  }
  const auto done = std::chrono::steady_clock::now();
  hs->hoverNotBefore = done + 4 * (done - now);
}

bool CadHatchCommitRegion(AppCommandState& st, CadFilledRegion fr, std::vector<std::string>& log) {
  if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)
    return false;
  PushUndoSnapshot(st, "Hatch");
  const size_t islands = fr.loopStart.size() - 1;
  const bool solid = fr.patternName.empty() || fr.patternName == "SOLID";
  std::string msg = "HATCH — " + (solid ? std::string("solid fill") : fr.patternName) + " placed";
  if (islands > 0)
    msg += ", leaving " + std::to_string(islands) + (islands == 1 ? " island open" : " islands open");
  EntityAttributes at = MakeNewEntityAttrs(st);
  if (!st.hatchLayer.empty())
    at.layer = st.hatchLayer;
  char hex[8];
  std::snprintf(hex, sizeof(hex), "#%02X%02X%02X", static_cast<int>(std::lround(st.hatchColorRgb[0] * 255.f)),
                static_cast<int>(std::lround(st.hatchColorRgb[1] * 255.f)),
                static_cast<int>(std::lround(st.hatchColorRgb[2] * 255.f)));
  at.color = hex;
  at.transparency = std::clamp(st.hatchTransparency01, 0.f, 1.f);
  st.drawing.cadFilledRegions.push_back(std::move(fr));
  st.drawing.cadFilledRegionAttrs.push_back(at);
  ClearCadSelection(st);
  st.selection.push_back({SelectedEntity::Type::FilledRegion,
                          static_cast<int>(st.drawing.cadFilledRegions.size()) - 1});
  BumpCadGpuCache(st);
  log.push_back(msg + ".");
  return true;
}


//
// This is the UCS in the only form the application currently produces: the work plane stays
// parallel to world XY and moves in Z. AutoCAD splits the same idea across ELEV (elevation) and
// UCS (a full coordinate system); only the elevation half exists here, so it carries AutoCAD's
// name for that half rather than pretending to be a full UCS.
void StartElevCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  stepengine::BeginSession(st, std::make_unique<stepengine::ElevSession>(), /*recordAsLastCommand=*/false);
  char buf[160];
  PrintRounded(buf, sizeof(buf), "Specify new default elevation <%.4f>:  (W = back to world Z 0)",
                static_cast<double>(CadWorkPlaneElevation(st)));
  log.push_back(buf);
}

// Shared by the prompt and the inline `ELEV 12.5` form, so neither can set a value the other would
// reject (REQ-201).
bool ApplyElevValue(AppCommandState& st, double z, std::vector<std::string>& log) {
  if (!std::isfinite(z)) {
    log.push_back("ELEV — elevation must be a finite number.");
    return false;
  }
  // ELEV moves the work plane in Z and leaves the orientation alone, so under a rotated UCS it
  // raises THAT plane rather than quietly reverting to a world-parallel one (REQ-154).
  ucs::Ucs raised = st.activeUcs;
  raised.origin.z = z;
  SetActiveUcs(st, raised, log);
  char buf[128];
  PrintRounded(buf, sizeof(buf), "Elevation = %.4f — new geometry is drawn on this plane.", z);
  log.push_back(buf);
  return true;
}

/// Import a glTF/GLB model as a REQ-063 mesh (REQ-065).
///

// placed at file scope so it is NOT itself swept into that anonymous namespace. Unqualified lookup of
// CommitCircle still finds it: an unnamed namespace injects an implicit using-directive into its
// enclosing (here, global) scope for the rest of the translation unit.
void CommitCircleExternal(AppCommandState& st, double cx, double cy, double cz, double r, double nx, double ny, double nz,
                          std::vector<std::string>& log) {
  CommitCircle(st, cx, cy, cz, r, nx, ny, nz, log);
}


bool SubmitLineVertex(AppCommandState& st, double x, double y, std::vector<std::string>& log) {
  auto* ln = st.sessionAs<stepengine::LineSession>();
  if (!ln)
    return false;

  if (!CadCoord::IsStorablePoint(x, y)) {
    log.push_back("LINE rejected — a point is not a finite, storable coordinate.");
    return false;
  }

  if (ln->phase == stepengine::LinePhase::NeedFirstPoint) {
    st.anchorX = x;
    st.anchorZ = CadCommitElevation(st);
    st.anchorY = y;
    ln->phase = stepengine::LinePhase::NeedNextPoint;
    log.push_back("First point set. Next: click; X, Y; @dx,dy; [A]zimuth, [2P];");
    return true;
  }

  PushUndoSnapshot(st, "Line segment");
  if (PaperLayout* L = ActivePaperGeometryTarget(st)) {
    L->paperLines.push_back(st.anchorX);
    L->paperLines.push_back(st.anchorY);
    L->paperLines.push_back(0.0);
    L->paperLines.push_back(x);
    L->paperLines.push_back(y);
    L->paperLines.push_back(0.0);
    L->paperLineAttrs.push_back(MakeNewEntityAttrs(st));
  } else {
    st.drawing.pushLine(CadLineRecord{st.anchorX, st.anchorY, st.anchorZ, x, y, CadCommitElevation(st)});
    st.drawing.userLineAttrs.push_back(MakeNewEntityAttrs(st));
  }
  BumpCadGpuCache(st);

  st.anchorX = x;
  st.anchorZ = CadCommitElevation(st);
  st.anchorY = y;
  ++ln->draftSegments;
  log.push_back("Segment added — next point or ESC to finish.");
  return true;
}

double CadPolylineDraftBulgeForNextPoint(const AppCommandState& st, double x, double y) {
  const auto* pl = st.sessionAs<stepengine::PolylineSession>();
  if (!pl || !pl->arcMode)
    return 0.0;
  const size_t nv = pl->draftVerts.size() / 3;
  if (nv < 1)
    return 0.0;
  const size_t li = nv - 1;
  const double ax = pl->draftVerts[li * 3 + 0];
  const double ay = pl->draftVerts[li * 3 + 1];
  const double chx = x - ax;
  const double chy = y - ay;
  const double chord = std::hypot(chx, chy);
  if (chord < 1e-9)
    return 0.0;
  constexpr double kPi = 3.14159265358979323846;

  double dx = 0.0, dy = 0.0;
  bool haveDir = false;
  if (nv >= 2) {
    const double px = pl->draftVerts[(li - 1) * 3 + 0];
    const double py = pl->draftVerts[(li - 1) * 3 + 1];
    const double pb = (li - 1) < pl->draftBulge.size() ? pl->draftBulge[li - 1] : 0.0;
    const BulgeArcSpan prev = BulgeArc(px, py, ax, ay, static_cast<double>(pb));
    if (prev.valid) {
      const double endA = prev.startAngle + prev.sweep;
      const double s = prev.sweep >= 0.0 ? 1.0 : -1.0;
      dx = -std::sin(endA) * s;
      dy = std::cos(endA) * s;
    } else {
      dx = ax - px;
      dy = ay - py;
    }
    const double dn = std::hypot(dx, dy);
    if (dn > 1e-12) { dx /= dn; dy /= dn; haveDir = true; }
  }

  const double side = haveDir ? (dx * chy - dy * chx) : 0.0;
  const double sgn = side >= 0.0 ? 1.0 : -1.0;

  double theta = 0.0;
  if (pl->arcAngleValid) {
    const double mag = std::fabs(static_cast<double>(pl->arcAngleDeg)) * kPi / 180.0;
    const double flip = pl->arcAngleDeg < 0.0 ? -1.0 : 1.0;
    theta = mag * flip * (haveDir ? sgn : 1.0);
  } else if (pl->arcRadius > 1e-9) {
    const double r = static_cast<double>(pl->arcRadius);
    const double s = std::min(1.0, chord / (2.0 * r));
    theta = 2.0 * std::asin(s) * (haveDir ? sgn : 1.0);
  } else if (haveDir) {
    const double alpha = std::atan2(dx * chy - dy * chx, dx * chx + dy * chy);
    theta = 2.0 * alpha;
  } else {
    return 0.0;
  }
  if (std::fabs(theta) < 1e-9)
    return 0.0;
  return std::tan(theta / 4.0);
}

bool SubmitPolylineVertex(AppCommandState& st, double x, double y, std::vector<std::string>& log) {
  auto* pl = st.sessionAs<stepengine::PolylineSession>();
  if (!pl)
    return false;

  // The same storable-coordinate gate LINE has (issue #122): a double carries a typed 1e300 this far.
  if (!CadCoord::IsStorablePoint(x, y)) {
    // A Z typed with the refused point belongs to it; the next point must not inherit it.
    st.polylineTypedZValid = false;
    st.polylineTypedZRelative = false;
    log.push_back(std::string(pl->draft3d ? "3DPOLY" : "POLYLINE") +
                  " rejected — a point is not a finite, storable coordinate.");
    return false;
  }

  double vz = CadCommitElevation(st);
  if (st.polylineTypedZValid) {
    vz = st.polylineTypedZRelative ? st.anchorZ + st.polylineTypedZ : st.polylineTypedZ;
    st.polylineTypedZValid = false;
    st.polylineTypedZRelative = false;
  }
  const char* who = pl->draft3d ? "3DPOLY" : "POLYLINE";

  if (pl->phase == stepengine::PolylinePhase::NeedFirstPoint) {
    pl->draftVerts.clear();
    pl->draftVerts.push_back(x);
    pl->draftVerts.push_back(y);
    pl->draftVerts.push_back(vz);
    pl->draftBulge.assign(1, 0.0);
    st.anchorX = x;
    st.anchorZ = vz;
    st.anchorY = y;
    pl->firstX = x;
    pl->firstY = y;
    pl->draftSegments = 0;
    pl->phase = stepengine::PolylinePhase::NeedNextPoint;
    if (pl->draft3d) {
      char buf[96];
      PrintRounded(buf, sizeof(buf), "3DPOLY first vertex at elevation %.3f.", static_cast<double>(vz));
      log.push_back(buf);
    }
    log.push_back(std::string(who) +
                  " — next vertex; click the FIRST point to close, Enter to finish open "
                  "(CLOSE / END still work), or ESC.");
    return true;
  }

  constexpr double kCloseEps = 1e-4;
  // Elevation counts: in an upright UCS a vertex straight above the first one is a different point.
  if (pl->draftVerts.size() >= 9 && std::fabs(x - pl->firstX) <= kCloseEps &&
      std::fabs(y - pl->firstY) <= kCloseEps && std::fabs(vz - pl->draftVerts[2]) <= kCloseEps) {
    if (!pl->draftBulge.empty())
      pl->draftBulge.back() = CadPolylineDraftBulgeForNextPoint(st, pl->firstX, pl->firstY);
    CommitPolylineDraft(st, true, log);
    return true;
  }

  {
    const double b = CadPolylineDraftBulgeForNextPoint(st, x, y);
    if (!pl->draftBulge.empty())
      pl->draftBulge.back() = b;
    pl->arcRadius = 0.0;
    pl->arcAngleValid = false;
    pl->arcAngleDeg = 0.0;
  }
  pl->draftVerts.push_back(x);
  pl->draftVerts.push_back(y);
  pl->draftVerts.push_back(vz);
  pl->draftBulge.push_back(0.0);
  ++pl->draftSegments;
  st.anchorX = x;
  st.anchorZ = vz;
  st.anchorY = y;
  if (pl->draft3d) {
    char buf[96];
    PrintRounded(buf, sizeof(buf), "3DPOLY vertex added at elevation %.3f.", static_cast<double>(vz));
    log.push_back(buf);
  } else {
    log.push_back("POLYLINE vertex added.");
  }
  return true;
}

// localX/localY are LOCAL storage coordinates, not world — see the declaration in CadCommands.hpp.

namespace {
// FNV-1a over raw bytes: a staleness fingerprint, not a security hash.
std::uint64_t HashBytes(std::uint64_t h, const void* data, std::size_t size) {
  const auto* bytes = static_cast<const unsigned char*>(data);
  for (std::size_t i = 0; i < size; ++i) { h ^= bytes[i]; h *= 1099511628211ull; }
  return h;
}
/// Everything a region's pattern lines come from. Never 0, which marks "no pattern".
std::uint64_t HatchPatternKey(std::uint64_t librarySig, const CadFilledRegion& region) {
  std::uint64_t key = HashBytes(librarySig, region.vertsXyz.data(), region.vertsXyz.size() * sizeof(double));
  key = HashBytes(key, region.loopStart.data(), region.loopStart.size() * sizeof(int));
  key = HashBytes(key, region.patternName.data(), region.patternName.size());
  key = HashBytes(key, &region.patternScale, sizeof(region.patternScale));
  key = HashBytes(key, &region.patternAngleDeg, sizeof(region.patternAngleDeg));
  key = HashBytes(key, &region.nx, sizeof(region.nx));  // its plane (issue #1700)
  key = HashBytes(key, &region.ny, sizeof(region.ny));
  key = HashBytes(key, &region.nz, sizeof(region.nz));
  return key | 1;
}
} // namespace

const std::vector<double>& CachedHatchPatternLines(AppCommandState& st, const CadFilledRegion& region) {
  auto& kept = st.hatchDisplayGeometry.byKey;
  const std::uint64_t key = HatchPatternKey(st.hatchPatternLibrarySig, region);
  if (const auto found = kept.find(key); found != kept.end())
    return found->second;
  if (kept.size() >= st.hatchDisplayGeometry.byKeyLimit) {  // edited hatches leave their old lines behind
    kept.clear();
    st.hatchDisplayGeometry.byKeyLimit *= 2;  // so a sheet with more hatches than this keeps them all
  }
  std::vector<double>& lines = kept[key];
  hatchpattern::BuildLines(st.hatchPatternLibrary, region, &lines);
  return lines;
}

void SetHatchPatternLibrary(AppCommandState& st, const std::string& patSource) {
  const std::uint64_t sig = HashBytes(1469598103934665603ull, patSource.data(), patSource.size());
  if (sig == st.hatchPatternLibrarySig && !st.hatchPatternLibrary.empty()) return;
  st.hatchPatternLibrary.clear();
  hatchpat::Parse(patSource, &st.hatchPatternLibrary);
  st.hatchPatternLibrarySig = sig;
  st.hatchDisplayRevisionSeen = ~0ull;  // every key includes the library, so the next refresh re-checks all
}

void RefreshHatchDisplayGeometry(AppCommandState& st, std::uint64_t renderRevision) {
  const auto& regions = st.drawing.cadFilledRegions;
  CadHatchDisplayGeometry& cache = st.hatchDisplayGeometry;
  if (renderRevision == st.hatchDisplayRevisionSeen && cache.segments.size() == regions.size()) return;
  st.hatchDisplayRevisionSeen = renderRevision;
  bool changed = cache.segments.size() != regions.size();
  cache.segments.resize(regions.size());
  cache.keys.resize(regions.size(), 0);
  for (std::size_t i = 0; i < regions.size(); ++i) {
    const CadFilledRegion& region = regions[i];
    std::uint64_t key = 0;
    if (!region.isSolid()) {
      key = HatchPatternKey(st.hatchPatternLibrarySig, region);
    }
    if (key == cache.keys[i]) continue;
    cache.keys[i] = key;
    cache.segments[i].clear();
    if (key != 0)
      hatchpattern::BuildLines(st.hatchPatternLibrary, region, &cache.segments[i]);
    changed = true;
  }
  if (changed) ++cache.revision;
}
