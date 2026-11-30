#pragma once

/// Object snap candidates per entity kind (ADR-0011, issue #1700 phase 5). Each Document kind says
/// which points it offers to object snap (endpoints, midpoints, centres, quadrants, nodes) and which
/// straight chords trace its drawn path (for Perpendicular and Nearest). The viewport's snap
/// (`CadSnap::FindBest`) ranks them against the cursor; kinds owned by other systems (survey points,
/// alignments, surfaces, point clouds, PDF underlays) and the ray-based 3D snaps of solids stay
/// there.

#include <GoSurvey/Document/EntityKindOps.hpp>
#include <GoSurvey/Document/cadpiperun.hpp>
#include <GoSurvey/Geometry/curveintersect.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Geometry/spline.hpp>
#include <GoSurvey/Math/ray3d.hpp>
#include <GoSurvey/Math/ucs.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace GoSurvey::Document {

/// What a snap point is, as the entity sees it. The snap maps each to its own kind.
enum class EntitySnapFeature : std::uint8_t {
  Endpoint,
  Midpoint,
  Center,
  Quadrant,
  Node,
  GeometricCenter,
  /// A Position Marker's centre: it answers the survey-point snap, or Center when that is off.
  MarkerCenter,
};

/// One snap point. \ref overShape centres are offered while the cursor is anywhere over the shape
/// (\ref EntityCenterPickDistSq), not only near the point.
struct EntitySnapPoint {
  EntitySnapFeature feature = EntitySnapFeature::Endpoint;
  ray3d::Vec3 p{0.0, 0.0, 0.0};
  bool overShape = false;
};

/// One straight chord of an entity's drawn path, curves sampled the way they are drawn.
struct EntitySnapChord {
  ray3d::Vec3 a{0.0, 0.0, 0.0};
  ray3d::Vec3 b{0.0, 0.0, 0.0};
  /// True when the chord lies on the drawn path: a straight piece, or a spline tessellated within
  /// `kSplineSampleTolerance`. Nearest uses only these; a sampled arc or ellipse chord cuts inside the
  /// curve, so a point on it is not on the object.
  bool exact = true;
};

/// What to collect, and the frame quadrants are measured in.
struct EntitySnapContext {
  /// Quadrants lie along this UCS's X and Y axes, projected onto the curve's plane (REQ-330).
  ucs::Ucs activeUcs{};
  /// Bit per \ref EntitySnapFeature wanted (\ref SnapFeatureBit); expensive kinds skip work for the rest.
  std::uint32_t features = 0;
  /// Whether to trace the path as chords (Perpendicular and Nearest need them).
  bool chords = false;

  [[nodiscard]] bool wants(EntitySnapFeature f) const { return (features & SnapFeatureBit(f)) != 0; }
  [[nodiscard]] static constexpr std::uint32_t SnapFeatureBit(EntitySnapFeature f) {
    return 1u << static_cast<unsigned>(f);
  }
};

namespace entitysnap_detail {

constexpr double kHugePickDistSq = 1.e300;
constexpr double kTwoPi = 6.28318530717958647692;
/// Chords per arc and per bulged polyline segment, and per ellipse.
constexpr int kArcSnapSeg = 24;
constexpr int kEllSnapSeg = 36;

}  // namespace entitysnap_detail

// -----------------------------------------------------------------------------------------------
// Shared geometry (moved from CadSnap.cpp unchanged)
// -----------------------------------------------------------------------------------------------

[[nodiscard]] inline double DistSqPointToSegment(double px, double py, double ax, double ay, double bx, double by) {
  const double vx = bx - ax;
  const double vy = by - ay;
  const double len2 = vx * vx + vy * vy;
  if (len2 < 1.e-24) {
    const double dx = px - ax;
    const double dy = py - ay;
    return dx * dx + dy * dy;
  }
  double t = ((px - ax) * vx + (py - ay) * vy) / len2;
  t = std::clamp(t, 0.0, 1.0);
  const double qx = ax + t * vx;
  const double qy = ay + t * vy;
  const double dx = px - qx;
  const double dy = py - qy;
  return dx * dx + dy * dy;
}

/// True for a flat arc; otherwise \p outPlane is the arc's own plane (REQ-312).
[[nodiscard]] inline bool ArcSnapPlane(const CadArc& a, ucs::Ucs* outPlane) {
  if (IsFlatNormal(a.nx, a.ny, a.nz))
    return true;
  if (outPlane)
    *outPlane = CurvePlane(a);
  return false;
}

/// The arc's point at angle \p t, in its own plane.
inline void ArcSnapPoint(const CadArc& a, const ucs::Ucs& plane, bool flat, double t, double* ox, double* oy,
                         double* oz) {
  if (flat) {
    CirclePointWorld(a.cx, a.cy, a.r, t, ox, oy);
    *oz = a.z;
    return;
  }
  const ray3d::Vec3 p = CurvePointAt(plane, a.r, t);
  *ox = p.x;
  *oy = p.y;
  *oz = p.z;
}

/// True when angle \p t lies in the sweep from \p startRad.
[[nodiscard]] inline bool AngleWithinSweep(double startRad, double sweepRad, double t) {
  constexpr double kTwoPi = entitysnap_detail::kTwoPi;
  if (std::fabs(sweepRad) >= kTwoPi - 1.e-9)
    return true;
  double rel = std::fmod((sweepRad >= 0.0 ? t - startRad : startRad - t), kTwoPi);
  if (rel < 0.0)
    rel += kTwoPi;
  return rel <= std::fabs(sweepRad) + 1.e-9;
}

