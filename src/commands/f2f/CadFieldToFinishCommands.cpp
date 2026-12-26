#include "f2f/CadFieldToFinishCommands.hpp"

#include "CadCommandsInternal.hpp"
#include "ProjectPoints.hpp"
#include "engine/CommandRegistry.hpp"

#include <GoSurvey/Document/EntityKindOps.hpp>
#include <GoSurvey/Survey/FieldReview.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>
#include <GoSurvey/Terrain/surfaceanalysis.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace f2f = GoSurvey::Survey::f2f;
namespace doc = GoSurvey::Document;

namespace {

void EnsureF2fLayer(AppCommandState& st, const std::string& layerName, const std::string& color,
                    const std::string& linetype) {
  if (layerName.empty() || layerName == "0") return;
  if (FindDrawingLayerRowCi(st, layerName) != nullptr) return;
  CadLayerRow row;
  row.name = layerName;
  if (!color.empty() && color != "ByLayer" && color != "ByBlock") row.color = color;
  if (!linetype.empty() && linetype != "ByLayer" && linetype != "ByBlock") row.linetype = linetype;
  st.drawing.drawingLayerTable.push_back(std::move(row));
}

bool HasDetachedKey(const std::vector<std::string>& keys, std::string_view key) {
  return std::find(keys.begin(), keys.end(), key) != keys.end();
}

void RecordDetachedKey(std::vector<std::string>& keys, const std::string& key) {
  if (key.empty() || HasDetachedKey(keys, key)) return;
  keys.push_back(key);
  std::sort(keys.begin(), keys.end());
}

}  // namespace

bool CadEntityFieldToFinishLocked(const AppCommandState& st, const SelectedEntity& e, std::string* outKey) {
  const std::optional<EntityKind> kind = EntityKindForSelection(e.type);
  if (!kind) return false;
  const std::vector<EntityAttributes>* attrs = doc::EntityAttrsForKind(st.drawing, *kind);
  if (!attrs || e.index < 0 || static_cast<std::size_t>(e.index) >= attrs->size()) return false;
  const std::string& key = (*attrs)[static_cast<std::size_t>(e.index)].fieldToFinishKey;
  if (key.empty()) return false;
  if (outKey) *outKey = key;
  return true;
}

std::string FieldToFinishLockMessage(const char* action, std::string_view key) {
  std::string msg = action ? std::string(action) : std::string("Edit");
  msg += " — managed by Field-to-Finish (\"";
  msg.append(key);
  msg += "\"). Edit the survey point codes, or run F2FDETACH to detach it first.";
  return msg;
}

