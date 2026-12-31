# Release notes

These notes are shown **to users inside GoSurvey**, in the update dialog, before they accept an
update. Write them for surveyors, not for developers.

- Say what changed **in the program**, in the words a user would use: commands, drawings, points,
  surfaces, plotting.
- Leave out anything a user cannot see: refactors, build changes, CI, test counts, requirement
  and task numbers, file and function names, compiler behaviour.
- One line per change. If a change needs a paragraph to explain, it probably needs a shorter one.
- Keep the newest version at the top.
- Group the changes under `### ` topic headings, using the topics in `AREAS` in
  `.github/scripts/beta_release_notes.py`, and start each line with a short bold name for what
  changed: `- **Point tables:** Civil 3D point tables now import as editable tables.` Use the same
  form in `resources/whats-new.md`.

The heading must be the plain three-part version (`## 0.5.0`). Every beta in that cycle shows the
same section, because a beta is a preview of that release. A version with no section here shows a
short fallback message instead — which is a missed opportunity, not a failure.

Older release sections below are historical; format names in them describe the builds of that
time. Current GoSurvey drawings use DWG.

---

## 0.9.8

### Files, import and export

- **Native Civil 3D export:** Save survey points, built TIN surfaces, alignments and siteless feature lines as editable Civil 3D objects in AutoCAD 2018 DWG files.
- **DWG save warnings:** See which Civil 3D objects a save or export would lose, and cancel to keep the original file.
- **DWG transparency:** Object and layer transparency now match AutoCAD.
- **AutoCAD 2004 DWG:** Drawings saved in the 2004 DWG format now open in AutoCAD.
- **File picker:** Reach your Home folder, File Explorer Quick Access folders and This PC drives from the sidebar. The picker remembers the last folder used for each action.

### Survey and points

- **Field Review:** Scan findings on the left and review details and suggested fixes on the right. The docked Properties panel hides when Field Review opens to give the drawing more room.
- **Practice files:** The installer includes two Field to Finish CSVs for building a drawing and practicing Field Review.

### Interface and performance

- **Dialog spacing:** Rows in affected Settings and manager lists no longer overlap when first shown.

## 0.9.0

### Survey and points

- **Field to Finish:** Survey codes now draw linework, buildings, arcs, trees, utility structures and pipes as points come in, and the drawing updates when the points or codes change.
- **Code libraries:** Build a code library from presets or a spreadsheet template, import Carlson and Civil 3D code libraries, and rebuild a survey to a different client's standard.
- **Field Review:** Check a survey for rod-height jumps, unknown codes, crossing breaklines, duplicate points and surface spikes, and fix many of them with one click.
- **Live tables and legends:** Place structure tables, tree tables and a drawing legend that follow the survey points.
- **Field photos and replay:** Link field photos to survey points, and replay the day's shots in order with the crew's trail.
- **Raw data:** RW5 observations are kept, so correcting a rod or instrument height recomputes the affected shots.
- **Least squares:** Networks use every check measurement, can be adjusted without starting coordinates when the measurements allow it, and are easier to review in the LSA Editor.
- **Surveyor Calculator:** Press Ctrl+8 for an algebraic or RPN calculator that can pick values from the drawing, or use CAL inside a command.
- **Measurement entry:** Type lengths as decimals, fractions or feet and inches.
- **Civil 3D point tables:** Point tables from DWG open as linked tables, and ADDPOINTTABLE makes new ones.
- **Accuracy:** Coordinates, distances and angles keep more precision through commands and files, and many survey, area and volume calculations were corrected.

### Surfaces and grading

- **Grading Optimization:** Balance cut and fill or reach a target volume, with slope rules, locks, and drainage routed to your drains.
- **Surface tools:** Place labels, legends, volumes, visibility and quick profiles from the ribbon, and settle breakline crossings from a list.
- **Automatic spot elevations:** Label peaks, low points and grade breaks, and refresh them when the surface rebuilds.
- **Coverage map:** See where a surface has too few shots, and export the poor areas as boundaries.
- **Volume units:** Surface Properties shows cut and fill in cubic yards for drawings in feet or inches.

### Drafting and editing

- **ZOOM:** ZOOM or Z now offers Extents, All, Previous, Window, Center, Scale and Object.
- **Selecting and moving around:** Panning, zooming and selecting are smoother, and you can select with a lasso.
- **Grip editing:** Dragging arc and polyline grips keeps neighboring curves in shape.
- **Tracking and snaps:** Object snap tracking, polar tracking and center snaps are more dependable, and their options are on the status bar's right-click menus.

### 3D modeling

- **Point clouds:** Clip, classify, clean up and thin scans without changing the scan file.
- **Surfaces from scans:** Find the ground in a scan, and make surfaces and survey points from it.
- **Objects from scans:** Turn scanned pipes, flanges, steel, tanks, flat faces, curbs, poles, trees and signs into drawing objects or reports. Steel can be matched to American or European sizes.
- **Checking scans:** Compare a scan with the design, find clashes, and fit a scan to control points or another scan.
- **Pipe fittings:** Place standard elbows, tees, reducers, caps, nozzles and olets, or have PIPERUN add elbows and tees as you draw.
- **Fillet and chamfer:** FILLET and CHAMFER handle more solid corners, slanted ends and upright polylines.
- **Sweeps and solids:** SWEEP follows curved paths more accurately, and CONE and PYRAMID accept a plain number at each prompt.

