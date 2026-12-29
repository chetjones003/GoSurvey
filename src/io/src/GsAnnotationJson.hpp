#pragma once

#include <cmath>
#include <cstdint>
#include <string>

#include "CadEntities.hpp"
#include "GoSurvey/Document/cadtable.hpp"
#include <GoSurvey/Document/CadDimGeom.hpp>

#include <nlohmann/json.hpp>

// Annotation JSON used by SerializeGoSurveyJson/LoadGoSurveyFromJsonUtf8. Header-only so the
// DIMANGULAR kind+vertex
// round-trip (issue #125) is unit-testable without linking GsIo.cpp (command layer).

[[nodiscard]] inline const char* AnnotationKindTag(CadAnnotation::Kind k) {
  switch (k) {
  case CadAnnotation::Kind::Text:
    return "text";
  case CadAnnotation::Kind::Mtext:
    return "mtext";
  case CadAnnotation::Kind::DimAligned:
    return "dim";
  case CadAnnotation::Kind::DimLinear:
    return "dimlinear";
  case CadAnnotation::Kind::DimAngular:
    return "dimangular";
  case CadAnnotation::Kind::Table:
    return "table";
  }
  return "text";
}

[[nodiscard]] inline CadAnnotation::Kind AnnotationKindFromString(const std::string& s) {
  if (s == "mtext")
    return CadAnnotation::Kind::Mtext;
  if (s == "dim")
    return CadAnnotation::Kind::DimAligned;
  if (s == "dimlinear")
    return CadAnnotation::Kind::DimLinear;
  if (s == "dimangular")
    return CadAnnotation::Kind::DimAngular;
  if (s == "table")
    return CadAnnotation::Kind::Table;
  return CadAnnotation::Kind::Text;
}

