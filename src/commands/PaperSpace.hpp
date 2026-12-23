#pragma once

#include "CadEntities.hpp"
#include "GoSurvey/Document/cadblock.hpp"
#include "GoSurvey/Document/cadtable.hpp"
#include <GoSurvey/Document/AnnotationBounds.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>  // the shared segment/circle-vs-box tests the model-space fence uses
#include <GoSurvey/Math/ucs.hpp>  // REQ-155: per-viewport active UCS frame (pure value type, ray3d only)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// A selected native paper-space entity (REQ-037/039): index into the active layout's paper* stores.
// Lives here (the dependency-free paper header) so both the command layer and header-only, unit-testable
// selection helpers can name it. \c index: Line = segment (flat offset/6); others = index into the matching
// paper* vector.
struct PaperEntityRef {
  enum class Type : std::uint8_t {
    Line = 0, Text = 1, Circle = 2, Arc = 3, Ellipse = 4, Polyline = 5, Block = 6, Leader = 7, Table = 8,
    Spline = 9, Point = 10
  };
  Type type = Type::Line;
  int  index = 0;
};

// Paper space data model (REQ-025/026/031, ADR-006).
//   Increment 1: named layouts, each a sheet with a paper size + orientation.
//   Later increments add Viewport (REQ-027) and per-viewport frozen layers (REQ-028).
//
// A drawing has Model space (the existing geometry) plus zero or more PaperLayouts.
// AppCommandState::activeSpaceIndex selects the active space: -1 = Model, >=0 = index
// into AppCommandState::paperLayouts.

constexpr int kModelSpaceIndex = -1;

// Common sheet sizes in PORTRAIT inches (width <= height). Orientation is applied per
// layout via PaperLayout::landscape.
struct PaperSizePreset {
  const char* name;
  double widthIn;
  double heightIn;
};

inline const PaperSizePreset kPaperSizePresets[] = {
    {"ANSI A (8.5\" x 11\")", 8.5, 11.0},  {"ANSI B (11\" x 17\")", 11.0, 17.0},
    {"ANSI C (17\" x 22\")", 17.0, 22.0},   {"ANSI D (22\" x 34\")", 22.0, 34.0},
    {"ANSI E (34\" x 44\")", 34.0, 44.0},   {"ARCH A (9\" x 12\")", 9.0, 12.0},
    {"ARCH B (12\" x 18\")", 12.0, 18.0},   {"ARCH C (18\" x 24\")", 18.0, 24.0},
    {"ARCH D (24\" x 36\")", 24.0, 36.0},   {"ARCH E (36\" x 48\")", 36.0, 48.0},
};
constexpr int kPaperSizePresetCount = static_cast<int>(sizeof(kPaperSizePresets) / sizeof(kPaperSizePresets[0]));
constexpr int kDefaultPaperPresetIdx = 1;  // ANSI B (11" x 17")

// A viewport (REQ-027): a rectangular window on a paper layout showing model space at a
// given scale and center. Rect is in paper inches with the sheet's lower-left at (0,0).
struct Viewport {
  double paperXIn = 1.0;   // lower-left of the viewport rect, paper inches
  double paperYIn = 1.0;
  double paperWIn = 10.0;  // rect size, paper inches
  double paperHIn = 7.5;
  struct ClipVertex {
    double xIn = 0.0;
    double yIn = 0.0;
    double bulge = 0.0;
  };
  // REQ-490: optional copied paper-space clipping boundary. Empty keeps the rectangular fast path.
  std::vector<ClipVertex> clipBoundary;
  double modelCenterX = 0.0;  // World model-space point shown at the viewport's center.
  double modelCenterY = 0.0;
  double scaleModelPerPaperIn = 50.0;  // model units per paper inch (AutoCAD viewport scale)
  // Independent annotative scale selection (REQ-113 / issue #1013). Empty on legacy/imported state
  // means use the existing zoom-derived scale until the user or a new viewport supplies a choice.
  std::string annotationScaleName;
  VisualStyle visualStyle = VisualStyle::Wireframe2D;  // REQ-371 / #624: per-viewport draw style (DWG VISUALSTYLE)
  std::string layer = "0";            // viewport's layer; if not plottable, its border is omitted from plots
  std::vector<std::string> frozenLayers;  // layer names hidden only in this viewport (REQ-028)
  bool on = true;       // DWG VIEWPORT on/off (issue #768, REQ-482); hides model content while off
  bool locked = false;  // DWG display-lock flag (issue #768, REQ-482); prevents model-view navigation
  bool hidePlot = false;  // REQ-482: visible in the editor, omitted from plotted output
  // Per-viewport layer COLOR override (REQ-046): parallel arrays (layer name -> override color, same
  // storage encoding as CadLayerRow::color). An entry recolors that layer's entities only within this
  // viewport (on screen and in the plot). No entry = the layer's normal color.
  std::vector<std::string> vpColorLayers;
  std::vector<std::string> vpColorValues;

