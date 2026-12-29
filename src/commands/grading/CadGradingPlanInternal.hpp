#pragma once

// ADR-0019: what a Grading Optimization plan holds and how one trial moves the group, shared by the plan
// (CadGradingOptimizePlan.cpp) and the rules that judge a trial (CadGradingRules.cpp). Internal to grading.

#include "grading/CadGradingDaylight.hpp"

#include <GoSurvey/Terrain/gradingrules.hpp>

#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/// A daylight target surface, owned so a worker can query it after the drawing moves on.
struct RedaylightTarget {
  std::shared_ptr<const CadTin> tin;
  std::unique_ptr<ISurfaceQuery> query;
  DaylightSearch search;
};

/// A rule resolved against the drawing when the plan is made, so a worker can judge trials without it.
struct GradingResolvedRule {
  CadGradingRule rule;
  int number = 0;               ///< 1-based, as GRADINGRULE lists it; 0 for a drain rim rule or the Drainage default
  std::string label;            ///< e.g. "Slope of \"Pad Edge\" 1.00% to 5.00%"
  std::string type, appliesTo, value;  ///< the label in columns
  std::vector<size_t> membersA, membersB;  ///< member indices the rule measures
  std::vector<double> lineXyz;  ///< Grade and Cross: the line's vertices, drawing-local
  bool lineClosed = false;      ///< the line runs back to its first vertex, which is not repeated
  std::uint64_t lineId = 0;
  std::string stale;            ///< set when what the rule names is gone; the rule then counts as broken
  /// Fall: the member's drawn plane, fitted to its source lines, and the unit whose tilt adds to it (-1: none).
  std::optional<GoSurvey::Terrain::GradingPlane> plane;
  int unit = -1;
};

struct GradingOptimizationPlan {
  /// A member whose side slopes re-run: its daylight line is rebuilt from its moved baseline.
  struct Graded {
    size_t member = 0;
    std::uint64_t daylightId = 0, baselineId = 0;
    std::string name;
    CadGradingDefinition def;
    std::vector<double> baselineLocal, daylightLocal;  ///< as drawn when the plan was made
    bool closed = false;
    std::shared_ptr<const RedaylightTarget> target;  ///< null unless the grading targets a surface
    /// A chained grading: the graded member whose re-run daylight line is this one's baseline, or -1. Gradings are
    /// ordered so a parent comes before its children.
    int parent = -1;
  };
  /// An infill whose boundary is a graded member's baseline or daylight line, so it follows that line.
  struct Linked {
    size_t member = 0, graded = 0;
    bool baseline = true;
  };
  /// Members that move as one feature (a grading, the infill on its line, and gradings chained to its daylight line).
  /// A unit moves by dz + sx (x - cx) + sy (y - cy): `particular` plus the coefficients the search sets on `basis`,
  /// each a (dz, sx, sy). A Shift unit has the basis (1, 0, 0); a tilting one all three. A locked vertex must not move
  /// and a Fixed rim must meet the grade, which pins the move: `particular` meets them (by least squares when they
  /// conflict) and `basis` keeps only the moves that leave them met.
  struct Unit {
    std::vector<size_t> members;
    std::string name;
    double cx = 0.0, cy = 0.0;
    std::array<double, 3> particular{0.0, 0.0, 0.0};
    std::vector<std::array<double, 3>> basis;
    std::vector<double> raise;      ///< coefficients closest to a uniform 1 ft raise of the unit
    std::vector<double> stepScale;  ///< coefficient change that moves the unit about 1 ft (RMS)
    std::vector<double> sampleXy;   ///< the unit's vertices in plan, for measuring a move
    bool tilts = false;
  };
  std::string groupName;
  double originX = 0.0, originY = 0.0;
  bool rigid = false;
  std::vector<CadGradingGroupMember> members;  ///< as stored; a trial starts from these
  std::vector<bool> moves;                     ///< parallel to members; false for a Fixed or held member
  std::vector<Unit> units;
  std::vector<int> unitOf;                     ///< parallel to members; -1 for one that stays put
  size_t shapeSize = 0;                        ///< total basis size over the units
  std::vector<Graded> graded;
  std::vector<Linked> linked;
  std::vector<std::uint64_t> raisedLines;  ///< feature lines whose elevations move with their unit
  std::vector<int> raisedUnit;             ///< parallel to raisedLines
  std::vector<std::vector<double>> raisedXyz;  ///< parallel to raisedLines: as drawn when the plan was made
  int hardEdges = 0;                       ///< moving gradings that keep their footprint
  int fixedMembers = 0;
  std::vector<GradingResolvedRule> rules;
  std::vector<double> drainXy;  ///< every drain, drawing-local x,y pairs: water that reaches one drains away
  int heldMembers = 0;  ///< not Fixed, but held still by a vertex lock or a Fixed-rim drain
  std::vector<CadDrain> drains;  ///< the drawing's drains: each trial sinks their sumps into the moved group
  /// ADR-0020: the group's drainage areas, resolved: points inside \ref ring drain only to drains[drain].
  struct DrainArea {
    std::vector<std::pair<double, double>> ring;  ///< drawing-local plan vertices of the closed line
    size_t drain = 0;
  };
  std::vector<DrainArea> drainAreas;
  /// ADR-0020, parallel to members: an infill whose mode is Auto, which Drainage may regrade point by point.
  std::vector<bool> drainable;
  /// Parallel to members: the infill's own boundary line, which Drainage may regrade vertex by vertex (0: none, the
  /// boundary is another member's line or Rigid keeps every line), and the line as drawn when the plan was made.
  std::vector<std::uint64_t> ringLine;
  std::vector<std::vector<double>> ringLineXyz;
  std::vector<std::array<double, 2>> lockXy;  ///< every locked vertex, drawing-local
  std::vector<std::string> memberNames;       ///< parallel to members: the name of the line each is built from
};

