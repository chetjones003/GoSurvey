// ADR-0017: Grading Optimization moves a grading group's source feature lines and re-runs their side slopes.
//
// A plan resolves the group's sources once, on the UI thread, into plain data. A trial then raises every member by
// one offset, re-runs each member's daylight against its own target exactly as GRADING would, and builds the group
// surface, all without touching drawing state, so the window can run trials on a worker. Apply runs the winning trial
// again and writes it back to the feature lines and the group as one undo step.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingDaylight.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Terrain/gradingoptimize.hpp>
#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

/// A daylight target surface, owned so a worker can query it after the drawing moves on.
struct RedaylightTarget {
  std::shared_ptr<const CadTin> tin;
  std::vector<float> gridZ;
  std::unique_ptr<ISurfaceQuery> query;
  DaylightSearch search;
};

std::shared_ptr<const RedaylightTarget> MakeTarget(const AppCommandState& st, const CadSurface& s) {
  auto t = std::make_shared<RedaylightTarget>();
  t->search = GradingDaylightSearch(&s);
  if ((s.kind == SurfaceKind::Grid || s.kind == SurfaceKind::GridVolume) &&
      GridIndexValid(s.gridCols, s.gridRows, s.gridZ)) {
    t->gridZ = s.gridZ;
    t->query = std::make_unique<GridSurfaceQuery>(s.gridOriginX - st.drawing.worldDocumentOriginX,
                                                  s.gridOriginY - st.drawing.worldDocumentOriginY, s.gridSpacingX,
                                                  s.gridSpacingY, s.gridCols, s.gridRows, t->gridZ);
  } else if (s.tin) {
    t->tin = s.tin;
    t->query = std::make_unique<TinSurfaceQuery>(t->tin->vertsXyz, t->tin->indices);
  } else {
    return nullptr;
  }
  return t;
}

/// Feature line \p id's vertices, drawing-local, or false when it is not a feature line with at least two.
bool FeatureLineXyz(const AppCommandState& st, std::uint64_t id, std::vector<double>* xyz, bool* closed,
                    size_t* index = nullptr) {
  const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, id);
  if (ix < 0 || static_cast<size_t>(ix) + 1 >= st.drawing.featureLineOffsets.size()) return false;
  const size_t li = static_cast<size_t>(ix);
  const int a = st.drawing.featureLineOffsets[li], b = st.drawing.featureLineOffsets[li + 1];
  if (b - a < 2) return false;
  xyz->assign(st.drawing.featureLineVerts.begin() + static_cast<std::ptrdiff_t>(a) * 3,
              st.drawing.featureLineVerts.begin() + static_cast<std::ptrdiff_t>(b) * 3);
  *closed = li < st.drawing.featureLineClosed.size() && st.drawing.featureLineClosed[li] != 0;
  if (index) *index = li;
  return true;
}

std::string FeatureLineName(const AppCommandState& st, std::uint64_t id) {
  const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, id);
  if (ix >= 0 && static_cast<size_t>(ix) < st.drawing.featureLineInfo.size() &&
      !st.drawing.featureLineInfo[static_cast<size_t>(ix)].name.empty())
    return st.drawing.featureLineInfo[static_cast<size_t>(ix)].name;
  return "grading " + std::to_string(id);
}

std::vector<double> Raised(std::vector<double> xyz, double offset) {
  for (size_t z = 2; z < xyz.size(); z += 3) xyz[z] += offset;
  return xyz;
}

}  // namespace

struct GradingRedaylightPlan {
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
  std::vector<CadGradingGroupMember> members;  ///< as stored; a trial starts from these
  std::vector<Graded> graded;
  std::vector<Linked> linked;
  std::vector<std::uint64_t> raisedLines;  ///< feature lines whose every elevation moves by the offset
  int hardEdges = 0;                       ///< members that keep their footprint: no grading to re-run
};

