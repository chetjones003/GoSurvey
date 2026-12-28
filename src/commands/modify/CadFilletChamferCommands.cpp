#include "CadCommandsInternal.hpp"
#include "modify/CadCurveEditInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Geometry/FilletChamfer.hpp>
#include <GoSurvey/Geometry/curveintersect.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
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

// ================================================================================================
// FILLET and CHAMFER join two lines, arcs or straight polyline segments at a corner (REQ-103 step 6). The geometry is
// GoSurvey/Geometry/FilletChamfer.hpp; this file picks the objects, checks they can be cut, and writes the result. Model
// space and paper sheets share every step.
// ================================================================================================

enum class CornerKind { Other, Line, Arc, Circle, Polyline, Spline };

/// One picked object: what it is, where it is stored, which polyline segment was picked, and where.
struct CornerPick {
  CornerKind kind = CornerKind::Other;
  int index = -1;
  int seg = -1;
  double x = 0.0, y = 0.0;
  ray3d::Ray ray{};  ///< the camera ray through the pick, when the view is not plan
};

static CornerPick CornerPickOf(const SelectedEntity& e, int seg, double x, double y) {
  using T = SelectedEntity::Type;
  const CornerKind kind = e.type == T::LineSeg    ? CornerKind::Line
                          : e.type == T::Arc      ? CornerKind::Arc
                          : e.type == T::Circle   ? CornerKind::Circle
                          : e.type == T::Polyline ? CornerKind::Polyline
                          : e.type == T::Spline   ? CornerKind::Spline
                                                  : CornerKind::Other;
  return {kind, e.index, seg, x, y, {}};
}

static CornerPick CornerPickOf(const PaperEntityRef& e, int seg, double x, double y) {
  using T = PaperEntityRef::Type;
  const CornerKind kind = e.type == T::Line       ? CornerKind::Line
                          : e.type == T::Arc      ? CornerKind::Arc
                          : e.type == T::Circle   ? CornerKind::Circle
                          : e.type == T::Polyline ? CornerKind::Polyline
                                                  : CornerKind::Other;
  return {kind, e.index, seg, x, y, {}};
}

/// Reads the drawing a corner is cut in: the model, or one paper sheet when \c sheet is set.
struct CornerSource {
  const CadDrawingEntityStore* model = nullptr;
  const PaperLayout* sheet = nullptr;

  [[nodiscard]] bool Holds(const CornerPick& p) const {
    if (p.index < 0)
      return false;
    const size_t i = static_cast<size_t>(p.index);
    switch (p.kind) {
    case CornerKind::Line:
      return sheet ? i * 6 + 5 < sheet->paperLines.size() : i < model->lineCount();
    case CornerKind::Arc:
      return i < (sheet ? sheet->paperArcs : model->userArcs).size();
    case CornerKind::Polyline: {
      const std::vector<int>& offsets = sheet ? sheet->paperPolyOffsets : model->userPolylineOffsets;
      return i + 1 < offsets.size() && offsets[i + 1] - offsets[i] >= 2;
    }
    default:
      return false;
    }
  }
  [[nodiscard]] CadLineRecord Line(int index) const {
    const size_t i = static_cast<size_t>(index), k = i * 6;
    if (!sheet)
      return model->line(i);
    const std::vector<double>& l = sheet->paperLines;
    return {l[k], l[k + 1], l[k + 2], l[k + 3], l[k + 4], l[k + 5]};
  }
  [[nodiscard]] const CadArc& Arc(int index) const {
    return (sheet ? sheet->paperArcs : model->userArcs)[static_cast<size_t>(index)];
  }
  [[nodiscard]] PolyVerts Corners(int index) const {
    if (sheet)
      return PaperPolylineVertsOf(*sheet, index);
    return ReadPolyVerts(model->userPolylineVerts, model->userPolylineVertsBulge, model->userPolylineVertsNormal,
                         model->userPolylineOffsets[static_cast<size_t>(index)],
                         model->userPolylineOffsets[static_cast<size_t>(index) + 1]);
  }
  [[nodiscard]] bool Closed(int index) const {
    const auto& closed = sheet ? sheet->paperPolyClosed : model->userPolylineClosed;
    return static_cast<size_t>(index) < closed.size() && closed[static_cast<size_t>(index)] != 0;
  }
};

/// Lowers \p nearest to how far \p ray passes from the polyline segment leaving \p a for \p b, if that is less.
/// An arc is halved, where it could still be nearer, until it stands no more than \p tolerance off its chord.
static void NearestToPolySegment(const ray3d::Ray& ray, const PolyVert& a, const PolyVert& b, double tolerance,
                                 double* nearest) {
  const double chord = ray3d::RaySegmentDistance(ray, {a.x, a.y, a.z}, {b.x, b.y, b.z});
  const double bulge = 0.5 * std::fabs(a.bulge) * ray3d::Length({b.x - a.x, b.y - a.y, b.z - a.z});
  if (!(chord - bulge < *nearest))
    return;
  if (bulge <= tolerance) {
    *nearest = std::min(*nearest, chord);
    return;
  }
  // The arc's middle stands off the middle of its chord by the bulge times half the chord, to the right of it.
  const ray3d::Vec3 half{0.5 * (b.x - a.x), 0.5 * (b.y - a.y), 0.5 * (b.z - a.z)};
  const ray3d::Vec3 off = ray3d::Scale(ray3d::Cross(half, {a.nx, a.ny, a.nz}), a.bulge);
  PolyVert first = a, mid = a;
  first.bulge = mid.bulge = std::tan(0.5 * std::atan(a.bulge));
  mid.x = a.x + half.x + off.x, mid.y = a.y + half.y + off.y, mid.z = a.z + half.z + off.z;
  NearestToPolySegment(ray, first, mid, tolerance, nearest);
  NearestToPolySegment(ray, mid, b, tolerance, nearest);
}