  // REQ-061: the camera this viewport views model space through. The defaults — azimuth 0,
  // elevation 90 (straight down), no roll, orthographic — reproduce the historical flat plan
  // projection (ModelToPaperIn) to the last bit, so every legacy drawing and every legacy internal document payload
  // is unchanged. Orientation is measured exactly as the model-viewport Camera measures it
  // (azimuth about world +Z, 0 = looking north; elevation above the horizon, +90 = plan).
  // Persisted additively in internal document payload (GsIo). Named UCS/view definitions stay per-drawing (issue #155):
  // only this active orientation is per-viewport.
  float camAzimuthDeg = 0.f;
  float camElevationDeg = 90.f;
  float camRollDeg = 0.f;
  bool  camPerspective = false;
  float camFovDeg = 45.f;

  // REQ-155 (issue #155, D-2026-08-31-c): the active work plane (UCS) this viewport resolves
  // coordinate entry / grid / ORTHO / the readout / UCSFOLLOW against while the user is in
  // FLOATING MODEL SPACE (REQ-036) inside it. A `ucs::Ucs` VALUE, not a name — so an ad-hoc UCS
  // built while floating (3-point / ZAxis / rotate) persists to the viewport, matching AutoCAD's
  // UCSVP. The default is World, under which every pre-REQ-155 drawing and internal document payload is unchanged.
  // Named UCS *definitions* stay per-drawing on AppCommandState::ucsNamed (single owner); this is
  // only the per-viewport *active frame*. Persisted additively in internal document payload (GsIo).
  ucs::Ucs activeUcs;

  double safeScale() const { return scaleModelPerPaperIn > 1.0e-6 ? scaleModelPerPaperIn : 1.0e-6; }

  // REQ-061: true when the camera is the historical straight-down orthographic plan view. Callers
  // keep the exact pre-change 2D path (ModelToPaperIn, circle marker, uniform px/model) on this.
  [[nodiscard]] bool cameraIsPlan() const {
    return !camPerspective && std::fabs(camAzimuthDeg) < 1.e-4f &&
           std::fabs(camElevationDeg - 90.f) < 1.e-4f && std::fabs(camRollDeg) < 1.e-4f;
  }
};

// REQ-061: the standard views a user can point a paper-space viewport at from the Viewports window.
// Azimuth/elevation match the model-viewport Camera and the ViewCube (REQ-059): SW isometric is the
// ViewCube home — azimuth 45 deg, elevation atan(1/sqrt(2)) ~= 35.264 deg.
struct ViewportStandardView {
  const char* name;
  double azimuthDeg;
  double elevationDeg;
};
inline const ViewportStandardView kViewportStandardViews[] = {
    {"Plan (Top)", 0.0, 90.0},   {"Bottom", 0.0, -90.0},        {"Front", 0.0, 0.0},
    {"Back", 180.0, 0.0},        {"Left", 90.0, 0.0},          {"Right", 270.0, 0.0},
    {"SW Isometric", 45.0, 35.26439},  {"SE Isometric", 315.0, 35.26439},
    {"NE Isometric", 225.0, 35.26439}, {"NW Isometric", 135.0, 35.26439},
};
constexpr int kViewportStandardViewCount =
    static_cast<int>(sizeof(kViewportStandardViews) / sizeof(kViewportStandardViews[0]));

// Pure transform (REQ-027): a model-space point → paper-space inches within \p vp.
inline void ModelToPaperIn(const Viewport& vp, double mx, double my, double* outPaperX, double* outPaperY) {
  const double s = vp.safeScale();
  const double cx = vp.paperXIn + vp.paperWIn * 0.5;
  const double cy = vp.paperYIn + vp.paperHIn * 0.5;
  *outPaperX = cx + static_cast<double>((mx - vp.modelCenterX) / static_cast<double>(s));
  *outPaperY = cy + static_cast<double>((my - vp.modelCenterY) / static_cast<double>(s));
}

/// REQ-050: the model-units-per-plotted-inch that a **plain MTEXT** is sized by when it is drawn
/// THROUGH \p vp — the viewport's own scale, so the text's plotted height stays constant on the sheet
/// whatever that viewport is scaled to.
///
/// **Survey-point label MTEXT is excluded** and keeps \p drawingModelUnitsPerPlottedInch: REQ-050 says
/// so in as many words, because a survey label's size is owned by its own layout rather than by the
/// sheet it happens to be viewed through.
///
/// Pure, and shared with the overlay deliberately. The viewport text pass used to inline
/// `drawingModelUnitsPerPlottedInch` for every annotation, so the same MTEXT read at one size in model
/// space and another through a 1:50 viewport — and no test could see it, because the rule lived inside
/// a draw call. Anything that sizes MTEXT through a viewport calls this, so a regression in it is a
/// failing test rather than a screenshot someone has to notice.
[[nodiscard]] inline double MtextScaleThroughViewport(const CadAnnotation& a, const Viewport& vp,
                                                     double drawingModelUnitsPerPlottedInch) {
  // REQ-050 keeps single-line TEXT (and every non-MTEXT kind) on the drawing plot scale. Gate here
  // so a later caller cannot size TEXT off the viewport by accident.
  if (a.surveyPointLabelForId >= 0)
    return drawingModelUnitsPerPlottedInch;
  if (a.kind == CadAnnotation::Kind::Mtext)
    return vp.safeScale();
  if (a.kind == CadAnnotation::Kind::Text && a.annotative)
    return vp.safeScale();
  return drawingModelUnitsPerPlottedInch;
}