### Files, import and export

- **Projects:** Each project has a Home page for its drawings, survey points and files, and one form creates a new project.
- **Turnovers and sharing:** Make a turnover package to send a client, or share a whole project as one file.
- **DXF:** Hatches, colors, transparency, layer settings, table styles and sheet dimensions carry over more accurately, and coordinates keep full precision.
- **DWG and LandXML:** Arcs, tilted objects and block positions are kept more accurately, and AutoCAD's AUDIT reports fewer errors.

### Sheets and plotting

- **Sheets:** Sheet dimensions, text and hatches display and plot more accurately, and sheet objects can be edited in Properties.
- **Fractions:** Architectural dimensions show reduced, stacked fractions.
- **Project drawings:** Point styles and labels are kept, and plotted labels show their borders and leaders.

### Interface and performance

- **New look:** New icons, a labeled ribbon, and clearer dialogs, Properties, status bar and command line.
- **PDF viewer:** The viewer now matches the main window. Revision compare catches changed text, and the scale check runs again when you change the scale.
- **What's New:** Changes are grouped by version and topic.

## 0.8.84

### Drafting and editing

- **ORTHO:** ORTHO now follows the screen-aware UCS axes in orbited views, and drafting guides no longer obscure the line from its start point to the cursor.
- **Dynamic input:** Tab-locked dynamic input now remains available through viewport refreshes while the shortcut menu is opening or being dismissed.

### 3D modeling

- **Solid placement:** Typed Z coordinates now use the absolute elevation in level frames and the UCS Z in tilted frames, and solid and pipe commands correctly place points in a tilted UCS.
- **Hollow solids:** REVOLVE can create hollow solids from straight-edged profiles, and SUBTRACT supports coaxial stepped bores and socket cuts in cylindrical, stepped, or tapered flanges.
- **Solid picking:** In 2D Wireframe, picks now favor the object nearest the cursor; during SUBTRACT, picking skips the source solids so you can select cutters or start a selection window.
- **Center snaps:** Center object snaps can now find circular and elliptical solid rims, including through the Shift+right-click Center override.

### Interface and performance

- **Refreshed look:** The Start workspace and Settings have been refreshed with drawing cards, previews, project actions, more preferences, and a model background color setting; the window chrome and crosshair have also been refined.

## 0.8.66

- Lines and polylines are now exactly the length you type, and clicked or snapped points stay exactly where you put them. Previously a typed distance such as 7.699 could be drawn as 7.6988.
- Typed bearings are exact, and DIST, INVERSE and ID report exact distances and coordinates.
- DXF export no longer rounds line endpoints.
- Drawings with many fittings stay responsive. Placing, moving and hovering over fittings no longer slows down as more are added.

## 0.8.64

- Import supported Civil 3D alignments from DWG, edit their geometry and station equations, and assign design criteria. GoSurvey reports unsupported alignment content.
- Recognize printed coordinates in scanned PDF regions, then review and correct the results before adding geometry.
- DWG import places tilted lightweight polylines at the correct coordinates, and exported drawings reopen at the saved view.
- Text editing adds text style controls, improved MTEXT lists, and typing options. Civil 3D survey point labels retain their styles and visibility and can be repositioned with grips.
- Civil 3D DWG imports retain supported TIN triangles and surface names, and LandXML imports retain visible faces. Surface hover information is clearer.
- Cursor prompts and the command line show steps, options, defaults, and typed values more consistently. Drawing tabs and editor panel spacing have also been updated.
- PDF plots clip text to viewport boundaries, handle custom borders and viewports that are turned off more accurately, and report output failures.
- Use grips to stretch joined objects, add or remove polyline vertices, and move straight segments. Manage annotative scales in a dedicated window and select SHX text more accurately.
- Press F11 or use the status bar to toggle object snap tracking and align the cursor from temporary tracking points while entering a point.
- The fitting library adds 124 ASME B16.5 Class 150 flanges across six flange types and nominal sizes from 0.5 to 24 inches.
- DWG round trips preserve more drawing settings and supported native tables. GoSurvey warns about known data loss before overwriting a drawing, and DXF export handles point attributes, true colors, and hatch boundaries more accurately.

## 0.8.53

- The Start page and What's New page now display correctly at larger Windows text sizes.
- Command suggestions have a solid theme-matched background, and geolocation tools use clearer icons that update with the selected map.
- Ribbon buttons are larger and easier to select.

## 0.8.45

- RECT now lets you enter a rectangle’s length and width at the cursor, with the preview matching the typed dimensions and sides aligned to the UCS for a Z-rotated UCS.
- BLOCKREDEF now rejects replacement block content that contains direct or indirect circular references.
- BSAVEAS now saves the live geometry from the block editor into the new block definition.
- BSAVEAS now keeps the new definition and its saved state when you discard edits after switching blocks in BEDIT.
- PURGE and -PURGE now refuse to remove block definitions while BEDIT is open and check references on every paper layout before removing a definition.
- Dimension arrowheads now retain their resolved size on short linear, aligned, and angular dimensions, moving outside extension lines when they do not fit inside.
- BEDITADD now preserves visibility states for lines added during an active block-edit session and for lines added to existing definitions.
- Paper-space solid fills and PDF output now honor entity and ByLayer colors and transparency.
- BLOCK now treats an omitted or blank mode as CONVERT and rejects modes other than CONVERT, DELETE, or RETAIN before changing the drawing.
- BCLOSE now recognizes metadata changes as unsaved block edits and prompts you to save, discard, or cancel before closing.
- BLOCKRENAME now updates references to the renamed definition in model space, paper layouts, nested blocks, styles, and active BEDIT sessions.
- Edit TEXT and MTEXT directly in the drawing, with a formatting toolbar and ruler for MTEXT.
- HATCH previews the area and pattern under the cursor before you click, and ignores hidden objects when finding boundaries.
- Keep the Layer Properties Manager open while you draw and dock it to the window edge.

