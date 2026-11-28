#pragma once

/// Hit distance per entity kind (ADR-0011, issue #1700 phase 5b): how far the cursor is from an
/// entity, the measure a click or hover picks the nearest object by (`PickClosestCadEntity`). In a
/// plan view it is the distance in plan from the cursor point; in an orbited view the distance in 3D
/// from the cursor ray, so elevated geometry is measured where it is (REQ-058). Kinds owned by other
/// systems (alignments, feature lines, surfaces, point clouds) are measured by the caller.

#include <GoSurvey/Document/EntityKindSnap.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Math/ray3d.hpp>
#include <GoSurvey/Math/ucs.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace GoSurvey::Document {

/// The cursor: a plan point, and the pick ray when the view is orbited.
struct EntityHitProbe {
  double wx = 0.0;
  double wy = 0.0;
  /// Null in plan (and paper) views; the cursor ray in an orbited view.
  const ray3d::Ray* ray = nullptr;
  /// The pick aperture in world units. Kinds whose hit is a yes/no region (a label box, a Position
  /// Marker's circle) use it to decide; the caller still compares the distance against it.
  double tolWorld = 0.0;

  [[nodiscard]] bool useRay() const { return ray != nullptr && ray->valid(); }
  [[nodiscard]] double d2Point(double px, double py, double pz) const {
    if (!useRay()) {
      const double dx = wx - px, dy = wy - py;
      return dx * dx + dy * dy;
    }
    const double d = ray3d::RayPointDistance(*ray, ray3d::Vec3{px, py, pz});
    return d * d;
  }
  [[nodiscard]] double d2Segment(double ax, double ay, double az, double bx, double by, double bz) const {
    if (!useRay())
      return DistSqPointToSegment(wx, wy, ax, ay, bx, by);
    const double d = ray3d::RaySegmentDistance(*ray, ray3d::Vec3{ax, ay, az}, ray3d::Vec3{bx, by, bz});
    return d * d;
  }
};

/// "No hit": larger than any aperture.
inline constexpr double kEntityNoHitDistSq = 1e300;

/// Plan hit of a Position Marker: inside its circle (radius \p r) or its label box. Moved from
/// Commands unchanged.
[[nodiscard]] inline bool PositionMarkerHit(const CadPositionMarker& m, double r, double x, double y, float tolWorld,
                                            double* distSq) {
  const double dx = x - m.x;
  const double dy = y - m.y;
  const double d = std::sqrt(dx * dx + dy * dy);
  if (d <= r + tolWorld) {
    *distSq = std::max(0.0, d - r) * std::max(0.0, d - r);  // inside the circle is a direct hit
    return true;
  }
  const CadAnnotation& a = m.label;
  if (x >= a.boxMinX - tolWorld && x <= a.boxMaxX + tolWorld && y >= a.boxMinY - tolWorld &&
      y <= a.boxMaxY + tolWorld) {
    *distSq = 0.0;
    return true;
  }
  return false;
}

/// Plan hit of a multileader: near a leader path or inside its label box. Moved from Commands
/// unchanged.
[[nodiscard]] inline bool CadMultileaderHit(const CadMultileader& ml, double x, double y, float tolWorld,
                                            double* distSq) {
  const double tol2 = static_cast<double>(tolWorld) * static_cast<double>(tolWorld);
  double best = 1e300;
  auto walkPath = [&](const std::vector<float>& path) {
    for (std::size_t i = 0; i + 5 < path.size(); i += 3) {
      const double ax = static_cast<double>(path[i]);
      const double ay = static_cast<double>(path[i + 1]);
      const double bx = static_cast<double>(path[i + 3]);
      const double by = static_cast<double>(path[i + 4]);
      best = std::min(best, DistSqPointToSegment(x, y, ax, ay, bx, by));
    }
  };
  walkPath(ml.pathXyz);
  for (const std::vector<float>& branch : ml.extraLeaderPaths)
    walkPath(branch);
  const CadAnnotation& a = ml.label;
  if (x >= a.boxMinX - tolWorld && x <= a.boxMaxX + tolWorld && y >= a.boxMinY - tolWorld &&
      y <= a.boxMaxY + tolWorld) {
    *distSq = 0.0;
    return true;
  }
  if (best <= tol2) {
    *distSq = best;
    return true;
  }
  return false;
}

