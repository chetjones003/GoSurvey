#pragma once

#include <array>
#include <cctype>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "GoSurvey/Survey/PointGroupRule.hpp"

enum class SurveyPointLabelStyle : uint8_t {
  None = 0,
  NumberDesc,
  NumberOnly,
  DescOnly,
  NumberElev,
  NumberElevDesc,
  NumberNorthEast,
  NorthEast,
  NumberNorthEastElev,
  ElevOnly,
  ElevDesc,
};

/// Placeholders: {id} {desc} {rawdesc} {elev} {north} {east} — use a real newline in the string for line breaks.
struct SurveyLabelStyleTemplates {
  std::string numberDesc = "{id}\n{desc}";
  std::string numberOnly = "{id}";
  std::string descOnly = "{desc}";
  std::string numberElev = "{id}\nZ={elev}";
  std::string numberElevDesc = "{id}\nZ={elev}\n{desc}";
  std::string numberNorthEast = "{id}\nN={north}\nE={east}";
  std::string northEast = "N={north}\nE={east}";
  std::string numberNorthEastElev = "{id}\nN={north}\nE={east}\nZ={elev}";
  std::string elevOnly = "{elev}";
  std::string elevDesc = "{elev}\n{desc}";
};

/// Drawing-owned survey-point style data carried by GoSurvey's DWG payload. Civil 3D point style
/// values that have a GoSurvey equivalent map into this definition; GoSurvey writes supported
/// AutoCAD entities/style records rather than authoring Civil 3D custom objects.
/// Adding a field here or to SurveyPointStyleDefinition? Add it to SurveyPointStylesIdentical too.
struct SurveyPointStyleComponent {
  bool visible = true;
  std::string color = "ByLayer";
  std::string layer;
  std::string linetype = "ByLayer";
  int lineweight = -2;
  double linetypeScale = 1.0;
};

struct SurveyPointStyleDefinition {
  std::string name = "Standard";
  /// Point Style dialog Information tab. Saved in GoSurvey's payload only; empty is not written.
  std::string description;
  std::string createdBy;
  std::string lastModifiedBy;
  float crossSpanPlottedInches = 0.14f;
  std::string color = "ByLayer";
  std::string labelStyleName = "Standard";
  /// Civil point-style display components map independently; a hidden component stays hidden.
  bool markerVisible = true;
  bool labelVisible = true;
  /// Annotative (D-2026-11-06-a): in model space the marker is sized from the current annotation scale.
  /// Survey points are annotative by default, and a drawing saved before this field loads as annotative.
  bool annotative = true;
  bool hasExplicitMarkerGeometry = false;
  unsigned markerType = 1;  // AutoCAD point=0, custom=1, named block=2.
  unsigned customMarker = 3;  // Dot, blank, plus, X, vertical line.
  unsigned markerOverlay = 0;  // Circle=1, square=2, both=3.
  unsigned markerSizeType = 0;  // Paper size, screen percentage, model size, fixed block scale.
  unsigned markerOrientation = 1;
  unsigned markerDisplay3dType = 0;
  double markerSize = 0.0;
  double markerRotationRad = 0.0;
  std::array<double, 3> markerFixedScale = {1.0, 1.0, 1.0};
  double markerElevation = 0.0;
  double markerScaleFactor = 1.0;
  std::string markerBlockName;
  /// Plan marker/label, model marker/label and section marker/label display components.
  std::array<SurveyPointStyleComponent, 6> displayComponents;
};

inline const SurveyPointStyleDefinition* FindSurveyPointStyle(
    const std::vector<SurveyPointStyleDefinition>& styles, const std::string& name) {
  for (const auto& style : styles) {
    if (style.name.size() != name.size()) continue;
    bool equal = true;
    for (std::size_t i = 0; i < name.size(); ++i) {
      if (std::tolower(static_cast<unsigned char>(style.name[i])) !=
          std::tolower(static_cast<unsigned char>(name[i]))) {
        equal = false;
        break;
      }
    }
    if (equal) return &style;
  }
  return nullptr;
}

/// One text component inside a named SurveyPointLabelStyleDefinition (Civil 3D Label Style Composer).
struct SurveyPointLabelComponent {
  std::string name = "Point Text";
  bool visible = true;
  std::string anchorComponent = "<Feature>";
  std::string anchorPoint = "Middle Right";
  std::string contents = "<[Full Description(CP)]>";
  float textHeightPlottedInches = 0.10f;
  double rotationDeg = 0.0;
  std::string attachment = "Middle Left";
  double xOffsetInches = 0.0;
  double yOffsetInches = 0.0;
  std::string color = "ByBlock";
  bool borderVisible = false;
  bool backgroundMask = false;
  double borderGapInches = 0.025;
};

