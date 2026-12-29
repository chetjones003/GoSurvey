#pragma once

#include <GoSurvey/Document/Linetype.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <vector>

#include "CadEntities.hpp"
#include <GoSurvey/Document/CadLayerRow.hpp>
#include "DimensionStyle.hpp"
#include "DrawingSettings.hpp"
#include "MultileaderStyle.hpp"
#include "PaperSpace.hpp"
#include "GoSurvey/Document/CadSolidPtr.hpp"
#include "GoSurvey/Document/cadblock.hpp"
#include "GoSurvey/Document/cadtable.hpp"
#include "GoSurvey/Document/cadtablestyle.hpp"
#include "GoSurvey/Pdf/PdfAttach.hpp"
#include "GoSurvey/Survey/AlignmentDesign.hpp"
#include "GoSurvey/Survey/AlignmentModel.hpp"
#include "GoSurvey/Survey/AlignmentProfile.hpp"
#include "GoSurvey/Survey/AlignmentSampleLines.hpp"
#include "GoSurvey/Survey/AlignmentStyleData.hpp"
#include "GoSurvey/Survey/AlignmentViewFrames.hpp"
#include "GoSurvey/Survey/FieldLegend.hpp"
#include "GoSurvey/Survey/FieldPhotos.hpp"
#include "GoSurvey/Survey/FieldReview.hpp"
#include "GoSurvey/Survey/FieldToFinish.hpp"
#include "GoSurvey/Survey/RawObservations.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "ProjectPointRules.hpp"  // projpts::Rules (REQ-377)
#include <GoSurvey/Math/ucs.hpp>
#include <GoSurvey/Renderer/CadSolidDisplay.hpp>  // kSolidDefaultIsolines
#include <GoSurvey/Renderer/Camera.hpp>  // NamedView's projection and FOV

/// A UCS saved under a name (`UCS Named Save`), persisted with the drawing (REQ-154).
///
/// Deliberately a plain name + frame pair: a named UCS *is* those two things, and giving it any
/// more (a description, an id, a per-viewport binding) would be inventing scope the requirement
/// does not have.
struct NamedUcs {
  std::string name;  ///< As typed, for display; matched case-insensitively.
  ucs::Ucs frame;
};

/// One saved view (REQ-106): where the camera is, which way it looks, and which coordinate frame
/// was active.
///
/// The UCS is part of the record, not an afterthought — REQ-106's acceptance says a named view
/// "restores camera position/target/UCS exactly". A view saved while working to a lot line is
/// useless if restoring it puts the camera back but leaves you in the world frame, because the
/// coordinates you then type mean something different from the ones you typed when you saved it.
///
/// Pan/zoom/azimuth/elevation are exactly the four things `AppCommandState` uses to build a
/// `Camera` (see CadViewCamera), so this stores the camera's inputs rather than a derived matrix —
/// one source of truth, and a saved view cannot drift from what the live view would do with the
/// same numbers.
struct NamedView {
  std::string name;  ///< As typed, for display; matched case-insensitively, like NamedUcs.
  double panX = 0.0;
  double panY = 0.0;
  double panZ = 0.0;
  float zoom = 1.f;
  float azimuthDeg = 0.f;
  float elevationDeg = 90.f;
  float rollDeg = 0.f;  ///< Screen roll (#153); nonzero only for a view saved on a tilted-UCS PLAN.
  /// Projection travels with the view (REQ-309). Without these a view saved in perspective would
  /// restore as orthographic — the same silent-mismatch reason the UCS is stored here rather than
  /// left to whatever happens to be active at restore time.
  Camera::Projection projection = Camera::Projection::Orthographic;
  float fovDeg = kDefaultFovDeg;
  ucs::Ucs ucs;
};

