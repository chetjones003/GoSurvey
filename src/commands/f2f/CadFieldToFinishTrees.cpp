#include "f2f/CadFieldToFinishTrees.hpp"

#include "CadCommandsInternal.hpp"

#include <GoSurvey/Core/Units.hpp>
#include <GoSurvey/Document/cadtable.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

constexpr double kTreeCmdPi = 3.14159265358979323846;
constexpr double kTreeLineFrame = 1.667;
constexpr int kTreeAttachBottomCentre = 8;
constexpr double kTreeLabelHeightRatio = 0.55;

const char* kBlockNameTreeDeciduous = "F2F_TREE";
const char* kBlockNameTreeConifer = "F2F_TREE_CONIFER";

void EnsureTreeLayer(AppCommandState& st, const std::string& layerName, const std::string& color, bool syncExisting) {
  if (layerName.empty() || layerName == "0") return;
  const bool hasColor = !color.empty() && color != "ByLayer" && color != "ByBlock";
  for (CadLayerRow& existing : st.drawing.drawingLayerTable) {
    if (f2f::CodeEqualsIgnoreCase(existing.name, layerName)) {
      if (syncExisting && hasColor) existing.color = color;
      return;
    }
  }
  CadLayerRow row;
  row.name = layerName;
  if (hasColor) row.color = color;
  st.drawing.drawingLayerTable.push_back(std::move(row));
}

void EnsureTreeBlockDef(AppCommandState& st, const char* blockName, bool conifer) {
  if (CadBlockFindDef(st.drawing.blockDefs, blockName) >= 0) return;
  CadBlockDefinition def;
  def.name = blockName;
  def.description = conifer ? "Field-to-Finish conifer / evergreen tree symbol (unit trunk diameter = 1.0)"
                            : "Field-to-Finish deciduous tree symbol (unit trunk diameter = 1.0)";
  EntityAttributes a;
  a.layer = "0";
  a.color = "ByBlock";
  a.linetype = "ByBlock";

  // True-to-scale trunk core: radius 0.5 (diameter 1.0 in block units -> scales to exact trunk DBH).
  def.content.userCirclesCxCyZR.insert(def.content.userCirclesCxCyZR.end(), {0.0, 0.0, 0.0, 0.5});
  def.content.userCircleAttrs.push_back(a);
  def.content.userCircleNormals.insert(def.content.userCircleNormals.end(), {0.0f, 0.0f, 1.0f});
  def.content.circleVis.emplace_back();

  // Center crosshair inside trunk.
  def.content.userLinesFlat.insert(def.content.userLinesFlat.end(), {
      -0.35, 0.0, 0.0, 0.35, 0.0, 0.0,
       0.0, -0.35, 0.0, 0.0, 0.35, 0.0,
  });
  def.content.userLineAttrs.push_back(a);
  def.content.userLineAttrs.push_back(a);
  def.content.lineVis.emplace_back();
  def.content.lineVis.emplace_back();

  // Stylized crown silhouette around trunk: 8-point evergreen starburst for conifer, 8-lobe scalloped crown for deciduous.
  const int pts = conifer ? 16 : 24;
  auto crownPoint = [conifer, pts](int idx, double* ox, double* oy) {
    const double ang = (2.0 * kTreeCmdPi * static_cast<double>(idx % pts)) / static_cast<double>(pts);
    const double r = conifer ? ((idx % 2 == 0) ? 2.4 : 1.15) : (1.85 + 0.35 * std::sin(8.0 * ang));
    *ox = r * std::cos(ang);
    *oy = r * std::sin(ang);
  };
  for (int i = 0; i < pts; ++i) {
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
    crownPoint(i, &x0, &y0);
    crownPoint(i + 1, &x1, &y1);
    def.content.userLinesFlat.insert(def.content.userLinesFlat.end(), {x0, y0, 0.0, x1, y1, 0.0});
    def.content.userLineAttrs.push_back(a);
    def.content.lineVis.emplace_back();
  }

  st.drawing.blockDefs.push_back(std::move(def));
}

std::string TreeUnitSuffixForDrawing(int drawingInsUnits) {
  switch (drawingInsUnits) {
  case 0: return "";       // Unitless
  case 1: return " in";    // Inches
  case 2: return "'";      // Feet
  case 3: return " mi";    // Miles
  case 4: return " mm";    // Millimeters
  case 5: return " cm";    // Centimeters
  case 6: return " m";     // Meters
  case 7: return " km";    // Kilometers
  case 10: return " yd";   // Yards
  case 14: return " dm";   // Decimeters
  case 21: return "'";     // US Survey Feet
  default: return "";
  }
}

