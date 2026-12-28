#pragma once

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace GoSurvey::Survey::f2f {

/// Category of a Field Review diagnostic item (issue #1860 Slice 4).
enum class ReviewIssueKind : std::uint8_t {
  RodHeightBust = 0,
  ZigZag = 1,
  CrossingBreaklines = 2,
  SurfaceSpike = 3,
  OpenBegin = 4,
  DuplicatePoint = 5,
  UnknownCode = 6,
  AutoMappedCode = 7,
  FittedArc = 8,         ///< An arc fitted without PC/PT codes, to accept or keep straight (issue #1864).
  SquaredBuilding = 9,        ///< A building squared by least squares, with residuals (issue #1865).
  OutOfSquareCorner = 10,     ///< A near-90° building corner outside squaring tolerances, left alone (issue #1865).
  UtilityInvertAboveRim = 11, ///< A utility structure invert lies above its rim elevation (issue #1866).
  UtilityPipeSlope = 12,      ///< A gravity utility pipe has a reverse, flat, or missing-invert slope (issue #1866).
};

/// Human-readable category label for UI grouping and command reports.
[[nodiscard]] const char* ReviewIssueKindLabel(ReviewIssueKind kind);

/// Optional per-code threshold override (negative values inherit global thresholds).
struct FieldReviewCodeOverride {
  std::string code;
  double rodHeightJump = -1.0;
  double zigZagTurnDeg = -1.0;

  [[nodiscard]] bool operator==(const FieldReviewCodeOverride& o) const {
    return code == o.code && rodHeightJump == o.rodHeightJump && zigZagTurnDeg == o.zigZagTurnDeg;
  }
  [[nodiscard]] bool operator!=(const FieldReviewCodeOverride& o) const { return !(*this == o); }
};

/// Configurable review thresholds in the drawing's linear units (plus degrees / percent).
struct FieldReviewThresholds {
  /// Elevation jump against neighbours on the same 3D string (default 3.0 ft or unit-scaled equivalent).
  double rodHeightJump = 3.0;
  /// Sharp horizontal direction reversal along a string in degrees (0 = straight, 180 = exact U-turn).
  double zigZagTurnDeg = 135.0;
  /// Elevation discrepancy at an XY crossing between two breakline segments (default 0.25 ft).
  double crossingElevDelta = 0.25;
  /// Plan distance tolerance within which two points are flagged as duplicates (default 0.05 ft).
  double duplicateTolerance = 0.05;
  /// Minimum TIN triangle grade (%) to be considered a surface spike candidate.
  double surfaceSpikeGradePct = 100.0;
  /// Minimum ratio of triangle grade to its neighbouring triangles' median grade.
  double surfaceSpikeNeighborRatio = 3.0;
  /// Automatic arcs (issue #1864): how far a hard-edge shot may be from the circle (default 0.10 ft).
  double arcTolerance = 0.10;
  /// Smallest and largest radius drawn as an automatic arc (defaults 2 ft and 5000 ft).
  double arcMinRadius = 2.0;
  double arcMaxRadius = 5000.0;
  /// Building squaring (issue #1865): corners within this many degrees of 90° are squared (default 5°).
  double buildingSquareAngleDeg = 5.0;
  /// Building squaring (issue #1865): maximum plan distance a corner may move (default 0.50 ft / 0.15 m).
  double buildingSquareMaxMove = 0.50;
  /// Optional per-code threshold overrides (matched case-insensitively on base code).
  std::vector<FieldReviewCodeOverride> codeOverrides;

  [[nodiscard]] bool operator==(const FieldReviewThresholds& o) const {
    return rodHeightJump == o.rodHeightJump && zigZagTurnDeg == o.zigZagTurnDeg &&
           crossingElevDelta == o.crossingElevDelta && duplicateTolerance == o.duplicateTolerance &&
           surfaceSpikeGradePct == o.surfaceSpikeGradePct &&
           surfaceSpikeNeighborRatio == o.surfaceSpikeNeighborRatio && arcTolerance == o.arcTolerance &&
           arcMinRadius == o.arcMinRadius && arcMaxRadius == o.arcMaxRadius &&
           buildingSquareAngleDeg == o.buildingSquareAngleDeg &&
           buildingSquareMaxMove == o.buildingSquareMaxMove && codeOverrides == o.codeOverrides;
  }
  [[nodiscard]] bool operator!=(const FieldReviewThresholds& o) const { return !(*this == o); }
};

/// Unit-aware sensible defaults scaled from feet into \p drawingInsUnits (1=in, 2=ft, 4=mm, 6=m; 0=ft).
[[nodiscard]] FieldReviewThresholds DefaultFieldReviewThresholds(int drawingInsUnits);

/// One suspicious shot, string, or surface anomaly reported by Field Review.
struct FieldReviewItem {
  std::string itemKey;             ///< Deterministic stable key used for persisted Dismiss/Ignore.
  ReviewIssueKind kind = ReviewIssueKind::RodHeightBust;
  std::string title;
  std::string reason;
  std::string stringKey;           ///< Relevant Field-to-Finish string key, if any.
  int primaryPointId = 0;          ///< Editable survey point ID (0 when no single shot owns the item).
  std::vector<int> relatedPointIds;
  double x = 0.0;                  ///< Drawing-local X target for click-to-zoom.
  double y = 0.0;                  ///< Drawing-local Y target for click-to-zoom.
  double z = 0.0;
  bool hasExpectedZ = false;       ///< True when a reference/interpolated elevation was computed.
  double expectedZ = 0.0;          ///< Reference/interpolated elevation for one-click fixes.
};

/// The review key of the arc over the shots \p fromPointId..\p toPointId of a string, or of the same shots kept
/// straight.
[[nodiscard]] std::string FittedArcItemKey(std::string_view code, std::string_view stringNumber, int fromPointId,
                                           int toPointId, bool keptStraight);

/// The review key of a squared building (issue #1865), or of the same building kept as surveyed.
[[nodiscard]] std::string SquaredBuildingItemKey(std::string_view code, std::string_view stringNumber,
                                                 int firstPointId, int lastPointId, bool keptUnsquared);

/// Runs the pure Survey-owned Field Review checks:
/// - Rod-height busts (elevation jump against neighbours on the same 3D string)
/// - Zig-zag / out-of-sequence shots along a string
/// - Crossing breaklines with elevation differences
/// - Open BEG strings with no matching END or CLO
/// - Duplicate survey points (same ID or within plan duplicate tolerance)
/// - Arcs fitted without PC/PT codes, with their largest residual, and those the user keeps straight
///
/// Any item whose \c itemKey is in \p dismissedKeys is omitted (and counted in \p outDismissedCount).
[[nodiscard]] std::vector<FieldReviewItem> RunSurveyFieldReview(
    const std::vector<SurveyPoint>& points, const FieldCodeLibrary& library,
    const FieldToFinishResult& built, const FieldReviewThresholds& thresholds,
    const std::unordered_set<std::string>& dismissedKeys = {}, std::size_t* outDismissedCount = nullptr);

/// One ranked replacement candidate for an unrecognized or broken raw field code.
struct FieldCodeCandidate {
  std::string code;             ///< Canonical code from library (e.g. "TBC").
  std::string fullDescription;  ///< Entry description (e.g. "Top Back of Curb").
  std::string layer;            ///< Target CAD layer (e.g. "V-ROAD-CURB").
  std::string color;            ///< Entry/layer color string for UI preview.
  FeatureKind kind = FeatureKind::Point;
  std::string suggestedRaw;     ///< Full raw description ready to apply (preserves string number, controls & notes).
  int score = 0;                ///< Match strength (higher is closer).
  std::string matchHint;        ///< Brief human reason (e.g. "Close spelling", "Prefix match", "Matches description").
};

/// Returns ranked candidate codes from \p library for a raw field description that failed to match
/// or needs correction. Preserves string numbers (for line features), control codes (BEG/END/CLO/PC/PT),
/// trailing notes, and sibling slash-separated clauses in each candidate's \c suggestedRaw.
/// When \p allPoints and \p currentPointId are supplied, neighbouring shots in sequence boost matching codes
/// (honouring \p pointCodeOverrides when provided).
[[nodiscard]] std::vector<FieldCodeCandidate> SuggestFieldCodeCandidates(
    std::string_view rawDescription, const FieldCodeLibrary& library, std::size_t maxResults = 8,
    const std::vector<SurveyPoint>* allPoints = nullptr, int currentPointId = 0,
    const std::map<int, std::string>* pointCodeOverrides = nullptr);

/// Extracts the first unmatched base code token (uppercase, without string number) from \p rawDescription,
/// or empty when all clauses match the library/aliases.
[[nodiscard]] std::string ExtractUnmatchedBaseCode(std::string_view rawDescription, const FieldCodeLibrary& library);

/// Infers a remembered typo mapping (fromBaseCode, toCode) by comparing slash-separated clauses of \p oldRaw
/// against \p newRaw. Only returns a mapping when an unmatched clause in \p oldRaw was replaced by a valid
/// library code in the corresponding clause of \p newRaw (never borrows codes from sibling clauses or note edits).
[[nodiscard]] std::optional<std::pair<std::string, std::string>> InferTypoMappingFromEdit(
    std::string_view oldRaw, std::string_view newRaw, const FieldCodeLibrary& library);

/// Replaces occurrences of \p fromBaseCode with \p toCode inside \p rawDescription while preserving
/// each shot's string number (for line targets), control codes, trailing notes, and sibling '/' clauses.
/// Returns empty when \p fromBaseCode does not appear as a clause feature code in \p rawDescription.
[[nodiscard]] std::string ReplaceBaseCodeInRaw(std::string_view rawDescription, std::string_view fromBaseCode,
                                               std::string_view toCode, const FieldCodeLibrary& library);

/// Atomic undoable conflict-resolution action offered by Field Review.
enum class ReviewResolutionAction : std::uint8_t {
  SetRawCode = 0,       ///< Apply a non-destructive code override for pointIdA (preserving rawDescription).
  SetElevation = 1,     ///< Set pointIdA's elevation to newElevation.
  SwapPointIds = 2,     ///< Swap SurveyPoint::id between pointIdA and pointIdB (fixes out-of-order sequences).
  TrimStringEnd = 3,    ///< Move END to pointIdA (if needed) and re-code terminal shot pointIdB to newRawCode.
  DeletePoint = 4,      ///< Delete survey point pointIdA and its linked label.
  AverageAndMerge = 5,  ///< Average N/E/Z of pointIdA and pointIdB into pointIdA, then delete pointIdB.
  ForgetAlias = 6,      ///< Remove a remembered typo alias (newRawCode holds fromCode).
  AcceptArc = 7,              ///< Keep the fitted arc and stop listing it (itemKey).
  KeepStraight = 8,           ///< Draw the shots pointIds of string stringKey as straight segments.
  RestoreArc = 9,             ///< Undo KeepStraight for the same shots.
  AcceptSquaredBuilding = 10, ///< Keep the squared building and stop listing it (itemKey).
  KeepUnsquared = 11,         ///< Keep the building's surveyed corners unsquared (pointIds).
  RestoreSquaring = 12,       ///< Undo KeepUnsquared for the same building.
  FlipManualUtilityPipe = 13, ///< Swap fromPointId <-> toPointId on a manual F2FCONNECTPIPE link (issue #1866).
};

/// One concrete, ready-to-apply conflict resolution suggestion for a Field Review finding.
struct FieldReviewResolution {
  ReviewResolutionAction action = ReviewResolutionAction::SetRawCode;
  std::string label;        ///< Concise action title (e.g. "Swap Pt 1112 ↔ Pt 1113").
  std::string detail;       ///< Brief explanation of what changes.
  int pointIdA = 0;         ///< Primary point acted on.
  int pointIdB = 0;         ///< Secondary point (for SwapPointIds, TrimStringEnd, AverageAndMerge).
  std::string newRawCode;   ///< Target raw code for SetRawCode / TrimStringEnd.
  double newElevation = 0.0;///< Target elevation for SetElevation.
  std::string stringKey;    ///< String acted on, for KeepStraight / RestoreArc.
  std::string itemKey;      ///< Review item to dismiss, for AcceptArc.
  std::vector<int> pointIds;  ///< Shots of the arc in string order, for KeepStraight / RestoreArc.
  bool recommended = false; ///< True for the #1 best automated resolution.
};

/// Computes ranked, actionable conflict-resolution suggestions for a non-code Field Review item
/// (ZigZag, RodHeightBust, CrossingBreaklines, OpenBegin, DuplicatePoint, SurfaceSpike, FittedArc).
[[nodiscard]] std::vector<FieldReviewResolution> SuggestFieldReviewResolutions(
    const FieldReviewItem& item, const std::vector<SurveyPoint>& points, const FieldCodeLibrary& library,
    const FieldToFinishResult& built, const std::map<int, std::string>* pointCodeOverrides = nullptr);

}  // namespace GoSurvey::Survey::f2f
