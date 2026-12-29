#include "CadCommandsInternal.hpp"
#include "modify/CadOffsetInternal.hpp"
#include "modify/CadPolylineSpan.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

static inline double ArcLengthOf(double r, double sweepRad) { return std::fabs(r * sweepRad); }

/// Plan length of an open polyline, arcs included. LENGTHEN never calls this on a closed polyline.
static inline double PolylineOpenLengthOf(const AppCommandState& st, int pi) {
  if (pi < 0 || (static_cast<size_t>(pi)+ 1) >= st.drawing.userPolylineOffsets.size())
    return 0.0;
  return PolyPlanLength(PolylineVertsOf(st, pi), false);
}

/// True when (px,py) is nearer (x0,y0) than (x1,y1) — the same squared-distance tie-break TRIM
/// uses to decide which end of a Line a pick is closest to (TrimSegmentIntersectPickSide's
/// `dA <= dB`), generalized: every two-endpoint entity LENGTHEN touches uses this one comparison,
/// with its two points computed inline per type (this codebase has no shared "get the endpoints of
/// this entity" helper — confirmed by research — so this follows the established idiom rather than
/// inventing one).
static inline bool NearerToFirstPoint(double px, double py, double x0, double y0, double x1, double y1) {
  const double d0 = (px - x0) * (px - x0) + (py - y0) * (py - y0);
  const double d1 = (px - x1) * (px - x1) + (py - y1) * (py - y1);
  return d0 <= d1;
}

/// Applies `newLength` to a Line, moving the end nearest the original pick (`nearFirst` selects
/// (x0,y0) vs (x1,y1)) and holding the other end fixed. Rejects — does not clamp — a result that
/// would collapse the line or an already-degenerate source (REQ-201: LENGTHEN must say why it did
/// nothing, the same convention TRIM's degenerate-length delete and OFFSET's refusals follow).
static inline bool ApplyLengthenToLine(AppCommandState& st, int index, bool nearFirst, double newLength,
                                std::vector<std::string>& log, bool pushUndo = true) {
  const size_t k = static_cast<size_t>(index);
  if (k >= st.drawing.lineCount())
    return false;
  const double x0 = st.drawing.line(k).x0, y0 = st.drawing.line(k).y0;
  const double x1 = st.drawing.line(k).x1, y1 = st.drawing.line(k).y1;
  const double fixedX = nearFirst ? x1 : x0, fixedY = nearFirst ? y1 : y0;
  const double movingX = nearFirst ? x0 : x1, movingY = nearFirst ? y0 : y1;
  const double dx = movingX - fixedX, dy = movingY - fixedY;
  const double curLen = std::hypot(dx, dy);
  if (curLen < 1e-9) {
    log.push_back("LENGTHEN — the line is degenerate; there is no direction to extend along.");
    return false;
  }
  if (!(newLength > 1e-6) || !std::isfinite(newLength)) {
    log.push_back("LENGTHEN — that change would collapse the line to zero length; refused.");
    return false;
  }
  const double ux = dx / curLen, uy = dy / curLen;
  const double newX = fixedX + ux * newLength, newY = fixedY + uy * newLength;
  // FILLET (REQ-103 step 6a) reuses this function twice (plus an Arc creation) as ONE atomic
  // fillet, and pushes its own single "Fillet" snapshot up front — pushUndo=false there suppresses
  // this function's own push so a fillet is one undo step, not three (the bug this parameter fixes,
  // caught by fillet-lines-basic.txt's own UNDO/REDO round-trip, TASK-102 task log).
  if (pushUndo)
    PushUndoSnapshot(st, "Lengthen");
  // The end runs on along the line itself, so a sloped line keeps its grade.
  const double z0 = st.drawing.line(k).z0, z1 = st.drawing.line(k).z1;
  const double fixedZ = nearFirst ? z1 : z0, newZ = fixedZ + ((nearFirst ? z0 : z1) - fixedZ) * (newLength / curLen);
  st.drawing.lineComponent(k, nearFirst ? CadLineComponent::X0 : CadLineComponent::X1) = newX;
  st.drawing.lineComponent(k, nearFirst ? CadLineComponent::Y0 : CadLineComponent::Y1) = newY;
  st.drawing.lineComponent(k, nearFirst ? CadLineComponent::Z0 : CadLineComponent::Z1) = newZ;
  return true;
}