/// The four quadrant directions (REQ-330): the active UCS X and Y axes projected onto the curve's
/// plane, or the plane's own axes when that projection degenerates (returns false then).
inline bool QuadrantDirections(const ucs::Ucs& curvePlane, const ucs::Ucs& activeUcs, ray3d::Vec3 dir[4]) {
  const ray3d::Vec3 n = curvePlane.zAxis;
  const auto projectOntoPlane = [&](const ray3d::Vec3& d) {
    return ray3d::Sub(d, ray3d::Scale(n, ray3d::Dot(d, n)));
  };
  ray3d::Vec3 px = projectOntoPlane(activeUcs.xAxis);
  ray3d::Vec3 py = projectOntoPlane(activeUcs.yAxis);
  const double lx = ray3d::Length(px);
  const double ly = ray3d::Length(py);
  bool degenerate = lx < 1.e-6 || ly < 1.e-6;
  if (!degenerate) {
    px = ray3d::Scale(px, 1.0 / lx);
    py = ray3d::Scale(py, 1.0 / ly);
    if (std::fabs(ray3d::Dot(px, py)) > 0.9999)
      degenerate = true;
  }
  if (degenerate) {
    dir[0] = curvePlane.xAxis;
    dir[1] = curvePlane.yAxis;
    dir[2] = ray3d::Scale(curvePlane.xAxis, -1.0);
    dir[3] = ray3d::Scale(curvePlane.yAxis, -1.0);
    return false;
  }
  dir[0] = px;
  dir[1] = py;
  dir[2] = ray3d::Scale(px, -1.0);
  dir[3] = ray3d::Scale(py, -1.0);
  return true;
}

[[nodiscard]] inline ucs::Ucs CircleSnapPlane(const std::vector<float>& circleNormals, std::size_t circleIdx,
                                              double cx, double cy, double cz) {
  float nx = kFlatNormalX;
  float ny = kFlatNormalY;
  float nz = kFlatNormalZ;
  CircleNormalAt(circleNormals, circleIdx, &nx, &ny, &nz);
  return CurvePlane(cx, cy, cz, static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz));
}

/// "Cursor over the circle": 0 inside, the squared distance outside the rim within \p tolWorld,
/// otherwise huge.
[[nodiscard]] inline double CircleCenterPickDistSq(double wx, double wy, double cx, double cy, double r,
                                                   double tolWorld) {
  if (r <= 1.e-6)
    return entitysnap_detail::kHugePickDistSq;
  const double d = std::hypot(wx - cx, wy - cy);
  if (d <= r)
    return 0.0;
  const double out = d - r;
  if (out <= tolWorld)
    return out * out;
  return entitysnap_detail::kHugePickDistSq;
}

[[nodiscard]] inline bool EllipseContainsPoint(double wx, double wy, const CadEllipse& el) {
  if (!EllipseIsFlat(el))
    return false;  // a tilted ellipse is not picked in plan (GitHub #531)
  const double ma = std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy));
  if (ma < 1.e-8)
    return false;
  const double ux = static_cast<double>(el.majVx) / ma;
  const double uy = static_cast<double>(el.majVy) / ma;
  const double px = -uy;
  const double py = ux;
  const double mb = ma * static_cast<double>(el.ratio);
  const double dx = wx - el.cx;
  const double dy = wy - el.cy;
  const double u = dx * ux + dy * uy;
  const double v = dx * px + dy * py;
  const double uu = u / std::max(ma, 1.e-8);
  const double vv = v / std::max(mb, 1.e-8);
  return (uu * uu + vv * vv) <= 1.0 + 1.e-5;
}

/// "Cursor over the ellipse", as \ref CircleCenterPickDistSq.
[[nodiscard]] inline double EllipseCenterPickDistSq(double wx, double wy, const CadEllipse& el, double tolWorld) {
  if (EllipseContainsPoint(wx, wy, el))
    return 0.0;
  constexpr int kSeg = 48;
  constexpr double kTwoPi = entitysnap_detail::kTwoPi;
  if (!EllipseIsFlat(el))
    return entitysnap_detail::kHugePickDistSq;  // a tilted ellipse is not picked in plan (GitHub #531)
  const double ma = std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy));
  if (ma < 1.e-8)
    return entitysnap_detail::kHugePickDistSq;
  const double ux = static_cast<double>(el.majVx) / ma;
  const double uy = static_cast<double>(el.majVy) / ma;
  const double px = -uy;
  const double py = ux;
  const double mb = ma * static_cast<double>(el.ratio);
  double minD2 = entitysnap_detail::kHugePickDistSq;
  for (int i = 0; i < kSeg; ++i) {
    const double ang0 = kTwoPi * static_cast<double>(i) / static_cast<double>(kSeg);
    const double ang1 = kTwoPi * static_cast<double>(i + 1) / static_cast<double>(kSeg);
    const double c0 = std::cos(ang0);
    const double s0 = std::sin(ang0);
    const double c1 = std::cos(ang1);
    const double s1 = std::sin(ang1);
    const double x0 = el.cx + ux * (ma * c0) + px * (mb * s0);
    const double y0 = el.cy + uy * (ma * c0) + py * (mb * s0);
    const double x1 = el.cx + ux * (ma * c1) + px * (mb * s1);
    const double y1 = el.cy + uy * (ma * c1) + py * (mb * s1);
    minD2 = std::min(minD2, DistSqPointToSegment(wx, wy, x0, y0, x1, y1));
  }
  const double md = std::sqrt(std::min(std::max(minD2, 0.0), 1.e200));
  if (md <= tolWorld)
    return minD2;
  return entitysnap_detail::kHugePickDistSq;
}

