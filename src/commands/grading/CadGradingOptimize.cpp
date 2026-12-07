// Issue #813: GRADINGOPTIMIZE, the command behind Home > Optimize > Grading Optimization.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingDaylight.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using GoSurvey::Terrain::GradingOptimizationResult;

namespace {

GradingOptimizationResult Refuse(std::string message) {
  GradingOptimizationResult refused;
  refused.message = std::move(message);
  return refused;
}

// A solve and what it ran on (ADR-0017): every trial goes through the plan, which knows each member's mode and edge.
struct Solved {
  GradingOptimizationResult result;
  GradingOptimizationInputs in;
  std::shared_ptr<const GradingOptimizationPlan> plan;
};

Solved Solve(const AppCommandState& st, const std::string& groundName, const std::string& groupName,
             double targetNetYd3, const CadGradingOptimizeSettings& settings) {
  Solved s;
  std::string why;
  if (!PrepareGradingOptimization(st, groundName, groupName, targetNetYd3, &s.in, &why) ||
      !(s.plan = PrepareGradingOptimizationPlan(st, groupName, settings.rigid, &why))) {
    s.result = Refuse(why);
    return s;
  }
  s.result = OptimizeGradingGroup(*s.plan, *s.in.ground, s.in.targetNetFt3, settings.toleranceFt3, nullptr, {});
  return s;
}

// A solve in words: "raise by 1.0000 ft" and "cut 400.0000 yd3, fill 400.0000 yd3, net 0.0000 yd3".
struct SolveSummary {
  std::string move;     ///< "raise by ...", "lower by ..." or "no change"
  std::string volumes;  ///< cut, fill and net; a value that rounds to zero prints as 0, never -0
};

SolveSummary Summarize(const GradingOptimizationResult& r, int precision) {
  const double half = 0.5 * std::pow(10.0, -DisplayPrecisionClamp(precision));
  const auto volume = [&](double ft3) {
    return FormatVolumeYd3(std::abs(ft3 / kCubicFeetPerCubicYard) < half ? 0.0 : ft3, precision);
  };
  SolveSummary s;
  s.move = r.elevationOffset == 0.0 ? std::string("no change")
                                    : std::string(r.elevationOffset > 0.0 ? "raise" : "lower") + " by " +
                                          FormatLinear(std::abs(r.elevationOffset), precision) + " ft";
  s.volumes = "cut " + volume(r.volumes.cutFt3) + ", fill " + volume(r.volumes.fillFt3) + ", net " +
              volume(r.volumes.netFt3);
  return s;
}

// A warning when \p design moved by \p offset leaves water standing, or empty when it drains. The window draws the
// same check.
// One line per broken rule, then a tally; nothing when the group has no rules.
void ReportRules(const std::vector<GradingRuleStatus>& statuses, std::vector<std::string>& log) {
  int met = 0, broken = 0, brokenMust = 0;
  for (const GradingRuleStatus& s : statuses) {
    if (s.met) {
      ++met;
      continue;
    }
    ++broken;
    if (s.must) ++brokenMust;
    const std::string which = s.number > 0 ? "rule " + std::to_string(s.number) : std::string("drain rule");
    log.push_back(std::string("GRADINGOPTIMIZE - ") + (s.must ? "Must " : "Should ") + which + " broken: " + s.label +
                  " (" + s.detail + ").");
  }
  if (statuses.empty()) return;
  log.push_back("GRADINGOPTIMIZE - rules: " + std::to_string(met) + " met, " + std::to_string(broken) + " broken" +
                (brokenMust > 0 ? " (" + std::to_string(brokenMust) + " Must)" : std::string()) + ".");
}

std::string PondingWarning(const AppCommandState& st, const CadTin& ground, const CadTin& design, double offset,
                           double minDepthFt) {
  const auto picture = GoSurvey::Terrain::PictureGradingOptimization(
      ground.vertsXyz, ground.indices, design.vertsXyz, design.indices,
      GoSurvey::Terrain::kGradingOptimizationPictureCells, GoSurvey::Terrain::kGradingOptimizationSectionSamples);
  const auto ponding = GoSurvey::Terrain::FindGradingPonding(picture, offset, minDepthFt);
  if (ponding.ponds.empty()) return {};
  const auto& deepest = ponding.ponds.front();
  const size_t n = ponding.ponds.size();
  return "GRADINGOPTIMIZE - warning: the result holds water in " + std::to_string(n) + " low area" +
         (n == 1 ? "" : "s") + "; the deepest is " +
         FormatLinear(deepest.maxDepthFt, std::min(st.displayLinearPrecision, 2)) + " ft over " +
         FormatLinear(deepest.areaFt2, 0) + " ft2. Add an outlet or a catch basin, or regrade.";
}

}  // namespace