## 0.8.39

- Blocks now show and plot their text, attributes, arcs and ellipses in the model, through viewports and on sheets, and keep attribute placement and heights through DWG.
- The whole program is more compact on low-resolution screens: a larger drawing area, a ribbon you can minimize (Ctrl+F1), and dialogs that fit the screen.
- MOVE, COPY, ROTATE, SCALE, MIRROR, ARRAY and STRETCH now work consistently across more object types, with previews that match the result; objects that cannot be changed are named with a reason.
- Text, MTEXT, multileaders, tables, hatches and dimensions can be tilted out of plan and keep their own plane; tilted MTEXT and dimensions have grips.
- Mirrored text, multileader labels and tables stay readable, as in AutoCAD.
- DIMLINEAR has a Rotated option, PDF underlays can be mirrored, and point clouds can be moved, rotated, scaled, copied and arrayed.
- Picking, window selection, object snaps and ZOOM EXTENTS follow the drawn shape of arcs, ellipses, splines and bulges more accurately, in model and paper space.
- Sheet viewports display model annotations, and plots include table grids, fills, borders and multileaders.
- PDF underlays keep their source, page, placement and display settings in DWG, and annotative text scales correctly in DWG.
- BTESTBLOCK previews a block while you edit it, and block commands can be undone.
- GoSurvey refuses drawing saves and file operations during BEDIT until you run BCLOSE, so a block edit cannot overwrite your drawing.
- PASTEBLOCK brings in nested blocks and resolves name collisions, and block and modify commands reject malformed numbers.
- Renaming a layer updates objects in the model, blocks and sheets, and MTEXT frames in blocks keep their shape at large coordinates.

## 0.8.13

- GoSurvey now autosaves open drawings and offers to recover them in a Drawing Recovery dialog after a crash.
- New TEXT and MTEXT is annotative by default, and MTEXT rotation, grips, scaling and height now behave consistently.
- Dimensions share one annotation scaling model and can override their own text and arrow sizes.
- Rotations and dimension measurements stay exact at large survey coordinates.
- Fixed UI freezes and large memory spikes while drafting.
- Hatch slider controls commit drags correctly, no longer overlap, and translucent solid fills draw in the right order.

## 0.8.9

- Editor interaction improvements include clearer TRIM previews, object-snapped PIPERUN input, more accurate text selection and editing, ORTHO-aware previews, and patterned hatch display.
- GoSurvey now opens to the Start page without an empty drawing, prevents typed commands there, and shows more object details in Properties.
- Undo and drawing tabs now retain additional drawing settings and content, including current layer and colour, text and alignment styles, saved page setups, named UCS and views, and point numbering.
- Fixed viewport-pick handling for HATCH and EXTRACTCENTERLINE so picks are processed and the command session ends on completion.
- Hatch tools, PDF dimensions, layer properties, viewport picking and visual styles, and editor input behavior have been improved.
- F1 help now uses the control under your cursor when available, and the manual adds searchable pages for all registered commands.

## 0.8.0