/// True for the kinds \ref EntityHitDistSq measures. Annotations, hatches and meshes are picked by
/// their own tests (text boxes, fills), and pipe runs by their solid under the cursor.
[[nodiscard]] constexpr bool HasEntityHitDistance(EntityKind kind) {
  switch (kind) {
  case EntityKind::Line:
  case EntityKind::Circle:
  case EntityKind::Arc:
  case EntityKind::Ellipse:
  case EntityKind::Polyline:
  case EntityKind::Spline:
  case EntityKind::Point:
  case EntityKind::Table:
  case EntityKind::BlockRef:
  case EntityKind::Solid:
  case EntityKind::PositionMarker:
  case EntityKind::Multileader:
    return true;
  default:
    return false;
  }
}

namespace entityhit_detail {

/// A solid's edges: a line is one segment, an arc 24 chords. Fixed, not tolerance-derived, so the
/// pick distance stays stable as the user zooms (REQ-100).
inline double SolidEdgesDistSq(const brep::Solid& solid, const EntityHitProbe& probe) {
  double d2 = kEntityNoHitDistSq;
  for (const brep::Edge& ed : solid.edges) {
    const int steps = ed.kind == brep::CurveKind::Arc ? 24 : 1;
    ray3d::Vec3 prev = brep::EdgePointAt(solid, ed, 0.0);
    for (int i = 1; i <= steps; ++i) {
      const ray3d::Vec3 next = brep::EdgePointAt(solid, ed, static_cast<double>(i) / steps);
      d2 = std::min(d2, probe.d2Segment(static_cast<float>(prev.x), static_cast<float>(prev.y),
                                        static_cast<float>(prev.z), static_cast<float>(next.x),
                                        static_cast<float>(next.y), static_cast<float>(next.z)));
      prev = next;
    }
  }
  return d2;
}

inline double CircleDistSq(const CadDrawingEntityStore& store, std::size_t ci, const EntityHitProbe& probe) {
  if (!store.circleStoreWellFormed() || ci >= store.circleCount())
    return kEntityNoHitDistSq;
  const CadCircleRecord cr = store.circle(ci);
  const double cx = cr.cx, cy = cr.cy, cz = cr.cz, r = cr.r;
  if (!probe.useRay()) {
    // Plan view: the exact analytic distance to the circumference.
    const double dr = std::hypot(probe.wx - cx, probe.wy - cy) - r;
    return dr * dr;
  }
  // Orbited: sample the circumference in the circle's own plane, tilted or flat.
  double best = kEntityNoHitDistSq;
  constexpr int n = 48;
  const std::size_t nIdx = ci * 3;
  float nx = 0.f, ny = 0.f, nz = 1.f;
  if (nIdx + 2 < store.userCircleNormals.size()) {
    nx = store.userCircleNormals[nIdx];
    ny = store.userCircleNormals[nIdx + 1];
    nz = store.userCircleNormals[nIdx + 2];
  }
  ucs::Ucs plane;
  const bool tilted =
      !IsFlatNormal(nx, ny, nz) &&
      ucs::FromNormal({cx, cy, cz}, {static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz)}, &plane);
  for (int i = 0; i < n; ++i) {
    const double ang = entitysnap_detail::kTwoPi * static_cast<double>(i) / static_cast<double>(n);
    if (tilted) {
      const ucs::Vec3 p = ucs::PointOnPlaneCircle(plane, r, ang);
      best = std::min(best, probe.d2Point(p.x, p.y, p.z));
    } else {
      best = std::min(best, probe.d2Point(cx + r * std::cos(ang), cy + r * std::sin(ang), cz));
    }
  }
  return best;
}

