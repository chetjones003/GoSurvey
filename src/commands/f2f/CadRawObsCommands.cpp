#include "f2f/CadRawObsCommands.hpp"

#include "CadCommandsInternal.hpp"
#include "ProjectPoints.hpp"
#include "engine/CommandRegistry.hpp"

#include <GoSurvey/Core/Units.hpp>
#include <GoSurvey/IO/Rw5RawObsImport.hpp>
#include <GoSurvey/Survey/RawObservations.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

namespace rawobs = GoSurvey::Survey::rawobs;
namespace rawio = GoSurvey::IO::rawobs;

namespace {

std::string CurrentIsoTimestamp() {
  const auto now = std::chrono::system_clock::now();
  const std::time_t tt = std::chrono::system_clock::to_time_t(now);
  std::tm tmBuf{};
#if defined(_WIN32)
  localtime_s(&tmBuf, &tt);
#else
  localtime_r(&tt, &tmBuf);
#endif
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
  return buf;
}

std::string ResolveUserName(const std::string& explicitUser) {
  if (!explicitUser.empty()) return explicitUser;
#if defined(_WIN32)
  char* buf = nullptr;
  std::size_t len = 0;
  if (_dupenv_s(&buf, &len, "USERNAME") == 0 && buf && buf[0] != '\0') {
    std::string out(buf);
    std::free(buf);
    return out;
  }
  if (buf) std::free(buf);
#else
  if (const char* u = std::getenv("USER"); u && u[0] != '\0') return u;
#endif
  return "Office";
}

bool PointMatchesLastApplied(const SurveyPoint& pt, const rawobs::RawShot& sh) {
  if (!sh.hasLastApplied) return true;
  constexpr double kTol = 1e-5;
  return std::fabs(pt.easting - sh.lastAppliedEasting) <= kTol &&
         std::fabs(pt.northing - sh.lastAppliedNorthing) <= kTol &&
         std::fabs(pt.elevation - sh.lastAppliedElevation) <= kTol;
}

/// Applies newly reduced coordinates from \p book onto drawing SurveyPoints, records per-point
/// deltas into \p auditEntry, rebuilds live F2F linework and linked TIN surfaces, and populates \p summary.
void RecomputeAndSyncDrawing(AppCommandState& st, bool overwriteHandEdited,
                             rawobs::RawObsAuditEntry* auditEntry,
                             RawObsRecomputeSummary* summary,
                             std::vector<std::string>* log) {
  auto& book = st.drawing.fieldToFinish.rawObservations;
  rawobs::ReduceRawObservations(book);

  std::unordered_map<int, std::size_t> ptIdxById;
  ptIdxById.reserve(st.drawing.surveyPoints.size());
  for (std::size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    ptIdxById[st.drawing.surveyPoints[i].id] = i;
  }

  for (rawobs::RawShot& sh : book.shots) {
    if (!sh.computed || sh.pointId <= 0) continue;
    const auto it = ptIdxById.find(sh.pointId);
    if (it == ptIdxById.end()) continue;
    SurveyPoint& pt = st.drawing.surveyPoints[it->second];

    const double dE = sh.computedEasting - pt.easting;
    const double dN = sh.computedNorthing - pt.northing;
    const double dZ = sh.computedElevation - pt.elevation;
    const double dist3d = std::sqrt(dE * dE + dN * dN + dZ * dZ);
    if (dist3d <= 1e-9) {
      sh.lastAppliedEasting = pt.easting;
      sh.lastAppliedNorthing = pt.northing;
      sh.lastAppliedElevation = pt.elevation;
      sh.hasLastApplied = true;
      continue;
    }

    const bool handEdited = !PointMatchesLastApplied(pt, sh);
    if (handEdited && !overwriteHandEdited) {
      if (summary) ++summary->skippedHandEdited;
      if (auditEntry) {
        rawobs::RawObsPointDelta delta;
        delta.pointId = sh.pointId;
        delta.pointName = sh.pointName;
        delta.dE = sh.computedEasting - sh.lastAppliedEasting;
        delta.dN = sh.computedNorthing - sh.lastAppliedNorthing;
        delta.dZ = sh.computedElevation - sh.lastAppliedElevation;
        delta.dist3d = std::sqrt(delta.dE * delta.dE + delta.dN * delta.dN + delta.dZ * delta.dZ);
        delta.skippedHandEdited = true;
        auditEntry->affectedPoints.push_back(std::move(delta));
      }
      continue;
    }

    pt.easting = sh.computedEasting;
    pt.northing = sh.computedNorthing;
    pt.elevation = sh.computedElevation;
    sh.lastAppliedEasting = pt.easting;
    sh.lastAppliedNorthing = pt.northing;
    sh.lastAppliedElevation = pt.elevation;
    sh.hasLastApplied = true;
    EnsureSurveyPointLabelMtext(st, it->second, nullptr);

    if (summary) {
      ++summary->pointsMoved;
      summary->maxDeltaZ = std::max(summary->maxDeltaZ, std::fabs(dZ));
      summary->maxDist3d = std::max(summary->maxDist3d, dist3d);
    }
    if (auditEntry) {
      rawobs::RawObsPointDelta delta;
      delta.pointId = sh.pointId;
      delta.pointName = sh.pointName;
      delta.dE = dE;
      delta.dN = dN;
      delta.dZ = dZ;
      delta.dist3d = dist3d;
      delta.skippedHandEdited = false;
      auditEntry->affectedPoints.push_back(std::move(delta));
    }
  }

  if (auditEntry) {
    book.auditTrail.push_back(std::move(*auditEntry));
  }

  RebuildFieldToFinish(st, log, /*forceEvenIfAutoOff=*/true);
  std::vector<std::string> surfLog;
  for (CadSurface& surf : st.drawing.cadSurfaces) {
    if ((surf.fieldToFinishBreaklines || surf.fieldToFinishPoints) && !surf.dataShortcutReadOnly) {
      BuildSurfaceFromSources(st, surf, log ? *log : surfLog);
      surf.builtAtRevision = st.cadGpuRevision;
    }
  }
  BumpCadGpuCache(st);
}

}  // namespace

