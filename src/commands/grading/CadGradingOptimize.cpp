// Issue #813: GRADINGOPTIMIZE, the command behind Home > Optimize > Grading Optimization.

#include "CadCommandsInternal.hpp"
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

bool ParseFiniteNumber(const std::string& text, double* out) {
  if (text.empty()) return false;
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0' || !std::isfinite(value)) return false;
  *out = value;
  return true;
}

GradingOptimizationResult Solve(const AppCommandState& st, const std::string& groundName, const std::string& groupName,
                                double targetNetYd3) {
  GradingOptimizationInputs in;
  std::string why;
  if (!PrepareGradingOptimization(st, groundName, groupName, targetNetYd3, &in, &why)) return Refuse(why);
  return GoSurvey::Terrain::OptimizeGradingElevationOffset(in.ground->vertsXyz, in.ground->indices,
                                                           in.design->vertsXyz, in.design->indices, in.targetNetFt3);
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

// A warning when the moved group leaves water standing, or empty when it drains. The window draws the same check.
std::string PondingWarning(const AppCommandState& st, const std::string& ground, const std::string& group,
                           double offset) {
  GradingOptimizationInputs in;
  if (!PrepareGradingOptimization(st, ground, group, 0.0, &in, nullptr)) return {};
  const auto picture = GoSurvey::Terrain::PictureGradingOptimization(
      in.ground->vertsXyz, in.ground->indices, in.design->vertsXyz, in.design->indices,
      GoSurvey::Terrain::kGradingOptimizationPictureCells, GoSurvey::Terrain::kGradingOptimizationSectionSamples);
  const auto ponding = GoSurvey::Terrain::FindGradingPonding(picture, offset);
  if (ponding.ponds.empty()) return {};
  const auto& deepest = ponding.ponds.front();
  const size_t n = ponding.ponds.size();
  return "GRADINGOPTIMIZE - warning: the result holds water in " + std::to_string(n) + " low area" +
         (n == 1 ? "" : "s") + "; the deepest is " +
         FormatLinear(deepest.maxDepthFt, std::min(st.displayLinearPrecision, 2)) + " ft over " +
         FormatLinear(deepest.areaFt2, 0) + " ft2. Add an outlet or a catch basin, or regrade.";
}

}  // namespace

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
      "GRADINGOPTIMIZE - usage: GRADINGOPTIMIZE <ground surface>, <grading group>[, <target net yd3>][, Preview]. "
      "The target is fill minus cut; leave it out to balance.";
  const std::vector<std::string> f = SplitCommaFields(args);
  if (f.size() < 2 || f.size() > 4 || f[0].empty() || f[1].empty()) {
    log.push_back(usage);
    return;
  }
  double targetYd3 = 0.0;
  bool previewOnly = false;
  bool haveTarget = false;
  for (size_t i = 2; i < f.size(); ++i) {
    const std::string word = StringUtil::toLowerAsciiCopy(f[i]);
    if (word == "preview" && !previewOnly) {
      previewOnly = true;
    } else if (word == "balance" && !haveTarget) {
      haveTarget = true;
    } else if (!haveTarget && ParseFiniteNumber(f[i], &targetYd3)) {
      haveTarget = true;
    } else {
      log.push_back("GRADINGOPTIMIZE - \"" + f[i] + "\" is not a target net volume or Preview.");
      log.push_back(usage);
      return;
    }
  }

  const GradingOptimizationResult r = Solve(st, f[0], f[1], targetYd3);
  if (!r.succeeded) {
    log.push_back("GRADINGOPTIMIZE - nothing changed. " + r.message);
    return;
  }
  const int p = st.displayLinearPrecision;
  const size_t groupIx = static_cast<size_t>(FindSurfaceIndex(st, f[1]));
  const std::string groupLabel = st.drawing.cadSurfaces[groupIx].name;
  const SolveSummary summary = Summarize(r, p);
  const std::string volumes = summary.volumes + " (target " + FormatVolumeYd3(r.targetNetFt3, p) + ").";
  if (previewOnly || r.elevationOffset == 0.0) {
    log.push_back("GRADINGOPTIMIZE - \"" + groupLabel + "\" " +
                  (r.elevationOffset == 0.0 ? std::string("already meets the target: ") : summary.move + ": ") +
                  volumes + (previewOnly && r.elevationOffset != 0.0 ? " Preview only; nothing changed." : ""));
    if (const std::string warning = PondingWarning(st, f[0], f[1], r.elevationOffset); !warning.empty())
      log.push_back(warning);
    return;
  }
  if (st.drawing.cadSurfaces[groupIx].dataShortcutReadOnly) {
    log.push_back("GRADINGOPTIMIZE - nothing changed; \"" + groupLabel +
                  "\" is a data shortcut. Open its source drawing to move it.");
    return;
  }

  // Shift every baked member strip, then rebuild the group from them, so the saved members and the
  // TIN agree. A failed rebuild leaves the drawing as it was.
  CadSurface candidate = st.drawing.cadSurfaces[groupIx];
  for (CadGradingGroupMember& member : candidate.gradingMembers) {
    if (!member.strips) continue;  // the build below refuses a member with no strips
    auto strips = *member.strips;
    for (auto& strip : strips)
      for (size_t z = 2; z < strip.size(); z += 3) strip[z] += r.elevationOffset;
    member.strips = std::make_shared<const std::vector<std::vector<double>>>(std::move(strips));
  }
  std::vector<std::string> buildLog;
  if (!BuildSurfaceFromSources(st, candidate, buildLog)) {
    for (const std::string& line : buildLog) log.push_back(line);
    log.push_back("GRADINGOPTIMIZE - nothing changed; the moved group could not be built.");
    return;
  }

  PushUndoSnapshot(st, "Grading optimization");
  st.drawing.cadSurfaces[groupIx] = std::move(candidate);
  BumpCadGpuCache(st);
  MarkVolumeSurfacesDirtyForParent(st, groupLabel);
  RefreshSurfaceDependentsAfterReplacement(st, groupIx, log);  // labels, profiles, draped entities follow
  st.drawing.cadSurfaces[groupIx].builtAtRevision = st.cadGpuRevision;
  log.push_back("GRADINGOPTIMIZE - \"" + groupLabel + "\" " + (r.elevationOffset > 0.0 ? "raised" : "lowered") +
                summary.move.substr(summary.move.find(' ')) + ": " + volumes);
  // The group has moved, so measure it where it is now.
  if (const std::string warning = PondingWarning(st, f[0], f[1], 0.0); !warning.empty()) log.push_back(warning);
}