inline double ArcDistSq(const CadArc& a, const EntityHitProbe& probe) {
  if (!probe.useRay() && IsFlatNormal(a.nx, a.ny, a.nz)) {
    // Exact distance to the arc (REQ-316): the aperture means the same on a curve as on a line.
    BulgeArcSpan span;
    span.valid = true;
    span.cx = a.cx;
    span.cy = a.cy;
    span.radius = a.r;
    span.startAngle = a.startRad;
    span.sweep = a.sweepRad;
    return PointArcDistanceSq(probe.wx, probe.wy, span);
  }
  ucs::Ucs plane;
  const bool tilted =
      !IsFlatNormal(a.nx, a.ny, a.nz) &&
      ucs::FromNormal({a.cx, a.cy, a.z}, {static_cast<double>(a.nx), static_cast<double>(a.ny), static_cast<double>(a.nz)},
                      &plane);
  double best = kEntityNoHitDistSq;
  constexpr int n = 36;
  for (int i = 0; i <= n; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(n);
    const double ang = static_cast<double>(a.startRad) + static_cast<double>(a.sweepRad) * u;
    if (tilted) {
      const ucs::Vec3 p = ucs::PointOnPlaneCircle(plane, a.r, ang);
      best = std::min(best, probe.d2Point(p.x, p.y, p.z));
    } else {
      best = std::min(best, probe.d2Point(static_cast<double>(a.cx) + static_cast<double>(a.r) * std::cos(ang),
                                          static_cast<double>(a.cy) + static_cast<double>(a.r) * std::sin(ang),
                                          static_cast<double>(a.z)));
    }
  }
  return best;
}

/// Against the chords between 36 samples of the drawn span, so a click squarely on the curve
/// between two samples still hits.
inline double EllipseDistSq(const CadEllipse& el, const EntityHitProbe& probe) {
  const double ma = std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy));
  if (ma < 1e-8)
    return kEntityNoHitDistSq;
  double best = kEntityNoHitDistSq;
  constexpr int n = 36;
  ray3d::Vec3 prev = EllipseWorldPointAt(el, EllipseSpanAngleAt(el, 0.0));
  for (int i = 1; i <= n; ++i) {
    const ray3d::Vec3 p = EllipseWorldPointAt(el, EllipseSpanAngleAt(el, static_cast<double>(i) / n));
    best = std::min(best, probe.d2Segment(prev.x, prev.y, prev.z, p.x, p.y, p.z));
    prev = p;
  }
  return best;
}

/// One polyline segment: its chord, or for a bulge the arc it draws (REQ-316 / ADR-047), flat or
/// tilted in its own plane (REQ-325 / ADR-053).
inline double PolylineSegmentDistSq(const CadDrawingEntityStore& store, int va, int vb, const EntityHitProbe& probe) {
  const std::size_t A = static_cast<std::size_t>(va), B = static_cast<std::size_t>(vb);
  const CadPolyVertex pa = store.vertex(A), pb = store.vertex(B);
  const float bulge = A < store.userPolylineVertsBulge.size() ? store.userPolylineVertsBulge[A] : 0.f;
  const auto chordD2 = [&]() { return probe.d2Segment(pa.x, pa.y, pa.z, pb.x, pb.y, pb.z); };
  if (bulge == 0.f)
    return chordD2();
  float nx = 0.f, ny = 0.f, nz = 1.f;
  if (A * 3 + 2 < store.userPolylineVertsNormal.size()) {
    nx = store.userPolylineVertsNormal[A * 3];
    ny = store.userPolylineVertsNormal[A * 3 + 1];
    nz = store.userPolylineVertsNormal[A * 3 + 2];
  }
  constexpr int ns = 24;
  if (IsFlatNormal(nx, ny, nz)) {
    const BulgeArcSpan arc = BulgeArc(pa.x, pa.y, pb.x, pb.y, static_cast<double>(bulge));
    if (!arc.valid)
      return chordD2();
    if (!probe.useRay())
      return PointArcDistanceSq(probe.wx, probe.wy, arc);  // exact
    double d2 = kEntityNoHitDistSq;
    const double za = static_cast<double>(pa.z);
    for (int s = 0; s <= ns; ++s) {
      const double u = arc.startAngle + arc.sweep * (static_cast<double>(s) / ns);
      d2 = std::min(d2, probe.d2Point(arc.cx + arc.radius * std::cos(u), arc.cy + arc.radius * std::sin(u), za));
    }
    return d2;
  }
  const ray3d::Vec3 p0{pa.x, pa.y, pa.z};
  const ray3d::Vec3 p1{pb.x, pb.y, pb.z};
  ucs::Ucs plane{};
  if (!ucs::FromNormal(p0, ray3d::Vec3{static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz)},
                       &plane))
    return chordD2();
  const ucs::Point2D p1Local = ucs::WorldToPlane(plane, p1);
  const BulgeArcSpan arc = BulgeArc(0.0, 0.0, p1Local.x, p1Local.y, static_cast<double>(bulge));
  if (!arc.valid)
    return chordD2();
  double d2 = kEntityNoHitDistSq;
  for (int s = 0; s <= ns; ++s) {
    const double u = arc.startAngle + arc.sweep * (static_cast<double>(s) / ns);
    const ray3d::Vec3 wp =
        ucs::PlaneToWorld(plane, ucs::Point2D{arc.cx + arc.radius * std::cos(u), arc.cy + arc.radius * std::sin(u)});
    d2 = std::min(d2, probe.d2Point(wp.x, wp.y, wp.z));
  }
  return d2;
}

