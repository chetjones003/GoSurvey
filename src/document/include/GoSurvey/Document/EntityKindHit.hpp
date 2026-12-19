#pragma once

/// Hit distance per entity kind (ADR-0011, issue #1700 phase 5b): how far the cursor is from an
/// entity, the measure a click or hover picks the nearest object by (`PickClosestCadEntity`). In a
/// plan view it is the distance in plan from the cursor point; in an orbited view the distance in 3D
/// from the cursor ray, so elevated geometry is measured where it is (REQ-058). Kinds owned by other
/// systems (alignments, feature lines, surfaces, point clouds) are measured by the caller.

#include <GoSurvey/Document/EntityKindSnap.hpp>
#include <GoSurvey/Document/HatchGeom.hpp>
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
                                            double* distSq, float annotationFactor = 1.f) {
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
  {
    // The label's frame as it shows in plan, turned by its angle and in its own plane when tilted
    // (issue #1700): inside it, or near its outline (below), as when it stands edge-on.
    ray3d::Vec3 q[4];
    CadMultileaderLabelCorners(ml, q, annotationFactor);
    double sign = 0.0;
    bool inside = true;
    for (int i = 0; i < 4; ++i) {
      const ray3d::Vec3& p0 = q[i];
      const ray3d::Vec3& p1 = q[(i + 1) % 4];
      best = std::min(best, DistSqPointToSegment(x, y, p0.x, p0.y, p1.x, p1.y));
      const double cross = (p1.x - p0.x) * (y - p0.y) - (p1.y - p0.y) * (x - p0.x);
      if (std::fabs(cross) < 1e-12)
        continue;
      if (sign != 0.0 && sign * cross < 0.0)
        inside = false;
      sign = cross;
    }
    if (inside && sign != 0.0) {
      *distSq = 0.0;
      return true;
    }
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
/// \p toWorld carries each edge sample from the solid's own coordinates to where it is measured.
template <class ToWorld>
inline double SolidEdgesDistSq(const brep::Solid& solid, const EntityHitProbe& probe, const ToWorld& toWorld) {
  double d2 = kEntityNoHitDistSq;
  for (const brep::Edge& ed : solid.edges) {
    const int steps = ed.kind == brep::CurveKind::Arc ? 24 : 1;
    ray3d::Vec3 prev = toWorld(brep::EdgePointAt(solid, ed, 0.0));
    for (int i = 1; i <= steps; ++i) {
      const ray3d::Vec3 next = toWorld(brep::EdgePointAt(solid, ed, static_cast<double>(i) / steps));
      d2 = std::min(d2, probe.d2Segment(static_cast<float>(prev.x), static_cast<float>(prev.y),
                                        static_cast<float>(prev.z), static_cast<float>(next.x),
                                        static_cast<float>(next.y), static_cast<float>(next.z)));
      prev = next;
    }
  }
  return d2;
}

inline double SolidEdgesDistSq(const brep::Solid& solid, const EntityHitProbe& probe) {
  return SolidEdgesDistSq(solid, probe, [](const ray3d::Vec3& p) { return p; });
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
  if (v1 - v0 == 1) {  // a lone vertex is hit as a point, as a window selects it
    const CadPolyVertex v = store.vertex(static_cast<std::size_t>(v0));
    return probe.d2Point(v.x, v.y, v.z);
  }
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
  const float tw = std::max(t.width, 1.e-3f);
  const float th = std::max(t.height, 1.e-3f);
  const float lxs[4] = {0.f, tw, tw, 0.f}, lys[4] = {0.f, 0.f, th, th};
  ray3d::Vec3 q[4];  // the corners where they stand: in its plane when tilted (issue #1700)
  for (int i = 0; i < 4; ++i)
    q[i] = CadTableLocalToPoint3(t, lxs[i], lys[i]);
  if (!CadTableTilted(t)) {
    float lx = 0.f, ly = 0.f;
    CadTableWorldToLocal(t, static_cast<float>(probe.wx), static_cast<float>(probe.wy), &lx, &ly);
    if (lx >= 0.f && lx <= tw && ly >= 0.f && ly <= th)
      return 0.0;
  } else {
    // Inside the plan outline of the tilted table (a sliver when it stands edge-on).
    double sign = 0.0;
    bool inside = true;
    for (int i = 0; i < 4; ++i) {
      const ray3d::Vec3& a = q[i];
      const ray3d::Vec3& b = q[(i + 1) % 4];
      const double cross = (b.x - a.x) * (probe.wy - a.y) - (b.y - a.y) * (probe.wx - a.x);
      if (std::fabs(cross) < 1e-12)
        continue;
      if (sign != 0.0 && sign * cross < 0.0)
        inside = false;
      sign = cross;
    }
    if (inside && sign != 0.0)
      return 0.0;
  }
  double d2 = kEntityNoHitDistSq;
  for (int i = 0; i < 4; ++i) {
    const ray3d::Vec3& a = q[i];
    const ray3d::Vec3& b = q[(i + 1) % 4];
    d2 = std::min(d2, probe.d2Segment(a.x, a.y, a.z, b.x, b.y, b.z));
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
  // The solid's edges are sampled in the definition and only the samples are carried into the
  // drawing. Copying and rotating every fitting's whole B-rep here made each mouse move cost more
  // for every fitting in the drawing (issue #1800). An insert the solid transform refuses (a
  // non-uniform or non-positive scale) draws no solid, so it measures none either.
  CadBlockForEachSolid(store.blockDefs, br, [&](const CadBlockContent& c, std::size_t si, const CadBlockXform& xf) {
    const double sc = static_cast<double>(xf.sx);
    if (!CadBlockXformScaleIsUniform(xf) || !(sc > 0.0) || !std::isfinite(sc))
      return;
    d2 = std::min(d2, SolidEdgesDistSq(*c.cadSolids[si], probe, [&xf](const ray3d::Vec3& p) {
      double x = 0.0, y = 0.0, z = 0.0;
      CadBlockXformPoint(xf, p.x, p.y, p.z, &x, &y, &z);
      return ray3d::Vec3{x, y, z};
    }));
  });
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
                                                                 static_cast<float>(probe.tolWorld), &d2, ctx.annotationFactor)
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

// -----------------------------------------------------------------------------------------------
// Window and crossing selection (issue #1700 phase 5c)
// -----------------------------------------------------------------------------------------------

/// What a selection window tests an entity against (`ComputeSelectionFromRect`). A window selects it
/// when the whole shape is inside; a crossing box when any of it touches the box.
struct EntitySelectShape {
  enum class Form {
    None,        ///< not selected by a window here (annotations are measured by the caller)
    Path,        ///< the drawn path, \ref path in order (a closed one repeats its first point)
    Point,       ///< one point, \ref a
    Box,         ///< a plan box from \ref a (min) to \ref b (max)
    PlanCircle,  ///< a flat circle in a plan view: centre \ref a, \ref radius (tested exactly)
  };
  Form form = Form::None;
  std::vector<ray3d::Vec3> path;
  ray3d::Vec3 a{0.0, 0.0, 0.0};
  ray3d::Vec3 b{0.0, 0.0, 0.0};
  double radius = 0.0;
};

/// Segments across a sweep: pi/24 steps, so a full circle is 48 and the chord stays within
/// 0.0021*r of the curve, the tessellation the renderer draws.
[[nodiscard]] inline int SelectCurveSegmentCount(double sweepRad) {
  constexpr double kPi = 3.14159265358979323846;
  return std::clamp(static_cast<int>(std::ceil(std::fabs(sweepRad) / (kPi / 24.0))), 8, 96);
}

namespace entityhit_detail {

/// A polyline's drawn path: its vertices, and each bulge's arc sampled in the segment's own plane,
/// flat or tilted (REQ-316 / ADR-047, REQ-325 / ADR-053).
inline void PolylineSelectPath(const CadDrawingEntityStore& store, std::size_t pi, std::vector<ray3d::Vec3>* out) {
  out->clear();
  if (pi + 1 >= store.userPolylineOffsets.size())
    return;
  const int v0 = store.userPolylineOffsets[pi];
  const int v1 = store.userPolylineOffsets[pi + 1];
  if (v0 >= v1)
    return;
  const bool closed = pi < store.userPolylineClosed.size() && store.userPolylineClosed[pi];
  const auto at = [&](int vi) {
    const CadPolyVertex v = store.vertex(static_cast<std::size_t>(vi));
    return ray3d::Vec3{v.x, v.y, v.z};
  };
  out->push_back(at(v0));
  const auto edge = [&](int ia, int ib) {
    const std::size_t A = static_cast<std::size_t>(ia);
    const ray3d::Vec3 pa = at(ia), pb = at(ib);
    const float bulge = A < store.userPolylineVertsBulge.size() ? store.userPolylineVertsBulge[A] : 0.f;
    if (bulge != 0.f) {
      float nx = 0.f, ny = 0.f, nz = 1.f;
      if (A * 3 + 2 < store.userPolylineVertsNormal.size()) {
        nx = store.userPolylineVertsNormal[A * 3];
        ny = store.userPolylineVertsNormal[A * 3 + 1];
        nz = store.userPolylineVertsNormal[A * 3 + 2];
      }
      const bool flat = IsFlatNormal(nx, ny, nz);
      ucs::Ucs plane{};
      BulgeArcSpan arc{};
      if (flat) {
        arc = BulgeArc(pa.x, pa.y, pb.x, pb.y, static_cast<double>(bulge));
      } else if (ucs::FromNormal(pa, {static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz)},
                                 &plane)) {
        const ucs::Point2D p1 = ucs::WorldToPlane(plane, pb);
        arc = BulgeArc(0.0, 0.0, p1.x, p1.y, static_cast<double>(bulge));
      }
      if (arc.valid) {
        constexpr double kPi = 3.14159265358979323846;
        const int ns = std::clamp(static_cast<int>(std::ceil(std::fabs(arc.sweep) / (kPi / 24.0))), 2, 96);
        for (int k = 1; k < ns; ++k) {
          const double u = arc.startAngle + arc.sweep * (static_cast<double>(k) / ns);
          const double lx = arc.cx + arc.radius * std::cos(u), ly = arc.cy + arc.radius * std::sin(u);
          // A flat bulge between vertices at different heights rises with its sweep.
          const double z = pa.z + (pb.z - pa.z) * (static_cast<double>(k) / ns);
          out->push_back(flat ? ray3d::Vec3{lx, ly, z} : ucs::PlaneToWorld(plane, ucs::Point2D{lx, ly}));
        }
      }
    }
    out->push_back(pb);
  };
  for (int vi = v0; vi + 1 < v1; ++vi)
    edge(vi, vi + 1);
  if (closed && v1 - v0 >= 2)
    edge(v1 - 1, v0);
}

inline void SetBox(EntitySelectShape* out, double mnX, double mnY, double mxX, double mxY) {
  out->form = EntitySelectShape::Form::Box;
  out->a = {mnX, mnY, 0.0};
  out->b = {mxX, mxY, 0.0};
}

}  // namespace entityhit_detail

/// The shape a selection window tests \p ref against. \p orbited asks for the shapes a screen-space
/// test needs (a circle's rim rather than its exact plan form). \p ctx sizes a Position Marker.
/// Layer, isolation and solid visibility are the caller's to filter.
inline void EntitySelectShapeOf(const CadDrawingEntityStore& store, const EntityRef& ref,
                                const EntityBoundsContext& ctx, bool orbited, EntitySelectShape* out) {
  namespace d = entityhit_detail;
  using Form = EntitySelectShape::Form;
  out->form = Form::None;
  out->path.clear();
  if (!ref.valid())
    return;
  const std::size_t i = static_cast<std::size_t>(ref.index);
  switch (ref.kind) {
  case EntityKind::Line:
    if (store.lineStoreWellFormed() && i < store.lineCount()) {
      const CadLineRecord ln = store.line(i);
      out->form = Form::Path;
      out->path = {{ln.x0, ln.y0, ln.z0}, {ln.x1, ln.y1, ln.z1}};
    }
    return;
  case EntityKind::Circle: {
    if (!store.circleStoreWellFormed() || i >= store.circleCount())
      return;
    const CadCircleRecord c = store.circle(i);
    float cnx = 0.f, cny = 0.f, cnz = 1.f;
    CircleNormalAt(store.userCircleNormals, i, &cnx, &cny, &cnz);
    if (!orbited && cnx == 0.f && cny == 0.f) {  // +Z or -Z: the plan shape is the circle itself
      // Plan view keeps the exact analytic tests; a tessellation would be a step backwards.
      out->form = Form::PlanCircle;
      out->a = {c.cx, c.cy, c.cz};
      out->radius = c.r;
      return;
    }
    // Orbited, or tilted: the rim it draws, in its own plane (REQ-312).
    constexpr double kTwoPi = 6.28318530717958647692;
    SampleCurveWorld(out->path,
                     CurvePlane(c.cx, c.cy, c.cz, static_cast<double>(cnx), static_cast<double>(cny),
                                static_cast<double>(cnz)),
                     c.r, 0.0, kTwoPi, SelectCurveSegmentCount(kTwoPi));
    out->form = Form::Path;
    return;
  }
  case EntityKind::Arc:
    if (i < store.userArcs.size()) {
      const CadArc& a = store.userArcs[i];
      if (!(a.r > 1e-12f))
        return;
      SampleCurveWorld(out->path, CurvePlane(a), static_cast<double>(a.r), static_cast<double>(a.startRad),
                       static_cast<double>(a.sweepRad), SelectCurveSegmentCount(static_cast<double>(a.sweepRad)));
      out->form = Form::Path;
    }
    return;
  case EntityKind::Ellipse:
    if (i < store.userEllipses.size()) {
      const CadEllipse& el = store.userEllipses[i];
      const double ma = std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy));
      if (ma < 1e-8)
        return;
      const int n = SelectCurveSegmentCount(std::fabs(static_cast<double>(el.sweepRad)));
      for (int k = 0; k <= n; ++k)
        out->path.push_back(EllipseWorldPointAt(el, EllipseSpanAngleAt(el, static_cast<double>(k) / n)));
      out->form = Form::Path;
    }
    return;
  case EntityKind::Spline:
    if (i < store.cadSplines.size()) {
      spline::Tessellate(store.cadSplines[i], kSplineSampleTolerance, &out->path);
      out->form = Form::Path;
    }
    return;
  case EntityKind::Polyline:
    d::PolylineSelectPath(store, i, &out->path);
    if (out->path.size() == 1) {
      out->form = Form::Point;
      out->a = out->path.front();
    } else if (out->path.size() >= 2) {
      out->form = Form::Path;
    }
    return;
  case EntityKind::Point:
    if (i < store.cadPoints.size()) {
      const CadPoint& p = store.cadPoints[i];
      out->form = Form::Point;
      out->a = {p.x, p.y, p.z};
    }
    return;
  case EntityKind::Table:
    if (i < store.cadTables.size()) {
      float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
      CadTableWorldAabb(store.cadTables[i], &mnX, &mnY, &mxX, &mxY);
      d::SetBox(out, mnX, mnY, mxX, mxY);
    }
    return;
  case EntityKind::PositionMarker:  // REQ-359: marker and label
    if (i < store.cadPositionMarkers.size()) {
      float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
      CadPositionMarkerBox(store.cadPositionMarkers[i], ctx.positionMarkerRadius, &mnX, &mnY, &mxX, &mxY);
      d::SetBox(out, mnX, mnY, mxX, mxY);
    }
    return;
  case EntityKind::Multileader:  // REQ-367: paths and label
    if (i < store.cadMultileaders.size()) {
      float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
      CadMultileaderLocalBox(store.cadMultileaders[i], &mnX, &mnY, &mxX, &mxY, ctx.annotationFactor);
      d::SetBox(out, mnX, mnY, mxX, mxY);
    }
    return;
  case EntityKind::BlockRef:
    if (i < store.cadBlockRefs.size()) {
      float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
      CadBlockWorldAabb(store.blockDefs, store.cadBlockRefs[i], &mnX, &mnY, &mxX, &mxY);
      d::SetBox(out, mnX, mnY, mxX, mxY);
    }
    return;
  case EntityKind::Solid:
    // The ANALYTIC bounds (REQ-313): a sphere has two stored vertices, so a box of points would
    // enclose almost none of it.
    if (i < store.cadSolids.size() && store.cadSolids[i]) {
      const brep::Bounds bb = brep::ComputeBounds(*store.cadSolids[i]);
      if (bb.valid)
        d::SetBox(out, static_cast<float>(bb.mn.x), static_cast<float>(bb.mn.y), static_cast<float>(bb.mx.x),
                  static_cast<float>(bb.mx.y));
    }
    return;
  case EntityKind::FilledRegion:  // REQ-042: the outer loop's box
    if (i < store.cadFilledRegions.size()) {
      float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
      if (hatchgeom::OuterBounds(store.cadFilledRegions[i], &mnX, &mnY, &mxX, &mxY))
        d::SetBox(out, mnX, mnY, mxX, mxY);
    }
    return;
  case EntityKind::Annotation:
  case EntityKind::Mesh:
  case EntityKind::PipeRun:
  case EntityKind::FeatureLine:
  case EntityKind::Surface:
  case EntityKind::PointCloud:
    return;
  }
}

}  // namespace GoSurvey::Document