/// Applies `newLength` to an Arc, holding its RADIUS fixed and changing only `startRad`/
/// `sweepRad` — deliberately NOT the model the existing Arc grip-drag (`ApplyEntityGripPoint`)
/// uses, which re-fits the radius on every drag; that is right for a free grip drag and wrong
/// here, where only the length along the arc may change. `nearFirst` selects the start endpoint
/// (true) or the end endpoint (false) as the one that moves; the other stays exactly fixed.
static inline bool ApplyLengthenToArc(AppCommandState& st, int index, bool nearFirst, double newLength,
                               std::vector<std::string>& log, bool pushUndo = true) {
  if (index < 0 || static_cast<size_t>(index) >= st.drawing.userArcs.size())
    return false;
  CadArc& a = st.drawing.userArcs[static_cast<size_t>(index)];
  if (a.r < 1e-6) {
    log.push_back("LENGTHEN — the arc's radius is degenerate; there is no length to change.");
    return false;
  }
  if (!(newLength > 1e-6) || !std::isfinite(newLength)) {
    log.push_back("LENGTHEN — that change would collapse the arc to zero length; refused.");
    return false;
  }
  constexpr double kTwoPi = 6.28318530717958647692;
  const double newAbsSweep = newLength / a.r;
  if (newAbsSweep >= kTwoPi - 1e-4) {
    log.push_back("LENGTHEN — that length would take the arc past a full circle; refused.");
    return false;
  }
  // Grows/shrinks in the sweep's OWN rotational sense (CW arcs have a negative sweepRad), so the
  // sign of the change always matches the sign of the existing sweep rather than assuming CCW.
  const double deltaTheta = std::copysign(newAbsSweep - std::fabs(a.sweepRad), a.sweepRad);
  if (pushUndo)  // see ApplyLengthenToLine's own comment on this parameter (FILLET, REQ-103 step 6a)
    PushUndoSnapshot(st, "Lengthen");
  if (nearFirst) {
    // Extending from the start: the END (start+sweep) must stay put, so the start absorbs the
    // whole angular change in the opposite sign while sweep grows by the same amount.
    a.startRad -= deltaTheta;
    a.sweepRad += deltaTheta;
  } else {
    // Extending from the end: the start stays put; the sweep alone grows toward the new end.
    a.sweepRad += deltaTheta;
  }
  return true;
}

/// Applies `newLength` (the polyline's new TOTAL length) by moving only the picked end, along its own segment's line or
/// arc — the rest of the polyline is untouched. This is AutoCAD's LENGTHEN on a polyline, and it is also the only
/// definition that keeps every OTHER vertex's position meaningful.
static inline bool ApplyLengthenToPolylineEnd(AppCommandState& st, int pi, bool nearFirst, double newLength,
                                       std::vector<std::string>& log, bool pushUndo = true) {
  if (pi < 0 || (static_cast<size_t>(pi)+ 1) >= st.drawing.userPolylineOffsets.size())
    return false;
  PolyVerts corners = PolylineVertsOf(st, pi);
  if (corners.size() < 2)
    return false;
  if (!(newLength > 1e-6) || !std::isfinite(newLength)) {
    log.push_back("LENGTHEN — that change would collapse the polyline to zero length; refused.");
    return false;
  }
  const size_t end = nearFirst ? 0 : corners.size() - 2;
  const double segLen = PolySegmentLength(corners, end);
  if (segLen < 1e-9) {
    log.push_back("LENGTHEN — the polyline's end segment is degenerate; there is no direction to extend along.");
    return false;
  }
  if (corners[end].TiltedArc()) {
    log.push_back("LENGTHEN — the polyline's end segment is an arc tilted out of plan; refused.");
    return false;
  }
  const double newSegLen = segLen + newLength - PolyPlanLength(corners, false);
  if (!(newSegLen > 1e-6)) {
    log.push_back("LENGTHEN — that change would collapse the polyline's end segment; refused.");
    return false;
  }
  if (!SetEndSegmentLength(&corners, nearFirst, newSegLen)) {
    log.push_back("LENGTHEN — that length would take the polyline's end arc past a full circle; refused.");
    return false;
  }
  if (pushUndo)  // see ApplyLengthenToLine's own comment on this parameter (FILLET, REQ-103 step 6a)
    PushUndoSnapshot(st, "Lengthen");
  ReplacePolylineVerts(st, pi, corners);
  return true;
}

