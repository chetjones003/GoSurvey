#pragma once

// CadAnnotation comes in through cadblock.hpp, as for the rest of Document (ADR-0010).
#include <GoSurvey/Document/cadblock.hpp>
#include <GoSurvey/Document/AngleNormalize.hpp>

#include <algorithm>
#include <cmath>

/// Header-only dimension frame geometry (issue #110). Document owns it (ADR-0011): an annotation's
/// box (AnnotationBounds.hpp) is built from it, and tests and the paper-viewport overlay need it
/// without linking the command layer.

template <typename FrameScalar>
inline bool CadDimAlignedGeometry(const CadAnnotation& a, FrameScalar* sx1, FrameScalar* sy1, FrameScalar* sx2, FrameScalar* sy2, FrameScalar* tx,
                                  FrameScalar* ty, FrameScalar* nx, FrameScalar* ny, double* measLen) {
  if (!sx1 || !sy1 || !sx2 || !sy2 || !tx || !ty || !nx || !ny || !measLen)
    return false;
  if (a.kind != CadAnnotation::Kind::DimAligned)
    return false;
  // Double throughout (issue #1668): the points sit thousands of feet from the origin, where a float
  // cannot hold the difference between them to the precision a dimension reports.
  const double x1 = a.dimExt1X, y1 = a.dimExt1Y, x2 = a.dimExt2X, y2 = a.dimExt2Y;
  double vx = x2 - x1;
  double vy = y2 - y1;
  const double len = std::hypot(vx, vy);
  if (len < 1.e-8)
    return false;
  vx /= len;
  vy /= len;
  const double n0x = -vy;
  const double n0y = vx;
  const double cmx = 0.5 * (x1 + x2);
  const double cmy = 0.5 * (y1 + y2);
  const double dmx = cmx + n0x * a.dimSignedOffset;
  const double dmy = cmy + n0y * a.dimSignedOffset;
  const double t1 = (x1 - dmx) * vx + (y1 - dmy) * vy;
  const double t2 = (x2 - dmx) * vx + (y2 - dmy) * vy;
  *sx1 = static_cast<FrameScalar>(dmx + vx * t1);
  *sy1 = static_cast<FrameScalar>(dmy + vy * t1);
  *sx2 = static_cast<FrameScalar>(dmx + vx * t2);
  *sy2 = static_cast<FrameScalar>(dmy + vy * t2);
  *tx = static_cast<FrameScalar>(vx);
  *ty = static_cast<FrameScalar>(vy);
  *nx = static_cast<FrameScalar>(n0x);
  *ny = static_cast<FrameScalar>(n0y);
  *measLen = len;
  return true;
}

inline bool CadDimAlignedGeometry(const CadAnnotation& a, float* sx1, float* sy1, float* sx2, float* sy2, float* tx,
                                  float* ty, float* nx, float* ny, float* measLen) {
  double len = 0.0;
  if (!measLen || !CadDimAlignedGeometry(a, sx1, sy1, sx2, sy2, tx, ty, nx, ny, &len))
    return false;
  *measLen = static_cast<float>(len);
  return true;
}

/// A linear dimension's line angle (group 50) in [0, 2pi), the range AutoCAD reports.
[[nodiscard]] inline double CadDimLinearNormalizedAngle(double r) {
  constexpr double kTwoPi = 6.28318530717958647692;
  if (!std::isfinite(r))
    return 0.0;
  r = std::fmod(r, kTwoPi);
  return r < 0.0 ? r + kTwoPi : r;
}

/// The unit direction of a linear dimension's line at angle \p r, exact at the four cardinal angles
/// (cos(pi/2) is 6e-17, not 0): a horizontal or vertical dimension measures exactly its X or Y span,
/// and a zero span stays zero at any coordinate size.
inline void CadDimLinearAxis(double r, double* ux, double* uy) {
  constexpr double kHalfPi = 1.57079632679489661923;
  const double q = r / kHalfPi;
  const double k = std::round(q);
  if (std::fabs(q - k) < 1.e-12) {
    switch ((static_cast<long long>(k) % 4 + 4) % 4) {
    case 0: *ux = 1.0; *uy = 0.0; return;
    case 1: *ux = 0.0; *uy = 1.0; return;
    case 2: *ux = -1.0; *uy = 0.0; return;
    default: *ux = 0.0; *uy = -1.0; return;
    }
  }
  *ux = std::cos(r);
  *uy = std::sin(r);
}

