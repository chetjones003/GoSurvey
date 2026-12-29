#pragma once

// A drawing with a made-up scan, and what a user does to take a shape from it (issue #1953).

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "PointCloud/ScanDrawing.hpp"

struct ShapeDrawing : ScanDrawing {
  std::vector<double> scanned;
  ShapeDrawing(const char* name, const std::vector<double>& xyz) : ScanDrawing(name, points(xyz)), scanned(xyz) {
    // Zoomed in: 20 ft of the drawing on 1000 pixels.
    st.viewportLastSurveyLayoutHeightPx = 1000.0f;
    st.viewportLastSurveyLayoutOrthoHalfH = 10.0f;
  }

  /// Clicks the scan point nearest \p to, seen from \p from, which is a direction.
  void click(const ray3d::Vec3& to, const ray3d::Vec3& from = {0.0, -1.0, 0.5}) {
    ray3d::Vec3 at;
    double best = 1e300;
    for (std::size_t i = 0; i < scanned.size(); i += 3)
      if (const double d = ray3d::Length(ray3d::Sub({scanned[i], scanned[i + 1], scanned[i + 2]}, to)); d < best)
        best = d, at = {scanned[i], scanned[i + 1], scanned[i + 2]};
    const ray3d::Vec3 back = ray3d::Normalize(from);
    const ray3d::Ray ray{ray3d::Add(at, ray3d::Scale(back, 50.0)), ray3d::Scale(back, -1.0)};
    SubmitViewportPick(st, at.x, at.y, log, false, false, &ray);
  }
  void wait() {
    for (int i = 0; i < 12000 && st.pointCloudShapeAsync; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      TickScanShape(st, log);
    }
    REQUIRE_FALSE(st.pointCloudShapeAsync);
  }
  void find(const ray3d::Vec3& to, const ray3d::Vec3& from = {0.0, -1.0, 0.5}) {
    click(to, from);
    REQUIRE(st.pointCloudShapeAsync);
    wait();
    INFO(log.back());
    REQUIRE(ScanShapeInReview(st));
  }
  std::string row(const std::string& what) const {
    for (const ScanShapeReview::Row& r : ScanShapeInReview(st)->report)
      if (r.what == what)
        return r.found;
    return {};
  }
  std::string option(const std::string& word) const {
    for (const ScanShapeOption& o : ScanShapeOptions(st))
      if (o.word == word)
        return o.value;
    return {};
  }

 private:
  static pointcloud::PointSet points(const std::vector<double>& xyz) {
    pointcloud::PointSet p;
    p.xyz = xyz;
    p.intensity.assign(xyz.size() / 3, 1.0f);
    return p;
  }
};