std::string CurrentRawObsUserName() {
  return ResolveUserName({});
}

bool ImportRw5RawObservations(AppCommandState& st, const std::string& path, bool runAutoF2f,
                              std::vector<std::string>* log, std::string* err) {
  if (ActiveProjectPointsReadOnly(st)) {
    if (err) *err = "The active project is read-only; RW5 import is disabled.";
    if (log) log->push_back("IMPORTRW5 — project is read-only.");
    return false;
  }
  if (st.blockEditActive) {
    if (err) *err = "Close the block editor (BCLOSE) before importing RW5 raw observations.";
    if (log) log->push_back("IMPORTRW5 — close the block editor first (BCLOSE).");
    return false;
  }
  if (path.empty()) {
    if (err) *err = "No RW5 file path provided.";
    return false;
  }

  const double mpu = GoSurvey::Core::MetersPerInsUnit(st.drawing.drawingInsUnits, /*usSurveyFoot=*/false);
  rawobs::RawObservationBook book;
  std::string parseErr;
  const std::filesystem::path fsPath = std::filesystem::u8path(path);
  if (!rawio::ImportRw5RawObservationsFile(fsPath, mpu, &book, &parseErr)) {
    if (err) *err = parseErr;
    if (log) log->push_back("IMPORTRW5 — " + parseErr);
    return false;
  }

  PushUndoSnapshot(st, "Import RW5 raw observations (" + book.sourceFileName + ")");

  std::unordered_map<int, std::size_t> ptIdxById;
  ptIdxById.reserve(st.drawing.surveyPoints.size());
  for (std::size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    ptIdxById[st.drawing.surveyPoints[i].id] = i;
  }

  auto upsertPoint = [&](int id, double e, double n, double z, const std::string& rawCode) -> std::size_t {
    if (const auto it = ptIdxById.find(id); it != ptIdxById.end()) {
      SurveyPoint& pt = st.drawing.surveyPoints[it->second];
      pt.easting = e;
      pt.northing = n;
      pt.elevation = z;
      if (!rawCode.empty()) {
        pt.rawDescription = rawCode;
        if (pt.description.empty()) pt.description = rawCode;
      }
      EnsureSurveyPointLabelMtext(st, it->second, nullptr);
      return it->second;
    }
    SurveyPoint pt;
    pt.id = id;
    pt.easting = e;
    pt.northing = n;
    pt.elevation = z;
    pt.rawDescription = rawCode;
    pt.description = rawCode;
    pt.layer = "0";
    pt.styleName = "Standard";
    pt.labelStyle = ResolveSurveyPointLabelStyle(pt, st.drawing.surveyPointStyles,
                                                 st.drawing.surveyPointLabelStyles);
    const std::size_t idx = st.drawing.surveyPoints.size();
    st.drawing.surveyPoints.push_back(std::move(pt));
    ptIdxById[id] = idx;
    EnsureSurveyPointLabelMtext(st, idx, nullptr);
    return idx;
  };

  std::size_t importedPoints = 0;
  std::unordered_set<int> addedControlIds;

  // 1. Add known control points (SP) and setups with explicit coordinates.
  for (const rawobs::RawKnownPoint& kp : book.knownPoints) {
    if (kp.pointId <= 0) continue;
    upsertPoint(kp.pointId, kp.easting, kp.northing, kp.elevation, kp.rawCode);
    addedControlIds.insert(kp.pointId);
    ++importedPoints;
  }
  for (const rawobs::RawSetup& setup : book.setups) {
    if (setup.hasExplicitCoords && setup.occupiedPointId > 0 &&
        addedControlIds.find(setup.occupiedPointId) == addedControlIds.end()) {
      upsertPoint(setup.occupiedPointId, setup.explicitEasting, setup.explicitNorthing,
                  setup.explicitElevation, "CTRL");
      addedControlIds.insert(setup.occupiedPointId);
      ++importedPoints;
    }
  }

  // 2. Add reduced shots and stamp lastApplied coordinates so subsequent hand-edits can be detected.
  for (rawobs::RawShot& sh : book.shots) {
    if (!sh.computed || sh.pointId <= 0) continue;
    upsertPoint(sh.pointId, sh.computedEasting, sh.computedNorthing, sh.computedElevation, sh.rawCode);
    sh.lastAppliedEasting = sh.computedEasting;
    sh.lastAppliedNorthing = sh.computedNorthing;
    sh.lastAppliedElevation = sh.computedElevation;
    sh.hasLastApplied = true;
    ++importedPoints;
  }

  int maxId = st.drawing.createPointsNextId - 1;
  for (const SurveyPoint& pt : st.drawing.surveyPoints) maxId = std::max(maxId, pt.id);
  st.drawing.createPointsNextId = maxId + 1;

  const std::size_t setupCount = book.setups.size();
  const std::size_t shotCount = book.shots.size();
  st.drawing.fieldToFinish.rawObservations = std::move(book);

  if (runAutoF2f && st.drawing.fieldToFinish.autoRebuild) {
    RebuildFieldToFinish(st, log, /*forceEvenIfAutoOff=*/false);
    std::vector<std::string> surfLog;
    for (CadSurface& surf : st.drawing.cadSurfaces) {
      if ((surf.fieldToFinishBreaklines || surf.fieldToFinishPoints) && !surf.dataShortcutReadOnly) {
        BuildSurfaceFromSources(st, surf, log ? *log : surfLog);
        surf.builtAtRevision = st.cadGpuRevision;
      }
    }
  }
  BumpCadGpuCache(st);

  if (log) {
    log->push_back("IMPORTRW5 — imported " + std::to_string(setupCount) + " setup(s), " +
                   std::to_string(shotCount) + " raw shot(s), " + std::to_string(importedPoints) +
                   " survey point(s) (live raw observations preserved).");
  }
  return true;
}