/// Named point-label style data. The format selector on each point remains for legacy compatibility;
/// these templates, components, and text properties travel with the drawing style record.
struct SurveyPointLabelStyleDefinition {
  std::string name = "Standard";
  std::string description;
  std::string createdBy;
  std::string lastModifiedBy;
  SurveyLabelStyleTemplates templates;
  std::string fontFamily;
  float textHeightPlottedInches = 0.10f;
  std::string color = "ByLayer";
  std::string layer;
  std::string orientationReference = "Object";
  bool planReadable = true;
  bool visible = true;
  /// Civil's original component expressions, retained independently of the legacy format selector.
  /// Numeric property identifiers and formatting modifiers are drawing data, not display names.
  std::vector<std::string> civilTextContents;
  /// Editable layout components authored in Label Style Composer. When non-empty, these take
  /// precedence over raw civilTextContents when formatting labels.
  std::vector<SurveyPointLabelComponent> components;
  /// Dragged state leader & component settings.
  bool leaderVisible = true;
  double leaderArrowSizeInches = 0.10;
  std::string leaderColor = "ByBlock";
  double draggedTextHeightInches = 0.10;
  bool draggedBorderVisible = false;
};

inline std::vector<SurveyPointStyleDefinition> DefaultSurveyPointStyles() {
  return {SurveyPointStyleDefinition{}};
}

inline std::vector<SurveyPointLabelStyleDefinition> DefaultSurveyPointLabelStyles() {
  return {SurveyPointLabelStyleDefinition{}};
}

struct SurveyPoint {
  int id = 0;
  double easting = 0.0;
  double northing = 0.0;
  double elevation = 0.0;
  std::string description;
  /// The field code as collected, never rewritten by an edit to \ref description (REQ-066).
  ///
  /// The two are independent on purpose: a crew codes `EG`, the office expands or edits the
  /// description, and a point group keyed on the raw code must still match afterwards (REQ-067).
  /// **Empty means "this point predates REQ-066"** — every drawing written before it, and every
  /// pre-REQ-066 DXF — and consumers fall back to \ref description rather than skipping the point.
  std::string rawDescription;
  std::string layer;
  SurveyPointLabelStyle labelStyle = SurveyPointLabelStyle::NumberDesc;
  std::string styleName = "Standard";
  std::string labelStyleName = "Standard";
  /// Stable id (\ref EntityAttributes::id) of this point's linked MTEXT label, or 0 for none.
  ///
  /// **An id, not an index** (REQ-076 / architecture §11.9). It was `labelMtextAnnIndex`, and
  /// keeping it correct cost a decrement loop inside `EraseCadAnnotationAtIndex` — erasing any
  /// annotation had to walk every survey point and renumber. That loop is deleted; an id needs no
  /// fix-up because it never means anything but the entity it was issued to.
  std::uint64_t labelMtextAnnId = 0;
  /// CAD entity color. ByLayer follows the layer that owns the survey point.
  std::string color = "ByLayer";
  /// Civil 3D can hide an individual label while keeping its style assigned.
  bool labelSuppressed = false;
  /// Field capture timestamp normalized to "YYYY-MM-DD HH:MM:SS" when available from raw/CSV import (#1869).
  std::string capturedAtIso;
  /// 1-based capture sequence order from raw/CSV import (0 when unassigned) (#1869).
  int shotOrder = 0;
  /// 1-based instrument setup number from raw import (0 for GNSS / control / unassigned) (#1869).
  int setupNumber = 0;
};

inline bool SurveyPointMarkerVisible(const SurveyPoint& point,
                                     const std::vector<SurveyPointStyleDefinition>& styles) {
  if (point.styleName == "<none>") return false;
  const auto* style = FindSurveyPointStyle(styles, point.styleName);
  return style == nullptr || style->markerVisible;
}

/// Civil label styles use their own explicit layer, then the point style's label display layer.
/// Layer 0 inherits the point's layer when neither style supplies a named layer.
inline std::string CivilSurveyLabelLayer(const SurveyPoint& point, const SurveyPointLabelStyleDefinition& label,
                                         const SurveyPointStyleDefinition* marker, std::size_t component = 1) {
  if (!label.layer.empty() && label.layer != "0") return label.layer;
  if (marker && marker->hasExplicitMarkerGeometry) {
    const auto& layer = marker->displayComponents[component].layer;
    if (!layer.empty() && layer != "0") return layer;
  }
  return point.layer;
}

