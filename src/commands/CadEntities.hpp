#pragma once

#include <GoSurvey/Document/Appearance.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <iterator>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <GoSurvey/Document/AppearanceComponent.hpp>
#include <GoSurvey/Survey/AlignmentStyleData.hpp>
#include "GoSurvey/PointCloud/OctreeIndex.hpp"
#include "GoSurvey/PointCloud/Placement.hpp"
#include "GoSurvey/PointCloud/ScanView.hpp"
#include <GoSurvey/Geometry/spline.hpp>
#include <GoSurvey/Math/ucs.hpp>
#include <GoSurvey/Terrain/gradingdefaults.hpp>

/// A SPLINE entity (REQ-443 / issue #803): a 3D NURBS curve - see util/spline.hpp. Kept as the
/// util type itself, with no wrapper, because it already is the whole entity (points, knots,
/// weights, fit points); layer/colour live in the parallel `cadSplineAttrs`.
using CadSpline = spline::Spline;

/// How closely a spline is sampled for hit-testing and extents (feet): far below the pick aperture
/// and REQ-101 ("the chord never strays 0.002 ft from the curve"), yet coarse enough to be cheap
/// per hover. The renderer samples finer.
inline constexpr double kSplineSampleTolerance = 0.002;

/// A CAD POINT entity (REQ-456 / issue #1019): a location drawn with PDMODE/PDSIZE. Distinct from
/// a survey point (identity + description) and from a Position Marker (geolocation label).
struct CadPoint {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
};

/// AutoCAD PDSIZE: positive = drawing units; negative = percent of view height; 0 = 5% of view.
[[nodiscard]] inline double CadPointMarkerSize(double pdSize, double viewHeight) {
  assert(std::isfinite(pdSize));
  assert(std::isfinite(viewHeight));
  if (pdSize > 0.0)
    return pdSize;
  const double h = viewHeight > 1e-12 ? viewHeight : 1.0;
  if (pdSize < 0.0)
    return h * (-pdSize) / 100.0;
  return h * 0.05;
}

/// One stroke of a POINT marker (x0,y0,z0) → (x1,y1,z1).
struct CadPointStroke {
  double x0 = 0.0;
  double y0 = 0.0;
  double z0 = 0.0;
  double x1 = 0.0;
  double y1 = 0.0;
  double z1 = 0.0;
};

/// PDMODE: 0 dot, 1 none, 2 plus, 3 X, 4 tick; +32 circle, +64 square (96 = both).
/// \p dotHalfSize, when given, is the half-size of the PDMODE 0 dot. The GL viewport passes 0: zero-length strokes,
/// which its line shader draws as one whole pixel at every zoom, as AutoCAD draws the dot. Without it the dot
/// scales with \p halfSize, as a plot draws it.
inline void CadPointDisplayStrokes(const CadPoint& p, int pdMode, double halfSize,
                                   std::vector<CadPointStroke>* out, std::optional<double> dotHalfSize = std::nullopt) {
  assert(out != nullptr);
  assert(std::isfinite(halfSize));
  out->clear();
  if (!(halfSize > 0.0) || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
    return;
  const int shape = pdMode & 7;
  const int surround = pdMode & 96;
  auto stroke = [&](double x0, double y0, double x1, double y1) {
    out->push_back(CadPointStroke{x0, y0, p.z, x1, y1, p.z});
  };
  if (shape == 0) {
    const double d = dotHalfSize.value_or(halfSize * 0.15);
    stroke(p.x - d, p.y, p.x + d, p.y);
    stroke(p.x, p.y - d, p.x, p.y + d);
  } else if (shape == 2) {
    stroke(p.x - halfSize, p.y, p.x + halfSize, p.y);
    stroke(p.x, p.y - halfSize, p.x, p.y + halfSize);
  } else if (shape == 3) {
    stroke(p.x - halfSize, p.y - halfSize, p.x + halfSize, p.y + halfSize);
    stroke(p.x - halfSize, p.y + halfSize, p.x + halfSize, p.y - halfSize);
  } else if (shape == 4) {
    stroke(p.x, p.y, p.x, p.y + halfSize);
  }
  if (surround == 32 || surround == 96) {
    constexpr int kSeg = 16;
    constexpr double kTwoPi = 6.28318530717958647692;
    double px = p.x + halfSize;
    double py = p.y;
    for (int i = 1; i <= kSeg; ++i) {
      const double a = kTwoPi * static_cast<double>(i) / static_cast<double>(kSeg);
      const double nx = p.x + halfSize * std::cos(a);
      const double ny = p.y + halfSize * std::sin(a);
      stroke(px, py, nx, ny);
      px = nx;
      py = ny;
    }
  }
  if (surround == 64 || surround == 96) {
    stroke(p.x - halfSize, p.y - halfSize, p.x + halfSize, p.y - halfSize);
    stroke(p.x + halfSize, p.y - halfSize, p.x + halfSize, p.y + halfSize);
    stroke(p.x + halfSize, p.y + halfSize, p.x - halfSize, p.y + halfSize);
    stroke(p.x - halfSize, p.y + halfSize, p.x - halfSize, p.y - halfSize);
  }
}

/// How the model viewport draws (REQ-064 / ADR-026 (e)).
///
/// Depth testing was left OFF by ADR-025 ASSUMPTION-1 precisely until a visual-style requirement
/// existed, because enabling it silently would have changed how every existing drawing looks the
/// moment the view tilted. This enum is that requirement arriving: **Wireframe2D keeps depth
/// testing off and is bit-for-bit the pre-REQ-064 renderer**, and only the other styles turn it on.
enum class VisualStyle : std::uint8_t {
  Wireframe2D = 0,  ///< Default. Every edge visible; draw order decides. AutoCAD's "2D Wireframe".
  Hidden = 1,       ///< Wireframe plus depth testing: near geometry occludes far.
  Shaded = 2,       ///< Filled surfaces with diffuse headlight shading, edges still drawn.
};

/// Canonical name, for the command line, the ribbon and `internal document payload`.
[[nodiscard]] inline const char* VisualStyleName(VisualStyle s) {
  switch (s) {
  case VisualStyle::Wireframe2D: return "2D Wireframe";
  case VisualStyle::Hidden:      return "Hidden";
  case VisualStyle::Shaded:      return "Shaded";
  }
  return "2D Wireframe";
}

/// Parse a user-typed style name. Case-insensitive, tolerant of the spellings someone actually
/// types (`2D`, `wireframe`, `h`, `shaded`, and the raw enum ordinals `0`/`1`/`2`).
///
/// Lives here, in the dependency-free header, rather than beside the command: it is the one piece of
/// this feature that is pure logic with a real bug class — a mistyped alias silently accepting the
/// wrong style — and here it is reachable by the test target. Returns false and leaves \p out
/// untouched on anything unrecognised, so a bad command cannot change the view (REQ-201).
[[nodiscard]] inline bool VisualStyleFromName(const std::string& raw, VisualStyle* out) {
  if (!out)
    return false;
  std::string v;
  v.reserve(raw.size());
  for (char c : raw) {
    if (c == ' ' || c == '\t')
      continue;  // "2d wireframe" and "2dwireframe" are the same request
    v.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c));
  }
  if (v == "2d" || v == "2dwireframe" || v == "wireframe" || v == "w" || v == "0")
    *out = VisualStyle::Wireframe2D;
  else if (v == "hidden" || v == "h" || v == "1")
    *out = VisualStyle::Hidden;
  else if (v == "shaded" || v == "s" || v == "2")
    *out = VisualStyle::Shaded;
  else
    return false;
  return true;
}

// Pure CAD entity value types, dependency-free so both the model-space command layer
// (CadCommands.hpp) and the paper-space data model (PaperSpace.hpp) can reuse them
// without a circular include (ADR-009). Behaviour/free functions live in CadCommands.hpp.

/// \ref EntityAttributes::lineweightMm of an object in a block that takes the insert's weight (DXF 370 = -2).
/// Outside a block it reads as ByLayer, like any negative weight.
inline constexpr float kLineweightByBlockMm = -2.f;

/// Display / CAD metadata stored per entity (parallel index to line segments or circles).
struct EntityAttributes {
  /// Stable per-drawing identity (REQ-076 / ADR-027). Assigned from \ref AppCommandState::nextEntityId
  /// by \ref EnsureEntityIds, persisted in `internal document payload`, and **never reused within a drawing** — so a
  /// reference to a deleted entity resolves to nothing rather than to whatever took its array slot.
  ///
  /// **0 means unassigned**, which is a transient state between an entity's creation and the next
  /// sweep. Cross-object references store this id, never an array index (architecture §11.9): the
  /// entity arrays compact on erase, so an index is not a name.
  std::uint64_t id = 0;
  std::string layer = "0";
  std::string color = "ByLayer";
  /// Named STB plot style. New GoSurvey entities use Normal; imported ByLayer assignments defer to the layer.
  std::string plotStyleName = "Normal";
  /// "ByLayer", "ByBlock", or a linetype table name such as "Continuous" / "DASHED" / "CENTER".
  std::string linetype = "ByLayer";
  /// Millimetres on paper; \c -1.f means ByLayer (DXF 370 = -1), \ref kLineweightByBlockMm ByBlock.
  float lineweightMm = -1.f;
  /// 0 = opaque, 1 = fully transparent; \c -1.f means ByLayer.
  float transparency = -1.f;
  /// The surface this entity is DRAPED ON and follows, by that surface stable id (ADR-069 (c),
  /// GitHub #150). **0 means not linked**, the default, and what a baked drape leaves behind.
  ///
  /// An id, never a name (a name can be changed) and never an array index (`cadSurfaces` compacts
  /// on erase, so an index is not a name -- architecture section 11.9). It resolves through
  /// `FindSurfaceIndexById`, which answers -1 for a surface that is gone, so an erased surface
  /// leaves the geometry exactly where it is rather than moving or deleting it (ADR-069 (e)).
  std::uint64_t drapedOnSurfaceId = 0;
  /// When true, shaded mesh/solid drawing uses \ref materialDiffuseR/G/B (REQ-372 import).
  bool materialDiffuseOverride = false;
  float materialDiffuseR = 0.f;
  float materialDiffuseG = 0.f;
  float materialDiffuseB = 0.f;
  /// AutoCAD MATERIAL name when known from DWG import (REQ-372 inc 3); empty if synthesized on export.
  std::string materialName;
  /// Field-to-Finish provenance key (issue #1860). Empty means ordinary drafted geometry.
  /// Non-empty means this entity is generated and managed live from survey point codes
  /// (e.g. "EP:1#1" for a polyline or "SYM:104:MH" for a block INSERT) and is locked
  /// against direct geometry edits until detached (F2FDETACH).
  std::string fieldToFinishKey;
};

/// A named text style (REQ-044 / ADR-020): reusable font + size + slant + weight applied to TEXT/MTEXT.
/// Color is intentionally NOT a style property — it stays a layer/object property (AutoCAD-faithful).
/// The drawing owns a \c std::vector<TextStyle>; each \ref CadAnnotation references one by \c styleName
/// with per-property override flags (bake-on-write resolution — see TextStyle.hpp).
struct TextStyle {
  std::string name;            ///< Unique within the drawing; "Standard" always exists and is not deletable.
  std::string fontFamily;  ///< "" = app default (`romans.shx`); TrueType family or SHX file name.
  double heightInches = 0.125; ///< Plotted text height in inches (model height = this × drawing scale).
  double widthFactor = 1.0;     ///< STYLE width factor (1 = normal); retained in drawing data embedded in DWG.
  double obliqueDeg = 0.0;      ///< Slant angle in degrees (>0 shears glyph tops to the right).
  bool bold = false;
  bool italic = false;
  /// Remaining Text Style settings (annotative, upside down, backwards, vertical, big font, ...), keyed by name.
  std::map<std::string, std::string> props;
};

/// One band of a surface analysis range table (REQ-072 / ADR-036 (g)).
///
/// Only the TOP of each band is stored. The bottom is the band below it, and the lowest band has no
/// bottom at all — which is not a saving but the rule: `util/surfaceanalysis`'s \c AssignBand reads
/// exactly this list, and storing both ends would let a table exist whose bands overlap or leave a
/// gap, i.e. a value with two colours or none. Bands must be in **strictly ascending** order.
struct SurfaceBand {
  /// The top of the band: **feet** when the mode is Elevation, **percent grade** when it is Slope.
  /// `double` for the same reason the contour intervals below are — a band edge is a parameter the
  /// legend prints, not a coordinate, so architecture §11.8's float-storage rule does not reach it.
  double upperBound = 0.0;
  /// "ByLayer", a `#RRGGBB` literal, or a named preset — \ref EntityAttributes::color's encoding,
  /// the same one \ref SurfaceComponentStyle uses, so a band colour is picked with the same control.
  std::string color = "ByLayer";

  bool operator==(const SurfaceBand& o) const {
    return upperBound == o.upperBound && color == o.color;
  }
  bool operator!=(const SurfaceBand& o) const { return !(*this == o); }
};

/// Which quantity a surface's triangles are coloured by (REQ-072).
///
/// \c None is the default and is what REQ-072's "turning banding off restores the style's plain
/// display unchanged" means: the plain display is the state a style STARTS in, not one it has to be
/// returned to, so a drawing that never opens the Analysis tab cannot be affected by it.
enum class SurfaceAnalysisMode { None = 0, Elevation = 1, Slope = 2, Direction = 3, SlopeAngle = 4 };

/// A named surface style (REQ-070 / ADR-036 (d)): how a surface is *drawn*, never what it is made of.
///
/// The drawing owns a \c std::vector<SurfaceStyle> and each \ref CadSurface references one by
/// \c styleName, so editing a style changes every surface using it — which is REQ-070's stated point,
/// and the reason a per-surface copy was declined (ADR-036 alternative (1)). "Standard" always exists
/// and is not deletable, exactly as \ref TextStyle's does; a name that no longer resolves falls back
/// to it rather than failing to draw.
///
/// **Resolution is on read, not bake-on-write** — the opposite of the choice ADR-020 made for text,
/// and deliberately (ADR-036 (d)): a text style is baked because ~12 render sites read the baked
/// value, whereas a surface style is read at exactly one place, the display-geometry generator.
/// Baking would put a stale copy on the surface and would defeat REQ-070's central constraint, that
/// changing a style property must not re-triangulate.
struct SurfaceStyle {
  std::string name;  ///< Unique within the drawing.

  SurfaceComponentStyle triangles;
  SurfaceComponentStyle border;
  SurfaceComponentStyle majorContour;
  SurfaceComponentStyle minorContour;
  SurfaceComponentStyle points;

  /// Contour intervals in feet. **double, not float**: these are multiplied by a step count to
  /// produce each contour's elevation, so a 0.1 ft interval stored as `float` would put every level
  /// slightly off the round number it is labelled with. They are a parameter, not a coordinate, so
  /// architecture §11.8's float-storage rule does not reach them.
  ///
  /// The major interval must be a whole multiple of the minor one — REQ-070 makes rejecting anything
  /// else an acceptance condition, because a major contour drawn at a level that is not also a minor
  /// level is a mis-labelled contour. \c SurfaceStyles::IntervalsCompatible is that rule.
  double minorIntervalFt = 2.0;
  double majorIntervalFt = 10.0;
  std::vector<double> userContourFt;
  int contourSmoothPasses = 0;       ///< Chaikin 0–5 (REQ-138).
  double contourLabelSpacingFt = 0.0;  ///< 0 = off.

  /// REQ-072 analysis. All four default to "off", so a style that never visits the Analysis tab —
  /// and every style in every drawing written before REQ-072 existed — displays exactly as it did.
  SurfaceAnalysisMode analysisMode = SurfaceAnalysisMode::None;

  /// The range table the triangles are coloured by. Its units follow \ref analysisMode: feet for
  /// Elevation, percent grade for Slope. Strictly ascending; \c AssignBand depends on it.
  ///
  /// **One table, whose meaning the mode sets** — rather than one table per mode. A surface is banded
  /// by elevation or by slope, never both at once (the triangle has one colour, ASSUMPTION-1), so a
  /// second table could only ever be the one not being displayed, and the legend would have to guess
  /// which of the two it was showing.
  std::vector<SurfaceBand> bands;

  /// REQ-072's slope arrows, independent of \ref analysisMode: a surveyor reads fall direction on an
  /// unbanded surface as often as on a banded one, and the requirement lists them as separate
  /// toggles.
  bool slopeArrowsOn = false;

  /// The arrows' own colour ramp, in **percent grade** — the same \ref SurfaceBand type and the same
  /// \c AssignBand rule, so an arrow's colour is decided exactly as a band's is. Separate from
  /// \ref bands because arrows are always graded by SLOPE, while \ref bands may be showing elevation.
  /// Empty means every arrow takes the surface's own colour.
  std::vector<SurfaceBand> arrowBands;

  bool operator==(const SurfaceStyle& o) const {
    return name == o.name && triangles == o.triangles && border == o.border &&
           majorContour == o.majorContour && minorContour == o.minorContour && points == o.points &&
           minorIntervalFt == o.minorIntervalFt && majorIntervalFt == o.majorIntervalFt &&
           userContourFt == o.userContourFt && contourSmoothPasses == o.contourSmoothPasses &&
           contourLabelSpacingFt == o.contourLabelSpacingFt &&
           analysisMode == o.analysisMode && bands == o.bands &&
           slopeArrowsOn == o.slopeArrowsOn && arrowBands == o.arrowBands;
  }
  bool operator!=(const SurfaceStyle& o) const { return !(*this == o); }
};

