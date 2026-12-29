#pragma once

#include "PolylineTiltedArc.hpp"

#include <cmath>
#include <vector>

// How DXF and DWG state arcs, ellipses and inserted blocks, shared by both writers and both readers (issue #1908).
//
// Both formats draw an arc COUNTER-CLOCKWISE from its start to its end, and an ellipse's ratio is at most 1. GoSurvey's
// sweeps are signed, so an arc drawn clockwise written as "start, start + sweep" is the rest of the circle instead.

/// \p rad within half a turn of zero. The DWG library refuses angles past 12 radians and leaves the entity half-written,
/// without its plane or layer. Turning an object time after time gets there, and so does a nearly whole arc.
[[nodiscard]] inline double DwgAngle(double rad) {
  constexpr double kPi = 3.14159265358979323846;
  return std::fabs(rad) > kPi ? std::remainder(rad, 2.0 * kPi) : rad;
}

/// Whether corners \p first up to \p end change height with no curve between them. An LWPOLYLINE has one elevation, so
/// both formats need the 3D POLYLINE for it, which can't hold a curve.
[[nodiscard]] inline bool PolylineIsStraight3d(const std::vector<double>& xyz, const std::vector<double>& bulges, int first,
                                               int end) {
  bool climbs = false;
  for (int v = first; v < end; ++v) {
    const size_t k = static_cast<size_t>(v);
    if (k < bulges.size() && bulges[k] != 0.0) return false;
    climbs = climbs || xyz[k * 3 + 2] != xyz[static_cast<size_t>(first) * 3 + 2];
  }
  return climbs;
}

/// \p a drawn counter-clockwise: the same curve, from its other end when it ran clockwise.
[[nodiscard]] inline CadArc ArcForExchange(CadArc a) {
  if (a.sweepRad < 0.0) {
    a.startRad += a.sweepRad;
    a.sweepRad = -a.sweepRad;
  }
  return a;
}

/// The same for an ellipse, whose major axis is also made the longer one.
[[nodiscard]] inline CadEllipse EllipseForExchange(CadEllipse e) {
  if (e.ratio > 1.0) {
    const double x = -e.majVy * e.ratio, y = e.majVx * e.ratio;
    e.majVx = x;
    e.majVy = y;
    e.ratio = 1.0 / e.ratio;
    if (!EllipseIsFullTurn(e)) e.startRad -= 1.57079632679489661923;
  }
  if (e.sweepRad < 0.0) {
    e.startRad += e.sweepRad;
    e.sweepRad = -e.sweepRad;
  }
  return e;
}

/// The OCS group 10/20/30 a curve's WORLD centre is written as, given its group 210 (REQ-312) — the
/// inverse of `DxfOcsToWorld`, through the same `ucs::FromNormal` frame. False for a degenerate 210.
///
/// One step of iterative refinement removes the ~1e-16 `(M^T M - I)` contraction of the Arbitrary
/// Axis Algorithm frame so `WorldToOcs(DxfOcsToWorld(o))` stays a fixed point at state-plane
/// magnitude (~2e6) under round-trip-exact DXF formatting (issue #188, issue #1811).
[[nodiscard]] inline bool WorldToOcs(double wx, double wy, double wz, double nx, double ny, double nz,
                                 ray3d::Vec3* out) {
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
    return false;
  if (out) {
    const ray3d::Vec3 w{wx, wy, wz};
    const ray3d::Vec3 o = ucs::WorldToUcs(frame, w);
    const ray3d::Vec3 residual = ray3d::Sub(w, ucs::UcsToWorld(frame, o));
    *out = ray3d::Add(o, ucs::WorldToUcs(frame, residual));
  }
  return true;
}