/// Closest SCALE-list entry to a model-units-per-plotted-inch value (issue #622).
[[nodiscard]] inline int CadAnnotationScaleIndexClosestToMup(const std::vector<CadAnnotationScale>& scales,
                                                             double modelUnitsPerPlottedInch) {
  if (scales.empty() || modelUnitsPerPlottedInch <= 0.f)
    return -1;
  int best = 0;
  double bestDiff = 1.0e30;
  for (int i = 0; i < static_cast<int>(scales.size()); ++i) {
    const double m = CadAnnotationScaleModelUnitsPerPlottedInch(scales[static_cast<size_t>(i)]);
    const double d = std::fabs(m - modelUnitsPerPlottedInch);
    if (d < bestDiff) {
      bestDiff = d;
      best = i;
    }
  }
  return best;
}

/// Active SCALE dictionary name for display: viewport scale on a layout sheet, else CANNOSCALE index.
[[nodiscard]] inline std::string CadActiveAnnotationScaleName(const std::vector<CadAnnotationScale>* scales,
                                                              int currentScaleIndex, const Viewport* vp,
                                                              double drawingModelUnitsPerPlottedInch) {
  if (scales == nullptr || scales->empty())
    return {};
  int ix = currentScaleIndex;
  if (vp != nullptr) {
    if (!vp->annotationScaleName.empty()) {
      for (int i = 0; i < static_cast<int>(scales->size()); ++i)
        if ((*scales)[static_cast<size_t>(i)].name == vp->annotationScaleName)
          return vp->annotationScaleName;
    }
    ix = CadAnnotationScaleIndexClosestToMup(*scales, vp->safeScale());
  }
  else if (ix < 0 || ix >= static_cast<int>(scales->size()))
    ix = CadAnnotationScaleIndexClosestToMup(*scales, drawingModelUnitsPerPlottedInch);
  if (ix < 0 || ix >= static_cast<int>(scales->size()))
    return {};
  return (*scales)[static_cast<size_t>(ix)].name;
}

[[nodiscard]] inline double ViewportAnnotationScaleModelUnitsPerPaperInch(
    const Viewport& vp, const std::vector<CadAnnotationScale>* scales) {
  if (scales != nullptr && !vp.annotationScaleName.empty()) {
    for (const CadAnnotationScale& scale : *scales)
      if (scale.name == vp.annotationScaleName) {
        const double mup = CadAnnotationScaleModelUnitsPerPlottedInch(scale);
        if (mup > 0.0)
          return mup;
      }
  }
  return vp.safeScale();
}

/// Per-scale visibility gate for annotative objects (empty list = visible at all scales).
[[nodiscard]] inline bool CadAnnotativeVisibleAtActiveScale(
    bool annotative, const std::vector<std::string>& visibleAtScaleNames,
    const std::vector<CadAnnotationScale>* scales, int currentScaleIndex, const Viewport* vp,
    double drawingModelUnitsPerPlottedInch) {
  if (!annotative || visibleAtScaleNames.empty())
    return true;
  if (scales == nullptr || scales->empty())
    return true;
  const std::string active =
      CadActiveAnnotationScaleName(scales, currentScaleIndex, vp, drawingModelUnitsPerPlottedInch);
  if (active.empty())
    return true;
  for (const std::string& n : visibleAtScaleNames) {
    if (n == active)
      return true;
  }
  return false;
}

/// Model-space CANNOSCALE stand-in: current annotation scale entry, else drawing plot scale (issue #622).
[[nodiscard]] inline double ModelSpaceAnnotativeModelUnitsPerPlottedInch(
    double drawingModelUnitsPerPlottedInch, const std::vector<CadAnnotationScale>* scales, int currentScaleIndex) {
  if (scales != nullptr && currentScaleIndex >= 0 &&
      currentScaleIndex < static_cast<int>(scales->size())) {
    const double m =
        CadAnnotationScaleModelUnitsPerPlottedInch((*scales)[static_cast<size_t>(currentScaleIndex)]);
    if (m > 0.0)
      return m;
  }
  return drawingModelUnitsPerPlottedInch;
}

/// Plotted-inch scale for a drawing object (D-2026-11-06-a). In model space an annotative object takes the
/// current annotation scale; everything else, and everything in paper space, keeps the drawing plot scale.
[[nodiscard]] inline double ModelObjectUnitsPerPlottedInch(bool annotative, bool modelSpace, double drawingMup,
                                                          const std::vector<CadAnnotationScale>& scales,
                                                          int currentScaleIndex) {
  if (!annotative || !modelSpace)
    return drawingMup;
  return ModelSpaceAnnotativeModelUnitsPerPlottedInch(drawingMup, &scales, currentScaleIndex);
}