/// The polyline segment under the pick. The camera ray decides where there is one: the sides of an upright polyline
/// lie on top of each other in plan.
static int PickedPolySegment(const PolyVerts& corners, bool closed, const CornerPick& pick) {
  if (!pick.ray.valid()) {
    BreakPoint nearest;
    NearestOnPolyline(corners, closed, pick.x, pick.y, &nearest);
    return nearest.segIndex;
  }
  int found = 0;
  double best = std::numeric_limits<double>::infinity();
  for (size_t i = 0; i < PolySegmentCount(corners, closed); ++i) {
    const PolyVert &a = corners[i], &b = corners[(i + 1) % corners.size()];
    const double chord = ray3d::Length({b.x - a.x, b.y - a.y, b.z - a.z});
    const double before = best;
    NearestToPolySegment(pick.ray, a, b, 1e-6 * chord * std::max(1.0, std::fabs(a.bulge)), &best);
    if (best < before)
      found = static_cast<int>(i);
  }
  return found;
}

/// Can the picked object take a corner? Finds the polyline segment under the pick; refusals say why (REQ-201).
static bool CornerEligible(const CornerSource& from, bool fillet, CornerPick* pick, std::vector<std::string>& log) {
  const std::string cmd = fillet ? "FILLET — " : "CHAMFER — ";
  const char* const choose = fillet ? "Pick a line, non-full arc, or polyline segment." : "Pick a line or polyline segment.";
  const char* const needs = fillet ? "fillet needs a curve with a definite tangent side. "
                                   : "chamfer connects two straight curves only, measured by distance/angle from their intersection. ";
  switch (pick->kind) {
  case CornerKind::Line:
    return from.Holds(*pick);
  case CornerKind::Arc: {
    if (!from.Holds(*pick))
      return false;
    const CadArc& a = from.Arc(pick->index);
    if (!fillet || std::fabs(std::fabs(a.sweepRad) - kFilletTwoPi) < 1e-4) {
      log.push_back(cmd + (fillet ? "1 full-circle arc ignored: " : "1 arc ignored: ") + needs + choose);
      return false;
    }
    if (!IsFlatNormal(a.nx, a.ny, a.nz)) {
      log.push_back(cmd + "that arc is tilted out of plan; nothing changed.");
      return false;
    }
    return true;
  }
  case CornerKind::Polyline: {
    if (!from.Holds(*pick))
      return false;
    const PolyVerts corners = from.Corners(pick->index);
    const int seg = PickedPolySegment(corners, from.Closed(pick->index), *pick);
    if (corners[static_cast<size_t>(seg)].bulge != 0.0) {
      log.push_back(cmd + "that part of the polyline is an arc; only its straight parts are supported. Nothing changed.");
      return false;
    }
    pick->seg = seg;
    return true;
  }
  case CornerKind::Circle:
    log.push_back(cmd + "1 circle ignored: " + needs + choose);
    return false;
  case CornerKind::Spline:
    log.push_back(cmd + "spline entities are not supported; nothing changed.");
    return false;
  default:
    log.push_back(cmd + "1 object ignored: only a line, " + (fillet ? "arc, " : "") + "or polyline segment can be " +
                  (fillet ? "filleted." : "chamfered."));
    return false;
  }
}

/// Solves the corner with the command's current settings. False, with the reason logged, when it cannot be cut.
static bool SolveCorner(const AppCommandState& st, bool fillet, const FilletCurve& c1, const FilletCurve& c2,
                        const FilletPoint& pick1, const FilletPoint& pick2, bool capParallel, FilletCorner* out,
                        std::vector<std::string>& log) {
  FilletFit fit = FilletFit::NoCorner;
  if (fillet) {
    const bool parallel = c1.isLine && c2.isLine && FilletLinesAreParallel(c1, c2);
    fit = !parallel ? SolveFillet(c1, c2, st.filletRadius, pick1, pick2, out)
          : capParallel ? SolveParallelCap(c1, c2, pick1, out)
                        : FilletFit::NoCorner;
    if (parallel && fit == FilletFit::NoCorner)
      log.push_back(capParallel ? "FILLET — the two lines coincide; refused."
                                : "FILLET — those two segments run in line; there is no corner to round; refused.");
    else if (parallel && fit == FilletFit::TooLarge)
      log.push_back("FILLET — the second line does not run alongside the picked end of the first; refused.");
    else if (fit == FilletFit::NoCorner)
      log.push_back("FILLET — no valid tangent arc exists for that radius; refused.");
    else if (fit == FilletFit::TooLarge)
      log.push_back("FILLET — radius " + std::to_string(st.filletRadius) + " is too large for the selected objects; refused.");
    return fit == FilletFit::Ok;
  }
  if (FilletCrossings(c1, c2).empty()) {
    log.push_back("CHAMFER — those two curves are parallel; no corner exists; refused.");
    return false;
  }
  double dist2 = st.chamferDist2;
  if (st.chamferMode != 0 &&
      !ChamferSecondDistance(c1, c2, st.chamferDist1, st.chamferAngle * kFilletTwoPi / 360.0, pick1, pick2, &dist2)) {
    log.push_back("CHAMFER — that angle does not reach the second curve; refused.");
    return false;
  }
  fit = SolveChamfer(c1, c2, st.chamferDist1, dist2, pick1, pick2, out);
  if (fit != FilletFit::Ok)
    log.push_back("CHAMFER — that distance is too large for the selected objects; refused.");
  return fit == FilletFit::Ok;
}

/// True when the settings ask for a plain corner: radius 0, or no chamfer distance.
static bool CornerIsSharp(const AppCommandState& st, bool fillet) {
  return fillet ? st.filletRadius <= 0.0 : st.chamferDist1 <= 0.0 && (st.chamferMode != 0 || st.chamferDist2 <= 0.0);
}

static void AddCornerArc(AppCommandState& st, PaperLayout* sheet, const CadArc& arc) {
  (sheet ? sheet->paperArcs : st.drawing.userArcs).push_back(arc);
  (sheet ? sheet->paperArcAttrs : st.drawing.userArcAttrs).push_back(MakeNewEntityAttrs(st));
}