bool EditRawShotRodHeightByIndices(AppCommandState& st, const std::vector<std::size_t>& shotIndices,
                                   double newRodHeight, bool overwriteHandEdited,
                                   const std::string& userName, std::vector<std::string>* log,
                                   RawObsRecomputeSummary* outSummary) {
  if (ActiveProjectPointsReadOnly(st) || st.blockEditActive || !std::isfinite(newRodHeight)) return false;
  auto& book = st.drawing.fieldToFinish.rawObservations;
  if (book.shots.empty() || shotIndices.empty()) return false;

  std::vector<std::size_t> valid;
  valid.reserve(shotIndices.size());
  for (std::size_t idx : shotIndices) {
    if (idx < book.shots.size() && book.shots[idx].kind != rawobs::RawRecordKind::ControlPoint) {
      if (std::find(valid.begin(), valid.end(), idx) == valid.end()) valid.push_back(idx);
    }
  }
  if (valid.empty()) return false;

  bool anyChange = overwriteHandEdited;
  for (std::size_t idx : valid) {
    const rawobs::RawShot& sh = book.shots[idx];
    if (!sh.hasRodHeight || std::fabs(sh.rodHeight - newRodHeight) > 1e-9) {
      anyChange = true;
      break;
    }
  }
  if (!anyChange) return false;

  const double prevSample = book.shots[valid.front()].hasRodHeight ? book.shots[valid.front()].rodHeight : 0.0;
  std::string scope;
  if (valid.size() == 1) {
    scope = "Pt " + std::to_string(book.shots[valid.front()].pointId);
  } else {
    int minPt = book.shots[valid.front()].pointId;
    int maxPt = minPt;
    for (std::size_t idx : valid) {
      minPt = std::min(minPt, book.shots[idx].pointId);
      maxPt = std::max(maxPt, book.shots[idx].pointId);
    }
    scope = "Pt " + std::to_string(minPt) + ".." + std::to_string(maxPt) + " (" +
            std::to_string(valid.size()) + " shots)";
  }

  PushUndoSnapshot(st, "Edit raw rod height: " + scope);
  for (std::size_t idx : valid) {
    rawobs::RawShot& sh = book.shots[idx];
    sh.rodHeight = newRodHeight;
    sh.hasRodHeight = true;
  }

  RawObsRecomputeSummary summary;
  summary.shotsUpdated = valid.size();

  rawobs::RawObsAuditEntry entry;
  entry.timestampIso = CurrentIsoTimestamp();
  entry.userName = ResolveUserName(userName);
  entry.field = "Rod Height (HR)";
  entry.scopeLabel = scope;
  entry.originalValue = prevSample;
  entry.newValue = newRodHeight;

  RecomputeAndSyncDrawing(st, overwriteHandEdited, &entry, &summary, log);

  if (outSummary) *outSummary = summary;
  if (log) {
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "RAWDATA — updated HR on %s (%.3f -> %.3f): %zu point(s) recomputed (max dZ %.3f)%s.",
                  scope.c_str(), prevSample, newRodHeight, summary.pointsMoved, summary.maxDeltaZ,
                  summary.skippedHandEdited > 0 ? ", hand-edited point(s) preserved" : "");
    log->push_back(buf);
  }
  return true;
}