inline double PolylineDistSq(const CadDrawingEntityStore& store, std::size_t pi, const EntityHitProbe& probe) {
  if (pi + 1 >= store.userPolylineOffsets.size())
    return kEntityNoHitDistSq;
  const int v0 = store.userPolylineOffsets[pi];
  const int v1 = store.userPolylineOffsets[pi + 1];
  const bool closed = pi < store.userPolylineClosed.size() && store.userPolylineClosed[pi];
  double best = kEntityNoHitDistSq;
  for (int vi = v0; vi + 1 < v1; ++vi)
    best = std::min(best, PolylineSegmentDistSq(store, vi, vi + 1, probe));
  if (closed && v1 - v0 >= 2)
    best = std::min(best, PolylineSegmentDistSq(store, v1 - 1, v0, probe));
  return best;
}

/// Inside the table is a hit; outside, the distance to its outline.
inline double TableDistSq(const CadTable& t, const EntityHitProbe& probe) {
  float lx = 0.f, ly = 0.f;
  CadTableWorldToLocal(t, static_cast<float>(probe.wx), static_cast<float>(probe.wy), &lx, &ly);
  const float tw = std::max(t.width, 1.e-3f);
  const float th = std::max(t.height, 1.e-3f);
  if (lx >= 0.f && lx <= tw && ly >= 0.f && ly <= th)
    return 0.0;
  double d2 = kEntityNoHitDistSq;
  for (int i = 0; i < 4; ++i) {
    float ax = 0.f, ay = 0.f, bx = 0.f, by = 0.f;
    CadTableWorldCorner(t, i, &ax, &ay);
    CadTableWorldCorner(t, (i + 1) % 4, &bx, &by);
    d2 = std::min(d2, probe.d2Segment(ax, ay, t.insZ, bx, by, t.insZ));
  }
  return d2;
}

/// The insertion point, the block's world segments, and the edges of any solids it carries (a
/// piping part has no segments at all, issue #496).
inline double BlockRefDistSq(const CadDrawingEntityStore& store, std::size_t bi, const EntityHitProbe& probe) {
  const CadBlockRef& br = store.cadBlockRefs[bi];
  const EntityAttributes attrs = bi < store.cadBlockRefAttrs.size() ? store.cadBlockRefAttrs[bi] : EntityAttributes{};
  std::vector<CadBlockWorldSeg> segs;
  CadBlockCollectWorldLines(store.blockDefs, br, attrs, &segs);
  double d2 = probe.d2Segment(br.xf.x, br.xf.y, br.xf.z, br.xf.x, br.xf.y, br.xf.z);
  for (const CadBlockWorldSeg& s : segs)
    d2 = std::min(d2, probe.d2Segment(s.x0, s.y0, s.z0, s.x1, s.y1, s.z1));
  std::vector<CadBlockWorldSolid> solids;
  CadBlockCollectWorldSolids(store.blockDefs, br, attrs, &solids);
  for (const CadBlockWorldSolid& ws : solids)
    if (ws.solid)
      d2 = std::min(d2, SolidEdgesDistSq(*ws.solid, probe));
  return d2;
}

}  // namespace entityhit_detail