/// Issue #622: annotative TEXT/MTEXT/dimensions use the viewport's scale on a layout sheet, or the
/// current annotation scale in model space. Non-annotative objects keep the drawing plot scale.
[[nodiscard]] inline double AnnotativeModelUnitsPerPlottedInch(
    const CadAnnotation& a, const Viewport* vp, double drawingModelUnitsPerPlottedInch,
    const std::vector<CadAnnotationScale>* scales = nullptr, int currentScaleIndex = -1) {
  if (!a.annotative)
    return drawingModelUnitsPerPlottedInch;
  if (vp != nullptr)
    return ViewportAnnotationScaleModelUnitsPerPaperInch(*vp, scales);
  return ModelSpaceAnnotativeModelUnitsPerPlottedInch(drawingModelUnitsPerPlottedInch, scales, currentScaleIndex);
}

[[nodiscard]] inline double AnnotativeDisplayScaleFactor(
    const Viewport* vp, double drawingModelUnitsPerPlottedInch,
    const std::vector<CadAnnotationScale>* scales = nullptr, int currentScaleIndex = -1) {
  if (drawingModelUnitsPerPlottedInch <= 0.f)
    return 1.0;
  const double activeMup = vp != nullptr ? ViewportAnnotationScaleModelUnitsPerPaperInch(*vp, scales)
                                        : ModelSpaceAnnotativeModelUnitsPerPlottedInch(drawingModelUnitsPerPlottedInch,
                                                                                       scales, currentScaleIndex);
  return activeMup / drawingModelUnitsPerPlottedInch;
}

/// Frame scale of an MTEXT as drawn (issue #1667): an annotative MTEXT's box is stored at the drawing
/// scale and follows the active annotation scale like its text height; anything else is 1.
[[nodiscard]] inline double CadMtextDisplayFactor(
    const CadAnnotation& a, const Viewport* vp, double drawingModelUnitsPerPlottedInch,
    const std::vector<CadAnnotationScale>* scales = nullptr, int currentScaleIndex = -1) {
  if (!a.annotative || a.kind != CadAnnotation::Kind::Mtext) return 1.0;
  const double sourceMup = a.surveyPointLabelForId >= 0
      ? ModelSpaceAnnotativeModelUnitsPerPlottedInch(drawingModelUnitsPerPlottedInch, scales, currentScaleIndex)
      : drawingModelUnitsPerPlottedInch;
  const double f = AnnotativeDisplayScaleFactor(vp, sourceMup, scales, currentScaleIndex);
  return f > 0.0 && std::isfinite(f) ? f : 1.0;
}

/// \p a as it occupies the drawing: an annotative MTEXT's frame scaled by \ref CadMtextDisplayFactor.
[[nodiscard]] inline CadAnnotation CadAnnotationAsDrawn(
    const CadAnnotation& a, const Viewport* vp, double drawingModelUnitsPerPlottedInch,
    const std::vector<CadAnnotationScale>* scales = nullptr, int currentScaleIndex = -1) {
  return CadMtextScaledFrame(a, CadMtextDisplayFactor(a, vp, drawingModelUnitsPerPlottedInch, scales, currentScaleIndex));
}

/// Copy of \p fr with patternScale adjusted for annotative display (issue #622).
[[nodiscard]] inline CadFilledRegion FilledRegionForAnnotativeDraw(
    const CadFilledRegion& fr, const Viewport* vp, double drawingModelUnitsPerPlottedInch,
    const std::vector<CadAnnotationScale>* scales = nullptr, int currentScaleIndex = -1) {
  CadFilledRegion out = fr;
  if (!fr.annotative)
    return out;
  const double factor = AnnotativeDisplayScaleFactor(vp, drawingModelUnitsPerPlottedInch, scales, currentScaleIndex);
  if (factor > 0.0 && std::fabs(factor - 1.0) > 1.0e-6)
    out.patternScale = fr.patternScale * factor;
  return out;
}

/// Annotative block INSERT: viewport on a layout sheet, or model tab with a current annotation scale.
[[nodiscard]] inline CadBlockRef CadBlockRefForAnnotativeDisplay(
    const CadBlockRef& ref, const Viewport* vp, double drawingModelUnitsPerPlottedInch,
    const std::vector<CadAnnotationScale>* scales = nullptr, int currentScaleIndex = -1) {
  if (!ref.annotative)
    return ref;
  const double factor = AnnotativeDisplayScaleFactor(vp, drawingModelUnitsPerPlottedInch, scales, currentScaleIndex);
  if (factor <= 0.0 || std::fabs(factor - 1.0) < 1.0e-6)
    return ref;
  return CadBlockRefForAnnotativeViewport(ref, factor);
}

/// Block INSERT drawn through a layout viewport; annotative refs scale about the insertion point.
[[nodiscard]] inline CadBlockRef CadBlockRefForViewportDraw(const CadBlockRef& ref, const Viewport& vp,
                                                              double drawingModelUnitsPerPlottedInch) {
  return CadBlockRefForAnnotativeDisplay(ref, &vp, drawingModelUnitsPerPlottedInch, nullptr, -1);
}

