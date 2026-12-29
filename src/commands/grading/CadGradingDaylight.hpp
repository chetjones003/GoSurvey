#pragma once

// REQ-398 / ADR-0019: the daylight station loop, shared by GRADING and by Grading Optimization's re-daylight, so a
// moved member's side slopes are exactly what GRADING would draw for it.

#include "CadCommandsInternal.hpp"

#include <GoSurvey/Terrain/daylight.hpp>
#include <GoSurvey/Terrain/surfacequery.hpp>

#include <vector>

/// One daylight line, as GRADING would draw it from a baseline.
struct GradingDaylightLine {
  std::vector<double> xyz;  ///< drawing-local daylight points, one per station that daylighted, in baseline order
  int cut = 0, fill = 0, onGrade = 0;
  int offSurface = 0, neverMet = 0, degenerate = 0;  ///< stations that did not daylight, by reason
  [[nodiscard]] bool skippedAny() const { return offSurface + neverMet + degenerate > 0; }
};

/// The march step and reach for a daylight search against \p target, scaled to its triangle size. \p target may be
/// null (a Distance or elevation target), which gives the fixed defaults.
[[nodiscard]] DaylightSearch GradingDaylightSearch(const CadSurface* target);

/// Runs every station of the baseline \p baselineLocalXyz (drawing-local, stride 3) out at \p def's slopes to its
/// target. \p ground is the target surface, needed only for a Surface target. Returns false when the baseline has no
/// two distinct points, so it has no outward.
[[nodiscard]] bool ComputeGradingDaylightLine(const CadGradingDefinition& def, const ISurfaceQuery* ground,
                                              const DaylightSearch& search,
                                              const std::vector<double>& baselineLocalXyz, bool closed,
                                              GradingDaylightLine* out);

/// A grading member's baked strips: one quad per baseline segment, from the baseline out to the daylight line.
/// Both lines are drawing-local and must have one point per station.
[[nodiscard]] std::vector<std::vector<double>> GradingMemberStrips(const std::vector<double>& baselineLocalXyz,
                                                                   const std::vector<double>& daylightLocalXyz,
                                                                   bool closed);

/// What a plan will do: gradings whose side slopes re-run, moving gradings that keep their footprint, and members
/// that stay put.
struct GradingPlanCounts {
  int reDaylighted = 0, hardEdges = 0, fixed = 0, held = 0;
};

/// The vertex of \p xyz (stride 3) nearest (x, y) within \p toleranceFt in plan, in \p vertex; false when none is.
[[nodiscard]] bool FeatureLineVertexAt(const std::vector<double>& xyz, double x, double y, double toleranceFt,
                                       size_t* vertex);
[[nodiscard]] GradingPlanCounts CountGradingPlan(const GradingOptimizationPlan& plan);

/// ADR-0019: writes the trial \p move back to the drawing as one undo step: raises the baselines and the other
/// source lines, rewrites each re-run daylight line, and replaces the group at \p groupIx, storing \p settings on it.
/// Changes nothing, and says why in \p log, when the trial fails or a source line has changed since \p plan was made.
/// With \p drainage (ADR-0020), writes its regraded trial instead: the infills' spots, their own boundary lines and new
/// ridge and valley feature lines.
struct GradingDrainageOutcome;
bool ApplyGradingOptimization(AppCommandState& st, size_t groupIx, const GradingOptimizationPlan& plan,
                              const GradingMove& move, const CadGradingOptimizeSettings& settings,
                              std::vector<std::string>& log, const GradingDrainageOutcome* drainage = nullptr);