static void AddCornerLine(AppCommandState& st, PaperLayout* sheet, const ray3d::Vec3& a, const ray3d::Vec3& b) {
  if (sheet) {
    sheet->paperLines.insert(sheet->paperLines.end(), {a.x, a.y, a.z, b.x, b.y, b.z});
    sheet->paperLineAttrs.push_back(MakeNewEntityAttrs(st));
  } else {
    st.drawing.pushLine(CadLineRecord{a.x, a.y, a.z, b.x, b.y, b.z});
    st.drawing.userLineAttrs.push_back(MakeNewEntityAttrs(st));
  }
}

static CadArc PlanCornerArc(const FilletCorner& c, double z) {
  CadArc arc{};
  arc.cx = c.cx, arc.cy = c.cy, arc.r = c.r, arc.z = z;
  arc.startRad = c.startRad, arc.sweepRad = c.sweepRad;
  return arc;
}

/// The arc of a corner solved in \p frame, starting at \p start. Its angles are measured in its own canonical frame,
/// FromNormal (REQ-312), not in the solve's.
static CadArc CornerArcIn(const ucs::Ucs& frame, const FilletCorner& c, const ray3d::Vec3& start) {
  const ray3d::Vec3 centre = ucs::PlaneToWorld(frame, ucs::Point2D{c.cx, c.cy});
  CadArc arc = PlanCornerArc(c, centre.z);
  ucs::Ucs own{};
  if (!ucs::FromNormal(centre, frame.zAxis, &own))
    return arc;
  const ucs::Point2D at = ucs::WorldToPlane(own, start);
  arc.cx = centre.x, arc.cy = centre.y;
  arc.startRad = std::atan2(at.y, at.x);
  arc.nx = frame.zAxis.x, arc.ny = frame.zAxis.y, arc.nz = frame.zAxis.z;
  return arc;
}

/// Two adjoining segments of one polyline. The corner becomes part of the polyline: an arc segment for FILLET, a straight
/// one for CHAMFER, so its area and length stay one object's. With trimming off the arc or line is drawn separately.
/// A corner whose segments are not level is cut in the plane they share, as two lines are.
static bool CutPolylineCorner(AppCommandState& st, PaperLayout* sheet, bool fillet, const CornerPick& first,
                              const CornerPick& second, std::vector<std::string>& log) {
  const std::string cmd = fillet ? "FILLET — " : "CHAMFER — ";
  const CornerSource from{&st.drawing, sheet};
  PolyVerts p = from.Corners(first.index);
  const size_t n = p.size(), e1 = static_cast<size_t>(first.seg), e2 = static_cast<size_t>(second.seg);
  const bool firstArrives = (e1 + 1) % n == e2;
  if (!firstArrives && (e2 + 1) % n != e1) {
    log.push_back(cmd + "those two polyline segments are not adjacent; refused.");
    return false;
  }
  const size_t at = firstArrives ? e2 : e1, before = (at + n - 1) % n, after = (at + 1) % n;
  const PolyVert corner = p[at];
  const auto spotOf = [](const PolyVert& v) { return ray3d::Vec3{v.x, v.y, v.z}; };
  const bool tilted = p[before].z != corner.z || p[after].z != corner.z;
  ucs::Ucs frame{};  // the world's own axes, so a level corner is solved on its own coordinates
  frame.origin.z = corner.z;
  if (tilted) {
    if (!ucs::FromThreePoints(spotOf(corner), spotOf(p[before]), spotOf(p[after]), &frame)) {
      log.push_back(cmd + "those two segments run in line; there is no corner to cut; refused.");
      return false;
    }
    if (frame.zAxis.z < 0.0) {  // an arc that turns left seen from above has a positive bulge, as a level one does
      frame.yAxis = ray3d::Scale(frame.yAxis, -1.0);
      frame.zAxis = ray3d::Scale(frame.zAxis, -1.0);
    }
  }
  const auto inPlane = [&](const PolyVert& v) { return ucs::WorldToPlane(frame, spotOf(v)); };
  const auto apart = [&](const PolyVert& a, const PolyVert& b) { return ray3d::Length(ray3d::Sub(spotOf(a), spotOf(b))); };
  // Each leg keeps its far end. A corner may use a leg up exactly (two rounded corners often meet), so the legs are
  // solved a hair long and a cut that lands on the far corner is moved onto it.
  const auto leg = [&](size_t far) {
    const ucs::Point2D end = inPlane(p[far]), tip = inPlane(corner);
    const double len = std::hypot(end.x - tip.x, end.y - tip.y), k = len > 0.0 ? 2.0 * kFilletLeastKept / len : 0.0;
    FilletCurve c;
    c.ax = end.x + (end.x - tip.x) * k, c.ay = end.y + (end.y - tip.y) * k;
    c.bx = tip.x, c.by = tip.y;
    return c;
  };
  const size_t far1 = firstArrives ? before : after, far2 = firstArrives ? after : before;
  const FilletCurve c1 = leg(far1), c2 = leg(far2);
  FilletCorner made;
  if (!SolveCorner(st, fillet, c1, c2, {c1.ax, c1.ay}, {c2.ax, c2.ay}, false, &made, log))
    return false;
  const auto cutAt = [&](const FilletCut& cut) {
    const ray3d::Vec3 on = ucs::PlaneToWorld(frame, ucs::Point2D{cut.x, cut.y});
    PolyVert v;
    v.x = on.x, v.y = on.y, v.z = on.z;
    return v;
  };
  const PolyVert v1 = cutAt(made.cut[0]), v2 = cutAt(made.cut[1]);
  if (CornerIsSharp(st, fillet)) {  // the segments already meet at a point
    log.push_back(cmd + (fillet ? "polyline corner trimmed to a point (radius 0)." : "polyline corner trimmed to a point (distance 0)."));
    return true;
  }

  PushUndoSnapshot(st, std::string(fillet ? "Fillet" : "Chamfer") + (sheet ? " paper geometry" : ""));
  if (!st.cornerTrimMode) {
    if (fillet)
      AddCornerArc(st, sheet, tilted ? CornerArcIn(frame, made, spotOf(v1)) : PlanCornerArc(made, corner.z));
    else
      AddCornerLine(st, sheet, {v1.x, v1.y, v1.z}, {v2.x, v2.y, v2.z});
  } else {
    PolyVert arrive = firstArrives ? v1 : v2, leave = firstArrives ? v2 : v1;
    const double bulge = fillet ? std::tan((firstArrives ? made.sweepRad : -made.sweepRad) * 0.25) : 0.0;
    const auto meets = [&](const PolyVert& v, size_t i) { return apart(v, p[i]) <= 2.0 * kFilletLeastKept; };
    const bool noArrive = meets(arrive, before), noLeave = meets(leave, after);
    PolyVert& arcFrom = noArrive ? p[before] : arrive;
    arcFrom.bulge = bulge, arcFrom.nx = frame.zAxis.x, arcFrom.ny = frame.zAxis.y, arcFrom.nz = frame.zAxis.z;
    p[at].x = leave.x, p[at].y = leave.y, p[at].z = leave.z;  // still the start of the segment that leaves the corner
    const auto spot = p.begin() + static_cast<std::ptrdiff_t>(at);
    if (noLeave && noArrive)
      p.erase(spot);
    else if (noLeave)
      *spot = arrive;
    else if (!noArrive)
      p.insert(spot, arrive);
    if (sheet)
      ReplacePaperPolylineVerts(sheet, first.index, p);
    else
      ReplacePolylineVerts(st, first.index, p);
  }
  BumpCadGpuCache(st);
  log.push_back(cmd + (fillet ? "polyline corner filleted." : "polyline corner chamfered."));
  return true;
}

