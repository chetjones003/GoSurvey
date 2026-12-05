# Alignments

An **alignment** is the horizontal path of a road, pipe, utility or baseline: straight pieces
(**tangents**) joined by circular **curves**, with a mile-marker system called **stationing** along it.
GoSurvey stores the exact tangent and curve numbers — never a many-sided polyline — so a station, an
offset and a curve's radius are always exact.

> **What alignments can do.** Tangents, circular curves and clothoid spirals; stationing with station equations;
> station/offset queries; creation from typed input or selected objects; editing with constraints, the Alignment
> Layout table and grips; move, copy, rotate, scale, mirror and reverse; offset alignments and intersections;
> continuity checks; styles, labels, label styles and tables; reports; ground elevations from a surface and feature
> lines; COGO commands; and design criteria with design-check warnings.

## Station format

`12+45.32` means 1 245.32 units from the zero station. Type stations the same way (`12+45.32`,
`STA 12+45.32` or just `1245.32`). The first two digits after the `+` are the part below 100.

## Commands

| Command | What it does |
|---|---|
| `CREATEALIGNMENT` (Home ▸ Create Design ▸ Alignment ▸ Alignment Creation Tools) | Opens **Create Alignment - Layout**: name, type, description and starting station; the style, layer and label set; an optional starting point and direction; and on the Design Criteria tab the starting design speed and a check set. OK creates the alignment and opens the **Alignment Layout Tools** window. |
| `ALIGNMENT <name>[, <description>[, <station>[, <layer>[, <style>]]]][, TYPE=][, LABELSET=][, CRITERIA=][, SPEED=]` | The same from the command line: creates an empty alignment (names are unique, any capitalisation). The starting station defaults to `0+00`. |
| `ALIGNMENTLAYOUT <name>[, CURVES\|NOCURVES][, FROM=<x> <y>][, DIRECTION=<azimuth°>]` | **Tangent-Tangent** layout, like Civil 3D's: click or type each PI (`X,Y` or `@dx,dy`). With curves, every corner gets a curve of the Curve and Spiral Settings radius (and spirals when set); a corner too tight for it gets a smaller curve (tangent distance 40 % of the shorter tangent, as Civil 3D) and the radius used is reported. `U` takes back a PI; Enter or Esc finishes and keeps what was built; one `UNDO` removes the session. An alignment with geometry is continued from its end. The Alignment Layout Tools window runs it: Tangent-Tangent (No curves / With curves), Curve and Spiral Settings, Delete Sub-entity, Alignment Grid View, Undo and Redo. |
| `ALIGNMENTCURVESETTINGS [RADIUS=<r>\|DEFAULT][, SPIRALIN=<length>\|OFF][, SPIRALOUT=<length>\|OFF]` | The Curve and Spiral Settings the layout uses: the curve radius (default 100 ft, or 30 m in a metric drawing) and clothoid spiral lengths before and after it. |
| `ALIGNMENTADD <name>, TANGENT, <x>, <y>, <azimuth°>, <length>` | The first tangent: a start point (world coordinates), a direction in decimal degrees clockwise from north, and a length. |
| `ALIGNMENTADD <name>, TANGENT, <length>` | Continues straight on from the end. |
| `ALIGNMENTADD <name>, TANGENTTO, <x>, <y>` | A tangent from the end to a world point. |
| `ALIGNMENTADD <name>, CURVE, <radius>, <delta°>, LEFT\|RIGHT` | A circular curve that continues smoothly (tangent-continuous) from the end. |
| `ALIGNMENTADD <name>, CURVELEN, <radius>, <arc length>, LEFT\|RIGHT` | The same, given by arc length. |
| `CREATEALIGNMENTFROMOBJECTS` (Home ▸ Create Design ▸ Alignment ▸ Create Alignment from Objects) | Pick the first line, arc, polyline or feature line (the alignment starts at the end nearest the pick), pick the rest, press Enter, then Enter to accept the direction (an arrow on each picked object shows it) or `R` to reverse it. The **Create Alignment from Objects** dialog then asks for the name, style, layer, label set, criteria and the conversion options: **Add curves between tangents** (with a default radius) and **Erase existing entities** (both on by default). |
| `CREATEALIGNMENTFROMOBJECTS <name>[, START=<station>][, FILLET=<radius>][, REVERSE][, TOL=<gap>][, ERASE][, PICK=<x> <y>]` | The same from the command line, on the **selected** objects. A line becomes a tangent; an arc or a polyline's bulge segment becomes a true curve. `FILLET` rounds corners between tangents; where that radius would use more than 40 % of the shorter tangent, the corner gets the radius that uses 40 % (as Civil 3D does) and the smaller radius is reported. Gaps up to `TOL` (default 0.001, at most 1.0) are joined; larger gaps, overlapping or branching objects, vertical lines, tilted arcs, 3D polylines and other objects (splines, circles, text) are refused by name and nothing is created. Elevations are ignored. With `ERASE` one `UNDO` removes the alignment and brings the objects back. |
| `ALIGNMENTLIST [<name>]` | Reports the type, stations, length, start/end bearings, every tangent, curve and **clothoid spiral**, and any gap, kink or curvature mismatch at the alignment's continuity level. |
| `GETSTATIONOFFSET <alignment>, <x>, <y>` | Station, offset and bearing of a world point. Offsets are **positive to the right** facing the alignment's end. A point beyond an end reports the nearest end. `<alignment>, POINT, <number>` uses a survey point; `SURFACE=<surface>` adds the ground elevation there. With the alignment alone, each click (or typed X,Y) is reported until Esc. |
| `GETPOINTFROMSTATIONOFFSET <alignment>, <station>, <offset>` | X, Y and bearing of a station/offset. |
| `ALIGNMENTDELETE <name>` | Removes the alignment (undoable). |
| `EDITALIGNMENT [<name>]` | Opens the **Alignment Layout** table, docked below the drawing like Civil 3D's Panorama. It stays open while you work and follows undo, grips and edits. One row per tangent, curve or spiral: stations, length, radius, start radius and A (spirals), delta/deflection, bearing, direction, the **tangency constraint** (Fixed, Float, Free), the **parameter constraint** (how the entity is defined, such as "Radius, delta"), locks, continuity (C0/C1/C2), the **Criteria** the design check set requires (such as `R ≥ 120.00'`), and any failed check, which is marked with a warning icon. Only the values an entity is defined by can be edited; derived values are greyed. Edit a cell and the whole alignment re-solves; a refused edit changes nothing and says why. |
| **Properties panel (selected alignment)** | Select an alignment to see its metadata and calculated geometry. **Edit alignment geometry** opens the Alignment Layout table; **Station equations** opens an editor to add, edit or remove equations; **Run design check** reports findings when a design check set is assigned. These actions are also available through `EDITALIGNMENT`, `ALIGNMENTSTATION`, and `ALIGNMENTCHECK`. |
| `ALIGNMENTEDIT <name>, <entity#>, BEARING\|LENGTH\|RADIUS\|STARTRADIUS\|DELTA\|DIRECTION\|CONSTRAINT, <value>` | The same edit from the command line. A curve can also be sized by `DEGREE`, `TANGENTLENGTH`, `CHORD`, `EXTERNAL` or `MIDORDINATE` (keeping its delta), a Free curve fitted `THROUGH, <x>, <y>`, and a spiral entered by `A`; see [[Commands/alignmentedit]]. Spiral **RADIUS** / **STARTRADIUS** use **0** for a tangent (infinite) side. Bearing is degrees clockwise from north and can only be edited on a **Fixed** tangent. |
| `ALIGNMENTLOCK <name>, <entity#>, RADIUS\|LENGTH\|BEARING\|STATION, ON\|OFF` | A locked value refuses any edit that would change it. **STATION** keeps the entity's start where it is along the alignment: an edit, insert or delete that would move it is refused, naming every locked entity that would move. Changing the starting station only relabels and is allowed. |
| `ALIGNMENTINSERT <name>, <after entity#>, TANGENT, <length>` / `CURVE, <radius>, <delta°>, LEFT\|RIGHT` / `SPIRAL, <length>, <end radius>, LEFT\|RIGHT` (optional start radius) | Inserts a tangent, curve or clothoid spiral that continues smoothly; what follows moves with it. |
| `ALIGNMENTREMOVE <name>, <entity#>` | Removes an entity; a following floating entity re-attaches to the one before. A remaining gap is reported. |
| `REVERSEALIGNMENT <name>` | Reverses direction and stationing of a continuous alignment (twice gives back the original). Station equations are cleared. Station labels, design speeds and linked offset alignments follow, so each stays where it was on the ground. |
| `ALIGNMENTSTATION <name>, START, <station>[, CLEAR]` / `EQ, ADD, ...` | Starting station and station equations. |
| `ALIGNMENTCONTINUITY <name>, C0\|C1\|C2` / `LIST` | Sets which continuity level is checked at junctions (default **C1**). **LIST** reports warnings at that level. |
| `OFFSETALIGNMENT <parent>, R12, L12` | Creates real **offset alignments** (right/left of the parent, facing its end). They follow the parent when it is edited or moved. Refused where the offset would collapse a curve, at a kink in the parent, or when the parent contains a **spiral**. |
| `ALIGNMENTDETACH <name>` | Makes a linked offset independent so it can be edited. |
| `ALIGNMENTINTERSECT <a>, <b>` / `<a>, LINE, x1, y1, x2, y2` / `<a>, CIRCLE, cx, cy, r` | Every intersection with station and crossing angle; coincident tangents are reported as a range. |
| `ALIGNMENTSTYLE LIST` / `NEW` / `DELETE` / `ASSIGN` / `SHOW\|HIDE` / `COLOR` / `SET` / `CURRENT` / `MARKER` | Drawing-wide **display styles** for tangent, curve and spiral components (color, visibility), ticks, geometry markers (a shape, size and colour per geometry point code) and the direction arrow. Each alignment uses a style name (default **Standard**); new alignments use the **current** style. See [[Commands/alignmentstyle]]. |
| `ALIGNMENTLABELSET LIST` / `NEW` / `ASSIGN` / `MAJORINTERVAL` / `MINORINTERVAL` / `SHOW\|HIDE <set>, MAJOR\|MINOR\|EQUATIONS\|GEOMETRY\|SPEEDS` | Drawing-wide **label sets**. Each alignment uses a label set name (default **Standard**, with every item on). In the viewport, major stations get their station text and minor stations a tick. **GEOMETRY** labels the geometry points (`BP: 5+00.00`, `PC`, `Mid`, `PT`, `PI`, `TS`, `SC`, `EP` and so on) on a leader to the left of travel. **SPEEDS** labels each design speed (`STA 5+00.00 DESIGN SPEED = 40 mi/h`, km/h in a metric drawing) on a leader to the right. Labels are drawing text, so ZOOM EXTENTS takes them in. **STYLE** gives an item its label style. `GEOMETRY, <set>, CODES, <codes>` limits the geometry point item to some codes, and `GEOMETRY, <set>, ADD, <label style>, <codes>` adds a further geometry point item in another style (for example BP and EP in one style, PIs in another). **PROFILE** and **SUPERELEVATION** are kept as placeholders and label nothing until those features exist. A new label set in a metric drawing labels every 20 m (minor 4 m). |
| `ALIGNMENTLABELSTYLE LIST` / `NEW` / `DELETE` / `SET <style>, HEIGHT\|COLOR\|TEXTSTYLE\|PRECISION\|PREFIX\|SUFFIX\|ORIENTATION, <value>` | Drawing-wide **label styles**: the text style (font), plotted height, colour, decimals, prefix and suffix, and orientation (along the alignment or level on the screen) labels are written in. **Standard** is 0.1", the Standard text style, in the alignment layer's colour. See [[Commands/alignmentlabelstyle]]. |
| `ALIGNMENTLABEL <name>, SEGMENTS\|SEGMENT, <n>\|CLEAR` | Segment labels: every segment, one segment, or none. Once a table lists them they show their tags (`L1`, `C1`, `S1`). See [[Commands/alignmentlabel]]. |
| `ALIGNMENTTABLE <name>, LINE\|CURVE\|SPIRAL\|SEGMENT\|EQUATIONS[, STATIC\|DYNAMIC][, SPLIT=<rows>][, STYLE=<name>]` (Annotate ▸ Add Tables) | A drawing table of the labelled segments or the station equations, in a table style, split into parts side by side if asked. See [[Commands/alignmenttable]]. |
| `STATIONFORMAT [DELIMITER=][, DIGITS=][, DECIMALS=][, PREFIX=][, SUFFIX=] \| DEFAULT` | How the drawing writes stations everywhere: labels, reports, tables, Properties and the command line. |
| `ALIGNMENTMETA <alignment>, SET, <name>, <value> \| REMOVE, <name> \| LIST` | Your own named values on an alignment (project number, designer, …), saved with it and shown by `ALIGNMENTLIST`. |
| Design check marker | An alignment that fails its design check shows an amber warning triangle with "!" at the middle of each failing entity, as Civil 3D does. |