/// One drawable run of surface display geometry: a line buffer plus the appearance to draw it with
/// (REQ-070 / ADR-036 (h)).
///
/// **The vertices are BORROWED, never owned.** They point into
/// `AppCommandState::surfaceDisplayCache`, which is where the generated geometry actually lives, and
/// a 200,000-triangle surface's edge buffer is ~14 MB — copying it into a batch list would double
/// that on every rebuild for nothing. The batch list and the cache it points into are rebuilt
/// together in \c RefreshSurfaceDisplayGeometry and consumed in the same frame, so a batch never
/// outlives its buffer. **Nothing may hold one across a call to that function.**
struct SurfaceDisplayBatch {
  /// World-space x,y,z, six floats per segment — `GL_LINES` layout, the same one `surveyMarkers`
  /// and the old `surfaceEdges` parameter used. Never null in a batch that reaches the renderer.
  const std::vector<float>* verts = nullptr;
  float rgba[4] = {1.f, 1.f, 1.f, 1.f};
  /// Millimetres on paper, or \c -1.f for the renderer's default width. Millimetres and not pixels:
  /// the mm-to-device conversion depends on the framebuffer, which is the renderer's business and
  /// not the Domain's.
  float lineweightMm = -1.f;
};

/// One filled-triangle run of REQ-072 band geometry: a solid interior colour, no line width.
///
/// A sibling of \ref SurfaceDisplayBatch rather than a reuse of it: \c lineweightMm has no meaning
/// for a filled interior, and giving this struct its own shape keeps a caller from ever passing a
/// band buffer to the `GL_LINES` path or vice versa (TASK-086 §6 (3)).
struct SurfaceTriangleBatch {
  /// World-space x,y,z, nine floats per triangle — `GL_TRIANGLES` layout. Never null in a batch that
  /// reaches the renderer. **Borrowed**, exactly as \ref SurfaceDisplayBatch::verts is — see that
  /// struct's ownership note; the same rule and the same lifetime apply here.
  const std::vector<float>* verts = nullptr;
  float rgba[4] = {1.f, 1.f, 1.f, 1.f};
};

/// Everything drawn for the drawing's surfaces this frame (REQ-070 / ADR-036 (h)).
///
/// Replaces — rather than joins — the former flat `surfaceEdges` parameter on \c RenderScene. A
/// signature already 24 parameters long does not get four more for components that are always built
/// together and always consumed together.
struct CadSurfaceDisplayGeometry {
  /// REQ-072 band fills — drawn FIRST, before everything below, so the wireframe, contours, border
  /// and slope arrows all stay legible on top of the opaque interior rather than under it.
  std::vector<SurfaceTriangleBatch> bandTriangles;

  /// In draw order: triangles first, then contours, then the border, then REQ-072's slope arrows
  /// last — on top of the border, because an arrow that reads as buried under the outline it crosses
  /// is not a readable arrow.
  std::vector<SurfaceDisplayBatch> lines;

  [[nodiscard]] bool empty() const { return bandTriangles.empty() && lines.empty(); }
};

/// The Volume Dashboard's cut/fill map (REQ-073 amendment, TASK-095 §6 step 5) — a SEPARATE struct
/// from \ref CadSurfaceDisplayGeometry rather than a field added to it, because this is not a
/// per-surface style artefact: it is one dashboard's comparison between exactly two surfaces, and
/// bundling it into the per-surface cache would conflate two different staleness keys (a surface's
/// own style vs. a dashboard's own picked pair).
///
/// Two batches, both `GL_TRIANGLES`, both borrowed from `AppCommandState::VolumeDashboardState`
/// exactly as \ref SurfaceTriangleBatch borrows from the surface display cache — never held across a
/// frame boundary.
struct VolumeMapDisplayGeometry {
  SurfaceTriangleBatch cut;   ///< Empty `verts` when there is nothing to show (REQ-073's "nothing
                              ///< outside the common area" — the same rule, applied to "no cut here").
  SurfaceTriangleBatch fill;

  [[nodiscard]] bool empty() const {
    return (!cut.verts || cut.verts->empty()) && (!fill.verts || fill.verts->empty());
  }
};

/// What ties a line label (issue #1816) to its line. RefreshLineLabels rewrites the label's text and
/// position from the line whenever the drawing changes, and erases the label with the line.
struct CadLineLabelLink {
  std::uint64_t lineId = 0;   ///< Stable id of the LINE or polyline; 0 = not a line label.
  std::uint64_t groupId = 0;  ///< Shared logical label id tying the two parts of an "over" style together.
  int segment = 0;            ///< Polyline segment (0 for a LINE).
  double param = 0.5;         ///< Where along the segment, 0..1.
  std::uint8_t style = 0;     ///< LineLabelStyle, 1-12.
  /// 0 = the label, or the top line of an "over" style; 1 = the bottom line of an "over" style, a
  /// second MTEXT under the line.
  std::uint8_t part = 0;
  /// The polyline's vertex count when last placed (0 for a LINE): a change means vertices were added
  /// or removed, and the segment is found again near the label.
  int vertexCount = 0;
  /// The insertion the label was last given. Any other insertion means it was moved, and its new place
  /// along the line is kept.
  bool placed = false;
  double placedX = 0.0, placedY = 0.0;

  [[nodiscard]] bool operator==(const CadLineLabelLink& o) const {
    return lineId == o.lineId && groupId == o.groupId && segment == o.segment && param == o.param &&
           style == o.style && part == o.part && vertexCount == o.vertexCount && placed == o.placed &&
           placedX == o.placedX && placedY == o.placedY;
  }
  [[nodiscard]] bool operator!=(const CadLineLabelLink& o) const { return !(*this == o); }
};

/// What one dimension sets for itself instead of taking it from its style: AutoCAD's dimension style overrides
/// (the "DSTYLE" list in a DIMENSION's ACAD extended data). An empty color or a negative number follows the style.
struct CadDimOverrides {
  std::string textColor;     ///< DIMCLRT
  std::string dimLineColor;  ///< DIMCLRD, the arrowheads' color as well
  std::string extLineColor;  ///< DIMCLRE
  int angularUnit = -1;       ///< DIMAUNIT: 0 decimal degrees, 1 degrees/minutes/seconds, ...
  int angularPrecision = -1;  ///< DIMADEC: with degrees/minutes/seconds, 0 is degrees, 1 and 2 minutes, 3 and 4 seconds, 5 tenths, ...
};

/// Single-line TEXT, MTEXT box, or aligned linear dimension drawn over the viewport (world coordinates;
/// for paper-space entities the coordinates are paper inches — see ADR-009).
struct CadAnnotation {
  enum class Kind { Text = 0, Mtext = 1, DimAligned = 2, DimLinear = 3, DimAngular = 4, Table = 5 };
  Kind kind = Kind::Text;
  double insX = 0.0;
  double insY = 0.0;
  /// Elevation of the insertion point (REQ-057 / ADR-025). **Absolute**, not offset by
  /// \c worldDocumentOrigin — the local-storage rebase is X/Y-only (ADR-025 D2, see
  /// CadCoordinateFrame.hpp). Always 0 for paper-space text: a sheet is 2D (ADR-025 (g)).
  double insZ = 0.0;
  /// Text height in plotted inches (constant on sheet); model height = this × drawing scale.
  double plottedHeightInches = 0.125;
  /// CCW from +X (math \c atan2); UI shows clockwise-from-north via \c BearingCwNorthDegFromMathAngleRad.
  double rotationRad = 0.0;
  /// TEXT, MTEXT and dimensions (issue #1700): the normal of the plane it lies in, AutoCAD's group 210.
  /// +Z for text in plan, which is every text before tilting existed. A tilted text keeps its
  /// insertion, its MTEXT box and \ref rotationRad in that plane's own coordinates (the Arbitrary
  /// Axis frame, \c ucs::FromNormal, as AutoCAD keeps TEXT groups 10 and 50), and \ref insZ is its
  /// elevation along the normal. \ref CadAnnotationPlaneToLocal maps a plane point into the drawing.
  double nx = 0.0, ny = 0.0, nz = 1.0;
  std::string text;
  double boxMinX = 0.0, boxMinY = 0.0, boxMaxX = 0.0, boxMaxY = 0.0;
  /// MTEXT attachment point (DXF group 71): 1=top-left … 5=middle-center … 9=bottom-right.
  /// Drives in-box justification when rendering; default 1 keeps legacy top-left behavior.
  int mtextAttach = 1;
  double mtextBaselineSpacing = 1.4;  // Baseline distance as a multiple of cap height.
  /// AutoCAD's "Exactly" line spacing: the pitch holds even where a line's text is taller (else "At least").
  bool mtextExactSpacing = false;
  /// Typeface for TEXT (and the base font for MTEXT runs without a [[font:…]] override): a TrueType
  /// family ("Arial") or an SHX name ("romans.shx"). Empty = the application default font.
  std::string fontFamily;
  /// TEXT character styling (MTEXT carries per-run styling in its [[b]]/[[i]]/[[u]] wire tags instead).
  bool bold = false;
  bool italic = false;
  bool underline = false;
  /// Named text style this annotation references (REQ-044 / ADR-020). Empty = no style: the font/height/
  /// oblique/bold/italic fields resolve from the annotation's own stored values (legacy / DXF-imported
  /// text, so older drawings render unchanged). Resolution is bake-on-write (see TextStyle.hpp): the
  /// fields above always hold the effective values, so renderers read them directly.
  std::string styleName;
  /// DIMSTYLE used by native dimensions. Kept separate from STYLE for dimension label text.
  std::string dimensionStyleName;
  /// Native DIMENSION user text; empty means regenerate the measured value from DIMSTYLE.
  std::string dimensionTextOverride;
  /// Oblique (slant) angle in degrees — effective value (from the style unless \c ovOblique). SHX strokes
  /// shear faithfully; TTF approximates (the UI font renderer has no glyph shear).
  double obliqueDeg = 0.0;
  /// Per-property override flags: when set, this annotation's own field wins over its style and a style
  /// edit does not re-bake that property (ADR-020).
  bool ovFont = false, ovHeight = false, ovOblique = false, ovBold = false, ovItalic = false;
  /// When true, plotted height follows the active viewport scale (issue #622 / REQ-110 sketch).
  bool annotative = false;
  /// When non-empty, draw only at these SCALE dictionary names; empty = every scale (issue #622).
  std::vector<std::string> annotativeVisibleScaleNames;
  /// \c Kind::DimAligned / \c DimLinear / \c DimAngular — extension or ray points (on measured geometry).
  /// Stored in double (issue #1668): a float near 5,000 ft is spaced ~0.0005 ft apart, which turns an
  /// exact 62° angle into 62°01'.
  double dimExt1X = 0.0, dimExt1Y = 0.0, dimExt2X = 0.0, dimExt2Y = 0.0;
  /// \c Kind::DimAngular — vertex (center) of the measured angle.
  double dimAngVertexX = 0.0;
  double dimAngVertexY = 0.0;
  /// \c Kind::DimAngular — measures the outside of its rays, over 180 degrees (issue #1908).
  bool dimAngReflex = false;
  /// Signed distance from chord midpoint to dimension line: aligned uses N=(-T.y,T.x) with T=normalize(e2-e1); linear uses N=(-sin r, cos r) for its rotation r; angular uses arc radius (world units).
  double dimSignedOffset = 0.0;
  /// \c Kind::DimLinear only — the angle of the dimension line, AutoCAD's DIMENSION group 50 (issue
  /// #1700): 0 is horizontal, pi/2 vertical, anything else a rotated linear dimension. It measures the
  /// extension points' span projected onto that direction.
  double dimLinearRotationRad = 0.0;
  /// Issue #1676: one-off sizes for this dimension, in MODEL units — the same size in the drawing at
  /// every annotation scale. 0 = follow the style (scaled by the annotation scale / Overall scale).
  double dimTextHeightModel = 0.0;
  double dimArrowSizeModel = 0.0;
  CadDimOverrides dimOverrides;
  /// Issue #1676: true once the label has a position of its own (dragged, or read from a file). While
  /// false, the label is placed from the current text height, so it clears the dimension line at
  /// every annotation scale instead of growing over it.
  bool dimTextUserPlaced = false;
  /// If >= 0, this MTEXT is the viewport label for the survey point whose \c SurveyPoint::id is this
  /// value (bidirectional link; the other half is \c SurveyPoint::labelMtextAnnId).
  ///
  /// **A point id, not an array index** (REQ-076 / architecture §11.9). Renamed from
  /// `surveyPointLabelFor` when it stopped being an index, deliberately: the rename turns every one
  /// of its ~35 read sites into a compile error rather than letting an index-shaped assumption
  /// survive as silently wrong data (the ADR-025 (a) lesson).
  int surveyPointLabelForId = -1;
  /// Surface-derived label link (REQ-515). A stable surface id plus the stored query values lets
  /// surface rebuilds refresh the annotation without moving it.
  std::uint64_t surfaceLabelForId = 0;
  std::uint8_t surfaceLabelKind = 0;  ///< 1=spot, 2=slope, 3=contour.
  std::vector<double> surfaceLabelValues;
  /// Line label link (issue #1816); lineLabel.lineId == 0 for every other annotation.
  CadLineLabelLink lineLabel;
  /// When true, the label was manually dragged and these world-unit offsets from the point override the global defaults.
  bool surveyLabelHasUserOffset = false;
  double surveyLabelUserOffsetEast = 0.0;
  double surveyLabelUserOffsetNorth = 0.0;
  /// REQ-148: Kind::Table — column count and row-major cell strings.
  int tableCols = 0;
  std::vector<std::string> tableCells;
};

/// A multileader callout (REQ-367 / issue #619): leader path in LOCAL XYZ (triplets) plus MTEXT at the
/// landing. v1 is DWG import/export and display; the MLEADER command is a follow-up increment.
struct CadMultileader {
  std::vector<double> pathXyz; ///< tip → … → landing, local storage (Z absolute like CadAnnotation::insZ).
  /// Additional arrow branches sharing the same landing / label (Add Leader).
  std::vector<std::vector<double>> extraLeaderPaths;
  /// Arrowhead length in drawing units, read from the active DWG MLeader context.
  double arrowSizeWorld = 0.0;
  /// Associated MTEXT reference rectangle, measured in its text coordinate system (before rotation).
  /// Zero means derive the dimensions from the embedded annotation's existing world-space bounds.
  double labelWidthWorld = 0.0;
  double labelHeightWorld = 0.0;
  /// When true, label height follows viewport/paper scale (issue #622); otherwise model plot scale only.
  bool annotative = false;
  /// When non-empty, draw only at these SCALE dictionary names; empty = every scale (issue #622).
  std::vector<std::string> annotativeVisibleScaleNames;
  /// REQ-456 LEADER Format: spline-fit path vs straight segments; Arrow vs None arrowhead.
  bool splinePath = false;
  bool showArrow = true;
  /// Drawing-owned MLEADERSTYLE referenced by this object (empty/legacy resolves to Standard).
  std::string styleName = "Standard";
  CadAnnotation label;        ///< Kind::Mtext at the text side of the landing.
};

inline void CadMultileaderLandingLocal(const CadMultileader& ml, double* x, double* y, double* z) {
  assert(x != nullptr && y != nullptr && z != nullptr);
  assert(ml.pathXyz.size() >= 3);
  const size_t n = ml.pathXyz.size();
  *x = ml.pathXyz[n - 3];
  *y = ml.pathXyz[n - 2];
  *z = ml.pathXyz[n - 1];
}

inline int CadMultileaderBranchCount(const CadMultileader& ml) {
  return 1 + static_cast<int>(ml.extraLeaderPaths.size());
}

/// Filled arrowhead at the tip of a leader path (first two XYZ triplets). Invalid when the path is
/// too short, the size is not positive, or the first segment has no XY length (no length in its
/// plane, for a multileader tipped out of plan).
struct CadLeaderArrowHead {
  bool valid = false;
  double tipX = 0.0;
  double tipY = 0.0;
  double tipZ = 0.0;
  double b1x = 0.0;
  double b1y = 0.0;
  double b1z = 0.0;
  double b2x = 0.0;
  double b2y = 0.0;
  double b2z = 0.0;
};