- The first click in Qt ZOOM WINDOW now starts the selection box, and the second completes the zoom area.
- With OSNAP enabled, Qt ZOOM WINDOW keeps both corners at the cursor positions instead of snapping them to nearby geometry.
- Crash reports with multibyte text are now truncated at a valid UTF-8 character boundary before upload.
- Traverse files now retain side-shot and network-direction inputs when saved and loaded, and malformed observations return an error without changing the existing traverse or weights.
- Valid paper-space viewports that span nearly an entire layout sheet are now preserved when saving and reopening DWG files.
- The Qt drawing workspace now has rounded ribbon tabs and more distinct, beveled edges around the ribbon and dock panels in both Light and Dark appearances.
- LEADER, MLEADER, SPLINE, POINT, PEDIT, MEASURE, DIVIDE, AREA, and LIST are available as typed commands in model space and on paper layouts.
- DWG files written as R2010 or R2018 can now be opened in AutoCAD.
- The Qt Toolspace now separates Project, Prospector, and Settings into tabs, with project actions and drawing-level style tables in their respective tabs.
- The Home ribbon no longer shows the unimplemented Panorama, Reference Manager, Component Editor, Set Working Folder, and Project Explorer buttons.
- PDF plots now use entity lineweights, including ByLayer values, and render dashed linetypes across connected entity segments.
- Paper-space splines, dimensions, points, and raster images are now written to DWG as native objects on their layouts.
- Drafting interactions now support additive click and box selection, live text and PDF transforms, and magnetic snaps; zoom ratios and presets are separate per drawing and persist in DWG and DXF, with improved PDF attachment controls and drawing tabs.
- DIMALIGNED and DIMLINEAR now use the active dimension style, and DWG import brings in dimension, multileader, and Civil surface style tables for listing in Toolspace Settings.
- Help pages now explain the Modify Text, Dimension, Multileader, and Table Style windows.
- PDF plots now apply Page Setup offsets, centering, fit-to-paper scaling, and plot ratio settings.
- Choose a default template for new standalone drawings in Options → Files, or use the bundled template; new drawings open without the former template chooser.
- Qt interaction and precision improvements refine grip snapping, TRIM previews, selection highlights, and status-bar scale controls; model-space scale presets do not change the viewport zoom.
- Copy and paste selected survey points, with options to resolve point-number conflicts and address coordinate-system mismatches between drawings.
- Manage grading presets and groups, create and copy grading results, and edit feature-line elevations and grades in a table.
- Windows can open a DWG in an existing GoSurvey editor, while DWG import and export better preserve saved views, annotation scales, multileader contexts, and legacy leader callouts.
- Paper-space tools now include viewport controls and clipping, layout duplication, named viewport scales, and current-layout PDF preview and export with CTB/STB support.
- The Qt editor and related panels have clearer visual states, input focus, command history, search feedback, and PDF workflow guidance in dark and light themes.
- Create and edit alignments with transition spirals, stationing, grips, and continuity reporting, and save alignment data to GS and DWG drawings.
- Removed the Parcel, Intersections, Assembly, Pond, Underground Storage, and Channel placeholders from the Create Design ribbon.
- Import LandXML 1.2 survey points, TIN surfaces, and feature lines into a drawing, with unit conversion when units are known and reporting for unsupported items.
- The model-space status bar now controls annotation scale; changing it resizes annotative objects without moving or zooming the view.
- In model space, annotative objects now size to the annotation scale without moving the view; survey points, markers, and labels are annotative by default.
- New text now inherits the Annotative setting of its text style and follows the model-space annotation scale when that setting is enabled.
- The showcase now includes a triangulated mountainous surface and solid 3D primitive examples, and Properties shows geometry details for additional object types.
- Surface ribbon controls now provide access to analysis, terrain display, editing, saved surface profiles and views, and data shortcuts.
- DXF export preserves the active layout, and importing a DXF restores its active layout when available or activates Model space otherwise.
- Create view frames along an alignment using a page setup, named scale, and centered, left, or right placement; frame groups update with alignment edits and are saved with the drawing.
- Create ARCH D paper layouts from view frames, with a title block, filled-in frame details, a north arrow, and a locked viewport oriented to the alignment.
- Create sample lines at chosen alignment stations and sample sections from a TIN surface, then generate paper-space section sheets from those sections.
- The installer now includes an expanded third-party license notice and license files, and excludes the Qt test library from installed files.
- Cut now works from the ribbon, context menu, Ctrl+X, or the CUT command; one Undo restores cut objects, and unsupported selections are refused without erasing them.
- Create and manage vertical design profiles along alignments with commands for profile points, elevation and grade queries, listing, and deletion; profiles save with the drawing.
- The Paste Special menu now offers Paste Block References and Paste at Original Coordinates; it provides access to existing paste commands rather than adding new paste behavior.
- Alignment criteria now calculate superelevation and sight distance on circular curves and report findings in alignment criteria, lists, reports, and drawing markers.
- Saving or using Save As is now refused during BEDIT, with a message directing you to run BCLOSE first; BSAVE and BSAVEAS remain available.
- The startup screen now shows an update-checking phase, and the initial update offer appears after the main window has been open for one second and the check is complete.

---

## 0.7.8

**Updating GoSurvey**
- Fixed the Start Menu still opening an old version after an update. The installer and install command now ask Windows for permission to remove an older Program Files copy, keep your settings, and stop with a clear message if it can't be removed.

---

## 0.7.7

**Updating GoSurvey**
- When moving an older Program Files installation to your user profile, GoSurvey now recognizes and removes the old version so the Start Menu opens the updated copy.
- The install command and installer skip reinstalling GoSurvey when the same or a newer version is already installed.

---

## 0.7.6

**Paper-space viewport state**
- Paper-space viewports now keep their camera, UCS, layer color overrides, and independent annotation
  scale when you save and reopen R2018 DWG or DXF drawings. Set a viewport's scale independently
  from zoom; new viewports start with the drawing's current annotation scale.

**Installer**
- The PowerShell install command now recognizes published stable releases and continues with setup.

---

## 0.7.5

**Moving GoSurvey to your user profile**
- GoSurvey now installs under `%LOCALAPPDATA%\Programs\GoSurvey`. Updating from Program Files moves
  the old copy after one Windows approval and keeps your settings and user data. Future updates use
  the per-user install and do not need elevation.

## 0.7.4

**Traverse Editor: unit scaling, ground-to-grid, curvature and refraction, and a new LSA
adjuster — new**
- The Traverse Editor now always shows and works in your drawing's own linear unit (feet or
  meters, set in Drawing Settings) — every distance field, standard-error entry, and report is
  labeled with that unit, so there's no more guessing which unit a number is in.
- New "Apply scale factor" option reduces field-measured ground distances to grid before they
  drive coordinates, closure, and the adjustment — using the projection already set on your
  drawing (e.g. MGA56/GDA2020). Choose **Combined** (grid × sea-level factor) or **Grid only**.
  Off by default; your existing traverses are unaffected until you turn it on.
