# Glossary

Domain and architecture terms used in GoSurvey code, issues and ADRs. Add a term when a decision
names it; keep each entry to what a reader needs to use the word correctly.

## Drawing data

**Entity store**: The Document-owned holder of a drawing's CAD entities (lines, arcs, polylines,
solids, blocks and the rest), the layer table, and the text, dimension and multileader styles.
`CadEntityStore` is the block-capable core; `CadDrawingEntityStore` adds drawing-only entity kinds.
Both are in `GoSurvey/Document/cadblock.hpp`. Block capture copies the core, while drawing content
inherits the extension. Document owns how entities are held, compacted and copied; Commands decides
what to change. See
[ADR-0010](docs/adr/0010-drawing-content-and-entity-store.md).
_Avoid_: geometry arrays, flat arrays.

**Drawing content**: The Commands-owned value holding everything a drawing saves and the user
edits: the entity store plus survey, terrain, PDF and paper-layout data, and the "current"
settings (current layer, color, text style). Undo frames, per-tab documents and the clipboard each hold one.
Excludes view state, app preferences, selection and the entity-id counter. See
[ADR-0010](docs/adr/0010-drawing-content-and-entity-store.md).
_Avoid_: geometry snapshot (for the content itself; the undo frame wraps it).

**Selection**: The transient set of picked entities. Not saved, not undone, and not part of
drawing content. Interaction owns selection intent.

**Entity-kind operation**: A Document-owned operation implemented once per entity kind: transform,
duplicate, bounding box, snap candidates and hit distance. Every kind declares whether it supports
each operation, or refuses it with a stated reason. Commands combines these operations with the kinds
other systems own, such as survey points and PDF underlays. See
[ADR-0011](docs/adr/0011-entity-kind-operations.md).
_Avoid_: per-command transform loop.

**Similarity transform**: The one transform entity-kind operations accept: rotation about any axis,
uniform scale, translation and reflection across a plane, computed in `double`. It cannot express
shear or non-uniform scale. See [ADR-0011](docs/adr/0011-entity-kind-operations.md).
_Avoid_: affine matrix (it allows shear and non-uniform scale).