/// Height on the sheet (paper inches) of \p a when it is plotted through \p vp.
/// Plain MTEXT is \c plottedHeightInches (REQ-050 constant plotted height). TEXT, dimensions, and
/// survey-label MTEXT convert model height through the viewport scale, matching the on-screen overlay.
[[nodiscard]] inline double AnnotationPlottedHeightThroughViewport(const CadAnnotation& a, const Viewport& vp,
                                                                  double drawingModelUnitsPerPlottedInch) {
  const double mup = MtextScaleThroughViewport(a, vp, drawingModelUnitsPerPlottedInch);
  const double s = vp.safeScale();
  if (s <= 0.0)
    return a.plottedHeightInches;
  return a.plottedHeightInches * mup / s;
}

/// Everything the layout-viewport TEXT/MTEXT overlay needs from one annotation: isolation skip,
/// the scale REQ-050 picks, and the font family the draw call must pass to SHX/TTF resolve.
/// The Qt viewport uses these fields rather than inlining the drawing scale or font resolution.
struct ViewportTextOverlayPlan {
  bool skipHidden = false;
  double modelUnitsPerPlottedInch = 50.0;
  std::string fontFamily;
};

[[nodiscard]] inline ViewportTextOverlayPlan PlanViewportTextOverlay(const CadAnnotation& a, bool entityHidden,
                                                                    const Viewport& vp,
                                                                    double drawingModelUnitsPerPlottedInch) {
  ViewportTextOverlayPlan p;
  p.skipHidden = entityHidden;
  p.modelUnitsPerPlottedInch = MtextScaleThroughViewport(a, vp, drawingModelUnitsPerPlottedInch);
  p.fontFamily = a.fontFamily;
  return p;
}

// Per-viewport layer freeze (REQ-028): toggle and query frozen layers for a viewport.
inline void ToggleFrozenLayerInViewport(Viewport& vp, const std::string& layerName) {
  for (size_t i = 0; i < vp.frozenLayers.size(); ++i) {
    if (CadBlockEqCi(vp.frozenLayers[i], layerName)) {
      vp.frozenLayers.erase(vp.frozenLayers.begin() + static_cast<std::ptrdiff_t>(i));
      return;
    }
  }
  vp.frozenLayers.push_back(layerName);
}

inline bool IsLayerFrozenInViewport(const Viewport& vp, const std::string& layerName) {
  for (const auto& fl : vp.frozenLayers) {
    if (CadBlockEqCi(fl, layerName))
      return true;
  }
  return false;
}

// VPFREEZE / VPTHAW (REQ-046): freeze (ensure present) or thaw (ensure absent) a layer in a viewport.
// Unlike ToggleFrozenLayerInViewport these are idempotent — freezing an already-frozen layer is a no-op.
inline void FreezeLayerInViewport(Viewport& vp, const std::string& layerName) {
  if (!IsLayerFrozenInViewport(vp, layerName))
    vp.frozenLayers.push_back(layerName);
}

inline void ThawLayerInViewport(Viewport& vp, const std::string& layerName) {
  for (size_t i = 0; i < vp.frozenLayers.size(); ++i) {
    if (CadBlockEqCi(vp.frozenLayers[i], layerName)) {
      vp.frozenLayers.erase(vp.frozenLayers.begin() + static_cast<std::ptrdiff_t>(i));
      return;
    }
  }
}

// Per-viewport layer COLOR override (REQ-046): set/replace, clear, and query a layer's override color
// (CadLayerRow::color encoding) within a viewport. Query returns nullptr when the layer has no override.
inline void SetViewportLayerColor(Viewport& vp, const std::string& layerName, const std::string& colorStorage) {
  for (size_t i = 0; i < vp.vpColorLayers.size(); ++i) {
    if (CadBlockEqCi(vp.vpColorLayers[i], layerName)) {
      vp.vpColorValues[i] = colorStorage;
      return;
    }
  }
  vp.vpColorLayers.push_back(layerName);
  vp.vpColorValues.push_back(colorStorage);
}

inline void ClearViewportLayerColor(Viewport& vp, const std::string& layerName) {
  for (size_t i = 0; i < vp.vpColorLayers.size(); ++i) {
    if (CadBlockEqCi(vp.vpColorLayers[i], layerName)) {
      vp.vpColorLayers.erase(vp.vpColorLayers.begin() + static_cast<std::ptrdiff_t>(i));
      vp.vpColorValues.erase(vp.vpColorValues.begin() + static_cast<std::ptrdiff_t>(i));
      return;
    }
  }
}

inline const std::string* ViewportLayerColorOverride(const Viewport& vp, const std::string& layerName) {
  for (size_t i = 0; i < vp.vpColorLayers.size() && i < vp.vpColorValues.size(); ++i)
    if (CadBlockEqCi(vp.vpColorLayers[i], layerName))
      return &vp.vpColorValues[i];
  return nullptr;
}