/// Even-odd test of (\p wx, \p wy) against the closed loop [\p v0, \p v1) of xyz-strided \p V.
template <class VT>
[[nodiscard]] bool PointInClosedPoly(double wx, double wy, const std::vector<VT>& V, int v0, int v1) {
  const int n = v1 - v0;
  if (n < 3)
    return false;
  bool c = false;
  for (int i = 0, j = n - 1; i < n; j = i++) {
    const double yi = static_cast<double>(V[static_cast<std::size_t>((v0 + i) * 3 + 1)]);
    const double yj = static_cast<double>(V[static_cast<std::size_t>((v0 + j) * 3 + 1)]);
    if ((yi > wy) == (yj > wy))
      continue;
    const double xi = static_cast<double>(V[static_cast<std::size_t>((v0 + i) * 3)]);
    const double xj = static_cast<double>(V[static_cast<std::size_t>((v0 + j) * 3)]);
    const double t = (yj - yi);
    const double xInt = (t > 1.e-12 || t < -1.e-12) ? (xj - xi) * (wy - yi) / t + xi : xi;
    if (wx < xInt)
      c = !c;
  }
  return c;
}

/// "Cursor over the closed loop": 0 inside, otherwise the squared distance to its nearest edge.
template <class VT>
[[nodiscard]] double ClosedPolyGeometricPickDistSq(double wx, double wy, const std::vector<VT>& V, int v0, int v1) {
  const int n = v1 - v0;
  if (n < 3)
    return entitysnap_detail::kHugePickDistSq;
  double minD2 = entitysnap_detail::kHugePickDistSq;
  for (int i = 0; i < n; ++i) {
    const int ia = v0 + i;
    const int ib = v0 + ((i + 1) % n);
    const double ax = static_cast<double>(V[static_cast<std::size_t>(ia * 3)]);
    const double ay = static_cast<double>(V[static_cast<std::size_t>(ia * 3 + 1)]);
    const double bx = static_cast<double>(V[static_cast<std::size_t>(ib * 3)]);
    const double by = static_cast<double>(V[static_cast<std::size_t>(ib * 3 + 1)]);
    minD2 = std::min(minD2, DistSqPointToSegment(wx, wy, ax, ay, bx, by));
  }
  if (PointInClosedPoly(wx, wy, V, v0, v1))
    return 0.0;
  return minD2;
}

/// Area centroid of the closed loop [\p v0, \p v1) (the vertex mean when it has no area).
template <class VT>
[[nodiscard]] bool ClosedPolylineCentroid(const std::vector<VT>& V, int v0, int v1, double* outCx, double* outCy) {
  const int n = v1 - v0;
  if (n < 3 || !outCx || !outCy)
    return false;
  const double ox = static_cast<double>(V[static_cast<std::size_t>(v0 * 3)]);
  const double oy = static_cast<double>(V[static_cast<std::size_t>(v0 * 3 + 1)]);
  double a2 = 0.0;
  double cxa = 0.0;
  double cya = 0.0;
  for (int i = 0; i < n; ++i) {
    const int ia = v0 + i;
    const int ib = v0 + ((i + 1) % n);
    const double xi = static_cast<double>(V[static_cast<std::size_t>(ia * 3)]) - ox;
    const double yi = static_cast<double>(V[static_cast<std::size_t>(ia * 3 + 1)]) - oy;
    const double xj = static_cast<double>(V[static_cast<std::size_t>(ib * 3)]) - ox;
    const double yj = static_cast<double>(V[static_cast<std::size_t>(ib * 3 + 1)]) - oy;
    const double cross = xi * yj - xj * yi;
    a2 += cross;
    cxa += (xi + xj) * cross;
    cya += (yi + yj) * cross;
  }
  if (std::fabs(a2) < 1.e-12) {
    double sx = 0.0, sy = 0.0;
    for (int i = 0; i < n; ++i) {
      sx += static_cast<double>(V[static_cast<std::size_t>((v0 + i) * 3)]) - ox;
      sy += static_cast<double>(V[static_cast<std::size_t>((v0 + i) * 3 + 1)]) - oy;
    }
    *outCx = ox + sx / static_cast<double>(n);
    *outCy = oy + sy / static_cast<double>(n);
    return true;
  }
  const double inv = 1.0 / (3.0 * a2);
  *outCx = ox + cxa * inv;
  *outCy = oy + cya * inv;
  return std::isfinite(*outCx) && std::isfinite(*outCy);
}

/// Mean vertex elevation of polyline loop [\p v0, \p v1): the elevation of its geometric centre
/// (REQ-058). Exact for a planar loop.
template <class VT>
[[nodiscard]] double PolylineLoopMeanZ(const std::vector<VT>& verts, int v0, int v1) {
  if (v1 <= v0)
    return 0.0;
  double zSum = 0.;
  for (int vi = v0; vi < v1; ++vi)
    zSum += static_cast<double>(verts[static_cast<std::size_t>(vi * 3 + 2)]);
  return zSum / static_cast<double>(v1 - v0);
}

