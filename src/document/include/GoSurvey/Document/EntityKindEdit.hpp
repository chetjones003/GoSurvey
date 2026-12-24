#pragma once

/// Document-owned ERASE and STRETCH for every entity kind Document stores (ADR-0011, issue #1700
/// phase 4). The transform, bounds and duplicate operations are in EntityKindOps.hpp. Kinds owned
/// by other systems (feature lines, surfaces, point clouds, survey points, alignments and PDF
/// underlays) are erased and stretched by Commands through those systems' own functions.

#include <GoSurvey/Document/EntityKindOps.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace GoSurvey::Document {

// -----------------------------------------------------------------------------------------------
// ERASE
// -----------------------------------------------------------------------------------------------

namespace entityedit_detail {

template <class T>
bool EraseInVector(std::vector<T>& items, std::vector<EntityAttributes>& attrs, std::size_t index) {
  if (index >= items.size())
    return false;
  items.erase(items.begin() + static_cast<std::ptrdiff_t>(index));
  if (index < attrs.size())
    attrs.erase(attrs.begin() + static_cast<std::ptrdiff_t>(index));
  return true;
}

}  // namespace entityedit_detail

/// Removes polyline \p index with its vertices, its per-vertex bulges and normals, its closed flag
/// and its attributes. Later polylines keep their vertices; their offsets shift down.
inline bool ErasePolyline(CadDrawingEntityStore& store, std::size_t index) {
  if (index + 1 >= store.userPolylineOffsets.size())
    return false;
  const int a = store.userPolylineOffsets[index];
  const int b = store.userPolylineOffsets[index + 1];
  if (a < 0 || b < a)
    return false;
  store.eraseVertexRange(static_cast<std::size_t>(a), static_cast<std::size_t>(b));
  // REQ-316 / ADR-047: the bulge side-car is per VERTEX, so its cut span is [a, b).
  if (!store.userPolylineVertsBulge.empty() && static_cast<std::size_t>(b) <= store.userPolylineVertsBulge.size())
    store.userPolylineVertsBulge.erase(store.userPolylineVertsBulge.begin() + a,
                                       store.userPolylineVertsBulge.begin() + b);
  // REQ-325 / ADR-053: the same per-vertex span, three floats wide.
  if (!store.userPolylineVertsNormal.empty() && static_cast<std::size_t>(b) * 3 <= store.userPolylineVertsNormal.size())
    store.userPolylineVertsNormal.erase(store.userPolylineVertsNormal.begin() + static_cast<std::ptrdiff_t>(a) * 3,
                                        store.userPolylineVertsNormal.begin() + static_cast<std::ptrdiff_t>(b) * 3);
  const int removed = b - a;
  std::vector<int>& off = store.userPolylineOffsets;
  off.erase(off.begin() + static_cast<std::ptrdiff_t>(index) + 1);
  for (std::size_t i = index + 1; i < off.size(); ++i)
    off[i] -= removed;
  // Erasing the only polyline leaves `{0}`, which is not how the store spells "no polylines": an
  // empty table is, and the file reader rejects a single entry (issue #60, REQ-079).
  if (off.size() == 1)
    off.clear();
  if (index < store.userPolylineClosed.size())
    store.userPolylineClosed.erase(store.userPolylineClosed.begin() + static_cast<std::ptrdiff_t>(index));
  if (index < store.userPolylineAttrs.size())
    store.userPolylineAttrs.erase(store.userPolylineAttrs.begin() + static_cast<std::ptrdiff_t>(index));
  return true;
}

/// Removes pipe run \p index and its place in every piping network; the networks' later run indices
/// shift down with the store (issue #486 / REQ-345).
inline bool ErasePipeRun(CadDrawingEntityStore& store, std::size_t index) {
  if (!entityedit_detail::EraseInVector(store.cadPipeRuns, store.cadPipeRunAttrs, index))
    return false;
  const int idx = static_cast<int>(index);
  for (CadPipingSystem& sys : store.cadPipingSystems) {
    std::vector<int>& runs = sys.pipeRunIndices;
    runs.erase(std::remove(runs.begin(), runs.end(), idx), runs.end());
    for (int& ri : runs)
      if (ri > idx)
        --ri;
  }
  return true;
}

