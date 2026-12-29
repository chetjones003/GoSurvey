#pragma once

#include <GoSurvey/Survey/FieldTrees.hpp>
#include <GoSurvey/Survey/FieldUtilityNetwork.hpp>
#include <GoSurvey/Survey/SurveyPointRecords.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace GoSurvey::Survey::f2f {

/// Whether a field code generates connected linework or stays point/symbol-only.
enum class FeatureKind : std::uint8_t {
  Point = 0,
  Line = 1,
};

/// Whether shots of a line code that lie on a circle are drawn as arcs without PC/PT codes (issue #1864).
/// The kind of edge sets how closely the shots must follow the circle.
enum class ArcFit : std::uint8_t {
  Off = 0,
  HardEdge = 1,  ///< Curb, pavement: within the drawing's arc tolerance.
  SoftEdge = 2,  ///< Shoulder, gravel: within kSoftEdgeToleranceFactor times that tolerance.
};
inline constexpr double kSoftEdgeToleranceFactor = 3.0;

/// One entry in a Field-to-Finish code library (issue #1860).
struct FieldCodeEntry {
  std::string code;                   ///< Field code (e.g. "EP", "TBC", "MH"); matched case-insensitively.
  std::string fullDescription;        ///< Optional expansion for SurveyPoint::description (e.g. "Edge of Pavement").
  std::string layer;                  ///< Target CAD layer (empty -> "0").
  std::string color = "ByLayer";      ///< CAD color string ("ByLayer", ACI, or "#RRGGBB").
  std::string linetype = "ByLayer";   ///< Linetype name ("ByLayer", "Continuous", "DASHED", ...).
  FeatureKind kind = FeatureKind::Point;
  bool breakline = false;             ///< True: generated string feeds linked TIN surfaces as a breakline (Slice 3).
  bool connect3d = true;              ///< True: 3D vertices from point Z; false: flatten Z to 0.
  ArcFit arcFit = ArcFit::Off;        ///< Line codes: draw shots that lie on a circle as arcs (issue #1864).
  bool squareCorners = false;         ///< Line codes: square near-90° corners by least squares (issue #1865).
  bool utilityStructure = false;      ///< Structure codes: rim/invert utility structure (e.g. MH, CB; issue #1866).
  bool treeFeature = false;           ///< Tree codes: scaled symbol, canopy circle, label & tree table (issue #1867).
  std::string pointStyleName;         ///< Optional SurveyPointStyleDefinition name; empty leaves point style alone.
  std::string labelStyleName;         ///< Optional SurveyPointLabelStyleDefinition name; empty leaves label style alone.
  std::string blockName;              ///< Optional CAD block definition name for a managed INSERT symbol.
  double blockScale = 1.0;            ///< Uniform scale factor for the managed block INSERT.

  [[nodiscard]] bool operator==(const FieldCodeEntry& o) const {
    return code == o.code && fullDescription == o.fullDescription && layer == o.layer && color == o.color &&
           linetype == o.linetype && kind == o.kind && breakline == o.breakline && connect3d == o.connect3d &&
           arcFit == o.arcFit && squareCorners == o.squareCorners && utilityStructure == o.utilityStructure &&
           treeFeature == o.treeFeature && pointStyleName == o.pointStyleName && labelStyleName == o.labelStyleName &&
           blockName == o.blockName && blockScale == o.blockScale;
  }
  [[nodiscard]] bool operator!=(const FieldCodeEntry& o) const { return !(*this == o); }
};

/// A remembered typo-to-code mapping (issue #1862), e.g. "EPP" -> "EP" or "TCB" -> "TBC".
struct FieldCodeAlias {
  std::string fromCode;  ///< Mistyped base code (matched case-insensitively).
  std::string toCode;    ///< Canonical code in the library.

  [[nodiscard]] bool operator==(const FieldCodeAlias& o) const {
    return fromCode == o.fromCode && toCode == o.toCode;
  }
  [[nodiscard]] bool operator!=(const FieldCodeAlias& o) const { return !(*this == o); }
};