/// True when polyline \p pi bounds an area: closed, or open with its last vertex back on its first.
[[nodiscard]] inline bool PolylineBoundsArea(const CadDrawingEntityStore& store, int pi, int v0, int v1) {
  if (v1 - v0 < 3)
    return false;
  if (static_cast<std::size_t>(pi) < store.userPolylineClosed.size() &&
      store.userPolylineClosed[static_cast<std::size_t>(pi)])
    return true;
  if (v1 - v0 < 4)
    return false;  // first == last leaves only two distinct corners — no area
  const std::vector<double>& V = store.userPolylineVerts;
  double mnX = V[static_cast<std::size_t>(v0 * 3)], mxX = mnX;
  double mnY = V[static_cast<std::size_t>(v0 * 3 + 1)], mxY = mnY;
  for (int i = v0; i < v1; ++i) {
    mnX = std::min(mnX, V[static_cast<std::size_t>(i * 3)]);
    mxX = std::max(mxX, V[static_cast<std::size_t>(i * 3)]);
    mnY = std::min(mnY, V[static_cast<std::size_t>(i * 3 + 1)]);
    mxY = std::max(mxY, V[static_cast<std::size_t>(i * 3 + 1)]);
  }
  const double tol = std::max<double>(1.e-6 * std::hypot(mxX - mnX, mxY - mnY), 1.e-9);
  const double dx = V[static_cast<std::size_t>((v1 - 1) * 3)] - V[static_cast<std::size_t>(v0 * 3)];
  const double dy = V[static_cast<std::size_t>((v1 - 1) * 3 + 1)] - V[static_cast<std::size_t>(v0 * 3 + 1)];
  return std::hypot(dx, dy) <= tol;
}

// -----------------------------------------------------------------------------------------------
// Per-kind candidates
// -----------------------------------------------------------------------------------------------

namespace entitysnap_detail {

struct Sink {
  const EntitySnapContext& ctx;
  std::vector<EntitySnapPoint>* points;
  std::vector<EntitySnapChord>* chords;

  void point(EntitySnapFeature f, const ray3d::Vec3& p, bool overShape = false) const {
    if (points && ctx.wants(f))
      points->push_back(EntitySnapPoint{f, p, overShape});
  }
  void chord(const ray3d::Vec3& a, const ray3d::Vec3& b, bool exact = true) const {
    if (chords && ctx.chords)
      chords->push_back(EntitySnapChord{a, b, exact});
  }
  /// A piece of path: its midpoint is a Midpoint candidate and it is a chord (\p exact when the
  /// piece is straight, false when it samples a curve).
  void segment(const ray3d::Vec3& a, const ray3d::Vec3& b, bool exact = true) const {
    point(EntitySnapFeature::Midpoint, {0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z)});
    chord(a, b, exact);
  }
};

inline void LineSnaps(const CadDrawingEntityStore& store, std::size_t i, const Sink& s) {
  if (!store.lineStoreWellFormed() || i >= store.lineCount())
    return;
  const CadLineRecord ln = store.line(i);
  const ray3d::Vec3 a{ln.x0, ln.y0, ln.z0}, b{ln.x1, ln.y1, ln.z1};
  s.point(EntitySnapFeature::Endpoint, a);
  s.point(EntitySnapFeature::Endpoint, b);
  s.segment(a, b);
}

inline void CircleSnaps(const CadDrawingEntityStore& store, std::size_t i, const EntitySnapContext& ctx,
                        const Sink& s) {
  if (!store.circleStoreWellFormed() || i >= store.circleCount())
    return;
  const CadCircleRecord c = store.circle(i);
  s.point(EntitySnapFeature::Center, {c.cx, c.cy, c.cz}, /*overShape=*/true);
  if (!ctx.wants(EntitySnapFeature::Quadrant) || !(c.r > 1.e-6))
    return;
  // REQ-330: four points one radius out along the active UCS X/Y axes projected onto the circle's
  // own plane (REQ-312), so they land exactly on the circle at any orientation.
  const ucs::Ucs plane = CircleSnapPlane(store.userCircleNormals, i, c.cx, c.cy, c.cz);
  ray3d::Vec3 dir[4];
  QuadrantDirections(plane, ctx.activeUcs, dir);
  for (const ray3d::Vec3& d : dir)
    s.point(EntitySnapFeature::Quadrant, {c.cx + c.r * d.x, c.cy + c.r * d.y, c.cz + c.r * d.z});
}