/// True when \ref EraseEntity can remove \p kind: every kind Document stores.
[[nodiscard]] constexpr bool HasEntityErase(EntityKind kind) { return HasEntityKindOps(kind); }

/// Removes the entity \p ref names, with its attributes and side-car data. Later entities of the
/// same kind shift down by one, so erase several of one kind highest index first, as
/// \ref EraseEntities does. Returns false if \p ref is out of range or not a Document kind.
inline bool EraseEntity(CadDrawingEntityStore& store, const EntityRef& ref) {
  if (!ref.valid())
    return false;
  const std::size_t ix = static_cast<std::size_t>(ref.index);
  using entityedit_detail::EraseInVector;
  switch (ref.kind) {
  case EntityKind::Line:
    if (ix >= store.lineCount())
      return false;
    store.eraseLine(ix);
    if (ix < store.userLineAttrs.size())
      store.userLineAttrs.erase(store.userLineAttrs.begin() + static_cast<std::ptrdiff_t>(ix));
    return true;
  case EntityKind::Circle:
    if (ix >= store.circleCount())
      return false;
    // One whole record (stride 4) comes out (issue #62), with its plane normal.
    store.eraseCircle(ix);
    if (ix < store.userCircleAttrs.size())
      store.userCircleAttrs.erase(store.userCircleAttrs.begin() + static_cast<std::ptrdiff_t>(ix));
    EraseCircleNormal(store.userCircleNormals, ix);
    return true;
  case EntityKind::Arc:            return EraseInVector(store.userArcs, store.userArcAttrs, ix);
  case EntityKind::Ellipse:        return EraseInVector(store.userEllipses, store.userEllAttrs, ix);
  case EntityKind::Polyline:       return ErasePolyline(store, ix);
  case EntityKind::Annotation:     return EraseInVector(store.cadAnnotations, store.cadAnnotationAttrs, ix);
  case EntityKind::FilledRegion:   return EraseInVector(store.cadFilledRegions, store.cadFilledRegionAttrs, ix);
  // A mesh or solid is a shared pointer: removing it is the one undo step. Display caches key on a
  // weak pointer, so the erased entry expires on its own.
  case EntityKind::Mesh:           return EraseInVector(store.cadMeshes, store.cadMeshAttrs, ix);
  case EntityKind::Solid:          return EraseInVector(store.cadSolids, store.cadSolidAttrs, ix);
  case EntityKind::Table:          return EraseInVector(store.cadTables, store.cadTableAttrs, ix);
  case EntityKind::BlockRef:       return EraseInVector(store.cadBlockRefs, store.cadBlockRefAttrs, ix);
  case EntityKind::PositionMarker: return EraseInVector(store.cadPositionMarkers, store.cadPositionMarkerAttrs, ix);
  case EntityKind::Multileader:    return EraseInVector(store.cadMultileaders, store.cadMultileaderAttrs, ix);
  case EntityKind::Spline:         return EraseInVector(store.cadSplines, store.cadSplineAttrs, ix);
  case EntityKind::Point:          return EraseInVector(store.cadPoints, store.cadPointAttrs, ix);
  case EntityKind::PipeRun:        return ErasePipeRun(store, ix);
  case EntityKind::FeatureLine:
  case EntityKind::Surface:
  case EntityKind::PointCloud:
    return false;
  }
  return false;
}

/// Erases every entity in \p refs, ignoring duplicates and kinds Document does not store. Each kind
/// is erased highest index first, so no removal shifts an index not yet used. Returns how many were
/// erased.
inline std::size_t EraseEntities(CadDrawingEntityStore& store, const std::vector<EntityRef>& refs) {
  std::map<EntityKind, std::set<int>> byKind;
  for (const EntityRef& r : refs)
    if (r.valid() && HasEntityErase(r.kind))
      byKind[r.kind].insert(r.index);
  std::size_t n = 0;
  for (const auto& [kind, indices] : byKind)
    for (auto it = indices.rbegin(); it != indices.rend(); ++it)
      n += EraseEntity(store, EntityRef{kind, *it}) ? 1 : 0;
  return n;
}

// -----------------------------------------------------------------------------------------------
// STRETCH
// -----------------------------------------------------------------------------------------------

