#pragma once

/// Issue #1783 / ADR-0019: the measures Grading Optimization's rules judge an answer by. Pure array functions over a
/// surface's vertices and triangles, so each can be tested alone; Commands resolves a rule to the arrays it measures.

#include <GoSurvey/Terrain/surfacequery.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace GoSurvey::Terrain {

/// How a rule fared: how far past its limit the measure is (0 when within it), and whether that is within the
/// rule's tolerance.
struct GradingRuleVerdict {
  double excess = 0.0;
  bool met = true;
};

/// \p excess is the measure past its limit (negative when inside it). Met when it is no more than \p tolerance.
[[nodiscard]] GradingRuleVerdict JudgeGradingRule(double excess, double tolerance);

/// The flattest and steepest of a TIN's triangles, in percent.
struct GradingSlopeRange {
  double flattestPct = 0.0, steepestPct = 0.0;
};

/// The slope range over \p triangles (triangle numbers into \p indices). Vertical triangles are skipped. Empty when no
/// triangle has a slope.
[[nodiscard]] std::optional<GradingSlopeRange> TriangleSlopeRange(const std::vector<double>& vertsXyz,
                                                                  const std::vector<std::uint32_t>& indices,
                                                                  const std::vector<size_t>& triangles);

/// A plane z = z0 + sx (x - cx) + sy (y - cy), with (cx, cy) the points' plan centre.
struct GradingPlane {
  double cx = 0.0, cy = 0.0, z0 = 0.0, sx = 0.0, sy = 0.0;
};

/// The least-squares plane through XYZ points. Empty for fewer than three points or points all on one line in plan.
[[nodiscard]] std::optional<GradingPlane> FitGradingPlane(const std::vector<double>& xyz);

/// Degrees between the way a plane with gradient (sx, sy) falls, which is -(sx, sy), and the way from (fromX, fromY)
/// to (toX, toY). Empty when the gradient is under \p flatGradient (the plane is flat) or the two points coincide.
[[nodiscard]] std::optional<double> FallAngleOffDeg(double sx, double sy, double fromX, double fromY, double toX,
                                                    double toY, double flatGradient);

/// The direction a plane with gradient (sx, sy) falls toward, in degrees counter-clockwise from +x, 0 to 360.
[[nodiscard]] double FallDirectionDeg(double sx, double sy);

/// How far \p lower sits below \p upper (both XYZ vertex lists) where they are closest in plan: upper z minus lower z
/// at the nearest pair of vertices. Empty when either list is empty.
[[nodiscard]] std::optional<double> ClosestVerticalGapFt(const std::vector<double>& lower,
                                                         const std::vector<double>& upper);

/// The deepest cut or fill, |z - ground|, over XYZ vertices that lie on \p ground. Empty when none does.
[[nodiscard]] std::optional<double> DeepestCutOrFillFt(const std::vector<double>& xyz, const ISurfaceQuery& ground);

/// The steepest grade, in percent, of any segment of an XYZ line measured on \p surface. Empty when no segment of
/// length lies on it.
[[nodiscard]] std::optional<double> SteepestLineGradePct(const std::vector<double>& lineXyz,
                                                         const ISurfaceQuery& surface);

/// The steepest grade, in percent, square to an XYZ line, measured on \p surface from the line out to \p reachFt on each
/// side by itself. Looked for at each segment's ends and middle, and at least every 5 ft. Empty when neither side is on it.
[[nodiscard]] std::optional<double> SteepestCrossSlopePct(const std::vector<double>& lineXyz,
                                                          const ISurfaceQuery& surface, double reachFt);

}  // namespace GoSurvey::Terrain
