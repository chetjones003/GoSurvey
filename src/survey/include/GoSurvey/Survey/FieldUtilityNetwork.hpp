#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GoSurvey::Survey::f2f {

/// One pipe invert recorded on a utility structure shot (issue #1866).
struct UtilityInvert {
  double elevation = 0.0;       ///< Resolved invert elevation (computed as rim - measureDown when isMeasureDown).
  bool isMeasureDown = false;   ///< True when recorded via DIP (depth below rim) rather than direct elevation.
  double measureDown = 0.0;     ///< Depth below rim when isMeasureDown is true.
  std::string direction;        ///< Canonical compass direction ("N", "NE", "E", "SE", "S", "SW", "W", "NW"), or empty.
  double sizeInches = 0.0;      ///< Optional nominal pipe diameter in inches (0 when unspecified).
  std::string material;         ///< Optional uppercase pipe material (e.g. "RCP", "PVC", "HDPE"), or empty.
  int targetPointId = 0;        ///< Optional explicit outgoing target structure point ID ("TO 102").

  [[nodiscard]] bool operator==(const UtilityInvert& o) const {
    return elevation == o.elevation && isMeasureDown == o.isMeasureDown && measureDown == o.measureDown &&
           direction == o.direction && sizeInches == o.sizeInches && material == o.material &&
           targetPointId == o.targetPointId;
  }
  [[nodiscard]] bool operator!=(const UtilityInvert& o) const { return !(*this == o); }
};

/// Parsed utility attributes extracted from a structure shot's notes/raw description (issue #1866).
struct ParsedUtilityAttributes {
  bool hasAnyUtilityTag = false;
  bool hasExplicitRim = false;
  double rimElevation = 0.0;
  std::string customName;         ///< Optional custom structure label from NAME/ID tag.
  double defaultSizeInches = 0.0; ///< Structure-level size fallback when not attached to a specific invert.
  std::string defaultMaterial;    ///< Structure-level material fallback.
  std::vector<UtilityInvert> inverts;
  std::vector<int> explicitTargetPointIds;  ///< Outgoing TO <pt#> connections (may overlap invert.targetPointId).
};

/// Parses collector-friendly utility structure attributes from \p notes (whitespace and '=' both act as separators):
///   - RIM <elev> (optional; defaults to \p shotElevation)
///   - INV [dir] <elev> [size/mat] [TO <pt#>]  (also INVN, INV1, INVERT, IE, or '=' variants)
///   - DIP [dir] <depth> [size/mat] [TO <pt#>] (measure-down from rim; resolved as rim - depth)
///   - Size/material shorthands: 18RCP, 12PVC, 24"RCP, 18 RCP, SIZE 18 MAT RCP
///   - Explicit target: TO <pt#>
///   - Optional name: NAME <label> / ID <label>
[[nodiscard]] ParsedUtilityAttributes ParseUtilityStructureAttributes(std::string_view notes, double shotElevation);

/// Returns azimuth in degrees [0, 360) for a canonical compass direction (N=0, E=90, S=180, W=270), or -1 if invalid.
[[nodiscard]] double CompassDirectionAzimuthDeg(std::string_view dir);

/// One surveyed utility structure (manhole, catch basin, inlet, etc.) in the live F2F utility network (issue #1866).
struct UtilityStructure {
  int pointId = 0;
  std::string name;             ///< Display label (e.g. "MH-101" or custom NAME).
  std::string code;             ///< Canonical uppercase field code (e.g. "MH", "CB").
  std::string stringNumber;     ///< Optional string number from raw code (e.g. "1" from "MH1").
  std::string layer;            ///< Resolved CAD layer (never empty).
  std::string color = "ByLayer";
  std::string blockName;        ///< Configured code-library blockName (empty -> auto standard MH/CB symbol).
  double x = 0.0;
  double y = 0.0;
  double rimElevation = 0.0;    ///< Explicit RIM override or surveyed point Z.
  bool hasExplicitRim = false;
  double depth = 0.0;           ///< Rim minus lowest invert (0 when no valid invert below rim).
  bool hasDepth = false;
  std::vector<UtilityInvert> inverts;
};

/// One user-created manual pipe link persisted with the drawing via F2FCONNECTPIPE (issue #1866).
struct ManualUtilityPipeLink {
  int fromPointId = 0;
  int toPointId = 0;
  double sizeInches = 0.0;
  std::string material;

  [[nodiscard]] bool operator==(const ManualUtilityPipeLink& o) const {
    return fromPointId == o.fromPointId && toPointId == o.toPointId && sizeInches == o.sizeInches &&
           material == o.material;
  }
  [[nodiscard]] bool operator!=(const ManualUtilityPipeLink& o) const { return !(*this == o); }
};

/// One gravity utility pipe connecting two structures (issue #1866).
struct UtilityPipe {
  std::string pipeKey;          ///< Stable provenance key: "UTILPIPE:<fromPtId>-<toPtId>".
  int fromPointId = 0;
  int toPointId = 0;
  std::string fromName;
  std::string toName;
  std::string layer;
  std::string color = "ByLayer";
  double fromX = 0.0;
  double fromY = 0.0;
  double toX = 0.0;
  double toY = 0.0;
  double startInvert = 0.0;     ///< Matched invert at fromPointId (falls back to rim when !hasStartInvert).
  double endInvert = 0.0;       ///< Matched invert at toPointId (falls back to rim when !hasEndInvert).
  bool hasStartInvert = false;
  bool hasEndInvert = false;
  double length = 0.0;          ///< Horizontal plan length in drawing units.
  double slopePct = 0.0;        ///< Signed downhill grade % along from -> to: (startInvert - endInvert) / length * 100.
  bool hasSlope = false;        ///< True when both inverts are present and length > 0.
  bool reverseSlope = false;    ///< True when endInvert > startInvert along the coded/connected direction.
  bool flatSlope = false;       ///< True when both inverts are present and equal (0.00% slope).
  bool manualLink = false;      ///< True when created via F2FCONNECTPIPE (can be flipped/removed).
  double sizeInches = 0.0;
  std::string material;
};

/// Live utility network built alongside Field-to-Finish strings and symbols (issue #1866).
struct UtilityNetwork {
  std::vector<UtilityStructure> structures;
  std::vector<UtilityPipe> pipes;

  [[nodiscard]] bool empty() const { return structures.empty() && pipes.empty(); }
};

/// One formatted row of the live Field-to-Finish utility structure table (issue #1866).
struct UtilityStructureTableRow {
  std::string structureName;
  std::string pointIdText;
  std::string rimText;
  std::string depthText;
  std::string invertsText;
  std::string pipesText;
};

/// Builds formatted structure table rows from \p network for model-space CadTable placement/refresh.
[[nodiscard]] std::vector<UtilityStructureTableRow> BuildUtilityStructureTableRows(const UtilityNetwork& network,
                                                                                   int linearDecimals = 2,
                                                                                   std::string_view unitSuffix = "'");

/// Provenance key helpers for utility CAD entities (issue #1866).
[[nodiscard]] std::string UtilitySymbolKey(int pointId, std::string_view code);
[[nodiscard]] std::string UtilityPipeKey(int fromPointId, int toPointId);
[[nodiscard]] std::string UtilityArrowKey(int fromPointId, int toPointId);
[[nodiscard]] std::string UtilityLabelKey(int fromPointId, int toPointId);
[[nodiscard]] bool IsUtilityPipeAuxKeyOf(std::string_view key, std::string_view pipeKey);

}  // namespace GoSurvey::Survey::f2f