FieldToFinishRebuildSummary RebuildFieldToFinish(AppCommandState& st, std::vector<std::string>* log,
                                                 bool forceEvenIfAutoOff) {
  FieldToFinishRebuildSummary summary;
  if (st.blockEditActive) return summary;
  if (!forceEvenIfAutoOff && !st.drawing.fieldToFinish.autoRebuild) return summary;

  EnsureEntityIds(st);

  // Preserve stable entity IDs across rebuilds so surface breaklines, line labels, etc. stay linked.
  std::unordered_map<std::string, std::uint64_t> oldPolyIds;
  std::unordered_map<std::string, std::uint64_t> oldBlockIds;
  std::vector<EntityRef> doomed;

  const std::size_t polyCount =
      st.drawing.userPolylineOffsets.size() > 1 ? st.drawing.userPolylineOffsets.size() - 1 : 0;
  for (std::size_t i = 0; i < polyCount && i < st.drawing.userPolylineAttrs.size(); ++i) {
    const EntityAttributes& a = st.drawing.userPolylineAttrs[i];
    if (!a.fieldToFinishKey.empty()) {
      if (a.id != 0) oldPolyIds.emplace(a.fieldToFinishKey, a.id);
      doomed.push_back(EntityRef{EntityKind::Polyline, static_cast<int>(i)});
    }
  }
  for (std::size_t i = 0; i < st.drawing.cadBlockRefs.size() && i < st.drawing.cadBlockRefAttrs.size(); ++i) {
    const EntityAttributes& a = st.drawing.cadBlockRefAttrs[i];
    if (!a.fieldToFinishKey.empty()) {
      if (a.id != 0) oldBlockIds.emplace(a.fieldToFinishKey, a.id);
      doomed.push_back(EntityRef{EntityKind::BlockRef, static_cast<int>(i)});
    }
  }

  // Drop stale selection entries for entities we are about to replace/compact.
  if (!doomed.empty() && !st.selection.empty()) {
    st.selection.erase(
        std::remove_if(st.selection.begin(), st.selection.end(), [&](const SelectedEntity& sel) {
          return sel.type == SelectedEntity::Type::Polyline || sel.type == SelectedEntity::Type::BlockRef;
        }),
        st.selection.end());
  }

  if (!doomed.empty()) {
    doc::EraseEntities(st.drawing, doomed);
  }

  std::unordered_set<std::string> detachedSet(st.drawing.fieldToFinish.detachedKeys.begin(),
                                              st.drawing.fieldToFinish.detachedKeys.end());
  const f2f::FieldToFinishResult built =
      f2f::BuildFieldToFinish(st.drawing.surveyPoints, st.drawing.fieldToFinish.library, detachedSet);

  // Emit generated 3D polylines (with exact XY sub-arc bulges).
  for (const f2f::GeneratedString& gs : built.strings) {
    if (gs.vertexCount() < 2) continue;
    EnsureF2fLayer(st, gs.layer, gs.color, gs.linetype);

    if (st.drawing.userPolylineOffsets.empty()) {
      st.drawing.userPolylineOffsets.push_back(0);
    }
    const int baseVert = st.drawing.userPolylineOffsets.back();
    SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());

    const std::size_t n = gs.vertexCount();
    for (std::size_t k = 0; k < n; ++k) {
      st.drawing.pushVertex(
          CadPolyVertex{gs.vertsXyz[k * 3 + 0], gs.vertsXyz[k * 3 + 1], gs.vertsXyz[k * 3 + 2]});
      const double b = k < gs.bulges.size() ? gs.bulges[k] : 0.0;
      st.drawing.userPolylineVertsBulge.push_back(b);
    }
    st.drawing.userPolylineOffsets.push_back(baseVert + static_cast<int>(n));
    SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
    SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
    st.drawing.userPolylineClosed.push_back(gs.closed ? 1u : 0u);

    EntityAttributes attrs;
    const auto oldIt = oldPolyIds.find(gs.stringKey);
    attrs.id = (oldIt != oldPolyIds.end()) ? oldIt->second : 0;
    attrs.layer = gs.layer.empty() ? "0" : gs.layer;
    attrs.color = gs.color.empty() ? "ByLayer" : gs.color;
    attrs.linetype = gs.linetype.empty() ? "ByLayer" : gs.linetype;
    attrs.fieldToFinishKey = gs.stringKey;
    st.drawing.userPolylineAttrs.push_back(std::move(attrs));
    ++summary.stringsBuilt;
  }

  // Emit managed block INSERT symbols when the named block exists in the drawing.
  for (const f2f::GeneratedSymbol& sym : built.symbols) {
    if (CadBlockFindDef(st.drawing.blockDefs, sym.blockName) < 0) continue;
    EnsureF2fLayer(st, sym.layer, sym.color, "ByLayer");

    CadBlockRef ref;
    ref.defName = sym.blockName;
    ref.xf.x = sym.x;
    ref.xf.y = sym.y;
    ref.xf.z = sym.z;
    ref.xf.sx = sym.scale;
    ref.xf.sy = sym.scale;
    ref.xf.sz = sym.scale;
    st.drawing.cadBlockRefs.push_back(std::move(ref));

    EntityAttributes attrs;
    const auto oldIt = oldBlockIds.find(sym.symbolKey);
    attrs.id = (oldIt != oldBlockIds.end()) ? oldIt->second : 0;
    attrs.layer = sym.layer.empty() ? "0" : sym.layer;
    attrs.color = sym.color.empty() ? "ByLayer" : sym.color;
    attrs.fieldToFinishKey = sym.symbolKey;
    st.drawing.cadBlockRefAttrs.push_back(std::move(attrs));
    ++summary.symbolsBuilt;
  }

  // Apply code-driven layer, point style, and description expansion to matching survey points.
  auto& autoExpanded = st.drawing.fieldToFinish.autoExpandedDescriptions;
  std::unordered_set<int> assignedIds;
  assignedIds.reserve(built.pointAssignments.size());
  for (const f2f::PointCodeAssignment& pa : built.pointAssignments) {
    assignedIds.insert(pa.pointId);
    if (pa.pointIndex >= st.drawing.surveyPoints.size()) continue;
    SurveyPoint& pt = st.drawing.surveyPoints[pa.pointIndex];
    EnsureF2fLayer(st, pa.layer, pa.color, pa.linetype);

    bool pointChanged = false;
    if (!pa.layer.empty() && pt.layer != pa.layer) {
      pt.layer = pa.layer;
      pointChanged = true;
    }
    if (!pa.pointStyleName.empty() &&
        FindSurveyPointStyle(st.drawing.surveyPointStyles, pa.pointStyleName) != nullptr &&
        pt.styleName != pa.pointStyleName) {
      pt.styleName = pa.pointStyleName;
      pt.labelStyle = ResolveSurveyPointLabelStyle(pt, st.drawing.surveyPointStyles,
                                                   st.drawing.surveyPointLabelStyles);
      pointChanged = true;
    }
    if (!pa.fullDescription.empty()) {
      const auto prevIt = autoExpanded.find(pt.id);
      const bool uneditedByUser = pt.description.empty() || pt.description == pt.rawDescription ||
                                  (prevIt != autoExpanded.end() && pt.description == prevIt->second);
      if (uneditedByUser) {
        if (pt.description != pa.fullDescription) {
          pt.description = pa.fullDescription;
          pointChanged = true;
        }
        autoExpanded[pt.id] = pa.fullDescription;
      }
    } else if (const auto prevIt = autoExpanded.find(pt.id);
               prevIt != autoExpanded.end() && pt.description == prevIt->second) {
      pt.description = pt.rawDescription;
      prevIt->second = pt.description;
      pointChanged = true;
    }
    if (pointChanged) {
      EnsureSurveyPointLabelMtext(st, pa.pointIndex, nullptr);
    }
    ++summary.pointsStyled;
  }

  // If a point changed to an unmatched or empty raw code and still holds a previous auto-expanded
  // description, reset description to its rawDescription so stale expansions do not linger, while
  // remembering that F2F owns the description if the user fixes it back to a known code.
  if (!autoExpanded.empty()) {
    for (std::size_t idx = 0; idx < st.drawing.surveyPoints.size(); ++idx) {
      SurveyPoint& pt = st.drawing.surveyPoints[idx];
      if (assignedIds.find(pt.id) != assignedIds.end()) continue;
      const auto prevIt = autoExpanded.find(pt.id);
      if (prevIt != autoExpanded.end() && pt.description == prevIt->second) {
        if (pt.description != pt.rawDescription) {
          pt.description = pt.rawDescription;
          EnsureSurveyPointLabelMtext(st, idx, nullptr);
        }
        prevIt->second = pt.description;
      }
    }
  }

  // Prune auto-expanded description records for deleted points.
  if (!autoExpanded.empty()) {
    std::unordered_set<int> liveIds;
    liveIds.reserve(st.drawing.surveyPoints.size());
    for (const SurveyPoint& pt : st.drawing.surveyPoints) liveIds.insert(pt.id);
    for (auto it = autoExpanded.begin(); it != autoExpanded.end();) {
      if (liveIds.find(it->first) == liveIds.end())
        it = autoExpanded.erase(it);
      else
        ++it;
    }
  }

  summary.unmatchedPoints = built.unmatchedPointIds.size();

  EnsureEntityIds(st);
  BumpCadGpuCache(st);

  if (log) {
    std::string msg = "Field-to-Finish — built " + std::to_string(summary.stringsBuilt) + " string(s), " +
                      std::to_string(summary.symbolsBuilt) + " symbol(s), styled " +
                      std::to_string(summary.pointsStyled) + " point(s)";
    if (summary.unmatchedPoints > 0) {
      msg += " (" + std::to_string(summary.unmatchedPoints) + " unmatched code(s))";
    }
    msg += ".";
    log->push_back(std::move(msg));
  }
  return summary;
}