/// Named collection of field code rules owned by a drawing (seeded from project / user / built-in defaults).
struct FieldCodeLibrary {
  std::string name = "GoSurvey Default";
  std::vector<FieldCodeEntry> entries;
  std::vector<FieldCodeAlias> aliases;        ///< Remembered typo mappings applied automatically on rebuild/import.
  std::vector<TreeSpeciesEntry> treeSpecies;  ///< Editable tree species abbreviations (issue #1867).
  double treeCanopyRatio = 1.0;               ///< Canopy radius (ft) per 1" DBH (0 disables ratio fallback; issue #1867).
  bool treeShowLabel = true;                  ///< Show generated tree MTEXT labels (e.g. '18" Live Oak'; issue #1867).
  bool treeShowPointLabel = false;            ///< Show main survey-point labels on tree shots (off by default; issue #1867).

  /// Case-insensitive lookup by base feature code. Returns nullptr when not present.
  [[nodiscard]] const FieldCodeEntry* Find(std::string_view code) const;

  /// Case-insensitive lookup of a remembered typo alias. Returns nullptr when not present.
  [[nodiscard]] const FieldCodeAlias* FindAlias(std::string_view fromCode) const;

  /// Resolves a remembered typo alias only when its target code still exists in \c entries.
  /// Returns nullptr for unknown codes or dangling aliases whose target was removed.
  [[nodiscard]] const FieldCodeEntry* ResolveAlias(std::string_view fromCode,
                                                   const FieldCodeAlias** outAlias = nullptr) const;

  /// Adds or updates a remembered typo mapping (case-insensitive on fromCode). Ignores empty/self mappings.
  void SetAlias(std::string_view fromCode, std::string_view toCode);

  /// Removes a remembered typo mapping by fromCode (case-insensitive). Returns true if removed.
  bool RemoveAlias(std::string_view fromCode);

  [[nodiscard]] bool operator==(const FieldCodeLibrary& o) const {
    return name == o.name && entries == o.entries && aliases == o.aliases && treeSpecies == o.treeSpecies &&
           treeCanopyRatio == o.treeCanopyRatio && treeShowLabel == o.treeShowLabel &&
           treeShowPointLabel == o.treeShowPointLabel;
  }
  [[nodiscard]] bool operator!=(const FieldCodeLibrary& o) const { return !(*this == o); }
};

/// Built-in starter surveying code library shipped with GoSurvey.
[[nodiscard]] FieldCodeLibrary DefaultFieldCodeLibrary();

/// One parsed feature/control action extracted from a survey point's raw description.
struct ParsedCodeAction {
  std::string code;          ///< Normalized uppercase base feature code (e.g. "EP").
  std::string stringNumber;  ///< Canonical string number suffix (e.g. "1"); empty when unnumbered.
  std::string notes;         ///< Trailing non-code notes/attributes on the clause (e.g. "18 OAK").
  bool begin = false;        ///< BEG / B — start a fresh string.
  bool end = false;          ///< END / E — finish the active string after this shot.
  bool close = false;        ///< CLO / CLS / C — close the active string back to its first shot and finish it.
  bool beginCurve = false;   ///< PC — begin circular arc at this shot.
  bool endCurve = false;     ///< PT — end circular arc at this shot.
  bool rect = false;         ///< RECT — build a 2-shot (+ width) or 3-shot rectangle (issue #1865).
  bool hasRectWidth = false; ///< True when RECT carried an explicit perpendicular width (2-shot rectangle).
  double rectWidth = 0.0;    ///< Signed width: positive = right of travel, negative = left of travel.

  [[nodiscard]] bool operator==(const ParsedCodeAction& o) const {
    return code == o.code && stringNumber == o.stringNumber && notes == o.notes && begin == o.begin &&
           end == o.end && close == o.close && beginCurve == o.beginCurve && endCurve == o.endCurve &&
           rect == o.rect && hasRectWidth == o.hasRectWidth && rectWidth == o.rectWidth;
  }
  [[nodiscard]] bool operator!=(const ParsedCodeAction& o) const { return !(*this == o); }
};

/// Parses a point's raw field description into one or more feature/control actions.
/// Supports case-insensitive suffix and prefix control codes (BEG/B, END/E, CLO/CLS/C, PC, PT),
/// string numbers (EP1, EP-1, EP_2), and multi-code shots separated by '/' or spaces.
[[nodiscard]] std::vector<ParsedCodeAction> ParseFieldRawDescription(std::string_view raw,
                                                                     const FieldCodeLibrary& library);

