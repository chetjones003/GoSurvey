#pragma once

/// Drainage grading (issue #1784, ADR-0020): the elevations of a fixed set of plan points chosen so every point drains
/// to an outlet by steepest descent, within slope limits, with as little earthwork and change as it can.
///
/// The plan positions and triangles never change, so every slope, the net volume and the flow rule are linear in the
/// elevations. A flow tree gives each point a downhill neighbour on a path to an outlet; holding each point at least
/// the valley grade above that neighbour leaves no pit, so water from anywhere runs out. The solve is an augmented
/// Lagrangian over L-BFGS: no matrix is factored, so a lot with thousands of points still solves in a moment.
///
/// Pure and GUI-free. Coordinates are drawing-local feet; grades and slopes are fractions (0.01 is 1%).

#include <atomic>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace GoSurvey::Terrain {

/// One point whose elevation the solve may choose.
struct DrainageNode {
  double x = 0.0, y = 0.0;
  double z = 0.0;        ///< the elevation now; the solve starts here and keeps change from it small
  double groundZ = 0.0;  ///< the ground under it, for earthwork
  double area = 0.0;     ///< the plan area it stands for, in ft2 (a third of each triangle it is a corner of)
  double low = -std::numeric_limits<double>::infinity();   ///< it may not go below this
  double high = std::numeric_limits<double>::infinity();   ///< nor above this; equal to low holds it there
  bool outlet = false;   ///< water that reaches it leaves: a drain, a shed point or a point on an edge outlet
  int areaGroup = -1;    ///< an outlet's own group, or the group a drainage area assigns this point to; -1 uses unassigned outlets
};

/// The downhill neighbour each point drains through, toward the nearest outlet it may use.
struct DrainageFlowTree {
  std::vector<int> next;           ///< parallel to the nodes; -1 for an outlet or a point no outlet reaches
  std::vector<double> length;      ///< plan distance to next, in ft
  std::vector<int> outletOf;       ///< the outlet node each point ends at; -1 when it reaches none
  std::vector<int> unreachable;    ///< points with no path to an outlet they may use
};

/// Shortest paths over the triangles' edges from every outlet. A point in an area group drains only to an outlet of
/// that group; a free point drains to whichever outlet is nearest.
[[nodiscard]] DrainageFlowTree BuildDrainageFlowTree(const std::vector<DrainageNode>& nodes,
                                                     const std::vector<std::uint32_t>& triangles);

/// A linear condition on elevations: low <= sum(weight * z) <= high. Rules at a point weigh the corners of the
/// triangle under it.
struct DrainageLinearRule {
  std::vector<std::pair<int, double>> terms;
  double low = -std::numeric_limits<double>::infinity();
  double high = std::numeric_limits<double>::infinity();
};

struct DrainageGradingSettings {
  double valleyGrade = 0.005;  ///< the least fall along every flow path (0.5%)
  double minSlope = 0.0;       ///< every triangle falls at least this steeply along its flow
  double maxSlope = std::numeric_limits<double>::infinity();  ///< and no triangle is steeper than this
  double smoothness = 0.5;     ///< 0 to 1: how much a smooth surface matters against earthwork
  bool holdNet = false;        ///< keep the net volume of the points at targetNetFt3
  double targetNetFt3 = 0.0;   ///< fill minus cut over the points' areas
  int maxRounds = 40;          ///< augmented Lagrangian rounds
};

/// How the solve is going: after each round.
struct DrainageGradingStep {
  int round = 0;
  double earthworkFt3 = 0.0;   ///< cut plus fill over the points' areas
  double netFt3 = 0.0;
  double worstMissFt = 0.0;    ///< the largest amount any condition is missed by, in ft
};

struct DrainageGradingResult {
  bool succeeded = false;      ///< every condition met within kDrainageToleranceFt
  bool cancelled = false;
  std::string message;
  std::vector<double> z;       ///< parallel to the nodes
  DrainageFlowTree tree;
  int rounds = 0;
  double earthworkFt3 = 0.0, netFt3 = 0.0;
  double worstFlowMissFt = 0.0;   ///< flow paths: how far the worst one is short of the valley grade
  double worstSlopeMissFt = 0.0;  ///< slope limits, as an elevation miss across the triangle
  double worstRuleMissFt = 0.0;   ///< bounds and linear rules
  double netMissFt3 = 0.0;
};

/// The tolerance every condition is judged against.
inline constexpr double kDrainageToleranceFt = 1e-3;

/// Chooses the elevations of \p nodes over the fixed \p triangles. Points with low == high are held; the rest move.
/// Fails, with the best it found, when the conditions cannot all be met (for example, a held point below the outlet
/// it must drain to). \p cancel is checked between rounds; \p onStep is called after each round.
[[nodiscard]] DrainageGradingResult SolveDrainageGrading(
    const std::vector<DrainageNode>& nodes, const std::vector<std::uint32_t>& triangles,
    const std::vector<DrainageLinearRule>& rules, const DrainageGradingSettings& settings,
    const std::atomic<bool>* cancel = nullptr, const std::function<void(const DrainageGradingStep&)>& onStep = {});

}  // namespace GoSurvey::Terrain
