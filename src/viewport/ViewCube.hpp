#pragma once
// REQ-059: the ViewCube's geometry, hit-testing and click targets. Pure and header-only (Camera math
// only, no Qt, no GL) so the whole widget can be unit-tested without a window; the Qt viewport only
// paints what BuildScene returns and forwards presses to HitTest / TargetFor.
#include <GoSurvey/Renderer/Camera.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace viewcube {

inline constexpr float kSizePx = 148.f;  ///< Edge of the widget's square.
inline constexpr float kPadPx = 10.f;    ///< Gap to the viewport's top and right edges.
/// Elevation of the SW isometric home view, atan(1/sqrt(2)): all three axes foreshorten equally.
inline constexpr float kIsometricElevationDeg = 35.26438968f;
inline constexpr float kHomeAzimuthDeg = 45.f;

struct Point {
  double x = 0.0, y = 0.0;
};

/// One cube face and the camera orientation that looks squarely at it (+X east, +Y north, +Z up).
/// Camera azimuth places the eye at (-sin az, -cos az): az 0 is south (FRONT), 90 is west (LEFT, eye
/// on the -X side), 180 is north (BACK), 270 is east (RIGHT). Matches ucs::OrthographicPresets.
struct Face {
  double nx, ny, nz;
  const char* label;
  float azimuthDeg, elevationDeg;
};

inline constexpr Face kFaces[6] = {
    {0.0, 0.0, 1.0, "TOP", 0.0, 90.0},     {0.0, 0.0, -1.0, "BOTTOM", 0.0, -90.0},
    {0.0, -1.0, 0.0, "FRONT", 0.0, 0.0},   {0.0, 1.0, 0.0, "BACK", 180.0, 0.0},
    {-1.0, 0.0, 0.0, "LEFT", 90.0, 0.0},   {1.0, 0.0, 0.0, "RIGHT", 270.0, 0.0},
};

// The two rotation arrows are concentric with the compass ring: separate arcs mirrored about
// kArrowMidDeg in the upper right. Bearings are math-oriented (counter-clockwise from screen right).
inline constexpr double kArrowMidDeg = 42.0;
inline constexpr double kArrowGapDeg = 9.0;   ///< Half the gap between the two arcs.
inline constexpr double kArrowSpanDeg = 30.0; ///< Angular length of one arc, head included.
inline constexpr double kArrowRingScale = 1.22;
inline constexpr double kArrowHitPadDeg = 6.0;

struct QuadFace {
  int face = 0;  ///< Index into kFaces.
  Point pts[4];
  double depth = 0.0;
  bool visible = false;   ///< Faces away from the camera are not drawn.
  bool labelled = false;  ///< Facing enough to carry its label (not a grazing sliver).
  Point labelAt;
  double labelMaxWidth = 0.0;  ///< Label must be shrunk to fit this many pixels, never omitted.
};

struct CompassLabel {
  const char* text = "";
  Point at;
  bool shown = false;  ///< False when two bearings collapse onto one spot (edge-on views).
  bool behind = false; ///< On the far side of the cube: painted before the faces so the cube hides it.
};

struct AxisNode {
  int face = 0;         ///< Index into kFaces.
  Point at;             ///< Projected screen centre of the orbital node.
  double depth = 0.0;    ///< Positive = closer to eye.
  double nz = 0.0;       ///< World Z component of this axis (+1 top, -1 bottom, 0 horizontal).
  bool positive = false;
};

struct Scene {
  double originX = 0.f, originY = 0.f, sizePx = kSizePx;
  Point center;
  double ringRadius = 0.0, gimbalRadius = 0.0, bezelRadius = 0.0, arrowRadius = 0.0, arrowBand = 0.0;
  Point home, turnCcw, turnCw;
  double homeRadius = 0.0;
  // Curved concentric lens collar wrapped around the bottom 124° arc of the gimbal: [ CCW | Home | CW ].
  double collarInnerRadius = 0.0, collarOuterRadius = 0.0;
  static constexpr double kCollarStartDeg = 208.0;
  static constexpr double kCollarSplit1Deg = 249.0;
  static constexpr double kCollarSplit2Deg = 291.0;
  static constexpr double kCollarEndDeg = 332.0;
  static constexpr int kRingSegments = 48;
  Point ring[kRingSegments];   ///< Compass ring, tilted with the camera.
  QuadFace quads[6];           ///< Sorted far to near, so painting in order is correct.
  AxisNode nodes[6];           ///< 6 orbital axis nodes sorted far to near (shared by Paint & HitTest).
  CompassLabel compass[4];
  double ucsAzimuthOffsetDeg = 0.0;
  float cameraAzimuthDeg = 0.f, cameraElevationDeg = 90.f;
};

