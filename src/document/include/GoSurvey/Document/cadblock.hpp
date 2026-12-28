#pragma once

/// Named block definitions and lightweight INSERT references (GitHub issue #124).
/// Header-only so Catch2 can cover transforms, nesting, and cycle detection without GL.

#include "CadEntities.hpp"
#include <GoSurvey/Document/CadLayerRow.hpp>
#include <GoSurvey/Document/DimensionStyle.hpp>
#include <GoSurvey/Document/MultileaderStyle.hpp>
#include <GoSurvey/Document/cadtablestyle.hpp>
#include <GoSurvey/Document/CadSolidPtr.hpp>
#include <GoSurvey/Geometry/brep.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Math/ray3d.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

inline constexpr int kCadBlockMaxNest = 32;
inline constexpr int kCadBlockMaxWalk = 65536;

/// Model-space annotation overlay is gated on having something to paint. Block INSERT labels live
/// in \c cadBlockRefs, not \c cadAnnotations — omitting refs skipped every matchline/attribute draw
/// on a drawing that had no other TEXT/MTEXT/tables.
[[nodiscard]] inline bool CadNeedsAnnotationOverlay(size_t annotationCount, size_t tableCount,
                                                    size_t blockRefCount, bool showMtextDraft,
                                                    bool showDimDraft) {
  return annotationCount != 0 || tableCount != 0 || blockRefCount != 0 || showMtextDraft || showDimDraft;
}

struct CadBlockXform {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  double sx = 1.0;
  double sy = 1.0;
  double sz = 1.0;
  double rotX = 0.0;
  double rotY = 0.0;
  double rotZ = 0.0;
};

struct CadBlockAttrDef {
  std::string tag;
  std::string prompt;
  std::string defaultValue;
  double localX = 0.0;
  double localY = 0.0;
  double localZ = 0.0;
  /// Plotted inches, as a TEXT's height beside it (issue #1732).
  double height = 0.125;
  double rotationRad = 0.0;
  /// AutoCAD's attribute modes: an invisible one is never drawn; a constant one is drawn from here, its
  /// insert carrying no value for it.
  bool invisible = false;
  bool constant = false;
  /// Its own layer and colour, resolved against the insert's as a TEXT's are, and its style's font.
  EntityAttributes attrs;
  std::string fontFamily;
};

struct CadBlockAttrValue {
  std::string tag;
  std::string value;
  /// Where this insert's own copy stands, in the definition's axes, when it was read from a file (issue
  /// #1732): a centred value starts where its own length puts it. Unplaced, it stands as its definition does.
  bool placed = false;
  double localX = 0.0;
  double localY = 0.0;
  double localZ = 0.0;
  double height = 0.0;
  double rotationRad = 0.0;
  /// Its own plane there, and the three above its plane coordinates, as a tilted TEXT's are: MIRROR leaves an
  /// attribute readable on a mirrored insert.
  double nx = 0.0;
  double ny = 0.0;
  double nz = 1.0;
  /// When read from a file, its own look as \ref CadBlockAttrDef's, placed or not.
  bool ownLook = false;
  bool invisible = false;
  EntityAttributes attrs;
  std::string fontFamily;
};

enum class CadBlockParamKind : std::uint8_t {
  Linear = 0,
  Polar,
  Rotation,
  Flip,
  Visibility,
  Move,
  Lookup
};

struct CadBlockParameter {
  std::string name;
  CadBlockParamKind kind = CadBlockParamKind::Linear;
  double value = 0.0;
  double minValue = 0.0;
  double maxValue = 1.0e9;
  std::vector<std::string> lookupKeys;
  std::vector<double> lookupValues;
};

enum class CadBlockActionKind : std::uint8_t {
  Stretch = 0,
  Move,
  Rotate,
  Scale,
  Flip,
  Visibility
};

struct CadBlockAction {
  CadBlockActionKind kind = CadBlockActionKind::Stretch;
  std::string paramName;
  double originX = 0.0;
  double originY = 0.0;
  double dirX = 1.0;
  double dirY = 0.0;
  double threshold = 0.0;
  /// Empty = every primitive. `"geom"` = lines/arcs/circles. `"labels"` = TEXT/MTEXT/ATTDEF.
  std::string applyTo;
  /// Empty = every label. `"SHEET"` / `"NORTH"` select matchline label groups.
  std::string labelGroup;
};

struct CadBlockNested {
  std::string defName;
  CadBlockXform xf;
  std::string visState;
  EntityAttributes attrs;
};

/// Piping role of a connection port (issue #486 increment A2). Drives auto-fitting routing: an
/// `Inlet`/`Outlet` pair is a straight through-run port, `Branch` is a tee/cross side takeoff.
enum class CadBlockConnectionRole : std::uint8_t { Inlet = 0, Outlet, Branch };

[[nodiscard]] inline std::string_view CadBlockConnectionRoleTag(CadBlockConnectionRole r) {
  switch (r) {
    case CadBlockConnectionRole::Outlet: return "outlet";
    case CadBlockConnectionRole::Branch: return "branch";
    case CadBlockConnectionRole::Inlet:
    default: return "inlet";
  }
}

[[nodiscard]] inline CadBlockConnectionRole ParseCadBlockConnectionRole(std::string_view s) {
  if (s == "outlet") return CadBlockConnectionRole::Outlet;
  if (s == "branch") return CadBlockConnectionRole::Branch;
  return CadBlockConnectionRole::Inlet;
}

/// Piping catalog part type (issue #486 increment A1). `None` = not a piping fitting (ordinary
/// block). Kept a closed enum, tagged as a string in internal document payload so the library/lookup keys stay stable.
enum class CadPipePartType : std::uint8_t {
  None = 0,
  Elbow90,
  Elbow45,
  Tee,
  Cross,
  Reducer,
  Flange,
  Valve,
  Coupling,
  Cap,
  Other,
  /// REQ-350 / D-2026-09-24-a (1). Appended AFTER `Other` rather than inserted in category order so
  /// no existing enumerator's numeric value moves — the tag string is what internal document payload and the LIBEXPORT
  /// sidecars persist, but a stable numeric value costs nothing to keep, and an in-memory value that
  /// silently changed meaning would be the worst kind of bug to go looking for.
  Nozzle,
  /// A branch outlet welded onto the side of a run: weldolet, sockolet or threadolet.
  Olet
};

[[nodiscard]] inline std::string_view CadPipePartTypeTag(CadPipePartType t) {
  switch (t) {
    case CadPipePartType::Elbow90: return "elbow-90";
    case CadPipePartType::Elbow45: return "elbow-45";
    case CadPipePartType::Tee: return "tee";
    case CadPipePartType::Cross: return "cross";
    case CadPipePartType::Reducer: return "reducer";
    case CadPipePartType::Flange: return "flange";
    case CadPipePartType::Valve: return "valve";
    case CadPipePartType::Coupling: return "coupling";
    case CadPipePartType::Cap: return "cap";
    case CadPipePartType::Other: return "other";
    case CadPipePartType::Nozzle: return "nozzle";
    case CadPipePartType::Olet: return "olet";
    case CadPipePartType::None:
    default: return "";
  }
}

[[nodiscard]] inline CadPipePartType ParseCadPipePartType(std::string_view s) {
  if (s == "elbow-90") return CadPipePartType::Elbow90;
  if (s == "elbow-45") return CadPipePartType::Elbow45;
  if (s == "tee") return CadPipePartType::Tee;
  if (s == "cross") return CadPipePartType::Cross;
  if (s == "reducer") return CadPipePartType::Reducer;
  if (s == "flange") return CadPipePartType::Flange;
  if (s == "valve") return CadPipePartType::Valve;
  if (s == "coupling") return CadPipePartType::Coupling;
  if (s == "cap") return CadPipePartType::Cap;
  if (s == "other") return CadPipePartType::Other;
  if (s == "nozzle") return CadPipePartType::Nozzle;
  if (s == "olet") return CadPipePartType::Olet;
  return CadPipePartType::None;
}

/// What kind of thing a fitting's connection point was snapped to (issue #496). Drives which
/// `CadBlockConnectionMode` on the connection point is selected. Only two kinds of snap target
/// exist in this codebase: another block's connection port, and a bare line/polyline endpoint
/// (there is no separate "pipe" entity — pipes are just lines/polylines), so the vocabulary stays
/// closed and fitting-scoped rather than folding into the general `CadSnap::Kind` system.
enum class CadConnectionModeTarget : std::uint8_t { PipeEnd = 0, FlangeFace, GenericPort };

[[nodiscard]] inline std::string_view CadConnectionModeTargetTag(CadConnectionModeTarget t) {
  switch (t) {
    case CadConnectionModeTarget::FlangeFace: return "flange-face";
    case CadConnectionModeTarget::GenericPort: return "generic-port";
    case CadConnectionModeTarget::PipeEnd:
    default: return "pipe-end";
  }
}

[[nodiscard]] inline CadConnectionModeTarget ParseCadConnectionModeTarget(std::string_view s) {
  if (s == "flange-face") return CadConnectionModeTarget::FlangeFace;
  if (s == "generic-port") return CadConnectionModeTarget::GenericPort;
  return CadConnectionModeTarget::PipeEnd;
}

/// One named connection behavior a connection point offers for a particular kind of snapped
/// target (issue #496). A connection point with an empty `modes` list keeps the pre-#496,
/// single-behavior semantics (role/engagementLength/compatibilityTag live directly on
/// `CadBlockConnection`) — existing fittings are unaffected.
struct CadBlockConnectionMode {
  std::string name;
  CadConnectionModeTarget target = CadConnectionModeTarget::GenericPort;
  CadBlockConnectionRole role = CadBlockConnectionRole::Inlet;
  std::string compatibilityTag;
  /// How far the mating part slides onto this port under this mode (drawing units), applied as an
  /// extra translation along the port's outward normal on top of the base point-to-point snap.
  double engagementLength = 0.0;
  bool isDefault = false;
};

/// Pipe/fitting connection port on a block definition (issue #475 increment 5, extended by #486
/// increment A2 and #496). Local point and outward unit direction in block space; nominal size is
/// a tag only, not parametric. `engagementLength` is how far a mating pipe end slides into this
/// port (drawing units) — auto-fitting insertion shortens the pipe segment by this amount instead
/// of overlap-then-boolean trim (D-2026-09-12 decision 2). `role`/`compatibilityTag`/
/// `engagementLength` are the legacy single-mode behavior, still used verbatim when `modes` is
/// empty; when `modes` is non-empty they are selected per snapped-target via `CadBlockResolveMode`
/// instead (issue #496).
struct CadBlockConnection {
  std::string name;
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  double nx = 0.0;
  double ny = 0.0;
  double nz = 1.0;
  std::string nominalSize;
  CadBlockConnectionRole role = CadBlockConnectionRole::Inlet;
  /// Optional tag restricting which ports this one may mate with (e.g. a flange face class).
  /// Empty = no restriction beyond nominalSize matching.
  std::string compatibilityTag;
  double engagementLength = 0.0;
  /// How far this port stands from the part's centre, where the run lines cross; 0 = not stated, and then
  /// \ref engagementLength is what a run is cut back by.
  double centreToEnd = 0.0;
  /// Smart multi-mode behaviors (issue #496). Empty = legacy single-mode connection point.
  std::vector<CadBlockConnectionMode> modes;
};

/// Selects the `CadBlockConnectionMode` that applies when `conn` is snapped to a target of kind
/// \p target (issue #496): an exact target match wins; otherwise the mode flagged `isDefault` is
/// used as fallback. Returns `nullptr` for a legacy connection point (`modes` empty) — callers
/// fall back to `conn`'s own top-level role/engagementLength/compatibilityTag in that case.
[[nodiscard]] inline const CadBlockConnectionMode* CadBlockResolveMode(const CadBlockConnection& conn,
                                                                       CadConnectionModeTarget target) {
  if (conn.modes.empty())
    return nullptr;
  const CadBlockConnectionMode* fallback = nullptr;
  for (const CadBlockConnectionMode& m : conn.modes) {
    if (m.target == target)
      return &m;
    if (m.isDefault)
      fallback = &m;
  }
  return fallback;
}

/// Whether `conn` has a mode whose `target` EXACTLY matches \p target — never counting an
/// `isDefault` fallback (unlike `CadBlockResolveMode`). Used to rank an explicitly-tagged port
/// above one that merely falls back to a default mode for the same target: when a block has both a
/// port configured exactly for pipe ends and another whose single mode is flagged default (and so
/// would otherwise resolve for ANY target, pipe end included), the explicit one must win — the
/// point of tagging it at all (user request 2026-09-17, reported bug: a flange whose gasket-face
/// port and weld-neck port both had a single `isDefault`-flagged mode kept using the gasket-face
/// port for a pipe-end snap, because the default fallback made it look compatible too).
[[nodiscard]] inline bool CadBlockConnectionHasExactMode(const CadBlockConnection& conn,
                                                         CadConnectionModeTarget target) {
  for (const CadBlockConnectionMode& m : conn.modes) {
    if (m.target == target)
      return true;
  }
  return false;
}

/// Whether `conn` should even be OFFERED as a candidate when the nearby thing under the cursor
/// classifies as \p target (user request 2026-09-17: "detect what we are snapping to and use that
/// block's connection point logic" — a port configured for pipe ends should snap to pipe ends, one
/// configured for a flange face should snap to a flange face, not whichever happens to be closer).
/// A LEGACY connection point (`modes` empty) accepts every target, unchanged — it never discriminated
/// by kind and this does not start requiring it to. A multi-mode connection point accepts a target
/// only when `CadBlockResolveMode` actually finds something for it (an exact match, or a mode flagged
/// `isDefault` as a deliberate catch-all) — the same rule that already decides which mode APPLIES,
/// now also deciding whether the port is a candidate at all.
[[nodiscard]] inline bool CadBlockConnectionAcceptsTarget(const CadBlockConnection& conn,
                                                          CadConnectionModeTarget target) {
  if (conn.modes.empty())
    return true;
  return CadBlockResolveMode(conn, target) != nullptr;
}

/// A definition connection transformed into world/storage coordinates for a placed reference.
struct CadBlockWorldConnection {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  double nx = 0.0;
  double ny = 0.0;
  double nz = 1.0;
  std::string name;
  std::string nominalSize;
  int blockRefIndex = -1;
  /// The owning definition's piping part type (issue #496).
  CadPipePartType ownerPartType = CadPipePartType::None;
  /// What a part joined here sees: a flange's face or any other port. Picks that part's connection mode.
  CadConnectionModeTarget target = CadConnectionModeTarget::GenericPort;
};

/// One circle of \ref CadEntityStore::userCirclesCxCyZR: centre X, Y and Z, and radius (world units).
struct CadCircleRecord {
  double cx = 0.0;
  double cy = 0.0;
  double cz = 0.0;
  double r = 0.0;
};

/// One line segment of \ref CadEntityStore::userLinesFlat: start (x0, y0, z0) and end (x1, y1, z1).
struct CadLineRecord {
  double x0 = 0.0;
  double y0 = 0.0;
  double z0 = 0.0;
  double x1 = 0.0;
  double y1 = 0.0;
  double z1 = 0.0;
};

/// Position of a component inside one line segment (the order of \ref CadLineRecord).
enum class CadLineComponent : uint8_t { X0 = 0, Y0 = 1, Z0 = 2, X1 = 3, Y1 = 4, Z1 = 5 };

/// Position of a component inside one circle record (the order of \ref CadCircleRecord).
enum class CadCircleComponent : uint8_t { X = 0, Y = 1, Z = 2, Radius = 3 };

/// One vertex of \ref CadEntityStore::userPolylineVerts: X, Y and Z (world units, storage coordinates).
struct CadPolyVertex {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
};

/// Position of a component inside one polyline vertex (the order of \ref CadPolyVertex).
enum class CadVertexComponent : uint8_t { X = 0, Y = 1, Z = 2 };

struct CadEntityStore {
  /// Line vertices for GL: pairs (x,y,z) per endpoint; each segment is two endpoints.
  std::vector<double> userLinesFlat;
  std::vector<EntityAttributes> userLineAttrs;
  /// Each circle: center X, center Y, center Z, radius (world units) — stride 4 (REQ-057 /
  /// ADR-025 (a)). The centre's XYZ is contiguous so it reads like a point; the radius trails it.
  /// Z is absolute (ADR-025 D2). The circle lies in world XY unless `userCircleNormals`
  /// says otherwise (REQ-312), matching CadArc.
  std::vector<double> userCirclesCxCyZR;
  std::vector<EntityAttributes> userCircleAttrs;
  /// Plane normal per circle, 3 floats each (REQ-312) - parallel to `userCirclesCxCyZR` the way
  /// `userCircleAttrs` already is, and maintained at the same sites. A side-car rather than a
  /// wider stride because that 4-float stride is read directly at roughly 300 call sites and a
  /// stride mistake in a flat float array is silent (D-2026-08-31-f). World +Z is the default,
  /// which is every circle that existed before this field; `docinvariants` checks the count, so a
  /// desynchronised insert or erase fails loudly rather than mis-orienting a circle (REQ-204).
  std::vector<double> userCircleNormals;
  std::vector<CadArc> userArcs;
  std::vector<EntityAttributes> userArcAttrs;
  std::vector<CadEllipse> userEllipses;
  std::vector<EntityAttributes> userEllAttrs;
  /// Each polyline: vertex indices [\ref userPolylineOffsets[i], \ref userPolylineOffsets[i+1]); XYZ triplets in
  /// \ref userPolylineVerts.
  std::vector<int> userPolylineOffsets;
  std::vector<double> userPolylineVerts;
  /// REQ-316 / ADR-047: per-vertex DXF bulge (tan(theta/4); 0 = straight segment leaving this
  /// vertex). Parallel to the vertex list: size() == userPolylineVerts.size() / 3.
  std::vector<double> userPolylineVertsBulge;
  std::vector<uint8_t> userPolylineClosed;
  std::vector<EntityAttributes> userPolylineAttrs;