/// The crossing window and displacement of one STRETCH (REQ-103). \ref contains says whether a
/// definition point lies inside the window; the caller decides the window's frame (plan, or a
/// tilted work plane).
struct StretchWindow {
  std::function<bool(const ray3d::Vec3&)> contains;
  ray3d::Vec3 delta{0.0, 0.0, 0.0};
  /// True when the window is in plan. An arc then stretches its endpoints in plan; under a tilted
  /// window, where that maths does not hold, it moves whole when its centre is inside.
  bool planWindow = true;
};

/// Refits \p arc through its moved endpoints, keeping its height over its chord as AutoCAD does (issue #1908).
///
/// The height is (c/2)·tan(s/4) for chord c and sweep s, so tan(s'/4) = tan(s/4)·c/c'. Then C' = M' - (1/2)·cot(s'/2)·Rot90CW(V'),
/// where M' is the midpoint of the new endpoints and V' the new chord. Returns false, leaving the arc unchanged and adding
/// the reason to \p log, if the sweep is degenerate, the endpoints would coincide, or the radius would collapse. Not for a
/// full-circle sweep, whose endpoints coincide (see \ref StretchArc).
inline bool RecomputeArcFromEndpoints(CadArc& arc, double newStartX, double newStartY, double newEndX, double newEndY,
                                      std::vector<std::string>* log) {
  const double chordWas = 2.0 * arc.r * std::fabs(std::sin(0.5 * arc.sweepRad));
  const double chordLen = std::hypot(newEndX - newStartX, newEndY - newStartY);
  if (chordLen < 1e-4) {
    if (log)
      log->push_back("STRETCH — arc endpoints would coincide; object left unchanged.");
    return false;
  }
  const double s = 4.0 * std::atan2(std::tan(0.25 * arc.sweepRad) * chordWas, chordLen);
  const double halfS = 0.5 * s;
  const double sinHalf = std::sin(halfS);
  if (std::fabs(sinHalf) < 1e-6) {
    if (log)
      log->push_back("STRETCH — arc endpoint stretch skipped (degenerate sweep); object unchanged.");
    return false;
  }
  const double vx = newEndX - newStartX, vy = newEndY - newStartY;
  const double mx = 0.5 * (newStartX + newEndX);
  const double my = 0.5 * (newStartY + newEndY);
  const double rvx = vy, rvy = -vx;  // Rot90CW(V')
  const double cotHalf = std::cos(halfS) / sinHalf;
  const double cx = mx - 0.5 * cotHalf * rvx;
  const double cy = my - 0.5 * cotHalf * rvy;
  const double r = std::hypot(newStartX - cx, newStartY - cy);
  if (r < 1e-4) {
    if (log)
      log->push_back("STRETCH — arc stretch would collapse its radius; object left unchanged.");
    return false;
  }
  arc.cx = cx;
  arc.cy = cy;
  arc.r = r;
  arc.startRad = std::atan2(newStartY - cy, newStartX - cx);
  arc.sweepRad = s;
  return true;
}

/// What \ref StretchArc did to an arc.
enum class ArcStretchResult {
  Unchanged,   ///< no endpoint inside, or the refit was refused (the reason is logged)
  Refit,       ///< one endpoint moved and the arc was refit through it
  MovedWhole,  ///< both endpoints (or a full circle's centre) inside: the arc moved as a whole
};