namespace {

/// One trial: the group's members moved by an offset, the rebuilt daylight lines and the surface they build.
struct RedaylightTrial {
  std::vector<CadGradingGroupMember> members;
  std::vector<std::vector<double>> daylights;  ///< parallel to plan.graded, drawing-local
  std::shared_ptr<CadTin> tin;
};

bool RunTrial(const GradingRedaylightPlan& plan, double offset, RedaylightTrial* trial, std::string* why) {
  trial->members = plan.members;
  trial->daylights.assign(plan.graded.size(), {});
  std::vector<bool> done(plan.members.size(), false);
  for (size_t g = 0; g < plan.graded.size(); ++g) {
    const auto& graded = plan.graded[g];
    const std::vector<double> baseline = Raised(graded.baselineLocal, offset);
    GradingDaylightLine line;
    const DaylightSearch search = graded.target ? graded.target->search : GradingDaylightSearch(nullptr);
    if (!ComputeGradingDaylightLine(graded.def, graded.target ? graded.target->query.get() : nullptr, search,
                                    baseline, graded.closed, &line) ||
        line.skippedAny() || line.xyz.size() != baseline.size()) {
      if (why) {
        *why = "the side slopes of \"" + graded.name + "\" no longer reach the ground at every station";
        if (line.offSurface > 0) *why += " (" + std::to_string(line.offSurface) + " run past the surface edge)";
        else if (line.neverMet > 0) *why += " (" + std::to_string(line.neverMet) + " never meet it)";
        *why += ". Use Rigid to keep the footprints.";
      }
      return false;
    }
    trial->members[graded.member].strips = std::make_shared<const std::vector<std::vector<double>>>(
        GradingMemberStrips(baseline, line.xyz, graded.closed));
    trial->daylights[g] = std::move(line.xyz);
    done[graded.member] = true;
  }
  for (const auto& link : plan.linked) {
    const auto& graded = plan.graded[link.graded];
    std::vector<double> ring = link.baseline ? Raised(graded.baselineLocal, offset) : trial->daylights[link.graded];
    trial->members[link.member].strips =
        std::make_shared<const std::vector<std::vector<double>>>(std::vector<std::vector<double>>{std::move(ring)});
    done[link.member] = true;
  }
  for (size_t m = 0; m < trial->members.size(); ++m) {
    if (done[m] || !trial->members[m].strips) continue;
    auto strips = *trial->members[m].strips;
    for (auto& strip : strips) strip = Raised(std::move(strip), offset);
    trial->members[m].strips = std::make_shared<const std::vector<std::vector<double>>>(std::move(strips));
  }
  std::string buildWhy;
  trial->tin = BuildGradingGroupTin(trial->members, plan.originX, plan.originY, &buildWhy);
  if (!trial->tin && why) *why = "the moved group could not be built: " + buildWhy + ".";
  return trial->tin != nullptr;
}

}  // namespace