  std::vector<CadAnnotation> cadAnnotations;
  std::vector<EntityAttributes> cadAnnotationAttrs;
  /// Imported triangle meshes (REQ-063 / ADR-026). `shared_ptr<const>` so undo snapshots share the
  /// payload rather than copying it (architecture §11.5 as amended). "Editing" a mesh means
  /// replacing the pointer; never write through it.
  std::vector<std::shared_ptr<const CadMesh>> cadMeshes;
  std::vector<EntityAttributes> cadMeshAttrs;
  /// B-rep solids (REQ-313 / ADR-045, REQ-320 / ADR-051). `shared_ptr<const>` for the same reason
  /// meshes are: an undo snapshot shares the payload instead of copying it. A solid is REPLACED,
  /// never written through.
  std::vector<CadSolidPtr> cadSolids;
  std::vector<EntityAttributes> cadSolidAttrs;

  // --- Circle records (ADR-0010 phase 5) ---------------------------------------------------------
  // Migrated callers use these instead of computing `i * 4` into \ref userCirclesCxCyZR. Layout
  // readers (the GsIo file format, DocumentInvariants, the headless driver) still index it directly. The side-cars
  // (\ref userCircleAttrs, \ref userCircleNormals) stay the caller's to keep in step.

  /// Number of circle records in \ref userCirclesCxCyZR.
  [[nodiscard]] size_t circleCount() const { return userCirclesCxCyZR.size() / kCircleStride; }
  /// False when the flat store is not a whole number of records; readers that must skip a corrupt
  /// store check this first, as they did with `size() % 4`.
  [[nodiscard]] bool circleStoreWellFormed() const { return userCirclesCxCyZR.size() % kCircleStride == 0; }
  /// Circle \p i (requires `i < circleCount()`).
  [[nodiscard]] CadCircleRecord circle(size_t i) const {
    const size_t k = i * kCircleStride;
    return CadCircleRecord{userCirclesCxCyZR[k], userCirclesCxCyZR[k + 1], userCirclesCxCyZR[k + 2],
                           userCirclesCxCyZR[k + 3]};
  }
  /// Overwrites circle \p i in place (requires `i < circleCount()`).
  void setCircle(size_t i, const CadCircleRecord& c) {
    const size_t k = i * kCircleStride;
    userCirclesCxCyZR[k] = c.cx;
    userCirclesCxCyZR[k + 1] = c.cy;
    userCirclesCxCyZR[k + 2] = c.cz;
    userCirclesCxCyZR[k + 3] = c.r;
  }
  /// Appends one circle record.
  void pushCircle(const CadCircleRecord& c) {
    userCirclesCxCyZR.push_back(c.cx);
    userCirclesCxCyZR.push_back(c.cy);
    userCirclesCxCyZR.push_back(c.cz);
    userCirclesCxCyZR.push_back(c.r);
  }
  /// Removes circle \p i and shifts later records down (requires `i < circleCount()`).
  void eraseCircle(size_t i) {
    const auto first = userCirclesCxCyZR.begin() + static_cast<std::ptrdiff_t>(i * kCircleStride);
    userCirclesCxCyZR.erase(first, first + static_cast<std::ptrdiff_t>(kCircleStride));
  }
  /// One component of circle \p i by reference, for edit paths that store through an undo wrapper.
  [[nodiscard]] double& circleComponent(size_t i, CadCircleComponent which) {
    return userCirclesCxCyZR[i * kCircleStride + static_cast<size_t>(which)];
  }

  static constexpr size_t kCircleStride = 4;

  // --- Line records (ADR-0010 phase 5) -----------------------------------------------------------
  // Same rule as the circle records: migrated callers go through these, layout readers index
  // \ref userLinesFlat directly. \ref userLineAttrs stays the caller's to keep in step.

  /// Number of line segments in \ref userLinesFlat.
  [[nodiscard]] size_t lineCount() const { return userLinesFlat.size() / kLineStride; }
  /// False when the flat store is not a whole number of segments.
  [[nodiscard]] bool lineStoreWellFormed() const { return userLinesFlat.size() % kLineStride == 0; }
  /// Segment \p i (requires `i < lineCount()`).
  [[nodiscard]] CadLineRecord line(size_t i) const {
    const size_t k = i * kLineStride;
    return CadLineRecord{userLinesFlat[k], userLinesFlat[k + 1], userLinesFlat[k + 2],
                         userLinesFlat[k + 3], userLinesFlat[k + 4], userLinesFlat[k + 5]};
  }
  /// Overwrites segment \p i in place (requires `i < lineCount()`).
  void setLine(size_t i, const CadLineRecord& l) {
    const size_t k = i * kLineStride;
    userLinesFlat[k] = l.x0;
    userLinesFlat[k + 1] = l.y0;
    userLinesFlat[k + 2] = l.z0;
    userLinesFlat[k + 3] = l.x1;
    userLinesFlat[k + 4] = l.y1;
    userLinesFlat[k + 5] = l.z1;
  }
  /// Appends one segment.
  void pushLine(const CadLineRecord& l) {
    userLinesFlat.insert(userLinesFlat.end(), {l.x0, l.y0, l.z0, l.x1, l.y1, l.z1});
  }
  /// One component of segment \p i by reference, for edit paths that store through an undo wrapper.
  [[nodiscard]] double& lineComponent(size_t i, CadLineComponent which) {
    return userLinesFlat[i * kLineStride + static_cast<size_t>(which)];
  }
  /// Removes segment \p i and shifts later segments down (requires `i < lineCount()`).
  void eraseLine(size_t i) {
    const auto first = userLinesFlat.begin() + static_cast<std::ptrdiff_t>(i * kLineStride);
    userLinesFlat.erase(first, first + static_cast<std::ptrdiff_t>(kLineStride));
  }

  static constexpr size_t kLineStride = 6;

  // --- Polyline vertices (ADR-0010 phase 5) ------------------------------------------------------
  // Polyline offsets index vertices, not floats. Same rule as the line and circle records: migrated
  // callers go through these; the per-vertex side-cars (bulge, normal) stay the caller's to keep in step.

  /// Number of vertices in \ref userPolylineVerts.
  [[nodiscard]] size_t vertexCount() const { return userPolylineVerts.size() / kVertexStride; }
  /// False when the flat store is not a whole number of vertices.
  /// Vertex \p i (requires `i < vertexCount()`).
  [[nodiscard]] CadPolyVertex vertex(size_t i) const {
    const size_t k = i * kVertexStride;
    return CadPolyVertex{userPolylineVerts[k], userPolylineVerts[k + 1], userPolylineVerts[k + 2]};
  }
  /// Overwrites vertex \p i in place (requires `i < vertexCount()`).
  void setVertex(size_t i, const CadPolyVertex& v) {
    const size_t k = i * kVertexStride;
    userPolylineVerts[k] = v.x;
    userPolylineVerts[k + 1] = v.y;
    userPolylineVerts[k + 2] = v.z;
  }
  /// Appends one vertex.
  void pushVertex(const CadPolyVertex& v) { userPolylineVerts.insert(userPolylineVerts.end(), {v.x, v.y, v.z}); }
  /// Removes vertices [\p first, \p last) and shifts later vertices down.
  void eraseVertexRange(size_t first, size_t last) {
    userPolylineVerts.erase(userPolylineVerts.begin() + static_cast<std::ptrdiff_t>(first * kVertexStride),
                            userPolylineVerts.begin() + static_cast<std::ptrdiff_t>(last * kVertexStride));
  }
  /// One component of vertex \p i by reference, for edit paths that store through an undo wrapper.
  [[nodiscard]] double& vertexComponent(size_t i, CadVertexComponent which) {
    return userPolylineVerts[i * kVertexStride + static_cast<size_t>(which)];
  }

  static constexpr size_t kVertexStride = 3;
};

/// A block definition's own geometry (ADR-0010 / #1557 phase 3). The entity collections are the
/// shared \ref CadEntityStore, in block-local coordinates; the block adds only what a drawing does
/// not hold: the per-entity visibility-state tags and the nested INSERTs.
struct CadBlockContent : CadEntityStore {
  /// Per-line and per-circle visibility-state tags, parallel to their entity arrays.
  std::vector<std::string> lineVis;
  std::vector<std::string> circleVis;
  std::vector<CadBlockNested> nested;
  /// Hatches, solid or patterned. A drawing keeps its own beside the shared store too.
  std::vector<CadFilledRegion> cadFilledRegions;
  std::vector<EntityAttributes> cadFilledRegionAttrs;
};

/// Pressure class tag (issue #486, D-2026-09-12 decision 1). Fixed enum, not free text, so
/// library lookup and UI pickers use exact matches.
enum class CadPipePressureClass : std::uint8_t { None = 0, CS150, CS300 };

[[nodiscard]] inline std::string_view CadPipePressureClassTag(CadPipePressureClass c) {
  switch (c) {
    case CadPipePressureClass::CS150: return "CS150";
    case CadPipePressureClass::CS300: return "CS300";
    case CadPipePressureClass::None:
    default: return "";
  }
}

[[nodiscard]] inline CadPipePressureClass ParseCadPipePressureClass(std::string_view s) {
  if (s == "CS150") return CadPipePressureClass::CS150;
  if (s == "CS300") return CadPipePressureClass::CS300;
  return CadPipePressureClass::None;
}

struct CadBlockDefinition {
  std::uint64_t id = 0;
  std::string name;
  /// True when \p name is an AutoCAD dynamic-block anonymous instance block (`*U…`).
  bool dynamicAnonymous = false;
  std::string description;
  double baseX = 0.0;
  double baseY = 0.0;
  double baseZ = 0.0;
  std::string units = "unitless";
  CadBlockContent content;
  std::vector<CadBlockAttrDef> attrDefs;
  std::vector<CadBlockParameter> parameters;
  std::vector<CadBlockAction> actions;
  std::vector<std::string> visibilityStates;
  std::vector<CadBlockConnection> connections;
  std::string metadata;
  /// Piping fitting metadata (issue #486 increment A1). `partType == None` means this block is
  /// not tagged as a piping catalog part; `nominalSize`/`pressureClass`/`partNumber` are then
  /// ignored by the library lookup.
  CadPipePartType partType = CadPipePartType::None;
  std::string nominalSize;
  CadPipePressureClass pressureClass = CadPipePressureClass::None;
  std::string partNumber;
};

/// One row of the block library: the drawing's own definitions, plus the bundled/user files not yet
/// imported. `partType`/`nominalSize`/`pressureClass` (issue #486 increment A5) come from the
/// definition itself when it is already imported, or from a LIBEXPORT `.json` sidecar beside an
/// unimported file — read WITHOUT importing, so a pane or palette can filter before the user picks
/// anything.
///
/// Lives here beside CadBlockDefinition rather than in `CadBlocks.hpp` (its original home)
/// because `AppCommandState` caches a listing of these (REQ-350), and `CadBlocks.hpp` sits ABOVE
/// `AppCommandState` — a plain description of a library file belongs at the level of the data it
/// describes, not at the level of the code that scans for it.
struct CadBlockLibraryEntry {
  std::string name;
  std::string path;
  bool imported = false;
  bool isFitting = false;
  CadPipePartType partType = CadPipePartType::None;
  std::string nominalSize;
  std::string secondSize;  ///< a reducer's small end or a branch's size, when it is known to differ
  std::string description;
  CadPipePressureClass pressureClass = CadPipePressureClass::None;
  bool standard = false;   ///< one GoSurvey makes itself (`StandardPipeParts.hpp`)
  bool automatic = false;  ///< the standard part PIPERUN places for its type and sizes
};

struct CadBlockRef {
  std::string defName;
  /// Named dynamic-block definition when \p defName is `*U…` (empty when unknown).
  std::string dynamicCanonicalName;
  CadBlockXform xf;
  std::vector<CadBlockAttrValue> attributes;
  std::vector<CadBlockParameter> paramState;
  std::string visState;
  /// When true, insert scale follows viewport scale on the sheet (issue #622).
  bool annotative = false;
  /// When non-empty, draw only at these SCALE dictionary names; empty = every scale (issue #622).
  std::vector<std::string> annotativeVisibleScaleNames;
};

/// Drawing-only CAD entity collections, layered on the block-capable entity store. These values
/// travel with drawing content, undo frames, and tabs; keeping them out of CadEntityStore prevents
/// BEDIT from capturing drawing-only kinds into block definitions.
struct CadDrawingEntityStore : CadEntityStore {
  /// Plane normal per polyline vertex, parallel to `userPolylineVerts` (stride 3). Consulted only
  /// for the segment leaving a vertex with a nonzero bulge; world +Z is the legacy default.
  std::vector<double> userPolylineVertsNormal;
  /// HATCH fills represented by closed boundary loops; SOLID or a named pattern controls display.
  std::vector<CadFilledRegion> cadFilledRegions;
  std::vector<EntityAttributes> cadFilledRegionAttrs;
  /// Drawing TABLE entities and their named styles.
  std::vector<CadTable> cadTables;
  std::vector<EntityAttributes> cadTableAttrs;
  std::vector<CadTableStyle> tableStyles = CadTableBuiltinStyles();
  /// Geolocation labels, multileaders and 3D NURBS spline entities.
  std::vector<CadPositionMarker> cadPositionMarkers;
  std::vector<EntityAttributes> cadPositionMarkerAttrs;
  std::vector<CadMultileader> cadMultileaders;
  std::vector<EntityAttributes> cadMultileaderAttrs;
  std::vector<CadSpline> cadSplines;
  std::vector<EntityAttributes> cadSplineAttrs;
  /// CAD POINT entities and their drawing-wide AutoCAD display settings.
  std::vector<CadPoint> cadPoints;
  std::vector<EntityAttributes> cadPointAttrs;
  int pdMode = 0;
  double pdSize = 0.0;
  /// Pipe-run paths and network membership metadata; derived swept solids remain transient.
  std::vector<CadPipeRun> cadPipeRuns;
  std::vector<EntityAttributes> cadPipeRunAttrs;
  std::vector<CadPipingSystem> cadPipingSystems;
  /// Definitions and placed references share the Document-owned block tables.
  std::vector<CadBlockDefinition> blockDefs;
  std::vector<CadBlockRef> cadBlockRefs;
  std::vector<EntityAttributes> cadBlockRefAttrs;
  /// Layer and named style tables owned by the drawing. Current selections stay with DrawingContent.
  std::vector<CadLayerRow> drawingLayerTable;
  std::vector<TextStyle> textStyles;
  std::vector<DimensionStyle> dimensionStyles = DimensionStyles::DefaultStyles();
  std::vector<MultileaderStyle> multileaderStyles = MultileaderStyles::DefaultStyles();
};

/// Scales an insert uniformly about its insertion point for annotative display through \p vp.
[[nodiscard]] inline CadBlockRef CadBlockRefForAnnotativeViewport(const CadBlockRef& ref, double displayScaleFactor) {
  if (displayScaleFactor <= 0.0 || std::fabs(displayScaleFactor - 1.0) < 1.0e-6)
    return ref;
  CadBlockRef out = ref;
  out.xf.sx *= displayScaleFactor;
  out.xf.sy *= displayScaleFactor;
  out.xf.sz *= displayScaleFactor;
  return out;
}

struct CadBlockWorldSeg {
  double x0 = 0.0, y0 = 0.0, z0 = 0.0;
  double x1 = 0.0, y1 = 0.0, z1 = 0.0;
  EntityAttributes attr;
  /// A chord of a curve (issue #1732): only the curve's own ends, and the middle of an arc, are snap points.
  bool chord = false;
  bool startsCurve = false, endsCurve = false, middleAtEnd = false;
};

struct CadBlockWorldPoint {
  double x = 0.0, y = 0.0, z = 0.0;
};

/// A B-rep solid from a placed block reference, transformed into world/storage coordinates (issue #475
/// increment 2). The definition's payload is never mutated — this is a linked, instanced view.
struct CadBlockWorldSolid {
  CadSolidPtr solid;
  EntityAttributes attr;
};