[[nodiscard]] inline CadLeaderArrowHead CadMultileaderArrow(const CadMultileader& ml, const std::vector<double>& pathXyz,
                                                           double size) {
  assert(std::isfinite(size));
  CadLeaderArrowHead a;
  if (!ml.showArrow || !(size > 0.0) || pathXyz.size() < 6)
    return a;
  assert(pathXyz.size() % 3 == 0);
  const double x0 = pathXyz[0];
  const double y0 = pathXyz[1];
  const double z0 = pathXyz[2];
  const double dx = pathXyz[3] - x0;
  const double dy = pathXyz[4] - y0;
  if (!(ml.label.nx == 0.0 && ml.label.ny == 0.0 && ml.label.nz == 1.0)) {
    // A multileader tipped out of plan (issue #1700): the arrowhead lies in its plane, the label's.
    const ray3d::Vec3 d{dx, dy, static_cast<double>(pathXyz[5]) - z0};
    const ray3d::Vec3 n{ml.label.nx, ml.label.ny, ml.label.nz};
    const ray3d::Vec3 side = ray3d::Cross(n, d);
    if (!(ray3d::Length(d) > 1e-8) || !(ray3d::Length(side) > 1e-5 * ray3d::Length(d)))
      return a;  // no length, or it runs along the normal
    const ray3d::Vec3 along = ray3d::Scale(ray3d::Normalize(d), size);
    const ray3d::Vec3 half = ray3d::Scale(ray3d::Normalize(side), size / 6.0);
    const ray3d::Vec3 base = ray3d::Add({x0, y0, z0}, along);
    const ray3d::Vec3 b1 = ray3d::Add(base, half), b2 = ray3d::Sub(base, half);
    a.valid = true;
    a.tipX = x0;
    a.tipY = y0;
    a.tipZ = z0;
    a.b1x = b1.x;
    a.b1y = b1.y;
    a.b1z = b1.z;
    a.b2x = b2.x;
    a.b2y = b2.y;
    a.b2z = b2.z;
    return a;
  }
  const double len = std::hypot(dx, dy);
  if (!(len > 1e-8))
    return a;
  const double ux = dx / len;
  const double uy = dy / len;
  const double px = -uy;
  const double py = ux;
  const double along = size;
  const double half = size / 6.0;  // AutoCAD's closed arrowhead is one third as wide as it is long
  a.valid = true;
  a.tipX = x0;
  a.tipY = y0;
  a.tipZ = z0;
  a.b1x = x0 + ux * along + px * half;
  a.b1y = y0 + uy * along + py * half;
  a.b1z = z0;
  a.b2x = x0 + ux * along - px * half;
  a.b2y = y0 + uy * along - py * half;
  a.b2z = z0;
  return a;
}

/// A Position Marker (REQ-359 item 3, D-2026-09-29-e): a cross inside a circle at a point, drawn at a
/// fixed plotted size, plus its OWN multi-line label. One object — MOVE / COPY / ERASE / UNDO act on
/// the marker and its label together — so the label lives here, not in `cadAnnotations`.
struct CadPositionMarker {
  /// LOCAL coordinates (world = local + worldDocumentOrigin), in double: the marker is a surveyed
  /// position and REQ-359 checks it to 0.001 ft, which a float cannot hold at state-plane offsets.
  double x = 0.0;
  double y = 0.0;
  /// Elevation, absolute (the local rebase is X/Y-only, as CadAnnotation::insZ).
  double z = 0.0;
  /// Latitude / longitude (degrees, the zone's datum) when it was placed. Informational: the label
  /// is what the user wrote, and a later zone change does not rewrite either.
  double latitudeDeg = 0.0;
  double longitudeDeg = 0.0;
  /// Kind::Mtext, in the same LOCAL coordinates as every model annotation.
  CadAnnotation label;
};

/// Radius of a Position Marker's circle in plotted inches; the model size is this × drawing scale.
inline constexpr double kPositionMarkerPlottedRadiusIn = 0.1;

[[nodiscard]] inline bool CadAnnotationHasTextBox(CadAnnotation::Kind k) {
  return k == CadAnnotation::Kind::Mtext || k == CadAnnotation::Kind::Table;
}

/// Estimated advance width of one character as a fraction of the text height.
///
/// An ESTIMATE, and deliberately one value: the true width comes from the resolved font's advances
/// (`Shx::MeasureWidthPx` for a stroke font, `ImFont::CalcTextSizeA` for a TrueType one), and neither
/// is reachable from here — the SHX path reads font files off disk and the TTF path lives above this
/// layer in the UI. A hit test that answered differently depending on which Autodesk fonts happen to
/// be installed would be worse than one that is consistently approximate. Named and shared so model
/// space and paper space cannot drift apart about how wide a string is, which is what they had done.
inline constexpr double kCadTextAdvanceFactor = 0.55;

/// UTF-8 code points in \p s — the count that decides how wide a string DRAWS.
///
/// `std::string::size()` counts BYTES. Every non-ASCII character is 2-4 of them, so a string of
/// accented or CJK text measured by `size()` produces a box two to four times too wide, and the
/// selection box round it reaches that much past the glyphs.
[[nodiscard]] inline std::size_t CadTextGlyphCount(const std::string& s) {
  std::size_t n = 0;
  for (unsigned char c : s)
    if ((c & 0xC0) != 0x80)  // continuation bytes are 10xxxxxx; count lead bytes only
      ++n;
  return n;
}

/// The estimated drawn width of \p text at height \p h. See \ref kCadTextAdvanceFactor.
///
/// There is deliberately **no minimum width**. This used to floor at `2 * h`, which made a one- or
/// two-character label report an extent up to three times the glyphs it draws — and a bounds function
/// that overstates is a fence that selects a label the box never touched, the defect TASK-197 spent
/// its whole length removing from every other type. The floor was there so a short label would still
/// be clickable; that is an APERTURE, and both pick sites already apply one — `PickPaperEntityAt`
/// expands by `tolIn` and `PickCadAnnotationAt` by `tol`. Keeping it here applied it a second time,
/// to the box fence as well, where it has no business.
[[nodiscard]] inline double CadTextEstimatedWidth(const std::string& text, double h) {
  return kCadTextAdvanceFactor * h * std::max<double>(1.0, static_cast<double>(CadTextGlyphCount(text)));
}

/// True for a TEXT, MTEXT or dimension lying out of plan (issue #1700): its coordinates (insertion,
/// box, extension points, an angular dimension's vertex) are its plane's own.
[[nodiscard]] inline bool CadAnnotationTilted(const CadAnnotation& a) {
  return (a.kind == CadAnnotation::Kind::Text || a.kind == CadAnnotation::Kind::Mtext ||
          a.kind == CadAnnotation::Kind::DimLinear || a.kind == CadAnnotation::Kind::DimAligned ||
          a.kind == CadAnnotation::Kind::DimAngular) &&
         !(a.nx == 0.0 && a.ny == 0.0 && a.nz == 1.0);
}

/// The axes of \p a's plane (the Arbitrary Axis frame of its normal; world axes in plan), through the
/// origin: a plane point (x, y) is at  x X + y Y + insZ Z  in the drawing.
[[nodiscard]] inline ucs::Ucs CadAnnotationPlaneAxes(const CadAnnotation& a) {
  ucs::Ucs u;
  if (CadAnnotationTilted(a) &&
      ucs::FromNormal({0.0, 0.0, 0.0}, {static_cast<double>(a.nx), static_cast<double>(a.ny), static_cast<double>(a.nz)}, &u))
    return u;
  return ucs::Ucs{};
}

/// A point (x, y) of \p a's plane in the drawing's local coordinates (exactly (x, y, insZ) in plan).
[[nodiscard]] inline ray3d::Vec3 CadAnnotationPlaneToLocal(const CadAnnotation& a, double x, double y) {
  if (!CadAnnotationTilted(a))
    return {x, y, static_cast<double>(a.insZ)};
  return ucs::UcsToWorld(CadAnnotationPlaneAxes(a), {x, y, static_cast<double>(a.insZ)});
}

/// A drawing point in \p a's plane coordinates; \p offset receives its height off the plane.
[[nodiscard]] inline ucs::Point2D CadAnnotationLocalToPlane(const CadAnnotation& a, const ray3d::Vec3& p,
                                                            double* offset = nullptr) {
  if (!CadAnnotationTilted(a)) {
    if (offset)
      *offset = p.z - static_cast<double>(a.insZ);
    return {p.x, p.y};
  }
  const ray3d::Vec3 q = ucs::WorldToUcs(CadAnnotationPlaneAxes(a), p);
  if (offset)
    *offset = q.z - static_cast<double>(a.insZ);
  return {q.x, q.y};
}

/// Where a sight ray meets \p a's plane, in plane coordinates. False when the plane is seen edge-on.
[[nodiscard]] inline bool CadAnnotationRayInPlane(const CadAnnotation& a, const ray3d::Ray& ray, double* px, double* py) {
  const ucs::Ucs u = CadAnnotationPlaneAxes(a);
  const double length = ray3d::Length(ray.dir);
  const double facing = ray3d::Dot(ray.dir, u.zAxis);
  if (!(length > 1e-12) || std::fabs(facing) < 1e-3 * length)
    return false;
  const double t = (static_cast<double>(a.insZ) - ray3d::Dot(ray.origin, u.zAxis)) / facing;
  const ucs::Point2D q = CadAnnotationLocalToPlane(a, ray3d::Add(ray.origin, ray3d::Scale(ray.dir, t)));
  if (!std::isfinite(q.x) || !std::isfinite(q.y))
    return false;
  *px = q.x;
  *py = q.y;
  return true;
}

/// A drawing move (\p dx, \p dy, \p dz) in \p a's plane coordinates: the change to its insertion and
/// box (x, y) and elevation (z). The move itself in plan.
inline void CadAnnotationPlaneDelta(const CadAnnotation& a, double dx, double dy, double dz, double* px, double* py,
                                    double* pz) {
  if (!CadAnnotationTilted(a)) {
    *px = dx;
    *py = dy;
    *pz = dz;
    return;
  }
  const ucs::Ucs u = CadAnnotationPlaneAxes(a);
  const ray3d::Vec3 d{dx, dy, dz};
  *px = ray3d::Dot(d, u.xAxis);
  *py = ray3d::Dot(d, u.yAxis);
  *pz = ray3d::Dot(d, u.zAxis);
}

/// Moves \p a by (\p px, \p py) in its plane's coordinates and \p pz along its normal (a plan move
/// read through \ref CadAnnotationPlaneDelta): its insertion, its box and a dimension's points.
inline void CadAnnotationShiftInPlane(CadAnnotation& a, double px, double py, double pz) {
  const auto add = [](auto* v, double d) { *v = static_cast<std::remove_reference_t<decltype(*v)>>(static_cast<double>(*v) + d); };
  add(&a.insX, px);
  add(&a.insY, py);
  add(&a.insZ, pz);
  add(&a.boxMinX, px);
  add(&a.boxMaxX, px);
  add(&a.boxMinY, py);
  add(&a.boxMaxY, py);
  if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear ||
      a.kind == CadAnnotation::Kind::DimAngular) {
    add(&a.dimExt1X, px);
    add(&a.dimExt1Y, py);
    add(&a.dimExt2X, px);
    add(&a.dimExt2Y, py);
    if (a.kind == CadAnnotation::Kind::DimAngular) {
      add(&a.dimAngVertexX, px);
      add(&a.dimAngVertexY, py);
    }
  }
}

/// The four corners of a text quad (plane coordinates, as \ref CadTextAnnotationQuad gives them) in
/// the drawing, and their plan box. In plan the corners are the quad at insZ.
inline void CadAnnotationQuadToLocal(const CadAnnotation& a, const double* xs, const double* ys, ray3d::Vec3* out) {
  for (int i = 0; i < 4; ++i)
    out[i] = CadAnnotationPlaneToLocal(a, xs[i], ys[i]);
}

/// The rectangle a TEXT-like annotation occupies, in whatever units \p heightUnits is expressed in —
/// world units in model space, paper inches on a sheet. Outputs are a normalized AABB.
///
/// Model-space TEXT uses a baseline insertion (\p textBaseline): cap-height glyphs extend upward
/// from it, as the model renderer draws them. Paper-space TEXT is plotted from a top-left insertion
/// (PdfPlot emits its baseline one height below `insY`), so paper callers pass false. MTEXT always
/// uses the top-left of its stored box. Rotation is measured about that entity's own origin.
///
/// One definition for both spaces (REQ-039: a sheet object gets "the exact UX they use in model
/// space"). Paper space had its own copy, and it differed in three ways that all reached the user:
/// it ignored the stored box an MTEXT actually occupies, it ignored `rotationRad` so a rotated
/// string's box stayed axis-aligned at the wrong place, and it used a different advance factor.
inline void CadTextAnnotationQuad(const CadAnnotation& a, double heightUnits, double* xs, double* ys,
                                  double naturalWidth = -1.0, double naturalHeight = -1.0,
                                  bool textBaseline = true) {
  const bool box = CadAnnotationHasTextBox(a.kind);
  const double x = box ? std::min(a.boxMinX, a.boxMaxX) : a.insX;
  const double y = box ? std::max(a.boxMinY, a.boxMaxY) : a.insY;
  const double w = box ? std::fabs(a.boxMaxX - a.boxMinX) : naturalWidth >= 0.0 ? naturalWidth : CadTextEstimatedWidth(a.text, heightUnits);
  const double h = box ? std::fabs(a.boxMaxY - a.boxMinY) : naturalHeight >= 0.0 ? naturalHeight : heightUnits;
  const double c = std::cos(a.rotationRad), s = std::sin(a.rotationRad);
  const double top = a.kind == CadAnnotation::Kind::Text && textBaseline ? heightUnits : 0.0;
  const double lx[4] = {0.0, w, w, 0.0}, ly[4] = {top, top, top - h, top - h};
  for (int i = 0; i < 4; ++i) {
    xs[i] = x + lx[i] * c - ly[i] * s;
    ys[i] = y + lx[i] * s + ly[i] * c;
  }
}

/// The four corners of an MTEXT frame where it stands (issue #1700): its stored box turned by its
/// angle, in its own plane when tilted, in the drawing's local coordinates.
inline void CadAnnotationFrameCornersLocal(const CadAnnotation& a, ray3d::Vec3* out) {
  double xs[4], ys[4];
  CadTextAnnotationQuad(a, 0.0, xs, ys);
  CadAnnotationQuadToLocal(a, xs, ys, out);
}

/// A model or block TEXT keeps AutoCAD's insertion, its baseline (DWG/DXF group 10). A sheet TEXT
/// keeps its top-left (see \ref CadTextAnnotationQuad), one height \p h up its own Y axis from the
/// baseline. \p toTop true moves a sheet TEXT read as a baseline to its top-left; false moves back.
inline void CadPaperTextBaselineShift(CadAnnotation& a, double h, bool toTop) {
  if (a.kind != CadAnnotation::Kind::Text)
    return;
  const double d = toTop ? h : -h;
  a.insX -= d * std::sin(a.rotationRad);
  a.insY += d * std::cos(a.rotationRad);
}

/// MTEXT frame (issue #1667). An MTEXT is its insertion point — the attachment point named by
/// \c mtextAttach (DXF 71) — plus \c rotationRad and a frame width/height measured along the text's own
/// axes. The stored box is DERIVED from those, not a world AABB: (boxMinX, boxMaxY) is the frame's
/// top-left corner in world coordinates and the box spans are the frame width and height. The renderer,
/// the picker and \ref CadTextAnnotationQuad already read it that way; every edit goes through these
/// helpers so insertion, box and rotation cannot drift apart again.
[[nodiscard]] inline double CadMtextFrameWidth(const CadAnnotation& a) { return std::fabs(a.boxMaxX - a.boxMinX); }
[[nodiscard]] inline double CadMtextFrameHeight(const CadAnnotation& a) { return std::fabs(a.boxMaxY - a.boxMinY); }

/// Offset from the frame's top-left corner to attachment point \p attach, in the text frame (x along
/// the text, y up), for a \p w × \p h frame.
inline void CadMtextAttachmentOffset(int attach, double w, double h, double* lx, double* ly) {
  const int k = std::clamp(attach, 1, 9) - 1, column = k % 3, row = k / 3;
  *lx = column == 0 ? 0.0 : column == 1 ? 0.5 * w : w;
  *ly = row == 0 ? 0.0 : row == 1 ? -0.5 * h : -h;
}

/// The attachment point the box implies — the insertion point as it should be stored.
inline void CadMtextInsertionFromBox(const CadAnnotation& a, double* x, double* y) {
  double lx = 0.0, ly = 0.0;
  CadMtextAttachmentOffset(a.mtextAttach, CadMtextFrameWidth(a), CadMtextFrameHeight(a), &lx, &ly);
  const double c = std::cos(a.rotationRad), s = std::sin(a.rotationRad);
  const double left = std::min(a.boxMinX, a.boxMaxX), top = std::max(a.boxMinY, a.boxMaxY);
  *x = left + lx * c - ly * s;
  *y = top + lx * s + ly * c;
}

/// Rewrites insX/insY from the box. Call before transforming an MTEXT whose insertion may be stale
/// (older edits stored the bottom-left corner regardless of the attachment).
inline void CadMtextSyncInsertion(CadAnnotation& a) {
  if (a.kind == CadAnnotation::Kind::Mtext) CadMtextInsertionFromBox(a, &a.insX, &a.insY);
}

/// Rebuilds the box from the insertion point, attachment and rotation for a \p w × \p h frame.
inline void CadMtextPlaceFrame(CadAnnotation& a, double w, double h) {
  w = std::max(0.0, w);
  h = std::max(0.0, h);
  double lx = 0.0, ly = 0.0;
  CadMtextAttachmentOffset(a.mtextAttach, w, h, &lx, &ly);
  const double c = std::cos(a.rotationRad), s = std::sin(a.rotationRad);
  const double left = a.insX - (lx * c - ly * s), top = a.insY - (lx * s + ly * c);
  a.boxMinX = left;
  a.boxMaxX = left + w;
  a.boxMaxY = top;
  a.boxMinY = top - h;
}