std::shared_ptr<const GradingRedaylightPlan> PrepareGradingRedaylight(const AppCommandState& st,
                                                                      const std::string& groupName,
                                                                      std::string* why) {
  const auto refuse = [why](std::string message) -> std::shared_ptr<const GradingRedaylightPlan> {
    if (why) *why = std::move(message);
    return nullptr;
  };
  const int groupIx = FindSurfaceIndex(st, groupName);
  if (groupIx < 0 || !st.drawing.cadSurfaces[static_cast<size_t>(groupIx)].gradingGroup)
    return refuse("No grading group named \"" + groupName + "\".");
  const CadSurface& group = st.drawing.cadSurfaces[static_cast<size_t>(groupIx)];
  const std::uint64_t groupId = static_cast<size_t>(groupIx) < st.drawing.cadSurfaceAttrs.size()
                                    ? st.drawing.cadSurfaceAttrs[static_cast<size_t>(groupIx)].id
                                    : 0;

  auto plan = std::make_shared<GradingRedaylightPlan>();
  plan->groupName = group.name;
  plan->originX = st.drawing.worldDocumentOriginX;
  plan->originY = st.drawing.worldDocumentOriginY;
  plan->members = group.gradingMembers;

  std::map<std::uint64_t, std::shared_ptr<const RedaylightTarget>> targets;
  const auto targetFor = [&](std::uint64_t surfaceId) -> std::shared_ptr<const RedaylightTarget> {
    if (surfaceId == 0 || surfaceId == groupId) return nullptr;
    if (const auto it = targets.find(surfaceId); it != targets.end()) return it->second;
    std::shared_ptr<const RedaylightTarget> made;
    for (size_t i = 0; i < st.drawing.cadSurfaces.size() && i < st.drawing.cadSurfaceAttrs.size(); ++i)
      if (st.drawing.cadSurfaceAttrs[i].id == surfaceId) made = MakeTarget(st, st.drawing.cadSurfaces[i]);
    targets[surfaceId] = made;
    return made;
  };
  const auto raise = [&](std::uint64_t id) {
    std::vector<double> xyz;
    bool closed = false;
    if (FeatureLineXyz(st, id, &xyz, &closed) &&
        std::find(plan->raisedLines.begin(), plan->raisedLines.end(), id) == plan->raisedLines.end())
      plan->raisedLines.push_back(id);
  };

  // Gradings first, so infills can find the lines they follow.
  for (size_t m = 0; m < group.gradingMembers.size(); ++m) {
    const auto& member = group.gradingMembers[m];
    if (member.infill) continue;
    const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, member.gradingId);
    const CadGradingDefinition* def =
        ix >= 0 && static_cast<size_t>(ix) < st.drawing.featureLineInfo.size() &&
                st.drawing.featureLineInfo[static_cast<size_t>(ix)].grading
            ? &*st.drawing.featureLineInfo[static_cast<size_t>(ix)].grading
            : nullptr;
    GradingRedaylightPlan::Graded graded;
    std::vector<double> daylight;
    bool daylightClosed = false;
    const bool usable =
        def && FeatureLineXyz(st, def->baselineId, &graded.baselineLocal, &graded.closed) &&
        FeatureLineXyz(st, member.gradingId, &daylight, &daylightClosed) &&
        daylight.size() == graded.baselineLocal.size() && daylightClosed == graded.closed;
    if (usable) graded.target = def->target == CadGradingDefinition::Target::Surface ? targetFor(def->surfaceId) : nullptr;
    if (!usable || (def->target == CadGradingDefinition::Target::Surface && !graded.target)) {
      // A hard edge: the member moves whole, footprint and all, as in v1.
      ++plan->hardEdges;
      raise(member.gradingId);
      if (def) raise(def->baselineId);
      continue;
    }
    graded.member = m;
    graded.daylightId = member.gradingId;
    graded.baselineId = def->baselineId;
    graded.name = FeatureLineName(st, member.gradingId);
    graded.def = *def;
    plan->graded.push_back(std::move(graded));
  }
  for (const auto& graded : plan->graded) raise(graded.baselineId);

  for (size_t m = 0; m < group.gradingMembers.size(); ++m) {
    const auto& member = group.gradingMembers[m];
    if (!member.infill) continue;
    bool linked = false;
    for (size_t g = 0; g < plan->graded.size() && !linked; ++g) {
      const auto& graded = plan->graded[g];
      if (member.gradingId != graded.baselineId && member.gradingId != graded.daylightId) continue;
      if (!graded.closed) break;  // an infill boundary must be a ring; leave it to move whole
      plan->linked.push_back({m, g, member.gradingId == graded.baselineId});
      linked = true;
    }
    if (!linked) raise(member.gradingId);
  }

  // A daylight line that some other member also moves would be moved twice: chained gradings need level B's
  // per-member moves.
  for (const auto& graded : plan->graded)
    if (std::find(plan->raisedLines.begin(), plan->raisedLines.end(), graded.daylightId) != plan->raisedLines.end())
      return refuse("\"" + graded.name +
                    "\" is also the baseline or boundary of another member. Re-daylight cannot move chained "
                    "gradings yet; use Rigid.");
  return plan;
}

std::shared_ptr<const CadTin> BuildRedaylightedGroup(const GradingRedaylightPlan& plan, double offsetFt,
                                                     std::string* why) {
  RedaylightTrial trial;
  if (!RunTrial(plan, offsetFt, &trial, why)) return nullptr;
  return trial.tin;
}

int RedaylightedGradingCount(const GradingRedaylightPlan& plan) { return static_cast<int>(plan.graded.size()); }