/// One curve found from the shots alone, with no PC/PT code (issue #1864).
struct FittedCurve {
  std::size_t fromVertex = 0;
  std::size_t toVertex = 0;      ///< Last shot of the curve; equal to \ref fromVertex for a full circle.
  std::size_t shotCount = 0;
  double radius = 0.0;
  double centerX = 0.0;
  double centerY = 0.0;
  double startAngleRad = 0.0;    ///< Direction from the centre to the first shot.
  double sweepRad = 0.0;         ///< Signed, counter-clockwise positive.
  double maxResidual = 0.0;      ///< Largest distance of a shot from the circle.
  /// The user keeps these segments straight; described for review only. The radius is 0 when they no longer lie
  /// on a circle.
  bool keptStraight = false;
};

/// Shots the user keeps as straight segments although they lie on a circle. Named by point rather than by
/// string key, so it survives a new start to the string, and by every point, so it survives the loss of one.
struct StraightSpan {
  std::string code;
  std::string stringNumber;
  std::vector<int> pointIds;  ///< In string order. A full circle ends on its first shot again.

  [[nodiscard]] bool operator==(const StraightSpan& o) const {
    return code == o.code && stringNumber == o.stringNumber && pointIds == o.pointIds;
  }
};

/// Drawing-wide settings of the automatic arcs, in drawing units. The defaults are for feet.
struct ArcFitOptions {
  double tolerance = 0.10;
  double minRadius = 2.0;
  double maxRadius = 5000.0;
  std::vector<StraightSpan> straightSpans;
};

/// Outcome for one corner of a building processed by least-squares squaring (issue #1865).
enum class BuildingCornerStatus : std::uint8_t {
  Squared = 0,          ///< Adjusted to exact 90° within tolerances.
  OutOfAngleTol = 1,    ///< Flagged: corner angle fell between angle tolerance and flag band (5°–15° off 90°).
  ExceededMoveCap = 2,  ///< Flagged: squaring this corner would move a vertex past maxCornerMove; left unsquared.
  LeftFree = 3,         ///< Intentional non-90° corner (e.g. 45° bay) or collinear mid-wall shot; left alone.
};

/// Per-corner movement and angle diagnostic from building squaring (issue #1865).
struct BuildingCornerResidual {
  std::size_t vertexIndex = 0;
  int pointId = 0;
  double originalAngleDeg = 180.0;  ///< Interior angle between adjacent walls in degrees (90.0 = square).
  double moveDistance = 0.0;        ///< Plan distance this corner moved from its surveyed shot.
  double attemptedMove = 0.0;       ///< When ExceededMoveCap, the move that triggered the cap.
  double deltaX = 0.0;              ///< Adjusted X minus surveyed X.
  double deltaY = 0.0;              ///< Adjusted Y minus surveyed Y.
  BuildingCornerStatus status = BuildingCornerStatus::LeftFree;
};

/// Summary of least-squares building squaring on one string (issue #1865).
struct SquaredBuildingReport {
  bool active = false;         ///< True when squaring squared or flagged at least one corner (or was kept unsquared).
  bool keptUnsquared = false;  ///< True when the user chose "Keep as surveyed" for this building.
  std::size_t squaredCornerCount = 0;
  std::size_t flaggedCornerCount = 0;
  double maxMove = 0.0;        ///< Largest plan corner move among vertices on squared walls.
  double rmsMove = 0.0;        ///< Root-mean-square corner move among vertices on squared walls.
  std::vector<BuildingCornerResidual> corners;
};

/// Buildings the user keeps at their raw surveyed corners instead of squaring (issue #1865).
/// Keyed by code, string number and shot IDs so it survives rebuilds, renumbering and the loss of a shot.
struct UnsquaredBuilding {
  std::string code;
  std::string stringNumber;
  std::vector<int> pointIds;

  [[nodiscard]] bool operator==(const UnsquaredBuilding& o) const {
    return code == o.code && stringNumber == o.stringNumber && pointIds == o.pointIds;
  }
};

/// Drawing-wide settings for building squaring (issue #1865). Defaults are for feet.
struct BuildingSquareOptions {
  double angleToleranceDeg = 5.0;  ///< Corners within this many degrees of 90° are squared.
  double maxCornerMove = 0.50;     ///< Maximum plan distance a vertex may move (0.50 ft / 0.15 m).
  double flagBandDeg = 15.0;       ///< Corners between angleToleranceDeg and flagBandDeg off 90° are flagged.
  std::vector<UnsquaredBuilding> unsquaredBuildings;
};

