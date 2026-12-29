#pragma once

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace GoSurvey::Survey::f2f {

/// Ordering of rows inside an automatic drawing legend (issue #1871).
enum class LegendSortOrder : std::uint8_t {
  ByCategory = 0,
  Alphabetical = 1,
};

/// Logical grouping for legend rows when sorted by category.
enum class LegendCategory : std::uint8_t {
  Symbols = 0,
  Linework = 1,
  Trees = 2,
  Utilities = 3,
  Surface = 4,
  Boundary = 5,
};

/// Visual swatch type drawn on the left side of a legend row.
enum class LegendSampleKind : std::uint8_t {
  PointMarker = 0,
  SymbolBlock = 1,
  LineSample = 2,
};

/// Persisted per-drawing configuration for the automatic code legend (issue #1871).
struct DrawingLegendOptions {
  std::string title = "LEGEND";
  int columns = 1;  ///< Number of columns (1..4).
  LegendSortOrder sortOrder = LegendSortOrder::ByCategory;
  bool showCategoryHeaders = true;
  bool includeContours = false;
  bool includeUtilityPipes = false;
  bool includeBoundaryLines = false;

  [[nodiscard]] bool operator==(const DrawingLegendOptions& o) const {
    return title == o.title && columns == o.columns && sortOrder == o.sortOrder &&
           showCategoryHeaders == o.showCategoryHeaders && includeContours == o.includeContours &&
           includeUtilityPipes == o.includeUtilityPipes && includeBoundaryLines == o.includeBoundaryLines;
  }
  [[nodiscard]] bool operator!=(const DrawingLegendOptions& o) const { return !(*this == o); }
};

/// Optional non-code drawing content detected in the CAD document for legend rows.
struct DrawingLegendExtraContext {
  bool hasMajorContours = false;
  std::string majorContourLayer = "C-TOPO-MAJR";
  std::string majorContourColor = "#f59e0b";
  std::string majorContourLinetype = "Continuous";

  bool hasMinorContours = false;
  std::string minorContourLayer = "C-TOPO-MINR";
  std::string minorContourColor = "#22c55e";
  std::string minorContourLinetype = "Continuous";

  bool hasUtilityPipes = false;
  std::string utilityPipeLayer = "V-UTIL-PIPE";
  std::string utilityPipeColor = "#06b6d4";
  std::string utilityPipeLinetype = "DASHED";

  bool hasBoundaryLines = false;
  std::string boundaryLayer = "V-PROP-BNDY";
  std::string boundaryColor = "#ef4444";
  std::string boundaryLinetype = "PHANTOM";
};

/// One resolved row in the automatic drawing legend.
struct LegendEntry {
  std::string key;
  std::string code;
  std::string label;
  LegendCategory category = LegendCategory::Symbols;
  LegendSampleKind sampleKind = LegendSampleKind::PointMarker;
  std::string layer = "0";
  std::string color = "ByLayer";
  std::string linetype = "Continuous";
  std::string blockName;
  int usageCount = 0;
  bool isNonCodeItem = false;

  [[nodiscard]] bool operator==(const LegendEntry& o) const {
    return key == o.key && code == o.code && label == o.label && category == o.category &&
           sampleKind == o.sampleKind && layer == o.layer && color == o.color &&
           linetype == o.linetype && blockName == o.blockName && usageCount == o.usageCount &&
           isNonCodeItem == o.isNonCodeItem;
  }
};

[[nodiscard]] const char* LegendCategoryLabel(LegendCategory category);
[[nodiscard]] const char* LegendSampleKindLabel(LegendSampleKind kind);

/// Builds the ordered list of legend rows for every Field-to-Finish code actively used by points in
/// \p points, plus any enabled optional non-code items present in \p extraContext.
[[nodiscard]] std::vector<LegendEntry> BuildDrawingLegendEntries(
    const std::vector<SurveyPoint>& points,
    const FieldCodeLibrary& library,
    const std::map<int, std::string>& pointCodeOverrides,
    const DrawingLegendOptions& options,
    const DrawingLegendExtraContext& extraContext = {});

}  // namespace GoSurvey::Survey::f2f