/// Resolves the group's live drainage-area lines and drain names. Returns the first stale area's diagnostic.
[[nodiscard]] std::string ResolveGradingDrainageAreas(const AppCommandState& st, const CadSurface& group,
                                                      std::vector<GradingOptimizationPlan::DrainArea>* areas);

/// The drain assigned at (x, y), including the area's boundary. The first assignment takes precedence.
[[nodiscard]] std::optional<size_t> AssignedGradingDrain(
    const std::vector<GradingOptimizationPlan::DrainArea>& areas, double x, double y);

/// The built TIN triangles inside a grading member's strips.
[[nodiscard]] std::vector<std::uint32_t> GradingMemberTriangles(const CadTin& tin,
                                                               const CadGradingGroupMember& member);

/// Whether a drain can act as an outlet at the built surface's elevation.
[[nodiscard]] bool GradingDrainMeetsRim(const CadDrain& drain, double elevation);

/// Whether the traced outlet can take water from (x, y). A marked outlet has no drain index.
[[nodiscard]] bool GradingOutletAllowed(const std::vector<GradingOptimizationPlan::DrainArea>& areas,
                                        double x, double y, std::optional<size_t> drain);

/// One trial: the group's members moved by an offset, the rebuilt daylight lines and the surface they build.
struct MoveTrial {
  std::vector<CadGradingGroupMember> members;
  std::vector<std::vector<double>> daylights;  ///< parallel to plan.graded, drawing-local
  std::vector<std::array<double, 3>> unitMoves;  ///< each unit's (dz, sx, sy)
  std::shared_ptr<CadTin> tin;
};

/// Each unit's (dz, sx, sy) for \p move.
[[nodiscard]] std::vector<std::array<double, 3>> UnitMoves(const GradingOptimizationPlan& plan, const GradingMove& move);

/// How far unit \p u moves at (x, y) under \p moves.
[[nodiscard]] double UnitDelta(const GradingOptimizationPlan& plan, const std::vector<std::array<double, 3>>& moves,
                               size_t u, double x, double y);

/// The trial's cut and fill against \p ground, with every drain sump on the group counted as cut: a cone of the sump's
/// radius and depth, pi r^2 d / 3. The surface itself is not dented; the sump is a volume only.
[[nodiscard]] SurfaceVolumeResult TrialVolumes(const GradingOptimizationPlan& plan, const CadTin& ground,
                                               const MoveTrial& trial);

/// Moves the group by \p move into \p trial. False, with why, when a side slope no longer daylights or the moved
/// group cannot be built.
bool RunTrial(const GradingOptimizationPlan& plan, const GradingMove& move, MoveTrial* trial, std::string* why);

/// Whether (x, y) lies on member \p m's footprint: inside any of its strips, each a ring of XYZ (even-odd).
[[nodiscard]] bool MemberCovers(const CadGradingGroupMember& m, double x, double y);

/// Judges \p trial against \p rules, the plan's own when null; the drain rule samples ponding on a raster of
/// \p pictureCells.
[[nodiscard]] std::vector<GradingRuleStatus> JudgeGradingTrial(const GradingOptimizationPlan& plan, const MoveTrial& trial,
                                                               const CadTin& ground, double pondingMinDepthFt,
                                                               int pictureCells,
                                                               const std::vector<GradingResolvedRule>* rules = nullptr);

/// Counts \p answer's broken Must and Should rules and sums their severity, as the search ranks it.
void TallyGradingRules(GradingAnswer* answer);