inline std::string CivilSurveyLabelColor(const SurveyPointLabelStyleDefinition& label,
                                         const SurveyPointStyleDefinition* marker, std::size_t component = 1) {
  if (label.color != "ByLayer" || (!label.layer.empty() && label.layer != "0")) return label.color;
  return marker && marker->hasExplicitMarkerGeometry ? marker->displayComponents[component].color : "ByLayer";
}

inline bool SurveyPointLabelVisible(const SurveyPoint& point,
                                    const std::vector<SurveyPointStyleDefinition>& styles) {
  const auto* style = FindSurveyPointStyle(styles, point.styleName);
  return style == nullptr || style->labelVisible;
}

inline bool SurveyPointNamedLabelVisible(const SurveyPoint& point,
                                        const std::vector<SurveyPointLabelStyleDefinition>& styles) {
  if (point.labelStyleName == "<none>") return false;
  for (const auto& style : styles)
    if (style.name == point.labelStyleName) return style.visible;
  return true;
}

/// Maps Civil 3D label-style component expressions (numeric property IDs or readable names) to
/// the closest GoSurvey SurveyPointLabelStyle.
inline SurveyPointLabelStyle SurveyPointLabelStyleFromCivilContents(
    const std::vector<std::string>& civilTextContents) {
  bool hasNum = false, hasElev = false, hasDesc = false, hasNorth = false, hasEast = false;
  for (const std::string& content : civilTextContents) {
    if (content.find("16797697") != std::string::npos || content.find("Point Number") != std::string::npos ||
        content.find("{id}") != std::string::npos)
      hasNum = true;
    if (content.find("33574914") != std::string::npos || content.find("Point Elevation") != std::string::npos ||
        content.find("{elev}") != std::string::npos)
      hasElev = true;
    if (content.find("67129348") != std::string::npos || content.find("67129347") != std::string::npos ||
        content.find("Full Description") != std::string::npos || content.find("Raw Description") != std::string::npos ||
        content.find("{desc}") != std::string::npos || content.find("{rawdesc}") != std::string::npos)
      hasDesc = true;
    if (content.find("33574917") != std::string::npos || content.find("Northing") != std::string::npos ||
        content.find("{north}") != std::string::npos)
      hasNorth = true;
    if (content.find("33574918") != std::string::npos || content.find("Easting") != std::string::npos ||
        content.find("{east}") != std::string::npos)
      hasEast = true;
  }
  const bool hasNE = hasNorth || hasEast;
  if (hasNE && hasNum && hasElev) return SurveyPointLabelStyle::NumberNorthEastElev;
  if (hasNE && hasNum) return SurveyPointLabelStyle::NumberNorthEast;
  if (hasNE) return SurveyPointLabelStyle::NorthEast;
  if (hasNum && hasElev && hasDesc) return SurveyPointLabelStyle::NumberElevDesc;
  if (hasNum && hasElev) return SurveyPointLabelStyle::NumberElev;
  if (hasNum && hasDesc) return SurveyPointLabelStyle::NumberDesc;
  if (hasElev && hasDesc) return SurveyPointLabelStyle::ElevDesc;
  if (hasNum) return SurveyPointLabelStyle::NumberOnly;
  if (hasDesc) return SurveyPointLabelStyle::DescOnly;
  if (hasElev) return SurveyPointLabelStyle::ElevOnly;
  return SurveyPointLabelStyle::NumberElevDesc;
}