**Line label**: An MTEXT annotation linked to a LINE or a straight polyline segment by the line's
stable entity id (`CadAnnotation::lineLabel`), in one of the Civil 3D line label styles. Its
text and position are derived from the line and refreshed whenever the drawing changes, and it is
erased with the line. Like a surface label, it is drawing data. It is not a dimension.
_Avoid_: segment label (Civil 3D's object name), dimension.

**Point look**: How one project drawing shows one shared survey point: its point style, label style, what
the label shows and the label itself (`projpts::PointLook`). The point belongs to the project; its look
belongs to the drawing and is saved in it, by point number.
_Avoid_: point style (one part of a look).

## Field-to-Finish

**Code library**: The drawing-owned table of field code rules (`FieldCodeLibrary`) mapping field
codes to CAD layers, linetypes, point styles, block symbols, description expansions, and breakline
flags. Seeded on new drawings from Project → User default → built-in defaults. See
[ADR-0024](docs/adr/0024-field-to-finish-live-polylines-and-lock.md).

**Managed linework**: Ordinary 3D polylines (`CadPolyline`), block INSERTs (`CadBlockRef`) and the
MTEXT labels of fitted arcs, tagged with a non-empty `EntityAttributes::fieldToFinishKey` generated live from survey point raw
codes. Locked against direct geometry edits until detached (`F2FDETACH`), and rebuilt atomically
with point code edits. See [ADR-0024](docs/adr/0024-field-to-finish-live-polylines-and-lock.md).

**Fitted arc** (setting: "Auto arc"): A true arc through 3 or more shots of a line code that lie on a
circle, found without `PC`/`PT` codes. How close the shots must be is set by the code: a **hard edge**
within the drawing's arc tolerance, a **soft edge** within 3 times it.
_Avoid_: calling a `PC`..`PT` curve a fitted arc; the crew stated that one.

**Kept straight**: Shots that lie on a circle but that the user chose to draw as straight segments. The
choice belongs to the string's code, number and points, and survives rebuilds.

**Squared building** (setting: "Square corners"): A building polyline whose near-90° corners were adjusted
to exact 90° by a global orthogonal least-squares fit. Raw survey points never move; corners outside
angle or move tolerance are flagged as **out-of-square corners** rather than forced.

**Shape code** (`RECT`): A Field-to-Finish control code that builds a closed 4-corner rectangle from
2 shots plus a signed/sided width (`BLDG1 RECT 40`, `RECT -40`, `RECT L 40`) or 3 shots (`BLDG1 RECT`).

**Utility structure** (setting: "Utility structure"): A surveyed drainage or sewer structure (`MH`, `CB`,
or any point shot with `RIM`/`INV`/`DIP` attributes) that feeds the live Field-to-Finish utility network,
generating structure symbols, 3D invert-to-invert gravity pipes, downhill flow arrows, slope/size/material
labels, and live structure tables (`F2FSTRUCTTABLE`). Independent of ASME industrial `CadPipeRun`.

**Tree feature** (setting: "Tree"): A surveyed tree code (`TREE` by default) whose attributes parse trunk DBH
(single or multi-trunk, inches or cm), species abbreviations from the library's editable species table, canopy
dripline radius (explicit or ratio-derived), and optional condition into DBH-scaled tree symbols, canopy circles,
labels, and live tree inventory tables (`F2FTREETABLE`).

## Piping

**Standard part**: A pipe fitting, olet or nozzle GoSurvey makes itself from a table of published
dimensions. Placing one adds an ordinary block. See
[ADR-0025](docs/adr/0025-standard-pipe-parts-are-made-from-tables.md).

**Automatic part**: The one standard part of each type and size that PIPERUN places without being asked.

**Takeout**: How far along a leg a fitting takes up, from where the pipes' centrelines cross.

**Olet**: A branch outlet welded onto the side of a run, which stays whole: a weldolet, sockolet or
threadolet.

## Commands

**Command module**: One file per command or small family under `src/commands/<family>/`. It declares
the command's name, aliases, description, steps, completion and cancel behaviour, and its own state.
The registry built from command modules is the only command list. See
[ADR-0012](docs/adr/0012-command-modules-and-step-engine.md).

**Step engine**: The shared Commands code that drives a command module's steps. It owns click,
Enter, Esc and dynamic-input routing, prompt text and the select-objects box for every command. See
[ADR-0012](docs/adr/0012-command-modules-and-step-engine.md).
_Avoid_: per-command click/Enter/Esc handler.

**Level frame**: A UCS whose Z axis is world +Z (`ucs::IsLevel`): World, ELEV, or a UCS only moved
or turned in plan. On a level frame a typed Z is the absolute elevation and ELEV is only the default
for a point typed without one; on a tilted frame a typed Z is a UCS Z. See
[ADR-0018](docs/adr/0018-a-typed-z-is-the-elevation-itself.md).

## Grading

**Grading group**: A surface built from the baked strips of its member gradings and infills. The group is the
design surface that `VOLUMES` and Grading Optimization compare with the ground.

**Member mode**: How Grading Optimization may move one member of a grading group: **Fixed**, **Shift** (up or
down) or **Shift + tilt** (a plane added to its drawn grades). See
[ADR-0019](docs/adr/0019-grading-optimization-moves-sources-and-re-daylights.md).

**Re-daylight**: Re-run a member's daylight grading against the ground after its baseline moves, so its side
slopes and footprint follow. The alternative is a **hard edge**, which keeps the footprint. See
[ADR-0019](docs/adr/0019-grading-optimization-moves-sources-and-re-daylights.md).
_Avoid_: regrade (ambiguous with editing the grading's slopes).

**Feature**: One thing Grading Optimization moves as a unit: a feature line together with every grading and infill
built on it. Its members share one mode and move together.
_Avoid_: unit (the code's word for it).

**Drain**: A catch basin or inlet: a point with a rim elevation, fixed or free within a range, and an optional
sump. Grading Optimization makes the surface meet the rim and can make areas fall toward it. Water that reaches a
drain runs away, so it never counts as ponding.

**Sump**: The pit under a drain, given as a depth and a radius. It is sunk into the grading group under it: the
surface dips that deep at the drain and climbs back to the grade at the radius, so `VOLUMES` counts its cut. A
Fixed rim sets the grade at the bottom of the sump.

**Lock**: A feature-line vertex Grading Optimization may not move up or down. Locks, like Fixed drain rims, pin
the feature's shift and tilt; when they disagree, or leave nothing free to move, the optimizer refuses.

**Must / Should rule**: A Grading Optimization rule's strength. The optimizer ranks answers by fewest broken Must
rules, then by how far they break, then the same for Should rules, then earthwork. A Must rule can still break when
nothing meets it; the result says so and Apply is still allowed. Locks are not rules: they always hold.

**Ponding**: Water standing in a low area with no way out, at least 0.05 ft deep, on or against a grading group.
Grading Optimization warns about it; a drain rule counts it as broken.

**Spot elevation**: A finished elevation set at a point inside an infill, away from its boundary. The group
surface passes through it, it moves with its member, and it can be edited by hand.
_Avoid_: survey point (a field shot, not a design grade).

**Outlet**: A place where water may leave a pad or lot: a marked stretch of one infill edge, or a **shed point**
anywhere on the infill, such as a natural low spot that sheds by sheet flow. No edge is an outlet unless it is
marked. Drains whose rims meet the grade are destinations too.

**Flow**: The steepest-descent path water takes from a point over the grading group, along valleys where faces
meet, to an outlet or drain. Flow that reaches neither is **blocked**.

**Drainage regrade**: Grading Optimization's `Drainage` option: after members move, each Auto infill is regraded
point by point, on a lattice at a set spacing, so every point drains to an outlet with the net still on target.
_Avoid_: point drainage, level C (the issue's working names).

**Drainage area**: A closed feature line, or an infill's own boundary, whose points the drainage regrade sends to
one named drain and nowhere else. Without one, each point drains to the nearest outlet it can reach.

**Valley line** / **Ridge line**: Feature lines the drainage regrade draws on an infill. A valley is where flow
from a large share of the infill gathers on its way to an outlet; a ridge is where neighbouring points drain to
different outlets.

## Projects

**Project Home**: The page a project opens to and the document tab it keeps while open: its drawings, problems,
shared points, files and turnovers. The project stays open, and locked for editing, until this tab closes.
_Avoid_: dashboard.

**Shared project**: The whole working project as one `.gspack` file, sent to a coworker who opens it as a copy of
their own. Not a **Turnover**, which is finished work for a client.

**Turnover**: What a client is handed at one time: one ZIP of sheets, drawings, points and other files with a
contents page, and the project's record of what went in it, to whom, and when. The record tells whether the
project files have changed since.
_Avoid_: transmittal.

## PDF underlays

**OCR confidence** is the recognizer’s estimate of how clearly a scanned glyph matches a printed character. A low-confidence coordinate digit prevents a scanned row from becoming a candidate.

## Point clouds

**Scan**: The file a point cloud was attached from, and the `.gscloud` cache built from it. Never changed by a drawing.

**Setup**: One place the scanner stood, with the points taken from there. A file can have several. An E57 says where each
stood; they are put together in the frame of the first one. See ADR 0032.

**Scan view**: What of a scan exists for the drawing: its clips, classes and thinning, applied to every point read from
the cache. A point the view hides is not drawn, snapped to, extracted from or exported. See ADR 0026.

**Clip**: A shape that hides the scan points outside it, or inside it. Clips stack. Not a Boolean or an erase.

**Class**: The LAS number, 0 to 255, for what a point was measured on (2 ground, 7 noise). It comes with the scan, is
painted by hand, or is worked out by a command.

**Class layer**: A `.gsclass` file beside the cache holding the classes a command worked out, one for each point. Never
rewritten, so undo and other drawings can still use an older one. Not a drawing layer.

**Stray point**: A scan point with next to no others near it. It gets class 7, Noise.
_Avoid_: outlier (used for far-off drawing objects).

**Ground**: The points of class 2, whether the scan came with them, a command found them or they were painted.

**Linked surface**: A surface made from the points some point clouds show. It keeps the points it took, is marked out of
date when the clouds show something else, and reads them again only when a rebuild is asked for. See ADR 0027.

**Scanned pipe**: A pipe run traced from a scan. It has the measured diameter and the real angles, or standard ones where
it was **squared up**. See ADR 0028.

**Square up**: Turn what is nearly level, plumb or at 45 or 90 degrees to exactly that, within a tolerance.

**Residual report**: How far what was found in a scan is from the scan's points, and from level, plumb, 45 and 90 degrees and
standard sizes. Shown before it is placed, also when it is not squared up.

**Steel tables**: The published sizes that scanned steel is looked up in: those of AISC, or European HE and IPE. One of the two
at a time, never both.

**Flat face**: A flat part of a scan as far as it goes on without a break, with its outline. Not a face of a solid.

**Edge** (of a scan): A curb or other step, with a top and a bottom line, or a break in the slope of the ground, with one line.

**Shell** and **head** (of a tank): Its round side, and the end that closes it: flat, a cone, or dished.

**Out of round**: The difference between the least and the greatest radius of a shell at one height.

**Comparison** (of a scan): How far each shown scan point is from a surface, above or below, or from solids and pipes, outside or
inside. Shown in color. Not saved with the drawing. See ADR 0030.

**Deviation**: That distance for one point. Above and outside are positive.

**Clash**: Scan points inside an object of the design, deeper than the **overlap allowed**. An object that is nearer to the scan than the
**clearance** is too close, not a clash.

**Shaft**: The pole, trunk or post itself, without arms, leaves or signs. Its **foot** is its middle at the ground.

**Fit** (of a scan): Moving and turning a whole scan by least squares to where it belongs, without changing its size or its file. See ADR 0031.
_Avoid_: registration, alignment (a road's centerline).

**Pair** (of a fit): A place on a scan and where it belongs. One that is not **used** only checks the fit.

**Slice**: A thin flat piece of a scan, shown and clicked by itself while something is drawn on it. Not a clip: it is not
saved, and extraction, surfaces and exports take no notice of it.

**Tolerance** (of a linked surface): The most the scan points sampled for it may be above or below the surface.

## Qt appearance

**Neutral scale**: The 20 graphite steps per appearance in `QtTheme.hpp` that every Qt chrome grey
comes from. Step 1 is the deepest background and step 20 the strongest text in both Dark and Light.
See ADR 0017.

**Theme token**: A `@name@` placeholder in a Qt stylesheet, such as `@n5@`, `@n5/3@` (dark step /
light step) or `@selection@`, resolved by `QtApplyTheme`.

## Traverse adjustment

**Check** (of a traverse): A measurement beyond the bare chain of legs, which the least-squares
adjustment can test the rest against. The kinds are: a _return shot_ (a backsight distance back along
the leg before), a _tie point_ (a point off the traverse shot from two or more setups), a _cross tie_
(a side shot onto another station of the traverse) and a _closing backsight_ (a first backsight that is
itself a station of the traverse). A traverse with checks is adjusted as a network of its raw readings;
one without is adjusted from each leg's average.
_Avoid_: check shot (that is a side shot compared with known coordinates).