/// One polyline string generated by Field-to-Finish.
struct GeneratedString {
  std::string stringKey;     ///< Stable provenance key (e.g. "EP:1#1").
  std::string code;          ///< Uppercase matched code.
  std::string stringNumber;  ///< Canonical string number, or empty.
  std::string layer;         ///< Resolved CAD layer (never empty; defaults to "0").
  std::string color = "ByLayer";
  std::string linetype = "ByLayer";
  bool breakline = false;
  bool closed = false;
  bool explicitBegin = false;
  bool explicitEnd = false;
  bool fromRectCode = false;        ///< True when completed by a 2-shot (+ width) or 3-shot RECT code (issue #1865).
  std::vector<int> pointIds;        ///< SurveyPoint::id per vertex (0 for synthetic RECT corners).
  std::vector<double> vertsXyz;     ///< Flat XYZ triplets, 3 * pointIds.size().
  std::vector<double> bulges;       ///< Outgoing XY arc bulge per vertex, pointIds.size().
  std::vector<FittedCurve> curves;  ///< Curves fitted without PC/PT, and those kept straight, in string order.
  SquaredBuildingReport buildingSquare;  ///< Building squaring residuals and out-of-tolerance flags (issue #1865).

  [[nodiscard]] std::size_t vertexCount() const { return pointIds.size(); }
};

/// One managed block INSERT symbol generated by Field-to-Finish.
struct GeneratedSymbol {
  std::string symbolKey;  ///< Stable provenance key (e.g. "SYM:105:MH").
  int pointId = 0;
  std::string code;
  std::string blockName;
  std::string layer;
  std::string color = "ByLayer";
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  double scale = 1.0;
};

/// Code-driven styling and description expansion resolved for a survey point.
struct PointCodeAssignment {
  int pointId = 0;
  std::size_t pointIndex = 0;
  std::string primaryCode;
  std::string layer;
  std::string color = "ByLayer";
  std::string linetype = "ByLayer";
  std::string pointStyleName;
  std::string labelStyleName;
  std::string fullDescription;
};

/// Records when a point's field code was resolved through a remembered typo alias or per-point override
/// while preserving the original SurveyPoint::rawDescription untouched (issue #1862).
struct AppliedCodeMapping {
  int pointId = 0;
  std::string rawDescription;
  std::string fromCode;
  std::string toCode;
  bool viaRememberedAlias = false;
};

/// Output of one deterministic Field-to-Finish pass over a drawing's survey points.
struct FieldToFinishResult {
  std::vector<GeneratedString> strings;     ///< Linework strings with >= 2 vertices (excluding detached keys).
  std::vector<GeneratedString> allStrings;  ///< Every built string including 1-vertex strings (for review checks).
  std::vector<GeneratedSymbol> symbols;     ///< Managed block INSERTs (excluding detached keys).
  std::vector<PointCodeAssignment> pointAssignments;
  std::vector<int> unmatchedPointIds;       ///< Points with non-empty code matching no library entry or alias.
  std::vector<AppliedCodeMapping> appliedMappings;  ///< Auto-applied remembered aliases & non-destructive overrides.
  UtilityNetwork utilityNetwork;            ///< Surveyed utility structures & gravity pipes (issue #1866).
  std::vector<GeneratedTree> trees;         ///< Surveyed trees with scaled symbols, canopies, and labels (issue #1867).
};

/// Builds live strings, arc bulges, symbols, utility networks, trees, and point styling assignments from survey points.
/// Points are connected in ascending SurveyPoint::id order.
/// Any stringKey or symbolKey present in \p detachedKeys is omitted from \c strings / \c symbols.
/// Optional \p pointCodeOverrides maps SurveyPoint::id -> effective raw description without mutating rawDescription.
/// \p arcOptions sets how shots of codes with an \ref ArcFit become arcs; segments inside PC..PT are never refitted.
/// \p squareOptions sets how codes with \ref FieldCodeEntry::squareCorners square near-90° corners (issue #1865).
/// \p manualPipeLinks adds persisted user-picked utility pipe connections (F2FCONNECTPIPE; issue #1866).
/// \p treeOptions sets drawing linear units for tree DBH and canopy radius computation (issue #1867).
[[nodiscard]] FieldToFinishResult BuildFieldToFinish(const std::vector<SurveyPoint>& points,
                                                     const FieldCodeLibrary& library,
                                                     const std::unordered_set<std::string>& detachedKeys = {},
                                                     const std::map<int, std::string>& pointCodeOverrides = {},
                                                     const ArcFitOptions& arcOptions = {},
                                                     const BuildingSquareOptions& squareOptions = {},
                                                     const std::vector<ManualUtilityPipeLink>& manualPipeLinks = {},
                                                     const TreeOptions& treeOptions = {});

