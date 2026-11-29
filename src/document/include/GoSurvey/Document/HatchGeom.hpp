#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

// CadFilledRegion comes in through cadblock.hpp, as for the rest of Document (ADR-0010).
#include <GoSurvey/Document/cadblock.hpp>
#include <GoSurvey/Math/ucs.hpp>

// Pure geometry helpers for filled regions (solid hatches), dependency-free so the command layer
// (CadCommands.cpp) and the unit tests can both use them without linking the GUI (REQ-042, ADR-016).
// They operate only on CadFilledRegion's local-coordinate loop data — loop 0 is the outer boundary,
// any further loops are holes (islands), matching ADR-011's storage.

namespace hatchgeom {

/// True for a hatch in plan (normal +Z): the case every hatch was before issue #1700.
inline bool IsFlat(const CadFilledRegion& fr) { return IsFlatNormal(fr.nx, fr.ny, fr.nz); }

/// AutoCAD's OCS for the hatch (issue #1700): the Arbitrary Axis Algorithm axes for its normal,
/// placed at its elevation along the normal (taken from its first vertex). Pattern lines are laid
/// out in this frame's X/Y, and \ref CadFilledRegion::patternAngleDeg is measured from its X axis.
inline bool Ocs(const CadFilledRegion& fr, ucs::Ucs* out) {
  const ray3d::Vec3 n{static_cast<double>(fr.nx), static_cast<double>(fr.ny), static_cast<double>(fr.nz)};
  ucs::Ucs u;
  if (!out || !ucs::FromNormal({0.0, 0.0, 0.0}, n, &u))
    return false;
  const double elev = fr.vertsXyz.size() >= 3
                          ? ray3d::Dot({fr.vertsXyz[0], fr.vertsXyz[1], fr.vertsXyz[2]}, u.zAxis)
                          : 0.0;
  u.origin = ray3d::Scale(u.zAxis, elev);
  *out = u;
  return true;
}

/// AutoCAD keeps a pattern angle in (-180, 180] (oracle: ROTATE 185 stores -160).
inline double WrapPatternAngleDeg(double deg) {
  double a = std::remainder(deg, 360.0);
  if (a <= -180.0)
    a += 360.0;
  return a;
}

/// The float a pattern angle is stored as, in (-180, 180] after the narrowing too (a value just
/// above -180 rounds to -180.f, which AutoCAD writes as 180).
inline float StoredPatternAngleDeg(double deg) {
  const float f = static_cast<float>(WrapPatternAngleDeg(deg));
  return f <= -180.f ? 180.f : f;
}

/// The pattern direction of \p fr in world: its angle measured from its OCS X axis (plan X when flat).
inline ray3d::Vec3 PatternDirection(const CadFilledRegion& fr) {
  const double a = static_cast<double>(fr.patternAngleDeg) * 3.14159265358979323846 / 180.0;
  ucs::Ucs u;
  if (!IsFlat(fr) && Ocs(fr, &u))
    return ray3d::Add(ray3d::Scale(u.xAxis, std::cos(a)), ray3d::Scale(u.yAxis, std::sin(a)));
  return {std::cos(a), std::sin(a), 0.0};
}

/// The plane of the outer loop by Newell's method, oriented so Z (or else Y, or else X) is not
/// negative. False when the loop has no area, or when any vertex of any loop (holes included) is
/// off that plane (a draped boundary has no plane). Used to recover the plane of a hatch saved before it had a
/// normal (issue #1700).
inline bool BoundaryPlaneNormal(const CadFilledRegion& fr, ray3d::Vec3* out) {
  if (fr.loopStart.empty() || !out)
    return false;
  const int begin = fr.loopStart[0];
  const int cnt = fr.loopCount(0);
  if (begin < 0 || cnt < 3 || static_cast<std::size_t>(begin + cnt) * 3 > fr.vertsXyz.size())
    return false;
  ray3d::Vec3 n{0.0, 0.0, 0.0};
  for (int i = 0; i < cnt; ++i) {
    const std::size_t a = static_cast<std::size_t>(begin + i) * 3;
    const std::size_t b = static_cast<std::size_t>(begin + (i + 1) % cnt) * 3;
    const double ax = fr.vertsXyz[a], ay = fr.vertsXyz[a + 1], az = fr.vertsXyz[a + 2];
    const double bx = fr.vertsXyz[b], by = fr.vertsXyz[b + 1], bz = fr.vertsXyz[b + 2];
    n.x += (ay - by) * (az + bz);
    n.y += (az - bz) * (ax + bx);
    n.z += (ax - bx) * (ay + by);
  }
  const double len = ray3d::Length(n);
  if (!(len > 1e-12) || !std::isfinite(len))
    return false;
  n = ray3d::Scale(n, 1.0 / len);
  const std::size_t a0 = static_cast<std::size_t>(begin) * 3;
  const double d0 = n.x * fr.vertsXyz[a0] + n.y * fr.vertsXyz[a0 + 1] + n.z * fr.vertsXyz[a0 + 2];
  const std::size_t nv = fr.vertsXyz.size() / 3;  // every loop: holes lie in the same plane
  double span = 0.0;  // the region's size, for a relative planarity tolerance
  for (std::size_t i = 0; i < nv; ++i)
    span = std::max(span, std::fabs(fr.vertsXyz[i * 3] - fr.vertsXyz[a0]) + std::fabs(fr.vertsXyz[i * 3 + 1] - fr.vertsXyz[a0 + 1]) +
                              std::fabs(fr.vertsXyz[i * 3 + 2] - fr.vertsXyz[a0 + 2]));
  for (std::size_t i = 0; i < nv; ++i) {
    const double d = n.x * fr.vertsXyz[i * 3] + n.y * fr.vertsXyz[i * 3 + 1] + n.z * fr.vertsXyz[i * 3 + 2];
    if (std::fabs(d - d0) > 1e-6 * std::max(span, 1.0))
      return false;
  }
  const bool flip = n.z < -1e-12 || (std::fabs(n.z) <= 1e-12 && (n.y < -1e-12 || (std::fabs(n.y) <= 1e-12 && n.x < 0.0)));
  *out = flip ? ray3d::Scale(n, -1.0) : n;
  return true;
}

/// Ray-cast point-in-polygon over a single loop \p loop of \p fr (local coordinates).
inline bool PointInLoop(const CadFilledRegion& fr, std::size_t loop, double x, double y) {
  if (loop >= fr.loopStart.size())
    return false;
  const int begin = fr.loopStart[loop];
  const int cnt = fr.loopCount(loop);
  if (cnt < 3)
    return false;
  bool in = false;
  for (int i = 0, j = cnt - 1; i < cnt; j = i++) {
    const double xi = fr.vertsXyz[static_cast<std::size_t>(begin + i) * 3];
    const double yi = fr.vertsXyz[static_cast<std::size_t>(begin + i) * 3 + 1];
    const double xj = fr.vertsXyz[static_cast<std::size_t>(begin + j) * 3];
    const double yj = fr.vertsXyz[static_cast<std::size_t>(begin + j) * 3 + 1];
    if (((yi > y) != (yj > y)) && (x < (xj - xi) * (y - yi) / (yj - yi) + xi))
      in = !in;
  }
  return in;
}

/// True when (x,y) is inside the outer loop (0) and outside every hole loop.
inline bool ContainsPoint(const CadFilledRegion& fr, double x, double y) {
  if (fr.loopStart.empty())
    return false;
  if (!PointInLoop(fr, 0, x, y))
    return false;
  for (std::size_t k = 1; k < fr.loopStart.size(); ++k)
    if (PointInLoop(fr, k, x, y))
      return false;  // inside a hole
  return true;
}

/// Absolute area of the outer loop — used to prefer the smallest enclosing fill when fills overlap.
inline double OuterAreaAbs(const CadFilledRegion& fr) {
  if (fr.loopStart.empty())
    return 0.0;
  const int begin = fr.loopStart[0];
  const int cnt = fr.loopCount(0);
  if (cnt < 3)
    return 0.0;
  double a = 0.0;
  for (int i = 0, j = cnt - 1; i < cnt; j = i++) {
    const double xi = fr.vertsXyz[static_cast<std::size_t>(begin + i) * 3];
    const double yi = fr.vertsXyz[static_cast<std::size_t>(begin + i) * 3 + 1];
    const double xj = fr.vertsXyz[static_cast<std::size_t>(begin + j) * 3];
    const double yj = fr.vertsXyz[static_cast<std::size_t>(begin + j) * 3 + 1];
    a += xj * yi - xi * yj;
  }
  return std::fabs(a) * 0.5;
}

/// Outer-loop axis-aligned bounds. Returns false (and leaves outputs untouched) for a degenerate region.
inline bool OuterBounds(const CadFilledRegion& fr, float* mnX, float* mnY, float* mxX, float* mxY) {
  if (fr.loopStart.empty())
    return false;
  const int begin = fr.loopStart[0];
  const int cnt = fr.loopCount(0);
  if (cnt < 3)
    return false;
  float lmnX = 1e30f, lmxX = -1e30f, lmnY = 1e30f, lmxY = -1e30f;
  for (int v = 0; v < cnt; ++v) {
    const float x = fr.vertsXyz[static_cast<std::size_t>(begin + v) * 3];
    const float y = fr.vertsXyz[static_cast<std::size_t>(begin + v) * 3 + 1];
    lmnX = std::fmin(lmnX, x); lmxX = std::fmax(lmxX, x);
    lmnY = std::fmin(lmnY, y); lmxY = std::fmax(lmxY, y);
  }
  *mnX = lmnX; *mnY = lmnY; *mxX = lmxX; *mxY = lmxY;
  return true;
}

/// Translate every loop vertex by (dx,dy,dz). REQ-320 item 1 names "a filled region's vertices"
/// among the entity kinds a 3D translate must carry; \p dz defaults to 0 so every 2D-only caller
/// (MIRROR, ARRAY, STRETCH, and anything predating REQ-320) is unaffected.
inline void Translate(CadFilledRegion& fr, float dx, float dy, float dz = 0.f) {
  for (std::size_t v = 0; v + 2 < fr.vertsXyz.size(); v += 3) {
    fr.vertsXyz[v] += dx;
    fr.vertsXyz[v + 1] += dy;
    fr.vertsXyz[v + 2] += dz;
  }
}

}  // namespace hatchgeom
