#include "f2f/CadFieldToFinishUtilities.hpp"

#include "CadCommandsInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Document/cadtable.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

constexpr double kUtilCmdPi = 3.14159265358979323846;
constexpr double kUtilLineFrame = 1.667;
constexpr int kUtilAttachTopCentre = 2;
constexpr int kUtilAttachBottomCentre = 8;

const char* kBlockNameMh = "F2F_UTIL_MH";
const char* kBlockNameCb = "F2F_UTIL_CB";

void EnsureUtilityLayer(AppCommandState& st, const std::string& layerName, const std::string& color,
                        bool syncExisting) {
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

void EnsureUtilityBlockDef(AppCommandState& st, const char* blockName, bool squareCatchBasin) {
  if (CadBlockFindDef(st.drawing.blockDefs, blockName) >= 0) return;
  CadBlockDefinition def;
  def.name = blockName;
  def.description = squareCatchBasin ? "Field-to-Finish catch basin / inlet symbol"
                                     : "Field-to-Finish manhole / utility structure symbol";
  EntityAttributes a;
  a.layer = "0";
  a.color = "ByBlock";
  a.linetype = "ByBlock";

  if (squareCatchBasin) {
    // 2x2 unit square with diagonal grate bars centered at origin.
    def.content.userLinesFlat.insert(def.content.userLinesFlat.end(), {
        -1.0, -1.0, 0.0,  1.0, -1.0, 0.0,
         1.0, -1.0, 0.0,  1.0,  1.0, 0.0,
         1.0,  1.0, 0.0, -1.0,  1.0, 0.0,
        -1.0,  1.0, 0.0, -1.0, -1.0, 0.0,
        -1.0, -1.0, 0.0,  1.0,  1.0, 0.0,
        -1.0,  1.0, 0.0,  1.0, -1.0, 0.0,
    });
    for (int i = 0; i < 6; ++i) {
      def.content.userLineAttrs.push_back(a);
      def.content.lineVis.emplace_back();
    }
  } else {
    // Unit-radius manhole circle with inner crosshairs.
    def.content.userCirclesCxCyZR.insert(def.content.userCirclesCxCyZR.end(), {0.0, 0.0, 0.0, 1.0});
    def.content.userCircleAttrs.push_back(a);
    def.content.userCircleNormals.insert(def.content.userCircleNormals.end(), {0.0f, 0.0f, 1.0f});
    def.content.circleVis.emplace_back();
    def.content.userLinesFlat.insert(def.content.userLinesFlat.end(), {
        -0.7, 0.0, 0.0, 0.7, 0.0, 0.0,
         0.0, -0.7, 0.0, 0.0, 0.7, 0.0,
    });
    def.content.userLineAttrs.push_back(a);
    def.content.userLineAttrs.push_back(a);
    def.content.lineVis.emplace_back();
    def.content.lineVis.emplace_back();
  }
  st.drawing.blockDefs.push_back(std::move(def));
}

bool IsCatchBasinCode(std::string_view code) {
  return code == "CB" || code == "INLET" || code == "DI" || code == "CI" || code == "GRATE";
}

std::string UnitSuffixForDrawing(int drawingInsUnits) {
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
  default: return "";      // Never mislabel unknown units as feet
  }
}

std::string FormatPipeLabelText(const AppCommandState& st, const f2f::UtilityPipe& p) {
  std::string text;
  if (std::isfinite(p.sizeInches) && p.sizeInches > 0.0 && p.sizeInches <= 240.0) {
    const double r = std::round(p.sizeInches);
    if (std::fabs(p.sizeInches - r) < 1e-6) {
      text += std::to_string(static_cast<int>(r)) + "\"";
    } else {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%.1f\"", p.sizeInches);
      text += buf;
    }
  }
  if (!p.material.empty()) {
    if (!text.empty()) text.push_back(' ');
    text += p.material;
  }
  const int decimals = std::min(st.displayLinearPrecision, 1);
  if (!text.empty()) text += " \xC2\xB7 ";
  text += FormatLinear(p.length, decimals) + UnitSuffixForDrawing(st.drawing.drawingInsUnits);
  if (p.hasSlope) {
    char sbuf[48];
    std::snprintf(sbuf, sizeof(sbuf), " @ %.2f%%", p.slopePct);
    text += sbuf;
    if (p.reverseSlope) text += " (REV)";
  }
  return text;
}