bool EditRawShotRodHeightRange(AppCommandState& st, int fromPointId, int toPointId, double newRodHeight,
                               bool overwriteHandEdited, const std::string& userName,
                               std::vector<std::string>* log, RawObsRecomputeSummary* outSummary) {
  if (fromPointId > toPointId) std::swap(fromPointId, toPointId);
  const auto& shots = st.drawing.fieldToFinish.rawObservations.shots;
  std::vector<std::size_t> indices;
  for (std::size_t i = 0; i < shots.size(); ++i) {
    if (shots[i].pointId >= fromPointId && shots[i].pointId <= toPointId &&
        shots[i].kind != rawobs::RawRecordKind::ControlPoint) {
      indices.push_back(i);
    }
  }
  if (indices.empty()) return false;
  return EditRawShotRodHeightByIndices(st, indices, newRodHeight, overwriteHandEdited, userName, log, outSummary);
}

bool EditRawSetupInstrumentHeight(AppCommandState& st, int setupIndex, double newHi,
                                  bool overwriteHandEdited, const std::string& userName,
                                  std::vector<std::string>* log, RawObsRecomputeSummary* outSummary) {
  if (ActiveProjectPointsReadOnly(st) || st.blockEditActive || !std::isfinite(newHi)) return false;
  auto& book = st.drawing.fieldToFinish.rawObservations;
  if (setupIndex < 0 || static_cast<std::size_t>(setupIndex) >= book.setups.size()) return false;

  rawobs::RawSetup& setup = book.setups[static_cast<std::size_t>(setupIndex)];
  const double prevHi = setup.hasInstrumentHeight ? setup.instrumentHeight : 0.0;
  if (setup.hasInstrumentHeight && std::fabs(newHi - prevHi) <= 1e-9 && !overwriteHandEdited) return false;
  const std::string scope = "Setup " + std::to_string(setup.setupNumber) + " (Stn " + setup.occupiedName + ")";

  PushUndoSnapshot(st, "Edit raw instrument height: " + scope);
  setup.instrumentHeight = newHi;
  setup.hasInstrumentHeight = true;

  std::size_t updatedShots = 0;
  for (rawobs::RawShot& sh : book.shots) {
    if (sh.setupIndex == setupIndex && sh.usesSetupInstrumentHeight) {
      sh.instrumentHeight = newHi;
      sh.hasInstrumentHeight = true;
      ++updatedShots;
    }
  }

  RawObsRecomputeSummary summary;
  summary.shotsUpdated = updatedShots;

  rawobs::RawObsAuditEntry entry;
  entry.timestampIso = CurrentIsoTimestamp();
  entry.userName = ResolveUserName(userName);
  entry.field = "Instrument Height (HI)";
  entry.scopeLabel = scope;
  entry.originalValue = prevHi;
  entry.newValue = newHi;

  RecomputeAndSyncDrawing(st, overwriteHandEdited, &entry, &summary, log);

  if (outSummary) *outSummary = summary;
  if (log) {
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "RAWDATA — updated HI on %s (%.3f -> %.3f): %zu point(s) recomputed (max dZ %.3f)%s.",
                  scope.c_str(), prevHi, newHi, summary.pointsMoved, summary.maxDeltaZ,
                  summary.skippedHandEdited > 0 ? ", hand-edited point(s) preserved" : "");
    log->push_back(buf);
  }
  return true;
}