/// AutoCAD dynamic-block inserts reference an anonymous `*U…` block holding the evaluated geometry.
[[nodiscard]] inline bool CadBlockNameIsDynamicAnonymous(std::string_view name) {
  return name.size() >= 2 && name[0] == '*' && (name[1] == 'U' || name[1] == 'u');
}

[[nodiscard]] inline bool CadBlockEqCi(std::string_view a, std::string_view b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    const unsigned char ca = static_cast<unsigned char>(a[i]);
    const unsigned char cb = static_cast<unsigned char>(b[i]);
    const char la = static_cast<char>((ca >= 'A' && ca <= 'Z') ? (ca - 'A' + 'a') : ca);
    const char lb = static_cast<char>((cb >= 'A' && cb <= 'Z') ? (cb - 'A' + 'a') : cb);
    if (la != lb)
      return false;
  }
  return true;
}

inline void CadBlockXformPoint(const CadBlockXform& xf, double lx, double ly, double lz, double* wx, double* wy,
                               double* wz) {
  assert(wx != nullptr);
  assert(wy != nullptr);
  double x = lx * static_cast<double>(xf.sx);
  double y = ly * static_cast<double>(xf.sy);
  double z = lz * static_cast<double>(xf.sz);
  if (xf.rotZ != 0.0) {
    const double c = std::cos(xf.rotZ);
    const double s = std::sin(xf.rotZ);
    const double nx = x * c - y * s;
    const double ny = x * s + y * c;
    x = nx;
    y = ny;
  }
  if (xf.rotY != 0.0) {
    const double c = std::cos(static_cast<double>(xf.rotY));
    const double s = std::sin(static_cast<double>(xf.rotY));
    const double nx = x * c + z * s;
    const double nz = -x * s + z * c;
    x = nx;
    z = nz;
  }
  if (xf.rotX != 0.0) {
    const double c = std::cos(static_cast<double>(xf.rotX));
    const double s = std::sin(static_cast<double>(xf.rotX));
    const double ny = y * c - z * s;
    const double nz = y * s + z * c;
    y = ny;
    z = nz;
  }
  *wx = x + xf.x;
  *wy = y + xf.y;
  if (wz)
    *wz = z + xf.z;
}

/// The definition point that \ref CadBlockXformPoint carries to (wx, wy, wz). An axis scaled to nothing
/// gives 0 there.
inline void CadBlockXformInversePoint(const CadBlockXform& xf, double wx, double wy, double wz, double* lx, double* ly,
                                      double* lz) {
  assert(lx != nullptr && ly != nullptr && lz != nullptr);
  const auto turn = [](double angle, double* a, double* b) {
    const double c = std::cos(angle), s = std::sin(angle), na = *a * c - *b * s, nb = *a * s + *b * c;
    *a = na;
    *b = nb;
  };
  double x = wx - xf.x, y = wy - xf.y, z = wz - xf.z;
  turn(-static_cast<double>(xf.rotX), &y, &z);
  turn(-static_cast<double>(xf.rotY), &z, &x);
  turn(-xf.rotZ, &x, &y);
  const auto over = [](double v, double scale) { return std::fabs(scale) > 1.0e-12 ? v / static_cast<double>(scale) : 0.0; };
  *lx = over(x, xf.sx);
  *ly = over(y, xf.sy);
  *lz = over(z, xf.sz);
}

/// \ref CadBlockXformPoint without the move: scaled, then turned about Z, Y and X.
inline void CadBlockXformDirection(const CadBlockXform& xf, double lx, double ly, double lz, double* wx, double* wy,
                                   double* wz) {
  assert(wx != nullptr);
  assert(wy != nullptr);
  double x = static_cast<double>(lx) * static_cast<double>(xf.sx);
  double y = static_cast<double>(ly) * static_cast<double>(xf.sy);
  double z = static_cast<double>(lz) * static_cast<double>(xf.sz);
  if (xf.rotZ != 0.0) {
    const double c = std::cos(xf.rotZ);
    const double s = std::sin(xf.rotZ);
    const double nx = x * c - y * s;
    const double ny = x * s + y * c;
    x = nx;
    y = ny;
  }
  if (xf.rotY != 0.0) {
    const double c = std::cos(static_cast<double>(xf.rotY));
    const double s = std::sin(static_cast<double>(xf.rotY));
    const double nx = x * c + z * s;
    const double nz = -x * s + z * c;
    x = nx;
    z = nz;
  }
  if (xf.rotX != 0.0) {
    const double c = std::cos(static_cast<double>(xf.rotX));
    const double s = std::sin(static_cast<double>(xf.rotX));
    const double ny = y * c - z * s;
    const double nz = y * s + z * c;
    y = ny;
    z = nz;
  }
  *wx = x;
  *wy = y;
  if (wz)
    *wz = z;
}

namespace cadblock_detail {

/// The angles of rotation matrix \p m[row][col] in the order \ref CadBlockXformPoint turns by them: Z first, then Y,
/// then X, so \p m = Rx * Ry * Rz.
inline void EulerXYZFromMatrix(const double m[3][3], CadBlockXform* xf) {
  const double cy = std::hypot(m[0][0], m[0][1]);
  xf->rotY = std::atan2(m[0][2], cy);
  if (cy > 1e-9) {
    xf->rotX = std::atan2(-m[1][2], m[2][2]);
    xf->rotZ = std::atan2(-m[0][1], m[0][0]);
  } else {  // turned square on: X and Z turn the same way, so X takes both
    xf->rotX = std::atan2(m[2][1], m[1][1]);
    xf->rotZ = 0.0;
  }
}

inline void RotationFromUnitToUnit(double ax, double ay, double az, double bx, double by, double bz, CadBlockXform* xf) {
  assert(xf != nullptr);
  using ray3d::Cross;
  using ray3d::Dot;
  using ray3d::Length;
  using ray3d::Normalize;
  using ray3d::RotateVectorAboutAxis;
  using ray3d::Vec3;
  const Vec3 a = Normalize({static_cast<double>(ax), static_cast<double>(ay), static_cast<double>(az)});
  const Vec3 b = Normalize({static_cast<double>(bx), static_cast<double>(by), static_cast<double>(bz)});
  if (Length(a) < 0.5 || Length(b) < 0.5)
    return;
  Vec3 axis = Cross(a, b);
  const double cl = Dot(a, b);
  double angle = 0.0;
  if (Length(axis) < 1e-12) {
    if (cl > 0.999999) {
      xf->rotX = 0.0;
      xf->rotY = 0.0;
      xf->rotZ = 0.0;
      return;
    }
    angle = 3.141592653589793;
    const Vec3 perp = std::fabs(a.x) < 0.9 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0};
    axis = Normalize(Cross(a, perp));
  } else {
    axis = Normalize(axis);
    angle = std::atan2(ray3d::Length(Cross(a, b)), cl);
  }
  const auto rotCol = [&](double vx, double vy, double vz, int col, double m[3][3]) {
    const Vec3 v = RotateVectorAboutAxis({static_cast<double>(vx), static_cast<double>(vy), static_cast<double>(vz)},
                                         axis, angle);
    m[0][col] = v.x;
    m[1][col] = v.y;
    m[2][col] = v.z;
  };
  double m[3][3]{};
  rotCol(1.0, 0.0, 0.0, 0, m);
  rotCol(0.0, 1.0, 0.0, 1, m);
  rotCol(0.0, 0.0, 1.0, 2, m);
  EulerXYZFromMatrix(m, xf);
}

/// Rotation aligning TWO local direction pairs simultaneously: \p a1 -> \p b1 AND \p a2 -> \p b2
/// (issue #486 increment B5). Needed to orient a two-port fitting (an elbow) so BOTH its connection
/// normals match the two pipe legs at a bend at once — `RotationFromUnitToUnit`'s single-direction
/// alignment leaves the "roll" about the aligned axis wherever the minimal rotation happens to put
/// it, which a second constraint cannot then steer.
///
/// Built from two orthonormal frames (one from \p a1/\p a2, one from \p b1/\p b2 — the local frame's
/// own "up" and target frame's own "up" are each derived the SAME way from their pair's cross
/// product, so the same handedness convention applies on both sides) rather than composing two
/// single-axis rotations, which is both simpler and exact rather than iterative.
///
/// Assumes the angle between \p a1/\p a2 already equals the angle between \p b1/\p b2 (true for a
/// correctly authored fitting whose PART TYPE tag actually matches the corner's own snapped bend
/// angle — see `ElbowPartTypeForSnappedAngleDeg`); if the two frames disagree, the TARGET pair (\p
/// b1/\p b2) wins — \p a2 only supplies which way is "up" for the local frame, never a magnitude.
/// No-op (identity-ish, whatever \p xf already held) if either pair is degenerate (collinear).
[[nodiscard]] inline bool RotationAligningTwoDirections(ray3d::Vec3 a1, ray3d::Vec3 a2, ray3d::Vec3 b1,
                                                         ray3d::Vec3 b2, CadBlockXform* xf) {
  assert(xf != nullptr);
  using ray3d::Cross;
  using ray3d::Length;
  using ray3d::Normalize;
  a1 = Normalize(a1);
  b1 = Normalize(b1);
  ray3d::Vec3 az = Cross(a1, a2);
  ray3d::Vec3 bz = Cross(b1, b2);
  if (Length(az) < 1e-9 || Length(bz) < 1e-9)
    return false;
  az = Normalize(az);
  bz = Normalize(bz);
  const ray3d::Vec3 ay = Cross(az, a1);
  const ray3d::Vec3 by = Cross(bz, b1);
  // Columns of Ua: (a1, ay, az); columns of Ub: (b1, by, bz) — both orthonormal. R = Ub * Ua^T maps
  // a1->b1, ay->by, az->bz (and therefore a2, which lies in the a1/ay plane, to the matching
  // combination of b1/by — i.e. to b2 whenever the angle assumption above holds).
  const double Ua[3][3] = {{a1.x, ay.x, az.x}, {a1.y, ay.y, az.y}, {a1.z, ay.z, az.z}};
  const double Ub[3][3] = {{b1.x, by.x, bz.x}, {b1.y, by.y, bz.y}, {b1.z, by.z, bz.z}};
  double R[3][3]{};
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) {
      double s = 0.0;
      for (int k = 0; k < 3; ++k)
        s += Ub[i][k] * Ua[j][k];
      R[i][j] = s;
    }
  }
  EulerXYZFromMatrix(R, xf);
  return true;
}

} // namespace cadblock_detail

/// Orient \p xf so the source connection direction anti-aligns with the target outward normal, then
/// translate so the source connection point coincides with the target (issue #475 increment 5).
inline void CadBlockSnapInsertToConnection(const CadBlockConnection& src, double tgtX, double tgtY, double tgtZ,
                                           double tgtNx, double tgtNy, double tgtNz, CadBlockXform* xf) {
  assert(xf != nullptr);
  double snx = src.nx;
  double sny = src.ny;
  double snz = src.nz;
  const double sl = std::sqrt(snx * snx + sny * sny + snz * snz);
  if (sl > 1.0e-8) {
    snx /= sl;
    sny /= sl;
    snz /= sl;
  }
  double antiX = -tgtNx;
  double antiY = -tgtNy;
  double antiZ = -tgtNz;
  const double tl = std::sqrt(antiX * antiX + antiY * antiY + antiZ * antiZ);
  if (tl > 1.0e-8) {
    antiX /= tl;
    antiY /= tl;
    antiZ /= tl;
  }
  cadblock_detail::RotationFromUnitToUnit(snx, sny, snz, antiX, antiY, antiZ, xf);
  double wx = 0.0;
  double wy = 0.0;
  double wz = 0.0;
  CadBlockXform tmp = *xf;
  tmp.x = 0.0;
  tmp.y = 0.0;
  tmp.z = 0.0;
  CadBlockXformPoint(tmp, src.x, src.y, src.z, &wx, &wy, &wz);
  xf->x = tgtX - wx;
  xf->y = tgtY - wy;
  xf->z = tgtZ - wz;
}

/// Orients \p xf (rotation only — call before setting a translation) so a two-port fitting's own
/// two connection normals (\p nearLocal, \p farLocal) match two ANTI-aligned world directions at
/// once: \p nearLocal -> `-incomingDir`, \p farLocal -> `outgoingDir` (issue #486 increment B5). The
/// two-port counterpart of `CadBlockSnapInsertToConnection`'s single-port alignment, used to
/// auto-insert an elbow at a pipe bend where BOTH of the elbow's ports must match a leg direction
/// simultaneously — a single-port alignment leaves the roll about that axis undetermined, which is
/// exactly the ambiguity a bend cannot tolerate (the elbow would still point the wrong way out).
[[nodiscard]] inline bool CadBlockOrientTwoPortFitting(const ray3d::Vec3& nearLocal, const ray3d::Vec3& farLocal,
                                                        const ray3d::Vec3& incomingDir, const ray3d::Vec3& outgoingDir,
                                                        CadBlockXform* xf) {
  const ray3d::Vec3 bNear = ray3d::Scale(incomingDir, -1.0);
  return cadblock_detail::RotationAligningTwoDirections(nearLocal, farLocal, bNear, outgoingDir, xf);
}

/// Classifies a placed connection port as a smart-mode snap target (issue #496): a port of a flange or a
/// flanged nozzle reads as `FlangeFace`, any other fitting/block's port reads as `GenericPort`. So does the end
/// of a flange or nozzle that \p port says is for the pipe: what goes there is welded on, not bolted.
[[nodiscard]] inline CadConnectionModeTarget CadBlockClassifyPortTarget(CadPipePartType ownerPartType,
                                                                        const CadBlockConnection* port = nullptr) {
  if (ownerPartType != CadPipePartType::Flange && ownerPartType != CadPipePartType::Nozzle)
    return CadConnectionModeTarget::GenericPort;
  if (port && CadBlockConnectionHasExactMode(*port, CadConnectionModeTarget::PipeEnd) &&
      !CadBlockConnectionHasExactMode(*port, CadConnectionModeTarget::FlangeFace))
    return CadConnectionModeTarget::GenericPort;
  return CadConnectionModeTarget::FlangeFace;
}

/// Applies a resolved mode's extra engagement translation on top of an already-computed snap
/// transform (issue #496): slides the fitting further along its own connection normal, in world
/// space, by \p mode's engagement length. No-op for a legacy connection (`mode == nullptr`) or a
/// zero engagement length.
inline void CadBlockApplyConnectionModeOffset(const CadBlockConnection& src, const CadBlockConnectionMode* mode,
                                              CadBlockXform* xf) {
  assert(xf != nullptr);
  if (!mode || mode->engagementLength == 0.0)
    return;
  double wnx = 0.0, wny = 0.0, wnz = 0.0;
  CadBlockXformDirection(*xf, src.nx, src.ny, src.nz, &wnx, &wny, &wnz);
  const double l = std::sqrt(wnx * wnx + wny * wny + wnz * wnz);
  if (l > 1.0e-8) {
    wnx /= l;
    wny /= l;
    wnz /= l;
  }
  xf->x += wnx * mode->engagementLength;
  xf->y += wny * mode->engagementLength;
  xf->z += wnz * mode->engagementLength;
}

/// Where a block's own axes and origin go in the drawing. It can also say what a \ref CadBlockXform cannot: a block
/// turned inside one stretched unevenly comes out leaning, its corners no longer square.
struct CadBlockPlacement {
  ray3d::Vec3 x{1.0, 0.0, 0.0}, y{0.0, 1.0, 0.0}, z{0.0, 0.0, 1.0}, origin{0.0, 0.0, 0.0};

  [[nodiscard]] ray3d::Vec3 direction(const ray3d::Vec3& v) const {
    return ray3d::Add(ray3d::Add(ray3d::Scale(x, v.x), ray3d::Scale(y, v.y)), ray3d::Scale(z, v.z));
  }
};

[[nodiscard]] inline CadBlockPlacement CadBlockPlacementOf(const CadBlockXform& xf) {
  CadBlockPlacement p;
  CadBlockXformDirection(xf, 1.0, 0.0, 0.0, &p.x.x, &p.x.y, &p.x.z);
  CadBlockXformDirection(xf, 0.0, 1.0, 0.0, &p.y.x, &p.y.y, &p.y.z);
  CadBlockXformDirection(xf, 0.0, 0.0, 1.0, &p.z.x, &p.z.y, &p.z.z);
  p.origin = {xf.x, xf.y, xf.z};
  return p;
}

