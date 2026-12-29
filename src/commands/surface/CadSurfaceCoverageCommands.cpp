// Surface Coverage Map commands: live shading, legend table, and poor-area boundary export (#1870).
#include "CadCommandsInternal.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Core/Units.hpp>
#include <GoSurvey/Terrain/surfacecoverage.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

std::string LinearUnitSuffix(int drawingInsUnits) {
  switch (drawingInsUnits) {
    case 0:
    case 2:
    case 21: return "ft";
    case 1: return "in";
    case 3: return "mi";
    case 4: return "mm";
    case 5: return "cm";
    case 6: return "m";
    case 7: return "km";
    default: return "u";
  }
}

std::string AreaUnitSuffix(int drawingInsUnits) {
  switch (drawingInsUnits) {
    case 0:
    case 2:
    case 21: return "sq ft";
    case 1: return "sq in";
    case 3: return "sq mi";
    case 4: return "sq mm";
    case 5: return "sq cm";
    case 6: return "sq m";
    case 7: return "sq km";
    default: return "sq u";
  }
}

std::string FormatAdaptiveScalar(double value, int defaultDecimals) {
  if (!std::isfinite(value)) return "inf";
  const double a = std::fabs(value);
  char buf[64];
  if (a == 0.0) {
    std::snprintf(buf, sizeof(buf), "%.*f", defaultDecimals, 0.0);
    return buf;
  }
  if (a < 1.0) {
    std::snprintf(buf, sizeof(buf), "%.4g", value);
    return buf;
  }
  if (a < 10.0 && defaultDecimals < 2) {
    std::snprintf(buf, sizeof(buf), "%.2f", value);
    return buf;
  }
  if (a < 100.0 && defaultDecimals < 1) {
    std::snprintf(buf, sizeof(buf), "%.1f", value);
    return buf;
  }
  std::snprintf(buf, sizeof(buf), "%.*f", defaultDecimals, value);
  return buf;
}

std::string FormatMetricValue(SurfaceCoverageMetric metric, double value, int drawingInsUnits) {
  switch (metric) {
    case SurfaceCoverageMetric::MaxEdgeLength:
    case SurfaceCoverageMetric::Circumradius:
      return FormatAdaptiveScalar(value, 1) + " " + LinearUnitSuffix(drawingInsUnits);
    case SurfaceCoverageMetric::TriangleArea:
      return FormatAdaptiveScalar(value, 0) + " " + AreaUnitSuffix(drawingInsUnits);
    case SurfaceCoverageMetric::AspectRatio:
      if (!std::isfinite(value)) return "inf:1";
      return FormatAdaptiveScalar(value, (std::fabs(value) >= 100.0) ? 0 : 2) + ":1";
  }
  return {};
}

std::string FormatAreaAndPct(double area, double pct, int drawingInsUnits) {
  char pctBuf[32];
  std::snprintf(pctBuf, sizeof(pctBuf), " (%.1f%%)", pct);
  return FormatAdaptiveScalar(area, 0) + " " + AreaUnitSuffix(drawingInsUnits) + pctBuf;
}

void EnsureCoverageLayer(AppCommandState& st, const std::string& layerName) {
  if (layerName.empty()) return;
  if (FindDrawingLayerRowCi(st, layerName) != nullptr) return;
  CadLayerRow row;
  row.name = layerName;
  row.color = "Magenta";
  row.on = true;
  row.frozen = false;
  row.locked = false;
  st.drawing.drawingLayerTable.push_back(std::move(row));
}

bool ParseMetricToken(const std::string& raw, SurfaceCoverageMetric* out) {
  const std::string s = StringUtil::toLowerAsciiCopy(raw);
  if (s == "edge" || s == "maxedge" || s == "length") {
    *out = SurfaceCoverageMetric::MaxEdgeLength;
    return true;
  }
  if (s == "dist" || s == "distance" || s == "circumradius" || s == "shot") {
    *out = SurfaceCoverageMetric::Circumradius;
    return true;
  }
  if (s == "area") {
    *out = SurfaceCoverageMetric::TriangleArea;
    return true;
  }
  if (s == "aspect" || s == "ratio" || s == "sliver") {
    *out = SurfaceCoverageMetric::AspectRatio;
    return true;
  }
  return false;
}

