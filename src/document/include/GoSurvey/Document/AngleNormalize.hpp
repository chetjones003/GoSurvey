#pragma once

/// Angle normalisation shared by dimension geometry (CadDimGeom.hpp) and the Document
/// entity-kind operations that re-derive a transformed dimension's text angle (issue #1577).

/// Normalizes an angle to [-pi, pi]. Performs at most 16 full turns.
template <class T>
inline T CadAngNormalizeMinusPiToPiT(T a) {
  constexpr T kPi = static_cast<T>(3.14159265358979323846);
  for (int n = 0; n < 16; ++n) {
    if (a > kPi)
      a -= 2 * kPi;
    else if (a < -kPi)
      a += 2 * kPi;
    else
      break;
  }
  return a;
}

inline double CadAngNormalizeMinusPiToPi(double a) { return CadAngNormalizeMinusPiToPiT(a); }
/// Makes a dimension text rotation readable (REQ-477, issue #804). For an input in [-pi, pi]
/// radians, the result is in (-pi/2, pi/2], undoing the flip caused by reversing extension points.
/// Normalization performs at most 16 full turns, so larger inputs may remain outside that range.
inline double CadDimReadableTextRotation(double a) {
  constexpr double kHalfPi = 1.57079632679489661923;
  double r = CadAngNormalizeMinusPiToPi(a);
  if (r > kHalfPi)
    r -= 2.0 * kHalfPi;
  else if (r <= -kHalfPi)
    r += 2.0 * kHalfPi;
  return r;
}
/// The text rotation along a dimension line at \p lineAngle that keeps the way \p current reads: a dimension
/// drawn in a turned UCS keeps text that reads upright there, though not in the drawing's own axes.
inline double CadDimTextRotationAlong(double lineAngle, double current) {
  constexpr double kPi = 3.14159265358979323846;
  const double r = CadDimReadableTextRotation(lineAngle);
  const bool turned = std::cos(CadDimReadableTextRotation(current) - current) < 0.0;
  return turned && std::cos(r - current) < 0.0 ? r + (r > 0.0 ? -kPi : kPi) : r;
}
