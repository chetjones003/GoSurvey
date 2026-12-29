#pragma once

#include <GoSurvey/Survey/FieldToFinish.hpp>
#include "FieldArcFit.hpp"

#include <vector>

namespace GoSurvey::Survey::f2f::detail {

/// Tolerances for least-squares building squaring (issue #1865).
struct BuildingSquareLimits {
  double angleToleranceDeg = 5.0;  ///< Corners within this many degrees of 90° are candidates to square.
  double maxCornerMove = 0.50;     ///< Maximum plan distance a vertex may move (drawing units).
  double flagBandDeg = 15.0;       ///< Corners between angleToleranceDeg and flagBandDeg off 90° are flagged.
};

/// Fits near-90° corners of a building string to exact 90° by global orthogonal least squares.
///
/// \p pts holds the plan XY coordinates of each vertex in string order. When \p applyToPoints is true and
/// squaring succeeds on at least one corner, \p pts is updated in place; when false (user chose "Keep as
/// surveyed"), \p pts is left untouched while the returned report still describes what squaring would do.
/// Edges marked non-zero in \p blockedEdges (e.g. PC..PT arcs) are never constrained.
[[nodiscard]] SquaredBuildingReport SquareBuildingCorners(std::vector<PlanPoint>& pts,
                                                          const std::vector<int>& pointIds, bool closed,
                                                          const std::vector<char>& blockedEdges,
                                                          const BuildingSquareLimits& limits,
                                                          bool applyToPoints = true);

}  // namespace GoSurvey::Survey::f2f::detail
