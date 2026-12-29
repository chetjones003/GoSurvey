#pragma once

// A made-up scan of flat faces, steel, curbs and tanks, for tests of the tools that find them (issue #1953).

#include "GoSurvey/PointCloud/PointsNear.hpp"

#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <random>
#include <vector>

struct ShapeScan {
  std::vector<double> xyz;
  std::mt19937 rng{11};
  std::normal_distribution<double> noise{0.0, 0.004};

  void add(const ray3d::Vec3& p) { xyz.insert(xyz.end(), {p.x, p.y, p.z}); }
  /// Points every \p step over the parallelogram at \p corner with sides \p a and \p b, but not where \p open says.
  void sheet(const ray3d::Vec3& corner, const ray3d::Vec3& a, const ray3d::Vec3& b, double step,
             const std::function<bool(double, double)>& open = {}) {
    const double la = ray3d::Length(a), lb = ray3d::Length(b);
    const ray3d::Vec3 ua = ray3d::Normalize(a), ub = ray3d::Normalize(b), n = ray3d::Normalize(ray3d::Cross(a, b));
    std::uniform_real_distribution<double> jitter(-0.3 * step, 0.3 * step);
    for (double s = 0.5 * step; s < la; s += step)
      for (double t = 0.5 * step; t < lb; t += step) {
        const double x = s + jitter(rng), y = t + jitter(rng);
        if (!open || !open(x, y))
          add(ray3d::Add(ray3d::Add(corner, ray3d::Scale(n, noise(rng))), ray3d::Add(ray3d::Scale(ua, x), ray3d::Scale(ub, y))));
      }
  }
  /// The scan point nearest \p to.
  [[nodiscard]] ray3d::Vec3 nearest(const ray3d::Vec3& to) const {
    ray3d::Vec3 at;
    double best = 1e300;
    for (std::size_t i = 0; i < xyz.size(); i += 3)
      if (const double d = ray3d::Length(ray3d::Sub({xyz[i], xyz[i + 1], xyz[i + 2]}, to)); d < best)
        best = d, at = {xyz[i], xyz[i + 1], xyz[i + 2]};
    return at;
  }
  /// Reads the points as they are now.
  [[nodiscard]] pointcloud::PointsNear reader() const {
    constexpr double kBox = 0.25;
    std::map<std::array<int, 3>, std::vector<double>> boxes;
    const auto box = [](double v) { return static_cast<int>(std::floor(v / kBox)); };
    for (std::size_t i = 0; i < xyz.size(); i += 3) {
      std::vector<double>& in = boxes[{box(xyz[i]), box(xyz[i + 1]), box(xyz[i + 2])}];
      in.insert(in.end(), {xyz[i], xyz[i + 1], xyz[i + 2]});
    }
    return [boxes = std::move(boxes), box](const ray3d::Vec3& c, double r, std::vector<double>* out) {
      for (int x = box(c.x - r); x <= box(c.x + r); ++x)
        for (int y = box(c.y - r); y <= box(c.y + r); ++y)
          for (auto it = boxes.lower_bound({x, y, box(c.z - r)}); it != boxes.end() && it->first <= std::array<int, 3>{x, y, box(c.z + r)}; ++it)
            for (std::size_t i = 0; i < it->second.size(); i += 3)
              if (const ray3d::Vec3 p{it->second[i], it->second[i + 1], it->second[i + 2]}; ray3d::Length(ray3d::Sub(p, c)) <= r)
                out->insert(out->end(), {p.x, p.y, p.z});
      return true;
    };
  }
};
