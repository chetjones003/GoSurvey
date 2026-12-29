#pragma once

// A made-up scan of pipes, for tests of the tools that read them (issue #1953).

#include <cmath>
#include <random>
#include <utility>
#include <vector>

#include "GoSurvey/PointCloud/PipeTrace.hpp"

/// A made-up scan: points on pipes with scanner noise, seen from one side.
struct PipeScan {
  std::vector<double> xyz;
  std::mt19937 rng{7};
  std::normal_distribution<double> noise{0.0, 0.004};
  double seen = 1.75;  ///< each way round a pipe from the side the scanner is on
  ray3d::Vec3 towards{0.3, -1.0, 0.8};  ///< the scanner

  void add(const ray3d::Vec3& p) { xyz.insert(xyz.end(), {p.x, p.y, p.z}); }
  void ring(const ray3d::Vec3& c, const ray3d::Vec3& dir, double r) {
    const ray3d::Vec3 u = ray3d::Normalize(ray3d::Sub(towards, ray3d::Scale(dir, ray3d::Dot(towards, dir)))), v = ray3d::Cross(dir, u);
    for (double a = -seen; a < seen; a += 0.02 / r) {
      const double d = r + noise(rng);
      add(ray3d::Add(c, ray3d::Add(ray3d::Scale(u, d * std::cos(a)), ray3d::Scale(v, d * std::sin(a)))));
    }
  }
  /// A pipe through \p route bent to \p bend at each corner, as one is made.
  void pipe(const std::vector<ray3d::Vec3>& route, double r, double bend) {
    ray3d::Vec3 at = route.front();
    for (std::size_t i = 1; i < route.size(); ++i) {
      const ray3d::Vec3 in = ray3d::Normalize(ray3d::Sub(route[i], route[i - 1]));
      ray3d::Vec3 out;
      double turn = 0.0;
      if (i + 1 < route.size()) {
        out = ray3d::Normalize(ray3d::Sub(route[i + 1], route[i]));
        turn = std::acos(ray3d::Dot(in, out));
      }
      const double back = bend * std::tan(0.5 * turn);
      const ray3d::Vec3 end = ray3d::Sub(route[i], ray3d::Scale(in, back));
      for (double t = 0.0; t < ray3d::Length(ray3d::Sub(end, at)); t += 0.02)
        ring(ray3d::Add(at, ray3d::Scale(in, t)), in, r);
      if (turn > 0.0) {
        const ray3d::Vec3 inward = ray3d::Normalize(ray3d::Sub(out, ray3d::Scale(in, ray3d::Dot(in, out)))), centre = ray3d::Add(end, ray3d::Scale(inward, bend));
        for (double a = 0.0; a < turn; a += 0.02 / bend)
          ring(ray3d::Add(centre, ray3d::Add(ray3d::Scale(inward, -bend * std::cos(a)), ray3d::Scale(in, bend * std::sin(a)))),
               ray3d::Add(ray3d::Scale(in, std::cos(a)), ray3d::Scale(inward, std::sin(a))), r);
        at = ray3d::Add(route[i], ray3d::Scale(out, back));
      }
    }
  }
  void cut(const ray3d::Vec3& c, double radius) {
    std::vector<double> left;
    for (std::size_t i = 0; i < xyz.size(); i += 3)
      if (ray3d::Length(ray3d::Sub({xyz[i], xyz[i + 1], xyz[i + 2]}, c)) > radius)
        left.insert(left.end(), {xyz[i], xyz[i + 1], xyz[i + 2]});
    xyz = std::move(left);
  }
  /// The scan point nearest \p to.
  ray3d::Vec3 nearest(const ray3d::Vec3& to) const {
    ray3d::Vec3 at;
    double best = 1e300;
    for (std::size_t i = 0; i < xyz.size(); i += 3) {
      const ray3d::Vec3 p{xyz[i], xyz[i + 1], xyz[i + 2]};
      if (const double d = ray3d::Length(ray3d::Sub(p, to)); d < best)
        best = d, at = p;
    }
    return at;
  }
  /// From the scan point nearest \p to.
  pipetrace::Trace trace(const ray3d::Vec3& to) const {
    return pipetrace::TracePipe(nearest(to), {}, [&](const ray3d::Vec3& c, double r, std::vector<double>* out) {
      for (std::size_t i = 0; i < xyz.size(); i += 3)
        if (const double dx = xyz[i] - c.x, dy = xyz[i + 1] - c.y, dz = xyz[i + 2] - c.z; dx * dx + dy * dy + dz * dz <= r * r)
          out->insert(out->end(), {xyz[i], xyz[i + 1], xyz[i + 2]});
      return true;
    });
  }
  /// A flange or two face to face, from \p from to \p to.
  void collar(const ray3d::Vec3& from, const ray3d::Vec3& to, double pipeRadius, double radius) {
    const ray3d::Vec3 along = ray3d::Sub(to, from), dir = ray3d::Normalize(along);
    for (double t = 0.0; t <= ray3d::Length(along); t += 0.01)  // the rim
      ring(ray3d::Add(from, ray3d::Scale(dir, t)), dir, radius);
    for (const ray3d::Vec3& face : {from, to})  // and its faces
      for (double r = pipeRadius; r < radius; r += 0.015)
        ring(face, dir, r);
  }
};