- Traverse elevations now allow for earth curvature and refraction: the editor applies the
  standard combined curvature-and-refraction correction to each leg's elevation difference —
  worth about 7 cm on a 1 km leg, so long sights no longer drift the way plain trigonometry left
  them. The "Curv + Refr" option is on by default, with the refraction coefficient (Refr k)
  beside it (0.14 suits average conditions; the editor warns if k is set outside its typical
  −2 to +2 range). Legs with no vertical angle are unchanged, and turning the option off restores
  the previous plain-trigonometry elevations.
- The Traverse Editor has a new least-squares adjustment (LSA) engine and editor: a standalone
  window with syntax highlighting, line numbers, inline error messages, and a plan-view preview
  with error ellipses. Importing more than one raw-data file now merges them into one continuous
  traverse instead of replacing what you already imported. Real Trimble Access JobXML files are
  now read correctly, and open (non-closed-loop) traverses can be adjusted too, not just closed
  loops. Project-wide adjustment settings (instrument standard errors, centering error, 2D/3D,
  convergence) now live in one Project Settings dialog and are saved with the traverse. The
  adjustment report opens with a summary of the files and settings used, and exports to .txt,
  .pdf, or .rtf.

**Point cloud file formats — new**
- GoSurvey can now import and export laser-scan point clouds in **E57**, **LAS**, **LAZ**,
  **PTS**, and **PTX**, all through the Point Cloud ribbon's **Attach** command.
- LAS and LAZ support every point format the format defines (0 through 10), including the
  GPS-time and extended-classification formats modern scanners and government lidar deliverables
  (e.g. USGS) commonly use — not just the older, simpler ones.
- **Confirmed working against real-world files: E57 and LAS/LAZ.** PTS and PTX are implemented
  and tested against hand-built sample files, but we don't yet have real-world PTS/PTX files to
  confirm against — if you hit an issue importing one, please send us the file.

- Fixed a second case of the command line running a different command than what was typed.
- GoSurvey no longer asks you to sign in. Anonymous install and open pings run in the background
  and never block the app, including when you are offline.

## 0.7.3

- The Pipe Network ribbon button now starts a pipe run directly.
- Feature Line ribbon buttons now start the Feature Line command.
- Removed ribbon buttons for features that weren't implemented yet (Parcel, Assembly,
  Intersections, Pond, Underground Storage, Channel).
- Added a Survey Point Database grid panel for browsing and editing points in a table.
- New LAYOUT, PAGESETUP, and VPSCALE commands for setting up paper space layouts and viewport
  scale.
- A line-endpoint grip now shows a Lengthen/Stretch hover menu, and the Perpendicular snap
  override works correctly during a grip drag.
- Fixed the command line sometimes running a different command than what was typed.

## 0.7.2

**Extract Coordinates from a PDF — new**
- Drag a box over coordinate text on a PDF sheet — a monument block, a point table, or a bare
  northing/easting — and GoSurvey reads it for you.
- Review what it read next to the source text and accept or deny each one, or accept or deny them
  all at once, before anything is created.
- An accepted point becomes a survey point (auto-numbered, or matched to a conflicting number
  through the usual overwrite/offset prompt) or a circle when there is no description or
  elevation. Accepting brings you straight to the drawing.
- A region with no selectable text — a scanned page — says so plainly instead of pretending to
  find something.

**Paste and drawing exchange**
- Paste between projects now offers to convert the pasted content to the destination's
  coordinate system and units.
- Paper space content (viewports and sheet geometry) now survives DXF export and a DWG round
  trip.

**Plant 3D / DWG**
- More Plant 3D piping solids import correctly, verified against AutoCAD's own geometry.
- Plant fittings are written back out on save; DWG save now defaults to AutoCAD 2018.

**Fixes**
- Deleting a paper layout no longer leaves the drawing pointing at stale state.
- Several ribbon wiring gaps on paper-space tools fixed.
- MOVE/COPY/ROTATE/MIRROR on paper-space points, and a real paper-space SCALE.

---

## 0.7.1

**Installation and startup**
- The installer now includes the **Visual C++ runtime** GoSurvey needs, so it starts on a fresh PC without extra downloads.
- If GoSurvey cannot start, a **startup problem dialog** explains what went wrong, and **Send This Report** opens a pre-filled support issue.

**Updates**
- The **Software Update** dialog now uses the same illustrated look as What's New.
## 0.7.0

**Projects — start here**
- Organize a job as a **project**: one folder, one shared **survey point database**, and every
  drawing tab that belongs to the job.
- **Recent Projects** on the start screen; open several projects at once when you need to.
- **Add drawing to project** with a preview; align units and coordinate system when a drawing
  comes from outside the project.
- Track DWG, PDF, and point cloud files; **pack project** into a single archive to email or archive.
- Project settings enforce zone and units; per-drawing overrides where you need them.
- Turnover records and warnings when files are missing, out of date, or edited elsewhere.

**Coordinate systems and maps**
- Work in named **coordinate systems** (state plane and other zones) with project-wide enforcement.
- Show **USGS aerial imagery** as an online map under your linework.
- **Capture** a map extent into the drawing so the background stays with the file offline.
- Geographic marker and geodata travel through save, reopen, and DWG exchange where supported.

