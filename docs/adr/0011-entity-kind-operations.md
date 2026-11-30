# ADR-0011: Entity-kind operations apply similarity transforms in Document

- **Status:** Accepted (amended 2026-11-27: AutoCAD parity)
- **Date:** 2026-11-21

## Context

MOVE, COPY, ROTATE, SCALE, MIRROR, STRETCH, ERASE, extents and box collection are each a
hand-written loop over every entity kind, mostly in `src/commands/CadCommands.cpp`. COPY has its own
three duplicate engines (`DuplicateCadSelection{Translated,Rotated,Reflected}`), each building about
24 temporary vectors. The supported-kind sets drift between commands. For example, plain ROTATE and
SCALE skip filled regions, COPY and MIRROR skip PDF underlays, and STRETCH skips block references,
pipe runs, splines and CAD points. Refusals are hand-written per command
(`DropMirrorUnsupportedFromSelection`, `DropArrayUnsupportedFromSelection`,
`DropSolidsFromSelectionForTransform`, `DropSurfacesFromSelectionForTransform`).

3D is layered on top. Plan ROTATE and axis rotation are separate code paths, and uniform SCALE under
a tilted UCS runs a 2D scale followed by a separate Z pass (`ScaleSelectionZAboutBase`). The
transform preview (`src/viewport/TransformPreview.cpp`) keeps its own copies of the rotate, scale
and mirror maths, so it can show a result different from the commit. Paper space has a further
set of twin functions. Snap walks every entity array separately.

ADR-0010 put the entity store in Document. `EntityKind` and `EntityRef` already exist as the
stable-id handle (REQ-076), but they are declared in `CadCommands.hpp`.

## Decision

- **Document owns per-kind operations** in `GoSurvey/Document/EntityKindOps.hpp`. They cover lines,
  circles, arcs, polylines, ellipses, annotations, tables, block references, splines, CAD points,
  filled regions, multileaders, feature lines, solids and pipe runs. They are plain free functions
  per kind, not a virtual class hierarchy.
- **Commands adds the kinds other systems own** by calling those systems' own functions: survey
  points and alignments (Survey), PDF underlays (Pdf), and surfaces (Terrain, refused). Document
  cannot call them, because those systems depend on Document.
- **The transform is one 3D similarity transform in `double`:** rotation about any axis, uniform
  scale, translation and reflection across a plane. A general 4×4 matrix is rejected, so a shear or
  non-uniform scale cannot be expressed. Plan ROTATE is the Z-axis case. The tilted-UCS Z pass goes
  away.
- **Storage stays `float`.** Operations compute in `double` and round once per coordinate on write.
- **Each kind declares what it supports**: transformable, mirror-able, stretchable, or refused with
  a stated reason (as Surface already is under REQ-201). One check reads those declarations and logs
  the reason. A kind is never skipped silently. This replaces the per-command `Drop*` filters.
- **`EntityKind` and `EntityRef` move into Document** and become the handle that operations take.
  Commands keeps one mapping from `SelectedEntity::Type`. The two enums stay separate, because
  selection also covers kinds that other systems own.
- **COPY is "duplicate, then transform".** `DuplicateEntities(store, refs)` appends copies and returns
  their handles, and COPY transforms those handles with the same operation as MOVE. ARRAY uses the same
  pair. The selection stays on the originals.
- **The preview applies the same transform to a scratch copy** of the selected entities, then draws
  it as a wireframe. Solids, pipe runs and meshes keep transforming their cached display
  tessellation for speed, using the same transform value.
- **Paper space reuses the same per-kind operations** in paper coordinates, once model space has
  settled the interface.
- **Migration is behaviour-preserving first.** A table-driven characterisation test records what
  every operation does to every kind today. The pure move lands before any change to kind coverage.
  Coverage gaps follow AutoCAD, checked with `accoreconsole.exe`. Where AutoCAD has no equivalent,
  they follow how the same kind behaves under MOVE.

## Alternatives rejected

- **A general affine matrix:** circles, arcs and text cannot represent a shear or non-uniform
  scale, and AutoCAD's SCALE is uniform.
