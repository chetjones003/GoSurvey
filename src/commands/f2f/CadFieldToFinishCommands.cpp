#include "f2f/CadFieldLegendCommands.hpp"
#include "f2f/CadFieldToFinishCommands.hpp"

#include "CadCommandsInternal.hpp"
#include "ProjectPoints.hpp"
#include "f2f/CadFieldToFinishCurveLabels.hpp"
#include "f2f/CadFieldToFinishTrees.hpp"
#include "f2f/CadFieldToFinishUtilities.hpp"
#include "ZoomFraming.hpp"
#include "engine/CommandRegistry.hpp"

#include <GoSurvey/Document/EntityKindOps.hpp>
#include <GoSurvey/Survey/FieldReview.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>
#include <GoSurvey/Terrain/surfaceanalysis.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

namespace f2f = GoSurvey::Survey::f2f;
namespace doc = GoSurvey::Document;

namespace {

void EnsureF2fLayer(AppCommandState& st, const std::string& layerName, const std::string& color,
                    const std::string& linetype, bool syncExisting) {
  if (layerName.empty() || layerName == "0") return;
  const bool hasColor = !color.empty() && color != "ByLayer" && color != "ByBlock";
  const bool hasLinetype = !linetype.empty() && linetype != "ByLayer" && linetype != "ByBlock";
  for (CadLayerRow& existing : st.drawing.drawingLayerTable) {
    if (existing.name.size() == layerName.size() &&
        std::equal(existing.name.begin(), existing.name.end(), layerName.begin(), [](char a, char b) {
          return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
        })) {
      if (syncExisting) {
        if (hasColor) existing.color = color;
        if (hasLinetype) existing.linetype = linetype;
      }
      return;
    }
  }
  CadLayerRow row;
  row.name = layerName;
  if (hasColor) row.color = color;
  if (hasLinetype) row.linetype = linetype;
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

void RecordDetachedEntityId(std::vector<std::uint64_t>& ids, std::uint64_t id) {
  if (id == 0 || std::find(ids.begin(), ids.end(), id) != ids.end()) return;
  ids.push_back(id);
  std::sort(ids.begin(), ids.end());
}

/// Ensures a named SurveyPointLabelStyleDefinition exists in st.drawing.surveyPointLabelStyles so
/// rebuilding through an alternate client standard installs renderable label style definitions.
std::string EnsureSurveyPointLabelStyleDef(AppCommandState& st, const std::string& styleName) {
  if (styleName.empty() || styleName == "<none>") return styleName;
  for (const SurveyPointLabelStyleDefinition& existing : st.drawing.surveyPointLabelStyles) {
    if (existing.name.size() == styleName.size() &&
        std::equal(existing.name.begin(), existing.name.end(), styleName.begin(), [](char a, char b) {
          return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
        })) {
      return existing.name;
    }
  }
  std::string lower;
  lower.reserve(styleName.size());
  for (char ch : styleName) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
  bool hasNum = lower.find("point") != std::string::npos || lower.find("num") != std::string::npos ||
                lower.find('#') != std::string::npos;
  bool hasNE = lower.find("north") != std::string::npos || lower.find("east") != std::string::npos ||
               lower.find("coord") != std::string::npos;
  bool hasElev = lower.find("elev") != std::string::npos;
  bool hasDesc = lower.find("desc") != std::string::npos;
  if (!hasNum && !hasNE && !hasElev && !hasDesc) {
    hasNum = true;
    hasElev = true;
    hasDesc = true;
  }

  SurveyPointLabelStyleDefinition def;
  def.name = styleName;
  if (hasNum) def.civilTextContents.push_back("<[Point Number(CP)]>");
  if (hasNE) def.civilTextContents.push_back("N=<[Northing(P2|RN|AP|Sn|OF)]>\nE=<[Easting(P2|RN|AP|Sn|OF)]>");
  if (hasElev) def.civilTextContents.push_back("<[Point Elevation(P2|RN|AP|Sn|OF)]>");
  if (hasDesc) def.civilTextContents.push_back("<[Full Description(CP)]>");
  def.components = MaterializeSurveyPointLabelComponents(def);
  st.drawing.surveyPointLabelStyles.push_back(std::move(def));
  return st.drawing.surveyPointLabelStyles.back().name;
}

void EraseDetachedFieldToFinishEntities(AppCommandState& st) {
  if (!st.drawing.fieldToFinish.detachedEntityIds.empty()) {
    std::unordered_set<std::uint64_t> doomedIds(st.drawing.fieldToFinish.detachedEntityIds.begin(),
                                                st.drawing.fieldToFinish.detachedEntityIds.end());
    std::vector<EntityRef> doomed;
    const std::size_t polyCount =
        st.drawing.userPolylineOffsets.size() > 1 ? st.drawing.userPolylineOffsets.size() - 1 : 0;
    for (std::size_t i = 0; i < polyCount && i < st.drawing.userPolylineAttrs.size(); ++i) {
      const EntityAttributes& a = st.drawing.userPolylineAttrs[i];
      if (a.id != 0 && a.fieldToFinishKey.empty() && doomedIds.find(a.id) != doomedIds.end()) {
        doomed.push_back(EntityRef{EntityKind::Polyline, static_cast<int>(i)});
      }
    }
    for (std::size_t i = 0; i < st.drawing.cadBlockRefs.size() && i < st.drawing.cadBlockRefAttrs.size(); ++i) {
      const EntityAttributes& a = st.drawing.cadBlockRefAttrs[i];
      if (a.id != 0 && a.fieldToFinishKey.empty() && doomedIds.find(a.id) != doomedIds.end()) {
        doomed.push_back(EntityRef{EntityKind::BlockRef, static_cast<int>(i)});
      }
    }
    for (std::size_t i = 0; i < st.drawing.circleCount() && i < st.drawing.userCircleAttrs.size(); ++i) {
      const EntityAttributes& a = st.drawing.userCircleAttrs[i];
      if (a.id != 0 && a.fieldToFinishKey.empty() && doomedIds.find(a.id) != doomedIds.end()) {
        doomed.push_back(EntityRef{EntityKind::Circle, static_cast<int>(i)});
      }
    }
    for (std::size_t i = std::min(st.drawing.cadAnnotations.size(), st.drawing.cadAnnotationAttrs.size()); i-- > 0;) {
      const EntityAttributes& a = st.drawing.cadAnnotationAttrs[i];
      if (a.id != 0 && a.fieldToFinishKey.empty() && doomedIds.count(a.id) != 0) EraseCadAnnotationAtIndex(st, i);
    }
    if (!doomed.empty()) {
      if (!st.selection.empty()) {
        st.selection.erase(
            std::remove_if(st.selection.begin(), st.selection.end(), [](const SelectedEntity& sel) {
              return sel.type == SelectedEntity::Type::Polyline || sel.type == SelectedEntity::Type::BlockRef ||
                     sel.type == SelectedEntity::Type::Circle;
            }),
            st.selection.end());
      }
      doc::EraseEntities(st.drawing, doomed);
    }
  }
  st.drawing.fieldToFinish.detachedKeys.clear();
  st.drawing.fieldToFinish.detachedEntityIds.clear();
}

bool PathsReferToSameFile(const std::string& pathA, const std::string& pathB) {
  if (pathA.empty() || pathB.empty()) return false;
  std::error_code ec;
  const std::filesystem::path pa = std::filesystem::u8path(pathA);
  const std::filesystem::path pb = std::filesystem::u8path(pathB);
  if (std::filesystem::equivalent(pa, pb, ec) && !ec) return true;

  auto normPath = [](const std::filesystem::path& p) -> std::string {
    std::error_code e1;
    std::filesystem::path canon = std::filesystem::weakly_canonical(p, e1);
    if (e1) {
      std::error_code e2;
      canon = std::filesystem::absolute(p, e2).lexically_normal();
      if (e2) canon = p.lexically_normal();
    }
    std::string s = canon.u8string();
#ifdef _WIN32
    for (char& ch : s) {
      if (ch == '/') ch = '\\';
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
#endif
    return s;
  };
  return normPath(pa) == normPath(pb);
}

/// Takes deleted shots out of the spans kept straight and buildings kept unsquared. Each entry keeps its other shots,
/// and stays off the review list when it was.
void PruneStraightSpans(AppCommandState& st, const std::unordered_set<int>& liveIds) {
  auto& f = st.drawing.fieldToFinish;
  const auto keyOf = [](const f2f::StraightSpan& s) {
    return f2f::FittedArcItemKey(s.code, s.stringNumber, s.pointIds.front(), s.pointIds.back(), /*keptStraight=*/true);
  };
  for (f2f::StraightSpan& s : f.straightSpans) {
    if (s.pointIds.empty()) continue;
    const std::string oldKey = keyOf(s);
    s.pointIds.erase(std::remove_if(s.pointIds.begin(), s.pointIds.end(),
                                    [&](int id) { return liveIds.count(id) == 0; }),
                     s.pointIds.end());
    if (!s.pointIds.empty())
      std::replace(f.dismissedReviewKeys.begin(), f.dismissedReviewKeys.end(), oldKey, keyOf(s));
  }
  f.straightSpans.erase(std::remove_if(f.straightSpans.begin(), f.straightSpans.end(),
                                       [](const f2f::StraightSpan& s) { return s.pointIds.size() < 2; }),
                        f.straightSpans.end());

  const auto bldgKeyOf = [](const f2f::UnsquaredBuilding& b) {
    return f2f::SquaredBuildingItemKey(b.code, b.stringNumber, b.pointIds.front(), b.pointIds.back(),
                                       /*keptUnsquared=*/true);
  };
  for (f2f::UnsquaredBuilding& b : f.unsquaredBuildings) {
    if (b.pointIds.empty()) continue;
    const std::string oldKey = bldgKeyOf(b);
    b.pointIds.erase(std::remove_if(b.pointIds.begin(), b.pointIds.end(),
                                    [&](int id) { return liveIds.count(id) == 0; }),
                     b.pointIds.end());
    if (!b.pointIds.empty())
      std::replace(f.dismissedReviewKeys.begin(), f.dismissedReviewKeys.end(), oldKey, bldgKeyOf(b));
  }
  f.unsquaredBuildings.erase(std::remove_if(f.unsquaredBuildings.begin(), f.unsquaredBuildings.end(),
                                            [](const f2f::UnsquaredBuilding& b) { return b.pointIds.size() < 2; }),
                             f.unsquaredBuildings.end());

  f.utilityPipeLinks.erase(
      std::remove_if(f.utilityPipeLinks.begin(), f.utilityPipeLinks.end(),
                     [&](const f2f::ManualUtilityPipeLink& l) {
                       return liveIds.count(l.fromPointId) == 0 || liveIds.count(l.toPointId) == 0;
                     }),
      f.utilityPipeLinks.end());
}

/// The live strings, symbols and arcs of the drawing's points, by its own library and settings.
f2f::FieldToFinishResult BuildDrawingFieldToFinish(const AppCommandState& st) {
  const auto& f = st.drawing.fieldToFinish;
  const f2f::FieldReviewThresholds t = EffectiveFieldReviewThresholds(st);
  f2f::ArcFitOptions arcs;
  arcs.tolerance = t.arcTolerance;
  arcs.minRadius = t.arcMinRadius;
  arcs.maxRadius = t.arcMaxRadius;
  arcs.straightSpans = f.straightSpans;
  f2f::BuildingSquareOptions sq;
  sq.angleToleranceDeg = t.buildingSquareAngleDeg;
  sq.maxCornerMove = t.buildingSquareMaxMove;
  sq.unsquaredBuildings = f.unsquaredBuildings;
  const std::unordered_set<std::string> detached(f.detachedKeys.begin(), f.detachedKeys.end());
  return f2f::BuildFieldToFinish(st.drawing.surveyPoints, f.library, detached, f.pointCodeOverrides, arcs, sq,
                                 f.utilityPipeLinks, FieldToFinishTreeOptions(st.drawing.drawingInsUnits));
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
                                                 bool forceEvenIfAutoOff, bool syncLayerStyles) {
  FieldToFinishRebuildSummary summary;
  if (st.blockEditActive) return summary;
  if (!forceEvenIfAutoOff && !st.drawing.fieldToFinish.autoRebuild) return summary;

  EnsureEntityIds(st);

  // Preserve stable entity IDs across rebuilds so surface breaklines, line labels, etc. stay linked.
  std::unordered_map<std::string, std::uint64_t> oldPolyIds;
  std::unordered_map<std::string, std::uint64_t> oldBlockIds;
  std::unordered_map<std::string, std::uint64_t> oldCircleIds;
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
  for (std::size_t i = 0; i < st.drawing.circleCount() && i < st.drawing.userCircleAttrs.size(); ++i) {
    const EntityAttributes& a = st.drawing.userCircleAttrs[i];
    if (!a.fieldToFinishKey.empty()) {
      if (a.id != 0) oldCircleIds.emplace(a.fieldToFinishKey, a.id);
      doomed.push_back(EntityRef{EntityKind::Circle, static_cast<int>(i)});
    }
  }

  // Drop stale selection entries for entities we are about to replace/compact.
  if (!doomed.empty() && !st.selection.empty()) {
    st.selection.erase(
        std::remove_if(st.selection.begin(), st.selection.end(), [&](const SelectedEntity& sel) {
          return sel.type == SelectedEntity::Type::Polyline || sel.type == SelectedEntity::Type::BlockRef ||
                 sel.type == SelectedEntity::Type::Circle;
        }),
        st.selection.end());
  }

  if (!doomed.empty()) {
    doc::EraseEntities(st.drawing, doomed);
  }

  const f2f::FieldToFinishResult built = BuildDrawingFieldToFinish(st);

  // Emit generated 3D polylines (with exact XY sub-arc bulges).
  for (const f2f::GeneratedString& gs : built.strings) {
    if (gs.vertexCount() < 2) continue;
    EnsureF2fLayer(st, gs.layer, gs.color, gs.linetype, syncLayerStyles);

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
    // Inherit color and linetype ByLayer on dedicated F2F layers so Layer Manager controls them cleanly.
    attrs.color = (attrs.layer != "0") ? "ByLayer" : (gs.color.empty() ? "ByLayer" : gs.color);
    attrs.linetype = (attrs.layer != "0") ? "ByLayer" : (gs.linetype.empty() ? "ByLayer" : gs.linetype);
    attrs.fieldToFinishKey = gs.stringKey;
    st.drawing.userPolylineAttrs.push_back(std::move(attrs));
    ++summary.stringsBuilt;
    for (const f2f::FittedCurve& curve : gs.curves) summary.curvesFitted += curve.keptStraight ? 0 : 1;
    if (gs.buildingSquare.active && !gs.buildingSquare.keptUnsquared && gs.buildingSquare.squaredCornerCount > 0 &&
        gs.buildingSquare.maxMove > 1e-5) {
      ++summary.buildingsSquared;
    }
  }

  // Emit managed block INSERT symbols when the named block exists in the drawing.
  for (const f2f::GeneratedSymbol& sym : built.symbols) {
    if (CadBlockFindDef(st.drawing.blockDefs, sym.blockName) < 0) continue;
    EnsureF2fLayer(st, sym.layer, sym.color, "ByLayer", syncLayerStyles);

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
    attrs.color = (attrs.layer != "0") ? "ByLayer" : (sym.color.empty() ? "ByLayer" : sym.color);
    attrs.fieldToFinishKey = sym.symbolKey;
    st.drawing.cadBlockRefAttrs.push_back(std::move(attrs));
    ++summary.symbolsBuilt;
  }

  SyncFieldToFinishCurveLabels(st, built);
  SyncFieldToFinishUtilities(st, built, oldPolyIds, oldBlockIds, syncLayerStyles, &summary);
  SyncFieldToFinishTrees(st, built, oldCircleIds, oldBlockIds, syncLayerStyles, &summary);

  // Apply code-driven layer, point style, and description expansion to matching survey points.
  auto& autoExpanded = st.drawing.fieldToFinish.autoExpandedDescriptions;
  std::unordered_set<int> assignedIds;
  assignedIds.reserve(built.pointAssignments.size());
  for (const f2f::PointCodeAssignment& pa : built.pointAssignments) {
    assignedIds.insert(pa.pointId);
    if (pa.pointIndex >= st.drawing.surveyPoints.size()) continue;
    SurveyPoint& pt = st.drawing.surveyPoints[pa.pointIndex];
    EnsureF2fLayer(st, pa.layer, pa.color, pa.linetype, syncLayerStyles);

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
    if (!pa.labelStyleName.empty()) {
      const std::string resolvedLabelStyle = EnsureSurveyPointLabelStyleDef(st, pa.labelStyleName);
      if (pt.labelStyleName != resolvedLabelStyle) {
        pt.labelStyleName = resolvedLabelStyle;
        pt.labelStyle = ResolveSurveyPointLabelStyle(pt, st.drawing.surveyPointStyles,
                                                     st.drawing.surveyPointLabelStyles);
        pointChanged = true;
      }
    }
    if (!pa.fullDescription.empty()) {
      const auto prevIt = autoExpanded.find(pt.id);
      const bool uneditedByUser = pt.description.empty() || pt.description == pt.rawDescription ||
                                  pt.description == pa.fullDescription ||  // expanded in another drawing of the project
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

  // Tree codes hide the main survey-point label by default unless library.treeShowPointLabel is enabled (#1867).
  // Track points hidden by F2F so toggling the option on or re-coding a point restores only F2F-hidden labels.
  auto& autoSuppressed = st.drawing.fieldToFinish.autoSuppressedPointLabels;
  {
    const std::unordered_set<std::string> detachedSet(st.drawing.fieldToFinish.detachedKeys.begin(),
                                                      st.drawing.fieldToFinish.detachedKeys.end());
    std::unordered_set<int> activeTreePointIds;
    std::unordered_set<int> detachedTreePointIds;
    for (const f2f::GeneratedTree& t : built.trees) {
      const bool symDet = detachedSet.count(f2f::TreeSymbolKey(t.pointId, t.code)) != 0 ||
                          detachedSet.count("SYM:" + std::to_string(t.pointId) + ":" + t.code) != 0;
      if (symDet) detachedTreePointIds.insert(t.pointId);
      else activeTreePointIds.insert(t.pointId);
    }
    const bool hideTreePointLabels = !st.drawing.fieldToFinish.library.treeShowPointLabel;
    for (std::size_t idx = 0; idx < st.drawing.surveyPoints.size(); ++idx) {
      SurveyPoint& pt = st.drawing.surveyPoints[idx];
      if (detachedTreePointIds.count(pt.id) != 0 && activeTreePointIds.count(pt.id) == 0) continue;
      const bool wantSuppress = hideTreePointLabels && (activeTreePointIds.count(pt.id) != 0);
      if (wantSuppress) {
        if (!pt.labelSuppressed) {
          pt.labelSuppressed = true;
          autoSuppressed.insert(pt.id);
          EnsureSurveyPointLabelMtext(st, idx, nullptr);
        } else if (autoSuppressed.count(pt.id) != 0 && FindSurveyLabelAnnIndex(st, pt) >= 0) {
          EnsureSurveyPointLabelMtext(st, idx, nullptr);
        }
      } else if (autoSuppressed.erase(pt.id) > 0 && pt.labelSuppressed) {
        pt.labelSuppressed = false;
        EnsureSurveyPointLabelMtext(st, idx, nullptr);
      }
    }
  }

  // Prune auto-expanded description, auto-suppressed label, code-override, kept-straight and kept-unsquared records for deleted points.
  auto& codeOverrides = st.drawing.fieldToFinish.pointCodeOverrides;
  if (!autoExpanded.empty() || !autoSuppressed.empty() || !codeOverrides.empty() ||
      !st.drawing.fieldToFinish.straightSpans.empty() ||
      !st.drawing.fieldToFinish.unsquaredBuildings.empty() ||
      !st.drawing.fieldToFinish.utilityPipeLinks.empty()) {
    std::unordered_set<int> liveIds;
    liveIds.reserve(st.drawing.surveyPoints.size());
    for (const SurveyPoint& pt : st.drawing.surveyPoints) liveIds.insert(pt.id);
    for (auto it = autoExpanded.begin(); it != autoExpanded.end();) {
      if (liveIds.find(it->first) == liveIds.end())
        it = autoExpanded.erase(it);
      else
        ++it;
    }
    for (auto it = autoSuppressed.begin(); it != autoSuppressed.end();) {
      if (liveIds.find(*it) == liveIds.end())
        it = autoSuppressed.erase(it);
      else
        ++it;
    }
    for (auto it = codeOverrides.begin(); it != codeOverrides.end();) {
      if (liveIds.find(it->first) == liveIds.end())
        it = codeOverrides.erase(it);
      else
        ++it;
    }
    PruneStraightSpans(st, liveIds);
  }

  summary.unmatchedPoints = built.unmatchedPointIds.size();

  // Keep any placed automatic code legend block in sync with active drawing codes (issue #1871).
  (void)RefreshDrawingLegend(st);

  EnsureEntityIds(st);
  BumpCadGpuCache(st);

  if (log) {
    std::string msg = "Field-to-Finish — built " + std::to_string(summary.stringsBuilt) + " string(s), " +
                      std::to_string(summary.symbolsBuilt) + " symbol(s), styled " +
                      std::to_string(summary.pointsStyled) + " point(s)";
    if (summary.unmatchedPoints > 0) {
      msg += " (" + std::to_string(summary.unmatchedPoints) + " unmatched code(s))";
    }
    if (summary.curvesFitted > 0) {
      msg += ", fitted " + std::to_string(summary.curvesFitted) + " arc(s) without PC/PT (listed in FIELDREVIEW)";
    }
    if (summary.buildingsSquared > 0) {
      msg += ", squared " + std::to_string(summary.buildingsSquared) + " building(s) (listed in FIELDREVIEW)";
    }
    if (summary.utilityStructures > 0) {
      msg += ", " + std::to_string(summary.utilityStructures) + " utility structure(s), " +
             std::to_string(summary.utilityPipes) + " pipe(s)";
    }
    if (summary.treesBuilt > 0) {
      msg += ", " + std::to_string(summary.treesBuilt) + " tree(s)";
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
    if (log) log->push_back("F2FDETACH — select one or more Field-to-Finish polylines, symbols or arc labels first.");
    return 0;
  }
  // A detached line keeps the labels on its curves (a utility pipe keeps its arrow/label; a tree keeps its canopy/label).
  const std::size_t selectedCount = targets.size();
  for (std::size_t t = 0; t < selectedCount; ++t) {
    if (targets[t].kind == EntityKind::Polyline) {
      const std::string stringKey =
          st.drawing.userPolylineAttrs[static_cast<std::size_t>(targets[t].index)].fieldToFinishKey;
      for (std::size_t i = 0; i < st.drawing.cadAnnotationAttrs.size(); ++i) {
        const std::string& ak = st.drawing.cadAnnotationAttrs[i].fieldToFinishKey;
        if (f2f::IsCurveLabelKeyOf(ak, stringKey) || f2f::IsUtilityPipeAuxKeyOf(ak, stringKey))
          targets.push_back(EntityRef{EntityKind::Annotation, static_cast<int>(i)});
      }
      for (std::size_t i = 0; i < st.drawing.userPolylineAttrs.size(); ++i) {
        if (f2f::IsUtilityPipeAuxKeyOf(st.drawing.userPolylineAttrs[i].fieldToFinishKey, stringKey))
          targets.push_back(EntityRef{EntityKind::Polyline, static_cast<int>(i)});
      }
    } else if (targets[t].kind == EntityKind::BlockRef) {
      const std::string symKey =
          st.drawing.cadBlockRefAttrs[static_cast<std::size_t>(targets[t].index)].fieldToFinishKey;
      for (std::size_t i = 0; i < st.drawing.userCircleAttrs.size(); ++i) {
        if (f2f::IsTreeAuxKeyOf(st.drawing.userCircleAttrs[i].fieldToFinishKey, symKey))
          targets.push_back(EntityRef{EntityKind::Circle, static_cast<int>(i)});
      }
      for (std::size_t i = 0; i < st.drawing.cadAnnotationAttrs.size(); ++i) {
        if (f2f::IsTreeAuxKeyOf(st.drawing.cadAnnotationAttrs[i].fieldToFinishKey, symKey))
          targets.push_back(EntityRef{EntityKind::Annotation, static_cast<int>(i)});
      }
    }
  }

  PushUndoSnapshot(st, "Detach Field-to-Finish object");
  EnsureEntityIds(st);
  std::size_t detached = 0;
  for (const EntityRef& ref : targets) {
    std::vector<EntityAttributes>* attrs = doc::EntityAttrsForKind(st.drawing, ref.kind);
    if (!attrs || ref.index < 0 || static_cast<std::size_t>(ref.index) >= attrs->size()) continue;
    EntityAttributes& attr = (*attrs)[static_cast<std::size_t>(ref.index)];
    if (attr.fieldToFinishKey.empty()) continue;
    RecordDetachedKey(st.drawing.fieldToFinish.detachedKeys, attr.fieldToFinishKey);
    RecordDetachedEntityId(st.drawing.fieldToFinish.detachedEntityIds, attr.id);
    attr.fieldToFinishKey.clear();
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

namespace {

/// Carries the choices made about automatic arcs and building squaring over to new point numbers.
void RenumberArcShots(AppCommandState& st, const std::function<int(int)>& renumbered) {
  auto& f = st.drawing.fieldToFinish;
  for (f2f::StraightSpan& s : f.straightSpans)
    for (int& id : s.pointIds) id = renumbered(id);
  for (f2f::UnsquaredBuilding& b : f.unsquaredBuildings)
    for (int& id : b.pointIds) id = renumbered(id);
  for (f2f::ManualUtilityPipeLink& l : f.utilityPipeLinks) {
    l.fromPointId = renumbered(l.fromPointId);
    l.toPointId = renumbered(l.toPointId);
  }
  const auto renumberKey = [&](std::string& key) {
    const std::size_t shots = key.find_last_of(": ");
    const std::size_t dash = key.rfind('-');
    if (shots == std::string::npos || dash == std::string::npos || dash < shots) return;
    const auto id = [&](std::size_t from, std::size_t to) {
      return std::to_string(renumbered(std::atoi(key.substr(from, to - from).c_str())));
    };
    key = key.substr(0, shots + 1) + id(shots + 1, dash) + "-" + id(dash + 1, key.size());
  };
  for (std::string& key : f.dismissedReviewKeys) {
    if (key.rfind("ARC:", 0) == 0 || key.rfind("STRAIGHT:", 0) == 0 ||
        key.rfind("SQUARE:", 0) == 0 || key.rfind("UNSQUARED:", 0) == 0 ||
        key.rfind("UTILREV:", 0) == 0 || key.rfind("UTILFLAT:", 0) == 0 ||
        key.rfind("UTILNOINV:", 0) == 0 || key.rfind("UTILZERO:", 0) == 0) {
      renumberKey(key);
    } else if (key.rfind("SQCORNER:", 0) == 0) {
      const std::size_t colon = key.rfind(':');
      if (colon != std::string::npos && colon + 1 < key.size()) {
        key = key.substr(0, colon + 1) + std::to_string(renumbered(std::atoi(key.substr(colon + 1).c_str())));
      }
    } else if (key.rfind("UTILINV:", 0) == 0) {
      const std::size_t c1 = key.find(':');
      const std::size_t c2 = key.find(':', c1 + 1);
      if (c1 != std::string::npos && c2 != std::string::npos && c2 > c1 + 1) {
        const int oldId = std::atoi(key.substr(c1 + 1, c2 - c1 - 1).c_str());
        key = key.substr(0, c1 + 1) + std::to_string(renumbered(oldId)) + key.substr(c2);
      }
    }
  }
  for (std::string& key : f.detachedKeys) {
    const f2f::ParsedFieldToFinishKey pk = f2f::ParseFieldToFinishKey(key);
    if (pk.isCurveLabel || pk.isUtilityPipe || pk.isUtilityArrow || pk.isUtilityLabel) {
      renumberKey(key);
    } else if (pk.isUtilitySymbol || pk.isTreeSymbol || pk.isTreeCanopy || pk.isTreeLabel) {
      const std::size_t c1 = key.find(':');
      const std::size_t c2 = key.find(':', c1 + 1);
      if (c1 != std::string::npos && c2 != std::string::npos && c2 > c1 + 1) {
        const int oldId = std::atoi(key.substr(c1 + 1, c2 - c1 - 1).c_str());
        key = key.substr(0, c1 + 1) + std::to_string(renumbered(oldId)) + key.substr(c2);
      }
    }
  }
}

}  // namespace

void MigrateFieldToFinishPointId(AppCommandState& st, int oldPointId, int newPointId) {
  if (oldPointId == newPointId) return;
  auto migrateMap = [&](std::map<int, std::string>& m) {
    auto node = m.extract(oldPointId);
    if (node.empty()) return;
    m.erase(newPointId);
    node.key() = newPointId;
    m.insert(std::move(node));
  };
  migrateMap(st.drawing.fieldToFinish.autoExpandedDescriptions);
  migrateMap(st.drawing.fieldToFinish.pointCodeOverrides);
  if (st.drawing.fieldToFinish.autoSuppressedPointLabels.erase(oldPointId) > 0) {
    st.drawing.fieldToFinish.autoSuppressedPointLabels.insert(newPointId);
  }
  for (auto& photo : st.drawing.fieldPhotos) {
    if (photo.pointId == oldPointId) photo.pointId = newPointId;
  }
  RenumberArcShots(st, [&](int id) { return id == oldPointId ? newPointId : id; });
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
  st.drawing.fieldToFinish.detachedEntityIds.clear();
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
  const std::unordered_set<std::string> dismissed(st.drawing.fieldToFinish.dismissedReviewKeys.begin(),
                                                  st.drawing.fieldToFinish.dismissedReviewKeys.end());
  const f2f::FieldToFinishResult built = BuildDrawingFieldToFinish(st);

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
                       ? ("Pt " + std::to_string(matchedPointId) + " — " + surf.name + " (ΔZ " +
                          fmtNum(sp.elevDeltaFromNeighbors, 2) + ")")
                       : (surf.name + " spike (ΔZ " + fmtNum(sp.elevDeltaFromNeighbors, 2) + ")");
      item.reason = "Steep face (" + fmtNum(sp.maxGradePct, 0) + "% grade vs " +
                    fmtNum(sp.neighborMedianGradePct, 1) + "% surrounding median; ΔZ=" +
                    fmtNum(sp.elevDeltaFromNeighbors, 2) + ").";
      item.primaryPointId = matchedPointId;
      if (matchedPointId > 0) item.relatedPointIds.push_back(matchedPointId);
      item.x = sp.x;
      item.y = sp.y;
      item.z = sp.z;
      item.hasExpectedZ = true;
      item.expectedZ = sp.z - sp.elevDeltaFromNeighbors;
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

bool FocusFieldReviewItem(AppCommandState& st, const f2f::FieldReviewItem& item, float viewportAspect,
                          int focusPointId) {
  const float aspect = (std::isfinite(viewportAspect) && viewportAspect > 0.1f) ? viewportAspect : 1.6f;

  // Determine the exact point or framing box to show cleanly in the viewport.
  double cx = item.x;
  double cy = item.y;
  bool haveBox = false;
  double mnX = 0.0, mxX = 0.0, mnY = 0.0, mxY = 0.0;
  auto expandBox = [&](double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    if (!haveBox) {
      mnX = mxX = x;
      mnY = mxY = y;
      haveBox = true;
    } else {
      mnX = std::min(mnX, x);
      mxX = std::max(mxX, x);
      mnY = std::min(mnY, y);
      mxY = std::max(mxY, y);
    }
  };

  const int selectId = focusPointId > 0 ? focusPointId : item.primaryPointId;
  if (focusPointId > 0) {
    const int idx = SurveyPointIndexForId(st, focusPointId);
    if (idx >= 0 && static_cast<std::size_t>(idx) < st.drawing.surveyPoints.size()) {
      const SurveyPoint& pt = st.drawing.surveyPoints[static_cast<std::size_t>(idx)];
      cx = pt.easting;
      cy = pt.northing;
      expandBox(cx - 22.0, cy - 22.0);
      expandBox(cx + 22.0, cy + 22.0);
    }
  } else if ((item.kind == f2f::ReviewIssueKind::ZigZag || item.kind == f2f::ReviewIssueKind::FittedArc ||
              item.kind == f2f::ReviewIssueKind::SquaredBuilding ||
              item.kind == f2f::ReviewIssueKind::UtilityPipeSlope) &&
             !item.relatedPointIds.empty()) {
    // Frame the full reversal span (prev -> cur -> next), or every shot of the arc, with comfortable surrounding context.
    for (int pid : item.relatedPointIds) {
      const int idx = SurveyPointIndexForId(st, pid);
      if (idx >= 0 && static_cast<std::size_t>(idx) < st.drawing.surveyPoints.size()) {
        const SurveyPoint& pt = st.drawing.surveyPoints[static_cast<std::size_t>(idx)];
        expandBox(pt.easting, pt.northing);
      }
    }
    if (haveBox) {
      const double pad = std::max(18.0, 0.35 * std::max(mxX - mnX, mxY - mnY));
      mnX -= pad;
      mxX += pad;
      mnY -= pad;
      mxY += pad;
    }
  } else if (item.kind == f2f::ReviewIssueKind::CrossingBreaklines) {
    // Center on the exact crossing intersection with a 56-unit context window showing both lines.
    if (std::isfinite(cx) && std::isfinite(cy)) {
      expandBox(cx - 28.0, cy - 28.0);
      expandBox(cx + 28.0, cy + 28.0);
    }
  } else if (selectId > 0) {
    const int idx = SurveyPointIndexForId(st, selectId);
    if (idx >= 0 && static_cast<std::size_t>(idx) < st.drawing.surveyPoints.size()) {
      const SurveyPoint& pt = st.drawing.surveyPoints[static_cast<std::size_t>(idx)];
      cx = pt.easting;
      cy = pt.northing;
    }
  }

  if (!haveBox) {
    if (!std::isfinite(cx) || !std::isfinite(cy)) return false;
    expandBox(cx - 22.0, cy - 22.0);
    expandBox(cx + 22.0, cy + 22.0);
  }

  double nextPanX = st.viewportPanX;
  double nextPanY = st.viewportPanY;
  float nextZoom = st.viewportZoom;
  if (!zoomframing::FrameWorldRect(mnX, mxX, mnY, mxY, aspect, &nextPanX, &nextPanY, &nextZoom)) {
    return false;
  }
  ClearPendingViewportZoom(st);
  PushViewHistory(st);
  st.viewportPanX = nextPanX;
  st.viewportPanY = nextPanY;
  st.viewportZoom = nextZoom;

  st.selection.clear();
  st.selectedSurveyPointIndices.clear();
  if (selectId > 0) {
    const int idx = SurveyPointIndexForId(st, selectId);
    if (idx >= 0) {
      st.selectedSurveyPointIndices.push_back(idx);
      SyncSurveyPointLinkedMtextSelection(st, idx);
    }
  }
  // Also highlight the offending F2F polyline when the issue belongs to a string.
  if (!item.stringKey.empty()) {
    const std::size_t polyCount =
        st.drawing.userPolylineOffsets.size() > 1 ? st.drawing.userPolylineOffsets.size() - 1 : 0;
    for (std::size_t pi = 0; pi < polyCount && pi < st.drawing.userPolylineAttrs.size(); ++pi) {
      if (st.drawing.userPolylineAttrs[pi].fieldToFinishKey == item.stringKey) {
        st.selection.push_back(SelectedEntity{SelectedEntity::Type::Polyline, static_cast<int>(pi)});
        break;
      }
    }
  }
  BumpCadGpuCacheOnly(st);
  return true;
}

std::vector<f2f::FieldReviewResolution> SuggestResolutionsForFieldReviewItem(
    const AppCommandState& st, const f2f::FieldReviewItem& item) {
  const f2f::FieldToFinishResult built = BuildDrawingFieldToFinish(st);
  return f2f::SuggestFieldReviewResolutions(item, st.drawing.surveyPoints, st.drawing.fieldToFinish.library, built,
                                            &st.drawing.fieldToFinish.pointCodeOverrides);
}

bool ApplyFieldReviewResolution(AppCommandState& st, const f2f::FieldReviewResolution& res,
                                std::vector<std::string>* log) {
  if (ActiveProjectPointsReadOnly(st) || st.blockEditActive) return false;

  auto findIdx = [&](int pid) -> int {
    if (pid <= 0) return -1;
    const int idx = SurveyPointIndexForId(st, pid);
    return (idx >= 0 && static_cast<std::size_t>(idx) < st.drawing.surveyPoints.size()) ? idx : -1;
  };

  auto applyCodeOverrideToPoint = [&](int idx, const std::string& newCode) {
    SurveyPoint& pt = st.drawing.surveyPoints[static_cast<std::size_t>(idx)];
    // Issue #1862: preserve SurveyPoint::rawDescription untouched; store corrected code alongside it.
    // An explicit empty string is stored as an override so clearing a code suppresses unwanted linework.
    if (newCode == pt.rawDescription) {
      st.drawing.fieldToFinish.pointCodeOverrides.erase(pt.id);
    } else {
      st.drawing.fieldToFinish.pointCodeOverrides[pt.id] = newCode;
    }
    EnsureSurveyPointLabelMtext(st, static_cast<std::size_t>(idx), nullptr);
  };

  auto effectiveCodeForPoint = [&](const SurveyPoint& pt) -> std::string {
    const auto ov = st.drawing.fieldToFinish.pointCodeOverrides.find(pt.id);
    if (ov != st.drawing.fieldToFinish.pointCodeOverrides.end()) return ov->second;
    return pt.rawDescription;
  };

  switch (res.action) {
  case f2f::ReviewResolutionAction::SetRawCode: {
    const int idx = findIdx(res.pointIdA);
    if (idx < 0) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    applyCodeOverrideToPoint(idx, res.newRawCode);
    break;
  }

  case f2f::ReviewResolutionAction::SetElevation: {
    const int idx = findIdx(res.pointIdA);
    if (idx < 0 || !std::isfinite(res.newElevation)) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    st.drawing.surveyPoints[static_cast<std::size_t>(idx)].elevation = res.newElevation;
    EnsureSurveyPointLabelMtext(st, static_cast<std::size_t>(idx), nullptr);
    break;
  }

  case f2f::ReviewResolutionAction::SwapPointIds: {
    const int idxA = findIdx(res.pointIdA);
    const int idxB = findIdx(res.pointIdB);
    if (idxA < 0 || idxB < 0 || idxA == idxB) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    const int idA = st.drawing.surveyPoints[static_cast<std::size_t>(idxA)].id;
    const int idB = st.drawing.surveyPoints[static_cast<std::size_t>(idxB)].id;
    st.drawing.surveyPoints[static_cast<std::size_t>(idxA)].id = idB;
    st.drawing.surveyPoints[static_cast<std::size_t>(idxB)].id = idA;

    // Swap linked MTEXT label ownership so each label stays attached to its physical survey point.
    constexpr int kTempSentinel = -99999991;
    for (CadAnnotation& ann : st.drawing.cadAnnotations) {
      if (ann.surveyPointLabelForId == idA) ann.surveyPointLabelForId = kTempSentinel;
      else if (ann.surveyPointLabelForId == idB) ann.surveyPointLabelForId = idA;
    }
    for (CadAnnotation& ann : st.drawing.cadAnnotations) {
      if (ann.surveyPointLabelForId == kTempSentinel) ann.surveyPointLabelForId = idB;
    }

    auto swapMapEntries = [&](std::map<int, std::string>& m) {
      const auto itA = m.find(idA);
      const auto itB = m.find(idB);
      const bool hasA = (itA != m.end());
      const bool hasB = (itB != m.end());
      const std::string valA = hasA ? itA->second : std::string{};
      const std::string valB = hasB ? itB->second : std::string{};
      if (hasA) m.erase(idA);
      if (hasB) m.erase(idB);
      if (hasA) m[idB] = valA;
      if (hasB) m[idA] = valB;
    };
    swapMapEntries(st.drawing.fieldToFinish.autoExpandedDescriptions);
    swapMapEntries(st.drawing.fieldToFinish.pointCodeOverrides);
    {
      auto& sup = st.drawing.fieldToFinish.autoSuppressedPointLabels;
      const bool hasA = sup.erase(idA) > 0;
      const bool hasB = sup.erase(idB) > 0;
      if (hasA) sup.insert(idB);
      if (hasB) sup.insert(idA);
    }
    for (auto& photo : st.drawing.fieldPhotos) {
      if (photo.pointId == idA) photo.pointId = idB;
      else if (photo.pointId == idB) photo.pointId = idA;
    }
    RenumberArcShots(st, [&](int id) { return id == idA ? idB : id == idB ? idA : id; });

    EnsureSurveyPointLabelMtext(st, static_cast<std::size_t>(idxA), nullptr);
    EnsureSurveyPointLabelMtext(st, static_cast<std::size_t>(idxB), nullptr);
    break;
  }

  case f2f::ReviewResolutionAction::TrimStringEnd: {
    const int idxKeep = findIdx(res.pointIdA);
    const int idxTrim = findIdx(res.pointIdB);
    if (idxKeep < 0 || idxTrim < 0 || idxKeep == idxTrim) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);

    // Append END to the new terminal shot if not already ended/closed.
    const SurveyPoint& keepPt = st.drawing.surveyPoints[static_cast<std::size_t>(idxKeep)];
    const std::string effKeep = effectiveCodeForPoint(keepPt);
    const std::string upperKeep = f2f::UpperAscii(effKeep);
    const bool alreadyEnded = (upperKeep.find(" END") != std::string::npos ||
                               upperKeep.find(" CLO") != std::string::npos ||
                               upperKeep.find(" CLS") != std::string::npos);
    if (!alreadyEnded && !effKeep.empty()) {
      applyCodeOverrideToPoint(idxKeep, effKeep + " END");
    }
    applyCodeOverrideToPoint(idxTrim, res.newRawCode);
    break;
  }

  case f2f::ReviewResolutionAction::DeletePoint: {
    const int idx = findIdx(res.pointIdA);
    if (idx < 0) return false;
    const int dropId = st.drawing.surveyPoints[static_cast<std::size_t>(idx)].id;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    st.drawing.fieldToFinish.autoExpandedDescriptions.erase(dropId);
    st.drawing.fieldToFinish.pointCodeOverrides.erase(dropId);
    RemoveSurveyPointAt(st, static_cast<std::size_t>(idx));
    break;
  }

  case f2f::ReviewResolutionAction::AverageAndMerge: {
    const int idxKeep = findIdx(res.pointIdA);
    const int idxDrop = findIdx(res.pointIdB);
    if (idxKeep < 0 || idxDrop < 0 || idxKeep == idxDrop) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    const SurveyPoint dropCopy = st.drawing.surveyPoints[static_cast<std::size_t>(idxDrop)];
    SurveyPoint& keepPt = st.drawing.surveyPoints[static_cast<std::size_t>(idxKeep)];
    keepPt.easting = 0.5 * (keepPt.easting + dropCopy.easting);
    keepPt.northing = 0.5 * (keepPt.northing + dropCopy.northing);
    keepPt.elevation = 0.5 * (keepPt.elevation + dropCopy.elevation);
    const int keepId = keepPt.id;
    st.drawing.fieldToFinish.autoExpandedDescriptions.erase(dropCopy.id);
    st.drawing.fieldToFinish.pointCodeOverrides.erase(dropCopy.id);
    RemoveSurveyPointAt(st, static_cast<std::size_t>(idxDrop));
    const int newKeepIdx = findIdx(keepId);
    if (newKeepIdx >= 0) {
      EnsureSurveyPointLabelMtext(st, static_cast<std::size_t>(newKeepIdx), nullptr);
    }
    break;
  }

  case f2f::ReviewResolutionAction::AcceptArc:
  case f2f::ReviewResolutionAction::AcceptSquaredBuilding:
    return DismissFieldReviewItem(st, res.itemKey, log);

  case f2f::ReviewResolutionAction::KeepUnsquared:
  case f2f::ReviewResolutionAction::RestoreSquaring: {
    const f2f::ParsedFieldToFinishKey string = f2f::ParseFieldToFinishKey(res.stringKey);
    const f2f::UnsquaredBuilding entry{string.code, string.stringNumber, res.pointIds};
    auto& kept = st.drawing.fieldToFinish.unsquaredBuildings;
    const auto matchesBuilding = [&](const f2f::UnsquaredBuilding& b) {
      if (b.code != entry.code || b.stringNumber != entry.stringNumber || b.pointIds.size() < 2) return false;
      std::size_t matched = 0;
      for (int id : b.pointIds) {
        if (id > 0 && std::find(entry.pointIds.begin(), entry.pointIds.end(), id) != entry.pointIds.end()) ++matched;
      }
      const std::size_t minSize = std::min(b.pointIds.size(), entry.pointIds.size());
      return matched >= 2 && matched * 2 >= minSize;
    };
    const auto at = std::find_if(kept.begin(), kept.end(), matchesBuilding);
    const bool keep = res.action == f2f::ReviewResolutionAction::KeepUnsquared;
    if (entry.code.empty() || entry.pointIds.size() < 2 || keep != (at == kept.end())) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    auto& dismissed = st.drawing.fieldToFinish.dismissedReviewKeys;
    const std::string key =
        f2f::SquaredBuildingItemKey(entry.code, entry.stringNumber, res.pointIdA, res.pointIdB, /*keptUnsquared=*/true);
    if (!keep) {
      const std::string storedKey = f2f::SquaredBuildingItemKey(at->code, at->stringNumber, at->pointIds.front(),
                                                                at->pointIds.back(), /*keptUnsquared=*/true);
      dismissed.erase(std::remove_if(dismissed.begin(), dismissed.end(),
                                     [&](const std::string& k) { return k == key || k == storedKey; }),
                      dismissed.end());
      kept.erase(at);
      break;
    }
    kept.push_back(entry);
    if (std::find(dismissed.begin(), dismissed.end(), key) == dismissed.end()) {
      dismissed.push_back(key);
      std::sort(dismissed.begin(), dismissed.end());
    }
    break;
  }

  case f2f::ReviewResolutionAction::KeepStraight:
  case f2f::ReviewResolutionAction::RestoreArc: {
    const f2f::ParsedFieldToFinishKey string = f2f::ParseFieldToFinishKey(res.stringKey);
    const f2f::StraightSpan span{string.code, string.stringNumber, res.pointIds};
    auto& spans = st.drawing.fieldToFinish.straightSpans;
    const auto holds = [](const f2f::StraightSpan& s, int id) {
      return std::find(s.pointIds.begin(), s.pointIds.end(), id) != s.pointIds.end();
    };
    const auto at = std::find_if(spans.begin(), spans.end(), [&](const f2f::StraightSpan& s) {
      return s.code == span.code && s.stringNumber == span.stringNumber && holds(s, res.pointIdA) &&
             holds(s, res.pointIdB);
    });
    const bool keep = res.action == f2f::ReviewResolutionAction::KeepStraight;
    if (span.code.empty() || span.pointIds.size() < 2 || keep != (at == spans.end())) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    auto& dismissed = st.drawing.fieldToFinish.dismissedReviewKeys;
    if (!keep) {
      spans.erase(at);
      break;
    }
    spans.push_back(span);
    // Decided, so off the list; "Restore dismissed" brings it back with the option to draw the arc again.
    const std::string key =
        f2f::FittedArcItemKey(span.code, span.stringNumber, res.pointIdA, res.pointIdB, /*keptStraight=*/true);
    if (std::find(dismissed.begin(), dismissed.end(), key) == dismissed.end()) {
      dismissed.push_back(key);
      std::sort(dismissed.begin(), dismissed.end());
    }
    break;
  }

  case f2f::ReviewResolutionAction::ForgetAlias: {
    if (res.newRawCode.empty()) return false;
    if (!st.drawing.fieldToFinish.library.FindAlias(res.newRawCode)) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    st.drawing.fieldToFinish.library.RemoveAlias(res.newRawCode);
    break;
  }

  case f2f::ReviewResolutionAction::FlipManualUtilityPipe: {
    auto& links = st.drawing.fieldToFinish.utilityPipeLinks;
    const auto it = std::find_if(links.begin(), links.end(), [&](const f2f::ManualUtilityPipeLink& l) {
      return l.fromPointId == res.pointIdA && l.toPointId == res.pointIdB;
    });
    if (it == links.end()) return false;
    PushUndoSnapshot(st, "Field Review: " + res.label);
    std::swap(it->fromPointId, it->toPointId);
    break;
  }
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
  if (log) log->push_back("FIELDREVIEW — applied fix: " + res.label + ".");
  return true;
}

bool ApplyFieldCodeOverride(AppCommandState& st, int pointId, const std::string& correctedRaw,
                            const std::string& rememberFromCode, const std::string& rememberToCode,
                            std::vector<std::string>* log) {
  if (ActiveProjectPointsReadOnly(st) || st.blockEditActive || pointId <= 0) return false;
  const int idx = SurveyPointIndexForId(st, pointId);
  if (idx < 0 || static_cast<std::size_t>(idx) >= st.drawing.surveyPoints.size()) return false;

  PushUndoSnapshot(st, "Override field code for Pt " + std::to_string(pointId));
  const SurveyPoint& pt = st.drawing.surveyPoints[static_cast<std::size_t>(idx)];
  if (correctedRaw == pt.rawDescription) {
    st.drawing.fieldToFinish.pointCodeOverrides.erase(pointId);
  } else {
    st.drawing.fieldToFinish.pointCodeOverrides[pointId] = correctedRaw;
  }
  if (!rememberFromCode.empty() && !rememberToCode.empty()) {
    st.drawing.fieldToFinish.library.SetAlias(rememberFromCode, rememberToCode);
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
  if (log) {
    log->push_back("FIELDREVIEW — applied code override for Pt " + std::to_string(pointId) +
                   " (raw description preserved).");
  }
  return true;
}

std::size_t FixAllTypoCodeOccurrences(AppCommandState& st, const std::string& fromBaseCode,
                                      const std::string& toCode, bool rememberAlias,
                                      std::vector<std::string>* log) {
  if (ActiveProjectPointsReadOnly(st) || st.blockEditActive) return 0;
  const std::string fromUpper = f2f::UpperAscii(fromBaseCode);
  const std::string toUpper = f2f::UpperAscii(toCode);
  if (fromUpper.empty() || toUpper.empty() || fromUpper == toUpper) return 0;

  std::vector<std::pair<int, std::string>> updates;
  for (const SurveyPoint& pt : st.drawing.surveyPoints) {
    const auto ov = st.drawing.fieldToFinish.pointCodeOverrides.find(pt.id);
    const std::string& curEff =
        (ov != st.drawing.fieldToFinish.pointCodeOverrides.end()) ? ov->second : pt.rawDescription;
    if (curEff.empty()) continue;
    const std::string replaced = f2f::ReplaceBaseCodeInRaw(curEff, fromUpper, toUpper, st.drawing.fieldToFinish.library);
    if (!replaced.empty() && replaced != curEff) {
      updates.emplace_back(pt.id, replaced);
    }
  }
  if (updates.empty() && !rememberAlias) return 0;

  PushUndoSnapshot(st, "Fix all typo \"" + fromUpper + "\" -> \"" + toUpper + "\"");
  for (const auto& [pid, newCode] : updates) {
    st.drawing.fieldToFinish.pointCodeOverrides[pid] = newCode;
  }
  if (rememberAlias) {
    st.drawing.fieldToFinish.library.SetAlias(fromUpper, toUpper);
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
  if (log) {
    log->push_back("FIELDREVIEW — fixed " + std::to_string(updates.size()) + " shot(s) with typo \"" + fromUpper +
                   "\" -> \"" + toUpper + "\"" + (rememberAlias ? " (remembered for future imports)." : "."));
  }
  return updates.size();
}

bool RemoveRememberedTypoAlias(AppCommandState& st, const std::string& fromBaseCode,
                               std::vector<std::string>* log) {
  if (ActiveProjectPointsReadOnly(st) || st.blockEditActive || fromBaseCode.empty()) return false;
  if (!st.drawing.fieldToFinish.library.FindAlias(fromBaseCode)) return false;

  PushUndoSnapshot(st, "Remove remembered typo mapping \"" + fromBaseCode + "\"");
  st.drawing.fieldToFinish.library.RemoveAlias(fromBaseCode);
  RebuildFieldToFinish(st, log, /*forceEvenIfAutoOff=*/true);
  std::vector<std::string> surfLog;
  for (CadSurface& surf : st.drawing.cadSurfaces) {
    if ((surf.fieldToFinishBreaklines || surf.fieldToFinishPoints) && !surf.dataShortcutReadOnly) {
      BuildSurfaceFromSources(st, surf, log ? *log : surfLog);
      surf.builtAtRevision = st.cadGpuRevision;
    }
  }
  BumpCadGpuCache(st);
  if (log) {
    log->push_back("FIELDREVIEW — removed remembered typo mapping \"" + fromBaseCode + "\".");
  }
  return true;
}

namespace {

void EnsureStandardSymbolBlockDef(AppCommandState& st, const std::string& blockName) {
  if (blockName.empty() || CadBlockFindDef(st.drawing.blockDefs, blockName) >= 0) return;
  CadBlockDefinition def;
  def.name = blockName;
  def.description = "Field-to-Finish client standard symbol";
  EntityAttributes a;
  a.layer = "0";
  a.color = "ByBlock";
  a.linetype = "ByBlock";
  // Unit-radius circle + crosshair on layer 0 / ByBlock so it inherits the symbol's layer and color cleanly.
  def.content.userCirclesCxCyZR.insert(def.content.userCirclesCxCyZR.end(), {0.0, 0.0, 0.0, 1.0});
  def.content.userCircleAttrs.push_back(a);
  def.content.userCircleNormals.insert(def.content.userCircleNormals.end(), {0.0f, 0.0f, 1.0f});
  def.content.circleVis.emplace_back();
  def.content.userLinesFlat.insert(def.content.userLinesFlat.end(),
                                   {-1.25, 0.0, 0.0, 1.25, 0.0, 0.0, 0.0, -1.25, 0.0, 0.0, 1.25, 0.0});
  def.content.userLineAttrs.push_back(a);
  def.content.userLineAttrs.push_back(a);
  def.content.lineVis.emplace_back();
  def.content.lineVis.emplace_back();
  st.drawing.blockDefs.push_back(std::move(def));
}

}  // namespace

bool RebuildDrawingWithCodeLibrary(AppCommandState& st, const f2f::FieldCodeLibrary& targetLibrary,
                                   const StandardRebuildOptions& opts, std::vector<std::string>* log,
                                   FieldToFinishRebuildSummary* outSummary) {
  if (ActiveProjectPointsReadOnly(st)) {
    if (log) log->push_back("F2FSTANDARD — the project is read-only; nothing was rebuilt.");
    return false;
  }
  if (st.blockEditActive) {
    if (log) log->push_back("F2FSTANDARD — close the block editor first (BCLOSE).");
    return false;
  }
  if (targetLibrary.entries.empty()) {
    if (log) log->push_back("F2FSTANDARD — target code library has no entries.");
    return false;
  }

  f2f::FieldCodeLibrary nextLib = targetLibrary;
  if (opts.preserveRememberedAliases) {
    for (const f2f::FieldCodeAlias& al : st.drawing.fieldToFinish.library.aliases) {
      if (!nextLib.FindAlias(al.fromCode) && nextLib.Find(al.toCode) != nullptr) {
        nextLib.SetAlias(al.fromCode, al.toCode);
      }
    }
  }

  const std::string stdName = nextLib.name.empty() ? std::string("Client Standard") : nextLib.name;
  PushUndoSnapshot(st, "Switch Field-to-Finish standard: " + stdName);

  st.drawing.fieldToFinish.library = std::move(nextLib);
  if (opts.detachedPolicy == f2f::DetachedContentPolicy::RelinkAll) {
    EraseDetachedFieldToFinishEntities(st);
  }
  for (const f2f::FieldCodeEntry& e : st.drawing.fieldToFinish.library.entries) {
    if (opts.autoCreateMissingBlockDefs && !e.blockName.empty()) {
      EnsureStandardSymbolBlockDef(st, e.blockName);
    }
    if (!e.labelStyleName.empty()) {
      EnsureSurveyPointLabelStyleDef(st, e.labelStyleName);
    }
  }

  const FieldToFinishRebuildSummary sum =
      RebuildFieldToFinish(st, log, /*forceEvenIfAutoOff=*/true, /*syncLayerStyles=*/true);

  std::vector<std::string> surfLog;
  for (CadSurface& surf : st.drawing.cadSurfaces) {
    if ((surf.fieldToFinishBreaklines || surf.fieldToFinishPoints) && !surf.dataShortcutReadOnly) {
      BuildSurfaceFromSources(st, surf, log ? *log : surfLog);
      surf.builtAtRevision = st.cadGpuRevision;
    }
  }
  BumpCadGpuCache(st);

  if (outSummary) *outSummary = sum;
  if (log) {
    log->push_back("F2FSTANDARD — rebuilt drawing through \"" + stdName + "\" (" +
                   std::to_string(sum.stringsBuilt) + " string(s), " + std::to_string(sum.symbolsBuilt) +
                   " symbol(s), " + std::to_string(sum.pointsStyled) + " point(s) styled; point coordinates & raw codes untouched).");
  }
  return true;
}

bool ExportDrawingWithCodeLibrary(const AppCommandState& sourceState, const f2f::FieldCodeLibrary& targetLibrary,
                                  const StandardRebuildOptions& opts, const std::string& outputPath,
                                  std::vector<std::string>* log, std::string* err) {
  if (outputPath.empty()) {
    if (err) *err = "No output file path provided.";
    return false;
  }
  if (targetLibrary.entries.empty()) {
    if (err) *err = "Target code library has no entries.";
    return false;
  }
  // Never overwrite the currently open source drawing when saving a side-by-side deliverable copy.
  std::string activePath = sourceState.activeDocFilePath;
  if (activePath.empty() && sourceState.activeDrawingIdx >= 0 &&
      static_cast<std::size_t>(sourceState.activeDrawingIdx) < sourceState.documents.size()) {
    activePath = sourceState.documents[static_cast<std::size_t>(sourceState.activeDrawingIdx)].filePath;
  }
  if (PathsReferToSameFile(outputPath, activePath) ||
      (sourceState.activeDrawingIdx >= 0 &&
       static_cast<std::size_t>(sourceState.activeDrawingIdx) < sourceState.documents.size() &&
       PathsReferToSameFile(outputPath,
                            sourceState.documents[static_cast<std::size_t>(sourceState.activeDrawingIdx)].filePath))) {
    if (err) {
      *err = "Output path resolves to the currently open drawing. Choose a different filename to save a separate deliverable.";
    }
    return false;
  }

  // Clone only drawing content into a standalone AppCommandState so the active drawing is never mutated.
  AppCommandState copy;
  copy.drawing = sourceState.drawing;
  copy.activeDrawingIdx = 0;
  // Labels are written the way the user reads them here.
  copy.displayLinearPrecision = sourceState.displayLinearPrecision;
  copy.angleDisplayType = sourceState.angleDisplayType;
  copy.angleDisplayPrecision = sourceState.angleDisplayPrecision;

  std::vector<std::string> localLog;
  if (!RebuildDrawingWithCodeLibrary(copy, targetLibrary, opts, &localLog)) {
    if (err) *err = "Failed to rebuild drawing copy through the target standard.";
    return false;
  }

  // The output is never the open drawing, and the caller confirmed replacing any file there.
  const bool saved = SaveDrawingDocument(copy, outputPath.c_str(), log ? *log : localLog, /*confirmedDwgLoss=*/true);
  if (!saved) {
    if (err) *err = "Could not save rebuilt drawing to \"" + outputPath + "\".";
    return false;
  }
  if (log) {
    log->push_back("F2FSTANDARD — saved side-by-side deliverable \"" + outputPath + "\" using \"" +
                   targetLibrary.name + "\".");
  }
  return true;
}

namespace stepengine {

void RegisterFieldToFinishCommands(CommandRegistry& reg) {
  reg.Add({"f2fstandard", "f2fswitch,clientstandard",
           "Rebuild this survey through a different Field-to-Finish code library or client CAD standard, or save a side-by-side deliverable",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             st.showClientStandardWindow = true;
             log.push_back("F2FSTANDARD — Client Standard / Library Switcher opened.");
           }});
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

  reg.Add({"f2fstructtable", "structtable,utilitytable",
           "Place a live utility structure table (rim, depth, inverts, connected pipe slopes) in model space",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             PlaceUtilityStructureTable(st, args, log);
           }});

  reg.Add({"f2ftreetable", "treetable,f2ftrees",
           "Place a live tree inventory table (point, species, DBH/trunks, canopy, condition) in model space",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             PlaceTreeTable(st, args, log);
           }});

  reg.Add({"legend", "f2flegend,autolegend",
           "Place or update an automatic legend built from the codes currently used in the drawing",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             RunDrawingLegendCommand(st, args, log);
           }});

  reg.Add({"f2fconnectpipe", "connectpipe,f2fpipe",
           "Connect or disconnect a gravity utility pipe between two surveyed structures",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             ConnectUtilityPipeCommand(st, args, log);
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