/// \p child as placed inside \p parent. False when the result leans, so that no insert can say it: \p out is then the
/// nearest insert to it, and \ref CadBlockPlacement the truth.
[[nodiscard]] inline bool CadBlockCompose(const CadBlockXform& parent, const CadBlockXform& child, CadBlockXform* out) {
  assert(out != nullptr);
  *out = parent;
  CadBlockXformPoint(parent, child.x, child.y, child.z, &out->x, &out->y, &out->z);
  out->sx *= child.sx;
  out->sy *= child.sy;
  out->sz *= child.sz;
  const bool turned = child.rotX != 0.0 || child.rotY != 0.0 || child.rotZ != 0.0;
  if (!turned)
    return true;
  const bool inPlan = parent.rotX == 0.0 && parent.rotY == 0.0 && child.rotX == 0.0 && child.rotY == 0.0;
  if (inPlan && parent.sx == parent.sy) {
    out->rotZ += child.rotZ;
    return true;
  }
  const CadBlockPlacement p = CadBlockPlacementOf(parent), c = CadBlockPlacementOf(child);
  ray3d::Vec3 axis[3] = {p.direction(c.x), p.direction(c.y), p.direction(c.z)};
  double* const scale[3] = {&out->sx, &out->sy, &out->sz};
  double size[3];
  for (int i = 0; i < 3; ++i) {
    size[i] = ray3d::Length(axis[i]);
    if (!(size[i] > 1e-300))
      return false;
  }
  bool square = true;
  for (int i = 0; i < 3; ++i)
    square = square && std::fabs(ray3d::Dot(axis[i], axis[(i + 1) % 3])) <= 1e-12 * size[i] * size[(i + 1) % 3];
  for (int i = 0; i < 3; ++i) {
    *scale[i] = std::copysign(size[i], *scale[i]);
    axis[i] = ray3d::Scale(axis[i], 1.0 / *scale[i]);
  }
  if (!square) {  // the nearest: X as it is, and Y and Z squared up to it
    axis[2] = ray3d::Normalize(ray3d::Cross(axis[0], axis[1]));
    axis[1] = ray3d::Cross(axis[2], axis[0]);
  }
  const double m[3][3] = {{axis[0].x, axis[1].x, axis[2].x}, {axis[0].y, axis[1].y, axis[2].y}, {axis[0].z, axis[1].z, axis[2].z}};
  cadblock_detail::EulerXYZFromMatrix(m, out);
  return square;
}

inline bool CadBlockNameIsMatchline(std::string_view name) {
  if (name.size() < 11)
    return false;
  return CadBlockEqCi(name.substr(0, 11), "_matchline_");
}

[[nodiscard]] inline int CadBlockFindDef(const std::vector<CadBlockDefinition>& defs, std::string_view name) {
  for (int i = 0; i < static_cast<int>(defs.size()); ++i) {
    if (CadBlockEqCi(defs[static_cast<size_t>(i)].name, name))
      return i;
  }
  return -1;
}

/// Capture the definitions reachable from the copied INSERTs, including dynamic source definitions.
inline void CadBlockCaptureReferencedDefs(const std::vector<CadBlockDefinition>& source,
                                          const std::vector<CadBlockRef>& refs,
                                          std::vector<CadBlockDefinition>& captured) {
  std::vector<int> pending;
  std::vector<bool> seen(source.size());
  const auto enqueue = [&](std::string_view name) {
    if (name.empty())
      return;
    const int index = CadBlockFindDef(source, name);
    if (index >= 0 && !seen[index]) {
      seen[index] = true;
      pending.push_back(index);
    }
  };
  for (const CadBlockRef& ref : refs) {
    enqueue(ref.defName);
    enqueue(ref.dynamicCanonicalName);
  }
  for (size_t i = 0; i < pending.size(); ++i) {
    const CadBlockDefinition& def = source[pending[i]];
    captured.push_back(def);
    for (const CadBlockNested& child : def.content.nested)
      enqueue(child.defName);
  }
}

/// Prepare private copies for insertion. Resolve all names before rewriting any references so
/// shared dependencies use the same name and generated names cannot shadow a source definition.
/// Returns the first missing geometry definition, or nullptr on success.
[[nodiscard]] inline const std::string* CadBlockPreparePaste(
    const std::vector<CadBlockDefinition>& destination, std::vector<CadBlockDefinition>& defs,
    std::vector<CadBlockRef>& refs) {
  for (const CadBlockRef& ref : refs) {
    if (CadBlockFindDef(defs, ref.defName) < 0)
      return &ref.defName;
  }
  for (const CadBlockDefinition& def : defs) {
    for (const CadBlockNested& child : def.content.nested) {
      if (CadBlockFindDef(defs, child.defName) < 0)
        return &child.defName;
    }
  }

  std::vector<std::string> names;
  for (const CadBlockDefinition& def : defs) {
    std::string name = def.name;
    if (CadBlockFindDef(destination, name) >= 0) {
      for (size_t suffix = 1;; ++suffix) {
        name = def.name + "_paste" + std::to_string(suffix);
        if (CadBlockFindDef(destination, name) < 0 && CadBlockFindDef(defs, name) < 0)
          break;
      }
    }
    names.push_back(std::move(name));
  }

  const auto remap = [&](std::string& name) {
    const int index = CadBlockFindDef(defs, name);
    if (index >= 0)
      name = names[index];
  };
  for (CadBlockRef& ref : refs) {
    remap(ref.defName);
    if (!ref.dynamicCanonicalName.empty())
      remap(ref.dynamicCanonicalName);
  }
  for (CadBlockDefinition& def : defs) {
    def.id = 0;
    for (CadBlockNested& child : def.content.nested)
      remap(child.defName);
  }
  for (size_t i = 0; i < defs.size(); ++i)
    defs[i].name = std::move(names[i]);
  return nullptr;
}

[[nodiscard]] inline int CadBlockFindConnection(const CadBlockDefinition& def, std::string_view name) {
  for (int i = 0; i < static_cast<int>(def.connections.size()); ++i) {
    if (CadBlockEqCi(def.connections[static_cast<size_t>(i)].name, name))
      return i;
  }
  return -1;
}

inline void CadBlockCollectWorldConnections(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& ref,
                                            int refIndex, std::vector<CadBlockWorldConnection>* out) {
  assert(out != nullptr);
  const int di = CadBlockFindDef(defs, ref.defName);
  if (di < 0)
    return;
  const CadBlockDefinition& def = defs[static_cast<size_t>(di)];
  for (const CadBlockConnection& c : def.connections) {
    CadBlockWorldConnection wc;
    wc.name = c.name;
    wc.nominalSize = c.nominalSize;
    wc.blockRefIndex = refIndex;
    wc.ownerPartType = def.partType;
    wc.target = CadBlockClassifyPortTarget(def.partType, &c);
    CadBlockXformPoint(ref.xf, c.x, c.y, c.z, &wc.x, &wc.y, &wc.z);
    CadBlockXformDirection(ref.xf, c.nx, c.ny, c.nz, &wc.nx, &wc.ny, &wc.nz);
    const double dl = std::sqrt(wc.nx * wc.nx + wc.ny * wc.ny + wc.nz * wc.nz);
    if (dl > 1.0e-8) {
      wc.nx /= dl;
      wc.ny /= dl;
      wc.nz /= dl;
    }
    out->push_back(std::move(wc));
  }
}

[[nodiscard]] inline double CadBlockParamValue(const CadBlockRef& ref, const CadBlockDefinition& def,
                                              std::string_view name) {
  for (const CadBlockParameter& p : ref.paramState) {
    if (CadBlockEqCi(p.name, name))
      return p.value;
  }
  for (const CadBlockParameter& p : def.parameters) {
    if (CadBlockEqCi(p.name, name))
      return p.value;
  }
  return 0.0;
}

[[nodiscard]] inline std::string CadBlockLabelGroupOf(std::string_view tagOrText) {
  std::string l(tagOrText);
  for (char& c : l) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  if (l.find("sheet") != std::string::npos || l == "n#")
    return "SHEET";
  if (l.find("north") != std::string::npos || l.find("east") != std::string::npos || l == "n:" || l == "e:")
    return "NORTH";
  if (l.find("match") != std::string::npos)
    return "SHEET";
  return {};
}

[[nodiscard]] inline bool CadBlockActionApplies(const CadBlockAction& a, std::string_view prim,
                                                std::string_view group) {
  if (!a.applyTo.empty() && !CadBlockEqCi(a.applyTo, prim))
    return false;
  if (!a.labelGroup.empty() && !CadBlockEqCi(a.labelGroup, group))
    return false;
  return true;
}

template <class T>
inline void CadBlockApplyActionsToPoint(const CadBlockDefinition& def, const CadBlockRef& ref, T* x, T* y,
                                        std::string_view prim = {}, std::string_view group = {}) {
  assert(x != nullptr);
  assert(y != nullptr);
  // AutoCAD `*U` instance blocks already carry evaluated geometry (REQ-369 increment 2).
  if (def.dynamicAnonymous)
    return;
  for (const CadBlockAction& a : def.actions) {
    if (!CadBlockActionApplies(a, prim, group))
      continue;
    // Already-authored matchlines still carry DistNeg/DistPos Stretch on labels; skip those so
    // INSERT endpoint grips match AutoCAD (bar only).
    if (CadBlockNameIsMatchline(def.name) && a.kind == CadBlockActionKind::Stretch &&
        CadBlockEqCi(a.applyTo, "labels") &&
        (CadBlockEqCi(a.paramName, "DistNeg") || CadBlockEqCi(a.paramName, "DistPos")))
      continue;
    const double v = static_cast<double>(CadBlockParamValue(ref, def, a.paramName));
    if (a.kind == CadBlockActionKind::Move) {
      *x = static_cast<T>(static_cast<double>(*x) + static_cast<double>(a.dirX) * v);
      *y = static_cast<T>(static_cast<double>(*y) + static_cast<double>(a.dirY) * v);
    } else if (a.kind == CadBlockActionKind::Stretch) {
      const double px = static_cast<double>(*x) - static_cast<double>(a.originX);
      const double py = static_cast<double>(*y) - static_cast<double>(a.originY);
      const double along = px * static_cast<double>(a.dirX) + py * static_cast<double>(a.dirY);
      if (along >= static_cast<double>(a.threshold)) {
        *x = static_cast<T>(static_cast<double>(*x) + static_cast<double>(a.dirX) * v);
        *y = static_cast<T>(static_cast<double>(*y) + static_cast<double>(a.dirY) * v);
      }
    } else if (a.kind == CadBlockActionKind::Rotate) {
      const double c = std::cos(v);
      const double s = std::sin(v);
      const double dx = static_cast<double>(*x) - static_cast<double>(a.originX);
      const double dy = static_cast<double>(*y) - static_cast<double>(a.originY);
      *x = static_cast<T>(static_cast<double>(a.originX) + dx * c - dy * s);
      *y = static_cast<T>(static_cast<double>(a.originY) + dx * s + dy * c);
    } else if (a.kind == CadBlockActionKind::Scale) {
      const double f = (v == 0.0) ? 1.0 : v;
      *x = static_cast<T>(static_cast<double>(a.originX) + (static_cast<double>(*x) - static_cast<double>(a.originX)) * f);
      *y = static_cast<T>(static_cast<double>(a.originY) + (static_cast<double>(*y) - static_cast<double>(a.originY)) * f);
    } else if (a.kind == CadBlockActionKind::Flip) {
      if (v >= 0.5)
        *x = static_cast<T>(2.0 * static_cast<double>(a.originX) - static_cast<double>(*x));
    }
  }
}

[[nodiscard]] inline bool CadBlockVisHidden(const std::string& primVis, const std::string& active) {
  if (primVis.empty() || active.empty())
    return false;
  return !CadBlockEqCi(primVis, active);
}

/// The attributes a block's primitive is drawn with, given the insert that places it.
///
/// ByBlock takes the insert's value. A primitive on layer 0 **follows the insert fully**
/// (D-2026-09-28-h): it moves to the insert's layer — AutoCAD's layer-0 rule, so turning the
/// insert's layer Off / Frozen hides it — and a ByLayer colour / linetype on it takes the insert's
/// own, so recolouring a block (a pipe fitting drawn on layer 0) recolours its content. AutoCAD
/// would leave that last case on the layer's colour; the user chose "the block's colour wins".
[[nodiscard]] inline EntityAttributes CadBlockResolveAttr(const EntityAttributes& prim, const EntityAttributes& insert) {
  EntityAttributes o = prim;
  const bool onLayer0 = prim.layer.empty() || prim.layer == "0";
  const auto follows = [&](const std::string& v) {
    return v.empty() || CadBlockEqCi(v, "ByBlock") || (onLayer0 && CadBlockEqCi(v, "ByLayer"));
  };
  if (follows(prim.color))
    o.color = insert.color.empty() ? std::string("ByLayer") : insert.color;
  if (!prim.linetype.empty() && follows(prim.linetype))
    o.linetype = insert.linetype.empty() ? std::string("ByLayer") : insert.linetype;
  if (prim.lineweightMm == kLineweightByBlockMm)
    o.lineweightMm = insert.lineweightMm;
  if (CadBlockEqCi(prim.plotStyleName, "ByBlock"))
    o.plotStyleName = insert.plotStyleName;
  if (onLayer0)
    o.layer = insert.layer.empty() ? std::string("0") : insert.layer;
  o.id = insert.id;
  return o;
}

[[nodiscard]] inline bool CadBlockWouldCycle(const std::vector<CadBlockDefinition>& defs, std::string_view host,
                                             std::string_view nested) {
  assert(!host.empty());
  if (CadBlockEqCi(host, nested))
    return true;
  std::vector<int> pending;
  std::vector<bool> seen(defs.size());
  const auto enqueue = [&](std::string_view name) {
    const int index = CadBlockFindDef(defs, name);
    if (index >= 0 && !seen[index]) {
      seen[index] = true;
      pending.push_back(index);
    }
  };
  enqueue(nested);
  for (size_t i = 0; i < pending.size(); ++i) {
    const CadBlockDefinition& def = defs[pending[i]];
    for (const CadBlockNested& child : def.content.nested) {
      if (CadBlockEqCi(child.defName, host))
        return true;
      enqueue(child.defName);
    }
  }
  return false;
}

inline void CadBlockShiftContent(CadBlockContent* c, double dx, double dy, double dz) {
  assert(c != nullptr);
  for (size_t i = 0; i < c->lineCount(); ++i) {
    CadLineRecord l = c->line(i);
    l.x0 += dx;
    l.y0 += dy;
    l.z0 += dz;
    l.x1 += dx;
    l.y1 += dy;
    l.z1 += dz;
    c->setLine(i, l);
  }
  for (size_t i = 0; i < c->circleCount(); ++i) {
    CadCircleRecord cr = c->circle(i);
    cr.cx += dx;
    cr.cy += dy;
    cr.cz += dz;
    c->setCircle(i, cr);
  }
  for (CadArc& a : c->userArcs) {
    a.cx += dx;
    a.cy += dy;
    a.z += dz;
  }
  for (CadEllipse& e : c->userEllipses) {
    e.cx += dx;
    e.cy += dy;
    e.z += dz;
  }
  for (size_t vi = 0; vi < c->vertexCount(); ++vi) {
    CadPolyVertex v = c->vertex(vi);
    v.x += dx;
    v.y += dy;
    v.z += dz;
    c->setVertex(vi, v);
  }
  for (CadAnnotation& t : c->cadAnnotations) {
    // In a tilted annotation's own plane coordinates (issue #1700), and a dimension's points with it.
    double px = 0.0, py = 0.0, pz = 0.0;
    CadAnnotationPlaneDelta(t, dx, dy, dz, &px, &py, &pz);
    CadAnnotationShiftInPlane(t, px, py, pz);
  }
  for (CadFilledRegion& f : c->cadFilledRegions)
    for (size_t i = 0; i + 2 < f.vertsXyz.size(); i += 3) {
      f.vertsXyz[i] += dx;
      f.vertsXyz[i + 1] += dy;
      f.vertsXyz[i + 2] += dz;
    }
  for (CadBlockNested& n : c->nested) {
    n.xf.x += dx;
    n.xf.y += dy;
    n.xf.z += dz;
  }
  const brep::Vec3 dvec{static_cast<double>(dx), static_cast<double>(dy), static_cast<double>(dz)};
  for (CadSolidPtr& sp : c->cadSolids) {
    if (!sp)
      continue;
    sp = std::make_shared<const brep::Solid>(brep::Translate(*sp, dvec));
  }
  for (std::shared_ptr<const CadMesh>& mp : c->cadMeshes) {
    if (!mp)
      continue;
    auto m = std::make_shared<CadMesh>(*mp);
    for (size_t i = 0; i + 2 < m->vertsXyz.size(); i += 3) {
      m->vertsXyz[i] += static_cast<float>(dx);
      m->vertsXyz[i + 1] += static_cast<float>(dy);
      m->vertsXyz[i + 2] += static_cast<float>(dz);
    }
    mp = std::move(m);
  }
}

inline void CadBlockBakeBasePoint(CadBlockDefinition* def) {
  assert(def != nullptr);
  CadBlockShiftContent(&def->content, -def->baseX, -def->baseY, -def->baseZ);
  for (CadBlockAttrDef& a : def->attrDefs) {
    a.localX -= def->baseX;
    a.localY -= def->baseY;
    a.localZ -= def->baseZ;
  }
  for (CadBlockConnection& c : def->connections) {
    c.x -= def->baseX;
    c.y -= def->baseY;
    c.z -= def->baseZ;
  }
  def->baseX = 0.0;
  def->baseY = 0.0;
  def->baseZ = 0.0;
}