- **A virtual entity class hierarchy:** it changes how the store holds entities, which ADR-0010
  settled, and adds indirection without a second implementation of the interface.
- **Keeping the preview's maths separate:** the copies exist only to avoid shared state, and a
  scratch copy has no shared state. Keeping them leaves the preview free to disagree with the commit.
- **Fixing kind coverage while moving the code:** a failing test could not tell the refactor from
  the behaviour change.

## Consequences

- A new entity kind implements one set of operations and works in every transform command, the
  preview, paper space and snap.
- The per-command transform loops, the three duplicate engines and the preview's maths are deleted.
- Kind coverage becomes a declared property that the characterisation test checks, rather than an
  accident of which loops a command author remembered.
- Document gains a dependency on Geometry's math for transforms. The system map already allows it.

## Amendment (2026-11-27): AutoCAD parity decides kind coverage

The owner set the goal for issue #1577 as one-to-one parity with AutoCAD. That changes three things
above.

- **Behaviour follows AutoCAD, not today's command loops.** Phase 0's table records the drift, and
  most of the drift turns out to be GoSurvey refusing or skipping something AutoCAD does. AutoCAD
  2025 (`accoreconsole.exe`, `tools/autocad-transform-oracle/`) shows:
  - SCALE scales Z about the base point, in plan view too.
  - Hatches rotate, rotate-copy, scale (pattern scale too) and mirror. Under MIRROR the pattern
    keeps its angle (MIRRHATCH 0).
  - Multileaders rotate, scale and mirror.
  - Ellipses, text, dimensions, tables and inserts rotate about a tilted axis.
  - MIRROR keeps text, MTEXT, dimensions and tables readable (MIRRTEXT 0). Their boxes land on the
    mirror image of the old box.
  - An insert mirrors to a negative X scale.

  This replaces "behaviour-preserving first" and "follow how the kind behaves under MOVE" as the
  rule for kinds AutoCAD has. Phases 2a and 2b ship as two PRs: PR 1 adds the per-kind operations
  for every Document kind, with no command change. PR 2 moves MOVE, COPY, ROTATE, SCALE, MIRROR
  and ARRAY onto them and changes the phase 0 rows. Each changed row cites the oracle output.
- **The similarity transform is uniform in all three axes.** The plan-view "elevations untouched"
  carve-out for SCALE (REQ-329) goes, because AutoCAD has none.
- **A kind refuses only what its stored data cannot represent, and says why.** Text, MTEXT,
  dimensions, tables and multileaders store no plane normal, so they refuse rotation about a tilted
  axis until they gain one. AutoCAD can do it, so that is a known parity gap, tracked as a follow-up.
  A Position Marker stays move, copy and erase only (REQ-359). Surfaces and point clouds stay
  refused (REQ-201). Survey points and feature lines follow the same uniform transform in X, Y and Z
  as the CAD linework they are drawn on, so a breakline stays on its polyline through SCALE.
  Alignments are horizontal and take only transforms that keep plan view.

## Amendment (2026-11-28): where the preview lives (issue #1700 phase 3)

- **Commands builds the preview's scratch copy.** `CadActiveTransformPreviewPlan` returns the
  transform(s) a pick at the cursor would commit, built by the same code as the commit (for example
  `CadRotateAxisUnit` and `CadMirrorTransform`). `BuildCadTransformPreviewScratch` copies the
  selection into a scratch `DrawingContent` with Document's `CopyEntityInto`, applies the commit's
  refusal check, and transforms the copies with `TransformEntity`. The gizmo ghost, the text ghost
  and the PDF ghost use the same plan.
- **Interaction draws it.** The per-kind wireframe stays in `src/viewport/TransformPreview.cpp`,
  because it is the selection highlight's drawing: one function now draws both, from the live
  drawing or from the scratch copy. Renderer was rejected: it would need Commands' selection types
  and the display caches, and draws only what Interaction hands it.
- **Solids, pipe runs and meshes are not copied.** Their existing display wireframe (or a mesh's
  own triangles, or its box above 20,000 triangles) is moved by the same transform. A solid the
  kernel would reject at commit is therefore still previewed.