/// Persisted survey appearance and model viewport settings.
struct DrawingDisplaySettings {
  /// Survey point X marker: horizontal span on paper (inches) → world half-extent = 0.5 × span × MUP (not zoom).
  float surveyPointCrossSpanPlottedInches = 0.14f;
  bool surveyPointShowIdInViewport = false;
  /// Plotted text height (inches) for survey point ID labels when \ref surveyPointShowIdInViewport is true.
  float surveyPointLabelPlottedHeightInches = 0.10f;
  SurveyLabelStyleTemplates surveyLabelTemplates;
  /// Label MTEXT: east offset of the label's **left edge** from the point (plotted inches × MUP →
  /// world). The box grows east from this edge, so longer text never grows back toward the point.
  float surveyLabelOffsetEastPlottedIn = 0.35f;
  /// North offset of the label's **vertical centre** from the point (plotted inches × MUP). The box
  /// is centred on this, so the label sits beside the point rather than hanging beneath it.
  float surveyLabelOffsetNorthPlottedIn = 0.f;
  /// Legacy fixed box (plotted inches); ignored for auto-sized survey-linked MTEXT labels.
  float surveyLabelBoxWidthPlottedIn = 1.5f;
  float surveyLabelBoxHeightPlottedIn = 0.75f;
  /// Leader arrow: filled triangle base half-width (px); length = arrowPx * 2.36.
  float surveyLabelLeaderArrowPx = 5.5f;
  /// Model viewport visual style (REQ-064). Default is the pre-REQ-064 renderer, exactly.
  VisualStyle viewportVisualStyle = VisualStyle::Wireframe2D;
  /// Isolines drawn around a curved solid face, per full turn (AutoCAD calls this ISOLINES).
  /// Saved with the drawing.
  int viewportSolidIsolines = kSolidDefaultIsolines;
};

/// Drawing content (GLOSSARY.md, ADR-0010): the fields an undo frame and a tab's stored document
/// both hold, defined once. Undo stores it in \ref DrawingGeometrySnapshot, a tab stores it in
/// \ref DrawingDocument, and \ref AppCommandState inherits it for the live drawing, so copying
/// drawing content is one assignment instead of a hand-written field list.
///
/// Its Document-owned CAD collections come through CadDrawingEntityStore; the block-capable subset
/// lives in CadEntityStore, while Survey, Terrain, PointCloud, Pdf and paper-layout values remain
/// in this Commands-owned composition. Phase 1a of issue #1557 moved the fields the two structs shared.
/// Phase 1b adds the "current"
/// settings, the named views and UCSs, the page setups, the annotation and viewport scale lists,
/// the point visibility rules and the point-numbering state, so each one is undone and carried
/// per tab. The defaults are the snapshot's and the document's; `AppCommandState`'s constructor
/// seeds the tables a live drawing always has (layer "0", "Standard" styles).
struct DrawingContent : CadDrawingEntityStore {
  // --- Model-space entities ---------------------------------------------------------------------

  /// Feature lines (REQ-087, ADR-035) — named 3D design linework, in their own store rather than
  /// the polyline arrays, so a feature line is never mistaken for a polyline at the type level.
  ///
  /// Same CSR shape as polylines: line `i` owns vertices
  /// [`featureLineOffsets[i]`, `featureLineOffsets[i+1]`), XYZ triplets in \ref featureLineVerts.
  ///
  /// \ref featureLineElevPt is per VERTEX, not per line: 1 marks an **elevation point** — a vertex
  /// that carries an elevation but is not a PI (a corner). It lies on the line by construction, so
  /// plan geometry is identical whether or not it is counted, and only PI-level operations
  /// (insert/delete PI, grips) consult the flag (ADR-035 (a)). The obligation that buys: moving a PI
  /// must re-project the elevation points on its adjacent segments, or the line grows a visible kink
  /// (ADR-035 (b)).
  std::vector<int> featureLineOffsets;
  std::vector<double> featureLineVerts;
  std::vector<uint8_t> featureLineClosed;
  std::vector<uint8_t> featureLineElevPt;
  std::vector<CadFeatureLineInfo> featureLineInfo;
  std::vector<CadGradingPreset> gradingPresets;
  std::vector<EntityAttributes> featureLineAttrs;