## Selecting, editing and saving

- Click an alignment, window-select it, or choose it in the Prospector tree (**Alignments**). The
  Properties panel shows its name, type, stations, length, start/end coordinates and bearings, and
  entity, curve and station-equation counts; its layer can be changed under General. `LIST` and `ERASE` work;
  `UNDO` restores it.
- Selecting one alignment opens the **Alignment: *name*** ribbon tab, as in Civil 3D: Add Labels, Add Tables,
  Properties, Isolate Objects, Inquiry, Geometry Editor (the Alignment Layout Tools), Grid View (the layout table),
  Reverse Direction and Design Check. Superelevation, Sight Distance and the Launch Pad tools are shown greyed; they
  belong to later work.
- **Station, offset and bearing at the cursor.** While you pick a point near an alignment (or drag one of its grips),
  the dynamic input beside the cursor and the status bar show `<name>  STA  OFF  BRG` — the same values as
  `GETSTATIONOFFSET` at that point. See [[Drafting Aids]].
- Object snaps work on the exact geometry: **Endpoint** snaps to the beginning, end, PC, PT, PI and
  spiral junctions (TS, SC, CS, ST, SS), **Midpoint** to the middle of each tangent and curve,
  **Center** to a curve's centre, **Quadrant** on cardinal tangents and spirals (not on circular
  curve segments), **Nearest** to the closest point on the true curve, **Intersection** where an
  alignment meets another alignment or a line or arc, and **Station** when you type
  `STATION 12+45.32` at a point prompt (or enable Station OSNAP after a station value is latched).