struct CadBlockWalkFrame {
  int defIndex = -1;
  CadBlockXform xf;
  std::string vis;
  const CadBlockRef* ref = nullptr;
  bool leans = false;       ///< \ref placed is the truth and \ref xf only near it.
  CadBlockPlacement placed;

  void point(double lx, double ly, double lz, double* wx, double* wy, double* wz) const {
    if (!leans) {
      CadBlockXformPoint(xf, lx, ly, lz, wx, wy, wz);
      return;
    }
    const ray3d::Vec3 p = ray3d::Add(placed.origin, placed.direction({lx, ly, lz}));
    *wx = p.x;
    *wy = p.y;
    if (wz)
      *wz = p.z;
  }
  void direction(double lx, double ly, double lz, double* wx, double* wy, double* wz) const {
    if (!leans) {
      CadBlockXformDirection(xf, lx, ly, lz, wx, wy, wz);
      return;
    }
    const ray3d::Vec3 d = placed.direction({lx, ly, lz});
    *wx = d.x;
    *wy = d.y;
    if (wz)
      *wz = d.z;
  }
};

/// The frame of \p child, definition \p defIndex, inside \p parent.
[[nodiscard]] inline CadBlockWalkFrame CadBlockChildFrame(const CadBlockWalkFrame& parent, const CadBlockNested& child, int defIndex) {
  CadBlockWalkFrame f;
  f.defIndex = defIndex;
  f.vis = child.visState.empty() ? parent.vis : child.visState;
  f.leans = !CadBlockCompose(parent.xf, child.xf, &f.xf) || parent.leans;
  if (f.leans) {
    const CadBlockPlacement p = parent.leans ? parent.placed : CadBlockPlacementOf(parent.xf), c = CadBlockPlacementOf(child.xf);
    f.placed = {p.direction(c.x), p.direction(c.y), p.direction(c.z), ray3d::Add(p.origin, p.direction(c.origin))};
    f.xf.x = f.placed.origin.x;
    f.xf.y = f.placed.origin.y;
    f.xf.z = f.placed.origin.z;
  }
  return f;
}

[[nodiscard]] inline std::string CadBlockAttrGet(const CadBlockRef& r, const CadBlockDefinition& def,
                                                 std::string_view tag);

/// Marks the segments from \p first on as the chords of one curve: \p open gives it ends and a middle.
inline void CadBlockMarkCurve(std::vector<CadBlockWorldSeg>* segs, size_t first, bool open) {
  const size_t n = segs->size() - first;
  for (size_t i = first; i < segs->size(); ++i)
    (*segs)[i].chord = true;
  if (!open || n == 0)
    return;
  (*segs)[first].startsCurve = true;
  segs->back().endsCurve = true;
  if (n % 2 == 0)
    (*segs)[first + n / 2 - 1].middleAtEnd = true;
}

inline void CadBlockCollectWorldLines(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& rootRef,
                                      const EntityAttributes& insertAttr, std::vector<CadBlockWorldSeg>* out) {
  assert(out != nullptr);
  const int root = CadBlockFindDef(defs, rootRef.defName);
  if (root < 0)
    return;
  std::array<CadBlockWalkFrame, kCadBlockMaxNest> stack{};
  int n = 0;
  stack[static_cast<size_t>(n++)] = CadBlockWalkFrame{root, rootRef.xf, rootRef.visState, &rootRef, false, {}};
  int steps = 0;
  while (n > 0 && steps < kCadBlockMaxWalk) {
    ++steps;
    const CadBlockWalkFrame fr = stack[static_cast<size_t>(--n)];
    if (fr.defIndex < 0)
      continue;
    const CadBlockDefinition& def = defs[static_cast<size_t>(fr.defIndex)];
    const CadBlockRef localRef = fr.ref ? *fr.ref : CadBlockRef{};
    const CadBlockContent& c = def.content;
    auto xformPt = [&](double lx, double ly, double lz, double* wx, double* wy, double* wz) {
      double ax = lx;
      double ay = ly;
      CadBlockApplyActionsToPoint(def, localRef, &ax, &ay, "geom", {});
      fr.point(ax, ay, lz, wx, wy, wz);
    };
    const size_t nSeg = c.lineCount();
    for (size_t i = 0; i < nSeg; ++i) {
      if (i < c.lineVis.size() && CadBlockVisHidden(c.lineVis[i], fr.vis))
        continue;
      CadBlockWorldSeg s;
      const CadLineRecord l = c.line(i);
      xformPt(l.x0, l.y0, l.z0, &s.x0, &s.y0, &s.z0);
      xformPt(l.x1, l.y1, l.z1, &s.x1, &s.y1, &s.z1);
      EntityAttributes pa{};
      if (i < c.userLineAttrs.size())
        pa = c.userLineAttrs[i];
      s.attr = CadBlockResolveAttr(pa, insertAttr);
      out->push_back(s);
    }
    const size_t nC = c.circleCount();
    for (size_t i = 0; i < nC; ++i) {
      if (i < c.circleVis.size() && CadBlockVisHidden(c.circleVis[i], fr.vis))
        continue;
      const CadCircleRecord cr = c.circle(i);
      const double cx = cr.cx;
      const double cy = cr.cy;
      const double cz = cr.cz;
      const double r = cr.r;
      EntityAttributes pa{};
      if (i < c.userCircleAttrs.size())
        pa = c.userCircleAttrs[i];
      const EntityAttributes ra = CadBlockResolveAttr(pa, insertAttr);
      constexpr int kSteps = 24;
      // The circle's own plane, walked BEFORE the block transform (REQ-312). Generating the ring
      // flat and then transforming it draws a tilted block circle in the wrong plane entirely --
      // the store has carried the normal since step 2, and until now nothing here read it.
      double cnx = kFlatNormalX, cny = kFlatNormalY, cnz = kFlatNormalZ;
      CircleNormalAt(c.userCircleNormals, i, &cnx, &cny, &cnz);
      const bool circFlat = IsFlatNormal(cnx, cny, cnz);
      const ucs::Ucs cPlane =
          circFlat ? ucs::Ucs{}
                   : CurvePlane(cx, cy, cz, static_cast<double>(cnx), static_cast<double>(cny),
                                static_cast<double>(cnz));
      const auto stepPt = [&](int k, double* ox, double* oy, double* oz) {
        constexpr double kTwoPi = 6.28318530717958647692;
        if (circFlat) {
          const double ang = (kTwoPi * static_cast<double>(k)) / static_cast<double>(kSteps);
          *ox = cx + r * std::cos(ang);
          *oy = cy + r * std::sin(ang);
          *oz = cz;
          return;
        }
        const ray3d::Vec3 p = CurvePointAt(cPlane, r, CurveSampleAngle(0.0, kTwoPi, k, kSteps));
        *ox = p.x;
        *oy = p.y;
        *oz = p.z;
      };
      double bx = 0.0, by = 0.0, bz = 0.0;
      double px = 0.0, py = 0.0, pz = 0.0;
      stepPt(0, &bx, &by, &bz);
      xformPt(bx, by, bz, &px, &py, &pz);
      for (int k = 1; k <= kSteps; ++k) {
        stepPt(k, &bx, &by, &bz);
        double qx = 0.0, qy = 0.0, qz = 0.0;
        xformPt(bx, by, bz, &qx, &qy, &qz);
        out->push_back(CadBlockWorldSeg{px, py, pz, qx, qy, qz, ra, true});
        px = qx;
        py = qy;
        pz = qz;
      }
    }
    if (c.userPolylineOffsets.size() >= 2) {
      const int nPoly = static_cast<int>(c.userPolylineOffsets.size()) - 1;
      for (int p = 0; p < nPoly; ++p) {
        const int a = c.userPolylineOffsets[static_cast<size_t>(p)];
        const int b = c.userPolylineOffsets[static_cast<size_t>(p + 1)];
        EntityAttributes pa{};
        if (static_cast<size_t>(p) < c.userPolylineAttrs.size())
          pa = c.userPolylineAttrs[static_cast<size_t>(p)];
        const EntityAttributes ra = CadBlockResolveAttr(pa, insertAttr);
        const auto edge = [&](size_t i0, size_t i1) {
          if (i0 >= c.vertexCount() || i1 >= c.vertexCount())
            return;
          const CadPolyVertex v0 = c.vertex(i0), v1 = c.vertex(i1);
          const double bulge = i0 < c.userPolylineVertsBulge.size() ? c.userPolylineVertsBulge[i0] : 0.0;
          const auto add = [&](double ax, double ay, double az, double bx, double by, double bz) {
            CadBlockWorldSeg s;
            xformPt(ax, ay, az, &s.x0, &s.y0, &s.z0);
            xformPt(bx, by, bz, &s.x1, &s.y1, &s.z1);
            s.attr = ra;
            out->push_back(s);
          };
          // An arc edge lies in plan at its vertices' elevation; one that climbs is drawn as its chord.
          if (std::fabs(bulge) > 1.e-9 && v0.z == v1.z)
          {
            const size_t first = out->size();
            ForEachBulgeChord(v0.x, v0.y, v1.x, v1.y, bulge, 16, [&](double ax, double ay, double bx, double by) {
              add(ax, ay, v0.z, bx, by, v0.z);
            });
            CadBlockMarkCurve(out, first, true);
          } else
            add(v0.x, v0.y, v0.z, v1.x, v1.y, v1.z);
        };
        for (int v = a; v + 1 < b; ++v)
          edge(static_cast<size_t>(v), static_cast<size_t>(v + 1));
        const bool closed = static_cast<size_t>(p) < c.userPolylineClosed.size() && c.userPolylineClosed[static_cast<size_t>(p)] != 0;
        if (closed && b - a >= 2)
          edge(static_cast<size_t>(b - 1), static_cast<size_t>(a));
      }
    }
    // Arcs and ellipses (issue #1732), each in its own plane.
    const auto curve = [&](const EntityAttributes& ra, int segments, bool open, const auto& pointAt) {
      const size_t first = out->size();
      ray3d::Vec3 from = pointAt(0.0);
      for (int k = 1; k <= segments; ++k) {
        const ray3d::Vec3 to = pointAt(static_cast<double>(k) / segments);
        CadBlockWorldSeg s;
        xformPt(from.x, from.y, from.z, &s.x0, &s.y0, &s.z0);
        xformPt(to.x, to.y, to.z, &s.x1, &s.y1, &s.z1);
        s.attr = ra;
        out->push_back(s);
        from = to;
      }
      CadBlockMarkCurve(out, first, open);
    };
    for (size_t i = 0; i < c.userArcs.size(); ++i) {
      const CadArc& arc = c.userArcs[i];
      if (!(arc.r > 1.e-12) || !std::isfinite(arc.sweepRad))
        continue;
      const ucs::Ucs plane = CurvePlane(arc);
      const int segments = 2 * std::clamp(static_cast<int>(std::fabs(arc.sweepRad) / 0.4) + 1, 1, 32);
      curve(CadBlockResolveAttr(i < c.userArcAttrs.size() ? c.userArcAttrs[i] : EntityAttributes{}, insertAttr), segments, true,
            [&](double t) { return CurvePointAt(plane, arc.r, arc.startRad + static_cast<double>(arc.sweepRad) * t); });
    }
    for (size_t i = 0; i < c.userEllipses.size(); ++i)
      curve(CadBlockResolveAttr(i < c.userEllAttrs.size() ? c.userEllAttrs[i] : EntityAttributes{}, insertAttr), 48, false,
            [&](double t) { return EllipseWorldPointAt(c.userEllipses[i], 6.28318530717958647692 * t); });
    for (const CadBlockNested& child : c.nested) {
      if (n >= kCadBlockMaxNest)
        break;
      const int ci = CadBlockFindDef(defs, child.defName);
      if (ci < 0)
        continue;
      stack[static_cast<size_t>(n++)] = CadBlockChildFrame(fr, child, ci);
    }
  }
}

/// Circle / arc / ellipse centre points of a placed INSERT (and its nested blocks) in world
/// space. Used for the Center object snap on block instances (REQ-107, D-2026-08-29-i).
inline void CadBlockCollectWorldCenters(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& rootRef,
                                        std::vector<CadBlockWorldPoint>* out) {
  assert(out != nullptr);
  const int root = CadBlockFindDef(defs, rootRef.defName);
  if (root < 0)
    return;
  std::array<CadBlockWalkFrame, kCadBlockMaxNest> stack{};
  int n = 0;
  stack[static_cast<size_t>(n++)] = CadBlockWalkFrame{root, rootRef.xf, rootRef.visState, &rootRef, false, {}};
  int steps = 0;
  while (n > 0 && steps < kCadBlockMaxWalk) {
    ++steps;
    const CadBlockWalkFrame fr = stack[static_cast<size_t>(--n)];
    if (fr.defIndex < 0)
      continue;
    const CadBlockDefinition& def = defs[static_cast<size_t>(fr.defIndex)];
    const CadBlockRef localRef = fr.ref ? *fr.ref : CadBlockRef{};
    const CadBlockContent& c = def.content;
    auto emit = [&](double lx, double ly, double lz) {
      double ax = lx;
      double ay = ly;
      CadBlockApplyActionsToPoint(def, localRef, &ax, &ay, "geom", {});
      CadBlockWorldPoint p;
      fr.point(ax, ay, lz, &p.x, &p.y, &p.z);
      out->push_back(p);
    };
    for (size_t i = 0; i < c.circleCount(); ++i) {
      const CadCircleRecord cr = c.circle(i);
      emit(cr.cx, cr.cy, cr.cz);
    }
    for (const CadArc& a : c.userArcs)
      emit(a.cx, a.cy, a.z);
    for (const CadEllipse& e : c.userEllipses)
      emit(e.cx, e.cy, e.z);
    for (const CadBlockNested& child : c.nested) {
      if (n >= kCadBlockMaxNest)
        break;
      const int ci = CadBlockFindDef(defs, child.defName);
      if (ci < 0)
        continue;
      stack[static_cast<size_t>(n++)] = CadBlockChildFrame(fr, child, ci);
    }
  }
}

/// For each definition, whether it or one nested in it holds text or an attribute: whether an insert of it
/// is worth walking for its text.
[[nodiscard]] inline std::vector<bool> CadBlocksWithText(const std::vector<CadBlockDefinition>& defs) {
  std::vector<bool> has(defs.size());
  for (size_t i = 0; i < defs.size(); ++i)
    has[i] = !defs[i].content.cadAnnotations.empty() || !defs[i].attrDefs.empty();
  bool changed = true;
  for (int pass = 0; changed && pass < kCadBlockMaxNest; ++pass) {  // one nesting level each
    changed = false;
    for (size_t i = 0; i < defs.size(); ++i) {
      for (const CadBlockNested& child : defs[i].content.nested) {
        const int ci = has[i] ? -1 : CadBlockFindDef(defs, child.defName);
        if (ci >= 0 && has[static_cast<size_t>(ci)])
          has[i] = changed = true;
      }
    }
  }
  return has;
}