  /// Point clouds (REQ-171 / ADR-042). Reference geometry: nothing in the command layer creates or
  /// edits one — REQ-172's E57/PTS/PTX/LAS/LAZ importers produce them and ERASE removes them.
  ///
  /// `shared_ptr<const>` so undo snapshots share the payload rather than copying it (architecture
  /// §11.5), exactly as the meshes in \ref CadEntityStore.
  std::vector<std::shared_ptr<const CadPointCloud>> cadPointClouds;
  std::vector<EntityAttributes> cadPointCloudAttrs;
  /// TIN surfaces (REQ-068). The heavy triangulation hangs off a shared_ptr inside each CadSurface,
  /// so copying this vector — which every undo snapshot does — is strings and refcount bumps.
  std::vector<CadSurface> cadSurfaces;
  std::vector<EntityAttributes> cadSurfaceAttrs;
  /// Annotation scales (issue #622) and viewport scale presets are drawing settings, not entity
  /// collections, so they remain part of the Commands-owned drawing content.
  std::vector<CadAnnotationScale> annotationScales;
  std::vector<CadLinetypeDef> linetypes;  ///< the drawing's own linetype table (issue #1624)
  std::vector<CadAnnotationScale> viewportZoomScales;
  std::vector<alignment::Alignment> alignments;  ///< REQ-480: horizontal alignments, drawing-local doubles
  std::vector<alignment::ViewFrameGroup> viewFrameGroups;  ///< REQ-517: view frame groups that follow an alignment
  std::vector<alignment::SampleLine> sampleLines;  ///< REQ-519: sample lines and their sections (persist with the drawing)
  std::vector<alignment::VerticalProfile> profiles;  ///< REQ-521: design vertical profiles (persist with the drawing)
  std::vector<CadSurfaceProfile> surfaceProfiles; ///< REQ-513 saved existing-ground profiles
  std::vector<CadDrain> drains;  ///< issue #1783: drains Grading Optimization must meet (persist with the drawing)
  // --- Survey / COGO points ----------------------------------------------------------------------

  std::vector<SurveyPoint> surveyPoints;
  std::vector<SurveyPointStyleDefinition> surveyPointStyles = DefaultSurveyPointStyles();
  std::vector<SurveyPointLabelStyleDefinition> surveyPointLabelStyles = DefaultSurveyPointLabelStyles();
  /// Named point groups (REQ-067) — drawing-owned rules, resolved on demand, never cached.
  /// Undoable, like textStyles: creating or editing one is a single-step undo.
  std::vector<PointGroup> pointGroups;
  /// REQ-377 (#696 P4): which points of the project database this drawing shows. Undoable with the
  /// drawing (ProjectAddFlow and HIDE set it); empty in a standalone drawing.
  projpts::Rules pointVisibility;
  /// The styles and labels this drawing gives project points it does not hold right now. A point the
  /// drawing holds carries its own.
  projpts::PointLooks pointLooks;
  /// Point numbering (REQ-067 / issue #1557 phase 1b): the Create Points options and the next free
  /// number. Undoable, so undoing a point creation also rewinds the number it used.
  CreatePointsOptions createPointsOpts;
  int createPointsNextId = 1;
  /// What the label on an automatic arc shows (issue #1864).
  enum class CurveLabelContent : std::uint8_t { Off = 0, Radius = 1, RadiusLengthDelta = 2 };
  /// Field-to-Finish (issue #1860): drawing-owned code library, auto-rebuild flag, detached provenance
  /// keys, and auto-expanded descriptions. Undoable with DrawingContent and serialized per drawing.
  struct FieldToFinishDrawingState {
    bool autoRebuild = true;
    GoSurvey::Survey::f2f::FieldCodeLibrary library = GoSurvey::Survey::f2f::DefaultFieldCodeLibrary();
    std::vector<std::string> detachedKeys;
    /// Stable entity IDs of detached F2F polylines/block refs so RelinkAll can replace them without duplicates (#1863).
    std::vector<std::uint64_t> detachedEntityIds;
    std::map<int, std::string> autoExpandedDescriptions;
    /// SurveyPoint::id values whose main point label was hidden automatically by F2F (e.g. tree codes, #1867).
    std::set<int> autoSuppressedPointLabels;
    /// Non-destructive per-point code overrides (SurveyPoint::id -> effective raw code); preserves rawDescription (#1862).
    std::map<int, std::string> pointCodeOverrides;
    bool customReviewThresholds = false;
    GoSurvey::Survey::f2f::FieldReviewThresholds reviewThresholds;
    std::vector<std::string> dismissedReviewKeys;
    /// Automatic arcs (issue #1864): what the label on each one shows, and the shots the user keeps straight.
    CurveLabelContent curveLabels = CurveLabelContent::Radius;
    std::vector<GoSurvey::Survey::f2f::StraightSpan> straightSpans;
    /// Buildings the user keeps at raw surveyed corners instead of squaring (issue #1865).
    std::vector<GoSurvey::Survey::f2f::UnsquaredBuilding> unsquaredBuildings;
    /// User-picked utility pipe connections created via F2FCONNECTPIPE (issue #1866).
    std::vector<GoSurvey::Survey::f2f::ManualUtilityPipeLink> utilityPipeLinks;
    /// Preserved raw field observations from RW5 import + HI/HR audit trail (issue #1861).
    GoSurvey::Survey::rawobs::RawObservationBook rawObservations;
    /// Automatic code-driven drawing legend configuration (issue #1871).
    GoSurvey::Survey::f2f::DrawingLegendOptions legendOptions;
  };
  FieldToFinishDrawingState fieldToFinish;
  /// Field photos linked to survey points (issue #1868); relative to project/drawing folder.
  std::vector<GoSurvey::Survey::FieldPhotoLink> fieldPhotos;