/// One side of a corner between two objects: its ends in the drawing and its shape in the plane the corner is solved in.
struct CornerSide {
  bool straight = true;
  ray3d::Vec3 a, b;
  FilletCurve curve;

  /// The spot on this side at \p cut, at the elevation of the line there.
  [[nodiscard]] ray3d::Vec3 World(const FilletCut& cut, bool tilted) const {
    if (!straight)
      return {cut.x, cut.y, a.z};
    const FilletPoint u = FilletLineDirection(curve);
    const double t = FilletAlong(u, curve.ax, curve.ay, cut.x, cut.y) / std::hypot(curve.bx - curve.ax, curve.by - curve.ay);
    const ray3d::Vec3 on{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
    return tilted ? on : ray3d::Vec3{cut.x, cut.y, on.z};
  }
};

/// Two different objects: each is cut or run on to the corner, and the arc or chamfer line is added between them.
static bool CutCornerBetween(AppCommandState& st, PaperLayout* sheet, bool fillet, const CornerPick& first,
                             const CornerPick& second, std::vector<std::string>& log) {
  const std::string cmd = fillet ? "FILLET — " : "CHAMFER — ";
  const CornerSource from{&st.drawing, sheet};
  const CornerPick* const picks[2] = {&first, &second};
  CornerSide sides[2];
  for (int i = 0; i < 2; ++i) {
    const CornerPick& pick = *picks[i];
    CornerSide& side = sides[i];
    if (!from.Holds(pick)) {
      log.push_back(cmd + "could not resolve the picked geometry; refused.");
      return false;
    }
    if (pick.kind == CornerKind::Arc) {
      const CadArc& arc = from.Arc(pick.index);
      side.straight = side.curve.isLine = false;
      side.a.z = side.b.z = arc.z;
      side.curve.cx = arc.cx, side.curve.cy = arc.cy, side.curve.r = arc.r;
      side.curve.startRad = arc.startRad, side.curve.sweepRad = arc.sweepRad;
      continue;
    }
    if (pick.kind == CornerKind::Line) {
      const CadLineRecord l = from.Line(pick.index);
      side.a = {l.x0, l.y0, l.z0}, side.b = {l.x1, l.y1, l.z1};
    } else {
      if (from.Closed(pick.index)) {
        log.push_back(cmd + "a closed polyline has no free end; only an adjacent segment of the SAME polyline can be " +
                      (fillet ? "filleted" : "chamfered") + " against it.");
        return false;
      }
      const PolyVerts p = from.Corners(pick.index);
      const size_t seg = static_cast<size_t>(pick.seg);
      if (pick.seg < 0 || seg + 1 >= p.size() || (seg != 0 && seg + 2 != p.size())) {
        log.push_back(cmd + "only a polyline's own first or last segment can be " + (fillet ? "filleted" : "chamfered") +
                      " against a different object; an interior segment shares its vertex with a neighbor that would be "
                      "silently disturbed.");
        return false;
      }
      side.a = {p[seg].x, p[seg].y, p[seg].z}, side.b = {p[seg + 1].x, p[seg + 1].y, p[seg + 1].z};
    }
    side.curve.ax = side.a.x, side.curve.ay = side.a.y, side.curve.bx = side.b.x, side.curve.by = side.b.y;
  }

  // Lines at one elevation are solved in plan. Lines in 3D are solved in the plane they share (issue #373).
  CornerSide &s1 = sides[0], &s2 = sides[1];
  FilletPoint at[2] = {{first.x, first.y}, {second.x, second.y}};
  const bool tilted = s1.straight && s2.straight && !(s1.a.z == s1.b.z && s2.a.z == s2.b.z && s1.a.z == s2.a.z);
  ucs::Ucs frame{};
  if (tilted) {
    const auto off = [&s1](const ray3d::Vec3& p) {
      return ray3d::Length(ray3d::Cross(ray3d::Sub(s1.b, s1.a), ray3d::Sub(p, s1.a)));
    };
    const bool useA = off(s2.a) > off(s2.b);
    if (!ucs::FromThreePoints(s1.a, s1.b, useA ? s2.a : s2.b, &frame)) {
      log.push_back(cmd + "the two lines are degenerate; refused.");
      return false;
    }
    if (std::fabs(ucs::SignedDistanceToPlane(frame, useA ? s2.b : s2.a)) > 1e-3) {
      log.push_back(cmd + "the two lines do not share a plane (non-coplanar 3D lines are not supported); refused.");
      return false;
    }
    for (int i = 0; i < 2; ++i) {
      CornerSide& side = sides[i];
      const ucs::Point2D a = ucs::WorldToPlane(frame, side.a), b = ucs::WorldToPlane(frame, side.b);
      side.curve.ax = a.x, side.curve.ay = a.y, side.curve.bx = b.x, side.curve.by = b.y;
      // What the camera ray hits in the lines' plane; a plan pick is dropped onto its own line instead.
      ray3d::Vec3 spot = side.a;
      if (!picks[i]->ray.valid() || !ray3d::RayPlaneIntersect(picks[i]->ray, ray3d::Plane{frame.origin, frame.zAxis}, &spot)) {
        const double dx = side.b.x - side.a.x, dy = side.b.y - side.a.y, len2 = dx * dx + dy * dy;
        const double t = len2 > 0.0 ? ((picks[i]->x - side.a.x) * dx + (picks[i]->y - side.a.y) * dy) / len2 : 0.0;
        spot = {side.a.x + t * dx, side.a.y + t * dy, side.a.z + t * (side.b.z - side.a.z)};
      }
      const ucs::Point2D p = ucs::WorldToPlane(frame, spot);
      at[i] = {p.x, p.y};
    }
  }

  FilletCorner made;
  if (!SolveCorner(st, fillet, s1.curve, s2.curve, at[0], at[1], true, &made, log))
    return false;
  CadArc newArcs[2];
  for (int i = 0; i < 2 && st.cornerTrimMode; ++i) {
    const FilletCut& cut = made.cut[i];
    if (picks[i]->kind == CornerKind::Polyline) {
      const size_t seg = static_cast<size_t>(picks[i]->seg), n = from.Corners(picks[i]->index).size();
      if (n > 2 && cut.movesFirst != (seg == 0)) {
        log.push_back(cmd + "that would cut off the rest of the polyline; pick the side of the corner that joins it; refused.");
        return false;
      }
    } else if (picks[i]->kind == CornerKind::Arc) {
      CadArc& arc = newArcs[i] = from.Arc(picks[i]->index);
      const double sense = arc.sweepRad < 0.0 ? -1.0 : 1.0, angle = std::atan2(cut.y - arc.cy, cut.x - arc.cx);
      const double lo = cut.movesFirst ? angle : arc.startRad, hi = cut.movesFirst ? arc.startRad + arc.sweepRad : angle;
      arc.startRad = lo;
      arc.sweepRad = sense * (sense > 0.0 ? FilletCcwAngleDelta(lo, hi) : FilletCcwAngleDelta(hi, lo));
      if (arc.r * std::min(std::fabs(arc.sweepRad), kFilletTwoPi - std::fabs(arc.sweepRad)) < kFilletLeastKept) {
        log.push_back(cmd + "nothing would be left of the arc; refused.");
        return false;
      }
    }
  }

  PushUndoSnapshot(st, std::string(fillet ? "Fillet" : "Chamfer") + (sheet ? " paper geometry" : ""));
  const ray3d::Vec3 ends[2] = {s1.World(made.cut[0], tilted), s2.World(made.cut[1], tilted)};
  for (int i = 0; i < 2 && st.cornerTrimMode; ++i) {
    const CornerPick& pick = *picks[i];
    const bool movesFirst = made.cut[i].movesFirst;
    const ray3d::Vec3& to = ends[i];
    if (pick.kind == CornerKind::Arc) {
      (sheet ? sheet->paperArcs : st.drawing.userArcs)[static_cast<size_t>(pick.index)] = newArcs[i];
    } else if (pick.kind == CornerKind::Polyline) {
      PolyVerts p = from.Corners(pick.index);
      PolyVert& v = movesFirst ? p.front() : p.back();
      v.x = to.x, v.y = to.y, v.z = to.z;
      if (sheet)
        ReplacePaperPolylineVerts(sheet, pick.index, p);
      else
        ReplacePolylineVerts(st, pick.index, p);
    } else if (sheet) {
      const size_t k = static_cast<size_t>(pick.index) * 6 + (movesFirst ? 0 : 3);
      sheet->paperLines[k] = to.x, sheet->paperLines[k + 1] = to.y, sheet->paperLines[k + 2] = to.z;
    } else {
      const size_t k = static_cast<size_t>(pick.index);
      using C = CadLineComponent;
      st.drawing.lineComponent(k, movesFirst ? C::X0 : C::X1) = to.x;
      st.drawing.lineComponent(k, movesFirst ? C::Y0 : C::Y1) = to.y;
      st.drawing.lineComponent(k, movesFirst ? C::Z0 : C::Z1) = to.z;
    }
  }

  const bool cap = fillet && s1.straight && s2.straight && FilletLinesAreParallel(s1.curve, s2.curve);
  const bool sharp = CornerIsSharp(st, fillet) && !cap;
  if (!sharp && !fillet) {
    AddCornerLine(st, sheet, ends[0], ends[1]);
  } else if (!sharp && !tilted) {
    AddCornerArc(st, sheet, PlanCornerArc(made, 0.5 * (ends[0].z + ends[1].z)));
  } else if (!sharp) {
    AddCornerArc(st, sheet, CornerArcIn(frame, made, ends[0]));
  }
  BumpCadGpuCache(st);
  if (cap)
    log.push_back(std::string("FILLET — parallel ") + (tilted ? "3D " : "") +
                  "lines connected by a semicircle (radius set by the gap between them, not the current FILLET radius).");
  else if (sharp)
    log.push_back(cmd + "corner trimmed to a point (" + (fillet ? "radius" : "distance") + " 0).");
  else
    log.push_back(cmd + (!fillet ? "corner chamfered." : tilted ? "3D corner filleted." : "corner filleted."));
  return true;
}

static bool CutCorner(AppCommandState& st, PaperLayout* sheet, bool fillet, const CornerPick& first, const CornerPick& second,
                      std::vector<std::string>& log) {
  const std::string cmd = fillet ? "FILLET — " : "CHAMFER — ";
  if (first.kind != second.kind || first.index != second.index)
    return CutCornerBetween(st, sheet, fillet, first, second, log);
  if (first.kind != CornerKind::Polyline) {
    log.push_back(cmd + "select two different objects.");
    return false;
  }
  if (first.seg == second.seg) {
    log.push_back(cmd + "select two different segments.");
    return false;
  }
  return CutPolylineCorner(st, sheet, fillet, first, second, log);
}

static std::string FilletPromptSuffix(const AppCommandState& st) {
  char buf[96];
  PrintRounded(buf, sizeof(buf), "<R=%.3f, %s>", static_cast<double>(st.filletRadius),
               st.cornerTrimMode ? "Trim" : "No trim");
  return buf;
}

void StartFilletCommand(AppCommandState& st, std::vector<std::string>& log) {
  ResetPaperModifyDrafts(st);
  if (st.activeSpaceIndex != kModelSpaceIndex && !InFloatingModelSpace(st)) {
    stepengine::EndSession(st);
    st.paperFilletPhase = 1;
    st.paperFilletFirstEntity = PaperEntityRef{};
    st.paperFilletFirstPolySeg = -1;
    log.push_back("FILLET — select first object " + FilletPromptSuffix(st) + ". ESC cancels.");
    return;
  }
  ClearPendingViewportZoom(st);
  stepengine::BeginSession(st, std::make_unique<stepengine::FilletSession>(false), true);
  log.push_back("FILLET — select first object or [Radius/Trim] " + FilletPromptSuffix(st) + ". ESC cancels.");
}

void HandleFilletViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log,
                              const ray3d::Ray* pickRay) {
  auto* sess = st.sessionAs<stepengine::FilletSession>();
  if (!sess)
    return;
  using FP = stepengine::FilletPhase;
  if (sess->solidAwaitingRadius) {
    log.push_back("FILLET — type a fillet radius for the selected edge(s), or ESC to cancel.");
    return;
  }
  SelectedEntity hit{};
  double d2 = 0.0;
  if (!PickClosestCadEntity(st, wx, wy, CadOffsetEntityPickTolWorld(st), &hit, &d2, pickRay)) {
    log.push_back("FILLET — no object at pick.");
    return;
  }
  CornerPick pick = CornerPickOf(hit, -1, wx, wy);
  if (pickRay)
    pick.ray = *pickRay;
  if (!CornerEligible({&st.drawing, nullptr}, true, &pick, log))
    return;

  if (sess->phase == FP::WaitFirstEntity) {
    sess->firstEntity = hit;
    sess->firstPolySeg = pick.seg;
    sess->firstPickX = wx;
    sess->firstPickY = wy;
    sess->firstPickRay = pick.ray;
    sess->phase = FP::WaitSecondEntity;
    log.push_back("FILLET — select second object:");
    return;
  }
  CornerPick first = CornerPickOf(sess->firstEntity, sess->firstPolySeg, sess->firstPickX, sess->firstPickY);
  first.ray = sess->firstPickRay;
  const bool sameObject = first.kind == pick.kind && first.index == pick.index;
  if (!CutCorner(st, nullptr, true, first, pick, log) && sameObject && first.seg == pick.seg)
    return;  // the second pick is still wanted

  sess->phase = FP::WaitFirstEntity;
  sess->firstEntity = SelectedEntity{};
  sess->firstPolySeg = -1;
  log.push_back("FILLET — select first object or [Radius/Trim] " + FilletPromptSuffix(st) + ". ESC cancels.");
}