/// An insert's text in world coordinates. With \p shownAttrs it is what an insert with \p insertAttr shows
/// (issue #1732), each text's attributes beside it: the attributes the insert carries and no invisible ones,
/// and a mirroring insert's text in the plane that mirrors it. Without, it is what EXPLODE leaves: every
/// attribute, and readable text.
inline void CadBlockCollectWorldAnnotations(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& rootRef,
                                            std::vector<CadAnnotation>* out, const EntityAttributes& insertAttr = {},
                                            std::vector<EntityAttributes>* shownAttrs = nullptr) {
  assert(out != nullptr);
  const int root = CadBlockFindDef(defs, rootRef.defName);
  if (root < 0)
    return;
  std::array<CadBlockWalkFrame, kCadBlockMaxNest> stack{};
  int n = 0;
  stack[static_cast<size_t>(n++)] = CadBlockWalkFrame{root, rootRef.xf, rootRef.visState, &rootRef, false, {}};
  int steps = 0;
  while (n > 0 && steps < kCadBlockMaxWalk) {
    ++steps;
    const CadBlockWalkFrame fr = stack[static_cast<size_t>(--n)];
    if (fr.defIndex < 0)
      continue;
    const CadBlockDefinition& def = defs[static_cast<size_t>(fr.defIndex)];
    const CadBlockRef localRef = fr.ref ? *fr.ref : CadBlockRef{};
    auto xformLabel = [&](double lx, double ly, double lz, std::string_view group, double* wx, double* wy, double* wz) {
      double ax = lx;
      double ay = ly;
      CadBlockApplyActionsToPoint(def, localRef, &ax, &ay, "labels", group);
      fr.point(ax, ay, lz, wx, wy, wz);
    };
    // Out of plan (issue #1700): the text stands in the plane the insert carries its own plane to, after the
    // block's label actions when it lies in plan in the definition.
    const auto placeOutOfPlan = [&](CadAnnotation& a) {
      const bool inPlan = !CadAnnotationTilted(a);
      const std::string group = CadBlockLabelGroupOf(a.text);
      const double r = static_cast<double>(a.rotationRad);
      const auto local = [&](double x, double y) {
        if (inPlan)
          CadBlockApplyActionsToPoint(def, localRef, &x, &y, "labels", group);
        return CadAnnotationPlaneToLocal(a, x, y);
      };
      const ray3d::Vec3 at = local(a.insX, a.insY);
      const auto carried = [&](double x, double y) {
        const ray3d::Vec3 d = ray3d::Sub(local(a.insX + x, a.insY + y), at);
        double wx = 0.0, wy = 0.0, wz = 0.0;
        fr.direction(d.x, d.y, d.z, &wx, &wy, &wz);
        return ray3d::Vec3{wx, wy, wz};
      };
      const ray3d::Vec3 along = carried(std::cos(r), std::sin(r)), up = carried(-std::sin(r), std::cos(r));
      const double alongLen = ray3d::Length(along);
      ray3d::Vec3 n = ray3d::Cross(along, up);
      const double nLen = ray3d::Length(n);
      // Square to its baseline, as AutoCAD sizes text an uneven insert leans over (issue #1732).
      const double upLen = alongLen > 1e-12 ? nLen / alongLen : ray3d::Length(up);
      if (!(nLen > 1e-9 * alongLen * ray3d::Length(up)) || !std::isfinite(nLen))
        n = {0.0, 0.0, 1.0};  // squashed to a line: it has no plane left, and lies flat
      else
        n = ray3d::Scale(n, 1.0 / nLen);
      if (std::fabs(n.x) <= 1e-6 && std::fabs(n.y) <= 1e-6 && n.z > 0.0)
        n = {0.0, 0.0, 1.0};  // turned back into plan, exactly
      const double width = CadMtextFrameWidth(a), height = CadMtextFrameHeight(a);
      double wx = 0.0, wy = 0.0, wz = 0.0;
      fr.point(at.x, at.y, at.z, &wx, &wy, &wz);
      a.nx = n.x;
      a.ny = n.y;
      a.nz = n.z;
      const ucs::Ucs u = CadAnnotationPlaneAxes(a);
      a.insZ = ray3d::Dot({wx, wy, wz}, u.zAxis);
      const ucs::Point2D q = CadAnnotationLocalToPlane(a, {wx, wy, wz});
      a.insX = q.x;
      a.insY = q.y;
      a.rotationRad = std::atan2(ray3d::Dot(along, u.yAxis), ray3d::Dot(along, u.xAxis));
      a.plottedHeightInches *= upLen;
      if (a.kind == CadAnnotation::Kind::Mtext) {
        CadMtextPlaceFrame(a, width * static_cast<double>(alongLen), height * static_cast<double>(upLen));
      } else {
        a.boxMinX = a.boxMaxX = a.insX;
        a.boxMinY = a.boxMaxY = a.insY;
      }
    };
    const bool mirrors = (fr.xf.sx < 0.0) != (fr.xf.sy < 0.0);
    const bool uneven = std::fabs(std::fabs(fr.xf.sx) - std::fabs(fr.xf.sy)) > 1.0e-6 * std::fabs(fr.xf.sx);
    const bool outOfPlan = fr.leans || fr.xf.rotX != 0.0 || fr.xf.rotY != 0.0 || (shownAttrs != nullptr ? mirrors || uneven : uneven && !mirrors);
    for (size_t ti = 0; ti < def.content.cadAnnotations.size(); ++ti) {
      const CadAnnotation& t = def.content.cadAnnotations[ti];
      const bool text = t.kind == CadAnnotation::Kind::Text || t.kind == CadAnnotation::Kind::Mtext;
      if (shownAttrs != nullptr) {
        if (!text)
          continue;
        shownAttrs->push_back(CadBlockResolveAttr(
            ti < def.content.cadAnnotationAttrs.size() ? def.content.cadAnnotationAttrs[ti] : EntityAttributes{}, insertAttr));
      }
      CadAnnotation a = t;
      if (text && (CadAnnotationTilted(t) || outOfPlan)) {
        placeOutOfPlan(a);
        out->push_back(std::move(a));
        continue;
      }
      const std::string group = CadBlockLabelGroupOf(t.text);
      xformLabel(t.insX, t.insY, t.insZ, group, &a.insX, &a.insY, &a.insZ);
      a.rotationRad += fr.xf.rotZ;
      const double sc = std::max(std::fabs(fr.xf.sx), std::fabs(fr.xf.sy));
      a.plottedHeightInches *= sc;
      const bool hasBox = t.boxMaxX > t.boxMinX && t.boxMaxY > t.boxMinY;
      if (hasBox && t.kind == CadAnnotation::Kind::Mtext) {
        // Evaluate actions at the local probes before taking their differences. Transform
        // the two axes independently without the insertion translation, which can erase them.
        double ix = t.insX, iy = t.insY;
        const double angle = t.rotationRad;
        const double c = std::cos(angle), s = std::sin(angle);
        double wx = ix + c, wy = iy + s;
        double hx = ix - s, hy = iy + c;
        CadBlockApplyActionsToPoint(def, localRef, &ix, &iy, "labels", group);
        CadBlockApplyActionsToPoint(def, localRef, &wx, &wy, "labels", group);
        CadBlockApplyActionsToPoint(def, localRef, &hx, &hy, "labels", group);
        double wdx = 0.0, wdy = 0.0, hdx = 0.0, hdy = 0.0;
        fr.direction(wx - ix, wy - iy, 0.0,
                               &wdx, &wdy, nullptr);
        fr.direction(hx - ix, hy - iy, 0.0,
                               &hdx, &hdy, nullptr);
        a.rotationRad = std::atan2(wdy, wdx);
        CadMtextPlaceFrame(a, CadMtextFrameWidth(t) * std::hypot(wdx, wdy),
                           CadMtextFrameHeight(t) * std::hypot(hdx, hdy));
      } else if (hasBox) {
        double xs[4] = {}, ys[4] = {}, zz = 0.0;
        xformLabel(t.boxMinX, t.boxMinY, t.insZ, group, &xs[0], &ys[0], &zz);
        xformLabel(t.boxMaxX, t.boxMinY, t.insZ, group, &xs[1], &ys[1], &zz);
        xformLabel(t.boxMaxX, t.boxMaxY, t.insZ, group, &xs[2], &ys[2], &zz);
        xformLabel(t.boxMinX, t.boxMaxY, t.insZ, group, &xs[3], &ys[3], &zz);
        a.boxMinX = a.boxMaxX = xs[0];
        a.boxMinY = a.boxMaxY = ys[0];
        for (int k = 1; k < 4; ++k) {
          a.boxMinX = std::min(a.boxMinX, xs[k]);
          a.boxMaxX = std::max(a.boxMaxX, xs[k]);
          a.boxMinY = std::min(a.boxMinY, ys[k]);
          a.boxMaxY = std::max(a.boxMaxY, ys[k]);
        }
      } else {
        a.boxMinX = a.insX;
        a.boxMinY = a.insY;
        a.boxMaxX = a.insX;
        a.boxMaxY = a.insY;
      }
      out->push_back(std::move(a));
    }
    const CadBlockRef* valRef = fr.ref;
    for (const CadBlockAttrDef& ad : def.attrDefs) {
      const CadBlockAttrValue* own = nullptr;
      if (valRef)
        for (const CadBlockAttrValue& v : valRef->attributes)
          if (CadBlockEqCi(v.tag, ad.tag)) {
            own = &v;
            break;
          }
      const bool placed = own != nullptr && own->placed, ownLook = own != nullptr && own->ownLook;
      if (shownAttrs != nullptr) {
        const std::string& shown = own != nullptr ? own->value : ad.defaultValue;
        if ((ownLook ? own->invisible : ad.invisible) || (own == nullptr && !ad.constant) || shown.empty())
          continue;
        shownAttrs->push_back(CadBlockResolveAttr(ownLook ? own->attrs : ad.attrs, insertAttr));
      }
      CadAnnotation a;
      a.kind = CadAnnotation::Kind::Text;
      a.fontFamily = ownLook ? own->fontFamily : ad.fontFamily;
      a.insX = placed ? own->localX : ad.localX;
      a.insY = placed ? own->localY : ad.localY;
      a.insZ = placed ? own->localZ : ad.localZ;
      a.plottedHeightInches = placed ? own->height : ad.height;
      a.rotationRad = placed ? own->rotationRad : ad.rotationRad;
      if (placed) {
        a.nx = own->nx;
        a.ny = own->ny;
        a.nz = own->nz;
      }
      if (outOfPlan || CadAnnotationTilted(a)) {  // it stands in the insert's plane, as its TEXT does (issue #1700)
        a.text = ad.tag;  // the tag names its label group
        placeOutOfPlan(a);
      } else {
        double x = 0.0, y = 0.0, z = 0.0;
        xformLabel(a.insX, a.insY, a.insZ, CadBlockLabelGroupOf(ad.tag), &x, &y, &z);
        a.insX = x;
        a.insY = y;
        a.insZ = z;
        a.plottedHeightInches *= std::max(std::fabs(fr.xf.sx), std::fabs(fr.xf.sy));
        a.rotationRad += fr.xf.rotZ;
      }
      a.text = valRef ? CadBlockAttrGet(*valRef, def, ad.tag) : std::string();
      if (a.text.empty())
        a.text = ad.defaultValue;
      out->push_back(std::move(a));
    }
    for (const CadBlockNested& child : def.content.nested) {
      if (n >= kCadBlockMaxNest)
        break;
      const int ci = CadBlockFindDef(defs, child.defName);
      if (ci < 0)
        continue;
      stack[static_cast<size_t>(n++)] = CadBlockChildFrame(fr, child, ci);
    }
  }
}

[[nodiscard]] inline bool CadBlockXformScaleIsUniform(const CadBlockXform& xf, double tol = 1.0e-5) {
  return std::fabs(xf.sx - xf.sy) <= tol && std::fabs(xf.sx - xf.sz) <= tol && std::fabs(xf.sy - xf.sz) <= tol;
}

/// Set \p xf's rotX/rotY/rotZ (rotZ unchanged) so local +Z aligns with unit \p nx,ny,nz after the
/// same Z→Y→X order \ref CadBlockXformPoint uses (issue #475 increment 3, align-to-face).
inline void CadBlockSetLocalZAxis(CadBlockXform* xf, double nx, double ny, double nz) {
  assert(xf != nullptr);
  const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
  if (len <= 1.0e-8)
    return;
  nx /= len;
  ny /= len;
  nz /= len;
  const double cy = std::sqrt(std::max(0.0, 1.0 - nx * nx));
  if (cy > 1.0e-5) {
    xf->rotY = std::asin(std::clamp(nx, -1.0, 1.0));
    xf->rotX = std::atan2(-ny / cy, nz / cy);
  } else {
    xf->rotY = nx >= 0.0 ? 1.57079632679489661923 : -1.57079632679489661923;
    xf->rotX = 0.0;
  }
}

[[nodiscard]] inline double CadBlockRotDegToRad(double deg) { return deg * 0.017453292519943296; }

/// Apply a block INSERT transform to a solid. Refuses non-uniform or non-positive scale because
/// `brep::Scale` is uniform-only (REQ-332 / issue #475 increment 2).
[[nodiscard]] inline bool CadBlockTransformSolid(const brep::Solid& s, const CadBlockXform& xf, brep::Solid* out) {
  assert(out != nullptr);
  if (!CadBlockXformScaleIsUniform(xf))
    return false;
  const double sc = static_cast<double>(xf.sx);
  if (!(sc > 0.0) || !std::isfinite(sc))
    return false;

  brep::Solid work = s;
  brep::Problem why = brep::Problem::Ok;
  if (std::fabs(sc - 1.0) > 1.e-10) {
    brep::Solid scaled;
    if (!brep::Scale(work, ray3d::Vec3{0.0, 0.0, 0.0}, sc, &scaled, &why))
      return false;
    work = std::move(scaled);
  }

  const auto rotAbout = [&](const ray3d::Vec3& axis, double angRad) -> bool {
    if (std::fabs(angRad) <= 1.0e-8)
      return true;
    brep::Solid rotated;
    if (!brep::Rotate(work, ray3d::Vec3{0.0, 0.0, 0.0}, axis, static_cast<double>(angRad), &rotated, &why))
      return false;
    work = std::move(rotated);
    return true;
  };
  if (!rotAbout(ray3d::Vec3{0.0, 0.0, 1.0}, xf.rotZ))
    return false;
  if (!rotAbout(ray3d::Vec3{0.0, 1.0, 0.0}, xf.rotY))
    return false;
  if (!rotAbout(ray3d::Vec3{1.0, 0.0, 0.0}, xf.rotX))
    return false;

  *out = brep::Translate(work, ray3d::Vec3{static_cast<double>(xf.x), static_cast<double>(xf.y),
                                             static_cast<double>(xf.z)});
  return true;
}

/// The text of \p ref's value \p value where \p ref shows it, for a writer, hidden or not. False when
/// \p def has no such attribute.
[[nodiscard]] inline bool CadBlockAttrWorldText(const CadBlockDefinition& def, const CadBlockRef& ref,
                                                const CadBlockAttrValue& value, CadAnnotation* out) {
  assert(out != nullptr);
  for (const CadBlockAttrDef& ad : def.attrDefs) {
    if (!CadBlockEqCi(ad.tag, value.tag))
      continue;
    std::vector<CadBlockDefinition> one(1);
    one[0].name = ref.defName;
    one[0].parameters = def.parameters;
    one[0].actions = def.actions;
    one[0].attrDefs = {ad};
    one[0].attrDefs[0].invisible = false;
    CadBlockRef r = ref;
    r.attributes = {value};
    r.attributes[0].invisible = false;
    r.attributes[0].value = "x";
    std::vector<CadAnnotation> texts;
    std::vector<EntityAttributes> attrs;
    CadBlockCollectWorldAnnotations(one, r, &texts, {}, &attrs);
    if (texts.empty())
      return false;
    *out = std::move(texts.front());
    out->text = value.value;
    return true;
  }
  return false;
}

/// Calls `fn(content, solidIndex, xf)` for every non-null solid \p rootRef places, its own and its
/// nested blocks', with the composed transform that carries it into the drawing. The definition's
/// solid is NOT transformed here: a caller that only needs to measure it can transform points instead
/// of copying and rotating the whole B-rep (issue #1800). The order is the order
/// \ref CadBlockCollectWorldSolids produces its solids in. Solids that would lean are left out and added to \p leaning.
template <class Fn>
inline void CadBlockForEachSolid(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& rootRef, Fn&& fn,
                                 int* leaning = nullptr) {
  const int root = CadBlockFindDef(defs, rootRef.defName);
  if (root < 0)
    return;
  std::array<CadBlockWalkFrame, kCadBlockMaxNest> stack{};
  int n = 0;
  stack[static_cast<size_t>(n++)] = CadBlockWalkFrame{root, rootRef.xf, rootRef.visState, &rootRef, false, {}};
  int steps = 0;
  while (n > 0 && steps < kCadBlockMaxWalk) {
    ++steps;
    const CadBlockWalkFrame fr = stack[static_cast<size_t>(--n)];
    if (fr.defIndex < 0)
      continue;
    const CadBlockDefinition& def = defs[static_cast<size_t>(fr.defIndex)];
    const CadBlockContent& c = def.content;
    for (size_t si = 0; si < c.cadSolids.size(); ++si)
      if (c.cadSolids[si] && !fr.leans)  // a solid cannot lean, any more than it can stretch unevenly
        fn(c, si, fr.xf);
      else if (c.cadSolids[si] && leaning != nullptr)
        ++*leaning;
    for (const CadBlockNested& child : c.nested) {
      if (n >= kCadBlockMaxNest)
        break;
      const int ci = CadBlockFindDef(defs, child.defName);
      if (ci < 0)
        continue;
      stack[static_cast<size_t>(n++)] = CadBlockChildFrame(fr, child, ci);
    }
  }
}

/// How many of the solids \p ref places, nested ones too, cannot be shown because the insert stretches them unevenly
/// or turns them inside out (see \ref CadBlockTransformSolid).
[[nodiscard]] inline int CadBlockHiddenSolids(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& ref) {
  int hidden = 0, leaning = 0;
  CadBlockForEachSolid(defs, ref, [&](const CadBlockContent&, size_t, const CadBlockXform& xf) {
    hidden += !CadBlockXformScaleIsUniform(xf) || !(xf.sx > 0.0);
  }, &leaning);
  return hidden + leaning;
}