double TreeTextHeight(const AppCommandState& st, const CadAnnotation& label) {
  const double mup = AnnotativeModelUnitsPerPlottedInch(
      label, nullptr, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
      st.currentAnnotationScaleIndex);
  return std::max<double>(CadAnnotationHeightWorld(label, mup), 1.e-6);
}

void PlaceTreeLabel(const AppCommandState& st, const f2f::GeneratedTree& t, CadAnnotation& label) {
  label.kind = CadAnnotation::Kind::Mtext;
  label.text = t.labelText;
  label.rotationRad = 0.0;
  label.mtextAttach = kTreeAttachBottomCentre;

  const double h = TreeTextHeight(st, label);
  // Center the tree label cleanly above the symbol so it stays clear of the right-side survey-point label.
  const double symRadius = t.blockName.empty() ? (2.4 * t.symbolScale) : std::max(1.2 * t.symbolScale, h);
  const double clearY = std::max(symRadius + 0.55 * h, 1.35 * h);
  label.insX = t.x;
  label.insY = t.y + clearY;
  label.insZ = t.z;

  std::size_t longest = 0, lines = 0;
  for (std::size_t start = 0; start != std::string::npos; ++lines) {
    const std::size_t end = label.text.find('\n', start);
    longest = std::max(longest, (end == std::string::npos ? label.text.size() : end) - start);
    start = end == std::string::npos ? end : end + 1;
  }
  CadMtextPlaceFrame(label, (static_cast<double>(longest) * 1.15 + 2.0) * h,
                     kTreeLineFrame * static_cast<double>(lines) * h);
}

void FillTreeTableCells(const AppCommandState& st, const std::vector<f2f::GeneratedTree>& trees, CadTable& table) {
  const int decimals = std::min(std::max(st.displayLinearPrecision, 1), 2);
  const std::string suffix = TreeUnitSuffixForDrawing(st.drawing.drawingInsUnits);
  const std::vector<f2f::TreeTableRow> rows = f2f::BuildTreeTableRows(trees, decimals, suffix);

  table.cols = 5;
  table.mergeTitleRow = true;
  table.cells.clear();
  table.cells.reserve((rows.size() + 2) * 5);
  // Row 0: merged title row
  table.cells.push_back("TREE INVENTORY TABLE");
  for (int c = 1; c < 5; ++c) table.cells.emplace_back();
  // Row 1: column headers
  table.cells.insert(table.cells.end(), {"Pt #", "Species", "DBH / Trunks", "Canopy", "Condition"});
  // Data rows
  for (const f2f::TreeTableRow& r : rows) {
    table.cells.push_back(r.pointIdText);
    table.cells.push_back(r.speciesText);
    table.cells.push_back(r.dbhText);
    table.cells.push_back(r.canopyText);
    table.cells.push_back(r.conditionText);
  }
  if (rows.empty()) {
    table.cells.insert(table.cells.end(), {"—", "(no trees)", "—", "—", "—"});
  }
  table.columnWeights.clear();
  table.rowWeights.clear();
  CadTableFitToContent(&table, st.drawing.modelUnitsPerPlottedInch);
  table.cellAlignments.assign(table.cells.size(), kCadTableMiddleCenter);
}

std::vector<std::string> SplitTreeArgs(std::string_view s) {
  std::vector<std::string> out;
  std::size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == ',')) ++i;
    if (i >= s.size()) break;
    const std::size_t start = i;
    while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != ',') ++i;
    out.emplace_back(s.substr(start, i - start));
  }
  return out;
}