bool HandleFilletText(AppCommandState& st, const std::string& lineIn, std::vector<std::string>& log) {
  auto* sess = st.sessionAs<stepengine::FilletSession>();
  const bool paperMode = !sess && st.paperFilletPhase != 0;
  if (!sess && !paperMode)
    return false;
  using FP = stepengine::FilletPhase;
  const std::string line = StringUtil::trimCopy(lineIn);
  const std::string low = StringUtil::toLowerAsciiCopy(line);
  if (sess && sess->phase != FP::WaitFirstEntity) {
    log.push_back("FILLET — pick the second object in the viewport, or ESC to cancel.");
    return false;
  }
  bool& awaitingRadius = sess ? sess->textAwaitingRadius : st.paperFilletAwaitingRadius;
  bool& awaitingTrim = sess ? sess->textAwaitingTrim : st.paperFilletAwaitingTrim;
  if (sess && sess->solidAwaitingRadius) {
    double want = static_cast<double>(st.filletRadius);
    if (!line.empty()) {
      double v = 0.0;
      if (!ParseOneFloat(line, &v) || !std::isfinite(v)) {
        log.push_back("FILLET - radius must be a number. Type one, or ESC to cancel:");
        return false;
      }
      want = static_cast<double>(v);
    }
    if (!CadApplyFilletToSelectedEdges(st, want, log)) {
      log.push_back("FILLET - specify a different radius, or ESC to cancel:");
      return true;
    }
    st.filletRadius = want;
    stepengine::EndSession(st);
    return true;
  }
  if (awaitingRadius) {
    double v = 0.0;
    if (!ParseOneFloat(line, &v) || !(v >= 0.0) || !std::isfinite(v)) {
      log.push_back("FILLET — radius must be a non-negative finite number.");
      return false;
    }
    st.filletRadius = v;
    awaitingRadius = false;
    log.push_back("FILLET — radius set to " + std::to_string(v) + ". Select first object or [Radius/Trim]:");
    return true;
  }
  if (awaitingTrim) {
    if (low == "t" || low == "trim") {
      st.cornerTrimMode = 1;
    } else if (low == "n" || low == "notrim" || low == "no trim") {
      st.cornerTrimMode = 0;
    } else {
      log.push_back("FILLET — type T (Trim) or N (No trim).");
      return false;
    }
    awaitingTrim = false;
    log.push_back(std::string("FILLET — trim mode set to ") + (st.cornerTrimMode ? "Trim" : "No trim") +
                  ". Select first object or [Radius/Trim]:");
    return true;
  }
  if (sess && CadSubObjectSelectionIsAllEdges(st)) {
    double want = static_cast<double>(st.filletRadius);
    bool answered = line.empty();
    if (!line.empty()) {
      double v = 0.0;
      if (ParseOneFloat(line, &v) && std::isfinite(v)) {
        want = static_cast<double>(v);
        answered = true;
      }
    }
    if (answered) {
      if (!CadApplyFilletToSelectedEdges(st, want, log)) {
        log.push_back("FILLET - specify a different radius, or ESC to cancel:");
        return true;
      }
      st.filletRadius = want;
      stepengine::EndSession(st);
      return true;
    }
    if (!line.empty() && low != "r" && low != "radius" && low != "t" && low != "trim") {
      log.push_back("FILLET - radius must be a number. Type one, or ESC to cancel:");
      return false;
    }
  }
  if (low == "r" || low == "radius") {
    awaitingRadius = true;
    log.push_back("FILLET — specify fillet radius <" + std::to_string(st.filletRadius) + ">:");
    return true;
  }
  if (low == "t" || low == "trim") {
    awaitingTrim = true;
    log.push_back(std::string("FILLET — Enter Trim mode option [Trim/No trim] <") +
                  (st.cornerTrimMode ? "Trim" : "No trim") + ">:");
    return true;
  }
  log.push_back("FILLET — type R (Radius) or T (Trim), or pick an object in the viewport.");
  return false;
}