inline void CadAnnotationToJson(const CadAnnotation& a, nlohmann::json& o) {
  o["kind"] = AnnotationKindTag(a.kind);
  o["insX"] = a.insX;
  o["insY"] = a.insY;
  if (a.insZ != 0.0)
    o["insZ"] = a.insZ;
  o["plottedHeightInches"] = a.plottedHeightInches;
  o["rotationRad"] = a.rotationRad;
  if (CadAnnotationTilted(a))  // omitted in plan, so a flat drawing's file is unchanged (issue #1700)
    o["normal"] = {a.nx, a.ny, a.nz};
  o["text"] = a.text;
  o["boxMinX"] = a.boxMinX;
  o["boxMinY"] = a.boxMinY;
  o["boxMaxX"] = a.boxMaxX;
  o["boxMaxY"] = a.boxMaxY;
  if (a.kind == CadAnnotation::Kind::Mtext && a.mtextAttach != 1)
    o["mtextAttach"] = a.mtextAttach;
  if (a.kind == CadAnnotation::Kind::Mtext && a.mtextBaselineSpacing != 1.4)
    o["mtextBaselineSpacing"] = a.mtextBaselineSpacing;
  if (a.kind == CadAnnotation::Kind::Mtext && a.mtextExactSpacing)
    o["mtextExactSpacing"] = true;
  if (!a.fontFamily.empty())
    o["fontFamily"] = a.fontFamily;
  if (a.bold)
    o["bold"] = true;
  if (a.italic)
    o["italic"] = true;
  if (a.underline)
    o["underline"] = true;
  if (!a.styleName.empty())
    o["styleName"] = a.styleName;
  if (!a.dimensionStyleName.empty())
    o["dimensionStyleName"] = a.dimensionStyleName;
  if (!a.dimensionTextOverride.empty()) o["dimensionTextOverride"] = a.dimensionTextOverride;
  if (a.obliqueDeg != 0.0)
    o["obliqueDeg"] = a.obliqueDeg;
  if (a.ovFont)
    o["ovFont"] = true;
  if (a.ovHeight)
    o["ovHeight"] = true;
  if (a.ovOblique)
    o["ovOblique"] = true;
  if (a.ovBold)
    o["ovBold"] = true;
  if (a.ovItalic)
    o["ovItalic"] = true;
  if (a.annotative)
    o["annotative"] = true;
  if (!a.annotativeVisibleScaleNames.empty())
    o["annotativeVisibleScaleNames"] = a.annotativeVisibleScaleNames;
  o["dimExt1X"] = a.dimExt1X;
  o["dimExt1Y"] = a.dimExt1Y;
  o["dimExt2X"] = a.dimExt2X;
  o["dimExt2Y"] = a.dimExt2Y;
  o["dimAngVertexX"] = a.dimAngVertexX;
  o["dimAngVertexY"] = a.dimAngVertexY;
  o["dimSignedOffset"] = a.dimSignedOffset;
  if (a.dimAngReflex)
    o["dimAngReflex"] = true;
  if (a.kind == CadAnnotation::Kind::DimLinear)
    o["dimLinearRotation"] = a.dimLinearRotationRad;
  if (a.dimTextHeightModel > 0.0)  // issue #1676: one-off sizes, model units
    o["dimTextHeightModel"] = a.dimTextHeightModel;
  if (a.dimArrowSizeModel > 0.0)
    o["dimArrowSizeModel"] = a.dimArrowSizeModel;
  if (!a.dimOverrides.textColor.empty())
    o["dimTextColor"] = a.dimOverrides.textColor;
  if (!a.dimOverrides.dimLineColor.empty())
    o["dimLineColor"] = a.dimOverrides.dimLineColor;
  if (!a.dimOverrides.extLineColor.empty())
    o["dimExtLineColor"] = a.dimOverrides.extLineColor;
  if (a.dimOverrides.angularUnit >= 0)
    o["dimAngularUnit"] = a.dimOverrides.angularUnit;
  if (a.dimOverrides.angularPrecision >= 0)
    o["dimAngularPrecision"] = a.dimOverrides.angularPrecision;
  if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear ||
      a.kind == CadAnnotation::Kind::DimAngular)
    o["dimTextUserPlaced"] = a.dimTextUserPlaced;
  o["surveyPointLabelForId"] = a.surveyPointLabelForId;
  if (a.surfaceLabelForId != 0) {
    o["surfaceLabelForId"] = a.surfaceLabelForId;
    o["surfaceLabelKind"] = a.surfaceLabelKind;
    o["surfaceLabelValues"] = a.surfaceLabelValues;
  }
  if (a.lineLabel.lineId != 0) {
    const CadLineLabelLink& l = a.lineLabel;
    o["lineLabel"] = {{"lineId", l.lineId}, {"groupId", l.groupId}, {"segment", l.segment}, {"param", l.param},
                      {"style", l.style}, {"part", l.part}, {"vertexCount", l.vertexCount}, {"placed", l.placed},
                      {"placedX", l.placedX}, {"placedY", l.placedY}};
  }
  if (a.surveyLabelHasUserOffset) {
    o["surveyLabelHasUserOffset"] = true;
    o["surveyLabelUserOffsetEast"] = a.surveyLabelUserOffsetEast;
    o["surveyLabelUserOffsetNorth"] = a.surveyLabelUserOffsetNorth;
  }
  if (a.kind == CadAnnotation::Kind::Table) {
    o["tableCols"] = a.tableCols;
    o["tableCells"] = a.tableCells;
  }
}