/// One polyline edge: its ends, then its midpoint and chord, or for a bulged segment the midpoints
/// and chords of its true arc, flat or tilted (REQ-325 / ADR-053).
inline void PolylineEdgeSnaps(const CadDrawingEntityStore& store, int ia, int ib, const Sink& s) {
  const CadPolyVertex va = store.vertex(static_cast<std::size_t>(ia));
  const CadPolyVertex vb = store.vertex(static_cast<std::size_t>(ib));
  const ray3d::Vec3 a{va.x, va.y, va.z}, b{vb.x, vb.y, vb.z};
  s.point(EntitySnapFeature::Endpoint, a);
  s.point(EntitySnapFeature::Endpoint, b);
  const float bulge = static_cast<std::size_t>(ia) < store.userPolylineVertsBulge.size()
                          ? store.userPolylineVertsBulge[static_cast<std::size_t>(ia)]
                          : 0.f;
  if (bulge == 0.f) {
    s.segment(a, b);
    return;
  }
  float nx = 0.f, ny = 0.f, nz = 1.f;
  if (static_cast<std::size_t>(ia) * 3 + 2 < store.userPolylineVertsNormal.size()) {
    nx = store.userPolylineVertsNormal[static_cast<std::size_t>(ia) * 3];
    ny = store.userPolylineVertsNormal[static_cast<std::size_t>(ia) * 3 + 1];
    nz = store.userPolylineVertsNormal[static_cast<std::size_t>(ia) * 3 + 2];
  }
  const bool flat = IsFlatNormal(nx, ny, nz);
  ucs::Ucs plane{};
  BulgeArcSpan arc{};
  if (flat) {
    arc = BulgeArc(a.x, a.y, b.x, b.y, static_cast<double>(bulge));
  } else if (ucs::FromNormal(a, ray3d::Vec3{static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz)},
                             &plane)) {
    const ucs::Point2D p1Local = ucs::WorldToPlane(plane, b);
    arc = BulgeArc(0.0, 0.0, p1Local.x, p1Local.y, static_cast<double>(bulge));
  }
  if (!arc.valid) {
    s.segment(a, b);  // degenerate bulge or plane: the chord, as before
    return;
  }
  const auto sampleWorld = [&](double u) {
    const double lx = arc.cx + arc.radius * std::cos(u);
    const double ly = arc.cy + arc.radius * std::sin(u);
    if (flat)
      return ray3d::Vec3{lx, ly, a.z};  // both ends share Z on a flat segment
    return ucs::PlaneToWorld(plane, ucs::Point2D{lx, ly});
  };
  for (int k = 0; k < kArcSnapSeg; ++k) {
    const double t0 = arc.startAngle + arc.sweep * (static_cast<double>(k) / kArcSnapSeg);
    const double t1 = arc.startAngle + arc.sweep * (static_cast<double>(k + 1) / kArcSnapSeg);
    s.segment(sampleWorld(t0), sampleWorld(t1), /*exact=*/false);
  }
}

inline void PolylineSnaps(const CadDrawingEntityStore& store, std::size_t pi, const Sink& s) {
  if (pi + 1 >= store.userPolylineOffsets.size())
    return;
  const int v0 = store.userPolylineOffsets[pi];
  const int v1 = store.userPolylineOffsets[pi + 1];
  const bool closed = pi < store.userPolylineClosed.size() && store.userPolylineClosed[pi];
  for (int vi = v0; vi + 1 < v1; ++vi)
    PolylineEdgeSnaps(store, vi, vi + 1, s);
  if (closed && v1 - v0 >= 2)
    PolylineEdgeSnaps(store, v1 - 1, v0, s);
  if (!s.ctx.wants(EntitySnapFeature::GeometricCenter) || !PolylineBoundsArea(store, static_cast<int>(pi), v0, v1))
    return;
  double gcx = 0.0, gcy = 0.0;
  if (ClosedPolylineCentroid(store.userPolylineVerts, v0, v1, &gcx, &gcy))
    s.point(EntitySnapFeature::GeometricCenter, {gcx, gcy, PolylineLoopMeanZ(store.userPolylineVerts, v0, v1)},
            /*overShape=*/true);
}

inline void ArcSnaps(const CadDrawingEntityStore& store, std::size_t i, const EntitySnapContext& ctx, const Sink& s) {
  if (i >= store.userArcs.size())
    return;
  const CadArc& a = store.userArcs[i];
  if (a.r <= 1e-6)
    return;
  ucs::Ucs arcPlane;
  const bool arcFlat = ArcSnapPlane(a, &arcPlane);
  const auto at = [&](double t) {
    ray3d::Vec3 p;
    ArcSnapPoint(a, arcPlane, arcFlat, t, &p.x, &p.y, &p.z);
    return p;
  };
  s.point(EntitySnapFeature::Endpoint, at(static_cast<double>(a.startRad)));
  s.point(EntitySnapFeature::Endpoint, at(static_cast<double>(a.startRad) + static_cast<double>(a.sweepRad)));
  if (ctx.wants(EntitySnapFeature::Quadrant)) {
    // REQ-330: the circle's four quadrant points, kept only where they fall inside the sweep. The
    // angle test is in the arc's own plane frame, so it works for a tilted arc too.
    const ucs::Ucs plane = CurvePlane(a);
    ray3d::Vec3 dir[4];
    QuadrantDirections(plane, ctx.activeUcs, dir);
    const ray3d::Vec3 c{a.cx, a.cy, a.z};
    for (const ray3d::Vec3& d : dir) {
      const ray3d::Vec3 p = ray3d::Add(c, ray3d::Scale(d, a.r));
      const ucs::Point2D local = ucs::WorldToPlane(plane, p);
      if (AngleWithinSweep(static_cast<double>(a.startRad), static_cast<double>(a.sweepRad),
                           std::atan2(local.y, local.x)))
        s.point(EntitySnapFeature::Quadrant, p);
    }
  }
  for (int k = 0; k < kArcSnapSeg; ++k)
    s.segment(at(CurveSampleAngle(static_cast<double>(a.startRad), static_cast<double>(a.sweepRad), k, kArcSnapSeg)),
              at(CurveSampleAngle(static_cast<double>(a.startRad), static_cast<double>(a.sweepRad), k + 1,
                                  kArcSnapSeg)),
              /*exact=*/false);
}