/// Top-left corner of the widget in a viewport \p viewportWidthPx wide.
[[nodiscard]] inline Point OriginFor(double viewportWidthPx) { return {viewportWidthPx - kSizePx - kPadPx, kPadPx}; }

[[nodiscard]] inline bool Contains(const Scene& s, double x, double y) {
  return x >= s.originX && x <= s.originX + s.sizePx && y >= s.originY && y <= s.originY + s.sizePx;
}

namespace detail {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kDeg = kPi / 180.0;

inline void FaceCorners(const Face& f, double out[4][3]) {
  const bool vertical = std::fabs(f.nz) > 0.5;
  const double ax[3] = {vertical ? 1.0 : 0.0, 0.0, vertical ? 0.0 : 1.0};
  const double ux = ax[1] * f.nz - ax[2] * f.ny, uy = ax[2] * f.nx - ax[0] * f.nz, uz = ax[0] * f.ny - ax[1] * f.nx;
  const double vx = f.ny * uz - f.nz * uy, vy = f.nz * ux - f.nx * uz, vz = f.nx * uy - f.ny * ux;
  const double signs[4][2] = {{-1.0, -1.0}, {1.0, -1.0}, {1.0, 1.0}, {-1.0, 1.0}};
  for (int i = 0; i < 4; ++i) {
    out[i][0] = f.nx + signs[i][0] * ux + signs[i][1] * vx;
    out[i][1] = f.ny + signs[i][0] * uy + signs[i][1] * vy;
    out[i][2] = f.nz + signs[i][0] * uz + signs[i][1] * vz;
  }
}

inline bool PointInQuad(const Point q[4], double px, double py) {
  bool pos = false, neg = false;
  for (int i = 0; i < 4; ++i) {
    const Point& a = q[i];
    const Point& b = q[(i + 1) % 4];
    const double cross = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
    if (cross > 0.0) pos = true;
    else if (cross < 0.0) neg = true;
    if (pos && neg) return false;
  }
  return true;
}

inline float WrapDeg(double deg) {
  while (deg < 0.0) deg += 360.0;
  while (deg >= 360.0) deg -= 360.0;
  return static_cast<float>(deg);
}

}  // namespace detail