  // --- Layers and styles -------------------------------------------------------------------------

  /// Current layer for new geometry (ribbon combo + command defaults). Undoable; a restore that
  /// names a layer no longer in \ref drawingLayerTable falls back to "0".
  std::string currentLayer = "0";
  /// Current colour for new geometry (REQ-356, AutoCAD's CECOLOR): colour storage ("ByLayer", an
  /// ACI, `#RRGGBB`) stamped beside \ref currentLayer on every new object that takes the current
  /// layer. Saved and reopened with the drawing exactly as \ref currentLayer is.
  std::string currentColor = "ByLayer";
  /// REQ-491 current style (the REQ-478 pattern): a new alignment uses it unless another style is named.
  std::string alignmentStyleCurrent = "Standard";
  /// Active text style for new TEXT/MTEXT (the STYLE dropdown). Empty resolves to "Standard".
  std::string activeTextStyleName = "Standard";
  /// Text height for new TEXT, synced to the active text style (REQ-044), in plotted inches.
  double defaultPlottedTextHeightInches = 0.125;
  /// Named surface styles (REQ-070 / ADR-036 (d)) — undoable for the same reason textStyles is.
  ///
  /// The generated contours and borders these describe are **not** here and never will be: they live
  /// in `AppCommandState::surfaceDisplayCache`, which no snapshot touches (ADR-036 (e)). That split is
  /// what lets a style edit be undoable without a single contour entering the undo stack.
  std::vector<SurfaceStyle> surfaceStyles;
  std::vector<AlignmentStyle> alignmentStyles;
  /// REQ-483.4: how this drawing writes and reads alignment stations (STATIONFORMAT).
  alignment::StationFormat alignmentStationFormat;
  std::vector<alignment::AlignmentCheckSet> alignmentCheckSets;  ///< REQ-502: drawing-owned check sets
  std::vector<AlignmentLabelSet> alignmentLabelSets;  ///< Named alignment label sets (REQ-492).
  std::vector<AlignmentLabelStyle> alignmentLabelStyles;  ///< REQ-492.5
  /// Centralized dimension style (issue #99) — single active style used by DIMALIGNED/DIMLINEAR/DIMANGULAR.
  /// Pure value type, undoable via snapshot (like textStyles/surfaceStyles).  New dimensions bake this
  /// style's effective values; existing dimensions read the active style at draw/measure time (phase 1).
  DimensionStyle activeDimensionStyle = DimensionStyles::Default();
  MultileaderStyle activeMultileaderStyle = MultileaderStyles::Default();

  // --- Underlays and paper space -----------------------------------------------------------------

  /// Committed PDF underlays. An undo frame zeroes each `glTexId` so a restore never references a
  /// freed GPU texture.
  std::vector<PdfAttachment> pdfAttachments;
  /// Paper layouts incl. native paper geometry (REQ-025/037/038) — undoable.
  std::vector<PaperLayout> paperLayouts;
  /// Drawing-wide named page setups (undoable; "Standard" is ensured where the drawing is shown).
  std::vector<PageSetup> savedPageSetups;
  std::vector<CadRasterImage> cadRasterImages;  ///< model-space raster underlays (REQ-511)

  // --- Saved views and coordinate systems --------------------------------------------------------

  /// Saved UCS definitions (`UCS Named`), persisted with the drawing (REQ-154). "World" is reserved
  /// and is never stored here.
  std::vector<NamedUcs> ucsNamed;
  /// Saved views for this drawing (REQ-106). The live view's name (`activeViewName`) is tab state.
  std::vector<NamedView> namedViews;