int RedaylightHardEdgeCount(const GradingRedaylightPlan& plan) { return plan.hardEdges; }

GoSurvey::Terrain::GradingOptimizationResult OptimizeRedaylightedGroup(
    const GradingRedaylightPlan& plan, const CadTin& ground, double targetNetFt3, double toleranceFt3,
    const std::atomic<bool>* cancel,
    const std::function<void(const GoSurvey::Terrain::GradingOptimizationStep&)>& onStep) {
  std::string lastWhy;
  const auto volumeAt = [&](double offset, SurfaceVolumeResult* volume) {
    RedaylightTrial trial;
    if (!RunTrial(plan, offset, &trial, &lastWhy)) return false;
    *volume = ComputeSurfaceVolume(ground.vertsXyz, ground.indices, trial.tin->vertsXyz,
                                                      trial.tin->indices);
    return true;
  };
  auto result = GoSurvey::Terrain::OptimizeGradingOffset(volumeAt, targetNetFt3, toleranceFt3, cancel, onStep);
  if (!result.succeeded && !result.cancelled && !lastWhy.empty()) {
    lastWhy[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(lastWhy[0])));
    result.message = lastWhy;
  }
  return result;
}

bool ApplyGradingRedaylight(AppCommandState& st, size_t groupIx, const GradingRedaylightPlan& plan, double offsetFt,
                            std::vector<std::string>& log) {
  RedaylightTrial trial;
  std::string why;
  if (!RunTrial(plan, offsetFt, &trial, &why)) {
    log.push_back("GRADINGOPTIMIZE - nothing changed; " + why);
    return false;
  }
  // The plan was made from this drawing a moment ago, but check every line it writes is still where it was.
  std::vector<size_t> raised, daylights;
  for (const std::uint64_t id : plan.raisedLines) {
    std::vector<double> xyz;
    bool closed = false;
    size_t li = 0;
    if (!FeatureLineXyz(st, id, &xyz, &closed, &li)) {
      log.push_back("GRADINGOPTIMIZE - nothing changed; a source feature line is gone.");
      return false;
    }
    raised.push_back(li);
  }
  for (size_t g = 0; g < plan.graded.size(); ++g) {
    std::vector<double> xyz;
    bool closed = false;
    size_t li = 0;
    if (!FeatureLineXyz(st, plan.graded[g].daylightId, &xyz, &closed, &li) ||
        xyz.size() != trial.daylights[g].size()) {
      log.push_back("GRADINGOPTIMIZE - nothing changed; the daylight line of \"" + plan.graded[g].name +
                    "\" changed.");
      return false;
    }
    daylights.push_back(li);
  }
  CadSurface candidate = st.drawing.cadSurfaces[groupIx];
  candidate.gradingMembers = std::move(trial.members);
  std::vector<std::string> buildLog;
  if (!BuildSurfaceFromSources(st, candidate, buildLog)) {
    for (const std::string& line : buildLog) log.push_back(line);
    log.push_back("GRADINGOPTIMIZE - nothing changed; the moved group could not be built.");
    return false;
  }

  PushUndoSnapshot(st, "Grading optimization");
  auto& verts = st.drawing.featureLineVerts;
  for (const size_t li : raised)
    for (int v = st.drawing.featureLineOffsets[li]; v < st.drawing.featureLineOffsets[li + 1]; ++v)
      verts[static_cast<size_t>(v) * 3 + 2] += offsetFt;
  for (size_t g = 0; g < daylights.size(); ++g)
    std::copy(trial.daylights[g].begin(), trial.daylights[g].end(),
              verts.begin() + static_cast<std::ptrdiff_t>(st.drawing.featureLineOffsets[daylights[g]]) * 3);
  st.drawing.cadSurfaces[groupIx] = std::move(candidate);
  BumpCadGpuCache(st);
  MarkVolumeSurfacesDirtyForParent(st, st.drawing.cadSurfaces[groupIx].name);
  RefreshSurfaceDependentsAfterReplacement(st, groupIx, log);  // labels, profiles, draped entities follow
  st.drawing.cadSurfaces[groupIx].builtAtRevision = st.cadGpuRevision;
  return true;
}
