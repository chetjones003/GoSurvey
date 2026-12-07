#pragma once

// ADR-0017: what a Grading Optimization plan holds and how one trial moves the group, shared by the plan
// (CadGradingOptimizePlan.cpp) and the rules that judge a trial (CadGradingRules.cpp). Internal to grading.

#include "grading/CadGradingDaylight.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/// A daylight target surface, owned so a worker can query it after the drawing moves on.
struct RedaylightTarget {
  std::shared_ptr<const CadTin> tin;
  std::vector<float> gridZ;
  std::unique_ptr<ISurfaceQuery> query;
  DaylightSearch search;
};

/// A rule resolved against the drawing when the plan is made, so a worker can judge trials without it.
struct GradingResolvedRule {
  CadGradingRule rule;
  int number = 0;               ///< 1-based, as GRADINGRULE lists it; 0 for a drain's implicit range rule
  std::string label;            ///< e.g. "Slope of \"Pad Edge\" 1.00% to 5.00%"
  std::vector<size_t> membersA, membersB;  ///< member indices the rule measures
  std::vector<double> lineXyz;  ///< Grade and Cross: the line's vertices, drawing-local
  std::uint64_t lineId = 0;
  std::string stale;            ///< set when what the rule names is gone; the rule then counts as broken
};

struct GradingOptimizationPlan {
  /// A member whose side slopes re-run: its daylight line is rebuilt from its moved baseline.
  struct Graded {
    size_t member = 0;
    std::uint64_t daylightId = 0, baselineId = 0;
    std::string name;
    CadGradingDefinition def;
    std::vector<double> baselineLocal;
    bool closed = false;
    std::shared_ptr<const RedaylightTarget> target;  ///< null unless the grading targets a surface
  };
  /// An infill whose boundary is a graded member's baseline or daylight line, so it follows that line.
  struct Linked {
    size_t member = 0, graded = 0;
    bool baseline = true;
  };
  std::string groupName;
  double originX = 0.0, originY = 0.0;
  bool rigid = false;
  std::vector<CadGradingGroupMember> members;  ///< as stored; a trial starts from these
  std::vector<bool> moves;                     ///< parallel to members; false for a Fixed member
  std::vector<Graded> graded;
  std::vector<Linked> linked;
  std::vector<std::uint64_t> raisedLines;  ///< feature lines whose every elevation moves by the offset
  int hardEdges = 0;                       ///< moving gradings that keep their footprint
  int fixedMembers = 0;
  std::vector<GradingResolvedRule> rules;
  std::vector<double> drainXy;  ///< every drain, drawing-local x,y pairs: water that reaches one drains away
  int heldMembers = 0;  ///< not Fixed, but held still by a vertex lock or a Fixed-rim drain
};

/// One trial: the group's members moved by an offset, the rebuilt daylight lines and the surface they build.
struct MoveTrial {
  std::vector<CadGradingGroupMember> members;
  std::vector<std::vector<double>> daylights;  ///< parallel to plan.graded, drawing-local
  std::shared_ptr<CadTin> tin;
};

/// Moves the group by \p offset into \p trial. False, with why, when a side slope no longer daylights or the moved
/// group cannot be built.
bool RunTrial(const GradingOptimizationPlan& plan, double offset, MoveTrial* trial, std::string* why);

/// Whether (x, y) lies on member \p m's footprint: inside any of its strips, each a ring of XYZ (even-odd).
[[nodiscard]] bool MemberCovers(const CadGradingGroupMember& m, double x, double y);

/// Judges \p trial against the plan's rules; the drain rule samples ponding on a raster of \p pictureCells.
[[nodiscard]] std::vector<GradingRuleStatus> JudgeGradingTrial(const GradingOptimizationPlan& plan, const MoveTrial& trial,
                                                               const CadTin& ground, double pondingMinDepthFt,
                                                               int pictureCells);

/// Resolves \p group's rules (and the drawing's drain ranges) into \p plan. \p defs is parallel to the members.
void ResolveGradingRules(const AppCommandState& st, const CadSurface& group,
                         const std::vector<const CadGradingDefinition*>& defs, GradingOptimizationPlan* plan);