std::size_t DetachSelectedFieldToFinishEntities(AppCommandState& st, std::vector<std::string>* log) {
  if (ActiveProjectPointsReadOnly(st)) {
    if (log) log->push_back("F2FDETACH — the project is read-only; nothing was detached.");
    return 0;
  }
  if (st.blockEditActive) {
    if (log) log->push_back("F2FDETACH — close the block editor first (BCLOSE).");
    return 0;
  }

  std::vector<EntityRef> targets;
  for (const SelectedEntity& sel : st.selection) {
    std::string key;
    if (!CadEntityFieldToFinishLocked(st, sel, &key)) continue;
    const std::optional<EntityKind> kind = EntityKindForSelection(sel.type);
    if (!kind) continue;
    targets.push_back(EntityRef{*kind, sel.index});
  }
  if (targets.empty()) {
    if (log) log->push_back("F2FDETACH — select one or more Field-to-Finish polylines or symbols first.");
    return 0;
  }

  PushUndoSnapshot(st, "Detach Field-to-Finish object");
  std::size_t detached = 0;
  for (const EntityRef& ref : targets) {
    std::vector<EntityAttributes>* attrs = doc::EntityAttrsForKind(st.drawing, ref.kind);
    if (!attrs || ref.index < 0 || static_cast<std::size_t>(ref.index) >= attrs->size()) continue;
    std::string& key = (*attrs)[static_cast<std::size_t>(ref.index)].fieldToFinishKey;
    if (key.empty()) continue;
    RecordDetachedKey(st.drawing.fieldToFinish.detachedKeys, key);
    key.clear();
    ++detached;
  }
  if (detached > 0) {
    BumpCadGpuCache(st);
    if (log) {
      log->push_back("F2FDETACH — detached " + std::to_string(detached) +
                     " object(s). They are now ordinary editable geometry (run F2FRELINK to restore).");
    }
  }
  return detached;
}

