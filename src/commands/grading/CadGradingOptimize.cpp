// Issue #813: GRADINGOPTIMIZE, the command behind Home > Optimize > Grading Optimization.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingDaylight.hpp"
#include "grading/CadGradingPlanInternal.hpp"
#include "grading/CadGradingSyntax.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

// A search and what it ran on (ADR-0019): every trial goes through the plan, which knows each unit's move.
struct Solved {
  GradingSearchResult search;
  GradingOptimizationInputs in;
  std::shared_ptr<const GradingOptimizationPlan> plan;
};

Solved Solve(const AppCommandState& st, const std::string& groundName, const std::string& groupName,
             double targetNetYd3, const CadGradingOptimizeSettings& settings) {
  Solved s;
  std::string why;
  if (!PrepareGradingOptimization(st, groundName, groupName, targetNetYd3, &s.in, &why) ||
      !(s.plan = PrepareGradingOptimizationPlan(st, groupName, settings.rigid, &why, settings.drainage))) {
    s.search.message = why;
    return s;
  }
  s.search = SearchGradingGroup(*s.plan, *s.in.ground, s.in.targetNetFt3, settings, nullptr, {});
  return s;
}

// "cut 400.0000 yd3, fill 400.0000 yd3, net 0.0000 yd3"; a value that rounds to zero prints as 0, never -0.
std::string VolumesText(const GradingAnswer& a, int precision) {
  const double half = 0.5 * std::pow(10.0, -DisplayPrecisionClamp(precision));
  const auto volume = [&](double ft3) {
    return FormatVolumeYd3(std::abs(ft3 / kCubicFeetPerCubicYard) < half ? 0.0 : ft3, precision);
  };
  return "cut " + volume(a.cutFt3) + ", fill " + volume(a.fillFt3) + ", net " + volume(a.netFt3);
}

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
    // Rules the user did not number: a drain's rim, or the Drainage default.
    const std::string which = s.number > 0 ? "rule " + std::to_string(s.number)
                                           : std::string(s.type == "Drain rim" ? "drain rule" : "default rule");
    log.push_back(std::string("GRADINGOPTIMIZE - ") + (s.must ? "Must " : "Should ") + which + " broken: " + s.label +
                  " (" + s.detail + ").");
  }
  if (statuses.empty()) return;
  log.push_back("GRADINGOPTIMIZE - rules: " + std::to_string(met) + " met, " + std::to_string(broken) + " broken" +
                (brokenMust > 0 ? " (" + std::to_string(brokenMust) + " Must)" : std::string()) + ".");
}

// ADR-0020: how many points Drainage regraded, how many of them drain, and the lines it drew.
void ReportDrainage(const GradingDrainageOutcome& d, const GradingOptimizationPlan& plan, std::vector<std::string>& log) {
  for (const GradingDrainedMember& m : d.members) {
    const std::string lines = std::to_string(m.valleys.size()) + (m.valleys.size() == 1 ? " valley, " : " valleys, ") +
                              std::to_string(m.ridges.size()) + (m.ridges.size() == 1 ? " ridge" : " ridges");
    log.push_back("GRADINGOPTIMIZE - drainage on \"" + plan.memberNames[m.member] + "\": " +
                  std::to_string(m.draining) + " of " + std::to_string(m.points) + " points drain to an outlet; " +
                  lines + ".");
  }
  if (d.unreachable > 0)
    log.push_back("GRADINGOPTIMIZE - drainage: " + std::to_string(d.unreachable) +
                  " point(s) have no path to an outlet they may use. Add a drain or an outlet.");
  if (!d.succeeded)
    log.push_back("GRADINGOPTIMIZE - drainage: not every condition is met" +
                  (d.message.empty() ? std::string(".") : "; " + d.message) + " The worst miss is " +
                  FormatLinear(d.worstMissFt, 3) + " ft.");
}

// A warning when \p design moved by \p offset leaves water standing once the drains let theirs out, or empty when it
// drains. The window draws the same check.
std::string PondingWarning(const AppCommandState& st, const CadTin& ground, const CadTin& design, double offset,
                           double minDepthFt) {
  const auto picture = GoSurvey::Terrain::PictureGradingOptimization(
      ground.vertsXyz, ground.indices, design.vertsXyz, design.indices,
      GoSurvey::Terrain::kGradingOptimizationPictureCells, GoSurvey::Terrain::kGradingOptimizationSectionSamples);
  const auto ponding = GoSurvey::Terrain::FindGradingPonding(picture, offset, minDepthFt, GradingDrainOutletsXy(st));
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
  const std::string trimmed = StringUtil::trimCopy(text);
  if (trimmed.empty()) return false;
  char* end = nullptr;
  const double value = std::strtod(trimmed.c_str(), &end);
  if (end == trimmed.c_str() || *end != '\0' || !std::isfinite(value)) return false;
  *out = value;
  return true;
}