/// Resolves the effective SurveyPointLabelStyle for a point given its marker and label styles.
inline SurveyPointLabelStyle ResolveSurveyPointLabelStyle(
    const SurveyPoint& point, const std::vector<SurveyPointStyleDefinition>& markerStyles,
    const std::vector<SurveyPointLabelStyleDefinition>& labelStyles) {
  if (point.labelSuppressed || point.labelStyleName.empty() || point.labelStyleName == "<none>" ||
      !SurveyPointLabelVisible(point, markerStyles) || !SurveyPointNamedLabelVisible(point, labelStyles))
    return SurveyPointLabelStyle::None;
  for (const auto& style : labelStyles) {
    if (style.name != point.labelStyleName) continue;
    if (!style.components.empty()) {
      std::vector<std::string> visibleContents;
      for (const auto& comp : style.components) {
        if (comp.visible && comp.contents == "{pointLabel}") return point.labelStyle;
        if (comp.visible && !comp.contents.empty()) visibleContents.push_back(comp.contents);
      }
      if (visibleContents.empty()) return SurveyPointLabelStyle::None;
      return SurveyPointLabelStyleFromCivilContents(visibleContents);
    }
    if (!style.civilTextContents.empty())
      return SurveyPointLabelStyleFromCivilContents(style.civilTextContents);
  }
  std::string lower;
  lower.reserve(point.labelStyleName.size());
  for (char ch : point.labelStyleName)
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
  const bool hasNum = lower.find("point") != std::string::npos || lower.find("num") != std::string::npos ||
                      lower.find('#') != std::string::npos;
  const bool hasElev = lower.find("elev") != std::string::npos;
  const bool hasDesc = lower.find("desc") != std::string::npos;
  const bool hasNE = lower.find("north") != std::string::npos || lower.find("east") != std::string::npos ||
                     lower.find("coord") != std::string::npos;
  if (hasNE && hasNum && hasElev) return SurveyPointLabelStyle::NumberNorthEastElev;
  if (hasNE && hasNum) return SurveyPointLabelStyle::NumberNorthEast;
  if (hasNE) return SurveyPointLabelStyle::NorthEast;
  if (hasNum && hasElev && hasDesc) return SurveyPointLabelStyle::NumberElevDesc;
  if (hasNum && hasElev) return SurveyPointLabelStyle::NumberElev;
  if (hasNum && hasDesc) return SurveyPointLabelStyle::NumberDesc;
  if (hasElev && hasDesc) return SurveyPointLabelStyle::ElevDesc;
  if (hasDesc && !hasNum && !hasElev) return SurveyPointLabelStyle::DescOnly;
  if (hasNum && !hasDesc && !hasElev) return SurveyPointLabelStyle::NumberOnly;
  if (hasElev && !hasNum && !hasDesc) return SurveyPointLabelStyle::ElevOnly;
  return SurveyPointLabelStyle::NumberElevDesc;
}
enum class SurveyDuplicatePolicy { Notify, Renumber, Merge, Overwrite };

struct CreatePointsOptions {
  int startNumber = 1;
  bool sequentialNumbering = true;
  int pointNumberOffset = 1;
  int sequenceNumbersFrom = 1;
  /// The layer typed in Create Points. Empty = the drawing's Object Layers Survey point layer
  /// (REQ-361); ignored while that row is Locked.
  std::string layer;
  std::string defaultDescription;
  double defaultElevation = 0.0;
  SurveyDuplicatePolicy duplicatePolicy = SurveyDuplicatePolicy::Notify;
};

/// Half of horizontal span of the X in world units from paper span (inches) and plot scale (MUP).

// Measure at a stable cap height and convert the result to paper or model units.
inline constexpr double kSurveyLabelLayoutCapPixels = 100.0;

double SurveyPointCrossHalfWorldFromPaper(float crossSpanPlottedInches, float modelUnitsPerPlottedInch);
double SurveyPointMarkerHalfWorld(const SurveyPointStyleDefinition* style, float defaultSpanPlottedInches,
                                  float modelUnitsPerPlottedInch, float orthoHalfHeight);

/// Camera right/up as world-space unit vectors, used to build screen-facing markers (REQ-058).
///
/// Passed in as plain components rather than as a `Camera`: survey is a domain module and the
/// camera lives in the renderer, so taking one here would invert the layering (architecture §11).
/// The default is world +X / +Y, which is exactly plan view — so an un-plumbed caller keeps the
/// pre-3D geometry.
struct MarkerBillboardBasis {
  double rightX = 1.0, rightY = 0.0, rightZ = 0.0;
  double upX = 0.0, upY = 1.0, upZ = 0.0;
};

/// Appends two GL_LINES segments (x,y,z triplets) forming an X centered at the point.
///
/// The X is built in the \p basis plane, not in world XY: it is a marker, not geometry, so it must
/// stay readable at any orientation instead of foreshortening to an edge near a horizontal view
/// (REQ-058 / GAP-2).
void AppendSurveyPointCrossVertices(double easting, double northing, double elevationZ, double halfExtentWorld,
                                    std::vector<float>* outLines, const MarkerBillboardBasis& basis = {});

void AppendAllSurveyPointMarkers(double crossHalfWorld, const std::vector<SurveyPoint>& pts,
                                 std::vector<float>* outLines, const MarkerBillboardBasis& basis = {});