void MigrateFieldToFinishPointId(AppCommandState& st, int oldPointId, int newPointId) {
  if (oldPointId == newPointId) return;
  auto& map = st.drawing.fieldToFinish.autoExpandedDescriptions;
  auto node = map.extract(oldPointId);
  if (node.empty()) return;
  map.erase(newPointId);
  node.key() = newPointId;
  map.insert(std::move(node));
}

FieldToFinishRebuildSummary RelinkAndRebuildFieldToFinish(AppCommandState& st, std::vector<std::string>* log) {
  if (ActiveProjectPointsReadOnly(st)) {
    if (log) log->push_back("F2FRELINK — the project is read-only; nothing was rebuilt.");
    return {};
  }
  if (st.blockEditActive) {
    if (log) log->push_back("F2FRELINK — close the block editor first (BCLOSE).");
    return {};
  }
  PushUndoSnapshot(st, "Re-link and rebuild Field-to-Finish");
  st.drawing.fieldToFinish.detachedKeys.clear();
  return RebuildFieldToFinish(st, log, /*forceEvenIfAutoOff=*/true);
}

bool CreateOrLinkFieldToFinishSurface(AppCommandState& st, const std::string& surfaceName,
                                      std::vector<std::string>* log) {
  if (ActiveProjectPointsReadOnly(st)) {
    if (log) log->push_back("F2FSURFACE — the project is read-only; no surface was created or linked.");
    return false;
  }
  if (st.blockEditActive) {
    if (log) log->push_back("F2FSURFACE — close the block editor first (BCLOSE).");
    return false;
  }
  std::string name = surfaceName;
  while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(name.begin());
  while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
  if (name.empty()) name = "Existing Ground";

  const int existing = FindSurfaceIndex(st, name);
  if (existing >= 0) {
    const CadSurface& cur = st.drawing.cadSurfaces[static_cast<std::size_t>(existing)];
    if (cur.dataShortcutReadOnly || cur.isVolumeSurface() || cur.gradingGroup || cur.kind != SurfaceKind::Tin) {
      if (log) {
        log->push_back("F2FSURFACE — surface \"" + name +
                       "\" cannot be linked to Field-to-Finish (must be a writable TIN surface).");
      }
      return false;
    }
    PushUndoSnapshot(st, "Link Field-to-Finish surface");
    RebuildFieldToFinish(st, nullptr, /*forceEvenIfAutoOff=*/true);
    CadSurface& target = st.drawing.cadSurfaces[static_cast<std::size_t>(existing)];
    target.fieldToFinishBreaklines = true;
    target.fieldToFinishPoints = true;
    target.importedFixedTin = false;
    std::vector<std::string> buildLog;
    const bool built = BuildSurfaceFromSources(st, target, buildLog);
    if (log) {
      for (std::string& m : buildLog) log->push_back(std::move(m));
      log->push_back("F2FSURFACE — linked live Field-to-Finish ground points and breaklines to \"" + name + "\".");
    }
    BumpCadGpuCache(st);
    target.builtAtRevision = st.cadGpuRevision;
    return built;
  }

  PushUndoSnapshot(st, "Create Field-to-Finish surface");
  RebuildFieldToFinish(st, nullptr, /*forceEvenIfAutoOff=*/true);

  CadSurface s;
  s.name = name;
  s.kind = SurfaceKind::Tin;
  s.description = "Live surface driven by Field-to-Finish ground points and breaklines";
  s.styleName = SurfaceStyles::kStandardName;
  s.fieldToFinishBreaklines = true;
  s.fieldToFinishPoints = true;
  st.drawing.cadSurfaces.push_back(std::move(s));
  AppendNewObjectAttrs(st, st.drawing.cadSurfaceAttrs, st.drawing.cadSurfaces.size(), ObjectLayerKind::Surface,
                       st.drawing.cadSurfaces.back().name);
  EnsureEntityIds(st);

  CadSurface& created = st.drawing.cadSurfaces.back();
  std::vector<std::string> buildLog;
  const bool built = BuildSurfaceFromSources(st, created, buildLog);
  if (log) {
    for (std::string& m : buildLog) log->push_back(std::move(m));
    log->push_back("F2FSURFACE — created live Field-to-Finish surface \"" + name + "\" (" +
                   std::to_string(created.vertexCount()) + " point(s), " +
                   std::to_string(created.triangleCount()) + " triangle(s)).");
  }
  BumpCadGpuCache(st);
  created.builtAtRevision = st.cadGpuRevision;
  return built;
}