// A named page setup (paper size + orientation + plot settings) the user can apply to layouts via the
// Page Setup Manager. Plot device is fixed to GoSurvey's PDF output for now (real plotting = Inc 4).
struct PageSetup {
  std::string name = "Standard";
  int   presetIdx = kDefaultPaperPresetIdx;  // index into kPaperSizePresets, or -1 = custom
  double portraitWidthIn = kPaperSizePresets[kDefaultPaperPresetIdx].widthIn;
  double portraitHeightIn = kPaperSizePresets[kDefaultPaperPresetIdx].heightIn;
  bool  landscape = true;
  bool  fitToPaper = false;
  double scaleModelPerPaperIn = 1.0;  // plot ratio N for "1 : N" (when not fit-to-paper); name kept for persistence (REQ-445)
  int   plotArea = 0;                // 0 = Layout (only option for now)
  double offsetXIn = 0.0;
  double offsetYIn = 0.0;
  bool  centerPlot = false;
  /// Optional path to an existing CTB or STB file. Empty preserves current plot appearance.
  std::string plotStyleTablePath;
};

/// Raster image attachment shared by model-space surface drapes (REQ-511) and paper-space underlays
/// (REQ-457 / issue #1010). Stored by file path (REQ-173); the pixel size is recorded at attach time.
/// PaperLayout::paperImages uses paper inches. AppCommandState::cadRasterImages uses drawing units.
struct CadRasterImage {
  std::uint64_t id = 0;                       ///< stable drawing id when used in model space
  std::uint64_t surfaceId = 0;                 ///< nonzero when draped on a TIN
  std::string layer = "0";                    ///< model-space layer (REQ-511)
  std::string path;                          ///< file path as attached
  double insX = 0.0, insY = 0.0;              ///< insertion point (lower-left corner), paper inches
  double width = 0.0, height = 0.0;           ///< size on the sheet, paper inches
  double rotationRad = 0.0;                   ///< CCW from +X
  int pixelW = 0, pixelH = 0;                ///< pixel size of the image file
};

struct PaperLayout {
  std::string name = "Layout1";
  /// Optional path to an existing CTB or STB file; empty means current plot appearance (REQ-485).
  std::string plotStyleTablePath;
  // Portrait dimensions in inches (width <= height); orientation chooses how they map to the sheet.
  double portraitWidthIn = kPaperSizePresets[kDefaultPaperPresetIdx].widthIn;
  double portraitHeightIn = kPaperSizePresets[kDefaultPaperPresetIdx].heightIn;
  bool landscape = true;
  int presetIdx = kDefaultPaperPresetIdx;  // index into kPaperSizePresets, or -1 = custom
  std::vector<Viewport> viewports;         // REQ-027

  // Native paper-space geometry (REQ-037, ADR-009): entities that live on this sheet, in PAPER INCHES
  // (sheet origin at 0,0), separate from model space and from viewport content. Owned by this layout.
  //   paperLines: flat (x0,y0,z0, x1,y1,z1) per segment, z = 0 on the sheet; paperLineAttrs is parallel.
  //   paperTexts: CadAnnotation with insX/insY in paper inches (kind Text/Mtext); paperTextAttrs parallel.
  std::vector<double>            paperLines;
  std::vector<EntityAttributes> paperLineAttrs;
  std::vector<CadAnnotation>    paperTexts;
  std::vector<EntityAttributes> paperTextAttrs;
  // Full primitive store (REQ-038, ADR-013): mirrors the model arrays exactly so clipboard paste can route
  // model↔paper. Coordinates are paper inches. Each vector is parallel to its *Attrs vector.
  std::vector<double>            paperCircles;     ///< flat cx,cy,r triples
  std::vector<EntityAttributes> paperCircleAttrs;
  std::vector<CadArc>           paperArcs;
  std::vector<EntityAttributes> paperArcAttrs;
  std::vector<CadEllipse>       paperEllipses;
  std::vector<EntityAttributes> paperEllAttrs;
  /// REQ-457 / issue #1010: sheet raster IMAGE underlays; paperImageAttrs is parallel.
  std::vector<CadRasterImage>   paperImages;
  std::vector<EntityAttributes> paperImageAttrs;
  std::vector<int>              paperPolyOffsets;  ///< vertex-offset table (starts with 0); empty = no polylines
  std::vector<double>            paperPolyVerts;    ///< flat x,y,z triples
  std::vector<double>            paperPolyVertsBulge;  ///< REQ-456 PEDIT Fit: one bulge per vertex, like model
  std::vector<uint8_t>          paperPolyClosed;
  std::vector<EntityAttributes> paperPolyAttrs;
  std::vector<CadFilledRegion>  paperFilledRegions;     ///< Solid fills on the sheet, paper inches (REQ-038 addendum)
  std::vector<EntityAttributes> paperFilledRegionAttrs;
  std::vector<CadBlockRef>      paperBlockRefs;
  std::vector<EntityAttributes> paperBlockRefAttrs;
  /// Multileaders on the sheet, in paper inches (path + label as one object, like model space; issue #768).
  std::vector<CadMultileader>   paperMultileaders;
  std::vector<EntityAttributes> paperMultileaderAttrs;
  /// First-class tables on the sheet (REQ-148), in paper inches like model-space tables are in model units.
  std::vector<CadTable>         paperTables;
  std::vector<EntityAttributes> paperTableAttrs;
  std::vector<CadSpline>        paperSplines;  ///< REQ-456 / issue #1019
  std::vector<EntityAttributes> paperSplineAttrs;
  std::vector<CadPoint>         paperPoints;   ///< REQ-456 / issue #1019
  std::vector<EntityAttributes> paperPointAttrs;
  // Current page-setup plot fields (the layout's own setup). Paper size/orientation above are part of it.
  std::string pageSetupName;               // name of the applied named setup, or "" = <None>
  bool  fitToPaper = false;
  double scaleModelPerPaperIn = 1.0;
  int   plotArea = 0;
  double offsetXIn = 0.0;
  double offsetYIn = 0.0;
  bool  centerPlot = false;
  // Saved paper-space view for this layout (so each layout keeps its own pan/zoom; fit to sheet on first entry).
  double viewPanX = 0.0;
  double viewPanY = 0.0;
  float  viewZoom = 1.f;
  bool   viewInit = false;