/// Lays a tilted TEXT or MTEXT flat where it shows from above (issue #1700): its insertion becomes the
/// plan position of where it stands, its angle the plan direction its baseline shows, and its normal
/// +Z. Used where a text lands somewhere flat, a sheet. A text in plan is left as it is.
inline void CadAnnotationFlattenToPlan(CadAnnotation& a) {
  if (!CadAnnotationTilted(a))
    return;
  if (a.kind == CadAnnotation::Kind::DimAngular) {
    // An angular dimension lands where its vertex and ray points show from above; its arc radius is
    // re-measured to where the arc's point on its bisector shows, and it keeps its true angle.
    const auto plan = [&](double x, double y) { return CadAnnotationPlaneToLocal(a, x, y); };
    // The bisector of its rays, as CadDimAngularComputeFrame takes it: perpendicular to the first ray
    // when they are opposite (a straight angle).
    const double u1x = a.dimExt1X - a.dimAngVertexX, u1y = a.dimExt1Y - a.dimAngVertexY;
    const double u2x = a.dimExt2X - a.dimAngVertexX, u2y = a.dimExt2Y - a.dimAngVertexY;
    const double l1 = std::hypot(u1x, u1y), l2 = std::hypot(u2x, u2y);
    double bx = (l1 > 1e-12 ? u1x / l1 : 1.0) + (l2 > 1e-12 ? u2x / l2 : 0.0);
    double by = (l1 > 1e-12 ? u1y / l1 : 0.0) + (l2 > 1e-12 ? u2y / l2 : 0.0);
    if (std::hypot(bx, by) < 1e-9) {
      bx = l1 > 1e-12 ? -u1y / l1 : 0.0;
      by = l1 > 1e-12 ? u1x / l1 : 1.0;
    }
    const double bl = std::hypot(bx, by);
    bx /= a.dimAngReflex ? -bl : bl;
    by /= a.dimAngReflex ? -bl : bl;
    const ray3d::Vec3 v = plan(a.dimAngVertexX, a.dimAngVertexY);
    ray3d::Vec3 e1 = plan(a.dimExt1X, a.dimExt1Y), e2 = plan(a.dimExt2X, a.dimExt2Y);
    ray3d::Vec3 arc = plan(a.dimAngVertexX + a.dimSignedOffset * bx, a.dimAngVertexY + a.dimSignedOffset * by);
    ray3d::Vec3 label = plan(a.insX, a.insY);
    // Seen edge-on (a ray shrinks to its vertex or the rays line up in plan), the projection would
    // leave no angle to draw: it lies flat in its true shape instead, its vertex where it shows.
    const double p1x = e1.x - v.x, p1y = e1.y - v.y, p2x = e2.x - v.x, p2y = e2.y - v.y;
    const double pl1 = std::hypot(p1x, p1y), pl2 = std::hypot(p2x, p2y);
    // A straight angle's rays are collinear already: only collapsed when its rays shrink or meet.
    const bool straight = std::fabs(u1x * u2y - u1y * u2x) < 1e-6 * l1 * l2 && u1x * u2x + u1y * u2y < 0.0;
    const bool collinear = std::fabs(p1x * p2y - p1y * p2x) < 1e-6 * pl1 * pl2;
    const bool degenerate = pl1 < 1e-6 * std::max(l1, 1e-12) || pl2 < 1e-6 * std::max(l2, 1e-12) ||
                            (collinear && (!straight || p1x * p2x + p1y * p2y > 0.0));
    if (degenerate) {
      const double sx = v.x - a.dimAngVertexX, sy = v.y - a.dimAngVertexY;
      e1 = {a.dimExt1X + sx, a.dimExt1Y + sy, v.z};
      e2 = {a.dimExt2X + sx, a.dimExt2Y + sy, v.z};
      arc = {a.dimAngVertexX + a.dimSignedOffset * bx + sx, a.dimAngVertexY + a.dimSignedOffset * by + sy, v.z};
      label = {a.insX + sx, a.insY + sy, v.z};
    }
    if (a.dimensionTextOverride.empty())
      a.dimensionTextOverride = a.text;  // its true angle, not the one it shows in plan
    a.nx = 0.0;
    a.ny = 0.0;
    a.nz = 1.0;
    a.dimAngVertexX = v.x;
    a.dimAngVertexY = v.y;
    a.dimExt1X = e1.x;
    a.dimExt1Y = e1.y;
    a.dimExt2X = e2.x;
    a.dimExt2Y = e2.y;
    a.insX = label.x;
    a.insY = label.y;
    a.insZ = v.z;
    const double r = std::hypot(arc.x - v.x, arc.y - v.y);
    if (r > 1e-9)
      a.dimSignedOffset = r;
    a.rotationRad = 0.0;  // angular text is horizontal (REQ-477)
    return;
  }
  if (a.kind == CadAnnotation::Kind::DimLinear || a.kind == CadAnnotation::Kind::DimAligned) {
    // A dimension lands where its points show from above: its extension points and label move to
    // their plan positions, a linear one turns to the plan direction its dimension line shows, and
    // the offset is re-measured to where its dimension line shows.
    const auto plan = [&](double x, double y) { return CadAnnotationPlaneToLocal(a, x, y); };
    const ray3d::Vec3 e1 = plan(a.dimExt1X, a.dimExt1Y), e2 = plan(a.dimExt2X, a.dimExt2Y);
    const ray3d::Vec3 label = plan(a.insX, a.insY);
    const double tr = static_cast<double>(a.rotationRad);
    const ray3d::Vec3 labelAlong = plan(a.insX + std::cos(tr), a.insY + std::sin(tr));
    double ux = std::cos(a.dimLinearRotationRad), uy = std::sin(a.dimLinearRotationRad);
    if (a.kind == CadAnnotation::Kind::DimAligned) {
      const double tx = a.dimExt2X - a.dimExt1X, ty = a.dimExt2Y - a.dimExt1Y, tl = std::hypot(tx, ty);
      ux = tl > 1e-12 ? tx / tl : 1.0;
      uy = tl > 1e-12 ? ty / tl : 0.0;
    }
    const double mx = 0.5 * (a.dimExt1X + a.dimExt2X), my = 0.5 * (a.dimExt1Y + a.dimExt2Y);
    const ray3d::Vec3 line0 = plan(mx - uy * a.dimSignedOffset, my + ux * a.dimSignedOffset);
    const ray3d::Vec3 line1 = plan(mx - uy * a.dimSignedOffset + ux, my + ux * a.dimSignedOffset + uy);
    a.nx = 0.0;
    a.ny = 0.0;
    a.nz = 1.0;
    a.dimExt1X = e1.x;
    a.dimExt1Y = e1.y;
    a.dimExt2X = e2.x;
    a.dimExt2Y = e2.y;
    a.insX = label.x;
    a.insY = label.y;
    a.insZ = label.z;
    // The label reads along the direction it shows from above.
    if (std::hypot(labelAlong.x - label.x, labelAlong.y - label.y) > 1e-9)
      a.rotationRad = std::atan2(labelAlong.y - label.y, labelAlong.x - label.x);
    // The measured value stays the dimension's true length, not the shorter span it shows in plan.
    if (a.dimensionTextOverride.empty())
      a.dimensionTextOverride = a.text;
    double px = line1.x - line0.x, py = line1.y - line0.y;
    if (std::hypot(px, py) <= 1e-9) {  // its dimension line stands vertical: measure along its points
      px = e2.x - e1.x;
      py = e2.y - e1.y;
    }
    const double pl = std::hypot(px, py);
    if (a.kind == CadAnnotation::Kind::DimLinear && pl > 1e-9) {
      // Normalized to [0, 2 pi) and exact at the cardinal angles, as everywhere else.
      const double twoPi = 6.283185307179586476925286766559;
      double r = std::fmod(std::atan2(py, px), twoPi);
      if (r < 0.0)
        r += twoPi;
      for (int k = 0; k <= 4; ++k)
        if (std::fabs(r - k * 0.25 * twoPi) < 1e-9)
          r = k == 4 ? 0.0 : k * 0.25 * twoPi;
      a.dimLinearRotationRad = r;
    }
    if (a.kind == CadAnnotation::Kind::DimAligned) {
      const double tx = e2.x - e1.x, ty = e2.y - e1.y, tl = std::hypot(tx, ty);
      px = tl > 1e-12 ? tx : px;
      py = tl > 1e-12 ? ty : py;
    }
    const double nl = std::hypot(px, py);
    if (nl > 1e-12) {
      const double nxp = -py / nl, nyp = px / nl;
      a.dimSignedOffset = (line0.x - 0.5 * (e1.x + e2.x)) * nxp + (line0.y - 0.5 * (e1.y + e2.y)) * nyp;
    }
    return;
  }
  const bool mtext = a.kind == CadAnnotation::Kind::Mtext;
  if (mtext)
    CadMtextSyncInsertion(a);
  const double w = mtext ? CadMtextFrameWidth(a) : 0.0;
  const double h = mtext ? CadMtextFrameHeight(a) : 0.0;
  const double r = static_cast<double>(a.rotationRad);
  const ray3d::Vec3 p = CadAnnotationPlaneToLocal(a, a.insX, a.insY);
  const ray3d::Vec3 q = CadAnnotationPlaneToLocal(a, a.insX + std::cos(r), a.insY + std::sin(r));
  const double dx = q.x - p.x, dy = q.y - p.y;
  a.nx = 0.0;
  a.ny = 0.0;
  a.nz = 1.0;
  a.insX = p.x;
  a.insY = p.y;
  a.insZ = p.z;
  a.rotationRad = std::hypot(dx, dy) > 1e-9 ? static_cast<double>(std::atan2(dy, dx)) : 0.0;
  if (mtext)
    CadMtextPlaceFrame(a, w, h);
}

/// Lays a TEXT or MTEXT flat as it shows from above, for a plot or a sheet (issue #1732). True when it is seen
/// from behind, as in a mirrored block: its glyphs and lines then run up its own plan Y axis instead of down
/// it, and an MTEXT's frame starts where its top-left corner shows.
[[nodiscard]] inline bool CadAnnotationFlattenShown(CadAnnotation& a) {
  const bool mtext = a.kind == CadAnnotation::Kind::Mtext;
  const bool behind = CadAnnotationTilted(a) && a.nz < 0.0 && (mtext || a.kind == CadAnnotation::Kind::Text);
  const double w = CadMtextFrameWidth(a), h = CadMtextFrameHeight(a);
  const ray3d::Vec3 corner = CadAnnotationPlaneToLocal(a, std::min(a.boxMinX, a.boxMaxX), std::max(a.boxMinY, a.boxMaxY));
  CadAnnotationFlattenToPlan(a);
  if (behind && mtext) {
    a.boxMinX = corner.x;
    a.boxMaxX = a.boxMinX + w;
    a.boxMaxY = corner.y;
    a.boxMinY = a.boxMaxY - h;
  }
  return behind;
}

/// Applies a similarity transform to an MTEXT: \p mapPoint moves its insertion point, the frame turns by
/// \p addRotationRad and its width/height scale by \p sizeScale (> 0). Attachment is preserved.
template <class MapPoint>
inline void CadMtextTransform(CadAnnotation& a, MapPoint&& mapPoint, double addRotationRad, double sizeScale) {
  const double w = CadMtextFrameWidth(a) * sizeScale, h = CadMtextFrameHeight(a) * sizeScale;
  CadMtextSyncInsertion(a);
  mapPoint(&a.insX, &a.insY);
  a.rotationRad += addRotationRad;
  CadMtextPlaceFrame(a, w, h);
}

/// Sizes and places an imported MTEXT's frame around its insertion (issue #1667). \p attachment is DXF 71;
/// \p definedWidth is the wrap width (DXF 41, 0 = no wrapping); \p extentsWidth / \p extentsHeight are the
/// cached content size (DXF 42/43), trusted only near an estimate from \p textHeight — DWG extents can
/// carry context or viewport bounds. Without a defined width the frame is wide enough not to wrap.
inline void CadMtextPlaceImportedFrame(CadAnnotation& a, double textHeight, int attachment, double definedWidth,
                                       double extentsWidth, double extentsHeight) {
  std::size_t longest = 0, run = 0, lines = 1;
  for (const char c : a.text) {
    if (c == '\n') { ++lines; longest = std::max(longest, run); run = 0; }
    else if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++run;
  }
  longest = std::max(longest, run);
  const double estimatedWidth = 0.62 * textHeight * static_cast<double>(std::max<std::size_t>(longest, 1));
  const double estimatedHeight = 1.2 * textHeight * static_cast<double>(lines);
  const auto plausible = [](double extent, double estimate) {
    return extent > 1e-9 && std::isfinite(extent) && extent <= 3.0 * estimate;
  };
  const double width = definedWidth > 1e-9 ? definedWidth
      : plausible(extentsWidth, estimatedWidth) ? std::max(extentsWidth, estimatedWidth) : estimatedWidth;
  const double height = plausible(extentsHeight, estimatedHeight) ? extentsHeight : estimatedHeight;
  a.mtextAttach = std::clamp(attachment, 1, 9);
  CadMtextPlaceFrame(a, width, height);
}

/// A copy of MTEXT \p a with its frame scaled by \p factor about the insertion point — how an annotative
/// MTEXT occupies the drawing at an annotation scale other than the drawing scale. Identity for
/// anything but MTEXT, or a factor of 1.
[[nodiscard]] inline CadAnnotation CadMtextScaledFrame(const CadAnnotation& a, double factor) {
  if (a.kind != CadAnnotation::Kind::Mtext || !(factor > 0.0) || std::fabs(factor - 1.0) < 1.0e-6) return a;
  CadAnnotation out = a;
  CadMtextTransform(out, [](double*, double*) {}, 0.0, factor);
  return out;
}

inline void CadTextAnnotationBounds(const CadAnnotation& a, double heightUnits, double* mnX, double* mnY,
                                    double* mxX, double* mxY, bool textBaseline = true) {
  double xs[4], ys[4];
  CadTextAnnotationQuad(a, heightUnits, xs, ys, -1.0, -1.0, textBaseline);
  if (CadAnnotationTilted(a)) {  // the plan box of the quad where it stands (issue #1700)
    ray3d::Vec3 q[4];
    CadAnnotationQuadToLocal(a, xs, ys, q);
    for (int i = 0; i < 4; ++i) {
      xs[i] = q[i].x;
      ys[i] = q[i].y;
    }
  }
  *mnX = *mxX = xs[0]; *mnY = *mxY = ys[0];
  for (int i = 1; i < 4; ++i) {
    *mnX = std::min(*mnX, xs[i]); *mxX = std::max(*mxX, xs[i]);
    *mnY = std::min(*mnY, ys[i]); *mxY = std::max(*mxY, ys[i]);
  }
}

/// Committed 3-point arc (circumcircle + start/sweep in radians from +X).
/// Dependency-free so both the model store (CadCommands.hpp) and the paper-space store (PaperSpace.hpp,
/// ADR-013) can hold arcs without a circular include.
struct CadArc {
  double cx = 0.0;
  double cy = 0.0;
  double r = 0.0;
  /// Angles are `double` like the coordinates (issue #1906): an arc's endpoint is center + r·angle, so
  /// a rounded angle moves the endpoint and every bearing or snap taken from it.
  double startRad = 0.0;
  double sweepRad = 0.0;
  /// Elevation of the arc plane (REQ-057 / ADR-025). Absolute (ADR-025 D2), always 0 in paper
  /// space (ADR-025 (g)). On a tilted arc this is the CENTRE point of the plane, not an
  /// elevation every point on the arc shares.
  double z = 0.0;
  /// Plane normal (REQ-312). World +Z is the flat case, which is every arc that existed before
  /// this field, and `ucs::FromNormal` maps a +Z normal onto the world X and Y axes exactly -- so
  /// `startRad` and `sweepRad` keep the meaning they have always had and a flat arc stays
  /// bit-identical through save and reload. A tilted arc measures those same two angles in the
  /// plane `ucs::FromNormal({cx, cy, z}, {nx, ny, nz})` gives -- the Arbitrary Axis Algorithm, so a
  /// DXF consumer that rebuilds the frame from group 210 lands on the same points. Paper space is
  /// 2D (ADR-025 (g)) and stays +Z there.
  double nx = 0.0;
  double ny = 0.0;
  double nz = 1.0;
};