inline CadAnnotation CadAnnotationFromJson(const nlohmann::json& o) {
  CadAnnotation a;
  if (o.contains("kind") && o["kind"].is_string())
    a.kind = AnnotationKindFromString(o["kind"].get<std::string>());
  a.insX = o.value("insX", a.insX);
  a.insY = o.value("insY", a.insY);
  a.insZ = o.value("insZ", a.insZ);
  a.plottedHeightInches = o.value("plottedHeightInches", a.plottedHeightInches);
  a.rotationRad = o.value("rotationRad", a.rotationRad);
  if (const auto nIt = o.find("normal"); nIt != o.end() && nIt->is_array() && nIt->size() == 3 &&
                                          (*nIt)[0].is_number() && (*nIt)[1].is_number() && (*nIt)[2].is_number() &&
                                          (a.kind == CadAnnotation::Kind::Text || a.kind == CadAnnotation::Kind::Mtext ||
                                           a.kind == CadAnnotation::Kind::DimLinear ||
                                           a.kind == CadAnnotation::Kind::DimAligned ||
                                           a.kind == CadAnnotation::Kind::DimAngular)) {
    // A tilted TEXT, MTEXT or dimension (issue #1700). A normal that is not a usable direction leaves
    // it in plan.
    const double nx = (*nIt)[0].get<double>(), ny = (*nIt)[1].get<double>(), nz = (*nIt)[2].get<double>();
    const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (std::isfinite(len) && len > 0.5 && len < 2.0) {
      a.nx = nx / len;
      a.ny = ny / len;
      a.nz = nz / len;
    }
  }
  a.text = o.value("text", a.text);
  a.boxMinX = o.value("boxMinX", a.boxMinX);
  a.boxMinY = o.value("boxMinY", a.boxMinY);
  a.boxMaxX = o.value("boxMaxX", a.boxMaxX);
  a.boxMaxY = o.value("boxMaxY", a.boxMaxY);
  a.mtextAttach = o.value("mtextAttach", a.mtextAttach);
  const double spacing = o.value("mtextBaselineSpacing", a.mtextBaselineSpacing);
  if (std::isfinite(spacing) && spacing > 0.0) a.mtextBaselineSpacing = spacing;
  a.mtextExactSpacing = o.value("mtextExactSpacing", false);
  a.fontFamily = o.value("fontFamily", a.fontFamily);
  a.bold = o.value("bold", a.bold);
  a.italic = o.value("italic", a.italic);
  a.underline = o.value("underline", a.underline);
  a.styleName = o.value("styleName", a.styleName);
  a.dimensionStyleName = o.value("dimensionStyleName", a.dimensionStyleName);
  a.dimensionTextOverride = o.value("dimensionTextOverride", a.dimensionTextOverride);
  // Decode AutoCAD controls at DWG import. Saved drawings lack provenance for distinguishing old
  // DWG codes from user-entered literals such as C:\new, so preserve the stored spelling here.
  a.obliqueDeg = o.value("obliqueDeg", a.obliqueDeg);
  a.ovFont = o.value("ovFont", a.ovFont);
  a.ovHeight = o.value("ovHeight", a.ovHeight);
  a.ovOblique = o.value("ovOblique", a.ovOblique);
  a.ovBold = o.value("ovBold", a.ovBold);
  a.ovItalic = o.value("ovItalic", a.ovItalic);
  // Survey point labels are annotative by default (D-2026-11-06-a), including drawings saved before the flag.
  a.annotative = o.value("annotative", o.value("surveyPointLabelForId", -1) >= 0);
  if (o.contains("annotativeVisibleScaleNames") && o["annotativeVisibleScaleNames"].is_array())
    a.annotativeVisibleScaleNames = o["annotativeVisibleScaleNames"].get<std::vector<std::string>>();
  a.dimExt1X = o.value("dimExt1X", a.dimExt1X);
  a.dimExt1Y = o.value("dimExt1Y", a.dimExt1Y);
  a.dimExt2X = o.value("dimExt2X", a.dimExt2X);
  a.dimExt2Y = o.value("dimExt2Y", a.dimExt2Y);
  a.dimAngVertexX = o.value("dimAngVertexX", a.dimAngVertexX);
  a.dimAngVertexY = o.value("dimAngVertexY", a.dimAngVertexY);
  a.dimSignedOffset = o.value("dimSignedOffset", a.dimSignedOffset);
  a.dimOverrides.textColor = o.value("dimTextColor", a.dimOverrides.textColor);
  a.dimOverrides.dimLineColor = o.value("dimLineColor", a.dimOverrides.dimLineColor);
  a.dimOverrides.extLineColor = o.value("dimExtLineColor", a.dimOverrides.extLineColor);
  a.dimOverrides.angularUnit = o.value("dimAngularUnit", a.dimOverrides.angularUnit);
  a.dimOverrides.angularPrecision = o.value("dimAngularPrecision", a.dimOverrides.angularPrecision);
  a.dimAngReflex = a.kind == CadAnnotation::Kind::DimAngular && o.value("dimAngReflex", false);
  if (a.kind == CadAnnotation::Kind::DimLinear)
    if (o.contains("dimLinearRotation")) {
      const auto& r = o["dimLinearRotation"];
      a.dimLinearRotationRad = r.is_number() ? CadDimLinearNormalizedAngle(r.get<double>()) : 0.0;
    } else if (o.value("dimLinearVertical", false)) {
      // Before issue #1700 a vertical dimension measured its offset along +X; the rotated frame's
      // normal at pi/2 is -X.
      a.dimLinearRotationRad = 1.57079632679489661923;
      a.dimSignedOffset = -a.dimSignedOffset;
    }
  // Issue #1676. Overrides must be positive and finite; anything else means "follow the style".
  const auto positiveOrZero = [](double v) { return std::isfinite(v) && v > 0.0 ? v : 0.0; };
  a.dimTextHeightModel = positiveOrZero(o.value("dimTextHeightModel", 0.0));
  a.dimArrowSizeModel = positiveOrZero(o.value("dimArrowSizeModel", 0.0));
  // A drawing saved before the flag existed keeps every label exactly where it was saved.
  a.dimTextUserPlaced = o.value("dimTextUserPlaced", true);
  a.surveyPointLabelForId = o.contains("surveyPointLabelForId")
                                ? o.value("surveyPointLabelForId", -1)
                                : o.value("surveyPointLabelFor", -1);
  a.surfaceLabelForId = o.value("surfaceLabelForId", a.surfaceLabelForId);
  a.surfaceLabelKind = o.value("surfaceLabelKind", a.surfaceLabelKind);
  if (o.contains("surfaceLabelValues") && o["surfaceLabelValues"].is_array())
    a.surfaceLabelValues = o["surfaceLabelValues"].get<std::vector<double>>();
  if (o.contains("lineLabel") && o["lineLabel"].is_object()) {
    const auto& l = o["lineLabel"];
    CadLineLabelLink& link = a.lineLabel;
    link.lineId = l.value("lineId", link.lineId);
    link.groupId = l.value("groupId", link.groupId);
    link.segment = l.value("segment", link.segment);
    link.param = l.value("param", link.param);
    link.style = l.value("style", link.style);
    link.part = l.value("part", link.part);
    link.vertexCount = l.value("vertexCount", link.vertexCount);
    link.placed = l.value("placed", link.placed);
    link.placedX = l.value("placedX", link.placedX);
    link.placedY = l.value("placedY", link.placedY);
  }
  a.surveyLabelHasUserOffset = o.value("surveyLabelHasUserOffset", a.surveyLabelHasUserOffset);
  a.surveyLabelUserOffsetEast = o.value("surveyLabelUserOffsetEast", a.surveyLabelUserOffsetEast);
  a.surveyLabelUserOffsetNorth = o.value("surveyLabelUserOffsetNorth", a.surveyLabelUserOffsetNorth);
  a.tableCols = o.value("tableCols", a.tableCols);
  if (o.contains("tableCells") && o["tableCells"].is_array())
    a.tableCells = o["tableCells"].get<std::vector<std::string>>();
  return a;
}