inline void EllipseSnaps(const CadDrawingEntityStore& store, std::size_t i, const Sink& s) {
  if (i >= store.userEllipses.size())
    return;
  const CadEllipse& el = store.userEllipses[i];
  const double ma = std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy));
  if (ma < 1e-8)
    return;
  s.point(EntitySnapFeature::Center, {el.cx, el.cy, el.z}, /*overShape=*/true);
  // Sampled in the ellipse's own plane over the span it is drawn to (an elliptical arc walks only
  // its own part, flat or tilted, GitHub #531); each sample carries the height it really has.
  for (int k = 0; k < kEllSnapSeg; ++k)
    s.segment(EllipseWorldPointAt(el, EllipseSpanAngleAt(el, static_cast<double>(k) / kEllSnapSeg)),
              EllipseWorldPointAt(el, EllipseSpanAngleAt(el, static_cast<double>(k + 1) / kEllSnapSeg)),
              /*exact=*/false);
}

/// REQ-443: the editable fit or control points and the true curve ends; the path is the curve's
/// adaptive tessellation.
inline void SplineSnaps(const CadDrawingEntityStore& store, std::size_t i, const EntitySnapContext& ctx,
                        const Sink& s) {
  if (i >= store.cadSplines.size())
    return;
  const CadSpline& sp = store.cadSplines[i];
  if (ctx.wants(EntitySnapFeature::Endpoint)) {
    for (std::size_t p = 0; p < spline::EditablePointCount(sp); ++p) {
      const auto v = spline::EditablePoint(sp, p);
      s.point(EntitySnapFeature::Endpoint, {v.x, v.y, v.z});
    }
    if (!sp.periodic) {
      const auto a = spline::Evaluate(sp, spline::DomainMin(sp));
      const auto b = spline::Evaluate(sp, spline::DomainMax(sp));
      s.point(EntitySnapFeature::Endpoint, {a.x, a.y, a.z});
      s.point(EntitySnapFeature::Endpoint, {b.x, b.y, b.z});
    }
  }
  if (!ctx.chords || !s.chords)
    return;
  std::vector<spline::Vec3> pts;
  spline::Tessellate(sp, kSplineSampleTolerance, &pts);
  if (pts.size() == 1)  // a collapsed spline is one point, still a place Nearest can land
    s.chord({pts[0].x, pts[0].y, pts[0].z}, {pts[0].x, pts[0].y, pts[0].z});
  for (std::size_t p = 1; p < pts.size(); ++p)
    s.chord({pts[p - 1].x, pts[p - 1].y, pts[p - 1].z}, {pts[p].x, pts[p].y, pts[p].z});
}

/// Issue #486: a pipe run's ends are its end-face centres (`CadPipeRunEndPorts`), the same points
/// the rendered pipe and BCONNECT use.
inline void PipeRunSnaps(const CadDrawingEntityStore& store, std::size_t i, const Sink& s) {
  if (i >= store.cadPipeRuns.size())
    return;
  CadPipeRunEndPort start, end;
  if (!CadPipeRunEndPorts(store.cadPipeRuns[i], &start, &end))
    return;
  s.point(EntitySnapFeature::Endpoint, start.point);
  s.point(EntitySnapFeature::Endpoint, end.point);
}

/// REQ-367: every path vertex, extra branches included.
inline void MultileaderSnaps(const CadDrawingEntityStore& store, std::size_t i, const Sink& s) {
  if (i >= store.cadMultileaders.size())
    return;
  const CadMultileader& ml = store.cadMultileaders[i];
  const auto path = [&](const std::vector<float>& xyz) {
    for (std::size_t k = 0; k + 2 < xyz.size(); k += 3)
      s.point(EntitySnapFeature::Endpoint, {xyz[k], xyz[k + 1], xyz[k + 2]});
  };
  path(ml.pathXyz);
  for (const std::vector<float>& branch : ml.extraLeaderPaths)
    path(branch);
}

/// REQ-107: the insertion point, and the block's world segments (ends and midpoints) and the
/// centres of its circles, arcs and ellipses.
inline void BlockRefSnaps(const CadDrawingEntityStore& store, std::size_t i, const EntitySnapContext& ctx,
                          const Sink& s) {
  if (i >= store.cadBlockRefs.size())
    return;
  const CadBlockRef& br = store.cadBlockRefs[i];
  s.point(EntitySnapFeature::Endpoint, {br.xf.x, br.xf.y, br.xf.z});
  if (ctx.wants(EntitySnapFeature::Endpoint) || ctx.wants(EntitySnapFeature::Midpoint)) {
    std::vector<CadBlockWorldSeg> segs;
    CadBlockCollectWorldLines(store.blockDefs, br, EntityAttributes{}, &segs);
    for (const CadBlockWorldSeg& g : segs) {
      const ray3d::Vec3 a{g.x0, g.y0, g.z0}, b{g.x1, g.y1, g.z1};
      if (!g.chord || g.startsCurve)
        s.point(EntitySnapFeature::Endpoint, a);
      if (!g.chord || g.endsCurve)
        s.point(EntitySnapFeature::Endpoint, b);
      if (g.middleAtEnd)
        s.point(EntitySnapFeature::Midpoint, b);
      else if (!g.chord)
        s.point(EntitySnapFeature::Midpoint, {0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z)});
    }
  }
  if (ctx.wants(EntitySnapFeature::Center)) {
    // Only the centre points: a block circle's centre is not offered from anywhere over it.
    std::vector<CadBlockWorldPoint> centres;
    CadBlockCollectWorldCenters(store.blockDefs, br, &centres);
    for (const CadBlockWorldPoint& p : centres)
      s.point(EntitySnapFeature::Center, {p.x, p.y, p.z});
  }
}

}  // namespace entitysnap_detail