/// A pipe run's path (GitHub issue #486 increment B1 / REQ-345): an ordered polyline of vertices
/// that owns TOPOLOGY, not geometry — the swept pipe solid is derived from this path plus
/// \ref nominalSize each time it changes (see `CadBuildPipeRunSolids` in cadpiperun.hpp), never
/// stored itself, the same "piping owns topology, blocks own geometry" split the issue's
/// architectural notes call for. Model space only (3D piping has no paper-space counterpart), so
/// unlike \ref CadArc this does not need to be dependency-free for PaperSpace.hpp's sake — it
/// still lives here so every other model-space entity vector sits beside it.
struct CadPipeRun {
  /// User-facing name (issue #486, "pipe runs need to be namable"). Empty until the user renames
  /// it — a hover/Properties readout falls back to a generic label the way an unnamed entity of any
  /// other type already does, rather than showing a blank field.
  std::string name;
  /// Path vertices, 3 doubles each (x,y,z, REQ-057 absolute storage coords), size() a multiple of
  /// 3. At least 2 vertices (one segment) for a valid run; fewer is refused at creation, not here.
  std::vector<double> vertsXyz;
  /// NPS label used for BOTH display and catalog lookup (D-2026-09-12 decision 4), e.g. "4in".
  /// Not parametric — `CadPipeNominalOdFeet` (cadpiperun.hpp) is the one place it becomes a size.
  std::string nominalSize;
  /// Wall thickness in INCHES (D-2026-09-23-a, user-requested) — a pipe is a tube, not a rod, and
  /// this is what makes it one: the bore is the OD less twice this. Inches, like `nominalSize`, not
  /// drawing feet, because that is the unit a pipe wall is specified in everywhere else.
  ///
  /// **0 means "not stated", not "solid"**: the run is then built at the schedule-40 wall for its
  /// size (`CadPipeStandardWallThicknessInches`, cadpiperun.hpp). That is what makes a drawing
  /// saved before pipes were hollow — every run in it carrying 0 — open as real pipe rather than as
  /// rod, with no migration step and no `internal document payload` version bump.
  double wallThicknessIn = 0.0;
  /// Bent by the real angle at each vertex and so through every one of them, instead of by the nearest stock elbow: how a
  /// run taken from a scan is drawn (issue #1953, ADR 0028).
  bool exactBends = false;
  /// The outside diameter measured, in inches. 0: the one \ref nominalSize has.
  double measuredOdIn = 0.0;
  /// The radius its bends were measured at, in feet, to the pipe's axis. 0: a long-radius elbow of its size.
  double bendRadiusFt = 0.0;
  /// "CS150" / "CS300" (D-2026-09-12 decision 1) or empty for an unclassified run. Kept a string,
  /// not `CadPipePressureClass`, so this header stays free of cadblock.hpp's heavier includes;
  /// `ParseCadPipePressureClass` / `CadPipePressureClassTag` convert at the few sites that need it.
  std::string pressureClassTag;
};

/// A named PIPING NETWORK (issue #486 increment B3 / REQ-345): a container that owns a set of
/// `CadPipeRun`s, so a set of routed runs can be selected, renamed and reported on together as one
/// system rather than as loose, unrelated entities. "Piping owns topology, blocks own geometry"
/// (the issue's own architectural note) applies one level up here too: a `CadPipingSystem` owns no
/// geometry of its own — it is a list of indices into `AppCommandState::cadPipeRuns` plus a name.
/// D-2026-09-12 decision 3: multiple named networks per drawing, each independent.
///
/// A pipe run belongs to AT MOST ONE network at a time (the simplest topology a "system" name can
/// mean — two networks both claiming the same run would make "this system's total length" and
/// similar reports ambiguous about double-counting). `PIPESYS ADD` moves a run out of any network
/// it already belongs to before adding it to the new one, rather than refusing or duplicating.
struct CadPipingSystem {
  /// User-facing name. Never empty for a stored network — `PIPESYS NEW` refuses a blank name the
  /// same way `PIPERUN`'s own nominal-size prompt refuses an empty one.
  std::string name;
  /// Indices into `AppCommandState::cadPipeRuns`. Kept sorted ascending and duplicate-free so
  /// reports (`PIPESYS LIST`) and the reindexing that runs when a pipe run is deleted
  /// (`ExecuteDeleteSelection`) don't have to special-case either.
  std::vector<int> pipeRunIndices;
};

// ---------------------------------------------------------------------------------------------
// Curve plane normals (REQ-312).
//
// An arc carries its normal in the struct above. A circle cannot: the circle store is a flat
// 4-float quad read directly at roughly 300 call sites, so the normal rides in a side-car
// std::vector<float> of 3 floats per circle, parallel to the quads the way the attribute array
// already is (D-2026-08-31-f). Roughly forty call sites append or erase a circle and every one of
// them has to keep the pairing, so the helpers below exist to make that one line rather than three.
// ---------------------------------------------------------------------------------------------

/// World +Z: the plane every arc and circle lay in before REQ-312, and the default for a new one.
inline constexpr double kFlatNormalX = 0.0;
inline constexpr double kFlatNormalY = 0.0;
inline constexpr double kFlatNormalZ = 1.0;

/// True when a normal is world +Z exactly.
///
/// Exact comparison, deliberately. This is the test that decides whether `internal document payload` writes a normal key
/// at all, and a legacy drawing has to re-save byte-identically -- a tolerance here would let a
/// normal that is 1e-9 off +Z re-save as flat, which is a silent edit to the user's file.
[[nodiscard]] inline bool IsFlatNormal(double nx, double ny, double nz) {
  return nx == kFlatNormalX && ny == kFlatNormalY && nz == kFlatNormalZ;
}

/// Append one circle's normal. Call wherever a quad is appended to the circle store.
inline void PushCircleNormal(std::vector<double>& normals, double nx = kFlatNormalX,
                             double ny = kFlatNormalY, double nz = kFlatNormalZ) {
  normals.push_back(nx);
  normals.push_back(ny);
  normals.push_back(nz);
}

/// Erase circle \p index's normal. Call wherever a quad is erased from the circle store.
inline void EraseCircleNormal(std::vector<double>& normals, size_t index) {
  if (index * 3 + 3 > normals.size())
    return;
  const auto begin = normals.begin() + static_cast<std::ptrdiff_t>(index * 3);
  normals.erase(begin, begin + 3);
}

/// Circle \p index's normal components, or world +Z when the side-car is short.
///
/// A short side-car is a defect, and `docinvariants` reports it loudly (REQ-204). Returning the
/// flat default here means a READ never faults on one, so the invariant check stays the thing that
/// tells you about it rather than a crash somewhere unrelated.
inline void CircleNormalAt(const std::vector<double>& normals, size_t index, double* nx, double* ny,
                           double* nz) {
  const bool have = index * 3 + 3 <= normals.size();
  if (nx)
    *nx = have ? normals[index * 3 + 0] : kFlatNormalX;
  if (ny)
    *ny = have ? normals[index * 3 + 1] : kFlatNormalY;
  if (nz)
    *nz = have ? normals[index * 3 + 2] : kFlatNormalZ;
}

/// True when circle \p index lies in a plane parallel to world XY.
[[nodiscard]] inline bool CircleIsFlat(const std::vector<double>& normals, size_t index) {
  double nx = 0.0, ny = 0.0, nz = 1.0;
  CircleNormalAt(normals, index, &nx, &ny, &nz);
  return IsFlatNormal(nx, ny, nz);
}

/// Grow or shrink the side-car to match \p circleCount circles, filling new entries with world +Z.
///
/// The migration path for a `internal document payload` written before REQ-312, and the repair a loader applies before
/// the document is handed to anything that reads a normal.
inline void EnsureCircleNormals(std::vector<double>& normals, size_t circleCount) {
  const size_t want = circleCount * 3;
  if (normals.size() > want) {
    normals.resize(want);
    return;
  }
  while (normals.size() < want)
    PushCircleNormal(normals);
}

/// A curve plane normal (REQ-312) put through the same planar transform its entity centre gets.
///
/// A normal is a direction, so it ignores the translation half of the transform: the rotation runs
/// about the origin, and the reflection is about a line through the origin at the mirror line's own
/// angle. The reflection uses the SAME 2*phi - theta rule the arc sweep already reflects by, written
/// as its matrix -- so a mirrored arc's plane and its swept range cannot end up disagreeing about
/// which way the mirror faced.
///
/// World +Z is a fixed point of both, which is why nothing needed either of these until arcs and
/// circles could tilt.
inline void RotateNormalAboutZ(double rad, double* nx, double* ny) {
  if (!nx || !ny)
    return;
  const double c = std::cos(rad);
  const double s = std::sin(rad);
  const double dx = *nx;
  const double dy = *ny;
  *nx = c * dx - s * dy;
  *ny = s * dx + c * dy;
}

/// The plane a curve carrying a normal lies in (REQ-311 / REQ-312): `ucs::FromNormal` at its centre.
///
/// **One function, deliberately.** The renderer, the hit test, the object snap, the DXF writer and
/// the tests all need to turn (centre, normal) into a frame they can measure an angle in, and any
/// two of them choosing a different zero direction for the same arc is a defect that looks like
/// nothing until a tilted arc is drawn. `ucs::FromNormal` is AutoCAD's Arbitrary Axis Algorithm —
/// the one DXF specifies for the group 210 extrusion vector — so this frame is also the frame a
/// DXF consumer reconstructs from the file.
///
/// For the flat case the algorithm returns the world X and Y axes exactly, so `startRad` and
/// `sweepRad` on every arc that predates REQ-312 keep the meaning they have always had.
///
/// A degenerate normal falls back to world XY rather than producing a garbage frame. The refusal
/// belongs where the curve is created (REQ-201); by the time anything draws one, the normal has
/// already been checked.
[[nodiscard]] inline ucs::Ucs CurvePlane(double cx, double cy, double cz, double nx, double ny, double nz) {
  ucs::Ucs p;
  if (ucs::FromNormal({cx, cy, cz}, {nx, ny, nz}, &p))
    return p;
  p = ucs::Ucs{};
  p.origin = {cx, cy, cz};
  return p;
}

/// The plane an arc lies in — \ref CurvePlane at its centre and elevation.
[[nodiscard]] inline ucs::Ucs CurvePlane(const CadArc& a) {
  return CurvePlane(static_cast<double>(a.cx), static_cast<double>(a.cy), static_cast<double>(a.z),
                    static_cast<double>(a.nx), static_cast<double>(a.ny), static_cast<double>(a.nz));
}

/// A point at \p angleRad around an arc or circle, in the same space its centre is stored in.
[[nodiscard]] inline ray3d::Vec3 CurvePointAt(const ucs::Ucs& plane, double radius, double angleRad) {
  return ucs::PointOnPlaneCircle(plane, radius, angleRad);
}

// ---------------------------------------------------------------------------------------------
// Walking a curve (REQ-312).
//
// A circle or arc is drawn, hit-tested, snapped to, measured for extents and exported by walking
// it. Every one of those walks goes through \ref CurvePointAt above, so a tilted curve cannot be
// drawn in one place and picked in another -- what differs between the call sites is only what
// each does with the point (world triplets here; view-relative pairs plus a per-vertex Z in the
// renderer, which needs the view anchor subtracted in double before the cast), never where the
// point is.
//
// Each call site keeps its pre-REQ-312 two-dimensional arithmetic for a flat (+Z) curve.
// `ucs::FromNormal` reproduces the world X and Y axes exactly for a +Z normal, so the two paths
// agree to the bit and the branch is not needed for correctness -- it is here because this is the
// per-vertex loop for every curve on screen, and a flat drawing should not pay for a frame
// transform whose answer it already knows. That is the same reasoning as step 3's
// `CadWorkPlaneIsWorldXy` guard, one level further out.
// ---------------------------------------------------------------------------------------------

/// The angle of sample \p i of \p segments across a sweep.
///
/// Trivial, and named anyway: the renderer, the snap walk and the extents walk each sampled a
/// curve with their own spelling of this, and three sequences that agree only approximately put
/// the snap point somewhere the drawn curve does not go.
[[nodiscard]] inline double CurveSampleAngle(double startRad, double sweepRad, int i, int segments) {
  const double u = static_cast<double>(i) / static_cast<double>(segments < 1 ? 1 : segments);
  return startRad + sweepRad * u;
}

/// \p segments + 1 world points along a curve, endpoints included.
///
/// A full circle is \p sweepRad = 2*pi, which repeats the start point as the last sample. That is
/// deliberate: the closed-chain consumers already expect the repeat, and an arc's true endpoint is
/// what REQ-312's acceptance is written about.
inline void SampleCurveWorld(std::vector<ray3d::Vec3>& out, const ucs::Ucs& plane, double radius,
                             double startRad, double sweepRad, int segments) {
  out.clear();
  if (!(radius > 1e-12) || segments < 1)
    return;
  out.reserve(static_cast<size_t>(segments) + 1u);
  for (int i = 0; i <= segments; ++i)
    out.push_back(CurvePointAt(plane, radius, CurveSampleAngle(startRad, sweepRad, i, segments)));
}

/// A curve as world-space GL_LINES triplets -- the shape the snap walk, the block flattener and
/// the rubber-band preview all want.
inline void AppendCurveWorldSegs(std::vector<float>& out, const ucs::Ucs& plane, double radius,
                                 double startRad, double sweepRad, int segments) {
  if (!(radius > 1e-12) || segments < 1)
    return;
  ray3d::Vec3 prev = CurvePointAt(plane, radius, startRad);
  for (int i = 1; i <= segments; ++i) {
    const ray3d::Vec3 p = CurvePointAt(plane, radius, CurveSampleAngle(startRad, sweepRad, i, segments));
    out.push_back(static_cast<float>(prev.x));
    out.push_back(static_cast<float>(prev.y));
    out.push_back(static_cast<float>(prev.z));
    out.push_back(static_cast<float>(p.x));
    out.push_back(static_cast<float>(p.y));
    out.push_back(static_cast<float>(p.z));
    prev = p;
  }
}

/// Re-measure a transformed arc's start angle in the frame its NEW normal gives it (REQ-312).
///
/// `startRad` and `sweepRad` are measured in the arc's own frame, `ucs::FromNormal(centre, normal)`,
/// and that frame is rebuilt from the normal -- so a transform that moves the normal generally turns
/// the frame by a further rotation about it. The world-XY angle rules (add the rotation; reflect the
/// angle across the mirror line) track the frame only while the frame IS world XY, which is to say
/// only while the arc is flat. Off that plane they leave an arc with the right centre, the right
/// radius and the right plane, swept from the wrong place.
///
/// That was ASSUMPTION-3 in TASK-159 -- that the sweep rule and the normal rule agree -- and it is
/// wrong. Mirroring a half circle standing on the wall y = 0 across the world line y = x should give
/// one standing on x = 0 with its ends at (0, 190, 0) and (0, 210, 0); with the angle reflected in
/// world XY its ends come out at (0, 200, -10) and (0, 200, 10) instead: the same circle, turned a
/// quarter turn inside its own plane.
///
/// So the angle is not transformed at all. \p anchorWorld is where a KNOWN point of the arc has
/// moved to, and the new start angle is measured from it: for a rotation the moved START point; for
/// a reflection the moved END point, because a mirror reverses the traversal and the flat rule
/// already names that point as the new start.
///
/// A flat arc is left untouched, so its caller's existing arithmetic stands bit for bit.
inline void CadReanchorArcStart(CadArc* a, const ray3d::Vec3& anchorWorld) {
  if (!a || IsFlatNormal(a->nx, a->ny, a->nz))
    return;
  const ucs::Point2D p = ucs::WorldToPlane(CurvePlane(*a), anchorWorld);
  a->startRad = std::atan2(p.y, p.x);
}

/// The world point at \p angleRad on \p a, through the arc's own plane.
///
/// The anchor \ref CadReanchorArcStart wants, taken BEFORE the transform: on a tilted arc this is
/// not the point the XY parametrisation names, so a caller that reaches for `cx + r*cos(t)` here
/// re-anchors the arc onto a point it never passed through.
[[nodiscard]] inline ray3d::Vec3 CurveWorldPointOnArc(const CadArc& a, double angleRad) {
  return CurvePointAt(CurvePlane(a), static_cast<double>(a.r), angleRad);
}

/// An arc's two endpoints, resolved through its own plane.
///
/// The pair REQ-312's acceptance conditions are written about, and what the endpoint snap offers.
inline void CurveEndpointsWorld(const CadArc& a, ray3d::Vec3* outStart, ray3d::Vec3* outEnd) {
  const ucs::Ucs plane = CurvePlane(a);
  const double r = static_cast<double>(a.r);
  if (outStart)
    *outStart = CurvePointAt(plane, r, static_cast<double>(a.startRad));
  if (outEnd)
    *outEnd = CurvePointAt(plane, r, static_cast<double>(a.startRad) + static_cast<double>(a.sweepRad));
}

/// The three grip positions of \p a in grip-index order (centre, start, end), through the arc's own plane: a
/// mirrored arc's ends are not where its angles would put them in plan (issue #1908).
inline void ArcGripPoints(const CadArc& a, ray3d::Vec3 out[3]) {
  out[0] = {a.cx, a.cy, a.z};
  CurveEndpointsWorld(a, &out[1], &out[2]);
}

/// An ellipse: centre + major-axis vector (semi-major length = |majV|) + minor/major ratio (0,1],
/// in the plane its normal names.
struct CadEllipse {
  double cx = 0.0;
  double cy = 0.0;
  /// Major-axis vector (its length is the semi-major axis) and the minor/major ratio.
  ///
  /// Read in the ellipse's OWN plane (\ref CurvePlane), the way \ref CadArc::startRad is: for the
  /// flat case that plane's axes ARE world X and Y, so this is the same pair of numbers it has
  /// always been, and a flat ellipse is bit-identical through save and reload (GitHub #531).
  double majVx = 1.0;
  double majVy = 0.0;
  double ratio = 0.5;
  /// Elevation of the ellipse's CENTRE (REQ-057 / ADR-025) — absolute (ADR-025 D2), always 0 in
  /// paper space (ADR-025 (g)). Same rationale as \ref CadArc::z; on a tilted ellipse it is the
  /// centre's own height, not one every point shares.
  double z = 0.0;
  /// Plane normal (REQ-312's rule, extended to the ellipse by GitHub #531). World +Z is the flat
  /// case — every ellipse that existed before this field — and `ucs::FromNormal` maps a +Z normal
  /// onto the world X and Y axes exactly, so nothing flat moves. A tilted ellipse lies in
  /// `ucs::FromNormal({cx, cy, z}, {nx, ny, nz})`: the Arbitrary Axis Algorithm, so a DXF consumer
  /// rebuilding the frame from group 210 lands on the same points. Paper space stays flat.
  double nx = 0.0;
  double ny = 0.0;
  double nz = 1.0;
  /// The span actually drawn, measured in the ellipse's own parametrisation from its major axis
  /// (GitHub #520 follow-up: a tilted cut that runs off the end of a pipe is an elliptical ARC plus
  /// a chord). A full turn — `startRad = 0`, `sweepRad = 2*pi` — is every ellipse that existed
  /// before this field, so nothing closed moves, and `EllipseIsFullTurn` is the one test for it.
  ///
  /// The same pair DXF states in groups
  /// 41 and 42.
  double startRad = 0.0;
  double sweepRad = 6.28318530717958647692;
};

