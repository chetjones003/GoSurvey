#pragma once

/// Grading Optimization's defaults (issue #813, ADR-0017). Kept apart from gradingoptimize.hpp so a drawing's saved
/// settings can default to them without pulling in the solver.

namespace GoSurvey::Terrain {

/// The default tolerance: the target is met when the net volume is within this many cubic feet of it (0.01 yd3).
/// Callers may pass their own.
inline constexpr double kGradingOptimizationToleranceFt3 = 0.27;

/// By default, water shallower than this (0.05 ft, about 5/8 inch) is a puddle, not ponding. Callers may pass their own.
inline constexpr double kPondingMinDepthFt = 0.05;

/// Issue #1783: by default the search keeps its best answer after this many seconds.
inline constexpr double kGradingSearchSeconds = 30.0;

}  // namespace GoSurvey::Terrain