/// Append \p ref's snap points (those \p ctx wants) to \p points and, when \p ctx asks, its path
/// chords to \p chords. Either output may be null. Annotations, tables, hatches, meshes and solids
/// offer nothing here (a solid's snaps need the cursor ray).
inline void CollectEntitySnaps(const CadDrawingEntityStore& store, const EntityRef& ref, const EntitySnapContext& ctx,
                               std::vector<EntitySnapPoint>* points, std::vector<EntitySnapChord>* chords) {
  if (!ref.valid())
    return;
  namespace d = entitysnap_detail;
  const d::Sink s{ctx, points, chords};
  const std::size_t i = static_cast<std::size_t>(ref.index);
  switch (ref.kind) {
  case EntityKind::Line:        d::LineSnaps(store, i, s); return;
  case EntityKind::Circle:      d::CircleSnaps(store, i, ctx, s); return;
  case EntityKind::Arc:         d::ArcSnaps(store, i, ctx, s); return;
  case EntityKind::Ellipse:     d::EllipseSnaps(store, i, s); return;
  case EntityKind::Polyline:    d::PolylineSnaps(store, i, s); return;
  case EntityKind::Spline:      d::SplineSnaps(store, i, ctx, s); return;
  case EntityKind::PipeRun:     d::PipeRunSnaps(store, i, s); return;
  case EntityKind::Multileader: d::MultileaderSnaps(store, i, s); return;
  case EntityKind::BlockRef:    d::BlockRefSnaps(store, i, ctx, s); return;
  case EntityKind::Point:
    if (i < store.cadPoints.size()) {
      const CadPoint& p = store.cadPoints[i];
      s.point(EntitySnapFeature::Endpoint, {p.x, p.y, p.z});
      s.point(EntitySnapFeature::Node, {p.x, p.y, p.z});
    }
    return;
  case EntityKind::PositionMarker:
    if (i < store.cadPositionMarkers.size()) {
      const CadPositionMarker& m = store.cadPositionMarkers[i];
      s.point(EntitySnapFeature::MarkerCenter, {m.x, m.y, m.z});
    }
    return;
  case EntityKind::Annotation:
  case EntityKind::FilledRegion:
  case EntityKind::Mesh:
  case EntityKind::Table:
  case EntityKind::Solid:
  case EntityKind::FeatureLine:
  case EntityKind::Surface:
  case EntityKind::PointCloud:
    return;
  }
}

/// The "cursor is over the shape" distance for an \ref EntitySnapPoint::overShape centre of \p ref,
/// measured at (\p x, \p y) in the shape's plan: 0 inside, small near the outline, huge elsewhere.
[[nodiscard]] inline double EntityCenterPickDistSq(const CadDrawingEntityStore& store, const EntityRef& ref, double x,
                                                   double y, double tolWorld) {
  const std::size_t i = static_cast<std::size_t>(ref.index);
  switch (ref.kind) {
  case EntityKind::Circle:
    if (ref.valid() && i < store.circleCount()) {
      const CadCircleRecord c = store.circle(i);
      return CircleCenterPickDistSq(x, y, c.cx, c.cy, c.r, tolWorld);
    }
    break;
  case EntityKind::Ellipse:
    if (ref.valid() && i < store.userEllipses.size()) {
      const CadEllipse& el = store.userEllipses[i];
      return EllipseIsFlat(el) ? EllipseCenterPickDistSq(x, y, el, tolWorld)
                               : (x - el.cx) * (x - el.cx) + (y - el.cy) * (y - el.cy);
    }
    break;
  case EntityKind::Polyline:
    if (ref.valid() && i + 1 < store.userPolylineOffsets.size())
      return ClosedPolyGeometricPickDistSq(x, y, store.userPolylineVerts, store.userPolylineOffsets[i],
                                           store.userPolylineOffsets[i + 1]);
    break;
  default:
    break;
  }
  return entitysnap_detail::kHugePickDistSq;
}

// -----------------------------------------------------------------------------------------------
// Intersection shapes (issue #1700 phase 5b)
// -----------------------------------------------------------------------------------------------

/// One exact flat curve an intersection snap crosses, with a bounding circle (\ref centre,
/// \ref radius) the caller culls by.
struct EntityIntersectionCurve {
  curveisect::Conic k;
  double z = 0.0;
  ray3d::Vec3 centre{0.0, 0.0, 0.0};
  double radius = 0.0;
};

/// A bound for culling an arc of radius \p r about (\p cx, \p cy) from \p a to \p b: a minor arc lies in
/// the circle on its chord, a major one in its own circle.
inline void ArcCullBound(double cx, double cy, double r, double sweep, const ray3d::Vec3& a, const ray3d::Vec3& b,
                         ray3d::Vec3* centre, double* radius) {
  if (std::fabs(sweep) <= 3.14159265358979323846) {
    *centre = {0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z)};
    *radius = 0.5 * std::hypot(b.x - a.x, b.y - a.y);
    return;
  }
  *centre = {cx, cy, a.z};
  *radius = r;
}