/// The plane an ellipse lies in (GitHub #531) — the same frame, at its centre.
[[nodiscard]] inline ucs::Ucs CurvePlane(const CadEllipse& e) {
  return CurvePlane(static_cast<double>(e.cx), static_cast<double>(e.cy), static_cast<double>(e.z),
                    static_cast<double>(e.nx), static_cast<double>(e.ny), static_cast<double>(e.nz));
}

/// The world point at parameter \p t (radians) on \p e, through the ellipse's own plane.
///
/// `centre + majV·cos t + minorV·sin t`, with both axes taken in that plane — so for a flat ellipse
/// this is the world XY arithmetic it has always been, and for a tilted one it is the same curve
/// stood up. The one place an ellipse is turned into points, so render, pick and snap cannot
/// disagree about where it runs.
[[nodiscard]] inline ray3d::Vec3 EllipseWorldPointAt(const CadEllipse& e, double t) {
  const ucs::Ucs plane = CurvePlane(e);
  const double mx = static_cast<double>(e.majVx);
  const double my = static_cast<double>(e.majVy);
  const double r = static_cast<double>(e.ratio);
  const double c = std::cos(t);
  const double s = std::sin(t);
  // The minor axis is the major turned a quarter turn IN THE PLANE, scaled by the ratio.
  const double u = mx * c - my * r * s;
  const double v = my * c + mx * r * s;
  return ucs::PlaneToWorld(plane, ucs::Point2D{u, v});
}

/// Whether \p e lies flat in world XY — the case every ellipse was before GitHub #531, and the one
/// the paper space, DXF-elevation and plan-view paths are allowed to assume.
[[nodiscard]] inline bool EllipseIsFlat(const CadEllipse& e) { return IsFlatNormal(e.nx, e.ny, e.nz); }

/// Whether \p e is a closed ellipse — every ellipse before the arc span existed, and the case the
/// area, the closed-outline draw and the `internal document payload`/DXF byte-stability all key off.
[[nodiscard]] inline bool EllipseIsFullTurn(const CadEllipse& e) {
  return std::fabs(std::fabs(static_cast<double>(e.sweepRad)) - 6.283185307179586) < 1e-6;
}

/// The angle at \p t in [0, 1] along \p e's drawn span — a full ellipse walks the whole turn, an
/// elliptical arc only the part it was cut to.
[[nodiscard]] inline double EllipseSpanAngleAt(const CadEllipse& e, double t) {
  return static_cast<double>(e.startRad) + static_cast<double>(e.sweepRad) * t;
}

/// The ellipse through centre + \p major cos t + \p minor sin t for t from \p from to \p to, all in world axes, whatever
/// angle the two make: a stretched block turns an ellipse's axes into directions that are no longer square to each other.
/// \p centre is in the drawing's own coordinates. False when the two are in line, which is no ellipse.
[[nodiscard]] inline bool EllipseFromAxes(const ray3d::Vec3& centre, ray3d::Vec3 major, ray3d::Vec3 minor, double from, double to,
                                          CadEllipse* out) {
  constexpr double kTurn = 6.28318530717958647692;
  double sweep = std::fmod(to - from, kTurn);
  if (sweep < 0.0) sweep += kTurn;
  const bool whole = sweep < 1e-9 || kTurn - sweep < 1e-6;
  const double mm = ray3d::Dot(major, major), nn = ray3d::Dot(minor, minor), mn = ray3d::Dot(major, minor);
  // Square and longest first already: leave the numbers exactly as they came.
  if (std::fabs(mn) > 1e-12 * std::sqrt(mm * nn) || nn > mm * (1.0 + 1e-12)) {
    const double turn = 0.5 * std::atan2(2.0 * mn, mm - nn);
    const ray3d::Vec3 m = major, n = minor;
    major = ray3d::Add(ray3d::Scale(m, std::cos(turn)), ray3d::Scale(n, std::sin(turn)));
    minor = ray3d::Add(ray3d::Scale(m, -std::sin(turn)), ray3d::Scale(n, std::cos(turn)));
    from -= turn;
  }
  ray3d::Vec3 normal = ray3d::Cross(major, minor);
  const double size = ray3d::Length(normal);
  if (!(size > 1e-24) || !std::isfinite(size)) return false;
  normal = ray3d::Scale(normal, 1.0 / size);
  if (std::fabs(normal.x) + std::fabs(normal.y) < 1e-12) {
    if (normal.z < 0.0) from = -(from + sweep);  // seen from below it runs the other way
    normal = {0.0, 0.0, 1.0};
  }
  CadEllipse e;
  e.cx = centre.x;
  e.cy = centre.y;
  e.z = centre.z;
  e.nx = normal.x;
  e.ny = normal.y;
  e.nz = normal.z;
  const ucs::Ucs plane = CurvePlane(e);
  e.majVx = ray3d::Dot(major, plane.xAxis);
  e.majVy = ray3d::Dot(major, plane.yAxis);
  e.ratio = ray3d::Length(minor) / ray3d::Length(major);
  if (!whole) {
    e.startRad = from;
    e.sweepRad = sweep;
  }
  *out = e;
  return true;
}

/// Whether \p e offers grips at all, and \ref EllipseGripPoints their three world positions: the
/// centre, the major-axis endpoint and the minor-axis endpoint (GitHub #531).
///
/// One helper because four places ask — the grip hit test in `CadCommands.cpp`, the hover hit test
/// and both grip draws in `CadUi.cpp` — and a handle drawn anywhere but where it is grabbed is worse
/// than no handle at all. A flat ellipse's three points are the world XY arithmetic they have always
/// been; a tilted one's stand in its own plane.
///
/// A part-drawn ellipse (a section's elliptical arc) offers none: an axis endpoint need not lie on
/// the drawn span, so an axis grip there is a handle in empty space — the exact fault this pass
/// removed. Endpoint grips for an elliptical arc are their own slice.
[[nodiscard]] inline bool EllipseHasGrips(const CadEllipse& e) {
  return EllipseIsFullTurn(e) && std::hypot(static_cast<double>(e.majVx), static_cast<double>(e.majVy)) > 1e-12;
}

/// The three grip positions of \p e in world space, in grip-index order (centre, major, minor).
/// Only meaningful when \ref EllipseHasGrips is true.
inline void EllipseGripPoints(const CadEllipse& e, ray3d::Vec3 out[3]) {
  constexpr double kHalfPi = 1.57079632679489661923;
  out[0] = ray3d::Vec3{static_cast<double>(e.cx), static_cast<double>(e.cy), static_cast<double>(e.z)};
  // t = 0 is the major-axis endpoint and t = pi/2 the minor one, which for a flat ellipse are
  // exactly `centre + majV` and `centre + perp(majV) * ratio`.
  out[1] = EllipseWorldPointAt(e, 0.0);
  out[2] = EllipseWorldPointAt(e, kHalfPi);
}

/// One named sub-range of a mesh — a single object from the imported model (REQ-063).
///
/// Parts exist so an imported model keeps its structure: a pipe run stays distinguishable from a
/// valve, and each carries the base colour its source material declared. They are a *drawing*
/// division, not a selection one — see \ref CadMesh.
struct CadMeshPart {
  std::string name;
  int indexBegin = 0;  ///< First index into CadMesh::indices.
  int indexCount = 0;  ///< Number of indices (a multiple of 3).
  float r = 0.78f;
  float g = 0.78f;
  float b = 0.78f;
};

/// An imported triangle mesh (REQ-063 / ADR-026 (c)) — **reference geometry, never authored here**.
///
/// No command creates one, no grip moves a vertex. DWG export writes triangles as `POLYLINE_PFACE`
/// (issue #611); DXF export remains excluded. It participates in layers, selection, erase and extents.
///
/// **Held as `shared_ptr<const CadMesh>`** by both the live state and every undo snapshot
/// (architecture §11.5 as amended 2026-08-12). That is not an optimisation detail — it is what
/// makes the entity affordable at all: snapshots deep-copy every other geometry store, 50 frames
/// deep, so a 2M-triangle mesh would otherwise cost ~2.6 GB of undo stack and be re-copied by every
/// unrelated edit. Immutability is the precondition for that sharing, so a mesh is *replaced*,
/// never modified in place.
struct CadMesh {
  /// Interleaved x,y,z — architecture §11.8, the same convention as every other geometry store.
  std::vector<float> vertsXyz;
  /// One unit normal per vertex, parallel to \ref vertsXyz (stride 3, same vertex count).
  std::vector<float> normalsXyz;
  /// Triangle list. `uint32_t` because REQ-063's 2M-triangle ceiling is 6M indices — well past
  /// what 16-bit indices could address, and the acceptance says so explicitly.
  std::vector<std::uint32_t> indices;
  std::vector<CadMeshPart> parts;
  /// Source file the model came from, for the Properties panel and the log.
  std::string sourceName;

  [[nodiscard]] int vertexCount() const { return static_cast<int>(vertsXyz.size() / 3); }
  [[nodiscard]] int triangleCount() const { return static_cast<int>(indices.size() / 3); }
};

/// A laser-scan point cloud (REQ-171 / ADR-042 (a)) — **reference geometry, never authored here**.
///
/// No command creates or grip-edits a cloud, it is not a TIN definition source (REQ-068 D4), and
/// it is excluded from DXF/DWG export (no native point-cloud object in the R2004/R2000 subset
/// GoSurvey writes) — the exclusion is logged by name, same as \ref CadMesh's ADR-026 (c)
/// precedent. It participates in layers, selection, erase and extents like any other entity.
///
/// **Held as `shared_ptr<const CadPointCloud>`** by both the live state and every undo snapshot,
/// for the same reason as \ref CadMesh and \ref CadTin (architecture §11.5): a scan can be
/// hundreds of millions of points, so sharing an immutable payload is the only way an unrelated
/// edit does not re-copy it into every undo frame.
///
/// Only the points **currently resident from the out-of-core octree** (ADR-060) live here — a
/// cloud's full extent and point count come from the octree/`.gscloud` cache
/// (`src/util/pointcloudoctree.hpp`), not from this struct holding every point in memory.
struct CadPointCloud {
  /// A bounded **preview** sample, already placed (\ref placement) — architecture §11.8 interleaved x,y,z, local storage +
  /// `worldDocumentOrigin` (REQ-101) — used for extents, selection depth, `internal document payload` persistence, and
  /// the DXF/DWG exclusion count. **Not** the whole cloud: ADR-060's out-of-core cache
  /// (`cloudCachePath`/`octree` below) is what the LOD renderer actually pages full-density point
  /// data from. Kept bounded (see `ImportPointCloudE57`'s preview cap) so this immutable struct
  /// itself stays cheap to hold, exactly like every other field's shared-payload reasoning below.
  std::vector<double> pointsXyz;
  /// Per-point RGB, 0..1, parallel to \ref pointsXyz (stride 3, same point count). Empty when the
  /// source scan carries no colour — never a placeholder value.
  std::vector<float> colorsRgb;
  /// Per-point intensity, parallel to \ref pointsXyz (stride 1, same point count). Empty when the
  /// source scan carries no intensity channel.
  std::vector<float> intensity;
  /// ASPRS class of each preview point after the \ref view 's edits. Empty when neither has any.
  std::vector<std::uint8_t> classes;
  /// The classes the preview points came with, before the edits. Empty when the scan has none.
  std::vector<std::uint8_t> sourceClasses;
  /// Clips, classes and thinning (issue #1953); null for the whole scan. \ref pointsXyz, \ref octree and every read of
  /// the cache already leave out what it hides, so nothing else has to know about it.
  std::shared_ptr<const pointcloud::ScanView> view;
  /// The preview points the view hides, placed as \ref pointsXyz is and with the classes they came with. Kept only to
  /// bring them back: no reader of the cloud looks here.
  pointcloud::PointSet hiddenPreview;
  /// About how many points of the scan the \ref view shows; 0 without a view, or when it was not worked out.
  std::int64_t shownPointCount = 0;
  /// The view shows too little for the sample to have any of it, so \ref pointsXyz was read from the cache instead. The
  /// sample is then all in \ref hiddenPreview.
  bool previewFromLeaves = false;
  /// The sample is the points `pointcloud::InSample` picks, so thinning it agrees with thinning the scan. False in
  /// drawings from before that.
  bool prioritySample = false;
  /// The preview does not match what the cache gives through \ref view, and is to be read again: see
  /// \ref TickPointCloudRefresh.
  bool sampleStale = false;
  /// Absolute path to the source scan file (E57/LAS/LAZ/PTS/PTX), for the Properties panel and log.
  std::string sourcePath;
  /// Absolute path to the `.gscloud` sidecar cache (ADR-060) this cloud was built from — empty for
  /// a cloud with no out-of-core cache (a future increment reading a small format directly, or a
  /// `internal document payload`-persisted cloud from before this field existed). The renderer's LOD path is a no-op
  /// without one; the cloud still displays via \ref pointsXyz alone in that case.
  std::string cloudCachePath;
  /// The cache's octree structure (small — thousands of nodes, not the point data itself; ADR-060
  /// "OpenCache field reuse" note applies to leaf `pointIndexBegin` here too). Empty when
  /// \ref cloudCachePath is empty.
  pointcloud::Octree octree;
  /// Total point count in the source scan (from the cache header) — may exceed
  /// `pointsXyz.size() / 3`, which is only the preview sample's count.
  std::int64_t totalPointCount = 0;
  /// `pointcloudcache::ScanVersion` of the cache; 0 when it is not known, as in a drawing from before this was kept.
  std::uint64_t scanVersion = 0;
  /// Where the cache's coordinates sit in the drawing (issue #1700; AutoCAD POINTCLOUDEX groups 12
  /// and 210/211/212). MOVE, ROTATE, ROTATE3D and SCALE change this and \ref pointsXyz, never the
  /// cache: every reader of the cache maps its points through it. Identity for a new cloud.
  pointcloud::Placement placement;

  [[nodiscard]] int pointCount() const { return static_cast<int>(pointsXyz.size() / 3); }
  [[nodiscard]] bool hasColor() const { return !colorsRgb.empty(); }
  [[nodiscard]] bool hasIntensity() const { return !intensity.empty(); }
  [[nodiscard]] bool hasOutOfCoreCache() const { return !cloudCachePath.empty(); }
};

/// The triangulation of a TIN surface (REQ-068 / ADR-028 (a)) — the large, **immutable** half.
///
/// Held as `shared_ptr<const CadTin>` by both the live state and every undo snapshot, exactly as
/// \ref CadMesh is and for the same reason (architecture §11.5, amended 2026-08-12).
/// `DrawingGeometrySnapshot` deep-copies every geometry array across 50 frames, so a by-value TIN at
/// REQ-100's surface density (~200k triangles) would cost roughly 7 MB per frame — ~350 MB of undo
/// stack, **re-paid every time an unrelated edit happens**, because drawing a line copies the whole
/// model with it. That is the trap TASK-041 found for meshes; here it was designed out in advance.
///
/// "Editing" a surface means **replacing this pointer** with a freshly built triangulation, never
/// writing through it — which is the condition the §11.5 exemption rests on.
struct CadTin {
  /// Interleaved x,y,z (architecture §11.8). X/Y are local storage coordinates (world = local +
  /// worldDocumentOrigin); Z is absolute, per ADR-025 D2 — the same convention as every other store.
  /// `double` (Phase G, issue #453, ADR-054): authoritative TIN/surface vertex geometry, so it holds
  /// REQ-101's ±0.002 ft; the `float` narrowing moves to the GPU-upload boundary (ADR-054 (b)).
  std::vector<double> vertsXyz;
  /// Triangle list, 3 indices per triangle, counter-clockwise. `uint32` to match \ref CadMesh and to
  /// leave headroom well past REQ-100's ~200k-triangle surface profile.
  std::vector<std::uint32_t> indices;

  [[nodiscard]] int vertexCount() const { return static_cast<int>(vertsXyz.size() / 3); }
  [[nodiscard]] int triangleCount() const { return static_cast<int>(indices.size() / 3); }
};

/// How a boundary ring affects the surface it is applied to (REQ-069). Mirrors
/// \c TinBoundaryKind in `util/tinbuild.hpp` field-for-field — kept as a separate local type rather
/// than an include of it, the same reason \ref CadTin mirrors `TinBuildResult`'s layout instead of
/// including `tinbuild.hpp`: this header stays dependency-free (§11.4), and the conversion is one
/// `switch` at the one call site that needs both types (`BuildSurfaceFromSources`).
enum class CadBoundaryKind : std::uint8_t { Outer, Hide, Show, Clip, Mask };