bool PaperFilletEligibility(const PaperLayout& L, const PaperEntityRef& ref, double pickX, double pickY,
                            int* outPolySeg, std::vector<std::string>& log) {
  CornerPick pick = CornerPickOf(ref, -1, pickX, pickY);
  const bool ok = CornerEligible({nullptr, &L}, true, &pick, log);
  *outPolySeg = pick.seg;
  return ok;
}

bool ApplyFilletToPaperEntities(AppCommandState& st, const PaperEntityRef& first, int firstPolySeg,
                                double firstPickX, double firstPickY, const PaperEntityRef& second,
                                int secondPolySeg, double pickX, double pickY, std::vector<std::string>& log) {
  PaperLayout* L = ActivePaperGeometryTarget(st);
  return L && CutCorner(st, L, true, CornerPickOf(first, firstPolySeg, firstPickX, firstPickY),
                        CornerPickOf(second, secondPolySeg, pickX, pickY), log);
}

static std::string ChamferPromptSuffix(const AppCommandState& st) {
  char buf[128];
  if (st.chamferMode == 0)
    PrintRounded(buf, sizeof(buf), "<D1=%.3f, D2=%.3f, %s>", static_cast<double>(st.chamferDist1),
                 static_cast<double>(st.chamferDist2), st.cornerTrimMode ? "Trim" : "No trim");
  else
    PrintRounded(buf, sizeof(buf), "<D=%.3f, A=%.1f, %s>", static_cast<double>(st.chamferDist1),
                 static_cast<double>(st.chamferAngle), st.cornerTrimMode ? "Trim" : "No trim");
  return buf;
}