  // --- Drawing properties ------------------------------------------------------------------------

  /// World coordinate of local (0,0). Geometry is stored in local space for float precision.
  double worldDocumentOriginX = 0.0;
  double worldDocumentOriginY = 0.0;
  /// Drawing unit, AutoCAD $INSUNITS code (REQ-022). A relabel only — never scales
  /// geometry. Document property: persisted in the drawing and the DXF header. Offered codes:
  /// 0=Unitless, 1=Inches, 2=Feet, 4=Millimeters, 6=Meters (REQ-357). Per tab and undoable.
  int drawingInsUnits = 2;
  /// Plot scale: one plotted inch equals this many drawing units (e.g. 50 for 1 inch = 50 feet).
  /// Per tab and undoable (REQ-357).
  float modelUnitsPerPlottedInch = 50.f;
  /// What GoSurvey keeps from the AutoCAD drawing this one was opened from (issue #1788). A DWG
  /// save writes the header values back, so a round trip keeps them, and reports the Civil 3D
  /// content it cannot keep. Unset for a drawing GoSurvey created.
  struct SourceDrawing {
    bool present = false;
    int insUnits = 0;          ///< The file's own INSUNITS, which may be one GoSurvey does not offer (21 = US survey feet).
    int importedInsUnits = 0;  ///< drawingInsUnits right after the open; if the user changes the unit, theirs wins.
    int measurement = 0;       ///< MEASUREMENT: 0 = imperial, 1 = metric.
    int linearUnits = 2;       ///< LUNITS.
    int linearPrecision = 4;   ///< LUPREC.
    std::array<double, 2> limitsMin{}, limitsMax{};
    /// Source entities and dictionary objects the DWG writer cannot preserve, by DXF class.
    std::vector<std::pair<std::string, int>> skippedClasses;
  };
  SourceDrawing sourceDrawing;
  /// The drawing's Drawing Settings (REQ-357): per tab, undoable, saved in the trailer JSON.
  DrawingSettings drawingSettings;
  DrawingDisplaySettings display;

  /// Removes the CAD entities and alignment/surface collections replaced by OPEN and CAD imports.
  /// Drawing setup (layers, styles, units and settings), survey points, feature lines, underlays
  /// and paper layouts remain attached to the drawing. Application-owned caches and interaction
  /// state are cleared by ClearCadGeometry after this content-level reset.
  void clearCadGeometry() {
    worldDocumentOriginX = 0.0;
    worldDocumentOriginY = 0.0;
    userLinesFlat.clear();
    userLineAttrs.clear();
    userCirclesCxCyZR.clear();
    userCircleAttrs.clear();
    userCircleNormals.clear();
    userArcs.clear();
    userArcAttrs.clear();
    userEllipses.clear();
    userEllAttrs.clear();
    userPolylineVerts.clear();
    userPolylineVertsBulge.clear();
    userPolylineVertsNormal.clear();
    userPolylineOffsets.clear();
    userPolylineClosed.clear();
    userPolylineAttrs.clear();
    cadAnnotations.clear();
    cadAnnotationAttrs.clear();
    cadFilledRegions.clear();
    cadFilledRegionAttrs.clear();
    annotationScales.clear();
    linetypes.clear();
    viewportZoomScales.clear();
    cadMeshes.clear();
    cadMeshAttrs.clear();
    cadPointClouds.clear();
    cadPointCloudAttrs.clear();
    cadSolids.clear();
    cadSolidAttrs.clear();
    cadSurfaces.clear();
    cadSurfaceAttrs.clear();
    cadTables.clear();
    cadTableAttrs.clear();
    cadPositionMarkers.clear();
    cadPositionMarkerAttrs.clear();
    cadMultileaders.clear();
    cadMultileaderAttrs.clear();
    cadSplines.clear();
    cadSplineAttrs.clear();
    cadPoints.clear();
    cadPointAttrs.clear();
    alignments.clear();
    sampleLines.clear();
    profiles.clear();
    pdMode = 0;
    pdSize = 0.0;
    cadPipeRuns.clear();
    cadPipeRunAttrs.clear();
    cadPipingSystems.clear();
    blockDefs.clear();
    cadBlockRefs.clear();
    cadBlockRefAttrs.clear();
    ucsNamed.clear();
    namedViews.clear();
    fieldPhotos.clear();
  }
};