/// One arc under STRETCH, in plan: each endpoint inside the window moves by the plan displacement and
/// the arc is refit through them (\ref RecomputeArcFromEndpoints). A full-circle sweep has no distinct
/// endpoints and moves whole when its centre is inside, as a circle does. Elevation is not changed;
/// the caller applies a Z displacement only on \ref ArcStretchResult::MovedWhole.
inline ArcStretchResult StretchArc(CadArc& arc, const std::function<bool(const ray3d::Vec3&)>& contains, double dx,
                                   double dy, std::vector<std::string>* log) {
  constexpr double kTwoPi = 6.28318530717958647692;
  const double z = arc.z;
  if (std::fabs(std::fabs(arc.sweepRad) - kTwoPi) < 1e-4) {
    if (!contains({static_cast<double>(arc.cx), static_cast<double>(arc.cy), z}))
      return ArcStretchResult::Unchanged;
    arc.cx += dx;
    arc.cy += dy;
    return ArcStretchResult::MovedWhole;
  }
  const double sx = arc.cx + arc.r * std::cos(arc.startRad);
  const double sy = arc.cy + arc.r * std::sin(arc.startRad);
  const double endAng = arc.startRad + arc.sweepRad;
  const double ex = arc.cx + arc.r * std::cos(endAng);
  const double ey = arc.cy + arc.r * std::sin(endAng);
  const bool startIn = contains({sx, sy, z});
  const bool endIn = contains({ex, ey, z});
  if (!startIn && !endIn)
    return ArcStretchResult::Unchanged;  // nothing to move, as in AutoCAD
  if (startIn && endIn) {
    arc.cx += dx;
    arc.cy += dy;
    return ArcStretchResult::MovedWhole;
  }
  if (!RecomputeArcFromEndpoints(arc, startIn ? sx + dx : sx, startIn ? sy + dy : sy, endIn ? ex + dx : ex,
                                 endIn ? ey + dy : ey, log))
    return ArcStretchResult::Unchanged;
  return ArcStretchResult::Refit;
}