bool ParseFiniteNumbers(const std::string& text, size_t count, double* out) {
  std::istringstream in(text);
  std::string part;
  size_t n = 0;
  while (in >> part)
    if (n >= count || !ParseFiniteNumber(part, &out[n++])) return false;
  return n == count;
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
      std::string("GRADINGOPTIMIZE - usage: ") + kGradingOptimizeSyntax +
      ". The target is fill minus cut; leave it out to balance. Redaylight re-runs side slopes to the ground as the group moves; Rigid keeps every footprint where "
      "it is. Tolerance is how close to the target counts as met (default 0.01 yd3); Ponding is the shallowest water "
      "reported (default 0.05 ft). Time is how long the search may run (default 30 s); Answer <n> picks the second "
      "or third best answer. Drainage then regrades each Auto infill point by point so every point drains to a drain or "
      "an outlet; Spacing is its grid (default 10 ft) and Smooth trades a smooth surface against earthwork (0 to 1, "
      "default 0.5). Settings left out come from the group's last Apply.";
  const std::vector<std::string> f = SplitCommaFields(args);
  if (f.size() < 2 || f.size() > 12 || f[0].empty() || f[1].empty()) {
    log.push_back(usage);
    return;
  }
  double targetYd3 = 0.0;
  bool previewOnly = false;
  bool haveTarget = false, haveTolerance = false, havePonding = false, haveMode = false, haveTime = false;
  bool haveDrainage = false, haveSpacing = false, haveSmooth = false;
  int answerNumber = 0;
  // Settings not typed come from the group's last Apply, so a typed rerun repeats what the window last did.
  CadGradingOptimizeSettings options;
  if (const int gi = FindSurfaceIndex(st, f[1]); gi >= 0 && st.drawing.cadSurfaces[static_cast<size_t>(gi)].gradingGroup)
    options = st.drawing.cadSurfaces[static_cast<size_t>(gi)].gradingOptimize;
  // "Tolerance 0.5" or "Ponding 0.1": a keyword, then a number that must be in range.
  const auto keyed = [](const std::string& word, const std::string& key, double* value) {
    return word.rfind(key + " ", 0) == 0 && ParseFiniteNumbers(word.substr(key.size() + 1), 1, value);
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
    } else if (!haveTime && keyed(word, "time", &value)) {
      if (value <= 0.0 || value > 3600.0) {
        log.push_back("GRADINGOPTIMIZE - the search time must be above 0 and at most 3600 s.");
        return;
      }
      options.searchSeconds = value;
      haveTime = true;
    } else if (answerNumber == 0 && keyed(word, "answer", &value)) {
      if (value != 1.0 && value != 2.0 && value != 3.0) {
        log.push_back("GRADINGOPTIMIZE - Answer is 1, 2 or 3.");
        return;
      }
      answerNumber = static_cast<int>(value);
    } else if ((word == "drainage" || word == "drainage off") && !haveDrainage) {
      options.drainage = word == "drainage";
      haveDrainage = true;
    } else if (!haveSpacing && keyed(word, "spacing", &value)) {
      if (value < 1.0 || value > 1000.0) {
        log.push_back("GRADINGOPTIMIZE - the drainage spacing must be from 1 to 1000 ft.");
        return;
      }
      options.drainageSpacingFt = value;
      haveSpacing = true;
    } else if (!haveSmooth && keyed(word, "smooth", &value)) {
      if (value < 0.0 || value > 1.0) {
        log.push_back("GRADINGOPTIMIZE - Smooth is from 0 to 1.");
        return;
      }
      options.drainageSmoothness = value;
      haveSmooth = true;
    } else if (word == "balance" && !haveTarget) {
      haveTarget = true;
    } else if (!haveTarget && ParseFiniteNumber(f[i], &targetYd3)) {
      haveTarget = true;
    } else {
      log.push_back("GRADINGOPTIMIZE - \"" + f[i] + "\" is not a target net volume, Preview, Rigid, Redaylight, Tolerance, Ponding, Time, "
                    "Answer, Drainage, Spacing or Smooth.");
      log.push_back(usage);
      return;
    }
  }

  const Solved solved = Solve(st, f[0], f[1], targetYd3, options);
  GradingSearchResult r = solved.search;
  if (!r.succeeded) {
    log.push_back("GRADINGOPTIMIZE - nothing changed. " + r.message);
    return;
  }
  const size_t pick = answerNumber > 0 ? static_cast<size_t>(answerNumber - 1) : 0;
  if (pick >= r.answers.size()) {
    log.push_back("GRADINGOPTIMIZE - nothing changed; the search found " + std::to_string(r.answers.size()) +
                  " different answer" + (r.answers.size() == 1 ? "" : "s") + ".");
    return;
  }
  std::vector<GradingDrainedAnswer> drained;
  if (options.drainage) {
    for (const auto& answer : r.answers)
      drained.push_back(DrainGradingAnswer(*solved.plan, *solved.in.ground, answer, r.targetNetFt3, options, nullptr));
    std::stable_sort(drained.begin(), drained.end(), GradingDrainedBetter);
    for (size_t i = 0; i < drained.size(); ++i) r.answers[i] = drained[i].answer;
  }
  FinishGradingOptimization(st, f[1], *solved.plan, *solved.in.ground, r, pick, options, previewOnly, log,
                            drained.empty() ? nullptr : drained[pick].outcome.get());
}