bool ParseFiniteNumber(const std::string& text, double* out) {
  if (text.empty()) return false;
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0' || !std::isfinite(value)) return false;
  *out = value;
  return true;
}

bool PrepareGradingOptimization(const AppCommandState& st, const std::string& groundName,
                                const std::string& groupName, double targetNetYd3, GradingOptimizationInputs* out,
                                std::string* why) {
  const auto refuse = [why](std::string message) {
    if (why) *why = std::move(message);
    return false;
  };
  const int groupIx = FindSurfaceIndex(st, groupName);
  if (groupIx < 0) return refuse("No grading group named \"" + groupName + "\".");
  const CadSurface& group = st.drawing.cadSurfaces[static_cast<size_t>(groupIx)];
  if (!group.gradingGroup) return refuse("\"" + group.name + "\" is not a grading group.");
  if (!group.tin || group.lastBuildIncomplete)
    return refuse("Grading group \"" + group.name + "\" is not built. Fix its members first.");

  const int groundIx = FindSurfaceIndex(st, groundName);
  if (groundIx < 0) return refuse("No surface named \"" + groundName + "\".");
  if (groundIx == groupIx) return refuse("Choose a ground surface other than the grading group.");
  const CadSurface& ground = st.drawing.cadSurfaces[static_cast<size_t>(groundIx)];
  if (!ground.tin) return refuse("Surface \"" + ground.name + "\" has no triangulation yet.");

  if (!std::isfinite(targetNetYd3)) return refuse("The target net volume must be a finite number.");
  out->groundName = ground.name;
  out->groupName = group.name;
  out->ground = ground.tin;
  out->design = group.tin;
  out->targetNetFt3 = targetNetYd3 * kCubicFeetPerCubicYard;
  return true;
}

void ExecuteGradingOptimizeCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::string usage =
      "GRADINGOPTIMIZE - usage: GRADINGOPTIMIZE <ground surface>, <grading group>[, <target net yd3>][, Preview]"
      "[, Rigid | Redaylight][, Tolerance <yd3>][, Ponding <ft>]. The target is fill minus cut; leave it out to "
      "balance. Redaylight re-runs side slopes to the ground as the group moves; Rigid keeps every footprint where "
      "it is. Tolerance is how close to the target counts as met (default 0.01 yd3); Ponding is the shallowest water "
      "reported (default 0.05 ft). Settings left out come from the group's last Apply.";
  const std::vector<std::string> f = SplitCommaFields(args);
  if (f.size() < 2 || f.size() > 7 || f[0].empty() || f[1].empty()) {
    log.push_back(usage);
    return;
  }
  double targetYd3 = 0.0;
  bool previewOnly = false;
  bool haveTarget = false, haveTolerance = false, havePonding = false, haveMode = false;
  // Settings not typed come from the group's last Apply, so a typed rerun repeats what the window last did.
  CadGradingOptimizeSettings options;
  if (const int gi = FindSurfaceIndex(st, f[1]); gi >= 0 && st.drawing.cadSurfaces[static_cast<size_t>(gi)].gradingGroup)
    options = st.drawing.cadSurfaces[static_cast<size_t>(gi)].gradingOptimize;
  // "Tolerance 0.5" or "Ponding 0.1": a keyword, then a number that must be in range.
  const auto keyed = [](const std::string& word, const std::string& key, double* value) {
    if (word.rfind(key + " ", 0) != 0) return false;
    return ParseFiniteNumber(StringUtil::trimCopy(word.substr(key.size() + 1)), value);
  };
  for (size_t i = 2; i < f.size(); ++i) {
    const std::string word = StringUtil::toLowerAsciiCopy(f[i]);
    double value = 0.0;
    if (word == "preview" && !previewOnly) {
      previewOnly = true;
    } else if ((word == "rigid" || word == "redaylight") && !haveMode) {
      options.rigid = word == "rigid";
      haveMode = true;
    } else if (!haveTolerance && keyed(word, "tolerance", &value)) {
      if (value <= 0.0) {
        log.push_back("GRADINGOPTIMIZE - the tolerance must be above 0 yd3.");
        return;
      }
      options.toleranceFt3 = value * kCubicFeetPerCubicYard;
      haveTolerance = true;
    } else if (!havePonding && keyed(word, "ponding", &value)) {
      if (value < 0.0) {
        log.push_back("GRADINGOPTIMIZE - the ponding depth cannot be negative.");
        return;
      }
      options.pondingMinDepthFt = value;
      havePonding = true;
    } else if (word == "balance" && !haveTarget) {
      haveTarget = true;
    } else if (!haveTarget && ParseFiniteNumber(f[i], &targetYd3)) {
      haveTarget = true;
    } else {
      log.push_back("GRADINGOPTIMIZE - \"" + f[i] + "\" is not a target net volume, Preview, Rigid, Redaylight, Tolerance or Ponding.");
      log.push_back(usage);
      return;
    }
  }

  const Solved solved = Solve(st, f[0], f[1], targetYd3, options);
  const GradingOptimizationResult& r = solved.result;
  if (!r.succeeded) {
    log.push_back("GRADINGOPTIMIZE - nothing changed. " + r.message);
    return;
  }
  const int p = st.displayLinearPrecision;
  const size_t groupIx = static_cast<size_t>(FindSurfaceIndex(st, f[1]));
  const std::string groupLabel = st.drawing.cadSurfaces[groupIx].name;
  const SolveSummary summary = Summarize(r, p);
  const bool customTolerance =
      std::abs(options.toleranceFt3 - GoSurvey::Terrain::kGradingOptimizationToleranceFt3) > 1e-9;
  const std::string volumes = summary.volumes + " (target " + FormatVolumeYd3(r.targetNetFt3, p) +
                              (customTolerance ? " within " + FormatVolumeYd3(options.toleranceFt3, p) : "") + ").";
  if (previewOnly || r.elevationOffset == 0.0) {
    log.push_back("GRADINGOPTIMIZE - \"" + groupLabel + "\" " +
                  (r.elevationOffset == 0.0 ? std::string("already meets the target: ") : summary.move + ": ") +
                  volumes + (previewOnly && r.elevationOffset != 0.0 ? " Preview only; nothing changed." : ""));
    ReportRules(JudgeGradingPlanAt(*solved.plan, r.elevationOffset, *solved.in.ground, options.pondingMinDepthFt), log);
    // Members move differently (Fixed, re-run slopes), so measure the moved group itself.
    if (const auto design = BuildMovedGradingGroup(*solved.plan, r.elevationOffset, nullptr))
      if (const std::string warning = PondingWarning(st, *solved.in.ground, *design, 0.0, options.pondingMinDepthFt);
          !warning.empty())
        log.push_back(warning);
    return;
  }
  if (st.drawing.cadSurfaces[groupIx].dataShortcutReadOnly) {
    log.push_back("GRADINGOPTIMIZE - nothing changed; \"" + groupLabel +
                  "\" is a data shortcut. Open its source drawing to move it.");
    return;
  }

  // ADR-0017: an answer that breaks a rule may still be applied; the report says which and by how much.
  const std::vector<GradingRuleStatus> statuses =
      JudgeGradingPlanAt(*solved.plan, r.elevationOffset, *solved.in.ground, options.pondingMinDepthFt);
  if (!ApplyGradingOptimization(st, groupIx, *solved.plan, r.elevationOffset, options, log)) return;
  log.push_back("GRADINGOPTIMIZE - \"" + groupLabel + "\" " + (r.elevationOffset > 0.0 ? "raised" : "lowered") +
                summary.move.substr(summary.move.find(' ')) + ": " + volumes);
  ReportRules(statuses, log);
  const GradingPlanCounts counts = CountGradingPlan(*solved.plan);
  const auto plural = [](int n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
  };
  if (counts.reDaylighted > 0)
    log.push_back("GRADINGOPTIMIZE - side slopes re-run to the ground on " +
                  plural(counts.reDaylighted, "grading", "gradings") +
                  "; their baselines and daylight lines moved with the group.");
  if (counts.hardEdges > 0)
    log.push_back("GRADINGOPTIMIZE - " + plural(counts.hardEdges, "grading", "gradings") +
                  " moved whole, keeping the footprint: a hard edge, or no daylight grading to re-run.");
  if (counts.fixed > 0)
    log.push_back("GRADINGOPTIMIZE - " + plural(counts.fixed, "member", "members") + " stayed put: Fixed.");
  if (counts.held > 0)
    log.push_back("GRADINGOPTIMIZE - " + plural(counts.held, "member", "members") +
                  " stayed put: held by a locked vertex or a Fixed-rim drain.");
  if (const auto& g = st.drawing.cadSurfaces[groupIx]; g.tin)
    if (const std::string warning = PondingWarning(st, *solved.in.ground, *g.tin, 0.0, options.pondingMinDepthFt);
        !warning.empty())
      log.push_back(warning);
}