inline void CadBlockCollectWorldSolids(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& rootRef,
                                       const EntityAttributes& insertAttr, std::vector<CadBlockWorldSolid>* out) {
  assert(out != nullptr);
  CadBlockForEachSolid(defs, rootRef, [&](const CadBlockContent& c, size_t si, const CadBlockXform& xf) {
    brep::Solid world;
    if (!CadBlockTransformSolid(*c.cadSolids[si], xf, &world))
      return;
    const EntityAttributes pa = si < c.cadSolidAttrs.size() ? c.cadSolidAttrs[si] : EntityAttributes{};
    CadBlockWorldSolid ws;
    ws.solid = std::make_shared<const brep::Solid>(std::move(world));
    ws.attr = CadBlockResolveAttr(pa, insertAttr);
    out->push_back(std::move(ws));
  });
}

inline void CadBlockCollectSnapPoints(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& rootRef,
                                      std::vector<CadBlockWorldPoint>* out) {
  assert(out != nullptr);
  std::vector<CadBlockWorldSeg> segs;
  EntityAttributes dummy;
  CadBlockCollectWorldLines(defs, rootRef, dummy, &segs);
  out->push_back(CadBlockWorldPoint{rootRef.xf.x, rootRef.xf.y, rootRef.xf.z});
  for (const CadBlockWorldSeg& s : segs) {
    if (!s.chord || s.startsCurve)
      out->push_back(CadBlockWorldPoint{s.x0, s.y0, s.z0});
    if (!s.chord || s.endsCurve || s.middleAtEnd)
      out->push_back(CadBlockWorldPoint{s.x1, s.y1, s.z1});
    if (!s.chord)
      out->push_back(CadBlockWorldPoint{0.5 * (s.x0 + s.x1), 0.5 * (s.y0 + s.y1), 0.5 * (s.z0 + s.z1)});
  }
}

/// \p f as \p frame places it. \p mapPoint carries a definition point into the drawing; the plane and the pattern
/// turn, mirror and scale with the block.
template <class MapPoint>
[[nodiscard]] inline CadFilledRegion CadBlockTransformFill(const CadFilledRegion& f, const CadBlockWalkFrame& frame,
                                                           MapPoint&& mapPoint) {
  CadFilledRegion w = f;
  for (size_t i = 0; i + 2 < w.vertsXyz.size(); i += 3)
    mapPoint(f.vertsXyz[i], f.vertsXyz[i + 1], f.vertsXyz[i + 2], &w.vertsXyz[i], &w.vertsXyz[i + 1], &w.vertsXyz[i + 2]);
  const auto direction = [&frame](const ray3d::Vec3& d) {
    ray3d::Vec3 turned{};
    frame.direction(d.x, d.y, d.z, &turned.x, &turned.y, &turned.z);
    return turned;
  };
  ucs::Ucs was, now;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, {f.nx, f.ny, f.nz}, &was))
    return w;
  ray3d::Vec3 normal = ray3d::Cross(direction(was.xAxis), direction(was.yAxis));
  const double length = ray3d::Length(normal);
  if (!(length > 1e-12) || !std::isfinite(length))
    return w;
  normal = ray3d::Scale(normal, 1.0 / length);
  if (std::fabs(normal.x) <= 1e-9 && std::fabs(normal.y) <= 1e-9)
    normal = {0.0, 0.0, 1.0};  // still in plan, mirrored or not
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, normal, &now))
    return w;
  w.nx = normal.x;
  w.ny = normal.y;
  w.nz = normal.z;
  const double angle = f.patternAngleDeg * 0.017453292519943296;
  const ray3d::Vec3 along = direction(
      ray3d::Add(ray3d::Scale(was.xAxis, std::cos(angle)), ray3d::Scale(was.yAxis, std::sin(angle))));
  w.patternAngleDeg = std::atan2(ray3d::Dot(along, now.yAxis), ray3d::Dot(along, now.xAxis)) / 0.017453292519943296;
  w.patternScale = f.patternScale * ray3d::Length(along);
  return w;
}

/// The hatches \p rootRef places, its own and its nested blocks', in drawing coordinates.
inline void CadBlockCollectWorldFills(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& rootRef,
                                      const EntityAttributes& insertAttr, std::vector<CadFilledRegion>* out,
                                      std::vector<EntityAttributes>* outAttrs) {
  assert(out != nullptr && outAttrs != nullptr);
  const int root = CadBlockFindDef(defs, rootRef.defName);
  if (root < 0)
    return;
  std::array<CadBlockWalkFrame, kCadBlockMaxNest> stack{};
  int n = 0;
  stack[static_cast<size_t>(n++)] = CadBlockWalkFrame{root, rootRef.xf, rootRef.visState, &rootRef, false, {}};
  for (int steps = 0; n > 0 && steps < kCadBlockMaxWalk; ++steps) {
    const CadBlockWalkFrame fr = stack[static_cast<size_t>(--n)];
    const CadBlockDefinition& def = defs[static_cast<size_t>(fr.defIndex)];
    const CadBlockContent& c = def.content;
    const CadBlockRef localRef = fr.ref ? *fr.ref : CadBlockRef{};
    for (size_t i = 0; i < c.cadFilledRegions.size(); ++i) {
      out->push_back(CadBlockTransformFill(c.cadFilledRegions[i], fr,
                                           [&](double lx, double ly, double lz, double* wx, double* wy, double* wz) {
                                             CadBlockApplyActionsToPoint(def, localRef, &lx, &ly, "geom", {});
                                             fr.point(lx, ly, lz, wx, wy, wz);
                                           }));
      outAttrs->push_back(CadBlockResolveAttr(
          i < c.cadFilledRegionAttrs.size() ? c.cadFilledRegionAttrs[i] : EntityAttributes{}, insertAttr));
    }
    for (const CadBlockNested& child : c.nested) {
      if (n >= kCadBlockMaxNest)
        break;
      const int ci = CadBlockFindDef(defs, child.defName);
      if (ci < 0)
        continue;
      stack[static_cast<size_t>(n++)] = CadBlockChildFrame(fr, child, ci);
    }
  }
}

/// Appends the boundaries of the hatches \p ref places, so a block is measured and picked by them too.
inline void CadBlockAppendFillEdges(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& ref,
                                    const EntityAttributes& insertAttr, std::vector<CadBlockWorldSeg>* segs) {
  std::vector<CadFilledRegion> fills;
  std::vector<EntityAttributes> attrs;
  CadBlockCollectWorldFills(defs, ref, insertAttr, &fills, &attrs);
  for (size_t f = 0; f < fills.size(); ++f) {
    const std::vector<double>& v = fills[f].vertsXyz;
    for (size_t loop = 0; loop < fills[f].loopStart.size(); ++loop) {
      const int begin = fills[f].loopStart[loop], count = fills[f].loopCount(loop);
      for (int k = 0; k < count; ++k) {
        const size_t a = static_cast<size_t>(begin + k) * 3, b = static_cast<size_t>(begin + (k + 1) % count) * 3;
        CadBlockWorldSeg s;
        s.x0 = v[a]; s.y0 = v[a + 1]; s.z0 = v[a + 2];
        s.x1 = v[b]; s.y1 = v[b + 1]; s.z1 = v[b + 2];
        s.attr = attrs[f];
        segs->push_back(std::move(s));
      }
    }
  }
}

inline void CadBlockWorldAabb(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& ref, double* mnX,
                              double* mnY, double* mxX, double* mxY) {
  assert(mnX && mnY && mxX && mxY);
  std::vector<CadBlockWorldSeg> segs;
  EntityAttributes dummy;
  CadBlockCollectWorldLines(defs, ref, dummy, &segs);
  CadBlockAppendFillEdges(defs, ref, dummy, &segs);
  *mnX = *mxX = ref.xf.x;
  *mnY = *mxY = ref.xf.y;
  for (const CadBlockWorldSeg& s : segs) {
    *mnX = std::min(*mnX, std::min(s.x0, s.x1));
    *mxX = std::max(*mxX, std::max(s.x0, s.x1));
    *mnY = std::min(*mnY, std::min(s.y0, s.y1));
    *mxY = std::max(*mxY, std::max(s.y0, s.y1));
  }
  std::vector<CadAnnotation> anns;
  CadBlockCollectWorldAnnotations(defs, ref, &anns);
  for (const CadAnnotation& a : anns) {
    if (CadAnnotationTilted(a)) {  // where it stands, seen from above (issue #1700): TEXT by its insertion, as in plan
      const ray3d::Vec3 at = CadAnnotationPlaneToLocal(a, a.insX, a.insY);
      double x0 = at.x, y0 = at.y, x1 = x0, y1 = y0;
      if (a.kind == CadAnnotation::Kind::Mtext && a.boxMaxX > a.boxMinX && a.boxMaxY > a.boxMinY)
        CadTextAnnotationBounds(a, 0.0, &x0, &y0, &x1, &y1);
      *mnX = std::min(*mnX, x0);
      *mxX = std::max(*mxX, x1);
      *mnY = std::min(*mnY, y0);
      *mxY = std::max(*mxY, y1);
      continue;
    }
    *mnX = std::min(*mnX, a.insX);
    *mxX = std::max(*mxX, a.insX);
    *mnY = std::min(*mnY, a.insY);
    *mxY = std::max(*mxY, a.insY);
    if (a.kind == CadAnnotation::Kind::Mtext && a.boxMaxX > a.boxMinX && a.boxMaxY > a.boxMinY) {
      double xs[4], ys[4];  // issue #1667: the box is a turned frame, so bound its corners
      CadTextAnnotationQuad(a, 0.0, xs, ys);
      for (int k = 0; k < 4; ++k) {
        *mnX = std::min(*mnX, xs[k]); *mxX = std::max(*mxX, xs[k]);
        *mnY = std::min(*mnY, ys[k]); *mxY = std::max(*mxY, ys[k]);
      }
      continue;
    }
    if (a.boxMaxX > a.boxMinX) {
      *mnX = std::min(*mnX, a.boxMinX);
      *mxX = std::max(*mxX, a.boxMaxX);
    }
    if (a.boxMaxY > a.boxMinY) {
      *mnY = std::min(*mnY, a.boxMinY);
      *mxY = std::max(*mxY, a.boxMaxY);
    }
  }
  std::vector<CadBlockWorldSolid> solids;
  CadBlockCollectWorldSolids(defs, ref, dummy, &solids);
  for (const CadBlockWorldSolid& ws : solids) {
    if (!ws.solid)
      continue;
    const brep::Bounds bb = brep::ComputeBounds(*ws.solid);
    if (!bb.valid)
      continue;
    *mnX = std::min(*mnX, bb.mn.x);
    *mxX = std::max(*mxX, bb.mx.x);
    *mnY = std::min(*mnY, bb.mn.y);
    *mxY = std::max(*mxY, bb.mx.y);
  }
}

[[nodiscard]] inline bool CadBlockHitWorld(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& ref,
                                           double wx, double wy, double tol) {
  std::vector<CadBlockWorldSeg> segs;
  EntityAttributes dummy;
  CadBlockCollectWorldLines(defs, ref, dummy, &segs);
  const double t2 = tol * tol;
  const double dx0 = wx - ref.xf.x;
  const double dy0 = wy - ref.xf.y;
  if (dx0 * dx0 + dy0 * dy0 <= t2)
    return true;
  for (const CadBlockWorldSeg& s : segs) {
    const double vx = s.x1 - s.x0;
    const double vy = s.y1 - s.y0;
    const double len2 = vx * vx + vy * vy;
    double t = 0.0;
    if (len2 > 1.e-24)
      t = std::clamp(((wx - s.x0) * vx + (wy - s.y0) * vy) / len2, 0.0, 1.0);
    const double px = s.x0 + t * vx - wx;
    const double py = s.y0 + t * vy - wy;
    if (px * px + py * py <= t2)
      return true;
  }
  return false;
}

inline void CadBlockTranslate(CadBlockRef* r, double dx, double dy, double dz) {
  assert(r != nullptr);
  r->xf.x += dx;
  r->xf.y += dy;
  r->xf.z += dz;
}

[[nodiscard]] inline std::string CadBlockAttrGet(const CadBlockRef& r, const CadBlockDefinition& def,
                                                 std::string_view tag) {
  for (const CadBlockAttrValue& v : r.attributes) {
    if (CadBlockEqCi(v.tag, tag))
      return v.value;
  }
  for (const CadBlockAttrDef& d : def.attrDefs) {
    if (CadBlockEqCi(d.tag, tag))
      return d.defaultValue;
  }
  return {};
}

/// Stands \p value, an ATTRIB read from a file, where the file has it in its insert \p xf (issue #1732):
/// \p at, its baseline start, and \p rotationRad in the OCS of \p normal, both in the insert's own coordinates;
/// \p height in drawing units. Left standing as its definition does when the insert has no such place.
inline void CadBlockAttrPlace(CadBlockAttrValue* value, const CadBlockXform& xf, const ray3d::Vec3& at,
                              const ray3d::Vec3& normal, double rotationRad, double height, double modelUnitsPerPlottedInch) {
  assert(value != nullptr);
  ucs::Ucs ocs;
  if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z) || !std::isfinite(rotationRad) || !(height > 0.0) ||
      !std::isfinite(height) || !ucs::FromNormal({0.0, 0.0, 0.0}, normal, &ocs))
    return;
  const double c = std::cos(rotationRad), s = std::sin(rotationRad);
  const ray3d::Vec3 start = ucs::UcsToWorld(ocs, at);
  const auto local = [&](const ray3d::Vec3& w) {
    ray3d::Vec3 l;
    CadBlockXformInversePoint(xf, w.x, w.y, w.z, &l.x, &l.y, &l.z);
    return l;
  };
  const ray3d::Vec3 from = local(start);
  const ray3d::Vec3 along = ray3d::Sub(
      local(ray3d::Add(start, ray3d::Add(ray3d::Scale(ocs.xAxis, c), ray3d::Scale(ocs.yAxis, s)))), from);
  const ray3d::Vec3 up = ray3d::Sub(
      local(ray3d::Add(start, ray3d::Add(ray3d::Scale(ocs.xAxis, -s), ray3d::Scale(ocs.yAxis, c)))), from);
  ray3d::Vec3 n = ray3d::Cross(along, up);
  const double alongLen = ray3d::Length(along), nLen = ray3d::Length(n);
  if (!(nLen > 1.e-9 * alongLen * ray3d::Length(up)) || !std::isfinite(nLen))
    return;
  n = ray3d::Scale(n, 1.0 / nLen);
  if (std::fabs(n.x) <= 1.e-6 && std::fabs(n.y) <= 1.e-6)
    n = {0.0, 0.0, n.z > 0.0 ? 1.0 : -1.0};  // the insert's own plane, exactly, or its back
  CadAnnotation plane;
  plane.kind = CadAnnotation::Kind::Text;
  plane.nx = n.x;
  plane.ny = n.y;
  plane.nz = n.z;
  const ucs::Ucs axes = CadAnnotationPlaneAxes(plane);
  // How tall the insert shows a unit of height across that baseline: square to it, as it is collected.
  const ray3d::Vec3 u = ray3d::Scale(along, 1.0 / alongLen), v = ray3d::Cross(n, u);
  const auto carried = [&](const ray3d::Vec3& d) {
    double x = 0.0, y = 0.0, z = 0.0;
    CadBlockXformDirection(xf, d.x, d.y, d.z, &x, &y, &z);
    return ray3d::Vec3{x, y, z};
  };
  const ray3d::Vec3 wu = carried(u);
  const double size = ray3d::Length(ray3d::Cross(wu, carried(v))) / ray3d::Length(wu);
  if (!(size > 1.e-9) || !std::isfinite(size))
    return;
  const ucs::Point2D q = CadAnnotationLocalToPlane(plane, from);
  value->placed = true;
  value->localX = q.x;
  value->localY = q.y;
  value->localZ = ray3d::Dot(from, axes.zAxis);
  value->nx = plane.nx;
  value->ny = plane.ny;
  value->nz = plane.nz;
  value->rotationRad = std::atan2(ray3d::Dot(along, axes.yAxis), ray3d::Dot(along, axes.xAxis));
  value->height = height / size / std::max(modelUnitsPerPlottedInch, 1.e-6);
}

inline void CadBlockAttrSet(CadBlockRef* r, std::string tag, std::string value) {
  assert(r != nullptr);
  for (CadBlockAttrValue& v : r->attributes) {
    if (CadBlockEqCi(v.tag, tag)) {
      v.value = std::move(value);
      return;
    }
  }
  r->attributes.push_back(CadBlockAttrValue{std::move(tag), std::move(value)});
}

inline void CadBlockParamSet(CadBlockRef* r, std::string name, double value) {
  assert(r != nullptr);
  for (CadBlockParameter& p : r->paramState) {
    if (CadBlockEqCi(p.name, name)) {
      p.value = value;
      return;
    }
  }
  CadBlockParameter p;
  p.name = std::move(name);
  p.value = value;
  r->paramState.push_back(std::move(p));
}

[[nodiscard]] inline int CadBlockCountRefs(const std::vector<CadBlockRef>& refs, std::string_view name) {
  int n = 0;
  for (const CadBlockRef& r : refs) {
    if (CadBlockEqCi(r.defName, name))
      ++n;
  }
  return n;
}