/// The squared distance from \p probe's cursor to \p ref, or \ref kEntityNoHitDistSq when it cannot
/// be hit there (or its kind is not measured here, \ref HasEntityHitDistance). \p ctx sizes a
/// Position Marker's circle. Layer and isolation are the caller's to filter.
[[nodiscard]] inline double EntityHitDistSq(const CadDrawingEntityStore& store, const EntityRef& ref,
                                            const EntityHitProbe& probe, const EntityBoundsContext& ctx) {
  if (!ref.valid())
    return kEntityNoHitDistSq;
  namespace d = entityhit_detail;
  const std::size_t i = static_cast<std::size_t>(ref.index);
  switch (ref.kind) {
  case EntityKind::Line:
    if (!store.lineStoreWellFormed() || i >= store.lineCount())
      return kEntityNoHitDistSq;
    {
      const CadLineRecord ln = store.line(i);
      return probe.d2Segment(ln.x0, ln.y0, ln.z0, ln.x1, ln.y1, ln.z1);
    }
  case EntityKind::Circle:
    return d::CircleDistSq(store, i, probe);
  case EntityKind::Arc:
    return i < store.userArcs.size() ? d::ArcDistSq(store.userArcs[i], probe) : kEntityNoHitDistSq;
  case EntityKind::Ellipse:
    return i < store.userEllipses.size() ? d::EllipseDistSq(store.userEllipses[i], probe) : kEntityNoHitDistSq;
  case EntityKind::Polyline:
    return d::PolylineDistSq(store, i, probe);
  case EntityKind::Spline: {
    // REQ-443: against the chords of the curve's tessellation, as the ellipse.
    if (i >= store.cadSplines.size())
      return kEntityNoHitDistSq;
    std::vector<ray3d::Vec3> sp;
    spline::Tessellate(store.cadSplines[i], kSplineSampleTolerance, &sp);
    double best = kEntityNoHitDistSq;
    for (std::size_t k = 1; k < sp.size(); ++k)
      best = std::min(best, probe.d2Segment(sp[k - 1].x, sp[k - 1].y, sp[k - 1].z, sp[k].x, sp[k].y, sp[k].z));
    return best;
  }
  case EntityKind::Point:
    if (i >= store.cadPoints.size())
      return kEntityNoHitDistSq;
    {
      const CadPoint& p = store.cadPoints[i];
      return probe.d2Segment(p.x, p.y, p.z, p.x, p.y, p.z);
    }
  case EntityKind::Table:
    return i < store.cadTables.size() ? d::TableDistSq(store.cadTables[i], probe) : kEntityNoHitDistSq;
  case EntityKind::BlockRef:
    return i < store.cadBlockRefs.size() ? d::BlockRefDistSq(store, i, probe) : kEntityNoHitDistSq;
  case EntityKind::Solid:
    return i < store.cadSolids.size() && store.cadSolids[i] ? d::SolidEdgesDistSq(*store.cadSolids[i], probe)
                                                            : kEntityNoHitDistSq;
  case EntityKind::PositionMarker: {
    // A plan test, like the table's: the marker lies flat at its elevation.
    double d2 = 0.0;
    return i < store.cadPositionMarkers.size() &&
                   PositionMarkerHit(store.cadPositionMarkers[i], static_cast<double>(ctx.positionMarkerRadius),
                                     probe.wx, probe.wy, static_cast<float>(probe.tolWorld), &d2)
               ? d2
               : kEntityNoHitDistSq;
  }
  case EntityKind::Multileader: {
    double d2 = 0.0;
    return i < store.cadMultileaders.size() && CadMultileaderHit(store.cadMultileaders[i], probe.wx, probe.wy,
                                                                 static_cast<float>(probe.tolWorld), &d2)
               ? d2
               : kEntityNoHitDistSq;
  }
  case EntityKind::Annotation:
  case EntityKind::FilledRegion:
  case EntityKind::Mesh:
  case EntityKind::PipeRun:
  case EntityKind::FeatureLine:
  case EntityKind::Surface:
  case EntityKind::PointCloud:
    return kEntityNoHitDistSq;
  }
  return kEntityNoHitDistSq;
}

}  // namespace GoSurvey::Document