/// A boundary ring referenced by stable entity id (REQ-076) — must resolve to a **closed** polyline.
struct CadSurfaceBoundary {
  std::uint64_t entityId = 0;
  CadBoundaryKind kind = CadBoundaryKind::Outer;
  /// What the user called it, for the Surface Manager's definition tree (REQ-075). Optional and
  /// purely descriptive — the entity id is the identity, never this. Empty is normal.
  std::string name;
};

/// A breakline referenced by stable entity id (REQ-076) — a Line or a Polyline in the drawing.
///
/// A struct rather than a bare id so it can carry the description the Add Breaklines dialog collects
/// (REQ-075), mirroring \ref CadSurfaceBoundary. `internal document payload` writes these as objects and still reads the
/// original `breaklineIds` array of bare numbers, so a drawing saved before REQ-075 loads unchanged.
struct CadSurfaceBreakline {
  std::uint64_t entityId = 0;
  /// Descriptive only, like \ref CadSurfaceBoundary::name. Empty is normal.
  std::string description;
};

/// A surface-local decision for one crossing between two referenced breakline segments. The source
/// linework remains untouched; the definition re-applies the decision at the matching XY crossing.
struct CadSurfaceCrossingCorrection {
  enum class Kind : std::uint8_t { Higher, Lower, Average, Custom, TrimA, TrimB };
  std::uint64_t entityA = 0;
  std::uint64_t entityB = 0;
  double x = 0.0, y = 0.0;  ///< Drawing-local crossing coordinate.
  double customElevation = 0.0;
  Kind kind = Kind::Average;
};

/// Saved existing-ground profile and its placed graph view (REQ-513). Source references are stable
/// drawing entity ids; sampled gaps remain explicit as NaN elevations.
struct CadSurfaceProfile {
  std::uint64_t id = 0;
  std::string name;
  std::uint64_t surfaceId = 0;
  std::uint64_t alignmentId = 0;
  double sampleInterval = 10.0;
  double viewX = 0.0, viewY = 0.0, horizontalScale = 1.0, verticalScale = 1.0;
  std::vector<double> stations;
  std::vector<double> elevations;
  std::vector<std::uint64_t> viewEntityIds;
  std::string sourceStatus; ///< transient missing-source report, regenerated from stable source IDs
};

/// Per-feature-line descriptive data (REQ-087), one entry per line, parallel to
/// \c featureLineAttrs.
///
/// Kept out of \c EntityAttributes deliberately (ADR-035 (c)): that struct is clipboard-copied and
/// DXF-exported, and a feature line's name has no meaning in either place.
/// The editable inputs a GRADING result keeps (REQ-398, issue #997), so the daylight line can be
/// reopened and rebuilt rather than redrawn. Sources are held by stable entity id (REQ-076), never
/// by index or name, so a deleted source resolves to nothing instead of to whatever took its place.
struct CadGradingDefinition {
  enum class Target : std::uint8_t { Surface, Distance, AbsoluteElevation, RelativeElevation };
  std::uint64_t baselineId = 0;  ///< the baseline feature line
  std::uint64_t surfaceId = 0;   ///< the target surface
  double cutRun = 2.0;           ///< run of run:rise where the baseline sits below ground
  double fillRun = 3.0;          ///< ...and above it
  bool sideLeft = true;          ///< outward side for an open baseline; unused when it is closed
  Target target = Target::Surface;
  double targetValue = 0.0;      ///< width, absolute elevation, or relative elevation
  double distanceGradePercent = 0.0; ///< signed grade for Distance targets
};

/// Drawing-local named grading criteria. Deliberately excludes baseline/result identities so the
/// saved values can be applied to a new baseline and produce an independent result.
struct CadGradingPreset {
  std::string name;
  std::uint64_t targetSurfaceId = 0;
  double cutRun = 2.0;
  double fillRun = 3.0;
  bool sideLeft = true;
  CadGradingDefinition::Target target = CadGradingDefinition::Target::Surface;
  double targetValue = 0.0;
  double distanceGradePercent = 0.0;
};

struct CadFeatureLineInfo {
  std::string name;         ///< What the user called it. Not required to be unique.
  std::string description;
  /// Optional outgoing XY arc bulge per vertex, indexed relative to this feature line.
  std::vector<double> segmentBulges;
  /// Provenance from the Civil DWG: source surface and original offsets per vertex.
  /// The editable feature line stores the evaluated absolute elevations separately.
  std::uint64_t relativeSurfaceHandle = 0;
  std::string relativeSurfaceName;
  std::vector<std::optional<double>> relativeElevations;
  [[nodiscard]] double bulgeAt(size_t vertex) const {
    return vertex < segmentBulges.size() ? segmentBulges[vertex] : 0.0;
  }
  /// Present only on a GRADING result. Absent means an ordinary feature line, which is what every
  /// drawing saved before issue #997 loads as.
  std::optional<CadGradingDefinition> grading;
  /// REQ-498.2: the alignment this line was made from, and how it was sampled and given elevations. Zero id = an ordinary line.
  std::uint64_t sourceAlignmentId = 0;
  double sampleInterval = 10.0;   ///< Drawing units between stations along the alignment (REQ-498.1).
  double chordTolerance = 0.01;   ///< Largest allowed chord sagitta on a curve, drawing units.
  bool hasSurface = false;        ///< True: Z comes from surfaceName (REQ-497). False: Z is constantZ.
  std::string surfaceName;
  double constantZ = 0.0;
};

/// One row of a feature line's elevation table (REQ-088).
///
/// **Derived, never stored** — ADR-035 (e): "Storing a grade would create a second source of truth
/// for the same elevation, and the two would disagree the moment geometry moved." Every field below
/// is recomputed from the vertex chain each time the table is asked for, so moving the line in plan
/// changes the stations and grades with no explicit invalidation anywhere.
struct FeatureLineElevRow {
  int    vertexIndex = 0;             ///< 0-based index within this feature line
  bool   isElevationPoint = false;    ///< a flagged vertex rather than a PI (ADR-035 (a))
  double station = 0.0;               ///< cumulative PLAN distance from the first point
  double  elevation = 0.0;
  double lengthAhead = 0.0;           ///< plan distance to the next point; 0 at an open line's end

  /// Grade over the segment behind / ahead, as a percentage: rise / plan-run x 100, matching what
  /// SURFELEV (REQ-074) already reports.
  ///
  /// **NaN, not 0, where there is no such segment.** The first point of an open line has no grade
  /// back at all, and reporting that as "0.00%" would read as "level" — a statement about the
  /// ground that happens to be false. Callers test with std::isnan and print a dash.
  double gradeBackPct = 0.0;
  double gradeAheadPct = 0.0;
};

/// A point file a surface reads its points from directly (REQ-086) — a LINK, not an import: the file
/// is re-read on every rebuild and its points never become drawing survey points.
///
/// The layout travels with the path because a point file does not describe its own column order, and
/// a link that guessed would silently swap northing for easting on reload. Same reason
/// \c skipFirstRow is stored rather than re-detected.
struct CadSurfacePointFile {
  std::string path;             ///< As the user gave it. Resolved at rebuild time, never cached.
  int  layoutIndex = 0;         ///< Index into \c SurveyCsvLayoutFromUiIndex — the REQ-083 layouts.
  bool skipFirstRow = false;    ///< The file has a header row.
};

enum class SurfaceKind : std::uint8_t { Tin, Grid, TinVolume, GridVolume, Corridor };

/// REQ-404: one member's baked grading strips, in drawing-local XYZ. Separate snapshots
/// preserve unchanged members when the group membership changes.
struct CadGradingGroupMember {
  std::uint64_t gradingId = 0;
  // Immutable baked geometry is shared by drawing/undo snapshots; replacing a member installs
  // new strips without copying every coordinate into every snapshot.
  std::shared_ptr<const std::vector<std::vector<double>>> strips;
  bool infill = false;
  /// ADR-0019: how Grading Optimization may move this member. Auto is Shift for a flat member and Shift + tilt
  /// for a sloped one. An infill whose boundary is a grading's baseline or daylight line follows that grading's
  /// mode and edge, since the two are one feature.
  enum class Mode : std::uint8_t { Auto, Fixed, Shift, ShiftTilt };
  /// Slope: the daylight grading re-runs to the ground as the member moves. Hard: the footprint stays put (a wall
  /// or curb); the member moves whole.
  enum class Edge : std::uint8_t { Slope, Hard };
  Mode mode = Mode::Auto;
  Edge edge = Edge::Slope;
  /// Editable spot elevations inside an infill, as drawing-local XYZ triples.
  std::shared_ptr<const std::vector<double>> spots;
  /// Marked runoff exits as drawing-local XY endpoint pairs. A shed point has coincident endpoints.
  std::vector<std::array<double, 4>> outlets;
  /// Issue #1784 / ADR-0020: ridge and valley feature lines inside an infill, baked as open drawing-local XYZ
  /// polylines like the strips; breaklineIds is parallel and names the drawing's lines a refresh re-reads.
  std::shared_ptr<const std::vector<std::vector<double>>> breaklines;
  std::vector<std::uint64_t> breaklineIds;
  size_t valleyLines = 0;  ///< the first valleyLines of breaklines are valleys; the rest are ridges
};

/// Issue #1783 / ADR-0019: a drain, a point the finished grade must meet at its rim. Grading Optimization holds a
/// Fixed rim where it is (a lock) and keeps a Free rim within its range when it has one. A sump sits sumpDepthFt
/// below the grade around it, out to sumpRadiusFt; with no sump the rim meets the grade. Owned by the drawing.
struct CadDrain {
  enum class Rim { Free, Fixed };
  std::string name;
  double x = 0.0, y = 0.0;  ///< drawing-local
  Rim rim = Rim::Free;
  double rimFt = 0.0;  ///< Fixed: the rim elevation
  bool hasRange = false;  ///< Free: the rim stays within [rimMinFt, rimMaxFt]
  double rimMinFt = 0.0, rimMaxFt = 0.0;
  double sumpDepthFt = 0.0, sumpRadiusFt = 0.0;  ///< 0: no sump
};

/// Issue #1783 / ADR-0019: a vertex of a group member's line held at its drawn elevation (a called spot elevation).
/// Grading Optimization never moves the member it is on. Found by plan position, which optimization never changes;
/// a lock whose vertex an edit has removed is refused until it is unlocked.
struct CadGradingVertexLock {
  std::uint64_t lineId = 0;
  double x = 0.0, y = 0.0;  ///< drawing-local
};

/// Issue #1784 / ADR-0020: a drainage area. Drainage regrades the points inside closed feature line \ref lineId to
/// drain only to drain \ref drain; naming a member's own boundary sends the whole member there.
struct CadGradingDrainageArea {
  std::uint64_t lineId = 0;
  std::string drain;
};

/// Issue #1783 / ADR-0019: a rule Grading Optimization judges each answer by. A Must rule has to hold; a Should rule
/// is kept when it can be. Members and lines are named by feature line id; points are drawing-local.
struct CadGradingRule {
  enum class Kind : std::uint8_t {
    Slope,      ///< every triangle of member a slopes between v1 and v2 percent
    Fall,       ///< member a falls toward (x1, y1), or drain `drain`, within v1 degrees
    Elevation,  ///< the grade at (x1, y1) is v1
    Range,      ///< the grade at (x1, y1) is between v1 and v2
    Below,      ///< member a sits at least v1 ft below member b: where they are closest, or at (x1,y1) and (x2,y2)
    Depth,      ///< member a cuts or fills no deeper than v1 ft
    Grade,      ///< no segment of feature line a is steeper than v1 percent
    Cross,      ///< the grade square to feature line a is no steeper than v1 percent
    Same,       ///< the grade at (x1, y1) and at (x2, y2) is the same
    Drain,      ///< no low area on the group holds water (the ponding check); drains let water out
    Flow,       ///< issue #1784: water from every point of member a reaches a drain or a marked outlet
    Valley,     ///< issue #1784: every ridge-and-valley valley line falls at least v1 percent
  };
  Kind kind = Kind::Drain;
  bool must = true;
  std::uint64_t a = 0, b = 0;
  double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
  double v1 = 0.0, v2 = 0.0;
  bool points = false;  ///< Below: measured between (x1, y1) and (x2, y2) rather than where the members are closest
  std::string drain;    ///< Fall: the drain to fall toward, by name, instead of (x1, y1)
};

/// ADR-0019: the words a member's mode, its edge and a rule's kind are typed and saved as, and how a report says
/// them. One table each, shared by the commands and the drawing file.
struct CadGradingModeName {
  CadGradingGroupMember::Mode mode;
  const char* word;   ///< typed and saved
  const char* label;  ///< reported
};
inline constexpr CadGradingModeName kGradingModeNames[] = {
    {CadGradingGroupMember::Mode::Auto, "auto", "auto"},
    {CadGradingGroupMember::Mode::Fixed, "fixed", "fixed"},
    {CadGradingGroupMember::Mode::Shift, "shift", "shift"},
    {CadGradingGroupMember::Mode::ShiftTilt, "tilt", "shift + tilt"}};
struct CadGradingEdgeName {
  CadGradingGroupMember::Edge edge;
  const char* word;
  const char* label;
};
inline constexpr CadGradingEdgeName kGradingEdgeNames[] = {{CadGradingGroupMember::Edge::Slope, "slope", "slope"},
                                                           {CadGradingGroupMember::Edge::Hard, "hard", "hard edge"}};
struct CadGradingRuleKindName {
  CadGradingRule::Kind kind;
  const char* word;
};
inline constexpr CadGradingRuleKindName kGradingRuleKindNames[] = {
    {CadGradingRule::Kind::Slope, "slope"}, {CadGradingRule::Kind::Fall, "fall"},
    {CadGradingRule::Kind::Elevation, "elevation"}, {CadGradingRule::Kind::Range, "range"},
    {CadGradingRule::Kind::Below, "below"}, {CadGradingRule::Kind::Depth, "depth"},
    {CadGradingRule::Kind::Grade, "grade"}, {CadGradingRule::Kind::Cross, "cross"},
    {CadGradingRule::Kind::Same, "same"}, {CadGradingRule::Kind::Drain, "drain"},
    {CadGradingRule::Kind::Flow, "flow"}, {CadGradingRule::Kind::Valley, "valley"}};

// Each table lists every value of its enum, in the enum's order, so a value is its own index.
constexpr bool GradingWordTablesInEnumOrder() {
  for (size_t i = 0; i < std::size(kGradingModeNames); ++i)
    if (static_cast<size_t>(kGradingModeNames[i].mode) != i) return false;
  for (size_t i = 0; i < std::size(kGradingEdgeNames); ++i)
    if (static_cast<size_t>(kGradingEdgeNames[i].edge) != i) return false;
  for (size_t i = 0; i < std::size(kGradingRuleKindNames); ++i)
    if (static_cast<size_t>(kGradingRuleKindNames[i].kind) != i) return false;
  return true;
}
static_assert(GradingWordTablesInEnumOrder(), "grading word tables must list each enum in its order");
static_assert(std::size(kGradingModeNames) == static_cast<size_t>(CadGradingGroupMember::Mode::ShiftTilt) + 1);
static_assert(std::size(kGradingEdgeNames) == static_cast<size_t>(CadGradingGroupMember::Edge::Hard) + 1);
static_assert(std::size(kGradingRuleKindNames) == static_cast<size_t>(CadGradingRule::Kind::Valley) + 1);

inline const CadGradingModeName& GradingModeName(CadGradingGroupMember::Mode mode) {
  return kGradingModeNames[static_cast<size_t>(mode)];
}
inline const CadGradingEdgeName& GradingEdgeName(CadGradingGroupMember::Edge edge) {
  return kGradingEdgeNames[static_cast<size_t>(edge)];
}
inline const char* GradingRuleKindWord(CadGradingRule::Kind kind) {
  return kGradingRuleKindNames[static_cast<size_t>(kind)].word;
}
/// False when \p word (lower case) names no mode, edge or rule kind.
inline bool ParseGradingModeWord(std::string_view word, CadGradingGroupMember::Mode* out) {
  for (const auto& n : kGradingModeNames)
    if (word == n.word) return *out = n.mode, true;
  return false;
}
inline bool ParseGradingEdgeWord(std::string_view word, CadGradingGroupMember::Edge* out) {
  for (const auto& n : kGradingEdgeNames)
    if (word == n.word) return *out = n.edge, true;
  return false;
}
inline bool ParseGradingRuleKindWord(std::string_view word, CadGradingRule::Kind* out) {
  for (const auto& n : kGradingRuleKindNames)
    if (word == n.word) return *out = n.kind, true;
  return false;
}

/// ADR-0019: a grading group's Grading Optimization settings, as last applied. Defaults match the typed command.
struct CadGradingOptimizeSettings {
  double toleranceFt3 = GoSurvey::Terrain::kGradingOptimizationToleranceFt3;  ///< target met within this
  double pondingMinDepthFt = GoSurvey::Terrain::kPondingMinDepthFt;           ///< shallower water is a puddle
  bool rigid = false;  ///< true: every member keeps its footprint and no source line moves
  double searchSeconds = GoSurvey::Terrain::kGradingSearchSeconds;  ///< the search keeps its best answer after this
  /// Issue #1784 / ADR-0020: after the search, regrade each Auto infill point by point so every point drains.
  bool drainage = false;
  double drainageSpacingFt = 10.0;   ///< the grid of interior points
  double drainageSmoothness = 0.5;   ///< 0 to 1: a smooth surface against less earthwork
};