inline void CadTableToJson(const CadTable& t, nlohmann::json& o) {
  o["insX"] = t.insX;
  o["insY"] = t.insY;
  if (t.insZ != 0.0)
    o["insZ"] = t.insZ;
  o["width"] = t.width;
  o["height"] = t.height;
  o["rotationRad"] = t.rotationRad;
  if (CadTableTilted(t))  // omitted in plan, so a flat drawing's file is unchanged (issue #1700)
    o["normal"] = {t.nx, t.ny, t.nz};
  if (t.localYFlipped)
    o["localYFlipped"] = true;
  o["cols"] = t.cols;
  o["cells"] = t.cells;
  o["plottedHeightInches"] = t.plottedHeightInches;
  if (!t.fontFamily.empty())
    o["fontFamily"] = t.fontFamily;
  if (!t.styleName.empty())
    o["styleName"] = t.styleName;
  if (!t.columnWeights.empty()) o["columnWeights"] = t.columnWeights;
  if (!t.rowWeights.empty()) o["rowWeights"] = t.rowWeights;
  if (!t.rowTextHeightsInches.empty()) o["rowTextHeightsInches"] = t.rowTextHeightsInches;
  if (!t.cellTextHeightsInches.empty()) o["cellTextHeightsInches"] = t.cellTextHeightsInches;
  if (!t.cellAlignments.empty()) o["cellAlignments"] = t.cellAlignments;
  if (t.mergeTitleRow) o["mergeTitleRow"] = true;
  if (t.nativeDwgTable) o["nativeDwgTable"] = true;
  if (t.styleMarginScale != 1.0) o["styleMarginScale"] = t.styleMarginScale;
  if (t.centerText) o["centerText"] = true;
  if (t.surveyPointDataRows) o["surveyPointDataRows"] = true;
  if (CadTableIsDynamicPointTable(t)) {
    if (!t.surveyPointIds.empty()) o["surveyPointIds"] = t.surveyPointIds;
    if (!t.surveyPointGroups.empty()) o["surveyPointGroups"] = t.surveyPointGroups;
    if (t.pointSplit.setId != 0)
      o["pointSplit"] = {{"setId", t.pointSplit.setId}, {"firstRow", t.pointSplit.firstRow},
                         {"maxRows", t.pointSplit.maxRows}, {"stack", t.pointSplit.stack},
                         {"tileAcross", t.pointSplit.tileAcross}, {"gap", t.pointSplit.gap}};
    o["surveyPointPrecision"] = t.surveyPointPrecision;
  }
  if (t.surfaceLegendForId != 0) {
    o["surfaceLegendForId"] = t.surfaceLegendForId;
    o["surfaceLegendKind"] = t.surfaceLegendKind;
  }
  if (t.utilityStructureTable) o["utilityStructureTable"] = true;
  if (t.treeTable) o["treeTable"] = true;
}