- **The preview has a budget.** About a million segments across all copies; a larger ARRAY ghost
  stops adding copies there.

## Amendment (2026-11-28): STRETCH and ERASE (issue #1700 phase 4a)

- **Document owns ERASE and STRETCH** for the kinds it stores, in `EntityKindEdit.hpp`:
  `EraseEntity` / `EraseEntities` (side-car arrays, attributes and piping-network indices go with
  the entity) and `StretchEntity` with a `StretchWindow` (an inside test and a displacement).
  The caller builds the window, because only Commands knows whether it lies in plan or in a
  tilted work plane.
- **ERASE and MIRROR's erase-source share one erase path.** What refers to an entity from outside
  the store (a survey point's label link, an open table-cell editor, the MTEXT editor on a Position
  Marker) is updated by Commands before Document erases.
- **STRETCH follows AutoCAD 2025** (`tools/autocad-transform-oracle/`, crossing window
  [14, 25] x [5, 25], displacement (5, 3)): an insert moves when its insertion point is inside; a
  spline moves its fit points (or control points) inside and is refit; a multileader moves its
  leader points inside, and its label with the landing. Solids, pipe runs, meshes and Position
  Markers still only move whole and STRETCH names them.
- **The STRETCH preview is the commit on a scratch copy**, built from the same window
  (`BuildCadStretchPreviewScratch`), as the transform preview is.
- Extents and box collection, with boxes for annotations, inserts, multileaders and Position
  Markers, follow in phase 4b.

## Amendment (2026-11-28): extents and box collection (issue #1700 phase 4b)

- **`EntityBounds` covers every Document kind.** Annotations, inserts, multileaders and Position
  Markers get the plan box hit testing already used, at their elevation. Annotations and markers
  are sized by the drawing, so `EntityBounds` takes an `EntityBoundsContext` (the drawing scale and
  the marker radius at the current annotation scale). Commands builds it with
  `CadEntityBoundsContext`. The box helpers and the dimension geometry they need moved to Document
  (`AnnotationBounds.hpp`, `CadDimGeom.hpp`) unchanged. They still call text-box helpers in the
  mixed `CadEntities.hpp` (`CadTextAnnotationBounds`, `CadTextEstimatedWidth`), reached through
  `cadblock.hpp`'s existing, baselined include. Those helpers move with the rest of that file's
  Document-owned part (ADR-0010).
- **The hover pick tolerance remembers its drawing-size floor** for one `cadGpuRevision`. It used
  to run the robust extents on every mouse move, which now boxes every insert.
- **Box collection goes through `EntityBounds`.** The robust ZOOM EXTENTS (16 entities or more)
  and the 3D extents of an orbited view box each Document entity with it. They also box the kinds
  other systems own (survey points, alignments, feature lines, point clouds, surfaces). As a
  result, inserts, hatches and pipe runs count in plan as well as in 3D. Arcs and ellipses get
  their exact box instead of the full circle's, and tables keep their elevation.