  double sheetWidthIn() const { return landscape ? portraitHeightIn : portraitWidthIn; }
  double sheetHeightIn() const { return landscape ? portraitWidthIn : portraitHeightIn; }
};

/// A text a block insert shows (issue #1732), the attributes it is drawn with, and its insert's index.
struct CadBlockShownText {
  CadAnnotation text;
  EntityAttributes attr;
  int ref = -1;
  std::string insertLayer;  ///< The insert's own layer: frozen, it hides the whole block.
  bool behind = false;  ///< On a sheet: laid flat from behind (\ref CadAnnotationFlattenShown).
};

/// The texts the block inserts \p refs show in the model view or, with \p vp, through a sheet viewport.
[[nodiscard]] inline std::vector<CadBlockShownText> CadBlockShownTexts(
    const std::vector<CadBlockDefinition>& defs, const std::vector<CadBlockRef>& refs,
    const std::vector<EntityAttributes>& refAttrs, const Viewport* vp, float drawingModelUnitsPerPlottedInch,
    const std::vector<CadAnnotationScale>* scales, int currentScaleIndex) {
  std::vector<CadBlockShownText> out;
  if (refs.empty())
    return out;
  const std::vector<bool> hasText = CadBlocksWithText(defs);
  std::vector<CadAnnotation> texts;
  std::vector<EntityAttributes> attrs;
  for (size_t i = 0; i < refs.size(); ++i) {
    const CadBlockRef& ref = refs[i];
    const int di = CadBlockFindDef(defs, ref.defName);
    if (di < 0 || !hasText[static_cast<size_t>(di)] ||
        !CadAnnotativeVisibleAtActiveScale(ref.annotative, ref.annotativeVisibleScaleNames, scales, currentScaleIndex, vp,
                                           drawingModelUnitsPerPlottedInch))
      continue;
    const EntityAttributes insert = i < refAttrs.size() ? refAttrs[i] : EntityAttributes{};
    texts.clear();
    attrs.clear();
    CadBlockCollectWorldAnnotations(
        defs, CadBlockRefForAnnotativeDisplay(ref, vp, drawingModelUnitsPerPlottedInch, scales, currentScaleIndex), &texts,
        insert, &attrs);
    for (size_t k = 0; k < texts.size(); ++k)
      out.push_back({std::move(texts[k]), std::move(attrs[k]), static_cast<int>(i), insert.layer});
  }
  return out;
}

/// The texts the block inserts of sheet \p L show, as sheet texts: in plotted inches, a TEXT by its top-left,
/// laid flat. A block's content is in drawing units, one to a sheet inch.
[[nodiscard]] inline std::vector<CadBlockShownText> CadBlockSheetTexts(const std::vector<CadBlockDefinition>& defs,
                                                                       const PaperLayout& L,
                                                                       float drawingModelUnitsPerPlottedInch) {
  std::vector<CadBlockShownText> out;
  const std::vector<bool> hasText = CadBlocksWithText(defs);
  std::vector<CadAnnotation> texts;
  std::vector<EntityAttributes> attrs;
  for (size_t i = 0; i < L.paperBlockRefs.size(); ++i) {
    const int di = CadBlockFindDef(defs, L.paperBlockRefs[i].defName);
    if (di < 0 || !hasText[static_cast<size_t>(di)])
      continue;
    const EntityAttributes insert = i < L.paperBlockRefAttrs.size() ? L.paperBlockRefAttrs[i] : EntityAttributes{};
    texts.clear();
    attrs.clear();
    CadBlockCollectWorldAnnotations(defs, L.paperBlockRefs[i], &texts, insert, &attrs);
    for (size_t k = 0; k < texts.size(); ++k) {
      CadAnnotation& t = texts[k];
      const bool behind = CadAnnotationFlattenShown(t);
      t.plottedHeightInches = CadAnnotationHeightWorld(t, drawingModelUnitsPerPlottedInch);
      CadPaperTextBaselineShift(t, t.plottedHeightInches, !behind);
      out.push_back({std::move(t), std::move(attrs[k]), static_cast<int>(i), insert.layer, behind});
    }
  }
  return out;
}