f2f::FieldReviewThresholds EffectiveFieldReviewThresholds(const AppCommandState& st) {
  if (st.drawing.fieldToFinish.customReviewThresholds) {
    return st.drawing.fieldToFinish.reviewThresholds;
  }
  return f2f::DefaultFieldReviewThresholds(st.drawing.drawingInsUnits);
}

std::vector<f2f::FieldReviewItem> RunFullFieldReview(const AppCommandState& st, std::size_t* outDismissedCount) {
  const f2f::FieldReviewThresholds thresholds = EffectiveFieldReviewThresholds(st);
  const std::unordered_set<std::string> detached(st.drawing.fieldToFinish.detachedKeys.begin(),
                                                 st.drawing.fieldToFinish.detachedKeys.end());
  const std::unordered_set<std::string> dismissed(st.drawing.fieldToFinish.dismissedReviewKeys.begin(),
                                                  st.drawing.fieldToFinish.dismissedReviewKeys.end());
  const f2f::FieldToFinishResult built =
      f2f::BuildFieldToFinish(st.drawing.surveyPoints, st.drawing.fieldToFinish.library, detached);

  std::size_t dismissedCount = 0;
  std::vector<f2f::FieldReviewItem> items =
      f2f::RunSurveyFieldReview(st.drawing.surveyPoints, st.drawing.fieldToFinish.library, built, thresholds,
                                dismissed, &dismissedCount);

  // Append Terrain-owned surface spike checks for every built TIN surface in the drawing.
  auto fmtNum = [](double v, int dec = 1) -> std::string {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", dec, v);
    return buf;
  };
  for (const CadSurface& surf : st.drawing.cadSurfaces) {
    if (!surf.tin || surf.isVolumeSurface() || surf.tin->vertsXyz.empty() || surf.tin->indices.empty()) continue;
    const std::vector<TinSurfaceSpike> spikes =
        DetectTinSurfaceSpikes(surf.tin->vertsXyz, surf.tin->indices, thresholds.surfaceSpikeGradePct,
                               thresholds.surfaceSpikeNeighborRatio);
    for (const TinSurfaceSpike& sp : spikes) {
      // Match the spike vertex back to the nearest survey point so the user can fix it directly in the panel.
      int matchedPointId = 0;
      double bestDist = std::max(thresholds.duplicateTolerance * 4.0, 0.25);
      for (const SurveyPoint& pt : st.drawing.surveyPoints) {
        const double d = std::hypot(pt.easting - sp.x, pt.northing - sp.y);
        if (d <= bestDist) {
          bestDist = d;
          matchedPointId = pt.id;
        }
      }
      const std::string key = matchedPointId > 0
                                  ? ("SPIKE:" + surf.name + ":PT:" + std::to_string(matchedPointId))
                                  : ("SPIKE:" + surf.name + ":V:" + std::to_string(sp.vertexIndex));
      if (dismissed.find(key) != dismissed.end()) {
        ++dismissedCount;
        continue;
      }
      f2f::FieldReviewItem item;
      item.itemKey = key;
      item.kind = f2f::ReviewIssueKind::SurfaceSpike;
      item.title = matchedPointId > 0
                       ? ("Pt " + std::to_string(matchedPointId) + " — surface spike on \"" + surf.name + "\"")
                       : ("Surface spike on \"" + surf.name + "\"");
      item.reason = "Steep face (" + fmtNum(sp.maxGradePct, 0) + "% grade vs " +
                    fmtNum(sp.neighborMedianGradePct, 1) + "% surrounding median; ΔZ=" +
                    fmtNum(sp.elevDeltaFromNeighbors, 2) + ").";
      item.primaryPointId = matchedPointId;
      if (matchedPointId > 0) item.relatedPointIds.push_back(matchedPointId);
      item.x = sp.x;
      item.y = sp.y;
      item.z = sp.z;
      items.push_back(std::move(item));
    }
  }

  if (outDismissedCount) *outDismissedCount = dismissedCount;
  return items;
}

