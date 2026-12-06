#pragma once

// REQ-398 / ADR-0017: the daylight station loop, shared by GRADING and by Grading Optimization's re-daylight, so a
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

/// How many members of \p plan re-run their side slopes, and how many keep their footprint.
[[nodiscard]] int RedaylightedGradingCount(const GradingRedaylightPlan& plan);
[[nodiscard]] int RedaylightHardEdgeCount(const GradingRedaylightPlan& plan);

/// ADR-0017: writes a re-daylight trial at \p offsetFt back to the drawing as one undo step: raises the baselines and
/// the other source lines, rewrites each re-run daylight line, and replaces the group at \p groupIx. Changes nothing,
/// and says why in \p log, when the trial fails or a source line has changed since \p plan was made.
bool ApplyGradingRedaylight(AppCommandState& st, size_t groupIx, const GradingRedaylightPlan& plan, double offsetFt,
                            std::vector<std::string>& log);
