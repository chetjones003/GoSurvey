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
#include <limits>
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

bool PointMatchesBaseline(const SurveyPoint& pt, const rawobs::RawObservationBook& book, const rawobs::RawShot& sh) {
  constexpr double kTol = 1e-5;
  if (const auto it = book.lastAppliedByPointId.find(pt.id); it != book.lastAppliedByPointId.end()) {
    const auto& b = it->second;
    return std::fabs(pt.easting - b.easting) <= kTol &&
           std::fabs(pt.northing - b.northing) <= kTol &&
           std::fabs(pt.elevation - b.elevation) <= kTol;
  }
  if (!sh.hasLastApplied) return true;
  return std::fabs(pt.easting - sh.lastAppliedEasting) <= kTol &&
         std::fabs(pt.northing - sh.lastAppliedNorthing) <= kTol &&
         std::fabs(pt.elevation - sh.lastAppliedElevation) <= kTol;
}

struct PointComputedPos {
  double e = 0.0;
  double n = 0.0;
  double z = 0.0;
  std::size_t shotIndex = 0;
  bool valid = false;
};

std::unordered_map<int, PointComputedPos> ResolveLatestShotPerPoint(const rawobs::RawObservationBook& book) {
  std::unordered_map<int, PointComputedPos> out;
  out.reserve(book.shots.size());
  for (std::size_t i = 0; i < book.shots.size(); ++i) {
    const rawobs::RawShot& sh = book.shots[i];
    if (!sh.computed || sh.pointId <= 0) continue;
    out[sh.pointId] = PointComputedPos{sh.computedEasting, sh.computedNorthing, sh.computedElevation, i, true};
  }
  return out;
}

