#pragma once

#include "PolylineTiltedArc.hpp"

#include <cmath>

// How DXF and DWG state arcs and ellipses, shared by both writers and both readers (issue #1908).
//
// Both formats draw an arc COUNTER-CLOCKWISE from its start to its end, and an ellipse's ratio is at most 1. GoSurvey's
// sweeps are signed, so an arc drawn clockwise written as "start, start + sweep" is the rest of the circle instead.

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

/// The ellipse through centre + \p major cos t + \p minor sin t for t from \p from to \p to, all in world axes, whatever
/// angle the two make: a stretched block turns an ellipse's axes into directions that are no longer square to each other.
/// \p centre is in the drawing's own coordinates. False when the two are in line, which is no ellipse.
[[nodiscard]] inline bool EllipseFromAxes(const ray3d::Vec3& centre, ray3d::Vec3 major, ray3d::Vec3 minor, double from, double to,
                                          CadEllipse* out) {
  constexpr double kTurn = 6.28318530717958647692;
  double sweep = std::fmod(to - from, kTurn);
  if (sweep < 0.0) sweep += kTurn;
  const bool whole = sweep < 1e-9 || kTurn - sweep < 1e-6;
  const double mm = ray3d::Dot(major, major), nn = ray3d::Dot(minor, minor), mn = ray3d::Dot(major, minor);
  // Square and longest first already: leave the numbers exactly as they came.
  if (std::fabs(mn) > 1e-12 * std::sqrt(mm * nn) || nn > mm * (1.0 + 1e-12)) {
    const double turn = 0.5 * std::atan2(2.0 * mn, mm - nn);
    const ray3d::Vec3 m = major, n = minor;
    major = ray3d::Add(ray3d::Scale(m, std::cos(turn)), ray3d::Scale(n, std::sin(turn)));
    minor = ray3d::Add(ray3d::Scale(m, -std::sin(turn)), ray3d::Scale(n, std::cos(turn)));
    from -= turn;
  }
  ray3d::Vec3 normal = ray3d::Cross(major, minor);
  const double size = ray3d::Length(normal);
  if (!(size > 1e-24) || !std::isfinite(size)) return false;
  normal = ray3d::Scale(normal, 1.0 / size);
  if (std::fabs(normal.x) + std::fabs(normal.y) < 1e-12) {
    if (normal.z < 0.0) from = -(from + sweep);  // seen from below it runs the other way
    normal = {0.0, 0.0, 1.0};
  }
  CadEllipse e;
  e.cx = centre.x;
  e.cy = centre.y;
  e.z = centre.z;
  e.nx = normal.x;
  e.ny = normal.y;
  e.nz = normal.z;
  const ucs::Ucs plane = CurvePlane(e);
  e.majVx = ray3d::Dot(major, plane.xAxis);
  e.majVy = ray3d::Dot(major, plane.yAxis);
  e.ratio = ray3d::Length(minor) / ray3d::Length(major);
  if (!whole) {
    e.startRad = from;
    e.sweepRad = sweep;
  }
  *out = e;
  return true;
}