namespace entityedit_detail {

template <class T>
void AddTo(T* v, double d) {
  *v = static_cast<T>(static_cast<double>(*v) + d);
}

/// Every XYZ triplet inside the window moves. Returns whether any did.
inline bool StretchXyzTriplets(std::vector<double>& xyz, const StretchWindow& w) {
  bool moved = false;
  for (std::size_t i = 0; i + 2 < xyz.size(); i += 3) {
    if (!w.contains({xyz[i], xyz[i + 1], xyz[i + 2]}))
      continue;
    AddTo(&xyz[i], w.delta.x);
    AddTo(&xyz[i + 1], w.delta.y);
    AddTo(&xyz[i + 2], w.delta.z);
    moved = true;
  }
  return moved;
}

/// A spline under STRETCH, as AutoCAD's: a fit spline moves its fit points inside the window and is
/// refit through them; a CV spline moves its control points inside the window.
inline bool StretchSpline(CadSpline& sp, const StretchWindow& w, std::vector<std::string>* log) {
  if (sp.isFit()) {
    const CadSpline before = sp;
    bool moved = false;
    for (ray3d::Vec3& p : sp.fit)
      if (w.contains(p)) {
        p = ray3d::Add(p, w.delta);
        moved = true;
      }
    if (!moved)
      return false;
    std::string why;
    if (!spline::Rebuild(&sp, &why)) {
      sp = before;
      if (log)
        log->push_back("STRETCH — spline left unchanged: " + why);
      return false;
    }
    return true;
  }
  bool moved = false;
  const std::size_t n = spline::UniqueControlCount(sp);
  for (std::size_t i = 0; i < n && i < sp.ctrl.size(); ++i)
    if (w.contains(sp.ctrl[i])) {
      spline::SetControlPoint(&sp, i, ray3d::Add(sp.ctrl[i], w.delta));
      moved = true;
    }
  return moved;
}

/// A dimension under STRETCH, as AutoCAD 2025's: each measured point inside the window moves. The dimension line goes on
/// through the spot it went through before, which moves too when the line or the text is inside. An arc is held by its
/// middle. The caller re-measures the text from the style.
inline bool StretchDimension(CadAnnotation& a, const StretchWindow& w) {
  const auto in = [&](double x, double y) { return w.contains(CadAnnotationPlaneToLocal(a, x, y)); };
  double dx = 0.0, dy = 0.0, dz = 0.0;  // in the plane of a tilted dimension (issue #1700)
  CadAnnotationPlaneDelta(a, w.delta.x, w.delta.y, w.delta.z, &dx, &dy, &dz);
  const bool in1 = in(a.dimExt1X, a.dimExt1Y), in2 = in(a.dimExt2X, a.dimExt2Y);
  const bool angular = a.kind == CadAnnotation::Kind::DimAngular;
  const bool inVertex = angular && in(a.dimAngVertexX, a.dimAngVertexY);
  CadAnnotation b = a;
  const auto shift = [&](bool moves, double* x, double* y) {
    if (moves) {
      *x += dx;
      *y += dy;
    }
  };
  shift(in1, &b.dimExt1X, &b.dimExt1Y);
  shift(in2, &b.dimExt2X, &b.dimExt2Y);
  if (angular) {
    double a1 = 0, a2 = 0, sweep = 0, bx = 0, by = 0, theta = 0;
    if (!CadDimAngularComputeFrame(a, &a1, &a2, &sweep, &bx, &by, &theta))
      return false;
    double x = a.dimAngVertexX + a.dimSignedOffset * bx, y = a.dimAngVertexY + a.dimSignedOffset * by;
    const bool inArc = in(x, y);
    const bool inOwnText = a.dimTextUserPlaced && in(a.insX, a.insY);  // text put somewhere of its own
    if (!in1 && !in2 && !inVertex && !inArc && !inOwnText)
      return false;
    shift(inOwnText, &b.insX, &b.insY);
    shift(inArc, &x, &y);
    shift(inVertex, &b.dimAngVertexX, &b.dimAngVertexY);
    if (in1 && in2 && inVertex && inArc) {
      CadAnnotationShiftInPlane(a, dx, dy, dz);
      return true;
    }
    CadDimAngularMeasureSideOf(&b, x, y);
    b.dimSignedOffset = std::hypot(x - b.dimAngVertexX, y - b.dimAngVertexY);
    if (!CadDimAngularComputeFrame(b, &a1, &a2, &sweep, &bx, &by, &theta))
      return false;
    a = b;
    return true;
  }
  double x1 = 0, y1 = 0, x2 = 0, y2 = 0, tx = 0, ty = 0, nx = 0, ny = 0, length = 0;
  if (!CadDimAnyGeometry(a, &x1, &y1, &x2, &y2, &tx, &ty, &nx, &ny, &length))
    return false;
  const bool inText = in(a.insX, a.insY);
  const bool inLine = inText || in(x1, y1) || in(x2, y2);
  if (!in1 && !in2 && !inLine)
    return false;
  if (in1 && in2 && inLine) {
    CadAnnotationShiftInPlane(a, dx, dy, dz);
    return true;
  }
  const double alongN = (a.insX - 0.5 * (x1 + x2)) * nx + (a.insY - 0.5 * (y1 + y2)) * ny;
  const double alongT = (a.insX - 0.5 * (x1 + x2)) * tx + (a.insY - 0.5 * (y1 + y2)) * ty;
  shift(inLine, &x2, &y2);
  b.dimSignedOffset = 0.0;
  double ox = 0, oy = 0;
  if (!CadDimAnyGeometry(b, &ox, &oy, &x1, &y1, &tx, &ty, &nx, &ny, &length))
    return false;  // the two points have come together: nothing left to measure
  b.dimSignedOffset = (x2 - x1) * nx + (y2 - y1) * ny;
  if (!CadDimAnyGeometry(b, &x1, &y1, &x2, &y2, &tx, &ty, &nx, &ny, &length))
    return false;
  if (inText && !in1 && !in2) {  // the text alone goes where it is put
    b.insX = a.insX + dx;
    b.insY = a.insY + dy;
    b.dimTextUserPlaced = true;
  } else {
    b.insX = 0.5 * (x1 + x2) + alongN * nx + alongT * tx;
    b.insY = 0.5 * (y1 + y2) + alongN * ny + alongT * ty;
  }
  if (b.kind == CadAnnotation::Kind::DimAligned)
    b.rotationRad = CadDimReadableTextRotation(std::atan2(ty, tx));
  a = b;
  return true;
}

/// A multileader under STRETCH, as AutoCAD's: each leader point inside the window moves, and the
/// label moves with the landing when the landing is inside.
inline bool StretchMultileader(CadMultileader& ml, const StretchWindow& w) {
  const std::size_t n = ml.pathXyz.size();
  const bool landingIn = n >= 3 && w.contains({ml.pathXyz[n - 3], ml.pathXyz[n - 2], ml.pathXyz[n - 1]});
  bool moved = StretchXyzTriplets(ml.pathXyz, w);
  for (std::vector<double>& branch : ml.extraLeaderPaths)
    moved = StretchXyzTriplets(branch, w) || moved;
  if (landingIn) {
    CadAnnotation& a = ml.label;
    // In the label's plane coordinates when it is tilted (issue #1700).
    double dx = 0.0, dy = 0.0, dz = 0.0;
    CadAnnotationPlaneDelta(a, w.delta.x, w.delta.y,
                            static_cast<double>(w.delta.z), &dx, &dy, &dz);
    AddTo(&a.insX, dx);
    AddTo(&a.insY, dy);
    AddTo(&a.insZ, dz);
    AddTo(&a.boxMinX, dx);
    AddTo(&a.boxMaxX, dx);
    AddTo(&a.boxMinY, dy);
    AddTo(&a.boxMaxY, dy);
  }
  return moved;
}

}  // namespace entityedit_detail

