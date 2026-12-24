#pragma once

#include "PolylineTiltedArc.hpp"

#include <cmath>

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

/// Converts an INSERT's OCS normal/rotation into the block Euler convention used by CadBlockXform.
[[nodiscard]] inline bool InsertRotationFromOcs(double nx, double ny, double nz, double rotationRad,
                                             CadBlockXform* out) {
  if (out == nullptr || !std::isfinite(rotationRad))
    return false;
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
    return false;
  const double c = std::cos(rotationRad), s = std::sin(rotationRad);
  const ray3d::Vec3 xAxis = ray3d::Add(ray3d::Scale(frame.xAxis, c), ray3d::Scale(frame.yAxis, s));
  const ray3d::Vec3 yAxis = ray3d::Cross(frame.zAxis, xAxis);
  const double m[3][3] = {{xAxis.x, yAxis.x, frame.zAxis.x},
                          {xAxis.y, yAxis.y, frame.zAxis.y},
                          {xAxis.z, yAxis.z, frame.zAxis.z}};
  // CadBlockXformDirection applies Z, then Y, then X to a vector, so its matrix is Rx * Ry * Rz.
  // The general CAD-block matrix helper decomposes Rz * Ry * Rx and is not the inverse here.
  const double cy = std::hypot(m[0][0], m[0][1]);
  if (cy > 1e-6) {
    out->rotX = std::atan2(-m[1][2], m[2][2]);
    out->rotY = std::atan2(m[0][2], cy);
    out->rotZ = std::atan2(-m[0][1], m[0][0]);
  } else {
    out->rotX = 0.0;
    out->rotY = std::copysign(1.57079632679489661923, m[0][2]);
    out->rotZ = std::atan2(m[1][0], m[1][1]);
  }
  return true;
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