/// ADR-0020: the plan's rules as Drainage judges them: with a Must Valley rule at the default 0.5% when the group has
/// none of its own.
[[nodiscard]] std::vector<GradingResolvedRule> GradingDrainageRules(const GradingOptimizationPlan& plan);

/// For each member, the first member of the feature it belongs to: an infill on a grading's baseline or daylight line,
/// the grading itself, and gradings built on another's daylight line all move as one. \p defs is parallel to the
/// members (null for an infill).
[[nodiscard]] std::vector<size_t> GradingFeatureRoots(const std::vector<CadGradingGroupMember>& members,
                                                      const std::vector<const CadGradingDefinition*>& defs);

/// The grading definition behind each of \p group's members; null for an infill or a grading whose line is gone.
[[nodiscard]] std::vector<const CadGradingDefinition*> GradingMemberDefinitions(const AppCommandState& st,
                                                                                const CadSurface& group);

/// How a feature line names a group's members.
enum class GradingLineMatch {
  OwnFirst,  ///< the member built from the line, or only if there is none the gradings on it: a name, a rule, a lock
  Every,     ///< the member built from the line and every grading on it: a selected line stands for all of them
};

/// The members of a group (\p members, with \p defs parallel) that line \p id names, in member order.
[[nodiscard]] std::vector<size_t> GradingMembersOnLine(const std::vector<CadGradingGroupMember>& members,
                                                       const std::vector<const CadGradingDefinition*>& defs,
                                                       std::uint64_t id, GradingLineMatch match);

/// The name of feature line \p id, or \p fallback when it is gone or unnamed.
[[nodiscard]] std::string GradingLineName(const AppCommandState& st, std::uint64_t id, const std::string& fallback);

/// The feature line named \p name (ignoring case and surrounding spaces), or 0 with why: none, or more than one.
[[nodiscard]] std::uint64_t GradingFindLineByName(const AppCommandState& st, const std::string& name,
                                                  std::string* why);

/// Resolves \p group's rules (and the drawing's drain ranges) into \p plan. \p defs is parallel to the members.
void ResolveGradingRules(const AppCommandState& st, const CadSurface& group,
                         const std::vector<const CadGradingDefinition*>& defs, GradingOptimizationPlan* plan);

/// Replaces feature line \p li's vertices in place, keeping its slot, id and attributes. The vertex and flag arrays
/// are cut on different strides, so both are spliced together and every later line's offset moves by the change in
/// count.
void ReplaceFeatureLineVertices(AppCommandState& st, size_t li, const std::vector<double>& xyz,
                                const std::vector<uint8_t>& elevPt, bool closed);

/// ADR-0020: one infill regraded point by point.
struct GradingDrainedMember {
  size_t member = 0;
  std::vector<double> ring;   ///< its boundary, drawing-local XYZ, with the ends of its edge outlets inserted
  std::vector<double> spots;  ///< its interior points, drawing-local XYZ
  std::vector<std::vector<double>> valleys, ridges;  ///< open drawing-local XYZ polylines along the solved surface
  int points = 0;    ///< boundary and interior points traced on the built surface
  int draining = 0;  ///< of them, the ones whose water reaches a drain or an outlet
};

/// Level C on top of a level B answer: the moved group with its Auto infills regraded so every point drains.
struct GradingDrainageOutcome {
  bool ran = false;        ///< false: nothing was regraded, and message says why
  bool succeeded = false;  ///< every condition met and every traced point drains
  std::string message;
  std::vector<GradingDrainedMember> members;
  MoveTrial trial;         ///< the answer's trial with the regraded infills, built
  SurfaceVolumeResult volumes;
  int unreachable = 0;     ///< points with no path to an outlet they may use
  double worstMissFt = 0.0;
};

/// Regrades \p plan's drainable infills on top of \p move so every point drains to an outlet, then holds the group's
/// net at \p targetNetFt3 (ADR-0020). \p cancel stops it between solves.
[[nodiscard]] GradingDrainageOutcome DrainGradingGroup(const GradingOptimizationPlan& plan, const CadTin& ground,
                                                       const GradingMove& move, double targetNetFt3,
                                                       const CadGradingOptimizeSettings& settings,
                                                       const std::atomic<bool>* cancel);

/// Writes \p outcome's ridge and valley lines into the drawing as feature lines named after their infill, removing
/// the ones an earlier run left on \p group's members, and returns the new ids per drained member (parallel to
/// outcome.members). Part of Apply's undo step.
std::vector<std::vector<std::uint64_t>> WriteGradingDrainageLines(AppCommandState& st, const CadSurface& group,
                                                                  const GradingOptimizationPlan& plan,
                                                                  const GradingDrainageOutcome& outcome);
