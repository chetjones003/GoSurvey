// Issue #813: GRADINGOPTIMIZE, the command behind Home > Optimize > Grading Optimization.

#include "CadCommandsInternal.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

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

}  // namespace

GradingOptimizationResult PreviewGradingOptimization(const AppCommandState& st, const std::string& groundName,
                                                     const std::string& groupName, double targetNetYd3) {
  const int groupIx = FindSurfaceIndex(st, groupName);
  if (groupIx < 0) return Refuse("No grading group named \"" + groupName + "\".");
  const CadSurface& group = st.drawing.cadSurfaces[static_cast<size_t>(groupIx)];
  if (!group.gradingGroup) return Refuse("\"" + group.name + "\" is not a grading group.");
  if (!group.tin || group.lastBuildIncomplete)
    return Refuse("Grading group \"" + group.name + "\" is not built. Fix its members first.");

  const int groundIx = FindSurfaceIndex(st, groundName);
  if (groundIx < 0) return Refuse("No surface named \"" + groundName + "\".");
  if (groundIx == groupIx) return Refuse("Choose a ground surface other than the grading group.");
  const CadSurface& ground = st.drawing.cadSurfaces[static_cast<size_t>(groundIx)];
  if (!ground.tin) return Refuse("Surface \"" + ground.name + "\" has no triangulation yet.");

  if (!std::isfinite(targetNetYd3)) return Refuse("The target net volume must be a finite number.");
  return GoSurvey::Terrain::OptimizeGradingElevationOffset(ground.tin->vertsXyz, ground.tin->indices,
                                                           group.tin->vertsXyz, group.tin->indices,
                                                           targetNetYd3 * kCubicFeetPerCubicYard);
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

  const GradingOptimizationResult r = PreviewGradingOptimization(st, f[0], f[1], targetYd3);
  if (!r.succeeded) {
    log.push_back("GRADINGOPTIMIZE - nothing changed. " + r.message);
    return;
  }
  const int p = st.displayLinearPrecision;
  const size_t groupIx = static_cast<size_t>(FindSurfaceIndex(st, f[1]));
  const std::string groupLabel = st.drawing.cadSurfaces[groupIx].name;
  const std::string volumes = "cut " + FormatVolumeYd3(r.volumes.cutFt3, p) + ", fill " +
                              FormatVolumeYd3(r.volumes.fillFt3, p) + ", net " +
                              FormatVolumeYd3(r.volumes.netFt3, p) + " (target " +
                              FormatVolumeYd3(r.targetNetFt3, p) + ").";
  const std::string move = r.elevationOffset >= 0.0 ? "raise" : "lower";
  if (previewOnly || r.elevationOffset == 0.0) {
    log.push_back("GRADINGOPTIMIZE - " +
                  (r.elevationOffset == 0.0 ? std::string("\"" + groupLabel + "\" already meets the target: ")
                                            : move + " \"" + groupLabel + "\" by " +
                                                  FormatLinear(std::abs(r.elevationOffset), p) + ": ") +
                  volumes + (previewOnly && r.elevationOffset != 0.0 ? " Preview only; nothing changed." : ""));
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
  st.drawing.cadSurfaces[groupIx].builtAtRevision = st.cadGpuRevision;
  MarkVolumeSurfacesDirtyForParent(st, groupLabel);
  RefreshSurfaceDependentsAfterReplacement(st, groupIx, log);
  st.drawing.cadSurfaces[groupIx].builtAtRevision = st.cadGpuRevision;
  log.push_back("GRADINGOPTIMIZE - " + std::string(r.elevationOffset >= 0.0 ? "raised" : "lowered") + " \"" + groupLabel + "\" by " +
                FormatLinear(std::abs(r.elevationOffset), p) + ": " + volumes);
}