[[nodiscard]] inline bool CadBlockDefUsedBy(const std::vector<CadBlockDefinition>& defs, std::string_view name) {
  for (const CadBlockDefinition& d : defs) {
    if (CadBlockEqCi(d.name, name))
      continue;
    for (const CadBlockNested& n : d.content.nested) {
      if (CadBlockEqCi(n.defName, name))
        return true;
    }
  }
  return false;
}

/// International-foot inches per meter (1 ft = 0.3048 m exactly) — the default when a caller has no
/// drawing to ask; a drawing's own definition comes from its Drawing Settings (REQ-357).
inline constexpr double kInchesPerMeterInternational = 1.0 / 0.0254;

/// Scale from \p fromUnits to \p toUnits, computed in double. \p inchesPerMeter is the drawing's
/// Imperial to Metric conversion (REQ-357): 39.37 for the US survey foot, 1/0.0254 international.
[[nodiscard]] inline double CadBlockUnitsScale(std::string_view fromUnits, std::string_view toUnits,
                                              double inchesPerMeter = kInchesPerMeterInternational) {
  // "unitless" means the geometry is already in the drawing's model-unit system (ACIS `.sat`
  // imports, issue #473/#475) — do not infer inches and apply a feet conversion.
  if (fromUnits.empty() || CadBlockEqCi(fromUnits, "unitless"))
    return 1.0;
  auto u = [inchesPerMeter](std::string_view s) {
    if (CadBlockEqCi(s, "inches") || CadBlockEqCi(s, "in") || CadBlockEqCi(s, "inch"))
      return 1.0;
    if (CadBlockEqCi(s, "feet") || CadBlockEqCi(s, "ft") || CadBlockEqCi(s, "foot"))
      return 12.0;
    if (CadBlockEqCi(s, "meters") || CadBlockEqCi(s, "m") || CadBlockEqCi(s, "metre"))
      return inchesPerMeter;
    if (CadBlockEqCi(s, "millimeters") || CadBlockEqCi(s, "mm"))
      return inchesPerMeter / 1000.0;
    return 1.0;
  };
  const double a = u(fromUnits);
  const double b = u(toUnits);
  if (b == 0.0)
    return 1.0;
  return a / b;
}

[[nodiscard]] inline std::string CadDrawingInsUnitsName(int code) {
  if (code == 1)
    return "inches";
  if (code == 2)
    return "feet";
  if (code == 4)
    return "millimeters";
  if (code == 6)
    return "meters";
  return "unitless";
}

[[nodiscard]] inline int CadDrawingInsUnitsCode(std::string_view s) {
  if (CadBlockEqCi(s, "inches") || CadBlockEqCi(s, "in") || CadBlockEqCi(s, "inch"))
    return 1;
  if (CadBlockEqCi(s, "feet") || CadBlockEqCi(s, "ft") || CadBlockEqCi(s, "foot"))
    return 2;
  if (CadBlockEqCi(s, "millimeters") || CadBlockEqCi(s, "mm") || CadBlockEqCi(s, "millimetre"))
    return 4;
  if (CadBlockEqCi(s, "meters") || CadBlockEqCi(s, "m") || CadBlockEqCi(s, "metre"))
    return 6;
  return 0;
}

inline constexpr int kInsUnitsFeet = 2;

/// INSUNITS code of US survey feet, the unit of most Civil 3D drawings in the US. GoSurvey opens
/// it as Feet and a DWG save writes it back (issue #1788).
inline constexpr int kInsUnitsUsSurveyFeet = 21;

/// True for an INSUNITS code the drawing unit offers (REQ-357): Unitless, Inches, Feet,
/// Millimeters, Meters. Importers adopt only these and leave the unit unchanged otherwise.
[[nodiscard]] inline bool CadDrawingInsUnitsOffered(int code) {
  return code == 0 || code == 1 || code == 2 || code == 4 || code == 6;
}

/// The drawing units the UNITS dialog and the Drawing Settings window offer, in display order
/// (REQ-357) — one list, so the two windows cannot drift apart.
inline constexpr int kDrawingUnitCount = 5;
inline constexpr const char* kDrawingUnitNames[kDrawingUnitCount] = {"Unitless", "Inches", "Feet", "Meters",
                                                                     "Millimeters"};
inline constexpr int kDrawingUnitCodes[kDrawingUnitCount] = {0, 1, 2, 6, 4};

/// Abbreviation for a drawing's INSUNITS code, parallel to \ref kDrawingUnitCodes (issue #831):
/// unit-aware readouts (e.g. the Traverse Editor) label distances with the active drawing's
/// linear unit instead of hardcoding "ft". Falls back to "ft" for an unrecognized code.
[[nodiscard]] inline const char* CadDrawingInsUnitsAbbrev(int code) {
  switch (code) {
    case 0: return "";    // Unitless
    case 1: return "in";
    case 2: return "ft";
    case 6: return "m";
    case 4: return "mm";
    default: return "ft";
  }
}

[[nodiscard]] inline bool CadBlockHasMatchlineDyn(const CadBlockDefinition& def) {
  for (const CadBlockParameter& p : def.parameters) {
    if (CadBlockEqCi(p.name, "DistNeg"))
      return true;
  }
  return false;
}

[[nodiscard]] inline const CadBlockAction* CadBlockFindLinearStretchAction(const CadBlockDefinition& def,
                                                                           std::string_view* paramNameOut) {
  for (const CadBlockAction& a : def.actions) {
    if (a.kind != CadBlockActionKind::Stretch || !a.applyTo.empty())
      continue;
    for (const CadBlockParameter& p : def.parameters) {
      if (p.kind == CadBlockParamKind::Linear && CadBlockEqCi(p.name, a.paramName)) {
        if (paramNameOut != nullptr)
          *paramNameOut = p.name;
        return &a;
      }
    }
  }
  return nullptr;
}

[[nodiscard]] inline bool CadBlockHasLinearStretchDyn(const CadBlockDefinition& def) {
  if (def.dynamicAnonymous || CadBlockHasMatchlineDyn(def))
    return false;
  return CadBlockFindLinearStretchAction(def, nullptr) != nullptr;
}

[[nodiscard]] inline std::string CadBlockFirstLinearStretchParamName(const CadBlockDefinition& def) {
  std::string_view name;
  if (CadBlockFindLinearStretchAction(def, &name) == nullptr)
    return {};
  return std::string(name);
}

inline void CadBlockAuthorMatchlineDynamics(CadBlockDefinition* def) {
  assert(def != nullptr);
  if (!CadBlockNameIsMatchline(def->name) || CadBlockHasMatchlineDyn(*def))
    return;
  auto addP = [&](const char* n, CadBlockParamKind k, double v) {
    CadBlockParameter p;
    p.name = n;
    p.kind = k;
    p.value = v;
    def->parameters.push_back(std::move(p));
  };
  addP("DistNeg", CadBlockParamKind::Linear, 0.0);
  addP("DistPos", CadBlockParamKind::Linear, 0.0);
  addP("Flip", CadBlockParamKind::Flip, 0.0);
  addP("SheetOff", CadBlockParamKind::Linear, 0.0);
  addP("NorthOff", CadBlockParamKind::Linear, 0.0);
  auto addA = [&](CadBlockActionKind k, const char* param, double ox, double oy, double dx, double dy, double th,
                  const char* applyTo, const char* group) {
    CadBlockAction a;
    a.kind = k;
    a.paramName = param;
    a.originX = ox;
    a.originY = oy;
    a.dirX = dx;
    a.dirY = dy;
    a.threshold = th;
    a.applyTo = applyTo;
    a.labelGroup = group;
    def->actions.push_back(std::move(a));
  };
  // Civil 3D matchline: endpoint stretch lengthens the dashed bar only. Labels stay put unless
  // the dedicated SheetOff / NorthOff grips move them.
  addA(CadBlockActionKind::Stretch, "DistNeg", 0.0, 0.0, 0.0, -1.0, 0.05, "geom", "");
  addA(CadBlockActionKind::Stretch, "DistPos", 0.0, 0.0, 0.0, 1.0, 0.05, "geom", "");
  addA(CadBlockActionKind::Flip, "Flip", 0.0, 0.0, 1.0, 0.0, 0.0, "labels", "");
  addA(CadBlockActionKind::Move, "SheetOff", 0.0, 0.0, 0.0, -1.0, 0.0, "labels", "SHEET");
  addA(CadBlockActionKind::Move, "NorthOff", 0.0, 0.0, 0.0, 1.0, 0.0, "labels", "NORTH");
}

inline constexpr int kCadBlockDynGripCount = 6;

inline void CadBlockWorldToLocal(const CadBlockXform& xf, double wx, double wy, double* lx, double* ly) {
  assert(lx != nullptr && ly != nullptr);
  double x = wx - xf.x;
  double y = wy - xf.y;
  if (xf.rotZ != 0.0) {
    const double c = std::cos(xf.rotZ);
    const double s = std::sin(xf.rotZ);
    const double nx = x * c + y * s;
    const double ny = -x * s + y * c;
    x = nx;
    y = ny;
  }
  if (std::fabs(xf.sx) > 1.0e-12)
    x /= xf.sx;
  if (std::fabs(xf.sy) > 1.0e-12)
    y /= xf.sy;
  *lx = x;
  *ly = y;
}

inline void CadBlockLineYExtent(const CadBlockDefinition& def, double* yMin, double* yMax) {
  assert(yMin != nullptr && yMax != nullptr);
  *yMin = 0.0;
  *yMax = 0.0;
  bool any = false;
  const CadEntityStore& L = def.content;
  for (size_t i = 0; i < L.lineCount(); ++i) {
    const CadLineRecord l = L.line(i);
    const double y0 = l.y0;
    const double y1 = l.y1;
    if (!any) {
      *yMin = std::min(y0, y1);
      *yMax = std::max(y0, y1);
      any = true;
    } else {
      *yMin = std::min(*yMin, std::min(y0, y1));
      *yMax = std::max(*yMax, std::max(y0, y1));
    }
  }
  if (!any) {
    *yMin = -2.0;
    *yMax = 2.0;
  }
}

inline double CadBlockLabelRestY(const CadBlockDefinition& def, std::string_view group) {
  for (const CadBlockAttrDef& ad : def.attrDefs) {
    if (CadBlockEqCi(CadBlockLabelGroupOf(ad.tag), group))
      return ad.localY;
  }
  for (const CadAnnotation& t : def.content.cadAnnotations) {
    if (CadBlockEqCi(CadBlockLabelGroupOf(t.text), group))
      return t.insY;
  }
  return CadBlockEqCi(group, "SHEET") ? -1.6 : 0.22;
}

inline bool CadBlockDynGripWorld(const CadBlockDefinition& def, const CadBlockRef& ref, int which, double* wx,
                                 double* wy, double* wz) {
  assert(wx && wy);
  if (which == 0) {
    *wx = ref.xf.x;
    *wy = ref.xf.y;
    if (wz)
      *wz = ref.xf.z;
    return true;
  }
  if (CadBlockHasLinearStretchDyn(def)) {
    if (which != 1)
      return false;
    const CadBlockAction* stretch = CadBlockFindLinearStretchAction(def, nullptr);
    if (stretch == nullptr)
      return false;
    const double v = CadBlockParamValue(ref, def, stretch->paramName);
    double lx = stretch->originX + stretch->dirX * v;
    double ly = stretch->originY + stretch->dirY * v;
    double lz = 0.0;
    CadBlockApplyActionsToPoint(def, ref, &lx, &ly, "geom", {});
    CadBlockXformPoint(ref.xf, lx, ly, lz, wx, wy, wz);
    return true;
  }
  if (!CadBlockHasMatchlineDyn(def))
    return false;
  double lx = 0.0, ly = 0.0, lz = 0.0;
  double yMin = 0.0, yMax = 0.0;
  CadBlockLineYExtent(def, &yMin, &yMax);
  const double dNeg = CadBlockParamValue(ref, def, "DistNeg");
  const double dPos = CadBlockParamValue(ref, def, "DistPos");
  if (which == 1) {
    lx = 0.0;
    ly = yMin - dNeg;
  } else if (which == 2) {
    lx = 0.0;
    ly = yMax + dPos;
  } else if (which == 3) {
    lx = 0.18;
    ly = 0.0;
    CadBlockApplyActionsToPoint(def, ref, &lx, &ly, "labels", {});
  } else if (which == 4) {
    lx = 0.12;
    ly = CadBlockLabelRestY(def, "SHEET");
    CadBlockApplyActionsToPoint(def, ref, &lx, &ly, "labels", "SHEET");
  } else if (which == 5) {
    lx = 0.12;
    ly = CadBlockLabelRestY(def, "NORTH");
    CadBlockApplyActionsToPoint(def, ref, &lx, &ly, "labels", "NORTH");
  } else
    return false;
  CadBlockXformPoint(ref.xf, lx, ly, lz, wx, wy, wz);
  return true;
}

inline int CadBlockDynGripCount(const CadBlockDefinition& def) {
  if (CadBlockHasMatchlineDyn(def))
    return kCadBlockDynGripCount;
  if (CadBlockHasLinearStretchDyn(def))
    return 2;
  return 1;
}

enum class CadBlockDynGripShape : std::uint8_t { Square = 0, StretchArrow, OffsetTriangle, FlipArrow };

/// Every matchline dynamic grip is shown on a selected INSERT, including Flip (click-toggle).
[[nodiscard]] inline bool CadBlockDynGripShownOnInsert(int which) {
  (void)which;
  return true;
}

[[nodiscard]] inline CadBlockDynGripShape CadBlockDynGripShapeOf(int which) {
  if (which == 1 || which == 2)
    return CadBlockDynGripShape::StretchArrow;
  if (which == 3)
    return CadBlockDynGripShape::FlipArrow;
  if (which == 4 || which == 5)
    return CadBlockDynGripShape::OffsetTriangle;
  return CadBlockDynGripShape::Square;
}

inline void CadBlockDynGripLocalAxis(int which, double* dx, double* dy) {
  assert(dx != nullptr && dy != nullptr);
  *dx = 0.0;
  *dy = 0.0;
  if (which == 3)
    *dx = 1.0;
  else if (which == 1 || which == 4)
    *dy = -1.0;
  else if (which == 2 || which == 5)
    *dy = 1.0;
}

inline void CadBlockXformDelta(const CadBlockXform& xf, double lx, double ly, double* wx, double* wy) {
  assert(wx != nullptr && wy != nullptr);
  double x0 = 0.0, y0 = 0.0, z0 = 0.0, x1 = 0.0, y1 = 0.0, z1 = 0.0;
  CadBlockXformPoint(xf, 0.0, 0.0, 0.0, &x0, &y0, &z0);
  CadBlockXformPoint(xf, lx, ly, 0.0, &x1, &y1, &z1);
  *wx = x1 - x0;
  *wy = y1 - y0;
}

inline void CadBlockApplyDynGripDrag(CadBlockRef* r, const CadBlockDefinition& def, int which, double wx, double wy) {
  assert(r != nullptr);
  if (which == 0) {
    r->xf.x = wx;
    r->xf.y = wy;
    return;
  }
  if (CadBlockHasLinearStretchDyn(def)) {
    if (which != 1)
      return;
    const CadBlockAction* stretch = CadBlockFindLinearStretchAction(def, nullptr);
    if (stretch == nullptr)
      return;
    double lx = 0.0;
    double ly = 0.0;
    CadBlockWorldToLocal(r->xf, wx, wy, &lx, &ly);
    const double along =
        (lx - stretch->originX) * stretch->dirX + (ly - stretch->originY) * stretch->dirY;
    for (const CadBlockParameter& p : def.parameters) {
      if (p.kind == CadBlockParamKind::Linear && CadBlockEqCi(p.name, stretch->paramName)) {
        const double clamped = std::clamp(along, p.minValue, p.maxValue);
        CadBlockParamSet(r, p.name, clamped);
        break;
      }
    }
    return;
  }
  if (!CadBlockHasMatchlineDyn(def))
    return;
  double lx = 0.0, ly = 0.0;
  CadBlockWorldToLocal(r->xf, wx, wy, &lx, &ly);
  double yMin = 0.0, yMax = 0.0;
  CadBlockLineYExtent(def, &yMin, &yMax);
  if (which == 1)
    CadBlockParamSet(r, "DistNeg", std::max(0.0, yMin - ly));
  else if (which == 2)
    CadBlockParamSet(r, "DistPos", std::max(0.0, ly - yMax));
  else if (which == 4)
    CadBlockParamSet(r, "SheetOff", CadBlockLabelRestY(def, "SHEET") - ly);
  else if (which == 5)
    CadBlockParamSet(r, "NorthOff", ly - CadBlockLabelRestY(def, "NORTH"));
}

inline void CadBlockToggleMatchlineFlip(CadBlockRef* r, const CadBlockDefinition& def) {
  assert(r != nullptr);
  const double v = CadBlockParamValue(*r, def, "Flip");
  CadBlockParamSet(r, "Flip", v >= 0.5 ? 0.0 : 1.0);
}

