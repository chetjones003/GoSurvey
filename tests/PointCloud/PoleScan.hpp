#pragma once

// A made-up scan of poles, trees and signs (issue #1953).

#include "PointCloud/ShapeScan.hpp"

#include <algorithm>

struct PoleScan : ShapeScan {
  /// The side of a shaft from \p from to \p to, seen \p seen radians each way from the south.
  void shaft(const ray3d::Vec3& from, const ray3d::Vec3& to, double r0, double r1, double seen, double step) {
    const ray3d::Vec3 along = ray3d::Sub(to, from), w = ray3d::Normalize(along);
    const ray3d::Vec3 south{0.0, -1.0, 0.0}, u = ray3d::Normalize(ray3d::Sub(south, ray3d::Scale(w, ray3d::Dot(south, w)))), v = ray3d::Cross(w, u);
    const double length = ray3d::Length(along);
    std::uniform_real_distribution<double> jitter(-0.3 * step, 0.3 * step);
    for (double t = 0.5 * step; t < length; t += step) {
      const double r = r0 + (r1 - r0) * t / length;
      for (double a = -seen; a < std::min(seen, 3.1416); a += step / r) {
        const double b = a + jitter(rng) / r, q = r + noise(rng);
        add(ray3d::Add(ray3d::Add(from, ray3d::Scale(w, t + jitter(rng))), ray3d::Scale(ray3d::Add(ray3d::Scale(u, std::cos(b)), ray3d::Scale(v, std::sin(b))), q)));
      }
    }
  }
  /// Points all over the inside of a ball \p wide in plan and \p high up and down from its middle.
  void leaves(const ray3d::Vec3& middle, double wide, double high, int count) {
    std::uniform_real_distribution<double> any(-1.0, 1.0);
    while (count > 0) {
      const ray3d::Vec3 p{any(rng), any(rng), any(rng)};
      if (ray3d::Length(p) > 1.0)
        continue;
      add({middle.x + wide * p.x, middle.y + wide * p.y, middle.z + high * p.z});
      --count;
    }
  }
};