/// Lay the widget out for \p cam. \p ucsAzimuthOffsetDeg is CadUcsViewAzimuthOffsetDeg: the compass
/// letters and the square-up arrows are relative to the active coordinate system, not the world.
[[nodiscard]] inline Scene BuildScene(const Camera& cam, double originX, double originY, double ucsAzimuthOffsetDeg = 0.0,
                                      float sizePx = kSizePx) {
  using namespace detail;
  Scene s;
  s.originX = originX; s.originY = originY; s.sizePx = sizePx;
  s.ucsAzimuthOffsetDeg = ucsAzimuthOffsetDeg;
  s.cameraAzimuthDeg = cam.azimuthDeg; s.cameraElevationDeg = cam.elevationDeg;
  const double cx = originX + sizePx * 0.5f;
  const double cy = originY + sizePx * 0.45f;
  s.center = {cx, cy};
  s.ringRadius = sizePx * 0.315f;
  s.gimbalRadius = std::max(24.0, s.ringRadius * 0.68);
  s.bezelRadius = s.ringRadius * 1.04;
  s.collarInnerRadius = s.bezelRadius;
  s.collarOuterRadius = s.collarInnerRadius + 19.5;
  s.arrowRadius = (s.collarInnerRadius + s.collarOuterRadius) * 0.5;
  s.arrowBand = (s.collarOuterRadius - s.collarInnerRadius) * 0.5;
  const double cubeScale = sizePx * 0.150f;
  auto collarMidAt = [&](double deg) -> Point {
    const double rad = deg * kDeg;
    return {cx + std::cos(rad) * s.arrowRadius, cy - std::sin(rad) * s.arrowRadius};
  };
  s.turnCw = collarMidAt((Scene::kCollarStartDeg + Scene::kCollarSplit1Deg) * 0.5);
  s.home = collarMidAt((Scene::kCollarSplit1Deg + Scene::kCollarSplit2Deg) * 0.5);
  s.turnCcw = collarMidAt((Scene::kCollarSplit2Deg + Scene::kCollarEndDeg) * 0.5);
  s.homeRadius = s.arrowBand;

  float R[16];
  cam.ViewRotation(R);
  auto proj = [&](double wx, double wy, double wz, double* sx, double* sy, double* depth) {
    *sx = cx + (R[0] * wx + R[4] * wy + R[8] * wz) * cubeScale;
    *sy = cy - (R[1] * wx + R[5] * wy + R[9] * wz) * cubeScale;
    *depth = R[2] * wx + R[6] * wy + R[10] * wz;
  };

  // Compass ring: a circle on the cube's base plane, so it tilts with the view.
  const double ucsRad = ucsAzimuthOffsetDeg * kDeg;
  const double groundR = s.ringRadius / cubeScale;
  constexpr double kGroundZ = -0.92;
  for (int i = 0; i < Scene::kRingSegments; ++i) {
    const double a = ucsRad + static_cast<double>(i) / Scene::kRingSegments * 2.0 * kPi;
    double depth = 0.0;
    proj(groundR * std::sin(a), groundR * std::cos(a), kGroundZ, &s.ring[i].x, &s.ring[i].y, &depth);
  }

  QuadFace quads[6];
  for (int i = 0; i < 6; ++i) {
    const Face& f = kFaces[i];
    double corners[4][3];
    FaceCorners(f, corners);
    QuadFace& q = quads[i];
    q.face = i;
    double mnX = 1e30, mxX = -1e30;
    for (int k = 0; k < 4; ++k) {
      double depth = 0.0;
      proj(corners[k][0], corners[k][1], corners[k][2], &q.pts[k].x, &q.pts[k].y, &depth);
      q.depth += depth * 0.25;
      q.labelAt.x += q.pts[k].x * 0.25;
      q.labelAt.y += q.pts[k].y * 0.25;
      mnX = std::min(mnX, q.pts[k].x);
      mxX = std::max(mxX, q.pts[k].x);
    }
    const double facing = R[2] * f.nx + R[6] * f.ny + R[10] * f.nz;
    q.visible = facing > 0.01;
    q.labelMaxWidth = (mxX - mnX) * 0.86;
    q.labelled = q.visible && facing > 0.28 && q.labelMaxWidth > 8.0;
  }
  std::sort(quads, quads + 6, [](const QuadFace& a, const QuadFace& b) { return a.depth < b.depth; });
  std::copy(quads, quads + 6, s.quads);

  // 6 orbital axis nodes projected with the exact same view rotation, sorted far to near.
  AxisNode nodes[6];
  for (int i = 0; i < 6; ++i) {
    const Face& f = kFaces[i];
    AxisNode& n = nodes[i];
    n.face = i;
    n.nz = f.nz;
    n.positive = (f.nx + f.ny + f.nz) > 0.0;
    n.at.x = cx + (R[0] * f.nx + R[4] * f.ny + R[8] * f.nz) * s.gimbalRadius;
    n.at.y = cy - (R[1] * f.nx + R[5] * f.ny + R[9] * f.nz) * s.gimbalRadius;
    n.depth = R[2] * f.nx + R[6] * f.ny + R[10] * f.nz;
  }
  std::sort(nodes, nodes + 6, [](const AxisNode& a, const AxisNode& b) { return a.depth < b.depth; });
  std::copy(nodes, nodes + 6, s.nodes);

  // Compass letters on the ring; when two collapse onto one spot (edge-on) the nearer one wins.
  const char* const names[4] = {"N", "E", "S", "W"};
  struct Item { CompassLabel label; double depth = 0.0; } items[4];
  for (int i = 0; i < 4; ++i) {
    const double a = ucsRad + static_cast<double>(i) * 90.0 * kDeg;
    items[i].label.text = names[i];
    proj(groundR * std::sin(a), groundR * std::cos(a), kGroundZ, &items[i].label.at.x, &items[i].label.at.y,
         &items[i].depth);
    items[i].label.shown = true;
    items[i].label.behind = items[i].depth < 0.0;
  }
  std::sort(items, items + 4, [](const Item& a, const Item& b) { return a.depth > b.depth; });
  constexpr float kStackPx = 10.f;
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < i && items[i].label.shown; ++j) {
      const double dx = items[i].label.at.x - items[j].label.at.x, dy = items[i].label.at.y - items[j].label.at.y;
      if (items[j].label.shown && dx * dx + dy * dy < kStackPx * kStackPx) items[i].label.shown = false;
    }
  for (int i = 0; i < 4; ++i) s.compass[i] = items[i].label;
  return s;
}

