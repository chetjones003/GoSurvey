#include <GoSurvey/Survey/FieldLegend.hpp>

#include <GoSurvey/Survey/FieldTrees.hpp>

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace GoSurvey::Survey::f2f {

namespace {

std::string LegendLowerAscii(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  for (unsigned char c : sv) {
    out.push_back(static_cast<char>(std::tolower(c)));
  }
  return out;
}

std::string LegendUpperAscii(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  for (unsigned char c : sv) {
    out.push_back(static_cast<char>(std::toupper(c)));
  }
  return out;
}

bool IsCatchBasinCode(std::string_view codeUpper) {
  return codeUpper == "CB" || codeUpper == "DI" || codeUpper == "CI" || codeUpper == "INL" ||
         codeUpper == "INLET" || codeUpper == "GRATE" || codeUpper == "SDCB";
}

bool IsUtilityCodeName(std::string_view codeUpper, std::string_view layerUpper) {
  if (layerUpper.find("UTIL") != std::string_view::npos || layerUpper.find("STRM") != std::string_view::npos ||
      layerUpper.find("SSWR") != std::string_view::npos || layerUpper.find("WATR") != std::string_view::npos ||
      layerUpper.find("GAS") != std::string_view::npos || layerUpper.find("ELEC") != std::string_view::npos ||
      layerUpper.find("COMM") != std::string_view::npos) {
    return true;
  }
  return codeUpper == "WL" || codeUpper == "GL" || codeUpper == "SS" || codeUpper == "SD" ||
         codeUpper == "STM" || codeUpper == "SAN" || codeUpper == "OHW" || codeUpper == "UGE" ||
         codeUpper == "FO" || codeUpper == "CATV" || codeUpper == "FH" || codeUpper == "WV" ||
         codeUpper == "WM" || codeUpper == "GV" || codeUpper == "PP" || codeUpper == "LP";
}

bool IsBoundaryCodeName(std::string_view codeUpper, std::string_view layerUpper) {
  if (layerUpper.find("PROP") != std::string_view::npos || layerUpper.find("BNDY") != std::string_view::npos ||
      layerUpper.find("BNDR") != std::string_view::npos || layerUpper.find("ROW") != std::string_view::npos) {
    return true;
  }
  return codeUpper == "PL" || codeUpper == "PROP" || codeUpper == "BNDY" || codeUpper == "BNDRY" ||
         codeUpper == "ROW" || codeUpper == "EASE" || codeUpper == "ESMT" || codeUpper == "IPF" ||
         codeUpper == "IPS" || codeUpper == "MON" || codeUpper == "CM" || codeUpper == "IR";
}

std::string FormatEntryLabel(const FieldCodeEntry& entry) {
  if (!entry.fullDescription.empty()) {
    if (!CodeEqualsIgnoreCase(entry.fullDescription, entry.code)) {
      return entry.fullDescription + " (" + entry.code + ")";
    }
    return entry.fullDescription;
  }
  return entry.code;
}

}  // namespace

const char* LegendCategoryLabel(LegendCategory category) {
  switch (category) {
    case LegendCategory::Symbols: return "Symbols & Points";
    case LegendCategory::Linework: return "Linework";
    case LegendCategory::Trees: return "Trees & Vegetation";
    case LegendCategory::Utilities: return "Utilities";
    case LegendCategory::Surface: return "Surface & Contours";
    case LegendCategory::Boundary: return "Property & Boundary";
  }
  return "Symbols & Points";
}

const char* LegendSampleKindLabel(LegendSampleKind kind) {
  switch (kind) {
    case LegendSampleKind::PointMarker: return "Point";
    case LegendSampleKind::SymbolBlock: return "Symbol";
    case LegendSampleKind::LineSample: return "Line";
  }
  return "Point";
}

std::vector<LegendEntry> BuildDrawingLegendEntries(
    const std::vector<SurveyPoint>& points,
    const FieldCodeLibrary& library,
    const std::map<int, std::string>& pointCodeOverrides,
    const DrawingLegendOptions& options,
    const DrawingLegendExtraContext& extraContext) {
  struct CodeUsage {
    const FieldCodeEntry* entry = nullptr;
    int count = 0;
    std::string speciesName;
    bool hasConifer = false;
    bool hasDeciduous = false;
  };

  std::unordered_map<std::string, CodeUsage> usedByCode;
  for (const SurveyPoint& pt : points) {
    std::string rawDesc = pt.rawDescription.empty() ? pt.description : pt.rawDescription;
    if (const auto ov = pointCodeOverrides.find(pt.id); ov != pointCodeOverrides.end() && !ov->second.empty()) {
      rawDesc = ov->second;
    }
    if (rawDesc.empty()) continue;

    const std::vector<ParsedCodeAction> actions = ParseFieldRawDescription(rawDesc, library);
    for (const ParsedCodeAction& act : actions) {
      if (act.code.empty()) continue;
      const FieldCodeEntry* entry = library.Find(act.code);
      if (!entry) {
        entry = library.ResolveAlias(act.code);
      }
      if (!entry) continue;

      std::string usageKey = LegendUpperAscii(entry->code);
      ParsedTreeAttributes tree;
      if (entry->treeFeature) {
        tree = ParseTreeAttributes(act.notes, library.treeSpecies);
        usageKey += ":" + LegendLowerAscii(tree.speciesName);
      }

      CodeUsage& usage = usedByCode[usageKey];
      usage.entry = entry;
      ++usage.count;
      if (entry->treeFeature) {
        if (usage.speciesName.empty() || tree.speciesName < usage.speciesName)
          usage.speciesName = tree.speciesName;
        if (tree.conifer) usage.hasConifer = true;
        else usage.hasDeciduous = true;
      }
    }
  }

  std::vector<LegendEntry> rows;
  rows.reserve(usedByCode.size() + 4u);

  for (const auto& [usageKey, usage] : usedByCode) {
    if (!usage.entry || usage.count <= 0) continue;
    const FieldCodeEntry& e = *usage.entry;
    const std::string canonKey = LegendUpperAscii(e.code);
    const std::string layerUpper = LegendUpperAscii(e.layer);

    LegendEntry row;
    row.key = "CODE:" + usageKey;
    row.code = e.code;
    row.label = FormatEntryLabel(e);
    row.layer = e.layer.empty() ? "0" : e.layer;
    row.color = e.color.empty() ? "ByLayer" : e.color;
    row.linetype = e.linetype.empty() ? "ByLayer" : e.linetype;
    row.usageCount = usage.count;
    row.isNonCodeItem = false;

    if (e.treeFeature) {
      row.category = LegendCategory::Trees;
      if (!usage.speciesName.empty()) row.label = usage.speciesName;
      row.sampleKind = LegendSampleKind::SymbolBlock;
      if (!e.blockName.empty()) {
        row.blockName = e.blockName;
      } else {
        row.blockName = (usage.hasConifer && !usage.hasDeciduous) ? "F2F_TREE_CONIFER" : "F2F_TREE";
      }
    } else if (e.utilityStructure) {
      row.category = LegendCategory::Utilities;
      row.sampleKind = LegendSampleKind::SymbolBlock;
      if (!e.blockName.empty()) {
        row.blockName = e.blockName;
      } else {
        row.blockName = IsCatchBasinCode(canonKey) ? "F2F_UTIL_CB" : "F2F_UTIL_MH";
      }
    } else if (e.kind == FeatureKind::Line) {
      row.sampleKind = LegendSampleKind::LineSample;
      if (IsBoundaryCodeName(canonKey, layerUpper)) {
        row.category = LegendCategory::Boundary;
      } else if (IsUtilityCodeName(canonKey, layerUpper)) {
        row.category = LegendCategory::Utilities;
      } else {
        row.category = LegendCategory::Linework;
      }
    } else {
      if (IsBoundaryCodeName(canonKey, layerUpper)) {
        row.category = LegendCategory::Boundary;
      } else if (IsUtilityCodeName(canonKey, layerUpper)) {
        row.category = LegendCategory::Utilities;
      } else {
        row.category = LegendCategory::Symbols;
      }
      if (!e.blockName.empty()) {
        row.sampleKind = LegendSampleKind::SymbolBlock;
        row.blockName = e.blockName;
      } else {
        row.sampleKind = LegendSampleKind::PointMarker;
      }
    }

    rows.push_back(std::move(row));
  }

  // Optional non-code drawing content rows.
  if (options.includeContours) {
    if (extraContext.hasMajorContours) {
      LegendEntry r;
      r.key = "EXTRA:CONTOUR_MAJOR";
      r.label = "Major Contour";
      r.category = LegendCategory::Surface;
      r.sampleKind = LegendSampleKind::LineSample;
      r.layer = extraContext.majorContourLayer.empty() ? "0" : extraContext.majorContourLayer;
      r.color = extraContext.majorContourColor.empty() ? "ByLayer" : extraContext.majorContourColor;
      r.linetype = extraContext.majorContourLinetype.empty() ? "Continuous" : extraContext.majorContourLinetype;
      r.isNonCodeItem = true;
      rows.push_back(std::move(r));
    }
    if (extraContext.hasMinorContours) {
      LegendEntry r;
      r.key = "EXTRA:CONTOUR_MINOR";
      r.label = "Minor Contour";
      r.category = LegendCategory::Surface;
      r.sampleKind = LegendSampleKind::LineSample;
      r.layer = extraContext.minorContourLayer.empty() ? "0" : extraContext.minorContourLayer;
      r.color = extraContext.minorContourColor.empty() ? "ByLayer" : extraContext.minorContourColor;
      r.linetype = extraContext.minorContourLinetype.empty() ? "Continuous" : extraContext.minorContourLinetype;
      r.isNonCodeItem = true;
      rows.push_back(std::move(r));
    }
  }
  if (options.includeUtilityPipes && extraContext.hasUtilityPipes) {
    LegendEntry r;
    r.key = "EXTRA:UTILITY_PIPE";
    r.label = "Utility Pipe";
    r.category = LegendCategory::Utilities;
    r.sampleKind = LegendSampleKind::LineSample;
    r.layer = extraContext.utilityPipeLayer.empty() ? "0" : extraContext.utilityPipeLayer;
    r.color = extraContext.utilityPipeColor.empty() ? "ByLayer" : extraContext.utilityPipeColor;
    r.linetype = extraContext.utilityPipeLinetype.empty() ? "DASHED" : extraContext.utilityPipeLinetype;
    r.isNonCodeItem = true;
    rows.push_back(std::move(r));
  }
  if (options.includeBoundaryLines && extraContext.hasBoundaryLines) {
    LegendEntry r;
    r.key = "EXTRA:BOUNDARY_LINE";
    r.label = "Property / Boundary Line";
    r.category = LegendCategory::Boundary;
    r.sampleKind = LegendSampleKind::LineSample;
    r.layer = extraContext.boundaryLayer.empty() ? "0" : extraContext.boundaryLayer;
    r.color = extraContext.boundaryColor.empty() ? "ByLayer" : extraContext.boundaryColor;
    r.linetype = extraContext.boundaryLinetype.empty() ? "PHANTOM" : extraContext.boundaryLinetype;
    r.isNonCodeItem = true;
    rows.push_back(std::move(r));
  }

  std::sort(rows.begin(), rows.end(), [&](const LegendEntry& a, const LegendEntry& b) {
    if (options.sortOrder == LegendSortOrder::ByCategory && a.category != b.category) {
      return static_cast<int>(a.category) < static_cast<int>(b.category);
    }
    const std::string la = LegendLowerAscii(a.label);
    const std::string lb = LegendLowerAscii(b.label);
    if (la != lb) return la < lb;
    return LegendLowerAscii(a.code) < LegendLowerAscii(b.code);
  });

  return rows;
}

}  // namespace GoSurvey::Survey::f2f
