#pragma once

/// Surface coverage map: shade triangles where a TIN surface is guessing (issue #1870).
///
/// Pure and dependency-free so unit tests and commands evaluate triangle coverage, summary stats,
/// and merged poor-area boundary polylines without UI or OpenGL dependencies.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

enum class SurfaceCoverageMetric : std::uint8_t {
  MaxEdgeLength = 0,  ///< Longest 2D edge length of the triangle (drawing units).
  Circumradius = 1,   ///< Max 2D distance from any point inside the triangle to its nearest vertex.
  TriangleArea = 2,   ///< 2D plan-view triangle area (square drawing units).
  AspectRatio = 3,    ///< Dimensionless R/(2r) quality ratio (1.0 = equilateral, higher = thinner sliver).
};

enum class SurfaceCoverageTier : std::uint8_t {
  Excluded = 0,  ///< Outer-hull boundary triangle excluded when excludeOuterHull is enabled.
  Good = 1,      ///< value <= goodThreshold
  Marginal = 2,  ///< goodThreshold < value <= poorThreshold
  Poor = 3,      ///< value > poorThreshold
};

struct SurfaceCoverageSettings {
  SurfaceCoverageMetric metric = SurfaceCoverageMetric::MaxEdgeLength;
  double goodThreshold = 50.0;
  double poorThreshold = 100.0;
  bool excludeOuterHull = true;
  bool shadeGoodTriangles = true;

  bool operator==(const SurfaceCoverageSettings& o) const {
    return metric == o.metric && goodThreshold == o.goodThreshold &&
           poorThreshold == o.poorThreshold && excludeOuterHull == o.excludeOuterHull &&
           shadeGoodTriangles == o.shadeGoodTriangles;
  }
  bool operator!=(const SurfaceCoverageSettings& o) const { return !(*this == o); }
};

struct SurfaceCoverageReport {
  int totalTriangles = 0;
  int evaluatedTriangles = 0;
  int excludedHullTriangles = 0;
  int goodTriangles = 0;
  int marginalTriangles = 0;
  int poorTriangles = 0;
  int poorRegionCount = 0;

  double totalArea = 0.0;
  double evaluatedArea = 0.0;
  double goodArea = 0.0;
  double marginalArea = 0.0;
  double poorArea = 0.0;
  double goodAreaPercent = 0.0;
  double marginalAreaPercent = 0.0;
  double poorAreaPercent = 0.0;

  double worstValue = 0.0;
  double medianValue = 0.0;

  std::vector<SurfaceCoverageTier> triangleTiers;
  std::vector<double> triangleValues;
};

/// Returns unit-appropriate default Good / Poor thresholds for \p metric given \p metersPerUnit.
void DefaultSurfaceCoverageThresholds(SurfaceCoverageMetric metric, double metersPerUnit,
                                      double* outGood, double* outPoor);

/// Evaluates triangle coverage metrics, outer-hull exclusion, tier counts, areas, and percentages.
[[nodiscard]] SurfaceCoverageReport EvaluateSurfaceCoverage(
    const std::vector<double>& vertsXyz,
    const std::vector<std::uint32_t>& indices,
    const SurfaceCoverageSettings& settings);

/// Merges contiguous Poor triangles into closed 3D boundary rings suitable for CAD polyline export.
[[nodiscard]] std::vector<std::vector<std::array<double, 3>>> ExtractSurfaceCoveragePoorBoundaries(
    const std::vector<double>& vertsXyz,
    const std::vector<std::uint32_t>& indices,
    const SurfaceCoverageReport& report);

/// Human-readable name for \p metric (e.g. "Max Edge Length").
[[nodiscard]] const char* SurfaceCoverageMetricLabel(SurfaceCoverageMetric metric);
