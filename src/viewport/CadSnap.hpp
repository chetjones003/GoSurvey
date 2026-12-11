#pragma once

#include "CadCommands.hpp"

namespace CadSnap {

enum class Kind {
  Endpoint,
  Midpoint,
  Center,
  /// One of the four "compass" points of a circle or arc: one radius from the centre along the
  /// active UCS X and Y axes, projected onto the curve's own plane (REQ-330). N/E/S/W in a TOP
  /// view with the world UCS, matching AutoCAD `QUA`.
  Quadrant,
  Perpendicular,
  SurveyCenter,
  GeometricCenter,
  /// Objects that genuinely meet in 3D: their XY paths cross AND their elevations agree there
  /// within REQ-101 (REQ-062).
  Intersection,
  /// Objects that cross **as projected into the current view** but need not meet in space — the
  /// case a plan view cannot distinguish and an orbited one makes obvious. Where the two candidate
  /// points differ, the one nearer the camera is returned (REQ-062).
  ApparentIntersection,
  Grip,
  Surface,
  /// A point on a B-rep solid's EDGE (REQ-313). The nearest point along the edge itself, clamped to
  /// its extent — so on a cylinder's rim the answer is on the circle, not on the chord the
  /// tessellator drew across it.
  Edge,
  /// A point on a B-rep solid's FACE (REQ-313). The cursor ray is tested against the face's
  /// triangles to decide WHICH face is under it, and the hit is then projected onto that face's
  /// analytic surface — so the returned point lies exactly on the cylinder, not on a chord that is
  /// a sagitta short of it (#120: "the resulting point should lie exactly on the selected face").
  Face,
  /// The centroid of a B-rep solid FACE (REQ-325/#395, "3D Object Snap" -> "Center of face"),
  /// AutoCAD-parity mode independent of `Face`'s "nearest point under the cursor". Supported for
  /// every face type including NURBS (freeform LOFT/SWEEP): planar faces get an exact area-weighted
  /// polygon centroid (`brep::PlanarFaceCentroid`), curved faces (including Nurbs) get a
  /// triangulation-based area-weighted centroid projected back onto the analytic surface.
  CenterOfFace,
  /// A knot point of a NURBS (freeform) face's parametrization (REQ-325/#395, AutoCAD "Knot"). Only
  /// meaningful for `brep::SurfaceKind::Nurbs` faces — the distinct knot values of the patch's U and
  /// V knot vectors, evaluated on the surface.
  Knot,
  /// A connection point (issue #1624): a placed fitting's port, or the end of a pipe run. Placing a
  /// fitting on one joins the two and turns the fitting to line up.
  Connection,
  /// The nearest REAL point of a resident point cloud (REQ-171/172, REQ-348) to the cursor ray —
  /// not an interpolated surface, an actual scanned sample. Uses the same out-of-core octree
  /// ray-cylinder culling as REQ-347's EXTRACTCENTERLINE hover query, so it never linear-scans a
  /// full cloud. Default OFF (D-2026-09-18, AutoCAD parity — most osnap kinds default on, but a
  /// dense cloud competing with every other snap by default was judged more disruptive than
  /// useful, the same reasoning REQ-330 applied to Quadrant).
  PointCloud,
  /// Nearest point on a curve under the cursor. Weakest 2D snap, reached through the one-pick
  /// override rather than a persistent toggle (REQ-443).
  Nearest,
  /// A typed displayed station on an alignment (REQ-490). The value comes from `STATION 12+45.32`
  /// at a point prompt or from the latched station used while this snap mode runs.
  Station,
  /// AutoCAD NODE: a POINT entity, and on an alignment every PI and spiral PI - points no geometry passes through
  /// (REQ-490.2).
  Node
};

struct Hit {
  bool valid = false;
  Kind kind = Kind::Endpoint;
  double x = 0.0;
  double y = 0.0;
  /// Elevation of the snapped point (REQ-057/058). Without it the snap glyph is drawn on the
  /// datum while the point it marks sits at its own elevation, so the marker floats away from the
  /// geometry as soon as the view is orbited. Zero for flat drawings, which is every pre-3D one.
  double z = 0.0;
  /// True when this candidate came from the 3D Object Snap system (REQ-325/#395) rather than the 2D
  /// one — used only to color the glyph (3D Object Snap purple #8803fc vs 2D Object Snap green), so
  /// a user can tell at a glance which snap system answered, even for a kind (Endpoint, Midpoint,
  /// Perpendicular) shared between both.
  bool solid = false;
};

/// Converts a pixel radius on the viewport image to world-space XY tolerance (vertical basis).
[[nodiscard]] float WorldToleranceFromPixels(float viewportHeightPx, float orthoHalfHeightWorld,
                                             float pixels);

/// Object snaps from committed geometry — plus, while a POLYLINE draft is open, its own starting
/// vertex as an Endpoint candidate (REQ-118), which is the one candidate not yet in any store.
/// Perpendicular snaps use a command-defined reference
/// (LINE previous point, circle center while sizing radius, prior 3P picks, etc.) so the snap
/// lies at the foot from that reference onto each segment—not under the cursor along the line.
/// \p commandActive retained for callers; perpendicular logic ignores it when no reference applies.
/// Identifies a single entity whose snap candidates should be suppressed in FindBest.
struct SnapExclude {
  bool valid = false;
  SelectedEntity::Type type = SelectedEntity::Type::LineSeg;
  int index = -1;
  int surveyPointIndex = -1;
};

/// \p onlyKind, when non-null (issue #103's Shift+Right-Click "Snap once" override), restricts
/// every candidate to that one kind and ignores the persistent per-type OSNAP toggles entirely —
/// the override's whole purpose is to reach a kind the user does not keep enabled generally.
///
/// \p cmd is non-const (widened from `const AppCommandState&` for REQ-348): the PointCloud kind
/// lazily opens and caches `.gscloud` handles via `GetOrOpenPointCloudCache`, the same
/// open-once-keep-across-frames cache EXTRACTCENTERLINE already uses, so a hovering cursor does
/// not reopen and re-read a cache file's header/octree every single frame.
///
/// \p trackHint, when non-null, receives the centre (Center or GeometricCenter) of the object whose
/// outline is nearest the cursor within \p tolWorld: the point object snap tracking shows and
/// acquires while the cursor is over the object. It never moves the cursor; only the returned snap
/// does, and a centre is returned only when the cursor is within \p tolWorld of the centre itself.
[[nodiscard]] Hit FindBest(double wx, double wy, AppCommandState& cmd, bool commandActive,
                           float tolWorld, SnapExclude exclude = {}, const ray3d::Ray* pickRay = nullptr,
                           const Kind* onlyKind = nullptr, Hit* trackHint = nullptr);

/// Object snap tracking (OTRACK, F11): the cursor on a horizontal or vertical path through an
/// acquired tracking point. Each path index names the point in \p points it runs through, or is -1.
struct TrackingHit {
  bool valid = false;
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  int horizontalFrom = -1;
  int verticalFrom = -1;
  /// True when the point is a feature ON the path — where it crosses an object (Intersection), or the
  /// foot of the perpendicular from the command's reference point (Perpendicular) — named by ef kind.
  bool onFeature = false;
  Kind kind = Kind::Intersection;
};

/// Locks (\p wx, \p wy) onto the nearest horizontal and/or vertical path through \p points when it is
/// within \p tolWorld of one; both at once is where the two paths cross. Plan XY of the drawing.
///
/// With \p cmd, a cursor on a single path is drawn further, within \p tolWorld along it, to where the
/// path crosses an object (when Intersection snap is on) or to the foot of the perpendicular from
/// the command's reference point onto the path (when Perpendicular snap is on), whichever is nearer.
[[nodiscard]] TrackingHit FindTrackingAlignment(double wx, double wy, const std::vector<ray3d::Vec3>& points,
                                                double tolWorld, const AppCommandState* cmd = nullptr);

struct GripSnapView {
  const Camera& camera;
  float width, height;
  double cursorX, cursorY;
};

// The square is a screen-offset handle until its label is dragged clear of the marker.
std::optional<ray3d::Vec3> SurveyLabelGripPosition(const AppCommandState& cmd, int pointIndex,
    const GripSnapView& view, int* labelIndex = nullptr);

/// Grip-only snap: checks grip points of all selected entities (CAD, MTEXT, survey points).
/// Returns Kind::Grip. No glyph is drawn for this kind. Works regardless of OSNAP toggle.
[[nodiscard]] Hit FindGripSnap(double wx, double wy, const AppCommandState& cmd, float tolWorld,
                               SnapExclude exclude = {}, const GripSnapView* view = nullptr);

/// True when perpendicular snap has a command reference (same rules as object snap).
/// \p ignoreToggle skips the persistent objectSnapPerpendicular preference check — used by the
/// Shift+right-click one-shot override menu (issue #103), whose whole purpose is to reach a snap
/// type independent of what is enabled as a running OSNAP.
[[nodiscard]] bool CommandHasPerpendicularSnapReference(const AppCommandState& cmd, bool commandActive,
                                                        bool ignoreToggle = false);

/// Which CLASS of claim a snap kind makes: 1 = a discrete feature, 0 = "anywhere on the object".
///
/// `Surface`, `Edge` and `Face` answer with the point nearest the cursor ON something — so their
/// candidate always sits essentially under the cursor and their distance is always ~0. Ranked by
/// distance alone they therefore beat every discrete feature except when the cursor is within a
/// hair of it, which made a solid's MIDPOINT and even its VERTEX effectively unreachable: measured
/// on a box, aiming 0.2 ft off an edge's midpoint returned `Face` at the cursor's own height rather
/// than the midpoint, and it kept doing so at 0.5 and 1.0 ft (user report, 2026-09-11 — "some
/// midpoints just do not want to snap", and Shift+right-click Midpoint worked because the override
/// removes the competitor).
///
/// So a feature within the aperture wins over a nearest-anywhere point REGARDLESS of distance,
/// which is what AutoCAD's NEArest does — the weakest snap, and a fallback rather than a rival.
/// Distance and \ref Priority still decide between two candidates of the same class.
[[nodiscard]] inline int SnapClass(Kind k) {
  switch (k) {
  case Kind::Surface:
  case Kind::Edge:
  case Kind::Face:
  case Kind::PointCloud:
  case Kind::Nearest:
    return 0;
  default:
    return 1;  // a named point: an endpoint, a midpoint, a centre, a knot, a face centroid, a grip
  }
}

[[nodiscard]] inline int Priority(Kind k) {
  switch (k) {
  case Kind::Endpoint:
    return 3;
  case Kind::SurveyCenter:
    return 2; ///< Same tier as circle center; distance breaks ties
  case Kind::Center:
    return 2; ///< Circle centers beat segment midpoint when snap distances tie
  case Kind::Quadrant:
    return 2; ///< Same tier as Center (REQ-330); distance breaks ties
  case Kind::Station:
    return 2; ///< Named station on an alignment (REQ-490)
  case Kind::Node:
    return 2; ///< A point or PI (REQ-490.2); an Endpoint on the same spot wins the tie
  case Kind::Intersection:
    return 3; ///< As precise a feature as an endpoint — a real crossing of two objects (REQ-062)
  case Kind::GeometricCenter:
    return 1; ///< Closed-shape centroid; same tier as midpoint (distance breaks ties)
  case Kind::Midpoint:
    return 1;
  case Kind::ApparentIntersection:
    return 1; ///< A weaker claim than Intersection: the objects may not touch at all (REQ-062)
  case Kind::Perpendicular:
    return 0;
  case Kind::Surface:
    return 0;  ///< Weaker than endpoints so vertices still win (REQ-127).
  case Kind::Edge:
    return 1;  ///< As strong a claim as a midpoint: a real curve, but any point along it (REQ-313).
  case Kind::Face:
    return 0;  ///< The weakest solid claim — a vertex or an edge under the same cursor must win.
  case Kind::CenterOfFace:
    return 0;  ///< Same tier as Face: a computed point on the same face, not a stronger claim.
  case Kind::Knot:
    return 1;  ///< A named parametric feature of the surface — as strong a claim as an edge midpoint.
  case Kind::Connection:
    return 4; ///< Beats the endpoint or face centre that sits on the same spot.
  case Kind::Grip:
    return 4; ///< Beats all geometry snaps; no glyph is drawn for this kind.
  case Kind::PointCloud:
    return 0;  ///< Weakest claim, like Surface/Face — real CAD geometry snaps win when they compete.
  case Kind::Nearest:
    return 0;  ///< Nearest is a fallback, so named points beat it even when farther away.
  }
  return 0;
}

} // namespace CadSnap