bool DismissFieldReviewItem(AppCommandState& st, const std::string& itemKey, std::vector<std::string>* log) {
  if (itemKey.empty() || ActiveProjectPointsReadOnly(st)) return false;
  auto& keys = st.drawing.fieldToFinish.dismissedReviewKeys;
  if (std::find(keys.begin(), keys.end(), itemKey) != keys.end()) return false;
  PushUndoSnapshot(st, "Dismiss Field Review item");
  keys.push_back(itemKey);
  std::sort(keys.begin(), keys.end());
  BumpCadGpuCache(st);
  if (log) log->push_back("FIELDREVIEW — dismissed item \"" + itemKey + "\".");
  return true;
}

std::size_t RestoreDismissedFieldReviewItems(AppCommandState& st, std::vector<std::string>* log) {
  if (ActiveProjectPointsReadOnly(st)) return 0;
  auto& keys = st.drawing.fieldToFinish.dismissedReviewKeys;
  if (keys.empty()) return 0;
  const std::size_t count = keys.size();
  PushUndoSnapshot(st, "Restore dismissed Field Review items");
  keys.clear();
  BumpCadGpuCache(st);
  if (log) log->push_back("FIELDREVIEW — restored " + std::to_string(count) + " dismissed item(s).");
  return count;
}

