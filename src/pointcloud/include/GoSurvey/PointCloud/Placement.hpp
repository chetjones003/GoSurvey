#pragma once

// Where a point cloud's cache coordinates sit in the drawing (issue #1700).
//
// AutoCAD stores a point cloud attachment (POINTCLOUDEX) as an origin (group 12) and three axes
// (groups 210, 211, 212) whose length is the cloud's scale. MOVE, ROTATE, ROTATE3D and SCALE change
// only that placement: the scan itself, here the `.gscloud` cache and its octree, never moves. A
// point p in cache coordinates is at  origin + p.x * xAxis + p.y * yAxis + p.z * zAxis  in the
// drawing's local coordinates. A new cloud's placement is the identity, so its cache coordinates
// ARE drawing coordinates, as every cloud was before the placement existed.

#include <cmath>
#include <cstddef>
#include <vector>

namespace pointcloud {

struct Placement {
  double origin[3] = {0.0, 0.0, 0.0};
  double xAxis[3] = {1.0, 0.0, 0.0};
  double yAxis[3] = {0.0, 1.0, 0.0};
  double zAxis[3] = {0.0, 0.0, 1.0};

  friend bool operator==(const Placement& a, const Placement& b) {
    for (int i = 0; i < 3; ++i)
      if (a.origin[i] != b.origin[i] || a.xAxis[i] != b.xAxis[i] || a.yAxis[i] != b.yAxis[i] || a.zAxis[i] != b.zAxis[i])
        return false;
    return true;
  }

  [[nodiscard]] bool isIdentity() const {
    return origin[0] == 0.0 && origin[1] == 0.0 && origin[2] == 0.0 && xAxis[0] == 1.0 && xAxis[1] == 0.0 &&
           xAxis[2] == 0.0 && yAxis[0] == 0.0 && yAxis[1] == 1.0 && yAxis[2] == 0.0 && zAxis[0] == 0.0 &&
           zAxis[1] == 0.0 && zAxis[2] == 1.0;
  }

  /// The cloud's scale: the length of its X axis (all three are equal for a placement made by the
  /// transforms AutoCAD applies).
  [[nodiscard]] double scale() const { return std::sqrt(xAxis[0] * xAxis[0] + xAxis[1] * xAxis[1] + xAxis[2] * xAxis[2]); }

  /// True when the axes are finite, of one non-zero length and square to each other (within a
  /// relative \p tol): what every transform AutoCAD applies to a point cloud produces, and what
  /// \ref toCache assumes.
  [[nodiscard]] bool isSimilarity(double tol = 1e-6) const {
    const double* axes[3] = {xAxis, yAxis, zAxis};
    for (const double* a : axes)
      for (int i = 0; i < 3; ++i)
        if (!std::isfinite(a[i]))
          return false;
    for (int i = 0; i < 3; ++i)
      if (!std::isfinite(origin[i]))
        return false;
    const auto dot = [](const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const double s2 = dot(xAxis, xAxis);
    // Every product must itself be finite: finite components can still square past the largest
    // double, and an infinite length would compare equal to itself and pass.
    const double terms[6] = {s2, dot(yAxis, yAxis), dot(zAxis, zAxis),
                             dot(xAxis, yAxis), dot(xAxis, zAxis), dot(yAxis, zAxis)};
    for (double t : terms)
      if (!std::isfinite(t))
        return false;
    if (!(s2 > 0.0))
      return false;
    return std::fabs(terms[1] - s2) <= tol * s2 && std::fabs(terms[2] - s2) <= tol * s2 &&
           std::fabs(terms[3]) <= tol * s2 && std::fabs(terms[4]) <= tol * s2 && std::fabs(terms[5]) <= tol * s2;
  }

  /// The drawing Z range of a cache-coordinate box (its 8 corners placed). Conservative for a
  /// turned box, and exact for the identity.
  void boxZRangeInDrawing(double minX, double minY, double minZ, double maxX, double maxY, double maxZ,
                          double* outMinZ, double* outMaxZ) const {
    double lo = 0.0, hi = 0.0;
    for (int k = 0; k < 8; ++k) {
      double q[3];
      toDrawing((k & 1) ? maxX : minX, (k & 2) ? maxY : minY, (k & 4) ? maxZ : minZ, q);
      lo = k == 0 ? q[2] : (q[2] < lo ? q[2] : lo);
      hi = k == 0 ? q[2] : (q[2] > hi ? q[2] : hi);
    }
    *outMinZ = lo;
    *outMaxZ = hi;
  }

  /// Cache coordinates to drawing (local) coordinates.
  void toDrawing(double x, double y, double z, double* out) const {
    for (int i = 0; i < 3; ++i)
      out[i] = origin[i] + x * xAxis[i] + y * yAxis[i] + z * zAxis[i];
  }

  /// A direction in cache coordinates to drawing coordinates (scaled with the cloud).
  void directionToDrawing(double x, double y, double z, double* out) const {
    for (int i = 0; i < 3; ++i)
      out[i] = x * xAxis[i] + y * yAxis[i] + z * zAxis[i];
  }

  /// Drawing coordinates to cache coordinates. The axes are square to each other with one length,
  /// so the inverse is the transpose over the length squared. False for a degenerate placement.
  bool toCache(double x, double y, double z, double* out) const {
    return directionToCache(x - origin[0], y - origin[1], z - origin[2], out);
  }

  /// A drawing direction to cache coordinates (lengths divide by the scale).
  bool directionToCache(double x, double y, double z, double* out) const {
    const double s2 = xAxis[0] * xAxis[0] + xAxis[1] * xAxis[1] + xAxis[2] * xAxis[2];
    if (!(s2 > 0.0) || !std::isfinite(s2))
      return false;
    out[0] = (x * xAxis[0] + y * xAxis[1] + z * xAxis[2]) / s2;
    out[1] = (x * yAxis[0] + y * yAxis[1] + z * yAxis[2]) / s2;
    out[2] = (x * zAxis[0] + y * zAxis[1] + z * zAxis[2]) / s2;
    return true;
  }

  /// Maps interleaved x,y,z cache points to drawing coordinates in place. A no-op for the identity,
  /// so an untransformed cloud's points are untouched bit for bit.
  void mapToDrawing(std::vector<double>& xyz) const {
    if (isIdentity())
      return;
    for (std::size_t i = 0; i + 2 < xyz.size(); i += 3) {
      double q[3];
      toDrawing(xyz[i], xyz[i + 1], xyz[i + 2], q);
      xyz[i] = q[0];
      xyz[i + 1] = q[1];
      xyz[i + 2] = q[2];
    }
  }
};

}  // namespace pointcloud