/// Applies newly reduced coordinates ONLY for points in the edit's dependency set (points whose
/// reduced coordinates changed OR whose observations were explicitly edited), maintains point-level
/// last-applied baselines, records accurate per-observation audit entries, and rebuilds F2F + TINs.
void RecomputeAndSyncDrawing(AppCommandState& st,
                             const std::unordered_map<int, PointComputedPos>& beforeByPoint,
                             const std::unordered_map<int, std::pair<int, double>>& editedPrevHeightByPoint,
                             bool overwriteHandEdited,
                             rawobs::RawObsAuditEntry* auditEntry,
                             RawObsRecomputeSummary* summary,
                             std::vector<std::string>* log) {
  auto& book = st.drawing.fieldToFinish.rawObservations;
  rawobs::ReduceRawObservations(book);

  const auto afterByPoint = ResolveLatestShotPerPoint(book);

  std::unordered_map<int, std::size_t> ptIdxById;
  ptIdxById.reserve(st.drawing.surveyPoints.size());
  for (std::size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    ptIdxById[st.drawing.surveyPoints[i].id] = i;
  }

  // Collect affected point IDs in deterministic shot order (only points whose resolved raw
  // position changed OR that were explicitly targeted by this edit).
  std::vector<int> orderedAffectedIds;
  std::unordered_set<int> seenIds;
  for (std::size_t i = 0; i < book.shots.size(); ++i) {
    const rawobs::RawShot& sh = book.shots[i];
    if (!sh.computed || sh.pointId <= 0) continue;
    const auto afterIt = afterByPoint.find(sh.pointId);
    if (afterIt == afterByPoint.end() || afterIt->second.shotIndex != i) continue;
    if (!seenIds.insert(sh.pointId).second) continue;

    bool rawChanged = false;
    if (const auto befIt = beforeByPoint.find(sh.pointId); befIt != beforeByPoint.end() && befIt->second.valid) {
      const double rde = afterIt->second.e - befIt->second.e;
      const double rdn = afterIt->second.n - befIt->second.n;
      const double rdz = afterIt->second.z - befIt->second.z;
      rawChanged = (std::sqrt(rde * rde + rdn * rdn + rdz * rdz) > 1e-9);
    } else {
      rawChanged = true;
    }
    const bool explicitlyEdited = (editedPrevHeightByPoint.find(sh.pointId) != editedPrevHeightByPoint.end());
    if (rawChanged || explicitlyEdited) {
      orderedAffectedIds.push_back(sh.pointId);
    }
  }

  for (int pid : orderedAffectedIds) {
    const auto ptIt = ptIdxById.find(pid);
    if (ptIt == ptIdxById.end()) continue;
    const auto afterIt = afterByPoint.find(pid);
    if (afterIt == afterByPoint.end()) continue;

    SurveyPoint& pt = st.drawing.surveyPoints[ptIt->second];
    rawobs::RawShot& sh = book.shots[afterIt->second.shotIndex];

    const double dE = afterIt->second.e - pt.easting;
    const double dN = afterIt->second.n - pt.northing;
    const double dZ = afterIt->second.z - pt.elevation;
    const double dist3d = std::sqrt(dE * dE + dN * dN + dZ * dZ);

    const auto prevHIt = editedPrevHeightByPoint.find(pid);
    const bool hasPrevH = (prevHIt != editedPrevHeightByPoint.end());
    const int auditShotIdx = hasPrevH ? prevHIt->second.first : static_cast<int>(afterIt->second.shotIndex);
    const double auditPrevH = hasPrevH ? prevHIt->second.second : 0.0;

    if (dist3d <= 1e-9) {
      book.lastAppliedByPointId[pid] = rawobs::RawPointBaseline{pt.easting, pt.northing, pt.elevation};
      sh.lastAppliedEasting = pt.easting;
      sh.lastAppliedNorthing = pt.northing;
      sh.lastAppliedElevation = pt.elevation;
      sh.hasLastApplied = true;
      continue;
    }

    const bool handEdited = !PointMatchesBaseline(pt, book, sh);
    if (handEdited && !overwriteHandEdited) {
      if (summary) ++summary->skippedHandEdited;
      if (auditEntry) {
        rawobs::RawObsPointDelta delta;
        delta.pointId = pid;
        delta.shotIndex = auditShotIdx;
        delta.pointName = sh.pointName;
        delta.previousHeight = auditPrevH;
        delta.hasPreviousHeight = hasPrevH;
        // Actual prospective movement from current drawing position if applied.
        delta.dE = dE;
        delta.dN = dN;
        delta.dZ = dZ;
        delta.dist3d = dist3d;
        delta.skippedHandEdited = true;
        auditEntry->affectedPoints.push_back(std::move(delta));
      }
      continue;
    }

    pt.easting = afterIt->second.e;
    pt.northing = afterIt->second.n;
    pt.elevation = afterIt->second.z;
    book.lastAppliedByPointId[pid] = rawobs::RawPointBaseline{pt.easting, pt.northing, pt.elevation};
    sh.lastAppliedEasting = pt.easting;
    sh.lastAppliedNorthing = pt.northing;
    sh.lastAppliedElevation = pt.elevation;
    sh.hasLastApplied = true;
    EnsureSurveyPointLabelMtext(st, ptIt->second, nullptr);

    if (summary) {
      ++summary->pointsMoved;
      summary->maxDeltaZ = std::max(summary->maxDeltaZ, std::fabs(dZ));
      summary->maxDist3d = std::max(summary->maxDist3d, dist3d);
    }
    if (auditEntry) {
      rawobs::RawObsPointDelta delta;
      delta.pointId = pid;
      delta.shotIndex = auditShotIdx;
      delta.pointName = sh.pointName;
      delta.previousHeight = auditPrevH;
      delta.hasPreviousHeight = hasPrevH;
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
  rawobs::RawObservationBook imported;
  std::string parseErr;
  const std::filesystem::path fsPath = std::filesystem::u8path(path);
  if (!rawio::ImportRw5RawObservationsFile(fsPath, mpu, &imported, &parseErr)) {
    if (err) *err = parseErr;
    if (log) log->push_back("IMPORTRW5 — " + parseErr);
    return false;
  }

  PushUndoSnapshot(st, "Import RW5 raw observations (" + imported.sourceFileName + ")");

  std::unordered_map<int, std::size_t> ptIdxById;
  ptIdxById.reserve(st.drawing.surveyPoints.size());
  for (std::size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    ptIdxById[st.drawing.surveyPoints[i].id] = i;
  }

  auto upsertPoint = [&](int id, double e, double n, double z, const std::string& rawCode,
                         const std::string& capturedAtIso = {}, int shotOrder = 0,
                         int setupNumber = 0) -> std::size_t {
    if (const auto it = ptIdxById.find(id); it != ptIdxById.end()) {
      SurveyPoint& pt = st.drawing.surveyPoints[it->second];
      pt.easting = e;
      pt.northing = n;
      pt.elevation = z;
      if (!rawCode.empty()) {
        pt.rawDescription = rawCode;
        if (pt.description.empty()) pt.description = rawCode;
      }
      pt.capturedAtIso = capturedAtIso;
      pt.shotOrder = shotOrder;
      pt.setupNumber = setupNumber;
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
    pt.capturedAtIso = capturedAtIso;
    pt.shotOrder = shotOrder;
    pt.setupNumber = setupNumber;
    pt.labelStyle = ResolveSurveyPointLabelStyle(pt, st.drawing.surveyPointStyles,
                                                 st.drawing.surveyPointLabelStyles);
    const std::size_t idx = st.drawing.surveyPoints.size();
    st.drawing.surveyPoints.push_back(std::move(pt));
    ptIdxById[id] = idx;
    EnsureSurveyPointLabelMtext(st, idx, nullptr);
    return idx;
  };

  // Preserve any previously imported RW5 raw observations and audit trail by appending cleanly.
  auto& dstBook = st.drawing.fieldToFinish.rawObservations;
  const std::size_t setupOffset = dstBook.setups.size();
  int maxSetupNum = 0;
  for (const auto& s : dstBook.setups) maxSetupNum = std::max(maxSetupNum, s.setupNumber);
  for (const auto& pt : st.drawing.surveyPoints) maxSetupNum = std::max(maxSetupNum, pt.setupNumber);
  const int setupNumOffset = std::min(maxSetupNum, std::numeric_limits<int>::max() / 2);
  if (dstBook.empty() && dstBook.auditTrail.empty()) {
    dstBook.sourceFileName = imported.sourceFileName;
    dstBook.metersPerUnit = imported.metersPerUnit;
    dstBook.scaleFactor = imported.scaleFactor;
    dstBook.refractionCoeff = imported.refractionCoeff;
  } else if (!imported.sourceFileName.empty()) {
    if (dstBook.sourceFileName.empty()) dstBook.sourceFileName = imported.sourceFileName;
    else dstBook.sourceFileName += " + " + imported.sourceFileName;
  }

  std::size_t importedPoints = 0;
  std::unordered_set<int> addedControlIds;

  int maxShotOrder = 0;
  for (const auto& pt : st.drawing.surveyPoints) maxShotOrder = std::max(maxShotOrder, pt.shotOrder);
  for (const auto& sh : dstBook.shots) maxShotOrder = std::max(maxShotOrder, sh.shotOrder);
  if (maxShotOrder > std::numeric_limits<int>::max() - static_cast<int>(imported.shots.size()) - 1024) {
    maxShotOrder = 0;
    for (auto& pt : st.drawing.surveyPoints) {
      if (pt.shotOrder > 0) pt.shotOrder = ++maxShotOrder;
    }
    for (auto& sh : dstBook.shots) {
      if (sh.shotOrder > 0) sh.shotOrder = ++maxShotOrder;
    }
  }
  const int shotOrderOffset = maxShotOrder;

  // 1. Add known control points (SP) and setups with explicit coordinates.
  for (const rawobs::RawKnownPoint& kp : imported.knownPoints) {
    dstBook.knownPoints.push_back(kp);
    if (kp.pointId <= 0) continue;
    upsertPoint(kp.pointId, kp.easting, kp.northing, kp.elevation, kp.rawCode, kp.timestampIso, 0, 0);
    addedControlIds.insert(kp.pointId);
    ++importedPoints;
  }
  for (rawobs::RawSetup setup : imported.setups) {
    if (setup.setupNumber <= std::numeric_limits<int>::max() - setupNumOffset) {
      setup.setupNumber += setupNumOffset;
    }
    if (setup.hasExplicitCoords && setup.occupiedPointId > 0 &&
        addedControlIds.find(setup.occupiedPointId) == addedControlIds.end()) {
      upsertPoint(setup.occupiedPointId, setup.explicitEasting, setup.explicitNorthing,
                  setup.explicitElevation, "CTRL", setup.timestampIso, 0, setup.setupNumber);
      addedControlIds.insert(setup.occupiedPointId);
      ++importedPoints;
    }
    dstBook.setups.push_back(std::move(setup));
  }

  // 2. Append shots (offsetting setupIndex and shotOrder), resolve latest position per pointId, and record baseline.
  const std::size_t firstNewShot = dstBook.shots.size();
  for (rawobs::RawShot sh : imported.shots) {
    if (sh.setupIndex >= 0) sh.setupIndex += static_cast<int>(setupOffset);
    if (sh.shotOrder > 0 && sh.shotOrder <= std::numeric_limits<int>::max() - shotOrderOffset) {
      sh.shotOrder += shotOrderOffset;
    }
    dstBook.shots.push_back(std::move(sh));
  }
  rawobs::ReduceRawObservations(dstBook);

  std::unordered_set<int> newlyImportedPointIds;
  for (std::size_t i = firstNewShot; i < dstBook.shots.size(); ++i) {
    const auto& sh = dstBook.shots[i];
    if (sh.computed && sh.pointId > 0) newlyImportedPointIds.insert(sh.pointId);
  }
  const auto latestByPt = ResolveLatestShotPerPoint(dstBook);
  for (int pid : newlyImportedPointIds) {
    const auto it = latestByPt.find(pid);
    if (it == latestByPt.end()) continue;
    const rawobs::RawShot& sh = dstBook.shots[it->second.shotIndex];
    int setupNum = 0;
    if (sh.setupIndex >= 0 && static_cast<std::size_t>(sh.setupIndex) < dstBook.setups.size()) {
      setupNum = dstBook.setups[static_cast<std::size_t>(sh.setupIndex)].setupNumber;
    }
    upsertPoint(pid, it->second.e, it->second.n, it->second.z, sh.rawCode, sh.timestampIso, sh.shotOrder, setupNum);
    dstBook.lastAppliedByPointId[pid] = rawobs::RawPointBaseline{it->second.e, it->second.n, it->second.z};
    ++importedPoints;
  }
  for (std::size_t i = firstNewShot; i < dstBook.shots.size(); ++i) {
    rawobs::RawShot& sh = dstBook.shots[i];
    if (const auto bIt = dstBook.lastAppliedByPointId.find(sh.pointId);
        bIt != dstBook.lastAppliedByPointId.end()) {
      sh.lastAppliedEasting = bIt->second.easting;
      sh.lastAppliedNorthing = bIt->second.northing;
      sh.lastAppliedElevation = bIt->second.elevation;
      sh.hasLastApplied = true;
    }
  }

  int maxId = st.drawing.createPointsNextId - 1;
  for (const SurveyPoint& pt : st.drawing.surveyPoints) maxId = std::max(maxId, pt.id);
  st.drawing.createPointsNextId = maxId + 1;

  const std::size_t setupCount = imported.setups.size();
  const std::size_t shotCount = imported.shots.size();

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

  // O(N) bitmap deduplication (no quadratic scan).
  std::vector<std::uint8_t> seen(book.shots.size(), 0);
  std::vector<std::size_t> valid;
  valid.reserve(shotIndices.size());
  for (std::size_t idx : shotIndices) {
    if (idx < book.shots.size() && !seen[idx] && book.shots[idx].kind != rawobs::RawRecordKind::ControlPoint) {
      seen[idx] = 1;
      valid.push_back(idx);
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
    // Check whether the selection covers every non-control shot in [minPt, maxPt].
    bool contiguousRange = true;
    for (std::size_t i = 0; i < book.shots.size(); ++i) {
      if (book.shots[i].kind != rawobs::RawRecordKind::ControlPoint &&
          book.shots[i].pointId >= minPt && book.shots[i].pointId <= maxPt && !seen[i]) {
        contiguousRange = false;
        break;
      }
    }
    if (contiguousRange) {
      scope = "Pt " + std::to_string(minPt) + ".." + std::to_string(maxPt) + " (" +
              std::to_string(valid.size()) + " shots)";
    } else {
      scope = "Pt ";
      const std::size_t showN = std::min<std::size_t>(valid.size(), 5);
      for (std::size_t k = 0; k < showN; ++k) {
        if (k > 0) scope += ", ";
        scope += std::to_string(book.shots[valid[k]].pointId);
      }
      if (valid.size() > showN) scope += ", ...";
      scope += " (" + std::to_string(valid.size()) + " shots)";
    }
  }

  const auto beforeByPoint = ResolveLatestShotPerPoint(book);
  std::unordered_map<int, std::pair<int, double>> editedPrevHeightByPoint;
  editedPrevHeightByPoint.reserve(valid.size());
  for (std::size_t idx : valid) {
    const auto& sh = book.shots[idx];
    editedPrevHeightByPoint[sh.pointId] = {static_cast<int>(idx), sh.hasRodHeight ? sh.rodHeight : 0.0};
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

  RecomputeAndSyncDrawing(st, beforeByPoint, editedPrevHeightByPoint, overwriteHandEdited, &entry, &summary, log);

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

  const auto beforeByPoint = ResolveLatestShotPerPoint(book);
  std::unordered_map<int, std::pair<int, double>> editedPrevHeightByPoint;
  for (std::size_t i = 0; i < book.shots.size(); ++i) {
    const auto& sh = book.shots[i];
    if (sh.setupIndex == setupIndex && sh.usesSetupInstrumentHeight) {
      editedPrevHeightByPoint[sh.pointId] = {static_cast<int>(i), prevHi};
    }
  }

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

  RecomputeAndSyncDrawing(st, beforeByPoint, editedPrevHeightByPoint, overwriteHandEdited, &entry, &summary, log);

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