enum class Part : std::uint8_t { None, Face, TurnCcw, TurnCw, Home };

struct Hit {
  Part part = Part::None;
  int face = -1;  ///< Index into kFaces when part == Face.
};

/// Which control sits under (\p x, \p y). Curved collar segments win over orbital nodes.
[[nodiscard]] inline Hit HitTest(const Scene& s, double px, double py) {
  const double x = px, y = py;
  if (!Contains(s, x, y)) return {};
  const double dx = x - s.center.x, dy = s.center.y - y;  // math Y-up for polar bearing
  const double dist = std::hypot(dx, dy);
  if (dist >= s.collarInnerRadius - 1.5 && dist <= s.collarOuterRadius + 2.5) {
    const double deg = detail::WrapDeg(std::atan2(dy, dx) / detail::kDeg);
    if (deg >= Scene::kCollarStartDeg && deg <= Scene::kCollarEndDeg) {
      if (deg < Scene::kCollarSplit1Deg) return {Part::TurnCw, -1};   // left button rotates scene left
      if (deg <= Scene::kCollarSplit2Deg) return {Part::Home, -1};
      return {Part::TurnCcw, -1};                                     // right button rotates scene right
    }
  }
  // Test the 6 orbital axis nodes near-to-far so clicking any visible orb hits that exact orientation.
  constexpr double kNodeHitRadius = 12.5;
  for (int i = 5; i >= 0; --i) {
    const double ndx = x - s.nodes[i].at.x, ndy = y - s.nodes[i].at.y;
    if (ndx * ndx + ndy * ndy <= kNodeHitRadius * kNodeHitRadius)
      return {Part::Face, s.nodes[i].face};
  }
  return {};
}

struct Target {
  float azimuthDeg = 0.f, elevationDeg = 90.f;
};

/// The orientation a click on \p hit asks for. False for Part::None. Home is the SW isometric view;
/// a face is its standard view; an arrow squares up with the next compass direction of the active
/// coordinate system (strictly next, so it moves even when already square) and keeps the elevation.
[[nodiscard]] inline bool TargetFor(const Hit& hit, const Camera& cam, double ucsAzimuthOffsetDeg, Target* out) {
  switch (hit.part) {
    case Part::Home:
      *out = {detail::WrapDeg(kHomeAzimuthDeg + ucsAzimuthOffsetDeg), kIsometricElevationDeg};
      return true;
    case Part::Face:
      if (hit.face < 0 || hit.face >= 6) return false;
      *out = {detail::WrapDeg(kFaces[hit.face].azimuthDeg + ucsAzimuthOffsetDeg), kFaces[hit.face].elevationDeg};
      return true;
    case Part::TurnCw:
    case Part::TurnCcw: {
      constexpr double kEps = 1e-4;
      const double q = (cam.azimuthDeg - ucsAzimuthOffsetDeg) / 90.f;
      const double snapped = hit.part == Part::TurnCw ? (std::floor(q + kEps) + 1.0) * 90.0
                                                     : (std::ceil(q - kEps) - 1.0) * 90.0;
      *out = {detail::WrapDeg(snapped + ucsAzimuthOffsetDeg), cam.elevationDeg};
      return true;
    }
    case Part::None: break;
  }
  return false;
}

}  // namespace viewcube