/// \p worldOriginX/Y are added to the point's local easting/northing so {north}/{east} render world
/// (state-plane) coordinates rather than the internal local-space values.
[[nodiscard]] std::string FormatSurveyPointLabelPlain(const SurveyPoint& p, SurveyPointLabelStyle style,
                                                      const SurveyLabelStyleTemplates& templates, int precision,
                                                      double worldOriginX = 0.0, double worldOriginY = 0.0);

/// Translates Civil 3D numeric property/modifier IDs in a label expression into human-readable
/// Civil 3D expression syntax (e.g. "<[67129348(2449)]>" -> "<[Full Description(CP)]>").
[[nodiscard]] std::string HumanizeCivilLabelExpression(const std::string& raw);

/// Returns editable layout components for a label style: its explicit components when present, or
/// materialized components derived from civilTextContents / style name.
[[nodiscard]] std::vector<SurveyPointLabelComponent> MaterializeSurveyPointLabelComponents(
    const SurveyPointLabelStyleDefinition& style);

struct SurveyPointLabelFormat {
  double metersPerDrawingUnit = 0.0;
  const SurveyLabelStyleTemplates* legacyTemplates = nullptr;
  double orientationDegrees = 0.0;
  double metersPerFoot = 0.3048;  ///< the foot labels in feet or inches are in: the drawing's foot definition
};

/// Evaluates one Civil 3D / GoSurvey label expression against a survey point.
[[nodiscard]] std::string FormatSurveyPointLabelExpression(const SurveyPoint& p, const std::string& expr,
                                                           int defaultPrecision,
                                                           double worldOriginX = 0.0,
                                                           double worldOriginY = 0.0,
                                                           const SurveyPointLabelFormat& format = {});

/// Formats a survey point's complete label text using a named SurveyPointLabelStyleDefinition's
/// visible components (or civilTextContents). Returns empty when no visible component produces text.
[[nodiscard]] std::string FormatSurveyPointWithLabelStyle(const SurveyPoint& p,
                                                          const SurveyPointLabelStyleDefinition& style,
                                                          int defaultPrecision,
                                                          double worldOriginX = 0.0,
                                                          double worldOriginY = 0.0,
                                                           const SurveyPointLabelFormat& format = {});

/// One evaluated, positioned label component in paper inches relative to the point marker center
/// (+X east/right, +Y north/up). Shared by viewport rendering, pick-box calculation, and the
/// Label Style Composer preview so per-style, per-part offsets match 1-to-1 everywhere.
struct SurveyPointLabelPlacedPart {
  int componentIndex = -1;
  std::string text;
  double minX = 0.0;
  double minY = 0.0;
  double maxX = 0.0;
  double maxY = 0.0;
  double left = 0.0;
  double top = 0.0;
  double attachX = 0.0;
  double attachY = 0.0;
  double width = 0.0;   ///< of the text itself, before it is turned
  double height = 0.0;
  double textHeightIn = 0.10;
  double rotationDeg = 0.0;
  std::string color;
  bool borderVisible = false;
  bool backgroundMask = false;
  double borderGapIn = 0.025;
};

using SurveyPointLabelMeasureFn =
    std::function<void(const std::string& text, double heightIn, double* outWidthIn, double* outHeightIn)>;

/// Resolves every visible component's anchor, attachment, and per-part X/Y offset in paper inches
/// relative to the survey point marker center.
[[nodiscard]] std::vector<SurveyPointLabelPlacedPart> LayoutSurveyPointLabelComponents(
    const SurveyPoint& p, const SurveyPointLabelStyleDefinition& style, double markerHalfInches,
    int defaultPrecision, double worldOriginX = 0.0, double worldOriginY = 0.0,
    const SurveyPointLabelMeasureFn& measureText = {}, bool draggedMode = false,
    const SurveyPointLabelFormat& format = {});

/// The leader of a label dragged off its point: a landing from the label's side to an elbow, then a line to
/// an arrowhead at the point.
struct SurveyPointLabelLeader {
  std::array<double, 2> label{}, elbow{}, tip{}, arrowLeft{}, arrowRight{};
};

/// Shapes the leader from the label box with corners \p a and \p b to \p tip, for the screen and the plot alike.
/// All lengths are in the caller's units, \p unit being the shortest worth drawing (a pixel, on screen).
/// None when the point is inside the box or closer to it than \p unit.
[[nodiscard]] std::optional<SurveyPointLabelLeader> ShapeSurveyPointLabelLeader(
    std::array<double, 2> a, std::array<double, 2> b, std::array<double, 2> tip, double arrowHalfWidth, double unit);