- **`ComputeWorldExtents` keeps its own sampling.** The DXF writer's `$EXTMIN`/`$EXTMAX` sweep
  copies it exactly so that export, import and export settle (REQ-204, issues #111 and #113).
  Moving it to `EntityBounds` would change that contract, so it would need its own issue.
- **Window and crossing selection** test each object's own geometry against the window. That is
  hit testing, so it moves in phase 5.

## Amendment (2026-11-28): object snap candidates (issue #1700 phase 5a)

- **Document owns each kind's snap candidates**, in `EntityKindSnap.hpp`. `CollectEntitySnaps`
  gives a kind's snap points (endpoint, midpoint, centre, quadrant, node, geometric centre, a
  Position Marker's centre) and the chords that trace its drawn path. `EntityCenterPickDistSq`
  gives the "cursor over the shape" test a circle, ellipse or closed polyline centre is accepted
  by. The snap context says which features are wanted and the UCS quadrants follow, so expensive
  kinds (inserts, splines) skip work nobody asked for.
- **`CadSnap::FindBest` ranks them** in one loop over the Document kinds. Ranking, priorities and
  the orbited-view rules stay in the viewport. So do the kinds other systems own (survey points,
  alignments, surfaces, point clouds, PDF underlays), the ray-based 3D snaps of solids, and
  intersections. The unused `GatherAllSnapsOfKind` second walk is deleted.
- **Behaviour that changed:**
  - Isolation and the grip-drag exclusion now apply to every kind. Before, a multileader, insert,
    point, Position Marker or pipe run that was isolated out still offered snaps, and a dragged one
    could snap to its own old position.
  - Nearest, reached through the one-shot override, now lands on lines and straight polyline
    segments as well as splines and alignments. It uses only chords on the drawn path (a sampled
    arc or ellipse chord runs inside the curve). An orbited view measures it along the cursor ray,
    so raised geometry snaps where it is.
  - A flat elliptical arc offers midpoints and perpendicular feet only along the part it is drawn
    to, as a tilted one already did.
- **Left for phase 5b:** hit distance (picking and window selection) and the intersection
  gathering (`GatherNearCursor`, which still walks the arrays and ignores isolation).

## Amendment (2026-11-28): hit distance and intersection shapes (issue #1700 phase 5b)

- **Document owns each kind's hit distance**, in `EntityKindHit.hpp`. `EntityHitDistSq` measures
  how far an `EntityHitProbe` (the cursor point, and the cursor ray when orbited) is from an entity.
  `PickClosestCadEntity` measures every Document kind through it, in the order it always used, so
  a tie between two equally near objects resolves as before. The marker and multileader hit tests
  moved with it unchanged.
- **Document owns each kind's intersection shapes**: `CollectEntityIntersectionShapes` gives
  straight segments, and exact flat circles, arcs, ellipses and polyline bulges, each with a tight
  bound to cull by. `GatherNearCursor` uses it for every Document kind. Three behaviour fixes come
  with it:
  - a polyline bulge meets other objects on its arc, not its chord;
  - an elliptical arc meets them only where it is drawn;
  - an isolated-out object takes no part.

  The object being dragged still offers its intersections, as before.
- **Left over**, recorded as follow-ups:
  - window and crossing selection (`ComputeSelectionFromRect`) still walks the arrays;
  - in plan, a tilted circle is still hit as if it were flat;
  - orbited circles and arcs are measured against sample points rather than chords;
  - elevated tables, markers and multileaders are tested at the work-plane crossing;
  - solid-edge and table hits go through float.

## Amendment (2026-11-28): window and crossing selection (issue #1700 phase 5c)

- **Document owns the shape a selection window tests**, in `EntityKindHit.hpp`.
  `EntitySelectShapeOf` gives one of four shapes: the drawn path (lines, arcs, ellipses, splines,
  polylines with their bulge arcs, and tilted or orbited circles), an exact plan circle, a plan box
  (tables, inserts, multileaders, Position Markers, solids, hatches) or a point.
- **`ComputeSelectionFromRect` tests every Document kind through it**, in the order it always used.
  Annotations are measured in Commands (their text needs the frontend's font), and so are the kinds
  other systems own. With this, phase 5 is complete: snap, pick and window selection all go through
  the per-kind operations. `CadSnap.cpp` walks no Document array of its own except the solids,
  whose 3D snaps need the cursor ray.
- **Behaviour that changed:**
  - A window must enclose a polyline's bulge arcs, not only its vertices.
  - An orbited crossing box tests a bulge's true arc instead of one rebuilt in screen space.
  - In plan, a tilted circle is selected by the rim it draws.
  - An orbited box tests a point where it is drawn.
- **Left over:** plan boxes are still projected at Z 0 when orbited, so an elevated insert, solid or
  table is tested away from where it is drawn. Meshes and pipe runs are still not window-selectable.

## Amendment (2026-11-28): paper space (issue #1700 phase 6)

- **Paper edits reuse the per-kind operations.** A sheet keeps its own arrays (paper inches, partly
  `float`; ADR-009). Paper space does not get a second set of per-kind rules. Instead, MOVE, COPY,
  ROTATE, SCALE, MIRROR and STRETCH work in three steps:
  1. copy each selected object into a scratch Document store;
  2. run `TransformEntity` or `StretchEntity` there;
  3. write the result back over the object, or append it as a new one for COPY and MIRROR.

  `CadPaperSpaceCommands.cpp` holds that adapter, and `DropPaperLeadersFromSelection` is gone.
- **Behaviour that changed on the sheet:**
  - Paper multileaders rotate, scale and mirror.
  - STRETCH reaches inserts, multileaders, splines, tables and points.
  - Mirrored text follows MIRRTEXT 0 (re-justified, readable).
  - A scaled paper dimension re-measures.
  - A copy's attributes land at its own index on a sheet whose attribute vectors are short.
- **Paper picking and box selection use them too** (`paperspace/PaperEntityStore.hpp`). One scratch
  store per call holds the sheet's objects, and `EntityHitDistSq` and `EntitySelectShapeOf` answer
  for each. Inserts (block content) and text (its sheet box) keep their own tests, and so does a
  multileader's box selection. This fixes three things:
  - a paper arc is picked on its sweep, not anywhere on its circle;
  - a rotated paper ellipse is picked on its rim;
  - a window must enclose a polyline's bulges, and a spline is selected by its curve, not its control
    points' box.
- **Paper ERASE keeps its own code**: it is index bookkeeping on the sheet's arrays, not geometry.

## Amendment (2026-11-28): rotated linear dimensions (issue #1700 parity gap)

- **A DIMLINEAR stores its dimension line's angle**, `CadAnnotation::dimLinearRotationRad` (AutoCAD
  DIMENSION group 50), in place of the horizontal/vertical flag. It measures the extension points'
  span projected onto that direction. Its offset is measured along the turned normal
  `(-sin r, cos r)`.
- **The transforms follow AutoCAD 2025** (`tools/autocad-transform-oracle/`):
  - ROTATE 30 gives 30 degrees and ROTATE -90 gives 270, with the measurement unchanged.
  - MIRROR across a vertical line gives 180.
  - SCALE keeps the angle and scales the measurement.
  - ALIGN and CONVERT turn the angle too.
- **DIMLINEAR has AutoCAD's Rotated option** (`R`, "Specify angle of dimension line").
- **Files:**
  - DWG keeps the angle both ways, turned through any insert it sits in.
  - The `.gs` file stores it as `dimLinearRotation`. An older file's vertical flag loads as 90
    degrees, with its offset converted.
- **Extension lines** now run past the dimension line from each measured point's own side.

## Amendment (2026-11-29): PDF underlay MIRROR (issue #1700 parity gap)

- **AutoCAD 2025 mirrors a PDF underlay.** The oracle builds the `PDFUNDERLAY` with `entmake`,
  because the console stops at `-PDFATTACH`. MIRROR makes a copy that does three things:
  - it reflects the insertion point;
  - it negates the X scale (group 41 = -1);
  - it sets the rotation to `2*phi - theta + 180` for a mirror line at angle `phi`. Across Y the
    rotation is 0, across X it is 180, across `y = x` it is 270, and a 30-degree underlay across Y
    becomes 330.
- **GoSurvey stores that as `PdfAttachment::mirrored`.** `PdfPageToWorld` and `PdfWorldToPage` are
  the one placement mapping, and draw, pick, snap, box select, vectorize and the centroid all use
  it. The `.gs` placement JSON saves the flag. Rotations stay in AutoCAD's [0, 360).

## Amendment (2026-11-28): hatches in a tilted plane (issue #1700 parity gap)

- **A hatch stores its plane's normal**, `CadFilledRegion::nx/ny/nz` (AutoCAD HATCH group 210),
  +Z for a hatch in plan. Its pattern is laid out in the plane's Arbitrary Axis frame (its OCS),
  and `patternAngleDeg` is measured from that frame's X axis.
- **The transforms follow AutoCAD 2025** (`tools/autocad-transform-oracle/`):
  - The normal turns with the boundary under every transform.
  - A turn measures the pattern angle afresh in the new OCS, in (-180, 180]: ROTATE3D 90 about Y
    takes a 15-degree pattern to -75 about normal (1,0,0), ROTATE 185 gives -160, and a further
    ROTATE3D 30 about X gives -45.
  - MIRROR and MIRROR3D keep the angle's value (`MIRRHATCH 0`) even when the normal flips to -Z.
    MOVE and SCALE leave it as it is.
- **CONVERT and a converting paste** turn a tilted hatch's normal and re-measure its pattern; a
  hatch in plan still adds the turn. A hatch pasted onto a sheet becomes flat and keeps its
  pattern angle's value: seen from above, a tilted pattern's line families skew by different
  amounts, so no single plan angle would show it.
- **Files:** DWG reads and writes groups 210 and 30, turned through any insert the hatch sits in.
  DXF writes them (210 at full precision) and reads them back for solid fills, with a plan hatch's
  elevation. A normal turns through an insert by the inverse-transpose, so it stays square to the
  boundary under an unequal scale. The `.gs` file saves `normal` only for a tilted hatch, so a
  hatch in plan saves byte for byte as before; an older file's stood-up hatch takes its plane from
  its boundary. A hatch turned back into plan is a plan hatch again (exact +Z).

## Amendment (2026-11-29): point cloud placement (issue #1700 parity gap)

- **A point cloud has a placement**, `pointcloud::Placement` in the PointCloud system: an origin
  and three axes whose length is the cloud's scale, AutoCAD's POINTCLOUDEX groups 12 and
  210/211/212. A cache point `p` is at `origin + p.x X + p.y Y + p.z Z` in the drawing. A new cloud's
  placement is the identity, so nothing changes for a cloud that has not been moved.
- **The transforms follow AutoCAD 2025** (`tools/autocad-transform-oracle/run-pointcloud-oracle.ps1`,
  which splices a point cloud into a DXF because the console can neither entmake nor attach one):
  - MOVE, ROTATE, ROTATE3D and SCALE map the origin and turn and scale the axes. ROTATE 30 about
    0,0 takes origin (16,12,0) to (7.856,18.392,0) and X to (0.866,0.5,0); SCALE 2 makes every
    axis 2 long.
  - MIRROR and MIRROR3D leave the cloud exactly as it was, with or without erasing the source, and
    STRETCH does not move it. GoSurvey refuses those two with a stated reason, so the cloud stays.
  - COPY and ARRAY duplicate the cloud: both copies read the same cache.
- **The cache is never rewritten.** The bounded preview sample is stored placed, so selection,
  extents and box selection need nothing new. Every reader of the cache maps through the
  placement: the renderer asks the octree with the camera taken into cache coordinates and places
  each leaf it loads; object snap, EXTRACTCENTERLINE and the point-cloud exports do the same.
- **The `.gs` payload** saves `placement` only for a placed cloud and refuses a malformed one with
  its cloud. CONVERT still refuses point clouds: a different vertical scale is not a placement.

## Amendment (2026-11-29): which way mirrored text turns back (issue #1700 parity gap)

- **AutoCAD 2025 keeps mirrored TEXT, MTEXT and multileader labels readable in one of two ways**
  (`MIRRTEXT 0`; oracle cases at text angles 0 to 300 degrees across mirror lines at 0, 1, 30, 45,
  60, 89, 90, 91, 120, 150 and 179 degrees):
  - It turns the text **end for end** when the mirror reverses the X component of its reading
    direction: the angle is the mirrored direction plus half a turn, TEXT runs from the mirrored far
    end of its baseline, and an MTEXT attachment swaps sides (TL 1 to TR 3).
  - Otherwise it turns it **top for bottom**: the angle is the mirrored direction, TEXT starts from
    the mirrored top of its start, and an MTEXT attachment swaps rows (TL 1 to BL 7).
  - A vertical direction reads forwards going up and backwards going down: the text turns end for end
    when the mirror turns forwards into backwards or the other way round.
  - **TEXT is judged by its angle in its own plane. MTEXT and multileader labels are judged by that
    angle less the UCS's**: the angle of the UCS X axis in the plane frame (Arbitrary Axis) of the UCS
    Z axis, `UcsAngleInItsPlane`. This matches 432 of 432 MTEXT and multileader labels mirrored in plan
    with the UCS turned 0 to 180 degrees about X and about Y, and all 336 with it turned about Z.
  - MIRROR is the reference. AutoCAD's MIRROR3D works in a UCS of its own and can answer differently
    for rotated MTEXT; GoSurvey mirrors across a tilted plane with the UCS the command runs in.
- GoSurvey had always turned text end for end, which matches only for mirror lines near vertical.
  `entityops_detail::MirrorFlipsTextEndForEnd` now decides, for TEXT, MTEXT and multileader labels.
- **Tables** follow a different pattern in the oracle and still always turn end for end. That is a
  remaining gap, left for the table work.

## Amendment (2026-11-29): TEXT and MTEXT in a tilted plane (issue #1700 parity gap)

- **A TEXT or MTEXT stores its plane's normal**, `CadAnnotation::nx/ny/nz` (AutoCAD group 210),
  +Z in plan. A tilted text keeps its insertion, its MTEXT box and its angle **in its plane's own
  coordinates** (the Arbitrary Axis frame, as AutoCAD keeps TEXT groups 10 and 50 in the OCS), and
  `insZ` is its elevation along the normal. In plan those coordinates are the drawing's, so text in
  plan is unchanged. `CadAnnotationPlaneToLocal` / `LocalToPlane` / `PlaneDelta` map between them.
- **Transforms** (`TransformAnnotation`, AutoCAD 2025 oracle): the normal turns with the text, and in
  plane coordinates the move is a planar similarity from the old plane to the new one, which runs
  through the same plan rules, so the MIRRTEXT 0 flip is judged in the plane. ROTATE3D 90 about Y
  takes 30-degree TEXT at (16,12) to normal (1,0,0), insertion (12,-16), 300 degrees; MIRROR3D XY
  gives normal (0,0,-1), (-17.4846,12.8571), 330 degrees. A text turned back into plan is exactly +Z.
- **Dimensions** still store no plane normal: `SupportsAnnotationTransform` refuses a tilted
  transform for them, by name, per entity.
- **Readers of a tilted text** go through the plane: drawing (the glyph transform built from the
  projected plane axes), picking (the camera ray or, in plan, the vertical line through the cursor
  meets the plane; an edge-on text is picked by its outline), box selection, extents, STRETCH, PDF
  plotting (laid flat where it shows from above), and DXF/DWG (TEXT in OCS with 210, MTEXT with a
  world insertion and direction and 210), the origin rebase, ALIGN, UCS Object, LIST and the gizmo
  bounds. Pasting onto a sheet, or BLOCK, lays it flat (BLOCK says so in the log); a block's content
  and a sheet read from a file keep the plan reading. CONVERT refuses a drawing with tilted text: it
  moves plan coordinates. A survey point's label stays in plan with its point.
- **A TEXT's insertion is AutoCAD's group 10, its baseline**, in model space and in blocks, in its
  plane when tilted. A sheet TEXT keeps its top-left, one height up its own Y axis
  (`CadPaperTextBaselineShift`); DXF and DWG move it to and from the baseline on sheets only. (DXF
  had shifted every TEXT, DWG none; both now agree with AutoCAD 2025's DXFOUT.)
- **Multileaders** take any transform: their leader paths are 3D points, and the MTEXT label keeps
  its plane the way an MTEXT does (`TransformMultileader` through `PlaneMoveOfText`; AutoCAD 2025
  ROTATE3D Y 90 gives label normal (1,0,0), direction (0,0,-1), angle 270 degrees). DWG writes the
  content normal and angle (MLEADER groups 11/42) and reads them back at the top level of model
  space; a sheet lays the label flat. DXF has no multileader writer yet.
- **Tables** store their plane's normal (`CadTable::nx/ny/nz`), with their insertion and angle in the
  plane's coordinates and `insZ` the elevation, as a tilted TEXT. `CadTableLocalToWorld` gives a
  point's plan position where it stands and `CadTableLocalToPoint3` its 3D place; `TransformTable`
  goes through the generalized `PlaneMove`. **Decision (owner, 2026-11-29):** a tilted table turns
  rigidly. The AutoCAD 2025 console turns the normal to (1,0,0) and the rows to -Z under ROTATE3D Y 90
  but reports the corner at (12,16,0), not the rotated (0,12,-16), which looks like a quirk; GoSurvey
  does not copy it. DWG and DXF have no TABLE writer here: the grid (DWG) and cell text (both) go out
  in the table's plane. A tilted table's cells are edited in plan; CONVERT refuses it; a sheet lays it flat.
- **Linear and aligned dimensions** keep their plane as TEXT does: `CadAnnotationTilted` covers them,
  and their extension points, label and offset are in the plane's coordinates (`TransformAnnotation`
  runs the plan rules there). AutoCAD 2025 ROTATE3D Y 90 of DIMLINEAR (16,12)-(20,12): groups 13
  (0,12,-16), 14 (0,12,-20), 10 (0,14,-20), 210 (1,0,0), 50 = 4.71239. DWG writes 13/14/10 as world
  points and 11 (text) in the OCS with 210, and reads them back at the top level of model space; DXF
  writes the strokes in 3D and the label in the OCS. A flattened dimension lands where its points show
  from above, its offset re-measured. Its grips drag in its own plane.
- **Angular dimensions** keep their plane the same way: vertex, ray points and label in the plane's
  coordinates, the arc radius unchanged by a rigid turn; DWG writes the vertex (15), ray points (13,
  14) and arc point (10) as world points, the arc point on the bisector in the plane. Flattened, an
  angular dimension keeps its true angle as its text and its radius is re-measured where its arc
  shows. (The plan origin rebase now moves an angular dimension's vertex and rays too.)
- **A mirrored table** (AutoCAD 2025, 22 tables mirrored and exploded): when its mirrored rows would
  read more than 90 degrees from before it turns end for end (insertion at the mirror image of its
  top-right corner); otherwise it keeps its mirrored direction and its rows run up from its insertion
  (`localYFlipped`, AutoCAD's flow direction 70 = 1). At exactly 90 degrees AutoCAD answers by rounding
  noise (a turn of 90 runs up, one of 270 turns); GoSurvey runs up. The text stays upright either way
  (`CadTableCellTextTop`).
- **Sheets.** A sheet viewport draws the model's annotations on screen with the model view's own code
  (`DrawQtViewportAnnotations`), at the viewport's annotation scale, so screen and plot agree. Table
  cells and multileader labels are sized by cap height, as TEXT and MTEXT are, and a multileader label
  hangs about its insertion by its attachment (it was drawn with its baseline on the insertion).
- **Independent checks (2026-11-29).** A TABLE made in a tilted UCS, without ROTATE3D, keeps group 10
  in the OCS ((12,-16) for world (0,12,-16)). ROTATE3D about X and about Y leave a TABLE's group 10 at
  the same (16,0,12), so its placement there is not a rotation and is not copied. Linear, aligned and
  angular dimensions under ROTATE3D and MIRROR3D, and DWGs saved by AutoCAD 2025 (2004 and 2018
  formats) with tilted TEXT, dimensions and a multileader, match point for point. **LibreDWG does not
  decode ACAD_TABLE cells, so no table, flat or tilted, is read from a DWG written by AutoCAD**; the
  import names them as skipped.
- **Grips** of a tilted MTEXT or dimension are drawn, hit and dragged in its plane: the cursor is the
  snapped point dropped onto the plane, else where the line of sight meets it (`CadAnnotationRayInPlane`).
- **Blocks** keep tilted TEXT and MTEXT, in memory, DWG, DXF and `.gs`. An insert carries a text's plane
  with it, and one turned out of plan stands its flat text and attributes up too. AutoCAD 2025: a block
  with base (1,2,3), inserted at (50,20,5), scale 2, 30 degrees, explodes its tilted TEXT to
  (83.30127,17.29423,9.61474) in the OCS of (0.43301,-0.75,0.5). A dimension goes into a block laid flat.
- **Separate from this decision:** a block insert's text is not drawn until it is exploded (tilted or
  not), and tables are not read from AutoCAD DWGs.