namespace stepengine {

void RegisterRawObsCommands(CommandRegistry& reg) {
  reg.Add({"importrw5", "rw5import",
           "Import Carlson/TDS RW5 raw observations into the drawing with live HI/HR recompute",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             if (ActiveProjectPointsReadOnly(st)) {
               log.push_back("IMPORTRW5 — project is read-only.");
               return;
             }
             if (st.blockEditActive) {
               log.push_back("IMPORTRW5 — close the block editor first (BCLOSE).");
               return;
             }
             if (!args.empty()) {
               std::string path = args;
               while (!path.empty() && (path.front() == ' ' || path.front() == '"')) path.erase(path.begin());
               while (!path.empty() && (path.back() == ' ' || path.back() == '"')) path.pop_back();
               std::string err;
               if (ImportRw5RawObservations(st, path, /*runAutoF2f=*/true, &log, &err)) {
                 if (st.drawing.fieldToFinish.autoRebuild && !RunFullFieldReview(st).empty()) {
                   st.showFieldReviewDock = true;
                 }
               }
             } else {
               st.importRw5DialogRequested = true;
             }
           }});

  reg.Add({"rawdata", "rawobs,raweditor,f2fraw",
           "Open the Raw Observations Editor to fix rod heights (HR) or instrument heights (HI) and recompute shots live",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             st.rawObservationsFocusPointId = 0;
             st.showRawObservationsWindow = true;
             log.push_back("RAWDATA — Raw Observations Editor opened (" +
                           std::to_string(st.drawing.fieldToFinish.rawObservations.shots.size()) +
                           " raw shot(s)).");
           }});
}

}  // namespace stepengine