// Object snapping for native paper-space geometry (REQ-037, paper-only). Returns the nearest snap point —
// a paper line's endpoint or midpoint, or a text insertion point — within \p tolIn of (px,py), all in paper
// inches. False (and outputs untouched) when nothing is in range. Pure + header-only so it is unit-testable.
inline bool SnapPaperInchPoint(const PaperLayout& L, double px, double py, double tolIn, double* outX, double* outY) {
  double best2 = tolIn * tolIn;
  bool found = false;
  auto consider = [&](double x, double y) {
    const double dx = px - x, dy = py - y;
    const double d2 = dx * dx + dy * dy;
    if (d2 <= best2) {
      best2 = d2;
      *outX = x;
      *outY = y;
      found = true;
    }
  };
  for (size_t i = 0; i + 5 < L.paperLines.size(); i += 6) {
    consider(L.paperLines[i], L.paperLines[i + 1]);                                      // endpoint 1
    consider(L.paperLines[i + 3], L.paperLines[i + 4]);                                  // endpoint 2
    consider((L.paperLines[i] + L.paperLines[i + 3]) * 0.5,
             (L.paperLines[i + 1] + L.paperLines[i + 4]) * 0.5);                        // midpoint
  }
  for (const CadAnnotation& a : L.paperTexts)
    consider(a.insX, a.insY);  // text insertion point
  for (size_t i = 0; i + 2 < L.paperCircles.size(); i += 3) {
    const double cx = L.paperCircles[i], cy = L.paperCircles[i + 1], r = L.paperCircles[i + 2];
    consider(cx, cy);                                            // center
    consider(cx + r, cy); consider(cx - r, cy);                 // east / west quadrants
    consider(cx, cy + r); consider(cx, cy - r);                 // north / south quadrants
  }
  for (const CadArc& a : L.paperArcs) {
    consider(a.cx, a.cy);                                                       // center
    consider(a.cx + a.r * std::cos(a.startRad), a.cy + a.r * std::sin(a.startRad));               // start
    consider(a.cx + a.r * std::cos(a.startRad + a.sweepRad), a.cy + a.r * std::sin(a.startRad + a.sweepRad)); // end
  }
  for (const CadEllipse& e : L.paperEllipses)
    consider(e.cx, e.cy);  // ellipse center
  for (size_t v = 0; v + 2 < L.paperPolyVerts.size(); v += 3)
    consider(L.paperPolyVerts[v], L.paperPolyVerts[v + 1]);  // polyline vertices
  for (const CadBlockRef& br : L.paperBlockRefs)
    consider(br.xf.x, br.xf.y);
  for (const CadMultileader& ml : L.paperMultileaders) {
    if (ml.pathXyz.size() >= 3) {
      consider(ml.pathXyz[0], ml.pathXyz[1]);                                      // arrow tip
      consider(ml.pathXyz[ml.pathXyz.size() - 3], ml.pathXyz[ml.pathXyz.size() - 2]);  // landing
    }
    for (const std::vector<double>& branch : ml.extraLeaderPaths)
      if (branch.size() >= 3)
        consider(branch[0], branch[1]);                                            // extra arrow tip
  }
  for (const CadTable& tb : L.paperTables)
    for (int c = 0; c < 4; ++c) {
      double x = 0.0, y = 0.0;
      CadTableWorldCorner(tb, c, &x, &y);
      consider(x, y);                                                              // table corners
    }
  for (const CadSpline& sp : L.paperSplines) {
    if (!sp.ctrl.empty())
      consider(sp.ctrl.front().x, sp.ctrl.front().y);
    if (sp.ctrl.size() > 1)
      consider(sp.ctrl.back().x, sp.ctrl.back().y);
  }
  for (const CadPoint& p : L.paperPoints)
    consider(p.x, p.y);
  return found;
}

// Paper-text bounds in paper inches (REQ-039). The renderer treats the insertion point as the TOP-LEFT
// (matching model AddText): the glyphs occupy [insY - h, insY] in paper Y and [insX, insX + w] in X.
// Earlier code anchored the bounds above the text (insertion-as-bottom-left), so click-picking text was off by
// ~one line height (TASK-012 debt); anchor downward to match the glyphs.
//
// The rule itself is \ref CadTextAnnotationBounds — ONE definition shared with model space, which is what
// REQ-039's "the exact UX they use in model space" asks for. This function had its own copy, and it differed
// in three ways that all reached the user (TASK-198):
//
//   * it ignored the BOX an MTEXT or a Table actually occupies — the rectangle the user dragged, and the one
//     the renderer wraps, anchors and clips to — and substituted a one-line guess sitting at the insertion
//     point, so a sheet MTEXT was picked nowhere near where it is drawn;
//   * it ignored `rotationRad`, so a rotated string's box stayed axis-aligned around where the string would
//     have been unrotated;
//   * it measured width by `text.size()`, a BYTE count, so any accented or CJK string got a box two to four
//     times too wide.
//
// Height only ever comes from `plottedHeightInches` here: paper inches ARE plotted inches (ADR-025 (g)), so
// unlike model space there is no drawing scale to divide by.
inline void PaperTextBoundsIn(const CadAnnotation& a, double* x0, double* y0, double* x1, double* y1) {
  CadTextAnnotationBounds(a, std::max(0.01, a.plottedHeightInches), x0, y0, x1, y1, /*textBaseline=*/false);
}

// SelectPaperEntitiesInBox is in paperspace/PaperEntityStore.hpp (issue #1700 phase 6).
