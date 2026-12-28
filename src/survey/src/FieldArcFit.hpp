#pragma once

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <cstddef>
#include <vector>

namespace GoSurvey::Survey::f2f::detail {

/// A shot's plan position on a Field-to-Finish string.
struct PlanPoint {
  double x = 0.0;
  double y = 0.0;
};

struct PlanCircle {
  double cx = 0.0;
  double cy = 0.0;
  double r = 0.0;
};

/// What counts as an arc, in drawing units: the farthest a shot may be from the circle, and the radius range.
struct ArcLimits {
  double tolerance = 0.0;
  double minRadius = 0.0;
  double maxRadius = 0.0;
};

/// The circle through 3 points, or the algebraic least-squares (Kasa) circle of more. False when the points
/// are collinear or coincide.
[[nodiscard]] bool FitCircle(const PlanPoint* pts, std::size_t count, PlanCircle* out);

/// Finds the runs of 3 or more shots that lie on a circle (issue #1864), longest first.
///
/// \p bulges holds one outgoing bulge per vertex. Segments already curved by PC..PT keep theirs, and every
/// segment marked in \p blocked is left alone. Each accepted run writes the bulges of its segments and is
/// returned with vertex indices into \p pts.
///
/// A run is accepted when every shot is within tolerance of the circle, the shots advance steadily around
/// it, the radius is in range, and the bow is clearly more than the tolerance (so a noisy straight line stays
/// straight). Three shots always lie on some circle, and so do four around an evenly cut corner, so runs that short
/// must also be tangent to their neighbours. Shots closer together than the tolerance count as one.
[[nodiscard]] std::vector<FittedCurve> FitArcs(const std::vector<PlanPoint>& pts, bool closed,
                                               const std::vector<char>& blocked, const ArcLimits& limits,
                                               std::vector<double>& bulges);

/// The curve the shots from vertex \p from to vertex \p to would make, by the same rules but without the
/// tangency rule. Used to describe a run the user keeps straight. False when they do not lie on a circle.
[[nodiscard]] bool DescribeArc(const std::vector<PlanPoint>& pts, std::size_t from, std::size_t to,
                               const ArcLimits& limits, FittedCurve* out);

}  // namespace GoSurvey::Survey::f2f::detail