/// True when \ref StretchEntity implements \p kind: every Document kind its declared capability
/// lets STRETCH take (\ref CheckOpSupport).
[[nodiscard]] constexpr bool HasEntityStretch(EntityKind kind) {
  return HasEntityKindOps(kind) && CheckOpSupport(kind, EntityOp::Stretch).supported;
}

/// STRETCH one entity (REQ-103), as AutoCAD 2025 does (`tools/autocad-transform-oracle/`):
/// - lines, polylines, splines, multileaders and dimensions move each point inside the window;
/// - an arc moves its endpoints inside the window (see \ref StretchWindow::planWindow);
/// - circles, ellipses, text, tables, inserts and CAD points move whole when their centre or
///   insertion point is inside;
/// - a hatch moves whole when its first boundary vertex is inside (a recorded simplification).
/// Returns whether the entity changed. Kinds that cannot be stretched (\ref HasEntityStretch) and
/// out-of-range references return false.
inline bool StretchEntity(CadDrawingEntityStore& store, const EntityRef& ref, const StretchWindow& w,
                          std::vector<std::string>* log = nullptr) {
  if (!ref.valid() || !w.contains || !HasEntityStretch(ref.kind))
    return false;
  const std::size_t ix = static_cast<std::size_t>(ref.index);
  const ray3d::Vec3 d = w.delta;
  const SimilarityTransform move = SimilarityTransform::Translation(d);
  using namespace entityedit_detail;
  switch (ref.kind) {
  case EntityKind::Line: {
    if (ix >= store.lineCount())
      return false;
    const CadLineRecord ln = store.line(ix);
    bool moved = false;
    if (w.contains({ln.x0, ln.y0, ln.z0})) {
      store.lineComponent(ix, CadLineComponent::X0) += d.x;
      store.lineComponent(ix, CadLineComponent::Y0) += d.y;
      store.lineComponent(ix, CadLineComponent::Z0) += d.z;
      moved = true;
    }
    if (w.contains({ln.x1, ln.y1, ln.z1})) {
      store.lineComponent(ix, CadLineComponent::X1) += d.x;
      store.lineComponent(ix, CadLineComponent::Y1) += d.y;
      store.lineComponent(ix, CadLineComponent::Z1) += d.z;
      moved = true;
    }
    return moved;
  }
  case EntityKind::Circle: {
    if (ix >= store.circleCount())
      return false;
    const CadCircleRecord c = store.circle(ix);
    return w.contains({c.cx, c.cy, c.cz}) && TransformEntity(store, ref, move);
  }
  case EntityKind::Arc: {
    if (ix >= store.userArcs.size())
      return false;
    CadArc& a = store.userArcs[ix];
    // The endpoint maths is in plan, so a tilted window or a tilted arc (REQ-312) moves the arc
    // whole when its centre is inside instead.
    if (!w.planWindow || !IsFlatNormal(a.nx, a.ny, a.nz))
      return w.contains({a.cx, a.cy, a.z}) && TransformEntity(store, ref, move);
    // An arc has one elevation: it takes the Z change only when it moves whole, and a refused refit
    // leaves the whole arc unchanged.
    const ArcStretchResult r = StretchArc(a, w.contains, d.x, d.y, log);
    if (r == ArcStretchResult::MovedWhole)
      a.z += d.z;
    return r != ArcStretchResult::Unchanged;
  }
  case EntityKind::Ellipse: {
    if (ix >= store.userEllipses.size())
      return false;
    const CadEllipse& e = store.userEllipses[ix];
    return w.contains({e.cx, e.cy, e.z}) && TransformEntity(store, ref, move);
  }
  case EntityKind::Polyline: {
    if (ix + 1 >= store.userPolylineOffsets.size())
      return false;
    bool moved = false;
    const std::size_t first = static_cast<std::size_t>(store.userPolylineOffsets[ix]);
    const std::size_t end = static_cast<std::size_t>(store.userPolylineOffsets[ix + 1]);
    const auto chord = [&](std::size_t from) {  // of the segment leaving a corner, in the plane its arc is in
      const CadPolyVertex a = store.vertex(from), b = store.vertex(from + 1 < end ? from + 1 : first);
      const std::size_t n = 3 * from;
      const bool flat = n + 2 >= store.userPolylineVertsNormal.size() ||
                        IsFlatNormal(store.userPolylineVertsNormal[n], store.userPolylineVertsNormal[n + 1], store.userPolylineVertsNormal[n + 2]);
      return std::hypot(b.x - a.x, b.y - a.y, flat ? 0.0 : b.z - a.z);
    };
    std::vector<double> was;
    for (std::size_t v = first; v < end; ++v)
      was.push_back(chord(v));
    for (int vi = store.userPolylineOffsets[ix]; vi < store.userPolylineOffsets[ix + 1]; ++vi) {
      const std::size_t b = static_cast<std::size_t>(vi);
      const CadPolyVertex v = store.vertex(b);
      if (!w.contains({v.x, v.y, v.z}))
        continue;
      store.vertexComponent(b, CadVertexComponent::X) += d.x;
      store.vertexComponent(b, CadVertexComponent::Y) += d.y;
      store.vertexComponent(b, CadVertexComponent::Z) += d.z;
      moved = true;
    }
    // Each arc keeps its height over its chord, as AutoCAD has it; a bulge is that height over half the chord.
    for (std::size_t v = first; moved && v < end && v < store.userPolylineVertsBulge.size(); ++v)
      if (const double now = chord(v); now != was[v - first] && now > 1e-4)
        store.userPolylineVertsBulge[v] *= was[v - first] / now;
    return moved;
  }
  case EntityKind::Annotation: {
    // Moves whole when its insertion point is inside. An MTEXT's insertion is its attachment point
    // (issue #1667), so it is refreshed from the box first.
    if (ix >= store.cadAnnotations.size())
      return false;
    CadAnnotation& a = store.cadAnnotations[ix];
    if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear || a.kind == CadAnnotation::Kind::DimAngular)
      return StretchDimension(a, w);
    CadMtextSyncInsertion(a);
    // Where the insertion stands: in a tilted text's own plane (issue #1700).
    return w.contains(CadAnnotationPlaneToLocal(a, a.insX, a.insY)) && TransformEntity(store, ref, move);
  }
  case EntityKind::Table: {
    if (ix >= store.cadTables.size())
      return false;
    CadTable& t = store.cadTables[ix];
    // Where the insertion stands, and the move read in the table's plane when tilted (issue #1700).
    if (!w.contains(CadTablePlaneToLocal(t, t.insX, t.insY)))
      return false;
    CadTableTranslate(&t, d.x, d.y, d.z);
    return true;
  }
  case EntityKind::FilledRegion: {
    if (ix >= store.cadFilledRegions.size())
      return false;
    const std::vector<double>& v = store.cadFilledRegions[ix].vertsXyz;
    return v.size() >= 3 && w.contains({v[0], v[1], v[2]}) && TransformEntity(store, ref, move);
  }
  case EntityKind::Point: {
    if (ix >= store.cadPoints.size())
      return false;
    const CadPoint& p = store.cadPoints[ix];
    return w.contains({p.x, p.y, p.z}) && TransformEntity(store, ref, move);
  }
  case EntityKind::BlockRef: {
    if (ix >= store.cadBlockRefs.size())
      return false;
    const CadBlockXform& x = store.cadBlockRefs[ix].xf;
    return w.contains({x.x, x.y, x.z}) && TransformEntity(store, ref, move);
  }
  case EntityKind::Spline:
    return ix < store.cadSplines.size() && StretchSpline(store.cadSplines[ix], w, log);
  case EntityKind::Multileader:
    return ix < store.cadMultileaders.size() && StretchMultileader(store.cadMultileaders[ix], w);
  default:
    return false;
  }
}

}  // namespace GoSurvey::Document