bool FocusFieldReviewItem(AppCommandState& st, const f2f::FieldReviewItem& item) {
  if (!std::isfinite(item.x) || !std::isfinite(item.y)) return false;
  st.viewportPanX = item.x;
  st.viewportPanY = item.y;
  st.viewportPanZ = std::isfinite(item.z) ? item.z : 0.0;
  // Ensure a close, comfortable view around the flagged shot without zooming out if already close.
  const float minCloseZoom = 15.0f;
  if (st.viewportZoom < minCloseZoom) st.viewportZoom = minCloseZoom;
  st.selection.clear();
  st.selectedSurveyPointIndices.clear();
  if (item.primaryPointId > 0) {
    const int idx = SurveyPointIndexForId(st, item.primaryPointId);
    if (idx >= 0) {
      st.selectedSurveyPointIndices.push_back(idx);
      SyncSurveyPointLinkedMtextSelection(st, idx);
    }
  }
  BumpCadGpuCacheOnly(st);
  return true;
}

namespace stepengine {

void RegisterFieldToFinishCommands(CommandRegistry& reg) {
  reg.Add({"f2frebuild", "fieldtofinish",
           "Rebuild live Field-to-Finish linework and symbols from survey point codes",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             if (ActiveProjectPointsReadOnly(st)) {
               log.push_back("F2FREBUILD — the project is read-only; nothing was rebuilt.");
               return;
             }
             if (st.blockEditActive) {
               log.push_back("F2FREBUILD — close the block editor first (BCLOSE).");
               return;
             }
             PushUndoSnapshot(st, "Rebuild Field-to-Finish");
             RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
           }});

  reg.Add({"f2frelink", "",
           "Clear detached Field-to-Finish overrides and rebuild all strings from point codes",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             RelinkAndRebuildFieldToFinish(st, &log);
           }});

  reg.Add({"f2fdetach", "",
           "Detach selected Field-to-Finish polylines or symbols into ordinary editable geometry",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             DetachSelectedFieldToFinishEntities(st, &log);
           }});

  reg.Add({"f2flibrary", "codelibrary",
           "Open the Field-to-Finish Code Library editor",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             st.showFieldToFinishLibraryWindow = true;
             log.push_back("F2FLIBRARY — Field-to-Finish Code Library opened.");
           }});

  reg.Add({"f2ftemplate", "f2ftemplates,codetemplate",
           "Open the Field-to-Finish Template Creator to build, test, and export Excel/Google Sheets/JSON code sets",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             st.showFieldToFinishTemplateWindow = true;
             log.push_back("F2FTEMPLATE — Field-to-Finish Template Creator opened.");
           }});

  reg.Add({"f2fsurface", "f2fground",
           "Create or link a live TIN surface driven by Field-to-Finish ground points and breaklines",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             CreateOrLinkFieldToFinishSurface(st, args, &log);
           }});

  reg.Add({"fieldreview", "f2freview",
           "Open the Field Review panel to inspect and fix suspicious field shots",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             st.showFieldReviewDock = true;
             std::size_t dismissed = 0;
             const auto items = RunFullFieldReview(st, &dismissed);
             std::string msg = "FIELDREVIEW — " + std::to_string(items.size()) + " item(s) to review";
             if (dismissed > 0) msg += " (" + std::to_string(dismissed) + " dismissed)";
             msg += ".";
             log.push_back(std::move(msg));
           }});
}

}  // namespace stepengine