double UtilTextHeight(const AppCommandState& st, const CadAnnotation& label) {
  return std::max<double>(CadAnnotationHeightWorld(label, st.drawing.modelUnitsPerPlottedInch), 1.e-6);
}

void PlacePipeLabel(const AppCommandState& st, const f2f::UtilityPipe& p, CadAnnotation& label) {
  const double dx = p.toX - p.fromX;
  const double dy = p.toY - p.fromY;
  double angle = std::atan2(dy, dx);
  // Keep label upright (readable from bottom or right).
  const bool flipped = std::cos(angle) < -1.e-9 || (std::fabs(std::cos(angle)) <= 1.e-9 && std::sin(angle) < 0.0);
  if (flipped) angle += angle > 0.0 ? -kUtilCmdPi : kUtilCmdPi;

  label.kind = CadAnnotation::Kind::Mtext;
  label.text = FormatPipeLabelText(st, p);
  label.rotationRad = angle;
  label.mtextAttach = kUtilAttachBottomCentre;

  const double h = UtilTextHeight(st, label);
  const double nx = -std::sin(angle);
  const double ny = std::cos(angle);
  const double offset = 0.6 * h;
  label.insX = 0.5 * (p.fromX + p.toX) + nx * offset;
  label.insY = 0.5 * (p.fromY + p.toY) + ny * offset;
  label.insZ = 0.5 * (p.startInvert + p.endInvert);

  std::size_t longest = 0, lines = 0;
  for (std::size_t start = 0; start != std::string::npos; ++lines) {
    const std::size_t end = label.text.find('\n', start);
    longest = std::max(longest, (end == std::string::npos ? label.text.size() : end) - start);
    start = end == std::string::npos ? end : end + 1;
  }
  CadMtextPlaceFrame(label, (static_cast<double>(longest) + 2.0) * h,
                     kUtilLineFrame * static_cast<double>(lines) * h);
}

void FillUtilityTableCells(const AppCommandState& st, const f2f::UtilityNetwork& network, CadTable& table) {
  const int decimals = std::min(std::max(st.displayLinearPrecision, 2), 3);
  const std::string suffix = UnitSuffixForDrawing(st.drawing.drawingInsUnits);
  const std::vector<f2f::UtilityStructureTableRow> rows =
      f2f::BuildUtilityStructureTableRows(network, decimals, suffix);

  table.cols = 6;
  table.mergeTitleRow = true;
  table.cells.clear();
  table.cells.reserve((rows.size() + 2) * 6);
  // Row 0: merged title row
  table.cells.push_back("UTILITY STRUCTURE TABLE");
  for (int c = 1; c < 6; ++c) table.cells.emplace_back();
  // Row 1: column headers
  table.cells.insert(table.cells.end(), {"Structure", "Pt #", "Rim", "Depth", "Inverts", "Pipes / Slope"});
  // Data rows
  for (const f2f::UtilityStructureTableRow& r : rows) {
    table.cells.push_back(r.structureName);
    table.cells.push_back(r.pointIdText);
    table.cells.push_back(r.rimText);
    table.cells.push_back(r.depthText);
    table.cells.push_back(r.invertsText);
    table.cells.push_back(r.pipesText);
  }
  if (rows.empty()) {
    table.cells.insert(table.cells.end(), {"(no structures)", "—", "—", "—", "—", "—"});
  }
  table.columnWeights.clear();
  table.rowWeights.clear();
  CadTableFitToContent(&table, st.drawing.modelUnitsPerPlottedInch);
  table.cellAlignments.assign(table.cells.size(), kCadTableMiddleCenter);
}