**Built-in PDF viewer**
- Open PDFs with **PDFVIEW** or from the project file list — no external viewer required.
- Dedicated PDF window with zoom, pan, and fast page rendering.
- Mark up sheets; measure length, area, and angle; set drawing scale on the PDF.
- Compare two revisions side by side and see what changed.
- Split a PDF into pages; add PDFs to a project file list without placing them on a layout.

**Point clouds**
- Attach point cloud scans (including **E57**); control display density and color.
- Clip and style clouds; use them with surfaces and linework in the same drawing.
- Project file tracking includes cloud paths when you pack a job.

**Piping and fittings**
- Route **pipe runs** with size, elevation, and fitting-aware geometry.
- Place standard **fittings** from the built-in library (for example flanges).
- Snap to pipe run ends; move and copy runs like other model objects.
- Export pipe geometry in DWG with the rest of the drawing.

**Surfaces, grading, and 3D**
- Build and edit TIN **surfaces**; volumes, contours, and surface styles.
- **DRAPE** linework onto a surface; linked geometry can follow surface rebuilds.
- **GRADING** side slopes from a feature line to a **daylight line** on existing ground.
- **PADSOLID** models cut and fill for building pads.
- **3D solids**, meshes, sections, and improved DWG import/export for civil and piping models.

**Drawing, exchange, and polish**
- Dynamic blocks, fields, materials, and visual styles in DWG round trip (where supported).
- Multileaders, improved dimensions, box selection preview, and object-layer rules.
- Press **F1** for the updated in-app manual and command reference.

---

## 0.6.0

**3D solids — new**
- Draw and edit **3D solids** — boxes, cylinders, spheres, cones, tori, wedges, pyramids, and
  polysolids — with **FILLET**, **CHAMFER**, **SECTION**, and **SOLIDCHECK**.
- **Rotate** and **scale** a solid about any axis; **move** a vertex or edge with grips and the
  gizmo.
- **UCS Object** aligns the working plane to a flat face on a solid.
- Import standalone **ACIS `.sat`** files as solid blocks.

**Precision and coordinates**
- Survey coordinates and drawing geometry are stored at **full double precision** (±0.002 ft),
  so state-plane work and large-coordinate imports stay exact through save and reopen.

**Modify commands in 3D**
- **MOVE**, **COPY**, **ROTATE**, **SCALE**, **MIRROR**, **STRETCH**, **OFFSET**, and **ARRAY**
  honour the active UCS and work in 3D model space.
- **TRIM** drawn-line mode resolves cuts in true 3D.
- **EXPLODE** breaks a polyline into its individual segments.

**Snapping and inquiry**
- **Quadrant** object snap for circles and arcs.
- **DIST** reports horizontal distance and grade between two picks.

**Help and interface**
- Press **F1** (or type **HELP**) for the full in-app user manual with command reference.
- Refreshed **start screen**, splash, and **What's New** billboard; blue theme across dialogs
  and the viewport chrome.
- **Multi Selection** disambiguates overlapping picks at the cursor.
- Improved ribbon layout and a clearer launch flow with update check on startup.

**Drawing exchange**
- **Save As** no longer crashes or drops you off the drawing tab.
- DWG import skips Civil 3D parts-catalog solids that cannot be represented, keeping the rest
  of the drawing.

---

## 0.5.6

**A tabbed ribbon**
- The toolbar is now organised into tabs — Home, Insert, Annotate, View, Manage, Output, Survey —
  and rearranges itself to fit the window when you make it narrower.
- Where a command has options, the option words in the prompt are now clickable instead of
  needing to be typed.
- The cursor's input box grows and shrinks to fit what you are typing.

**Drawing**
- **ARRAY** — copy an object into a rectangular grid or a polar ring.
- **POLYLINE** now closes when you click its start point, and finishes when you press Enter.
- Object selection is its own visible mode, so it is clear when the program is waiting for you
  to pick things.

**Dimensions**
- A single place to set dimension appearance, edited through the new **DIMSTY** dialog.
- Angular dimensions (**DIMANGULAR**) place and measure correctly.

**Snapping and zoom**
- Snapping picks the nearest candidate more reliably, and Shift + right-click locks a snap.
- Double-tap the middle mouse button to zoom to extents.
- **ZOOM EXTENTS** no longer misframes; inside an activated viewport it frames that viewport
  rather than the whole sheet.

**Paper space**
- MOVE, COPY and DELETE on a sheet now ask you to select objects first.
- Circles, arcs, ellipses and polylines drawn on a sheet stay on that sheet.

**DXF**
- Arcs and ellipses survive a save-and-reopen through DXF unchanged.
- Exported DXF files use unique handles and declare every layer they reference.
- Arc angles and the saved view no longer drift on export.

---

## 0.5.5

**FILLET and CHAMFER — new**
- **FILLET** rounds a corner between two lines, arcs, or polyline segments with a tangent arc,
  trimming or extending each one to meet it. Pick two objects; type `R` first to set the radius,
  `T` to toggle Trim/No trim.
- **CHAMFER** connects two lines or polyline segments with a straight bevel instead of a curve.
  Type `D` to set two distances, or `A` for a distance and an angle.
- A radius or distance the picked objects can't actually support is refused with a clear message,
  instead of drawing something wrong.