bool ParseCoverageFiniteDouble(const std::string& s, double* out) {
  if (s.empty()) return false;
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (!end || *end != '\0' || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

double CoverageMetersPerUnit(int insUnits) {
  switch (insUnits) {
    case 1: return 0.0254;
    case 2: return 0.3048;
    case 3: return 1609.344;
    case 4: return 0.001;
    case 5: return 0.01;
    case 6: return 1.0;
    case 7: return 1000.0;
    case 21: return 1200.0 / 3937.0;
    default: return GoSurvey::Core::MetersPerInsUnit(insUnits, false);
  }
}

}  // namespace

SurfaceCoverageSettings DefaultSurfaceCoverageSettingsForDrawing(
    const AppCommandState& st, SurfaceCoverageMetric metric) {
  SurfaceCoverageSettings s;
  s.metric = metric;
  s.excludeOuterHull = true;
  s.shadeGoodTriangles = true;
  const double mpu = CoverageMetersPerUnit(st.drawing.drawingInsUnits);
  DefaultSurfaceCoverageThresholds(metric, mpu, &s.goodThreshold, &s.poorThreshold);
  return s;
}

bool AnalyzeSurfaceCoverage(const AppCommandState& st, size_t surfaceIndex,
                            const SurfaceCoverageSettings& settings,
                            SurfaceCoverageReport* outReport) {
  if (!outReport || surfaceIndex >= st.drawing.cadSurfaces.size()) return false;
  const auto& tin = st.drawing.cadSurfaces[surfaceIndex].tin;
  if (!tin || tin->indices.size() < 3u) {
    *outReport = {};
    return false;
  }
  *outReport = EvaluateSurfaceCoverage(tin->vertsXyz, tin->indices, settings);
  return true;
}

bool SetSurfaceCoverageOverlay(AppCommandState& st, size_t surfaceIndex,
                               const SurfaceCoverageSettings& settings, bool active) {
  if (surfaceIndex >= st.drawing.cadSurfaces.size()) return false;
  EnsureEntityIds(st);
  if (surfaceIndex >= st.drawing.cadSurfaceAttrs.size() || st.drawing.cadSurfaceAttrs[surfaceIndex].id == 0) {
    return false;
  }
  st.surfaceCoverage.active = active;
  st.surfaceCoverage.drawingUid =
      (st.activeDrawingIdx >= 0 && static_cast<size_t>(st.activeDrawingIdx) < st.drawingTabs.size())
          ? st.drawingTabs[static_cast<size_t>(st.activeDrawingIdx)].uid
          : 0u;
  st.surfaceCoverage.surfaceId = st.drawing.cadSurfaceAttrs[surfaceIndex].id;
  st.surfaceCoverage.settings = settings;
  st.surfaceCoverage.builtFrom.reset();
  ++st.surfaceCoverage.revision;
  RefreshSurfaceDisplayGeometry(st);
  return true;
}

void ClearSurfaceCoverageOverlay(AppCommandState& st) {
  if (!st.surfaceCoverage.active && st.surfaceCoverage.goodTriVerts.empty() &&
      st.surfaceCoverage.marginalTriVerts.empty() && st.surfaceCoverage.poorTriVerts.empty()) {
    return;
  }
  st.surfaceCoverage.active = false;
  st.surfaceCoverage.drawingUid = 0u;
  st.surfaceCoverage.surfaceId = 0;
  st.surfaceCoverage.builtFrom.reset();
  st.surfaceCoverage.goodTriVerts.clear();
  st.surfaceCoverage.marginalTriVerts.clear();
  st.surfaceCoverage.poorTriVerts.clear();
  ++st.surfaceCoverage.revision;
  RefreshSurfaceDisplayGeometry(st);
}

bool PlaceSurfaceCoverageLegendTable(AppCommandState& st, size_t surfaceIndex,
                                     const SurfaceCoverageSettings& settings,
                                     bool hasExplicitWorldPos, double worldX, double worldY,
                                     std::vector<std::string>& log) {
  if (surfaceIndex >= st.drawing.cadSurfaces.size()) {
    log.push_back("SURFCOVERAGE — invalid surface selection.");
    return false;
  }
  if (st.blockEditActive) {
    log.push_back("SURFCOVERAGE — close the block editor (BCLOSE) before placing a legend table.");
    return false;
  }
  if (RefuseReadOnlyProject(st, "SURFCOVERAGE", log)) return false;

  const CadSurface& surf = st.drawing.cadSurfaces[surfaceIndex];
  SurfaceCoverageReport rep;
  if (!AnalyzeSurfaceCoverage(st, surfaceIndex, settings, &rep) || rep.totalTriangles == 0) {
    log.push_back("SURFCOVERAGE — surface \"" + surf.name + "\" has no built triangulation.");
    return false;
  }

  double insX = 0.0, insY = 0.0;
  if (hasExplicitWorldPos) {
    CadCoord::LocalFromWorld(st, worldX, worldY, &insX, &insY);
  } else {
    // Place neatly beside the surface's upper-right bounding corner.
    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
    bool haveBounds = false;
    const auto& v = surf.tin->vertsXyz;
    for (size_t i = 0; i + 2u < v.size(); i += 3u) {
      if (!haveBounds) {
        minX = maxX = v[i];
        minY = maxY = v[i + 1u];
        haveBounds = true;
      } else {
        minX = std::min(minX, v[i]);
        maxX = std::max(maxX, v[i]);
        minY = std::min(minY, v[i + 1u]);
        maxY = std::max(maxY, v[i + 1u]);
      }
    }
    const double pad = haveBounds ? std::max(15.0, 0.06 * std::max(maxX - minX, maxY - minY)) : 20.0;
    insX = maxX + pad;
    insY = maxY;
  }

  const int insUnits = st.drawing.drawingInsUnits;
  const double goodT = std::max(0.0, settings.goodThreshold);
  const double poorT = std::max(goodT, settings.poorThreshold);
  const std::string goodStr = FormatMetricValue(settings.metric, goodT, insUnits);
  const std::string poorStr = FormatMetricValue(settings.metric, poorT, insUnits);

  CadTable table;
  table.cols = 4;
  table.insX = insX;
  table.insY = insY;
  table.insZ = CadCommitElevation(st);
  table.cells = {
      "Coverage: " + surf.name,
      SurfaceCoverageMetricLabel(settings.metric),
      settings.excludeOuterHull ? "Hull excluded" : "Hull included",
      "Worst: " + FormatMetricValue(settings.metric, rep.worstValue, insUnits),
      "Tier", "Threshold", "Triangles", "Area (% eval)",
      "Poor (Red)", "> " + poorStr, std::to_string(rep.poorTriangles),
      FormatAreaAndPct(rep.poorArea, rep.poorAreaPercent, insUnits),
      "Marginal (Amber)", goodStr + " - " + poorStr, std::to_string(rep.marginalTriangles),
      FormatAreaAndPct(rep.marginalArea, rep.marginalAreaPercent, insUnits),
      "Good (Green)", "<= " + goodStr, std::to_string(rep.goodTriangles),
      FormatAreaAndPct(rep.goodArea, rep.goodAreaPercent, insUnits),
  };
  if (settings.excludeOuterHull && rep.excludedHullTriangles > 0) {
    const double hullArea = std::max(0.0, rep.totalArea - rep.evaluatedArea);
    table.cells.push_back("Excluded Hull");
    table.cells.push_back("Boundary");
    table.cells.push_back(std::to_string(rep.excludedHullTriangles));
    table.cells.push_back(FormatAdaptiveScalar(hullArea, 0) + " " + AreaUnitSuffix(insUnits) + " (excluded)");
  }

  if (const TextStyle* ts = ActiveTextStyle(st)) table.fontFamily = ts->fontFamily;
  table.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
  CadTableFitToContent(&table, st.drawing.modelUnitsPerPlottedInch);
  table.cellAlignments.assign(table.cells.size(), kCadTableMiddleCenter);

  PushUndoSnapshot(st, "Surface coverage legend");
  st.drawing.cadTables.push_back(std::move(table));
  AppendNewObjectAttrs(st, st.drawing.cadTableAttrs, st.drawing.cadTables.size(), ObjectLayerKind::Table, {});
  EnsureAttrCounts(st);
  EnsureEntityIds(st);
  BumpCadGpuCache(st);
  log.push_back("SURFCOVERAGE — placed coverage legend table for \"" + surf.name + "\".");
  return true;
}

int ExportSurfaceCoveragePoorBoundaries(AppCommandState& st, size_t surfaceIndex,
                                        const SurfaceCoverageSettings& settings,
                                        const std::string& layerName,
                                        std::vector<std::string>& log) {
  if (surfaceIndex >= st.drawing.cadSurfaces.size()) {
    log.push_back("SURFCOVERAGE — invalid surface selection.");
    return 0;
  }
  if (st.blockEditActive) {
    log.push_back("SURFCOVERAGE — close the block editor (BCLOSE) before exporting boundaries.");
    return 0;
  }
  if (RefuseReadOnlyProject(st, "SURFCOVERAGE", log)) return 0;

  const CadSurface& surf = st.drawing.cadSurfaces[surfaceIndex];
  SurfaceCoverageReport rep;
  if (!AnalyzeSurfaceCoverage(st, surfaceIndex, settings, &rep) || rep.poorTriangles == 0) {
    log.push_back("SURFCOVERAGE — \"" + surf.name + "\" has no poor-coverage triangles to export.");
    return 0;
  }

  const auto rings = ExtractSurfaceCoveragePoorBoundaries(surf.tin->vertsXyz, surf.tin->indices, rep);
  if (rings.empty()) {
    log.push_back("SURFCOVERAGE — no non-degenerate poor-area boundary loops could be extracted.");
    return 0;
  }

  const std::string targetLayer = layerName.empty() ? "S-COVERAGE-GAP" : layerName;
  PushUndoSnapshot(st, "Export surface coverage gaps");
  EnsureCoverageLayer(st, targetLayer);

  int created = 0;
  for (const auto& ring : rings) {
    if (ring.size() < 3u) continue;
    if (st.drawing.userPolylineOffsets.empty()) {
      st.drawing.userPolylineOffsets.push_back(0);
    }
    const int baseVert = st.drawing.userPolylineOffsets.back();
    SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
    for (const auto& pt : ring) {
      st.drawing.pushVertex(CadPolyVertex{pt[0], pt[1], pt[2]});
      st.drawing.userPolylineVertsBulge.push_back(0.0);
    }
    st.drawing.userPolylineOffsets.push_back(baseVert + static_cast<int>(ring.size()));
    SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
    SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
    st.drawing.userPolylineClosed.push_back(1u);

    EntityAttributes attrs;
    attrs.layer = targetLayer;
    attrs.color = "ByLayer";
    attrs.linetype = "ByLayer";
    st.drawing.userPolylineAttrs.push_back(std::move(attrs));
    ++created;
  }

  EnsureAttrCounts(st);
  EnsureEntityIds(st);
  BumpCadGpuCache(st);

  log.push_back("SURFCOVERAGE — exported " + std::to_string(created) +
                " closed poor-coverage boundary polyline(s) on layer \"" + targetLayer + "\" covering " +
                FormatAreaAndPct(rep.poorArea, rep.poorAreaPercent, st.drawing.drawingInsUnits) + ".");
  return created;
}

void RunSurfaceCoverageCommand(AppCommandState& st, const std::string& args,
                               std::vector<std::string>& log) {
  const std::vector<std::string> fields = SplitCommaFields(args);
  if (fields.empty() || fields[0].empty()) {
    st.showSurfaceCoverageDock = true;
    log.push_back("SURFCOVERAGE — Surface Coverage Map panel opened.");
    return;
  }
  if (StringUtil::toLowerAsciiCopy(fields[0]) == "off") {
    ClearSurfaceCoverageOverlay(st);
    log.push_back("SURFCOVERAGE — coverage overlay cleared.");
    return;
  }

  const int si = FindSurfaceIndex(st, fields[0]);
  if (si < 0) {
    log.push_back("SURFCOVERAGE — no surface named \"" + fields[0] + "\".");
    return;
  }
  const size_t idx = static_cast<size_t>(si);
  const std::string sub = (fields.size() > 1) ? StringUtil::toLowerAsciiCopy(fields[1]) : std::string();

  SurfaceCoverageSettings settings =
      (st.surfaceCoverage.active && idx < st.drawing.cadSurfaceAttrs.size() &&
       st.surfaceCoverage.surfaceId == st.drawing.cadSurfaceAttrs[idx].id)
          ? st.surfaceCoverage.settings
          : DefaultSurfaceCoverageSettingsForDrawing(st);

  if (sub == "export") {
    const std::string layer = (fields.size() > 2 && !fields[2].empty()) ? fields[2] : "S-COVERAGE-GAP";
    (void)ExportSurfaceCoveragePoorBoundaries(st, idx, settings, layer, log);
    return;
  }
  if (sub == "legend") {
    double wx = 0.0, wy = 0.0;
    const bool hasXY = (fields.size() >= 4 && ParseCoverageFiniteDouble(fields[2], &wx) && ParseCoverageFiniteDouble(fields[3], &wy));
    (void)PlaceSurfaceCoverageLegendTable(st, idx, settings, hasXY, wx, wy, log);
    return;
  }

  // Optional: SURFCOVERAGE <surface>[, EDGE|DIST|AREA|ASPECT[, good[, poor[, INCLUDEHULL|EXCLUDEHULL]]]]
  SurfaceCoverageMetric parsedMetric = settings.metric;
  if (!sub.empty() && ParseMetricToken(sub, &parsedMetric)) {
    settings = DefaultSurfaceCoverageSettingsForDrawing(st, parsedMetric);
  }
  double val = 0.0;
  if (fields.size() > 2 && ParseCoverageFiniteDouble(fields[2], &val) && val >= 0.0) {
    settings.goodThreshold = val;
    if (settings.poorThreshold < val) settings.poorThreshold = val * 2.0;
  }
  if (fields.size() > 3 && ParseCoverageFiniteDouble(fields[3], &val) && val >= 0.0) {
    settings.poorThreshold = std::max(settings.goodThreshold, val);
  }
  if (fields.size() > 4) {
    const std::string hullTok = StringUtil::toLowerAsciiCopy(fields[4]);
    if (hullTok == "includehull" || hullTok == "all") settings.excludeOuterHull = false;
    else if (hullTok == "excludehull" || hullTok == "interior") settings.excludeOuterHull = true;
  }

  if (!SetSurfaceCoverageOverlay(st, idx, settings, true)) {
    log.push_back("SURFCOVERAGE — could not activate coverage overlay on \"" + st.drawing.cadSurfaces[idx].name + "\".");
    return;
  }

  const SurfaceCoverageReport& rep = st.surfaceCoverage.report;
  const int insUnits = st.drawing.drawingInsUnits;
  log.push_back("SURFCOVERAGE — \"" + st.drawing.cadSurfaces[idx].name + "\" (" +
                SurfaceCoverageMetricLabel(settings.metric) + "): " +
                std::to_string(rep.poorTriangles) + " poor triangle(s) covering " +
                FormatAreaAndPct(rep.poorArea, rep.poorAreaPercent, insUnits) + ", " +
                std::to_string(rep.marginalTriangles) + " marginal, " +
                std::to_string(rep.goodTriangles) + " good" +
                (settings.excludeOuterHull
                     ? (" (" + std::to_string(rep.excludedHullTriangles) + " outer-hull excluded).")
                     : "."));
}