std::vector<std::string> SplitArgsWhitespace(std::string_view s) {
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

bool ParseCmdDouble(std::string_view s, double* out) {
  if (s.empty()) return false;
  if (s.front() == '+') s.remove_prefix(1);
  double v = 0.0;
  const auto res = std::from_chars(s.data(), s.data() + s.size(), v);
  if (res.ec != std::errc{} || res.ptr != s.data() + s.size() || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

bool ParseCmdInt(std::string_view s, int* out) {
  if (s.empty()) return false;
  if (s.front() == '#') s.remove_prefix(1);
  int v = 0;
  const auto res = std::from_chars(s.data(), s.data() + s.size(), v);
  if (res.ec != std::errc{} || res.ptr != s.data() + s.size() || v <= 0) return false;
  *out = v;
  return true;
}

}  // namespace

void RefreshUtilityStructureTables(AppCommandState& st, const f2f::UtilityNetwork& network) {
  for (CadTable& table : st.drawing.cadTables) {
    if (!table.utilityStructureTable) continue;
    FillUtilityTableCells(st, network, table);
  }
}

void SyncFieldToFinishUtilities(AppCommandState& st, const f2f::FieldToFinishResult& built,
                                const std::unordered_map<std::string, std::uint64_t>& oldPolyIds,
                                const std::unordered_map<std::string, std::uint64_t>& oldBlockIds,
                                bool syncLayerStyles, FieldToFinishRebuildSummary* summary) {
  auto& d = st.drawing;
  const std::unordered_set<std::string> detached(d.fieldToFinish.detachedKeys.begin(),
                                                 d.fieldToFinish.detachedKeys.end());
  const f2f::UtilityNetwork& net = built.utilityNetwork;
  if (summary) {
    summary->utilityStructures = net.structures.size();
    summary->utilityPipes = net.pipes.size();
  }

  // 1. Auto-created standard structure symbols (for structures without a custom blockName on their code entry).
  const double symScale = std::max(0.5, 0.08 * static_cast<double>(std::max(d.modelUnitsPerPlottedInch, 1.0f)));
  for (const f2f::UtilityStructure& s : net.structures) {
    if (!s.blockName.empty()) continue;  // Regular F2F symbol already handles custom blockName.
    const std::string symKey = f2f::UtilitySymbolKey(s.pointId, s.code);
    if (detached.count(symKey) != 0) continue;

    const bool isCb = IsCatchBasinCode(s.code);
    const char* defName = isCb ? kBlockNameCb : kBlockNameMh;
    EnsureUtilityBlockDef(st, defName, isCb);
    EnsureUtilityLayer(st, s.layer, s.color, syncLayerStyles);

    CadBlockRef ref;
    ref.defName = defName;
    ref.xf.x = s.x;
    ref.xf.y = s.y;
    ref.xf.z = s.rimElevation;
    ref.xf.sx = symScale;
    ref.xf.sy = symScale;
    ref.xf.sz = symScale;
    d.cadBlockRefs.push_back(std::move(ref));

    EntityAttributes attrs;
    const auto oldIt = oldBlockIds.find(symKey);
    attrs.id = (oldIt != oldBlockIds.end()) ? oldIt->second : 0;
    attrs.layer = s.layer.empty() ? "0" : s.layer;
    attrs.color = (attrs.layer != "0") ? "ByLayer" : (s.color.empty() ? "ByLayer" : s.color);
    attrs.fieldToFinishKey = symKey;
    d.cadBlockRefAttrs.push_back(std::move(attrs));
    if (summary) ++summary->symbolsBuilt;
  }

  // 2. Managed 3D invert-to-invert pipe polylines and downhill flow arrows.
  const double arrowLen = std::max(1.0, 0.14 * static_cast<double>(std::max(d.modelUnitsPerPlottedInch, 1.0f)));
  const double arrowHalfW = 0.35 * arrowLen;

  auto emitPoly = [&](const std::vector<CadPolyVertex>& verts, bool closed, const std::string& layer,
                      const std::string& color, const std::string& key) {
    if (verts.size() < 2) return;
    EnsureUtilityLayer(st, layer, color, syncLayerStyles);
    if (d.userPolylineOffsets.empty()) d.userPolylineOffsets.push_back(0);
    const int baseVert = d.userPolylineOffsets.back();
    SyncPolylineBulge(d.userPolylineVertsBulge, d.userPolylineVerts.size());
    for (const CadPolyVertex& v : verts) {
      d.pushVertex(v);
      d.userPolylineVertsBulge.push_back(0.0);
    }
    d.userPolylineOffsets.push_back(baseVert + static_cast<int>(verts.size()));
    SyncPolylineBulge(d.userPolylineVertsBulge, d.userPolylineVerts.size());
    SyncPolylineNormal(d.userPolylineVertsNormal, d.userPolylineVerts.size());
    d.userPolylineClosed.push_back(closed ? 1u : 0u);

    EntityAttributes attrs;
    const auto oldIt = oldPolyIds.find(key);
    attrs.id = (oldIt != oldPolyIds.end()) ? oldIt->second : 0;
    attrs.layer = layer.empty() ? "0" : layer;
    attrs.color = (attrs.layer != "0") ? "ByLayer" : (color.empty() ? "ByLayer" : color);
    attrs.linetype = "ByLayer";
    attrs.fieldToFinishKey = key;
    d.userPolylineAttrs.push_back(std::move(attrs));
  };

  std::vector<std::pair<std::string, const f2f::UtilityPipe*>> wantedLabels;
  for (const f2f::UtilityPipe& p : net.pipes) {
    if (detached.count(p.pipeKey) == 0) {
      emitPoly({{p.fromX, p.fromY, p.startInvert}, {p.toX, p.toY, p.endInvert}}, /*closed=*/false, p.layer, p.color,
               p.pipeKey);
    }

    // Downhill flow arrow at midpoint (higher invert -> lower invert; omitted when flat or missing inverts).
    const std::string arrowKey = f2f::UtilityArrowKey(p.fromPointId, p.toPointId);
    if (p.hasSlope && !p.flatSlope && p.length > 1e-6 && detached.count(arrowKey) == 0 &&
        detached.count(p.pipeKey) == 0) {
      const double dirSign = p.reverseSlope ? -1.0 : 1.0;
      const double ux = dirSign * (p.toX - p.fromX) / p.length;
      const double uy = dirSign * (p.toY - p.fromY) / p.length;
      const double px = -uy;
      const double py = ux;
      const double mx = 0.5 * (p.fromX + p.toX);
      const double my = 0.5 * (p.fromY + p.toY);
      const double mz = 0.5 * (p.startInvert + p.endInvert);
      const double clampedLen = std::min(arrowLen, 0.35 * p.length);
      const double halfW = std::min(arrowHalfW, 0.35 * clampedLen);
      emitPoly({
                   {mx + 0.5 * clampedLen * ux, my + 0.5 * clampedLen * uy, mz},
                   {mx - 0.5 * clampedLen * ux + halfW * px, my - 0.5 * clampedLen * uy + halfW * py, mz},
                   {mx - 0.5 * clampedLen * ux - halfW * px, my - 0.5 * clampedLen * uy - halfW * py, mz},
               },
               /*closed=*/true, p.layer, p.color, arrowKey);
    }

    const std::string labelKey = f2f::UtilityLabelKey(p.fromPointId, p.toPointId);
    if (detached.count(labelKey) == 0 && detached.count(p.pipeKey) == 0) {
      wantedLabels.emplace_back(labelKey, &p);
    }
  }

  // 3. Sync managed pipe slope/size/material MTEXT labels (preserving IDs across rebuilds).
  std::unordered_map<std::string, std::size_t> wantedAt;
  for (std::size_t i = 0; i < wantedLabels.size(); ++i) wantedAt.emplace(wantedLabels[i].first, i);
  std::vector<char> present(wantedLabels.size(), 0);

  for (std::size_t i = std::min(d.cadAnnotations.size(), d.cadAnnotationAttrs.size()); i-- > 0;) {
    const std::string& key = d.cadAnnotationAttrs[i].fieldToFinishKey;
    if (key.empty() || !f2f::ParseFieldToFinishKey(key).isUtilityLabel) continue;
    const auto it = wantedAt.find(key);
    if (it == wantedAt.end() || present[it->second]) {
      EraseCadAnnotationAtIndex(st, i);
      continue;
    }
    present[it->second] = 1;
    const f2f::UtilityPipe& p = *wantedLabels[it->second].second;
    PlacePipeLabel(st, p, d.cadAnnotations[i]);
    d.cadAnnotationAttrs[i].layer = p.layer.empty() ? "0" : p.layer;
  }

  for (std::size_t i = 0; i < wantedLabels.size(); ++i) {
    if (present[i]) continue;
    const f2f::UtilityPipe& p = *wantedLabels[i].second;
    CadAnnotation label;
    label.plottedHeightInches = d.defaultPlottedTextHeightInches;
    StampActiveTextStyleOnNewText(st, label);
    PlacePipeLabel(st, p, label);
    EntityAttributes attrs;
    attrs.layer = p.layer.empty() ? "0" : p.layer;
    attrs.fieldToFinishKey = wantedLabels[i].first;
    d.cadAnnotations.push_back(std::move(label));
    d.cadAnnotationAttrs.push_back(std::move(attrs));
  }

  // 4. Refresh any placed live utility structure tables.
  RefreshUtilityStructureTables(st, net);
}

bool PlaceUtilityStructureTable(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back("F2FSTRUCTTABLE — the project is read-only; no table was placed.");
    return false;
  }
  if (st.blockEditActive) {
    log.push_back("F2FSTRUCTTABLE — close the block editor first (BCLOSE).");
    return false;
  }

  const auto& f = st.drawing.fieldToFinish;
  const f2f::FieldReviewThresholds t = EffectiveFieldReviewThresholds(st);
  f2f::ArcFitOptions arcs{t.arcTolerance, t.arcMinRadius, t.arcMaxRadius, f.straightSpans};
  f2f::BuildingSquareOptions sq{t.buildingSquareAngleDeg, t.buildingSquareMaxMove, 15.0, f.unsquaredBuildings};
  const std::unordered_set<std::string> detached(f.detachedKeys.begin(), f.detachedKeys.end());
  const f2f::FieldToFinishResult built =
      f2f::BuildFieldToFinish(st.drawing.surveyPoints, f.library, detached, f.pointCodeOverrides, arcs, sq,
                              f.utilityPipeLinks);
  if (built.utilityNetwork.structures.empty()) {
    log.push_back("F2FSTRUCTTABLE — no utility structures found. Shoot MH/CB codes or add INV/RIM attributes first.");
    return false;
  }

  const std::vector<std::string> toks = SplitArgsWhitespace(args);
  double insX = 0.0, insY = 0.0;
  if (toks.size() == 2) {
    double wx = 0.0, wy = 0.0;
    if (!ParseCmdDouble(toks[0], &wx) || !ParseCmdDouble(toks[1], &wy)) {
      log.push_back("F2FSTRUCTTABLE — insertion X and Y must be finite numbers.");
      return false;
    }
    CadCoord::LocalFromWorld(st, wx, wy, &insX, &insY);
  } else if (toks.empty()) {
    // Default insertion slightly to the right of the utility structures' bounding box.
    double maxX = built.utilityNetwork.structures.front().x;
    double maxY = built.utilityNetwork.structures.front().y;
    double minX = maxX;
    for (const f2f::UtilityStructure& s : built.utilityNetwork.structures) {
      minX = std::min(minX, s.x);
      maxX = std::max(maxX, s.x);
      maxY = std::max(maxY, s.y);
    }
    const double pad = std::max(20.0, 0.15 * (maxX - minX));
    insX = maxX + pad;
    insY = maxY;
  } else {
    log.push_back("F2FSTRUCTTABLE — usage: F2FSTRUCTTABLE [x y].");
    return false;
  }

  CadTable table;
  table.insX = insX;
  table.insY = insY;
  table.insZ = CadCommitElevation(st);
  table.utilityStructureTable = true;
  if (const TextStyle* ts = ActiveTextStyle(st)) table.fontFamily = ts->fontFamily;
  table.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
  FillUtilityTableCells(st, built.utilityNetwork, table);

  PushUndoSnapshot(st, "Place utility structure table");
  st.drawing.cadTables.push_back(std::move(table));
  AppendNewObjectAttrs(st, st.drawing.cadTableAttrs, st.drawing.cadTables.size(), ObjectLayerKind::Table, {});
  EnsureAttrCounts(st);
  BumpCadGpuCache(st);
  log.push_back("F2FSTRUCTTABLE — placed live utility structure table (" +
                std::to_string(built.utilityNetwork.structures.size()) + " structure(s), " +
                std::to_string(built.utilityNetwork.pipes.size()) + " pipe(s)).");
  return true;
}

bool ConnectUtilityPipeCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back("F2FCONNECTPIPE — the project is read-only; nothing was changed.");
    return false;
  }
  if (st.blockEditActive) {
    log.push_back("F2FCONNECTPIPE — close the block editor first (BCLOSE).");
    return false;
  }

  const std::vector<std::string> toks = SplitArgsWhitespace(args);
  if (toks.size() < 2) {
    log.push_back("F2FCONNECTPIPE — usage: F2FCONNECTPIPE <fromPt#> <toPt#> [size] [material]  |  "
                  "F2FCONNECTPIPE REMOVE <fromPt#> <toPt#>.");
    return false;
  }

  const bool isRemove = f2f::CodeEqualsIgnoreCase(toks[0], "REMOVE") || f2f::CodeEqualsIgnoreCase(toks[0], "DEL");
  const std::size_t idOffset = isRemove ? 1 : 0;
  int fromId = 0, toId = 0;
  if (toks.size() < idOffset + 2 || !ParseCmdInt(toks[idOffset], &fromId) ||
      !ParseCmdInt(toks[idOffset + 1], &toId) || fromId == toId) {
    log.push_back("F2FCONNECTPIPE — provide two distinct positive survey point numbers.");
    return false;
  }

  auto& links = st.drawing.fieldToFinish.utilityPipeLinks;
  const auto sameUnordered = [&](const f2f::ManualUtilityPipeLink& l) {
    return (l.fromPointId == fromId && l.toPointId == toId) || (l.fromPointId == toId && l.toPointId == fromId);
  };

  if (isRemove) {
    const auto it = std::find_if(links.begin(), links.end(), sameUnordered);
    if (it == links.end()) {
      log.push_back("F2FCONNECTPIPE — no manual pipe connection between Pt " + std::to_string(fromId) + " and Pt " +
                    std::to_string(toId) + ".");
      return false;
    }
    PushUndoSnapshot(st, "Disconnect utility pipe");
    links.erase(it);
    RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
    log.push_back("F2FCONNECTPIPE — removed manual pipe between Pt " + std::to_string(fromId) + " and Pt " +
                  std::to_string(toId) + ".");
    return true;
  }

  if (SurveyPointIndexForId(st, fromId) < 0 || SurveyPointIndexForId(st, toId) < 0) {
    log.push_back("F2FCONNECTPIPE — both survey point numbers must exist in the drawing.");
    return false;
  }

  // Verify both endpoints resolve to surveyed utility structures so we never store dead links.
  {
    const auto& f = st.drawing.fieldToFinish;
    const f2f::FieldReviewThresholds t = EffectiveFieldReviewThresholds(st);
    f2f::ArcFitOptions arcs{t.arcTolerance, t.arcMinRadius, t.arcMaxRadius, f.straightSpans};
    f2f::BuildingSquareOptions sq{t.buildingSquareAngleDeg, t.buildingSquareMaxMove, 15.0, f.unsquaredBuildings};
    const std::unordered_set<std::string> detached(f.detachedKeys.begin(), f.detachedKeys.end());
    const f2f::FieldToFinishResult built =
        f2f::BuildFieldToFinish(st.drawing.surveyPoints, f.library, detached, f.pointCodeOverrides, arcs, sq,
                                f.utilityPipeLinks);
    auto hasStruct = [&](int pid) {
      return std::any_of(built.utilityNetwork.structures.begin(), built.utilityNetwork.structures.end(),
                         [pid](const f2f::UtilityStructure& s) { return s.pointId == pid; });
    };
    if (!hasStruct(fromId) || !hasStruct(toId)) {
      const int badId = !hasStruct(fromId) ? fromId : toId;
      log.push_back("F2FCONNECTPIPE — Pt " + std::to_string(badId) +
                    " is not a utility structure (mark its code as Utility Structure in F2FLIBRARY or add RIM/INV/DIP attributes).");
      return false;
    }
  }

  f2f::ManualUtilityPipeLink link;
  link.fromPointId = fromId;
  link.toPointId = toId;
  if (toks.size() > idOffset + 2) {
    std::string tail;
    for (std::size_t i = idOffset + 2; i < toks.size(); ++i) {
      if (!tail.empty()) tail.push_back(' ');
      tail += toks[i];
    }
    const f2f::ParsedUtilityAttributes parsed = f2f::ParseUtilityStructureAttributes(tail, 0.0);
    link.sizeInches = parsed.defaultSizeInches;
    link.material = parsed.defaultMaterial;
    if (link.sizeInches <= 0.0 && link.material.empty()) {
      // Allow plain "<size>" or "<size> <material>" or "<material>".
      double sz = 0.0;
      if (ParseCmdDouble(toks[idOffset + 2], &sz) && sz > 0.0 && sz <= 240.0) {
        link.sizeInches = sz;
        if (toks.size() > idOffset + 3) link.material = f2f::UpperAscii(toks[idOffset + 3]);
      } else {
        link.material = f2f::UpperAscii(toks[idOffset + 2]);
      }
    }
  }

  PushUndoSnapshot(st, "Connect utility pipe Pt " + std::to_string(fromId) + " -> Pt " + std::to_string(toId));
  links.erase(std::remove_if(links.begin(), links.end(), sameUnordered), links.end());
  links.push_back(link);
  RebuildFieldToFinish(st, &log, /*forceEvenIfAutoOff=*/true);
  log.push_back("F2FCONNECTPIPE — connected Pt " + std::to_string(fromId) + " -> Pt " + std::to_string(toId) + ".");
  return true;
}