- Both remember your last-used radius, distances, and Trim/No-trim setting the next time you use
  them, and work the same way in paper space as in model space.

---

## 0.5.4

**Contours you can keep — new**
- **EXTRACT** turns a surface's contours into ordinary polylines. Type `EXTRACT <surface>`, or
  `EXTRACT <surface>, <layer>` to put them on a layer of your choosing — the layer is created if it
  does not exist yet.
- You get exactly the contours you can see: the minor and major intervals set in the surface's
  style. If one of the two is switched off it is not extracted, and GoSurvey says which one it
  skipped rather than leaving you to count.
- The result is **ordinary drawing geometry, not linked to the surface**. Rebuilding the surface,
  restyling it, or erasing it altogether leaves the polylines exactly as they are — so you can edit
  them, label them, and send them out.
- It reports how many contours it made, at which interval, and on which layer. One undo removes the
  whole lot.
- A surface that has never been built, or whose style is showing no contours, creates nothing and
  tells you why instead of quietly doing nothing.

---

**Also new since you last looked**

These arrived in 0.5.3, but its notes never described them.

**Surfaces**
- **Surfaces** on the Survey ribbon opens the surface list: every surface in the drawing with its
  point count, triangle count and elevation range, and whether it is out of date or rebuilding right
  now. Create, rename, delete, rebuild and restyle from the same place.
- **Breaklines.** Designate an existing line or polyline as a breakline (`DBL`) and no triangle will
  cross it — ridges, toes and swales hold their shape instead of being triangulated through.
- **Boundaries.** Designate a closed polyline as an **outer** boundary to clip the surface to it, a
  **hide** boundary to punch a void, or a **show** boundary to bring surface back inside a void
  (`DBD`). They apply in the order you add them.
- **Surfaces keep themselves up to date.** Move or delete a point the surface is built from, or edit
  a breakline, and it retriangulates on its own — there is nothing to press. The work happens in the
  background, so your edit finishes straight away and the surface is marked out of date until the
  new one lands.
- **Surface styles** (`SURFSTYLE`, or `SS`) — a named, reusable style controlling minor and major
  contour interval, each with its own colour, linetype and lineweight, plus triangles, border and
  points. Editing a style changes every surface using it, and changing how a surface looks never
  re-triangulates it.
- **Build a surface straight from a point file.** Link a `.csv` or `.txt` into a surface and its
  points feed the triangulation **without becoming drawing points** — so a large point delivery does
  not have to land in your drawing first. Edit the file and the surface follows it. You can import
  it into the drawing later, which creates the points and a point group and breaks the link. A file
  that has gone missing is named, and the surface keeps its last good shape rather than quietly
  shrinking.

**Grading**
- **Feature lines — a new kind of object.** Named 3D linework carrying an elevation at every point.
  Draw one with `FEATURELINE` (`FL`): click for position, then type the elevation for each point. It
  selects, moves, copies, rotates, scales and erases like any other object, and it can be added to a
  surface as a breakline, after which the surface follows it.
- **Feature line elevations** (`FLELEVEDIT`) — a table showing, for every point, its station,
  elevation, length to the next point, grade back and grade ahead. Type an elevation and the
  neighbouring grades update; type a grade ahead and the next point's elevation moves instead. Raise
  or lower the whole line by an amount. **Elevation points** let you set a grade break without
  adding a bend in plan.
- Feature lines are still new: TRIM, OFFSET, JOIN and copy-to-clipboard turn them down for now, and
  say so rather than doing something surprising.
- **3DPOLY** draws a polyline whose vertices **each carry their own elevation**, typed or taken from
  a snap, instead of every vertex landing flat on the current ELEV plane. This is what a breakline
  drawn by hand should be drawn with — an ordinary POLYLINE drawn free-hand put the whole line at
  elevation 0 and tore the surface down along its length.

**Fixes worth knowing about**
- **Deleting a circle no longer damages every other circle in the drawing.** It used to shift them
  all, so each one took the previous circle's radius as its centre — three circles became one, in
  the wrong place — with no warning, and saving wrote the damage to the file.
- **Polylines survive DXF.** A polyline sent out to DXF came back as a heap of unrelated lines, and
  so did every polyline in a DXF from Civil 3D — parcel boundaries, breaklines and alignments
  arrived already broken apart. They now arrive as polylines.
- A DXF now records the drawing extents in the same coordinates as the objects, so the file no
  longer changes depending on where the drawing origin sits, and a state-plane DXF that GoSurvey
  wrote re-opens in the right place.
- **Ctrl+S saves.** The File menu had advertised the shortcut all along, but nothing was listening
  for it.
- A drawing opened by double-clicking a `.gs` now knows its own file, so the first save no longer
  asks where to put a drawing you just opened.
- **Survey point labels stay clear of their points.** A long description used to grow the label
  westward across the point marker it was labelling; the label now grows east, away from it.
- A point label no longer wraps its last word onto a second line at some zoom levels and back again
  at others, without the text having changed.
- A label given its own typeface is now measured in that typeface, so the text stays inside its box
  and clicking the text actually selects it.
- A drawing containing a feature line and nothing else now draws it.

---

## 0.5.3

**Right-click now does what you tell it to**
- **Settings → User Preferences → Right-click Customization…** opens a dialog where you set what
  right-click means in each situation: with nothing selected, with objects selected, and part-way
  through a command. Each one is either "repeat the last command" or "open the shortcut menu".
