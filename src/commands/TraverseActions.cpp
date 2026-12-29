#include "TraverseActions.hpp"
#include "CadCommands.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include <cmath>
#include <string>
#include <algorithm>
#include <limits>
#include <unordered_set>

namespace {
bool ValidResult(const LsaResult& result) {
  if (!result.ok || result.stationIds.size() != result.adjEasting.size() ||
      result.stationIds.size() != result.adjNorthing.size() ||
      (TraverseAdjustmentHasElevations(result) && result.stationIds.size() != result.adjElevation.size())) return false;
  for (std::size_t i = 0; i < result.stationIds.size(); ++i)
    if (!std::isfinite(result.adjEasting[i]) || !std::isfinite(result.adjNorthing[i]) ||
        (TraverseAdjustmentHasElevations(result) && !std::isfinite(result.adjElevation[i]))) return false;
  return true;
}
}

bool TraverseAdjustmentHasElevations(const LsaResult& result) {
  return result.usedGpsVectors || std::any_of(result.measResiduals.begin(), result.measResiduals.end(), [](const auto& residual) {
    return residual.kind == LsaMeasKind::Vertical || residual.kind == LsaMeasKind::GpsUp ||
        residual.kind == LsaMeasKind::CoordUp || residual.kind == LsaMeasKind::Zenith;
  });
}

bool AcceptTraverseAdjustment(TraverseData& data, const LsaResult& result, std::string& error) {
  if (!ValidResult(result)) { error = "The adjustment has no valid, complete coordinate solution."; return false; }
  for (std::size_t i = 0; i < result.stationIds.size(); ++i) {
    // Side shots hang off the station they were taken from, so they move with it.
    for (const auto& leg : data.legs) {
      if (leg.stationId != result.stationIds[i] || !leg.computed) continue;
      for (auto& shot : data.sideShots) {
        if (shot.atStationId != leg.stationId || !shot.computed) continue;
        shot.computedEasting += result.adjEasting[i] - leg.computedEasting;
        shot.computedNorthing += result.adjNorthing[i] - leg.computedNorthing;
        if (TraverseAdjustmentHasElevations(result)) shot.computedElevation += result.adjElevation[i] - leg.computedElevation;
      }
      break;
    }
    for (auto& leg : data.legs) {
      if (leg.stationId != result.stationIds[i]) continue;
      leg.computedEasting = result.adjEasting[i];
      leg.computedNorthing = result.adjNorthing[i];
      if (TraverseAdjustmentHasElevations(result)) leg.computedElevation = result.adjElevation[i];
    }
  }
  error.clear();
  return true;
}