void StartChamferCommand(AppCommandState& st, std::vector<std::string>& log) {
  ResetPaperModifyDrafts(st);
  if (st.activeSpaceIndex != kModelSpaceIndex && !InFloatingModelSpace(st)) {
    stepengine::EndSession(st);
    st.paperChamferPhase = 1;
    st.paperChamferFirstEntity = PaperEntityRef{};
    st.paperChamferFirstPolySeg = -1;
    log.push_back("CHAMFER — select first object " + ChamferPromptSuffix(st) + ". ESC cancels.");
    return;
  }
  ClearPendingViewportZoom(st);
  stepengine::BeginSession(st, std::make_unique<stepengine::ChamferSession>(false), true);
  log.push_back("CHAMFER — select first object or [Distance/Angle/Trim] " + ChamferPromptSuffix(st) +
               ". ESC cancels.");
}

void HandleChamferViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log,
                               const ray3d::Ray* pickRay) {
  auto* sess = st.sessionAs<stepengine::ChamferSession>();
  if (!sess)
    return;
  using CP = stepengine::ChamferPhase;
  SelectedEntity hit{};
  double d2 = 0.0;
  if (!PickClosestCadEntity(st, wx, wy, CadOffsetEntityPickTolWorld(st), &hit, &d2, pickRay)) {
    log.push_back("CHAMFER — no object at pick.");
    return;
  }
  CornerPick pick = CornerPickOf(hit, -1, wx, wy);
  if (pickRay)
    pick.ray = *pickRay;
  if (!CornerEligible({&st.drawing, nullptr}, false, &pick, log))
    return;

  if (sess->phase == CP::WaitFirstEntity) {
    sess->firstEntity = hit;
    sess->firstPolySeg = pick.seg;
    sess->firstPickX = wx;
    sess->firstPickY = wy;
    sess->firstPickRay = pick.ray;
    sess->phase = CP::WaitSecondEntity;
    log.push_back("CHAMFER — select second object:");
    return;
  }
  CornerPick first = CornerPickOf(sess->firstEntity, sess->firstPolySeg, sess->firstPickX, sess->firstPickY);
  first.ray = sess->firstPickRay;
  const bool sameObject = first.kind == pick.kind && first.index == pick.index;
  if (!CutCorner(st, nullptr, false, first, pick, log) && sameObject && first.seg == pick.seg)
    return;  // the second pick is still wanted

  sess->phase = CP::WaitFirstEntity;
  sess->firstEntity = SelectedEntity{};
  sess->firstPolySeg = -1;
  log.push_back("CHAMFER — select first object or [Distance/Angle/Trim] " + ChamferPromptSuffix(st) +
               ". ESC cancels.");
}