namespace {

// The drained group judged as Drainage judges it: the plan's rules and the default Valley rule.
std::vector<GradingRuleStatus> JudgeDrained(const GradingOptimizationPlan& plan, const GradingDrainageOutcome& d,
                                            const CadTin& ground, const CadGradingOptimizeSettings& settings) {
  const std::vector<GradingResolvedRule> rules = GradingDrainageRules(plan);
  return JudgeGradingTrial(plan, d.trial, ground, settings.pondingMinDepthFt,
                           GoSurvey::Terrain::kGradingOptimizationPictureCells, &rules);
}

}  // namespace

bool GradingDrainedBetter(const GradingDrainedAnswer& a, const GradingDrainedAnswer& b) {
  if (a.ran != b.ran) return a.ran;
  if (a.meetsNet != b.meetsNet) return a.meetsNet;
  if (!a.meetsNet && a.netMissFt3 != b.netMissFt3) return a.netMissFt3 < b.netMissFt3;
  if ((a.points == a.draining) != (b.points == b.draining)) return a.points == a.draining;
  return GradingAnswerBetter(a.answer, b.answer);
}

GradingDrainedAnswer DrainGradingAnswer(const GradingOptimizationPlan& plan, const CadTin& ground,
                                        const GradingAnswer& answer, double targetNetFt3,
                                        const CadGradingOptimizeSettings& settings, const std::atomic<bool>* cancel) {
  GradingDrainedAnswer out;
  out.answer = answer;
  out.outcome = std::make_shared<const GradingDrainageOutcome>(
      DrainGradingGroup(plan, ground, answer.move, targetNetFt3, settings, cancel));
  const auto& d = *out.outcome;
  if (!d.ran) {
    out.report.push_back("GRADINGOPTIMIZE - Drainage could not run: " + d.message);
    return out;
  }
  out.ran = true;
  out.netMissFt3 = std::abs(targetNetFt3 - d.volumes.netFt3);
  out.meetsNet = d.volumes.overlapped && out.netMissFt3 <= settings.toleranceFt3;
  out.answer.cutFt3 = d.volumes.cutFt3;
  out.answer.fillFt3 = d.volumes.fillFt3;
  out.answer.netFt3 = d.volumes.netFt3;
  out.answer.rules = JudgeDrained(plan, d, ground, settings);
  TallyGradingRules(&out.answer);
  out.tin = d.trial.tin;
  for (const GradingDrainedMember& m : d.members) {
    out.valleys.insert(out.valleys.end(), m.valleys.begin(), m.valleys.end());
    out.ridges.insert(out.ridges.end(), m.ridges.begin(), m.ridges.end());
    out.points += m.points;
    out.draining += m.draining;
  }
  ReportDrainage(d, plan, out.report);
  return out;
}