template <typename FrameScalar>
inline bool CadDimLinearGeometry(const CadAnnotation& a, FrameScalar* sx1, FrameScalar* sy1, FrameScalar* sx2, FrameScalar* sy2, FrameScalar* tx,
                                 FrameScalar* ty, FrameScalar* nx, FrameScalar* ny, double* measLen) {
  if (!sx1 || !sy1 || !sx2 || !sy2 || !tx || !ty || !nx || !ny || !measLen)
    return false;
  if (a.kind != CadAnnotation::Kind::DimLinear)
    return false;
  // AutoCAD's rotated linear dimension (DIMENSION group 50): the dimension line runs along
  // u = (cos r, sin r), offset along n = (-sin r, cos r) from the chord midpoint, and measures the
  // extension points' span projected onto u. r = 0 is horizontal, pi/2 vertical.
  const double x1 = a.dimExt1X, y1 = a.dimExt1Y, x2 = a.dimExt2X, y2 = a.dimExt2Y;  // issue #1668
  double ux = 1.0, uy = 0.0;
  CadDimLinearAxis(a.dimLinearRotationRad, &ux, &uy);
  const double nX = -uy, nY = ux;
  const double along = (x2 - x1) * ux + (y2 - y1) * uy;
  const double span = std::fabs(along);
  if (!(span >= 1.e-8) || !std::isfinite(span) || !std::isfinite(a.dimSignedOffset))
    return false;
  const double cmx = 0.5 * (x1 + x2), cmy = 0.5 * (y1 + y2);
  const double lx = cmx + nX * a.dimSignedOffset, ly = cmy + nY * a.dimSignedOffset;  // on the dimension line
  const double t1 = (x1 - cmx) * ux + (y1 - cmy) * uy;
  const double t2 = (x2 - cmx) * ux + (y2 - cmy) * uy;
  *sx1 = static_cast<FrameScalar>(lx + ux * t1);
  *sy1 = static_cast<FrameScalar>(ly + uy * t1);
  *sx2 = static_cast<FrameScalar>(lx + ux * t2);
  *sy2 = static_cast<FrameScalar>(ly + uy * t2);
  const double sgn = along >= 0.0 ? 1.0 : -1.0;
  *tx = static_cast<FrameScalar>(ux * sgn);
  *ty = static_cast<FrameScalar>(uy * sgn);
  *nx = static_cast<FrameScalar>(nX);
  *ny = static_cast<FrameScalar>(nY);
  *measLen = span;
  return true;
}

inline bool CadDimLinearGeometry(const CadAnnotation& a, float* sx1, float* sy1, float* sx2, float* sy2, float* tx,
                                 float* ty, float* nx, float* ny, float* measLen) {
  double span = 0.0;
  if (!measLen || !CadDimLinearGeometry(a, sx1, sy1, sx2, sy2, tx, ty, nx, ny, &span))
    return false;
  *measLen = static_cast<float>(span);
  return true;
}

inline bool CadDimAnyGeometry(const CadAnnotation& a, float* sx1, float* sy1, float* sx2, float* sy2, float* tx,
                              float* ty, float* nx, float* ny, double* measLen) {
  if (a.kind == CadAnnotation::Kind::DimAligned)
    return CadDimAlignedGeometry(a, sx1, sy1, sx2, sy2, tx, ty, nx, ny, measLen);
  if (a.kind == CadAnnotation::Kind::DimLinear)
    return CadDimLinearGeometry(a, sx1, sy1, sx2, sy2, tx, ty, nx, ny, measLen);
  return false;
}

inline bool CadDimAnyGeometry(const CadAnnotation& a, float* sx1, float* sy1, float* sx2, float* sy2, float* tx,
                              float* ty, float* nx, float* ny, float* measLen) {
  double len = 0.0;
  if (!measLen || !CadDimAnyGeometry(a, sx1, sy1, sx2, sy2, tx, ty, nx, ny, &len))
    return false;
  *measLen = static_cast<float>(len);
  return true;
}

template <typename FrameScalar>
inline bool CadDimAngularComputeFrame(const CadAnnotation& a, FrameScalar* a1Out, FrameScalar* a2Out,
                                      FrameScalar* sweepOut, FrameScalar* bisx, FrameScalar* bisy,
                                      double* thetaInterior) {
  if (!a1Out || !a2Out || !sweepOut || !bisx || !bisy || !thetaInterior)
    return false;
  if (a.kind != CadAnnotation::Kind::DimAngular)
    return false;
  // Double throughout (issue #1668): the ray directions are differences of points thousands of feet
  // from the origin; in float those differences carried a minute of arc of error.
  const double vx = a.dimAngVertexX, vy = a.dimAngVertexY;
  const double u1x = a.dimExt1X - vx, u1y = a.dimExt1Y - vy;
  const double u2x = a.dimExt2X - vx, u2y = a.dimExt2Y - vy;
  const double l1 = std::hypot(u1x, u1y);
  const double l2 = std::hypot(u2x, u2y);
  if (l1 < 1.e-8 || l2 < 1.e-8)
    return false;
  const double n1x = u1x / l1, n1y = u1y / l1;
  const double n2x = u2x / l2, n2y = u2y / l2;
  const double dot = n1x * n2x + n1y * n2y;
  const double cross = n1x * n2y - n1y * n2x;
  const double a1 = std::atan2(n1y, n1x);
  const double a2 = std::atan2(n2y, n2x);
  const double sweep = CadAngNormalizeMinusPiToPi(a2 - a1);
  // atan2 rather than acos: acos loses precision near 0 and 180 degrees.
  const double theta = std::atan2(std::fabs(cross), dot);
  double bx = n1x + n2x;
  double by = n1y + n2y;
  const double bl = std::hypot(bx, by);
  if (bl > 1.e-6) {
    bx /= bl;
    by /= bl;
  } else {
    bx = -n1y;
    by = n1x;
  }
  const double mid = a1 + 0.5 * sweep;
  if (bx * std::cos(mid) + by * std::sin(mid) < 0.0) {
    bx = -bx;
    by = -by;
  }
  *a1Out = static_cast<FrameScalar>(a1);
  *a2Out = static_cast<FrameScalar>(a2);
  *sweepOut = static_cast<FrameScalar>(sweep);
  *bisx = static_cast<FrameScalar>(bx);
  *bisy = static_cast<FrameScalar>(by);
  *thetaInterior = theta;
  return theta > 1.e-7;
}

inline bool CadDimAngularComputeFrame(const CadAnnotation& a, float* a1Out, float* a2Out, float* sweepOut, float* bisx,
                                      float* bisy, float* thetaInterior) {
  double theta = 0.0;
  if (!thetaInterior || !CadDimAngularComputeFrame(a, a1Out, a2Out, sweepOut, bisx, bisy, &theta))
    return false;
  *thetaInterior = static_cast<float>(theta);
  return true;
}