- **Grips.** Select an alignment to see grips like Civil 3D's. Each drag goes through the same rules as the
  Alignment Layout table, so a locked value does not move, and Esc cancels a drag.
  - **Triangle at a PI** (a corner, or where the tangents meet over a curve): moves the PI. Both tangents turn to it;
    a curve between them keeps its radius and stays tangent. Dashed lines show each curve's tangents to its PI.
  - **Circles at a curve's start (PC) and end (PT):** slide along the tangent; the radius changes so the curve
    stays tangent. On a curve that follows the one before it, the end changes the curve's length.
  - **Circle at a curve's middle:** the curve passes through the point (its radius changes, its tangents stay).
  - **Circle at a curve's centre:** moves the centre along the line from the PI; the radius follows.
  - **Square at a tangent's middle:** moves the tangent sideways, keeping its bearing; corners slide along the
    tangents next to it and curves re-fit.
  - **Squares at the ends:** the start moves the whole alignment; the end of a tangent sets its length (and bearing,
    if Fixed). Spirals have grips at the end (length) and middle (end radius).
  - While you drag, the dynamic input beside the cursor and the status bar show the cursor's station, offset and
    bearing on the alignment as it was when you picked the grip.
- **MOVE, COPY, ROTATE, SCALE, MIRROR, ERASE** work on alignments (rotation and mirroring in plan). A copy is a new
  independent alignment named `<name> (2)`.