- These choices already existed, but were buried in three unlabelled drop-downs. They are now
  spelled out, and **Cancel** puts everything back the way it was when you opened the dialog.
- New: **time-sensitive right-click**. Turn it on and a quick right-click acts as ENTER, while
  holding the button a moment longer opens the shortcut menu — so you can finish a command and
  reach the menu with the same button. You set how long "a moment" is, in milliseconds.
- It is switched **off** to begin with, so right-click keeps behaving exactly as it does today
  until you decide otherwise. With it on, the "no selection" and "during a command" choices grey
  out, because the length of the click is deciding those instead.

**A fuller right-click menu in the drawing**
- **Recent Input** lists what you last typed at the command line, newest first. Pick one to run it
  again.
- **Isolate Objects** — see below.
- **Clipboard** for cut, copy and paste, and **Basic Modify Tools** for move, copy, rotate, scale,
  erase, offset, trim and join, without going back to the ribbon.
- **Pan**, **Zoom** and **Free Orbit**, plus **Quick Select** and **Options**.

**Isolate Objects — new**
- Select what you are working on and choose **Isolate Objects**: everything else disappears until
  you choose **End Object Isolation**. **Hide Objects** does the opposite and hides just what you
  picked.
- Hidden objects cannot be picked while they are hidden — a window drag across where they used to
  be will not quietly pull them into your selection.
- Nothing is deleted, and nothing is saved: a drawing always opens showing everything.

**Free Orbit**
- Orbiting the model is now a command as well as a shortcut. Choose **Free Orbit** from the
  right-click menu (or type ORBIT) and drag with the left mouse button; Esc, Enter or a right-click
  ends it. Shift and the middle mouse button still orbit as before.

---

## 0.5.2

**Point files can be .txt as well as .csv**
- Import points and Export points now accept both. A points file that came off your data collector
  named `.txt` shows up in the file browser straight away, instead of only appearing once you
  switch the file type to "All files".
- The two are the same thing to GoSurvey. The file still has to be comma-separated, and the column
  order you choose still decides how it is read.
- When exporting, a name you type ending in `.csv` or `.txt` is saved exactly as you typed it. A
  name with no ending gets the one you picked in the file type list.
- A `.txt` whose columns are separated by spaces or tabs is **not** read. It lists the rows it
  could not understand and adds nothing to the drawing, rather than guessing where the columns
  are — save it comma-separated and import it again.

---

## 0.5.1

**Fixes worth knowing about**
- Loading a points file from the survey points table no longer closes GoSurvey. It used to shut
  the program down without warning, losing anything unsaved in the drawing.
- The **Groups** button on the Survey toolbar now appears. It was missing, so point groups could
  only be opened by typing the command.

**A new look**
- The dark theme has been rebuilt. Panels and dialogs now sit clearly in front of the drawing
  instead of blending into it, and boxed areas inside a window read as their own panel.
- The light theme is unchanged, and switching between them under Settings → Display still works
  as before.

**Points and layers tables**
- Both tables now behave like a spreadsheet: click a column heading to sort by it, drag to resize
  or reorder columns, and the heading row stays put while you scroll.
- Rows are the height of one line, so many more points fit on screen at once.
- Sorting only changes what you see. It never reorders the points in your drawing or in a saved
  file, and editing or deleting a row always acts on the row you are looking at.
- Coordinate rows in Properties now carry a coloured X, Y or Z marker.

**Anonymous usage reporting — new in this release**
- GoSurvey now reports anonymous usage, so development can be aimed at what people actually run
  rather than at guesses. This exists only to guide work on the program.
- What it sends: a random ID that identifies this installation and nothing else, the version you
  are running, whether you are on stable or beta, and that you are on Windows. It sends this once
  when installed, and at most once a day after that.
- What it never sends: your name, email, company, computer name, file names, drawings, survey
  data, or location. The random ID is not built from anything about you or your machine, and it
  cannot be traced back to either.
- Nothing you draw or measure ever leaves your computer.
- You can read all of this inside the program, under Settings → System → Anonymous Usage Data.

**Surfaces**
- New **Elev/Grade** tool: pick a point to read its elevation on the surface, pick a second to get
  the grade, slope and distance between them.
- Where two surfaces overlap — existing and proposed — you get a named line for each, so you can
  read both without switching anything.
- A pick outside the surface says so instead of inventing a number.

**Fixes**
- Offsetting an object no longer produces a copy that shares the original's identity, which could
  make later edits act on the wrong object.
- On laptops with two graphics cards, GoSurvey now asks for the faster one instead of taking
  whichever Windows offered.

## 0.5.0

**Surfaces and points**
- Build TIN surfaces from your survey points to model existing ground.
- Group points by rule — number range, description, or hand-picked — and reuse the group anywhere.
- Points now keep a separate raw description alongside the description you edit.

**Staying up to date**
- GoSurvey checks for a new version each time it opens and asks before installing anything.
- Choose between stable releases and beta previews in Settings → System → Updates.
- Updates download, verify themselves, prompt you to save open work, then install and reopen.

**Drawings**
- Double-clicking a `.gs` file now opens that drawing instead of an empty one.
- Drawings saved by older versions of GoSurvey keep opening; they are converted as they load, and
  the file on disk is not changed until you save.