/// Single choke point: dispatches by entity type, refusing anything not Line/Arc/open-Polyline

/// exists exactly once for the paper store (as it already does for the model store).
static inline bool ApplyLengthToPaperEntityMutation(AppCommandState& st, PaperLayout* L, const PaperEntityRef& ref,
                                             bool nearFirst, double curLen, double newLen, const char* cmdName,
                                             std::vector<std::string>& log) {
  const std::string undoName = std::string(cmdName) + " paper geometry";
  switch (ref.type) {
  case PaperEntityRef::Type::Line: {
    const size_t k = static_cast<size_t>(ref.index) * 6;
    const double x0 = L->paperLines[k], y0 = L->paperLines[k + 1];
    const double x1 = L->paperLines[k + 3], y1 = L->paperLines[k + 4];
    const double fixedX = nearFirst ? x1 : x0, fixedY = nearFirst ? y1 : y0;
    const double movingX = nearFirst ? x0 : x1, movingY = nearFirst ? y0 : y1;
    const double dx = movingX - fixedX, dy = movingY - fixedY;
    const double ux = dx / curLen, uy = dy / curLen;
    const double nx = fixedX + ux * newLen, ny = fixedY + uy * newLen;
    PushUndoSnapshot(st, undoName.c_str());
    if (nearFirst) { L->paperLines[k] = nx; L->paperLines[k + 1] = ny; }
    else { L->paperLines[k + 3] = nx; L->paperLines[k + 4] = ny; }
    break;
  }
  case PaperEntityRef::Type::Arc: {
    CadArc& a = L->paperArcs[static_cast<size_t>(ref.index)];
    const double newAbsSweep = newLen / a.r;
    if (newAbsSweep >= 6.28318530717958647692 - 1e-4) {
      log.push_back(std::string(cmdName) + " — that length would take the arc past a full circle; refused.");
      return false;
    }
    PushUndoSnapshot(st, undoName.c_str());
    const double deltaTheta = std::copysign(newAbsSweep - std::fabs(a.sweepRad), a.sweepRad);
    if (nearFirst) { a.startRad -= deltaTheta; a.sweepRad += deltaTheta; }
    else { a.sweepRad += deltaTheta; }
    break;
  }
  case PaperEntityRef::Type::Polyline: {
    PolyVerts corners = PaperPolylineVertsOf(*L, ref.index);
    const double segLen = PolySegmentLength(corners, nearFirst ? 0 : corners.size() - 2);
    const double newSegLen = segLen + (newLen - curLen);
    if (segLen <= 1e-9 || newSegLen <= 1e-6 || !SetEndSegmentLength(&corners, nearFirst, newSegLen)) {
      log.push_back(std::string(cmdName) + " — the polyline's end segment cannot take that length; refused.");
      return false;
    }
    PushUndoSnapshot(st, undoName.c_str());
    ReplacePaperPolylineVerts(L, ref.index, corners);
    break;
  }
  default:
    return false;
  }
  return true;
}


// inside `namespace OffsetCmd`, so a using-declaration is the least-code way to name it here).
using OffsetCmd::ClosestPointOnSegment;