- **Constraints.** A new tangent or curve is *Float (prev)*: it stays tangent to what precedes it. *Fixed* keeps its
  own values. *Free* is a curve that re-fits between two tangents.
- Alignments are saved with the drawing as exact numbers: geometry, station equations, type, style, label set,
  design criteria, constraints, locks, labels and links survive save and reopen unchanged.
- A saved DWG also contains ordinary AutoCAD lines and arcs, and one polyline per **spiral** (within 0.001 drawing
  units of the true curve), on the alignment's layer, so AutoCAD and other software draw it. They carry the
  alignment's name. If the drawing is saved again by AutoCAD, GoSurvey's exact data is lost; on opening it GoSurvey
  rebuilds each alignment from those named lines and arcs (as Create Alignment from Objects would), with its name,
  layer and starting station. Spirals then come back as short tangents, and the command line says so.
- **Civil 3D drawings.** Opening a Civil 3D DWG brings in its alignments as editable GoSurvey alignments when they are
  built from fixed tangents with free curves and free spiral-curve-spiral groups between them, which is what Civil 3D's
  Tangent-Tangent (With curves) and Create Alignment from Objects make. The name, layer, starting station and station
  equations come across, and the curves and spirals keep their radii and lengths. Alignments that use other
  sub-entity kinds (fixed, floating or free-standing curves and spirals, for example) are named in the command line
  and not imported. Civil 3D styles, label sets and labels are not read; the alignment gets the Standard ones, and the command line lists what was not read. Civil 3D's spiral type is not read either: spirals come in as clothoids, and the command line says so.