bool ParseTreeCmdDouble(std::string_view s, double* out) {
  if (s.empty()) return false;
  if (s.front() == '+') s.remove_prefix(1);
  double v = 0.0;
  const auto res = std::from_chars(s.data(), s.data() + s.size(), v);
  if (res.ec != std::errc{} || res.ptr != s.data() + s.size() || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

}  // namespace

f2f::TreeOptions FieldToFinishTreeOptions(int drawingInsUnits) {
  f2f::TreeOptions opts;
  // Metric DXF $INSUNITS: mm=4, cm=5, m=6, km=7, dm=14, dam=15, hm=16
  opts.metricDefault = (drawingInsUnits == 4 || drawingInsUnits == 5 || drawingInsUnits == 6 ||
                        drawingInsUnits == 7 || drawingInsUnits == 14 || drawingInsUnits == 15 ||
                        drawingInsUnits == 16);
  const bool usSurveyFoot = (drawingInsUnits == 21);
  const double mpu = GoSurvey::Core::MetersPerInsUnit(drawingInsUnits, usSurveyFoot);
  opts.metersPerUnit = (std::isfinite(mpu) && mpu > 1e-9) ? mpu : 0.3048;
  return opts;
}

void RefreshFieldToFinishTreeTables(AppCommandState& st, const std::vector<f2f::GeneratedTree>& trees) {
  for (CadTable& table : st.drawing.cadTables) {
    if (!table.treeTable) continue;
    FillTreeTableCells(st, trees, table);
  }
}

void SyncFieldToFinishTrees(AppCommandState& st, const f2f::FieldToFinishResult& built,
                            const std::unordered_map<std::string, std::uint64_t>& oldCircleIds,
                            const std::unordered_map<std::string, std::uint64_t>& oldBlockIds,
                            bool syncLayerStyles, FieldToFinishRebuildSummary* summary) {
  auto& d = st.drawing;
  const std::unordered_set<std::string> detached(d.fieldToFinish.detachedKeys.begin(),
                                                 d.fieldToFinish.detachedKeys.end());
  if (summary) summary->treesBuilt = built.trees.size();

  std::vector<std::pair<std::string, const f2f::GeneratedTree*>> wantedLabels;
  for (const f2f::GeneratedTree& t : built.trees) {
    const std::string symKey = f2f::TreeSymbolKey(t.pointId, t.code);
    const std::string customSymKey = "SYM:" + std::to_string(t.pointId) + ":" + t.code;
    const bool symDetached = (detached.count(symKey) != 0) || (detached.count(customSymKey) != 0);

    // 1. Auto-created scaled tree symbol (when no custom blockName is set on the code entry).
    if (t.blockName.empty() && !symDetached) {
      const char* defName = t.conifer ? kBlockNameTreeConifer : kBlockNameTreeDeciduous;
      EnsureTreeBlockDef(st, defName, t.conifer);
      EnsureTreeLayer(st, t.layer, t.color, syncLayerStyles);

      CadBlockRef ref;
      ref.defName = defName;
      ref.xf.x = t.x;
      ref.xf.y = t.y;
      ref.xf.z = t.z;
      ref.xf.sx = t.symbolScale;
      ref.xf.sy = t.symbolScale;
      ref.xf.sz = t.symbolScale;
      d.cadBlockRefs.push_back(std::move(ref));

      EntityAttributes attrs;
      const auto oldIt = oldBlockIds.find(symKey);
      attrs.id = (oldIt != oldBlockIds.end()) ? oldIt->second : 0;
      attrs.layer = t.layer.empty() ? "0" : t.layer;
      attrs.color = (attrs.layer != "0") ? "ByLayer" : (t.color.empty() ? "ByLayer" : t.color);
      attrs.fieldToFinishKey = symKey;
      d.cadBlockRefAttrs.push_back(std::move(attrs));
      if (summary) ++summary->symbolsBuilt;
    }

    // 2. Managed canopy / dripline circle.
    const std::string canopyKey = f2f::TreeCanopyKey(t.pointId, t.code);
    if (t.hasCanopy && t.canopyRadius > 1e-6 && detached.count(canopyKey) == 0 && !symDetached) {
      EnsureTreeLayer(st, t.layer, t.color, syncLayerStyles);
      d.pushCircle(CadCircleRecord{t.x, t.y, t.z, t.canopyRadius});
      PushCircleNormal(d.userCircleNormals);

      EntityAttributes attrs;
      const auto oldIt = oldCircleIds.find(canopyKey);
      attrs.id = (oldIt != oldCircleIds.end()) ? oldIt->second : 0;
      attrs.layer = t.layer.empty() ? "0" : t.layer;
      attrs.color = (attrs.layer != "0") ? "ByLayer" : (t.color.empty() ? "ByLayer" : t.color);
      attrs.linetype = "DASHED";
      attrs.fieldToFinishKey = canopyKey;
      d.userCircleAttrs.push_back(std::move(attrs));
    }

    // 3. Managed upright MTEXT tree label.
    const std::string labelKey = f2f::TreeLabelKey(t.pointId, t.code);
    if (d.fieldToFinish.library.treeShowLabel && !t.labelText.empty() && detached.count(labelKey) == 0 && !symDetached) {
      wantedLabels.emplace_back(labelKey, &t);
    }
  }

  // Sync managed tree MTEXT labels (preserving annotation IDs across rebuilds).
  std::unordered_map<std::string, std::size_t> wantedAt;
  for (std::size_t i = 0; i < wantedLabels.size(); ++i) wantedAt.emplace(wantedLabels[i].first, i);
  std::vector<char> present(wantedLabels.size(), 0);

  for (std::size_t i = std::min(d.cadAnnotations.size(), d.cadAnnotationAttrs.size()); i-- > 0;) {
    const std::string& key = d.cadAnnotationAttrs[i].fieldToFinishKey;
    if (key.empty() || !f2f::ParseFieldToFinishKey(key).isTreeLabel) continue;
    const auto it = wantedAt.find(key);
    if (it == wantedAt.end() || present[it->second]) {
      EraseCadAnnotationAtIndex(st, i);
      continue;
    }
    present[it->second] = 1;
    const f2f::GeneratedTree& t = *wantedLabels[it->second].second;
    PlaceTreeLabel(st, t, d.cadAnnotations[i]);
    d.cadAnnotationAttrs[i].layer = t.layer.empty() ? "0" : t.layer;
  }

  for (std::size_t i = 0; i < wantedLabels.size(); ++i) {
    if (present[i]) continue;
    const f2f::GeneratedTree& t = *wantedLabels[i].second;
    CadAnnotation label;
    StampActiveTextStyleOnNewText(st, label);
    label.plottedHeightInches = std::max(0.05, d.defaultPlottedTextHeightInches * kTreeLabelHeightRatio);
    label.ovHeight = true;
    PlaceTreeLabel(st, t, label);
    EntityAttributes attrs;
    attrs.layer = t.layer.empty() ? "0" : t.layer;
    attrs.fieldToFinishKey = wantedLabels[i].first;
    d.cadAnnotations.push_back(std::move(label));
    d.cadAnnotationAttrs.push_back(std::move(attrs));
  }

  // 4. Refresh any placed live tree inventory tables.
  RefreshFieldToFinishTreeTables(st, built.trees);
}

bool PlaceTreeTable(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back("F2FTREETABLE — the project is read-only; no table was placed.");
    return false;
  }
  if (st.blockEditActive) {
    log.push_back("F2FTREETABLE — close the block editor first (BCLOSE).");
    return false;
  }

  const auto& f = st.drawing.fieldToFinish;
  const f2f::FieldReviewThresholds t = EffectiveFieldReviewThresholds(st);
  f2f::ArcFitOptions arcs{t.arcTolerance, t.arcMinRadius, t.arcMaxRadius, f.straightSpans};
  f2f::BuildingSquareOptions sq{t.buildingSquareAngleDeg, t.buildingSquareMaxMove, 15.0, f.unsquaredBuildings};
  const std::unordered_set<std::string> detached(f.detachedKeys.begin(), f.detachedKeys.end());
  const f2f::FieldToFinishResult built =
      f2f::BuildFieldToFinish(st.drawing.surveyPoints, f.library, detached, f.pointCodeOverrides, arcs, sq,
                              f.utilityPipeLinks, FieldToFinishTreeOptions(st.drawing.drawingInsUnits));
  if (built.trees.empty()) {
    log.push_back("F2FTREETABLE — no tree shots found. Shoot TREE codes (e.g. 'TREE 18 OAK') first.");
    return false;
  }

  const std::vector<std::string> toks = SplitTreeArgs(args);
  double insX = 0.0, insY = 0.0;
  if (toks.size() == 2) {
    double wx = 0.0, wy = 0.0;
    if (!ParseTreeCmdDouble(toks[0], &wx) || !ParseTreeCmdDouble(toks[1], &wy)) {
      log.push_back("F2FTREETABLE — insertion X and Y must be finite numbers.");
      return false;
    }
    CadCoord::LocalFromWorld(st, wx, wy, &insX, &insY);
  } else if (toks.empty()) {
    double minX = built.trees.front().x;
    double maxX = minX;
    double maxY = built.trees.front().y;
    for (const f2f::GeneratedTree& tr : built.trees) {
      minX = std::min(minX, tr.x);
      maxX = std::max(maxX, tr.x);
      maxY = std::max(maxY, tr.y);
    }
    const double pad = std::max(20.0, 0.15 * (maxX - minX));
    insX = maxX + pad;
    insY = maxY;
  } else {
    log.push_back("F2FTREETABLE — usage: F2FTREETABLE [x y].");
    return false;
  }

  CadTable table;
  table.insX = insX;
  table.insY = insY;
  table.insZ = CadCommitElevation(st);
  table.treeTable = true;
  if (const TextStyle* ts = ActiveTextStyle(st)) table.fontFamily = ts->fontFamily;
  table.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
  FillTreeTableCells(st, built.trees, table);

  PushUndoSnapshot(st, "Place tree inventory table");
  st.drawing.cadTables.push_back(std::move(table));
  AppendNewObjectAttrs(st, st.drawing.cadTableAttrs, st.drawing.cadTables.size(), ObjectLayerKind::Table, {});
  EnsureAttrCounts(st);
  BumpCadGpuCache(st);
  log.push_back("F2FTREETABLE — placed live tree inventory table (" + std::to_string(built.trees.size()) +
                " tree(s)).");
  return true;
}