[[nodiscard]] inline CadTable CadTableFromJson(const nlohmann::json& o) {
  CadTable t;
  t.insX = o.value("insX", t.insX);
  t.insY = o.value("insY", t.insY);
  t.insZ = o.value("insZ", t.insZ);
  t.width = o.value("width", t.width);
  t.height = o.value("height", t.height);
  t.rotationRad = o.value("rotationRad", t.rotationRad);
  if (const auto nIt = o.find("normal"); nIt != o.end() && nIt->is_array() && nIt->size() == 3 &&
                                          (*nIt)[0].is_number() && (*nIt)[1].is_number() && (*nIt)[2].is_number()) {
    // A tilted table (issue #1700). A normal that is not a usable direction leaves it in plan.
    const double nx = (*nIt)[0].get<double>(), ny = (*nIt)[1].get<double>(), nz = (*nIt)[2].get<double>();
    const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (std::isfinite(len) && len > 0.5 && len < 2.0) {
      t.nx = nx / len;
      t.ny = ny / len;
      t.nz = nz / len;
    }
  }
  t.localYFlipped = o.value("localYFlipped", t.localYFlipped);
  t.cols = o.value("cols", t.cols);
  if (o.contains("cells") && o["cells"].is_array())
    t.cells = o["cells"].get<std::vector<std::string>>();
  t.plottedHeightInches = o.value("plottedHeightInches", t.plottedHeightInches);
  t.fontFamily = o.value("fontFamily", t.fontFamily);
  t.styleName = o.value("styleName", t.styleName);
  t.columnWeights = o.value("columnWeights", t.columnWeights);
  t.rowWeights = o.value("rowWeights", t.rowWeights);
  t.rowTextHeightsInches = o.value("rowTextHeightsInches", t.rowTextHeightsInches);
  t.cellTextHeightsInches = o.value("cellTextHeightsInches", t.cellTextHeightsInches);
  t.cellAlignments = o.value("cellAlignments", t.cellAlignments);
  t.mergeTitleRow = o.value("mergeTitleRow", t.mergeTitleRow);
  t.nativeDwgTable = o.value("nativeDwgTable", false);
  t.styleMarginScale = o.value("styleMarginScale", t.styleMarginScale);
  t.centerText = o.value("centerText", t.centerText);
  t.surveyPointDataRows = o.value("surveyPointDataRows", t.surveyPointDataRows);
  t.surveyPointIds = o.value("surveyPointIds", std::vector<int>{});
  t.surveyPointGroups = o.value("surveyPointGroups", std::vector<std::string>{});
  if (const auto split = o.find("pointSplit"); split != o.end() && split->is_object()) {
    t.pointSplit.setId = split->value("setId", std::uint64_t{0});
    t.pointSplit.firstRow = std::max(0, split->value("firstRow", 0));
    t.pointSplit.maxRows = std::max(0, split->value("maxRows", 0));
    t.pointSplit.stack = std::max(0, split->value("stack", 0));
    t.pointSplit.tileAcross = split->value("tileAcross", true);
    const double gap = split->value("gap", 0.0);
    t.pointSplit.gap = std::isfinite(gap) ? std::max(0.0, gap) : 0.0;
  }
  t.surveyPointPrecision = o.value("surveyPointPrecision", t.surveyPointPrecision);
  t.surfaceLegendForId = o.value("surfaceLegendForId", t.surfaceLegendForId);
  t.surfaceLegendKind = o.value("surfaceLegendKind", t.surfaceLegendKind);
  t.utilityStructureTable = o.value("utilityStructureTable", false);
  t.treeTable = o.value("treeTable", false);
  return t;
}