- **Display.** Curves and spirals are drawn smooth at every zoom; an alignment on a layer that is off, frozen, or frozen in a layout viewport is not drawn, and alignments plot in PDF layout viewports.

## Design criteria

- A **check set** is a named list of limits kept in the drawing: a minimum curve radius for each design speed, a minimum tangent length, and the minimum and maximum spiral A and length. Make one with `ALIGNMENTCHECKSET NEW`, and enter its values with `ALIGNMENTCHECKSET SET`.
- Apply a set with `ALIGNMENTCRITERIA <alignment>, <set>`. Set the design speed from a station with `ALIGNMENTSPEED`. The speed that applies to a curve is the highest one set anywhere across it.
- `ALIGNMENTCHECK <alignment>` lists what fails. The same findings appear in `ALIGNMENTREPORT`. A failure is reported; it does not stop the alignment being saved or used.
- Road sets apply to centreline, offset and curb-return alignments. Rail sets apply only to rail alignments. Miscellaneous alignments take no criteria.
- GoSurvey does not ship a regional standard. The numbers are the ones you enter.
- A set can also limit the deflection at a corner between two tangents that has no curve (`MAXDEFLECTION`), and can be saved to or loaded from a criteria file (`ALIGNMENTCHECKSET SAVE` / `LOAD`).
- **Superelevation** (`SUPERELEVATION`, a maximum rate such as 0.06 for 6 %, and `FRICTION`, the side friction factor, default 0): each circular curve needs e = V² / (gR) − f, with V the design speed in mph (the highest across the curve) and g = 32.174 ft/s². A curve whose required rate is above the maximum is reported. Off when the maximum is 0.
- **Sight distance** (`SIGHT`, the minimum in feet, and `CLEARANCE`, the lateral distance in feet from the inside lane centreline to an obstruction): a circular curve counts the sight distance 2R·acos(1 − m / R), capped at the curve's own length, so sight beyond the curve is not counted. Off unless both values are above 0.
- The report states the maximum rate, the friction, the clearance and the minimum used, or says why a check is off.
- Not yet built: a superelevation runoff (the spiral transition) or a check of a compound spiral's length, and the ribbon's Superelevation and Sight Distance buttons, which are still disabled.

## View frames