void FinishGradingOptimization(AppCommandState& st, const std::string& groupName, const GradingOptimizationPlan& plan,
                               const CadTin& ground, const GradingSearchResult& r, size_t pick,
                               const CadGradingOptimizeSettings& options, bool previewOnly,
                               std::vector<std::string>& log, const GradingDrainageOutcome* prepared) {
  const int found = FindSurfaceIndex(st, groupName);
  if (found < 0 || pick >= r.answers.size()) {
    log.push_back(found < 0 ? "GRADINGOPTIMIZE - nothing changed; no grading group named \"" + groupName + "\"."
                            : std::string("GRADINGOPTIMIZE - nothing changed; that answer is not on the list."));
    return;
  }
  GradingAnswer answer = r.answers[pick];
  const int p = st.displayLinearPrecision;
  const size_t groupIx = static_cast<size_t>(found);
  const std::string groupLabel = st.drawing.cadSurfaces[groupIx].name;
  // ADR-0020: Drainage regrades the answer's Auto infills point by point; its volumes are the ones reported.
  std::optional<GradingDrainageOutcome> computed;
  const GradingDrainageOutcome* drained = nullptr;
  if (options.drainage) {
    if (!prepared) {
      computed = DrainGradingGroup(plan, ground, answer.move, r.targetNetFt3, options, nullptr);
      prepared = &*computed;
    }
    drained = prepared;
    if (!drained->ran) {
      log.push_back("GRADINGOPTIMIZE - nothing changed; Drainage could not run: " + drained->message);
      return;
    }
    answer.cutFt3 = drained->volumes.cutFt3;
    answer.fillFt3 = drained->volumes.fillFt3;
    answer.netFt3 = drained->volumes.netFt3;
    if (!previewOnly && (!drained->volumes.overlapped ||
                         std::abs(r.targetNetFt3 - answer.netFt3) > options.toleranceFt3)) {
      log.push_back("GRADINGOPTIMIZE - nothing changed; the drainage answer misses the net target.");
      ReportDrainage(*drained, plan, log);
      return;
    }
  }
  // One unit that only shifts is one number, said as before; anything else is said unit by unit.
  double dz = 0.0;
  const bool shift = GradingMoveIsShift(plan, answer.move, &dz);
  const bool still = !drained && (shift ? dz == 0.0 : answer.changeFt == 0.0);
  const auto judge = [&] {
    return drained ? JudgeDrained(plan, *drained, ground, options)
                   : JudgeGradingPlanAt(plan, answer.move, ground, options.pondingMinDepthFt);
  };
  // What the answer does, as an order and as done: "raise by 0.5 ft", "move", and with Drainage "... and regrade".
  std::string doing, done;
  if (!shift) {
    doing = "move", done = "moved";
  } else if (dz != 0.0) {
    const std::string by = " by " + FormatLinear(std::abs(dz), p) + " ft";
    doing = (dz > 0.0 ? "raise" : "lower") + by, done = (dz > 0.0 ? "raised" : "lowered") + by;
  }
  if (drained) {
    doing = doing.empty() ? "regrade" : doing + " and regrade";
    done = done.empty() ? "regraded" : done + " and regraded";
  }
  const bool customTolerance =
      std::abs(options.toleranceFt3 - GoSurvey::Terrain::kGradingOptimizationToleranceFt3) > 1e-9;
  const std::string volumes = VolumesText(answer, p) + " (target " + FormatVolumeYd3(r.targetNetFt3, p) +
                              (customTolerance ? " within " + FormatVolumeYd3(options.toleranceFt3, p) : "") + ").";
  const auto describe = [&] {
    if (!shift)
      for (const std::string& line : DescribeGradingMove(plan, answer.move, p)) log.push_back("GRADINGOPTIMIZE -   " + line);
    if (r.answers.size() > 1)
      log.push_back("GRADINGOPTIMIZE - answer " + std::to_string(pick + 1) + " of " + std::to_string(r.answers.size()) +
                    " from " + std::to_string(r.evaluations) + " tries; Answer <n> shows another.");
  };
  if (previewOnly || still) {
    log.push_back("GRADINGOPTIMIZE - \"" + groupLabel + "\" " +
                  (still ? std::string("already meets the target: ") : doing + ": ") + volumes +
                  (previewOnly && !still ? " Preview only; nothing changed." : ""));
    describe();
    if (drained) ReportDrainage(*drained, plan, log);
    ReportRules(judge(), log);
    // Members move differently (Fixed, re-run slopes), so measure the moved group itself.
    if (const std::shared_ptr<const CadTin> design =
            drained ? drained->trial.tin : BuildMovedGradingGroup(plan, answer.move, nullptr))
      if (const std::string warning = PondingWarning(st, ground, *design, 0.0, options.pondingMinDepthFt);
          !warning.empty())
        log.push_back(warning);
    return;
  }
  if (st.drawing.cadSurfaces[groupIx].dataShortcutReadOnly) {
    log.push_back("GRADINGOPTIMIZE - nothing changed; \"" + groupLabel +
                  "\" is a data shortcut. Open its source drawing to move it.");
    return;
  }

  // ADR-0019: an answer that breaks a rule may still be applied; the report says which and by how much.
  const std::vector<GradingRuleStatus> statuses = judge();
  if (!ApplyGradingOptimization(st, groupIx, plan, answer.move, options, log, drained)) return;
  log.push_back("GRADINGOPTIMIZE - \"" + groupLabel + "\" " + done + ": " + volumes);
  describe();
  if (drained) ReportDrainage(*drained, plan, log);
  ReportRules(statuses, log);
  const GradingPlanCounts counts = CountGradingPlan(plan);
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
    if (const std::string warning = PondingWarning(st, ground, *g.tin, 0.0, options.pondingMinDepthFt);
        !warning.empty())
      log.push_back(warning);
}