/// The provenance key of the label on a fitted curve: "CURVE <stringKey> <fromPointId>-<toPointId>". The space
/// cannot occur in a field code, so it never matches a string's or a symbol's key.
[[nodiscard]] std::string CurveLabelKey(std::string_view stringKey, int fromPointId, int toPointId);
/// True when \p key is the key of a curve label on the string \p stringKey.
[[nodiscard]] bool IsCurveLabelKeyOf(std::string_view key, std::string_view stringKey);

/// Case-insensitive ASCII equality helper shared by callers matching code names.
[[nodiscard]] bool CodeEqualsIgnoreCase(std::string_view a, std::string_view b);

/// Uppercases ASCII characters in \p s.
[[nodiscard]] std::string UpperAscii(std::string_view s);

/// Decoded pieces of a Field-to-Finish provenance key (e.g. "FNC:1@1540" or "SYM:1501:MH").
struct ParsedFieldToFinishKey {
  bool isSymbol = false;
  bool isCurveLabel = false;
  bool isUtilitySymbol = false;
  bool isUtilityPipe = false;
  bool isUtilityArrow = false;
  bool isUtilityLabel = false;
  bool isTreeSymbol = false;
  bool isTreeCanopy = false;
  bool isTreeLabel = false;
  std::string code;          ///< Base feature code (e.g. "FNC", "MH").
  std::string stringNumber;  ///< String number for line keys (e.g. "1"); empty when unnumbered.
  int anchorPointId = 0;     ///< Starting shot ID (line) or host point ID (symbol), 0 if unavailable.
  std::string displayName;   ///< Human-friendly label (e.g. "FNC1", "SW", "MH").
  int curveFromPointId = 0;  ///< For a curve label or utility pipe: the first and last shot ID.
  int curveToPointId = 0;
};

/// Decodes a Field-to-Finish provenance key into human-readable components.
[[nodiscard]] ParsedFieldToFinishKey ParseFieldToFinishKey(std::string_view key);

/// How detached (hand-edited) Field-to-Finish entities are treated when switching code standards (issue #1863).
enum class DetachedContentPolicy : std::uint8_t {
  PreserveDetached = 0,  ///< Keep hand-edited/detached entities untouched; rebuild only live managed entities.
  RelinkAll = 1,         ///< Clear detachedKeys and rebuild every feature strictly to the target standard.
};

/// Per-code style difference previewed when switching to another code library / client standard (issue #1863).
struct StandardCodeDiff {
  std::string code;
  std::size_t shotCount = 0;
  std::string fromLayer;
  std::string toLayer;
  std::string fromLinetype;
  std::string toLinetype;
  std::string fromSymbol;
  std::string toSymbol;
  std::string fromLabelStyle;
  std::string toLabelStyle;
  bool matchedInTarget = true;
  bool changed = false;
};

/// Non-destructive impact preview of rebuilding a drawing's points through a different code library (#1863).
struct StandardSwitchPreview {
  std::string fromLibraryName;
  std::string toLibraryName;
  std::size_t stringsBefore = 0;
  std::size_t stringsAfter = 0;
  std::size_t symbolsBefore = 0;
  std::size_t symbolsAfter = 0;
  std::size_t layerChanges = 0;
  std::size_t symbolChanges = 0;
  std::size_t linetypeChanges = 0;
  std::size_t labelStyleChanges = 0;
  std::size_t newlyUnmatchedPoints = 0;
  std::size_t preservedDetachedCount = 0;
  std::vector<StandardCodeDiff> codeDiffs;
};

/// Built-in client CAD standards (GoSurvey NCS/APWA, State DOT / Highway, Municipal / Utility, ALTA / NSPS).
[[nodiscard]] std::vector<FieldCodeLibrary> BuiltInClientStandards();

/// Computes a non-destructive preview of switching from \p fromLibrary to \p toLibrary on \p points (#1863).
[[nodiscard]] StandardSwitchPreview PreviewStandardSwitch(
    const std::vector<SurveyPoint>& points, const FieldCodeLibrary& fromLibrary, const FieldCodeLibrary& toLibrary,
    const std::unordered_set<std::string>& detachedKeys = {},
    const std::map<int, std::string>& pointCodeOverrides = {},
    DetachedContentPolicy detachedPolicy = DetachedContentPolicy::PreserveDetached, bool preserveAliases = true);

}  // namespace GoSurvey::Survey::f2f