bool HandleChamferText(AppCommandState& st, const std::string& lineIn, std::vector<std::string>& log) {
  auto* sess = st.sessionAs<stepengine::ChamferSession>();
  const bool paperMode = !sess && st.paperChamferPhase != 0;
  if (!sess && !paperMode)
    return false;
  using CP = stepengine::ChamferPhase;
  const std::string line = StringUtil::trimCopy(lineIn);
  const std::string low = StringUtil::toLowerAsciiCopy(line);
  if (sess && sess->phase != CP::WaitFirstEntity) {
    log.push_back("CHAMFER — pick the second object in the viewport, or ESC to cancel.");
    return false;
  }
  bool& awaitingFirst = sess ? sess->textAwaitingFirstValue : st.paperChamferAwaitingFirstValue;
  bool& awaitingSecond = sess ? sess->textAwaitingSecondDist : st.paperChamferAwaitingSecondDist;
  bool& awaitingAngle = sess ? sess->textAwaitingAngle : st.paperChamferAwaitingAngle;
  bool& awaitingTrim = sess ? sess->textAwaitingTrim : st.paperChamferAwaitingTrim;
  if (sess && sess->solidAwaitingDistance) {
    double want = static_cast<double>(st.chamferDist1);
    if (!line.empty()) {
      double v = 0.0;
      if (!ParseOneFloat(line, &v) || !std::isfinite(v)) {
        log.push_back("CHAMFER - distance must be a number. Type one, or ESC to cancel:");
        return false;
      }
      want = static_cast<double>(v);
    }
    if (!CadApplyChamferToSelectedEdges(st, want, log)) {
      log.push_back("CHAMFER - specify a different distance, or ESC to cancel:");
      return true;
    }
    st.chamferDist1 = want;
    stepengine::EndSession(st);
    return true;
  }
  if (awaitingFirst) {
    double v = 0.0;
    if (!ParseOneFloat(line, &v) || !(v >= 0.0) || !std::isfinite(v)) {
      log.push_back("CHAMFER — must be a non-negative finite number.");
      return false;
    }
    st.chamferDist1 = v;
    awaitingFirst = false;
    if (st.chamferMode == 0) {
      awaitingSecond = true;
      log.push_back("CHAMFER — specify second distance <" + std::to_string(st.chamferDist2) + ">:");
    } else {
      awaitingAngle = true;
      log.push_back("CHAMFER — specify angle in degrees <" + std::to_string(st.chamferAngle) + ">:");
    }
    return true;
  }
  if (awaitingSecond) {
    double v = 0.0;
    if (!ParseOneFloat(line, &v) || !(v >= 0.0) || !std::isfinite(v)) {
      log.push_back("CHAMFER — must be a non-negative finite number.");
      return false;
    }
    st.chamferDist2 = v;
    awaitingSecond = false;
    log.push_back("CHAMFER — distances set. Select first object or [Distance/Angle/Trim]:");
    return true;
  }
  if (awaitingAngle) {
    double v = 0.0;
    if (!ParseOneFloat(line, &v) || !std::isfinite(v) || v <= 0.0 || v >= 180.0) {
      log.push_back("CHAMFER — angle must be a finite number strictly between 0 and 180 degrees.");
      return false;
    }
    st.chamferAngle = v;
    awaitingAngle = false;
    log.push_back("CHAMFER — distance/angle set. Select first object or [Distance/Angle/Trim]:");
    return true;
  }
  if (awaitingTrim) {
    if (low == "t" || low == "trim") {
      st.cornerTrimMode = 1;
    } else if (low == "n" || low == "notrim" || low == "no trim") {
      st.cornerTrimMode = 0;
    } else {
      log.push_back("CHAMFER — type T (Trim) or N (No trim).");
      return false;
    }
    awaitingTrim = false;
    log.push_back(std::string("CHAMFER — trim mode set to ") + (st.cornerTrimMode ? "Trim" : "No trim") +
                 ". Select first object or [Distance/Angle/Trim]:");
    return true;
  }
  if (sess && CadSubObjectSelectionIsAllEdges(st)) {
    double want = static_cast<double>(st.chamferDist1);
    bool answered = line.empty();
    if (!line.empty()) {
      double v = 0.0;
      if (ParseOneFloat(line, &v) && std::isfinite(v)) {
        want = static_cast<double>(v);
        answered = true;
      }
    }
    if (answered) {
      if (!CadApplyChamferToSelectedEdges(st, want, log)) {
        log.push_back("CHAMFER - specify a different distance, or ESC to cancel:");
        return true;
      }
      st.chamferDist1 = want;
      stepengine::EndSession(st);
      return true;
    }
  }
  if (low == "d" || low == "distance") {
    st.chamferMode = 0;
    awaitingFirst = true;
    log.push_back("CHAMFER Distance — specify first distance <" + std::to_string(st.chamferDist1) + ">:");
    return true;
  }
  if (low == "a" || low == "angle") {
    st.chamferMode = 1;
    awaitingFirst = true;
    log.push_back("CHAMFER Angle — specify distance <" + std::to_string(st.chamferDist1) + ">:");
    return true;
  }
  if (low == "t" || low == "trim") {
    awaitingTrim = true;
    log.push_back(std::string("CHAMFER — Enter Trim mode option [Trim/No trim] <") +
                 (st.cornerTrimMode ? "Trim" : "No trim") + ">:");
    return true;
  }
  log.push_back("CHAMFER — type D (Distance), A (Angle), or T (Trim), or pick an object in the viewport.");
  return false;
}

bool PaperChamferEligibility(const PaperLayout& L, const PaperEntityRef& ref, double pickX, double pickY,
                             int* outPolySeg, std::vector<std::string>& log) {
  CornerPick pick = CornerPickOf(ref, -1, pickX, pickY);
  const bool ok = CornerEligible({nullptr, &L}, false, &pick, log);
  *outPolySeg = pick.seg;
  return ok;
}

bool ApplyChamferToPaperEntities(AppCommandState& st, const PaperEntityRef& first, int firstPolySeg,
                                double firstPickX, double firstPickY, const PaperEntityRef& second,
                                int secondPolySeg, double pickX, double pickY, std::vector<std::string>& log) {
  PaperLayout* L = ActivePaperGeometryTarget(st);
  return L && CutCorner(st, L, false, CornerPickOf(first, firstPolySeg, firstPickX, firstPickY),
                        CornerPickOf(second, secondPolySeg, pickX, pickY), log);
}