/// Gives \p out the turn that points a block's own X and Z axes along \p xAxis and \p zAxis, which are square and of length 1.
inline void InsertRotationFromAxes(const ray3d::Vec3& xAxis, const ray3d::Vec3& zAxis, CadBlockXform* out) {
  const ray3d::Vec3 yAxis = ray3d::Cross(zAxis, xAxis);
  // CadBlockXformDirection applies Z, then Y, then X to a vector, so its matrix is Rx * Ry * Rz.
  // The general CAD-block matrix helper decomposes Rz * Ry * Rx and is not the inverse here.
  const double cy = std::hypot(xAxis.x, yAxis.x);
  if (cy > 1e-6) {
    out->rotX = std::atan2(-zAxis.y, zAxis.z);
    out->rotY = std::atan2(zAxis.x, cy);
    out->rotZ = std::atan2(-yAxis.x, xAxis.x);
  } else {
    out->rotX = 0.0;
    out->rotY = std::copysign(1.57079632679489661923, zAxis.x);
    out->rotZ = std::atan2(xAxis.y, yAxis.y);
  }
}

/// Converts an INSERT's OCS normal/rotation into the block Euler convention used by CadBlockXform.
[[nodiscard]] inline bool InsertRotationFromOcs(double nx, double ny, double nz, double rotationRad,
                                             CadBlockXform* out) {
  if (out == nullptr || !std::isfinite(rotationRad))
    return false;
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
    return false;
  const double c = std::cos(rotationRad), s = std::sin(rotationRad);
  InsertRotationFromAxes(ray3d::Add(ray3d::Scale(frame.xAxis, c), ray3d::Scale(frame.yAxis, s)), frame.zAxis, out);
  return true;
}

/// Turns \p xf by \p rad about the drawing's Z axis. Only a level block takes that on its own rotation alone.
inline void TurnInsert(double rad, CadBlockXform* xf) {
  if (xf->rotX == 0.0 && xf->rotY == 0.0) {
    xf->rotZ += rad;
    return;
  }
  CadBlockXform own = *xf;
  own.sx = own.sy = own.sz = 1.0;
  const double c = std::cos(rad), s = std::sin(rad);
  const auto axis = [&](double x, double z) {
    ray3d::Vec3 v;
    CadBlockXformDirection(own, x, 0.0, z, &v.x, &v.y, &v.z);
    return ray3d::Vec3{c * v.x - s * v.y, s * v.x + c * v.y, v.z};
  };
  InsertRotationFromAxes(axis(1.0, 0.0), axis(0.0, 1.0), xf);
}

/// Converts a CadBlockXform orientation and WCS insertion point to an INSERT's OCS fields.
[[nodiscard]] inline bool InsertToOcs(const CadBlockXform& xf, double wx, double wy, double wz,
                                  ray3d::Vec3* insertOcs, double* nx, double* ny, double* nz,
                                  double* rotationRad) {
  if (insertOcs == nullptr || nx == nullptr || ny == nullptr || nz == nullptr || rotationRad == nullptr)
    return false;
  CadBlockXform rotation = xf;
  rotation.sx = rotation.sy = rotation.sz = 1.0;
  double xx = 0.0, xy = 0.0, xz = 0.0, zx = 0.0, zy = 0.0, zz = 0.0;
  CadBlockXformDirection(rotation, 1.0, 0.0, 0.0, &xx, &xy, &xz);
  CadBlockXformDirection(rotation, 0.0, 0.0, 1.0, &zx, &zy, &zz);
  const ray3d::Vec3 normal = ray3d::Normalize({static_cast<double>(zx), static_cast<double>(zy),
                                               static_cast<double>(zz)});
  if (ray3d::Length(normal) < 0.5 || !WorldToOcs(wx, wy, wz, normal.x, normal.y, normal.z, insertOcs))
    return false;
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, normal, &frame))
    return false;
  const ray3d::Vec3 xAxis{static_cast<double>(xx), static_cast<double>(xy), static_cast<double>(xz)};
  *rotationRad = std::atan2(ray3d::Dot(xAxis, frame.yAxis), ray3d::Dot(xAxis, frame.xAxis));
  *nx = normal.x;
  *ny = normal.y;
  *nz = normal.z;
  return true;
}