- `CREATEVIEWFRAMES <alignment>, <start station>, <end station>, <sheet>, <scale or AUTO>, <overlap>[, CENTRED|LEFT|RIGHT]` lays plan frames (AUTO picks the best-fit named scale for the alignment on one sheet) along an alignment. The Output tab's Plan Production group runs it from a dialog.
- The sheet is one of the Page Setup paper sizes, such as ARCH D; the scale is one of the drawing's named scales, such as `1" = 50'`. The longer side of the sheet runs along the alignment.
- Each frame is `VF-1`, `VF-2`, ... Consecutive frames overlap by the overlap you set. The last frame keeps its full length past the end station.
- Placement is CENTRED (the default), LEFT or RIGHT. It sets where the alignment sits across each frame.
- Frames follow the alignment. Editing its geometry rebuilds the frames, and deleting the alignment deletes its frame groups. Each step is one undo.
- Frame groups are saved with the drawing and rebuilt when it reopens.
- `CREATESHEETS <alignment>[, <frames>]` makes one paper layout per frame, in this drawing. The Output tab's Plan Production group runs it from a dialog.
- Each sheet is built on the **Generic 24in x 36in Title Block.dwg** from the AutoCAD Template folder of the Civil 3D install (`%LOCALAPPDATA%\Autodesk\C3D 2026\enu\Template\AutoCAD Template`). Its border and lines are copied onto the sheet.
- The sheet's title block cells are filled from the frame: alignment name, sheet (frame name), scale, sheet size, date, and the station range (`STA`).
- A north arrow sits above the right-hand column and turns with the view, so it points north on the sheet.
- Each sheet has one locked paper viewport, inside a 0.5 in margin inside the border. The viewport is centred on its frame, at the frame's scale, and turned so the alignment runs left to right across the sheet.
- The sheet is named after its frame (`VF-1`, `VF-2`, ...); a name already in use gets ` (2)`, ` (3)` and so on.
- The frames are resized to the usable area inside the margin (29.75 x 19.5 in for the Generic block), at the same scale, when the sheets are made. The group then records ARCH D and has the new frames, so the frame count can change (1800 ft frames become 1487.5 ft frames). This is part of the same undo step. The command refuses an alignment with more than one frame group, an alignment with no frames, a frame name it cannot find, a title block it cannot find or read, and a title block with no border. Frames are chosen with `ALL` (the default) or names separated by spaces, such as `VF-1 VF-3`.
- One undo removes all the sheets one command made. Sheets are not updated when the frames change later; create them again.

## Sample lines and section sheets

- `CREATESAMPLELINES <alignment>, <start station>, <end station>, <interval>, <left swath>, <right swath>[, <surface>]` places one sample line at each interval station from the start to the end station. Each line is perpendicular to the alignment, runs out to the left and right swath widths you give, and is named by its station (for example `0+50`). The Home tab's Profile & Section Views group runs it from a dialog.
- Give a TIN surface name to sample each line's section from that surface. Without one, the lines have no sections. A section records the ground along the swath at the points where the swath crosses a triangle edge or vertex of the surface, and at its ends where the surface covers them. A point the surface does not cover is left out, and a line the surface does not cover at all is reported as "no data".
- Sample lines are saved with the drawing. They do not change when the alignment is edited, and deleting the alignment deletes its sample lines. One undo removes every line one command made.
- `CREATESECTIONSHEETS <alignment>, <sample lines>, <sections per sheet>, <axis elevation>` makes ARCH D paper layouts named `SEC-1`, `SEC-2`, ... on the same Generic 24in x 36in title block as the view-frame sheets. `<sample lines>` is `ALL` or line names separated by spaces. Sections go on the sheets from left to right in station order, `<sections per sheet>` (1 to 10) to a sheet, each drawn about the axis elevation you give. The Output tab's Plan Production group runs it from a dialog.
- All the sections on one sheet share one horizontal scale and one vertical scale: the finest of 1, 2, 5, 10, 20, 50, 100 ... feet per inch at which every section fits. The scales are printed on the sheet as text, for example `Horizontal 1" = 20'`. Each section has its station under it and a "no data" label when the surface gave no ground.
- The dialogs start at a 50 ft interval, 50 ft swaths on each side, 4 sections per sheet, and an axis elevation at the lowest ground, rounded down to 10 ft. Change any of them before you press OK; the typed commands take every value.
- Not built yet: the title-block fields on section sheets are not filled in, and Civil 3D's section-view styles are not reproduced.

## Design profiles (vertical)

A design profile is the vertical shape of an alignment: grades between points, and parabolic vertical curves at the points. It belongs to one alignment and is saved with the drawing. The alignment itself stays flat; its 3D design path is the plan line with the profile's elevation as height.

- `CREATEDESIGNPROFILE <alignment>, <profile name>` makes an empty profile. Names are unique in the drawing.
- `PROFILEPVI <profile>, <station>, <elevation>[, <curve length>]` adds a vertical point (PVI) at a station, or changes the point already there. A curve is a symmetric parabola of the curve length, centred on the point. Leave the curve length out for a sharp corner.
- The first and last points cannot have a curve, and two curves on one tangent cannot overlap. A change that breaks these rules is refused, with the reason, and nothing changes.
- `PROFILEDELPVI <profile>, <station>` removes a point. `PROFILEQUERY <profile>, <station>` reports the elevation, the grade and the 3D design point. `PROFILELIST` lists the profiles. `PROFILEDELETE <profile>` deletes one.
- Deleting an alignment keeps its profiles. They show as `alignment missing` in `PROFILELIST`, and queries and point changes on them are refused until you delete them with `PROFILEDELETE`.
- Each change is one undo step. The surface-sampled profile (`CREATEPROFILEFROMSURFACE`) and `QUICKPROFILE` are separate and unchanged.

## Limits so far

- Geometry is built from typed commands, the Alignment Layout Tools (Tangent-Tangent), the layout table, grips or
  selected objects; Civil 3D's other sub-entity layout tools are not built.
- No widening yet.
- Offsets are not built at a corner where the parent changes direction without a curve, and not when the parent has spirals.

See also [[Command Reference]], [[Object Snaps]] and [[Properties]].