int CommitTraverseToDrawing(AppCommandState& state, const TraverseData& data,
                            const LsaResult* accepted, std::vector<std::string>& log) {
  if (accepted && !ValidResult(*accepted)) { log.push_back("TRAVERSE: invalid adjustment; no points committed."); return 0; }
  if (state.activeDrawingIdx < FirstDrawingTabIndex() || state.activeDrawingIdx >= static_cast<int>(state.drawingTabs.size())) {
    log.push_back("TRAVERSE: open a drawing before committing points."); return 0;
  }
  const auto projectUid = state.drawingTabs[state.activeDrawingIdx].projectUid;
  for (const auto& project : state.openProjects)
    if (project.uid == projectUid && project.readOnly) { log.push_back("TRAVERSE: the project is read-only; no points committed."); return 0; }
  struct Point { int id; double e, n, z; std::string name; std::string timestampIso; int shotOrder = 0; int setupNumber = 0; };
  std::vector<Point> points;
  std::unordered_set<int> ids;
  std::unordered_set<std::string> names;
  auto append = [&](int id, double e, double n, double z, const std::string& ts = {}, int order = 0, int setupNum = 0) {
    if (!std::isfinite(e) || !std::isfinite(n) || !std::isfinite(z)) return false;
    if (accepted) for (std::size_t i = 0; i < accepted->stationIds.size(); ++i) {
      if (accepted->stationIds[i] != id) continue;
      e = accepted->adjEasting[i]; n = accepted->adjNorthing[i];
      if (TraverseAdjustmentHasElevations(*accepted)) z = accepted->adjElevation[i];
      break;
    }
    if (!ids.insert(id).second) {
      auto existing = std::find_if(points.begin(), points.end(), [id](const Point& p) { return p.id == id; });
      if (existing != points.end()) {
        if (existing->timestampIso.empty() && !ts.empty()) existing->timestampIso = ts;
        if (existing->shotOrder <= 0 && order > 0) existing->shotOrder = order;
        if (existing->setupNumber <= 0 && setupNum > 0) existing->setupNumber = setupNum;
      }
      return true;
    }
    const std::string* name = TraverseStationName(data, id);
    if (name && !name->empty()) names.insert(*name);
    points.push_back({id, e, n, z, name && *name != std::to_string(id) ? *name : std::string(), ts, order, setupNum});
    return true;
  };
  bool valid = false;
  for (const auto& leg : data.legs) valid |= leg.computed;
  for (const auto& vector : data.gpsVectors) valid |= vector.computed;
  if (accepted) valid |= !accepted->stationIds.empty();
  if (!valid) { log.push_back("TRAVERSE: compute a valid traverse before committing points."); return 0; }
  if (data.networkStations.empty() || !data.legs.empty())
    valid = append(data.startStationId, data.startEasting, data.startNorthing, data.startElevation);
  for (const auto& station : data.networkStations)
    if (station.easting.present && station.northing.present)
      valid &= append(station.id, station.easting.value, station.northing.value,
          station.elevation.present ? station.elevation.value : 0.0);
  for (const auto& leg : data.legs) if (leg.computed)
    valid &= append(leg.stationId, leg.computedEasting, leg.computedNorthing, leg.computedElevation,
                    leg.timestampIso, leg.sourceOrder, leg.setupNumber);
  // A tie is one mark sighted from several setups, and each sight has its own id. The adjusted position
  // goes in first; the other sights of that mark are checks, not more points.
  if (accepted) for (const auto& shot : data.sideShots)
    if (shot.computed && std::find(accepted->stationIds.begin(), accepted->stationIds.end(), shot.stationId) != accepted->stationIds.end())
      valid &= append(shot.stationId, shot.computedEasting, shot.computedNorthing, shot.computedElevation,
                      shot.timestampIso, shot.sourceOrder, shot.setupNumber);
  for (const auto& shot : data.sideShots) if (shot.computed) {
    const std::string* name = TraverseStationName(data, shot.stationId);
    if (name && names.count(*name)) continue;
    valid &= append(shot.stationId, shot.computedEasting, shot.computedNorthing, shot.computedElevation,
                    shot.timestampIso, shot.sourceOrder, shot.setupNumber);
  }
  for (const auto& vector : data.gpsVectors) if (vector.computed)
    valid &= append(vector.toStationId, vector.computedToEasting, vector.computedToNorthing, vector.computedToElevation);
  if (accepted) for (std::size_t i = 0; i < accepted->stationIds.size(); ++i)
    valid &= append(accepted->stationIds[i], accepted->adjEasting[i], accepted->adjNorthing[i],
        TraverseAdjustmentHasElevations(*accepted) ? accepted->adjElevation[i] : data.startElevation);
  if (!valid) { log.push_back("TRAVERSE: nonfinite station coordinate; no points committed."); return 0; }
  const auto options = state.drawing.createPointsOpts;
  PushUndoSnapshot(state, "Traverse commit");  // the undo frame carries the point numbering too
  state.drawing.createPointsOpts.sequentialNumbering = false;
  state.drawing.createPointsOpts.duplicatePolicy = SurveyDuplicatePolicy::Renumber;
  const auto before = state.drawing.surveyPoints.size();
  int maxOrder = 0;
  int maxSetup = 0;
  for (const auto& sp : state.drawing.surveyPoints) {
    maxOrder = std::max(maxOrder, sp.shotOrder);
    maxSetup = std::max(maxSetup, sp.setupNumber);
  }
  for (const auto& s : state.drawing.fieldToFinish.rawObservations.setups) {
    maxSetup = std::max(maxSetup, s.setupNumber);
  }
  if (maxOrder > std::numeric_limits<int>::max() - static_cast<int>(points.size()) - 1024) {
    maxOrder = 0;
    for (auto& sp : state.drawing.surveyPoints) {
      if (sp.shotOrder > 0) sp.shotOrder = ++maxOrder;
    }
  }
  const int orderOffset = maxOrder;
  const int setupOffset = std::min(maxSetup, std::numeric_limits<int>::max() / 2);
  for (const auto& point : points) {
    state.drawing.createPointsOpts.startNumber = point.id;
    state.drawing.createPointsNextId = point.id;
    state.drawing.createPointsOpts.defaultDescription = point.name.empty() ? options.defaultDescription : point.name;
    const std::size_t countBefore = state.drawing.surveyPoints.size();
    TryPlaceSurveyPoint(state, point.e - state.drawing.worldDocumentOriginX,
        point.n - state.drawing.worldDocumentOriginY, point.z, log, false);
    if (state.drawing.surveyPoints.size() > countBefore) {
      SurveyPoint& added = state.drawing.surveyPoints.back();
      if (!point.timestampIso.empty()) added.capturedAtIso = point.timestampIso;
      if (point.shotOrder > 0 && point.shotOrder <= std::numeric_limits<int>::max() - orderOffset) {
        added.shotOrder = point.shotOrder + orderOffset;
      }
      if (point.setupNumber > 0 && point.setupNumber <= std::numeric_limits<int>::max() - setupOffset) {
        added.setupNumber = point.setupNumber + setupOffset;
      }
    }
  }
  state.drawing.createPointsOpts = options;
  const int count = static_cast<int>(state.drawing.surveyPoints.size() - before);
  log.push_back("TRAVERSE: committed " + std::to_string(count) + " survey points to the drawing.");
  return count;
}