/// The point clouds a surface is made from (issue #1953, ADR 0027). The surface keeps the few points it took from them, so
/// it is there without the scan; \ref readFrom tells when they no longer are what the scan shows.
struct CadSurfaceScan {
  enum class Thin : std::uint8_t {
    Tolerance,    ///< as few points as keep the surface within \ref tolerance of the scan
    EvenSpacing,  ///< one point every \ref spacing
  };
  static constexpr std::uint32_t kFewestMaxPoints = 100, kMostMaxPoints = 500'000;

  std::vector<std::uint64_t> cloudIds;  ///< entity ids; empty when the surface has nothing to do with a scan
  bool groundOnly = true;               ///< only points of class 2, or every one shown
  Thin thin = Thin::Tolerance;
  double tolerance = 0.0, spacing = 0.0;  ///< drawing units
  std::uint32_t maxPoints = 100'000;
  std::shared_ptr<const std::vector<double>> points;  ///< x,y,z in the local frame; null until read
  std::uint64_t readFrom = 0;   ///< `SurfaceScanFingerprint` of the clouds when \ref points was read
  bool changeReported = false;  ///< the user was told they have changed since; not saved

  [[nodiscard]] bool linked() const { return !cloudIds.empty(); }
};

/// A named TIN surface (REQ-068).
///
/// Small and copyable: the heavy triangulation hangs off a shared pointer, so copying a surface —
/// which every undo snapshot does — is a couple of strings and a refcount bump.
///
/// Surfaces are **not written to DXF**; **DWG** writes a built TIN as `POLYLINE_PFACE` (issue #611).
/// A surface without a triangulation stays in the export loss list (ADR-028 (f), REQ-201).
/// Grading groups additionally own per-member baked strips.
struct SurfaceAutoSpotSettings {
  bool enabled = false;
  bool highs = true, lows = true, gradeBreaks = true;
  double minimumRelief = 0.5;
  double minimumSlopeChangePercent = 2.0;
  double minimumSpacing = 10.0;
};

struct CadSurface {
  SurfaceAutoSpotSettings autoSpots;
  bool gradingGroup = false;
  /// REQ-514: a project data shortcut is a local read-only reference to another drawing's surface.
  bool dataShortcutReadOnly = false;
  std::string dataShortcutDrawing;  ///< safe project-relative source drawing path
  std::uint64_t dataShortcutSurfaceId = 0;
  /// REQ-508: viewport-only triangle reduction; source/query TIN data is never changed.
  bool reducedDisplayLod = false;
  std::vector<CadGradingGroupMember> gradingMembers;
  CadGradingOptimizeSettings gradingOptimize;  ///< meaningful only on a grading group
  std::vector<CadGradingVertexLock> gradingLocks;  ///< issue #1783: locked vertices, only on a grading group
  std::vector<CadGradingDrainageArea> gradingAreas;  ///< issue #1784: drainage areas, only on a grading group
  /// Issue #1783: the group's rules. Until GRADINGRULE first edits them (gradingRulesSet), a group has one: Must drain.
  std::vector<CadGradingRule> gradingRules;
  bool gradingRulesSet = false;
  std::string name;  ///< Unique within the drawing.
  SurfaceKind kind = SurfaceKind::Tin;
  std::string description;
  double gridOriginX = 0.0, gridOriginY = 0.0, gridSpacingX = 1.0, gridSpacingY = 1.0;
  int gridCols = 0, gridRows = 0;
  std::vector<double> gridZ;
  std::vector<std::pair<double, double>> swappedEdgePicks;
  std::vector<std::pair<double, double>> deletedEdgePicks;
  /// REQ-144: extra vertices in the local frame (world = local + origin), stored as x,y,z triples.
  /// `double` (Phase G, issue #453, ADR-054): feeds the TIN build directly, so it holds the same
  /// REQ-101 guarantee as `CadTin::vertsXyz`.
  std::vector<double> addedPointXyz;
  /// REQ-144: each pick removes the nearest remaining assembled input point at rebuild (local XY).
  std::vector<std::pair<double, double>> deletedPointPicks;
  /// REQ-150: replace nearest assembled point (from local XY) with to-XYZ (local).
  struct MovedPoint {
    double fromX = 0.0, fromY = 0.0;
    double toX = 0.0, toY = 0.0, toZ = 0.0;
  };
  std::vector<MovedPoint> movedPoints;
  std::vector<CadSurfaceBreakline> corridorFeatureLines;

  /// Names of the point groups supplying the surface's points (REQ-067).
  ///
  /// **By name, not by index** — a name is a stable identifier, so architecture §11.9 is satisfied,
  /// and it mirrors how a CadAnnotation references a text style (ADR-020). A name that no longer
  /// resolves is reported at build time rather than quietly producing an empty surface.
  std::vector<std::string> sourcePointGroups;

  /// Point files feeding the surface directly (REQ-086). Read on the UI thread during
  /// `ResolveSurfaceInputs`, never on the rebuild worker — the worker stays pure and touches neither
  /// \c AppCommandState nor the filesystem (architecture §8 rule 1).
  std::vector<CadSurfacePointFile> sourcePointFiles;

  CadSurfaceScan scan;

  /// Breaklines forcing a triangulation edge along them (REQ-069) — each a Line or a Polyline in the
  /// drawing, referenced by stable entity id (REQ-076, architecture §11.9), never by index. An id
  /// that no longer resolves at rebuild time is dropped from this list, not left dangling
  /// (`BuildSurfaceFromSources`) — REQ-069's "deleting a polyline used as a breakline removes it from
  /// the definition."
  std::vector<CadSurfaceBreakline> breaklines;
  /// Issue #1860 Slice 3: when true, every Field-to-Finish managed polyline whose code entry has
  /// `breakline == true` feeds this surface as a breakline automatically on every rebuild.
  bool fieldToFinishBreaklines = false;
  /// Issue #1860 Slice 3: when true, 3D Field-to-Finish ground/breakline shots (and uncoded shots)
  /// feed this surface automatically without requiring a separate point group.
  bool fieldToFinishPoints = false;
  /// Per-crossing elevation decisions or surface-local segment trims (REQ-509). These never edit
  /// the shared source entities and are applied during the next TIN rebuild.
  std::vector<CadSurfaceCrossingCorrection> crossingCorrections;

  /// Contour polylines as data sources (REQ-129) — same id/constraint path as breaklines, listed
  /// separately so the Surface Manager can show a Contours node.
  std::vector<CadSurfaceBreakline> contourSources;

  /// Boundary rings, applied in this exact order (REQ-069: "boundaries apply in definition order").
  /// Same dangling-id handling as \ref breaklineIds.
  std::vector<CadSurfaceBoundary> boundaries;

  /// Named \ref SurfaceStyle this surface is drawn with (REQ-070 / ADR-036 (d)).
  ///
  /// **By name, not by index**, like \ref sourcePointGroups above and for the same reason
  /// (architecture §11.9). Empty, or a name no longer in the table, resolves to "Standard" —
  /// REQ-070's "a surface whose style was deleted falls back to a default style rather than failing
  /// to draw", and also what every surface in every `internal document payload` written before this field existed reads as.
  std::string styleName;

  /// REQ-136: when both names are set this surface is a TIN volume surface (comparison minus
  /// base). Empty on an ordinary definition-driven TIN. Names, not indices (architecture §11.9).
  std::string volumeBaseName;
  std::string volumeComparisonName;

  [[nodiscard]] bool isVolumeSurface() const {
    return kind == SurfaceKind::TinVolume || kind == SurfaceKind::GridVolume || !volumeBaseName.empty() ||
           !volumeComparisonName.empty();
  }

  /// There are definition points that an edit can delete or move.
  [[nodiscard]] bool hasDefinitionPoints() const {
    return !sourcePointGroups.empty() || !sourcePointFiles.empty() || !addedPointXyz.empty() || scan.linked();
  }
  /// There is something to rebuild an ordinary TIN from. False for one imported as a fixed triangulation.
  [[nodiscard]] bool hasDefinition() const {
    return hasDefinitionPoints() || !breaklines.empty() || !contourSources.empty() || !boundaries.empty() ||
           !movedPoints.empty() || !corridorFeatureLines.empty() || fieldToFinishBreaklines || fieldToFinishPoints;
  }

  /// The built triangulation, or null when the surface has never been built.
  std::shared_ptr<const CadTin> tin;
  /// True for a triangulation imported from a Civil 3D DWG that has no definition to rebuild from. Tracked
  /// explicitly (and saved) so a locally built surface that lost its last source is never mistaken for one.
  bool importedFixedTin = false;

  /// What the last build did, kept for the UI and the log (REQ-201). Not persisted — a reload
  /// re-reports on the next build.
  std::string lastBuildMessage;

  /// The last rebuild was abandoned because a source could not be read (REQ-086) — the surface is
  /// showing an older triangulation than its definition describes.
  ///
  /// Separate from \c builtAtRevision on purpose. That field is advanced even on this failure, so the
  /// per-frame tick does NOT re-open a missing file sixty times a second; the retry happens on the
  /// next drawing change or an explicit rebuild. Without this flag the surface would then read as
  /// "current", which is exactly the silence REQ-086 is trying to prevent. Not persisted, like
  /// \ref lastBuildMessage.
  bool lastBuildIncomplete = false;

  /// `cadGpuRevision` this surface was last built (or last attempted) against — REQ-069's dynamic
  /// rebuild. `cadGpuRevision` already increments on every drawing mutation (it is what drives the
  /// unsaved-changes indicator), so comparing against it needs no separate per-surface dirty flag and
  /// no new mark-dirty call site at every point/line/polyline mutation: `builtAtRevision !=
  /// cadGpuRevision` means "something changed since this surface was last built," whatever that
  /// something was. Not persisted — a reload always looks current until the next real edit.
  std::uint32_t builtAtRevision = 0xFFFFFFFFu;
  /// For a surface linked to a scan: what \ref tin was built from, so that a change elsewhere in the drawing does not
  /// triangulate all of it again. Not saved.
  std::uint64_t builtInputs = 0;

  [[nodiscard]] int vertexCount() const { return tin ? tin->vertexCount() : 0; }
  [[nodiscard]] int triangleCount() const { return tin ? tin->triangleCount() : 0; }
};

/// AutoCAD SCALE dictionary entry (issue #622). Ratio \p drawingUnits / \p paperUnits is model units per
/// plotted inch for that scale name (same units as the drawing's INSUNITS vs paper inches).
struct CadAnnotationScale {
  std::string name;
  double paperUnits = 1.0;
  double drawingUnits = 1.0;
};

/// AutoCAD LIGHT entity preserved from DWG import (REQ-385 / issue #624). GoSurvey does not evaluate
/// lighting in the viewport; these records exist for R2007+ DWG round-trip.
struct CadDwgImportedLight {
  std::string name;
  unsigned type = 2;  ///< 1 distant, 2 point, 3 spot (AutoCAD LIGHT type codes)
  bool on = true;
  unsigned colorRgb24 = 0xFFFFFFu;
  double intensity = 1.0;
  double posX = 0.0;
  double posY = 0.0;
  double posZ = 0.0;
  double targetX = 0.0;
  double targetY = 0.0;
  double targetZ = 0.0;
  double hotspotAngle = 0.0;
  double falloffAngle = 0.0;
};

/// One entry in AutoCAD's LIGHTLIST registry (REQ-386 / issue #715).
struct CadDwgImportedLightListEntry {
  std::string name;
};

/// Captured LIGHTLIST object from DWG import (REQ-386 / issue #715).
struct CadDwgImportedLightList {
  unsigned classVersion = 1;
  std::vector<CadDwgImportedLightListEntry> entries;
};

/// AutoCAD SUN dictionary object preserved from DWG import (REQ-385 / issue #624).
struct CadDwgImportedSun {
  bool on = true;
  unsigned colorRgb24 = 0xFFFFFFu;
  double intensity = 1.0;
  bool hasShadow = true;
  unsigned julianDay = 0;
  unsigned msecs = 0;
  bool isDst = false;
};

[[nodiscard]] inline double CadAnnotationScaleModelUnitsPerPlottedInch(const CadAnnotationScale& s) {
  if (s.paperUnits <= 0.0)
    return 0.0;
  return s.drawingUnits / s.paperUnits;
}

/// Status-bar / combo label for a SCALE dictionary entry (issue #622).
[[nodiscard]] inline std::string CadAnnotationScaleStatusLabel(const CadAnnotationScale& s) {
  if (!s.name.empty())
    return s.name;
  const double mup = CadAnnotationScaleModelUnitsPerPlottedInch(s);
  if (mup <= 0.0)
    return "Scale";
  char buf[64];
  std::snprintf(buf, sizeof(buf), "1:%.4g", mup);
  return buf;
}

/// A solid-filled region (ADR-011), imported from a SOLID-fill HATCH. Holds one or more closed boundary
/// loops in the same local coordinate frame as line geometry: loop 0 is the outer boundary, any further
/// loops are holes (islands). Rendered filled with even-odd rule in the GL pass and re-exported as a HATCH.
struct CadFilledRegion {
  /// Flat **x,y,z triplets** for all loops, concatenated (local storage coordinates for X/Y; Z is
  /// absolute — ADR-025 D2). Renamed from `verts` when Z was interleaved (REQ-057 / ADR-025 (a)): the
  /// rename is deliberate, so every site that assumed the old stride-2 layout fails to compile rather
  /// than silently reading a Y as an X. Z is always 0 for paper-space regions — a sheet is 2D (ADR-025 (g)).
  std::vector<double> vertsXyz;
  std::vector<int>   loopStart;  ///< Vertex index where each loop begins; loopStart[0]==0. Loop k spans
                                 ///< [loopStart[k], loopStart[k+1]) (last loop runs to vertsXyz.size()/3).
  /// Hatch pattern (REQ-043, ADR-018). Empty or "SOLID" → a solid fill (the ADR-011 behaviour). Otherwise a
  /// line pattern name ("ANSI31", "ANSI37", "NET") rendered as a clipped line family driven by angle + scale.
  /// Legacy/imported solid fills deserialize with an empty pattern, so they read back as SOLID.
  std::string patternName;
  double patternAngleDeg = 0.0;   ///< Extra rotation added to the pattern's base direction(s).
  double patternScale = 1.0;      ///< Multiplies the line spacing (larger = sparser).
  /// The hatch's plane normal, AutoCAD HATCH group 210 (issue #1700). +Z for every flat hatch, which
  /// is every hatch drawn in plan. A tilted hatch lays its pattern out in its own OCS (the Arbitrary
  /// Axis Algorithm frame), where \ref patternAngleDeg is measured, as AutoCAD does.
  double nx = 0.0;
  double ny = 0.0;
  double nz = 1.0;
  /// When true, pattern spacing follows viewport scale (issue #622).
  bool annotative = false;
  /// When non-empty, draw only at these SCALE dictionary names; empty = every scale (issue #622).
  std::vector<std::string> annotativeVisibleScaleNames;
  /// True when this region is a solid fill (no line pattern).
  bool isSolid() const { return patternName.empty() || patternName == "SOLID"; }
  /// Vertex count of loop \p k.
  int loopCount(size_t k) const {
    const int begin = loopStart[k];
    const int end = (k + 1 < loopStart.size()) ? loopStart[k + 1] : static_cast<int>(vertsXyz.size() / 3);
    return end - begin;
  }
};

/// ADR-054 (a)/(b): coordinate stores are `double` until the single authorized narrowing point at
/// GPU vertex-buffer assembly (ViewportRenderer). A reintroduced `float` here silently reopens the
/// ~0.008 ft quantization REQ-101 tightened away; catch it at compile time (TASK-228 Phase D).
static_assert(std::is_same_v<decltype(CadFilledRegion::vertsXyz)::value_type, double>,
              "CadFilledRegion::vertsXyz must stay double (ADR-054 (a), REQ-101)");

/// The pattern linework of every patterned hatch (REQ-043), derived from the filled regions and kept
/// outside every undo snapshot, like the solid display cache. \ref RefreshHatchDisplayGeometry keeps it
/// current; the renderer draws it as depth-tested lines.
struct CadHatchDisplayGeometry {
  /// Parallel to the drawing's filled regions: x0,y0,z0,x1,y1,z1 per segment in local coordinates, in
  /// the hatch's own plane (issue #1700), in double
  /// until the GPU narrowing point (ADR-054). Empty for SOLID fills and unknown patterns.
  std::vector<std::vector<double>> segments;
  /// Per region, a fingerprint of everything its segments came from (boundary, pattern, scale, angle,
  /// library). Unchanged means the segments are reused as they are.
  std::vector<std::uint64_t> keys;
  /// Bumps whenever any region's segments change, so the renderer re-uploads only then.
  std::uint64_t revision = 1;
  /// The lines of hatches drawn on a sheet, by the same fingerprint; see \ref CachedHatchPatternLines.
  std::unordered_map<std::uint64_t, std::vector<double>> byKey;
  std::size_t byKeyLimit = 512;
};