/// Append the pieces of \p ref's path that Intersection and Apparent Intersection cross (REQ-062):
/// straight segments to \p segs, and flat circles, arcs, ellipses (over their drawn span) and
/// polyline bulges as exact curves to \p curves. A tilted curve offers neither, so an intersection
/// is never offered at a point that lies on neither object (REQ-312). Other kinds add nothing.
inline void CollectEntityIntersectionShapes(const CadDrawingEntityStore& store, const EntityRef& ref,
                                            std::vector<EntitySnapChord>* segs,
                                            std::vector<EntityIntersectionCurve>* curves) {
  if (!ref.valid() || !segs || !curves)
    return;
  const std::size_t i = static_cast<std::size_t>(ref.index);
  switch (ref.kind) {
  case EntityKind::Line:
    if (store.lineStoreWellFormed() && i < store.lineCount()) {
      const CadLineRecord ln = store.line(i);
      segs->push_back(EntitySnapChord{{ln.x0, ln.y0, ln.z0}, {ln.x1, ln.y1, ln.z1}, true});
    }
    return;
  case EntityKind::Polyline: {
    if (i + 1 >= store.userPolylineOffsets.size())
      return;
    const int v0 = store.userPolylineOffsets[i];
    const int v1 = store.userPolylineOffsets[i + 1];
    const bool closed = i < store.userPolylineClosed.size() && store.userPolylineClosed[i];
    const auto edge = [&](int ia, int ib) {
      const CadPolyVertex a = store.vertex(static_cast<std::size_t>(ia));
      const CadPolyVertex b = store.vertex(static_cast<std::size_t>(ib));
      const std::size_t A = static_cast<std::size_t>(ia);
      const float bulge = A < store.userPolylineVertsBulge.size() ? store.userPolylineVertsBulge[A] : 0.f;
      if (bulge == 0.f) {
        segs->push_back(EntitySnapChord{{a.x, a.y, a.z}, {b.x, b.y, b.z}, true});
        return;
      }
      const bool flat = A * 3 + 2 >= store.userPolylineVertsNormal.size() ||
                        IsFlatNormal(store.userPolylineVertsNormal[A * 3], store.userPolylineVertsNormal[A * 3 + 1],
                                     store.userPolylineVertsNormal[A * 3 + 2]);
      if (!flat)
        return;  // a tilted bulge, like a tilted circle
      const BulgeArcSpan arc = BulgeArc(a.x, a.y, b.x, b.y, static_cast<double>(bulge));
      if (!arc.valid) {
        segs->push_back(EntitySnapChord{{a.x, a.y, a.z}, {b.x, b.y, b.z}, true});
        return;
      }
      EntityIntersectionCurve k{curveisect::MakeArc(arc.cx, arc.cy, arc.radius, arc.startAngle, arc.sweep), a.z};
      ArcCullBound(arc.cx, arc.cy, arc.radius, arc.sweep, {a.x, a.y, a.z}, {b.x, b.y, b.z}, &k.centre, &k.radius);
      curves->push_back(k);
    };
    for (int vi = v0; vi + 1 < v1; ++vi)
      edge(vi, vi + 1);
    if (closed && v1 - v0 >= 2)
      edge(v1 - 1, v0);
    return;
  }
  case EntityKind::Circle:
    if (store.circleStoreWellFormed() && i < store.circleCount()) {
      const CadCircleRecord c = store.circle(i);
      if (c.r > 1.e-6f && CircleIsFlat(store.userCircleNormals, i))
        curves->push_back(EntityIntersectionCurve{curveisect::MakeCircle(c.cx, c.cy, c.r), c.cz, {c.cx, c.cy, c.cz}, c.r});
    }
    return;
  case EntityKind::Arc:
    if (i < store.userArcs.size()) {
      const CadArc& a = store.userArcs[i];
      if (a.r > 1.e-6f && IsFlatNormal(a.nx, a.ny, a.nz)) {
        EntityIntersectionCurve k{curveisect::MakeArc(a.cx, a.cy, a.r, a.startRad, a.sweepRad), a.z};
        const double t0 = static_cast<double>(a.startRad), t1 = t0 + static_cast<double>(a.sweepRad);
        ArcCullBound(a.cx, a.cy, a.r, a.sweepRad, {a.cx + a.r * std::cos(t0), a.cy + a.r * std::sin(t0), a.z},
                     {a.cx + a.r * std::cos(t1), a.cy + a.r * std::sin(t1), a.z}, &k.centre, &k.radius);
        curves->push_back(k);
      }
    }
    return;
  case EntityKind::Ellipse:
    if (i < store.userEllipses.size()) {
      const CadEllipse& el = store.userEllipses[i];
      const double ma = std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy));
      if (ma >= 1.e-8 && EllipseIsFlat(el)) {
        curveisect::Conic k = curveisect::MakeEllipse(el.cx, el.cy, el.majVx, el.majVy, el.ratio);
        k.tStart = static_cast<double>(el.startRad);  // the conic's parameter is the ellipse's own
        k.tSweep = static_cast<double>(el.sweepRad);
        curves->push_back(EntityIntersectionCurve{k, el.z, {el.cx, el.cy, el.z}, ma});
      }
    }
    return;
  default:
    return;
  }
}

}  // namespace GoSurvey::Document
