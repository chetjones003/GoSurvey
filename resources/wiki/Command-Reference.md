# Command Reference

Every command GoSurvey recognises at the command line, with its aliases and where it is documented
in full.

Command names are **not case-sensitive**. Typing is **fuzzy** — a partial or slightly wrong name
still resolves, and an unrecognised entry answers `Unknown command. Did you mean: …?`. Type `HELP`
for a compact list inside the program.

---


## By category

### Draw

| Command | Aliases | Description | Details |
|---|---|---|---|
| `3DPOLY` | `3DP`, `3DPOLYLINE` | Draw a polyline whose vertices each carry their own elevation | [[Commands/3dpoly]] |
| `ARC` | — | Draw an arc | [[Commands/arc]] |
| `CENTERLINE` | — | Draw a centerline between the two selected lines | [[Commands/centerline]] |
| `CENTERMARK` | — | Add a center mark to the selected circles and arcs | [[Commands/centermark]] |
| `CIRCLE` | `C` | Draw a circle | [[Commands/circle]] |
| `ELLIPSE` | `EL` | Draw an ellipse | [[Commands/ellipse]] |
| `FEATURELINE` | `FL` | Draw a feature line: named 3D linework with per-vertex elevations (REQ-087) | [[Commands/featureline]] |
| `FEATURELINELIST` | `FLLIST` | List every feature line and its vertices | [[Commands/featurelinelist]] |
| `HATCH` | `H`, `BHATCH` | Fill a closed area (pick an internal point) | [[Commands/hatch]] |
| `LINE` | `L` | Draw line segments | [[Commands/line]] |
| `PDMODE` | — | CAD point display mode | [[Commands/pdmode]] |
| `PDSIZE` | — | CAD point display size | [[Commands/pdsize]] |
| `POINT` | — | Place CAD point markers (`PDMODE` / `PDSIZE`) | [[Commands/point]] |
| `POLYLINE` | `PL`, `PLINE` | Draw a connected polyline | [[Commands/polyline]] |
| `RECT` | `RECTANG`, `RECTANGLE` | Draw a rectangle (two opposite corners, or a corner with a length and width) | [[Commands/rect]] |
| `REVCLOUD` | — | Revision cloud: click corners round an area, or convert a closed shape | [[Commands/revcloud]] |
| `SPLINE` | `SPL` | Draw a NURBS spline (Fit or CV) | [[Commands/spline]] |

### Solids and 3D

| Command | Aliases | Description | Details |
|---|---|---|---|
| `BOX` | — | Create a box solid: BOX <X,Y[,Z]> <length> <width> <height> | [[Commands/box]] |
| `CONE` | — | Create a cone solid: CONE <X,Y[,Z]> <base radius> <top radius> <height> | [[Commands/cone]] |
| `CYLINDER` | `CYL` | Create a cylinder solid: CYLINDER <X,Y[,Z]> <radius> <height> | [[Commands/cylinder]] |
| `EXTRUDE` | `EXT` | Extrude a selected closed polyline or circle into a solid: EXTRUDE <height> | [[Commands/extrude]] |
| `INTERSECT` | `IN` | Keep only the volume two selected solids share | [[Commands/intersect]] |
| `ISOLINES` | — | Curves drawn around a curved solid face: ISOLINES [0-256], or bare to report | [[Commands/isolines]] |
| `LOFT` | `LFT` | Loft a solid through two or more selected closed polylines or circles, in pick order | [[Commands/loft]] |
| `MASSPROP` | `MASSPROPERTIES`, `SOLIDMASSPROP`, `MASSP` | Mass properties of every solid: volume, area, centroid, inertia, principal axes | [[Commands/massprop]] |
| `PIPECATALOG` | `PCAT` | Look up a fitting in the library: PIPECATALOG <part type> <size> [second size] [class] | [[Commands/pipecatalog]] |
| `PIPEFIT` | `PFIT` | Place a catalog fitting on the selected pipe run: PIPEFIT <part type> [second size] | [[Commands/pipefit]] |
| `PIPEJOIN` | `PJOIN` | Join two selected pipe runs of the same size and class | [[Commands/pipejoin]] |
| `PIPEPALETTE` | `PIPEPAL` | Toggle the Pipe Fittings palette | [[Commands/pipepalette]] |
| `PIPEPROP` | `PPROP` | Change nominal size and pressure class on selected pipe runs: PIPEPROP <size> [class] | [[Commands/pipeprop]] |
| `PIPERUN` | `PIPE` | Route a pipe run: size [class], wall thickness, then points | [[Commands/piperun]] |
| `PIPESPLIT` | `PSPLIT` | Split the selected pipe run at a picked point | [[Commands/pipesplit]] |
| `PIPESYS` | `PIPENET`, `PIPINGSYSTEM` | Named piping networks: PIPESYS NEW/ADD/REMOVE/RENAME/DELETE/LIST <name> | [[Commands/pipesys]] |
| `POLYSOLID` | `PSOLID` | Sweep a wall along a path: POLYSOLID, then points (A arc, C close, H/W/J, O object) | [[Commands/polysolid]] |
| `PRESSPULL` | `PP` | Move a solid FACE, or turn a closed shape into a solid: PRESSPULL, select a target, then a distance | [[Commands/presspull]] |
| `PYRAMID` | `PYR` | Create a pyramid solid: PYRAMID <X,Y[,Z]> <sides> <base r> <top r> <height> | [[Commands/pyramid]] |
| `REVOLVE` | `REV` | Revolve a closed, straight-edged polyline about an axis into a solid | [[Commands/revolve]] |
| `SECTION` | — | Cross-section of the selected solids by the active UCS plane, as a closed polyline | [[Commands/section]] |
| `SECTIONCLIP` | `SCLIP`, `CLIP` | Live section clip by the UCS plane: ON / OFF / FLIP / <offset> | [[Commands/sectionclip]] |
| `SECTIONPLANE` | `SPLANE` | Place the section plane on a solid's flat face | [[Commands/sectionplane]] |
| `SLICE` | `SL` | Cut selected solids with a plane (three points), keeping one side or both | [[Commands/slice]] |
| `SOLIDCHECK` | `SCHECK` | Check every solid (or the selection): closed, manifold, oriented, self-intersecting | [[Commands/solidcheck]] |
| `SOLIDLIST` | `SOLIDS` | List every solid: kind, layer, volume, surface area, topology counts | [[Commands/solidlist]] |
| `SPHERE` | `SPH` | Create a sphere solid: SPHERE <X,Y[,Z]> <radius> | [[Commands/sphere]] |
| `SUBTRACT` | `SU` | Subtract the second selected solid from the first | [[Commands/subtract]] |
| `SWEEP` | `SWP` | Sweep a closed profile along a line, arc or open polyline path (T twist, A path-alignment) | [[Commands/sweep]] |
| `TORUS` | `TOR` | Create a torus solid: TORUS <X,Y[,Z]> <radius> <tube radius> | [[Commands/torus]] |
| `UNION` | `UNI` | Combine two selected solids into one | [[Commands/union]] |
| `WEDGE` | `WE` | Create a wedge solid: WEDGE <X,Y[,Z]> <length> <width> <height> | [[Commands/wedge]] |

### Annotation

| Command | Aliases | Description | Details |
|---|---|---|---|
| `ADDLINELABELS` | `LINELABEL`, `ADDLINELABEL` | Bearing, distance, grade or slope labels that follow their line (Annotate ▸ Add Labels) | [[Commands/addlinelabels]] |
| `ADDPOINTTABLE` | — | Table of survey points in a point table style, chosen in a dialog | [[Commands/addpointtable]] |
| `DATAEXTRACTION` | — | Write the selected objects' type, layer, text and coordinates to an Excel or CSV file | [[Commands/dataextraction]] |
| `DIMALIGNED` | `DAL` | Aligned dimension | [[Commands/dimaligned]] |
| `DIMANGULAR` | `DAN` | Angular dimension | [[Commands/dimangular]] |
| `DIMLINEAR` | `DLI` | Linear dimension | [[Commands/dimlinear]] |
| `DIMSTY` | `DIMSTYLE`, `DSTY` | Dimension style editor | [[Commands/dimsty]] |
| `LEADER` | `LE` | Draw a leader (Mtext or None) | [[Commands/leader]] |
| `MLEADER` | `ML` | Draw a multileader | [[Commands/mleader]] |
| `MTEXT` | `MT` | Place multiline text | [[Commands/mtext]] |
| `TABLE` | — | Insert Table dialog and placement preview; typed style/count prompts in scripts | [[Commands/table]] |
| `MSTY` | `MLEADERSTYLE`, `MLSTY` | Edit the active multileader style | [[Commands/msty]] |
| `STYLE` | `ST`, `DDSTYLE` | Text style manager: create / edit named text styles | [[Commands/style]] |
| `TABLESTYLE` | `TSTY` | Drawing table style manager | [[Commands/tablestyle]] |
| `TEXT` | — | Place single-line text | [[Commands/text]] |

### Modify

| Command | Aliases | Description | Details |
|---|---|---|---|
| `3DMOVE` | — | Move objects with the 3D gizmo | [[Commands/3dmove]] |
| `3DROTATE` | — | Rotate objects with the 3D gizmo | [[Commands/3drotate]] |
| `3DSCALE` | — | Scale objects with the 3D gizmo | [[Commands/3dscale]] |
| `ALIGN` | `AL` | Align objects to others | [[Commands/align]] |
| `ARRAY` | `AR` | Rectangular or polar array of copies | [[Commands/array]] |
| `BREAK` | `BR` | Split an object at one or two picked points | [[Commands/break]] |
| `CHAMFER` | `CHA` | Connect two curves with a straight bevel (Distance/Angle/Trim) | [[Commands/chamfer]] |
| `COPY` | `CP` | Copy objects | [[Commands/copy]] |
| `DELETE` | `DEL` | Erase objects | [[Commands/delete]] |
| `EXPLODE` | `X` | Explode selected block references | [[Commands/explode]] |
| `EXTEND` | `EX` | Extend objects to a boundary edge | [[Commands/extend]] |
| `FILLET` | `F` | Round a corner between two curves with a tangent arc (Radius/Trim) | [[Commands/fillet]] |
| `JOIN` | `J` | Join collinear objects | [[Commands/join]] |
| `LENGTHEN` | `LEN` | Change an object's length (DElta/Percent/Total/DYnamic) | [[Commands/lengthen]] |
| `MIRROR` | `MI` | Mirror objects across a line | [[Commands/mirror]] |
| `DIVIDE` | `DIV` | Place points that divide an object into equal segments | [[Commands/divide]] |
| `MEASURE` | `ME` | Place points at a measured interval along an object | [[Commands/measure]] |
| `MOVE` | `M` | Move objects | [[Commands/move]] |
| `OFFSET` | `O` | Offset at a distance | [[Commands/offset]] |
| `PEDIT` | `PE` | Edit a polyline (Close, Open, Join, Reverse, Fit, Spline, Decurve) | [[Commands/pedit]] |
| `OVERKILL` | `OK` | Remove duplicate geometry | [[Commands/overkill]] |
| `PASTE` | — | Paste from clipboard | [[Commands/paste]] |
| `PASTEORIG` | `PO` | Paste at original coordinates | [[Commands/pasteorig]] |
| `CUT` | — | Cut the selection: copy it to the clipboard, then erase it (refused for objects the clipboard cannot carry) | — |
| `REDO` | — | Redo the last undone change | [[Commands/redo]] |
| `ROTATE` | `RO` | Rotate objects | [[Commands/rotate]] |
| `SCALE` | `SC` | Scale objects | [[Commands/scale]] |
| `STRETCH` | `S` | Crossing/window-select, then move only the vertices inside the box | [[Commands/stretch]] |
| `TRIM` | `TR` | Trim objects to an edge | [[Commands/trim]] |
| `TRIMSTATE` | — | TRIM mode: 0 = draw a line to trim (default), 1 = pick cutting edges | [[Commands/trimstate]] |
| `UNDO` | — | Undo the last change | [[Commands/undo]] |

### Selection and visibility

| Command | Aliases | Description | Details |
|---|---|---|---|
| `HIDEOBJECTS` | — | Hide the selected objects | [[Commands/hideobjects]] |
| `ISOLATEOBJECTS` | `ISOLATE` | Hide everything except the selection | [[Commands/isolateobjects]] |
| `QUICKSELECT` | `QS` | Select by object properties | [[Commands/quickselect]] |
| `SELECT` | — | Build a selection set | [[Commands/select]] |
| `SELECTSIMILAR` | `SESIM` | Select entities matching the current selection's type, layer and colour | [[Commands/selectsimilar]] |
| `UNISOLATEOBJECTS` | `UNISOLATE` | Show every object hidden by isolation | [[Commands/unisolateobjects]] |

### View and navigation

| Command | Aliases | Description | Details |
|---|---|---|---|
| `CROSSHAIR3D` | `CURSOR3D`, `XHAIR3D` | 3D crosshair cursor showing the UCS axes: ON / OFF | [[Commands/crosshair3d]] |
| `FINDOUTLIERS` | — | Drawing Outliers panel: find stray objects far from the main drawing | [[Commands/findoutliers]] |
| `FOV` | `LENS` | Perspective field of view, in degrees | [[Commands/fov]] |
| `GIZMO` | — | What the 3D gizmo does: GIZMO MOVE \| ROTATE \| SCALE | [[Commands/gizmo]] |
| `ORBIT` | `3DORBIT`, `3DO` | Free orbit the model view (drag with the left mouse button) | [[Commands/orbit]] |
| `PAN` | `P` | Pan the view (drag with the left mouse button) | [[Commands/pan]] |
| `PERSPECTIVE` | `PROJECTION`, `PERSP` | View projection: ON (perspective) / OFF (orthographic) | [[Commands/perspective]] |
| `PLAN` | — | View the XY plane of a coordinate system (does not change the UCS) | [[Commands/plan]] |
| `REGEN` | `RE` | Regenerate the drawing | [[Commands/regen]] |
| `UCS` | — | Define the User Coordinate System (N names one; restore/delete in the View Manager) | [[Commands/ucs]] |
| `UCSFOLLOW` | — | 0 = changing the UCS leaves the view alone; 1 = it switches to a plan view | [[Commands/ucsfollow]] |
| `VIEW` | `V`, `DDVIEW` | Named views: VIEW [Save/Restore/Delete/?] <name>, or VIEW alone for the View Manager | [[Commands/view]] |
| `VISUALSTYLE` | `VS`, `VSCURRENT` | Viewport visual style: 2D / HIDDEN / SHADED | [[Commands/visualstyle]] |
| `ZOOM` | `Z` | Zoom the view: All, Center, Extents, Object, Previous, Scale (nX/nXP), or Window | [[Commands/zoom]] |
| `ZOOMEXTENTS` | `ZE` | Zoom to drawing extents | [[Commands/zoomextents]] |
| `ZOOMWINDOW` | `ZW` | Zoom to a window | [[Commands/zoomwindow]] |

### Layers and properties

| Command | Aliases | Description | Details |
|---|---|---|---|
| `CHPROP` | — | Change the color, layer, linetype or lineweight of selected objects | [[Commands/chprop]] |
| `LAYER` | `LA` | Open the Layer manager | [[Commands/layer]] |
| `LAYMCUR` | — | Make the layer of a picked object current | [[Commands/laymcur]] |
| `MATCHPROP` | `MA`, `PAINTER` | Copy one object's layer, color, linetype and lineweight onto others | [[Commands/matchprop]] |
| `VPFREEZE` | `VPF` | Freeze the picked entities' layers in the current viewport | [[Commands/vpfreeze]] |
| `VPTHAW` | `VPT` | Thaw the picked entities' layers in the current viewport | [[Commands/vpthaw]] |

### Survey and COGO

| Command | Aliases | Description | Details |
|---|---|---|---|
| `AREA` | `AA` | Area and perimeter of typed points or a closed object | [[Commands/area]] |
| `CREATEPOINTS` | `CRTPTS` | Create survey points | [[Commands/createpoints]] |
| `DIST` | `DI` | 3D distance between two points: dX, dY, dZ, slope distance | [[Commands/dist]] |
| `EXPORTPOINTS` | `EXPPTS` | Export survey points | [[Commands/exportpoints]] |
| `F2FDETACH` | — | Detach selected Field-to-Finish linework into ordinary editable geometry | [[Commands/f2fdetach]] |
| `F2FLIBRARY` | `CODELIBRARY` | Edit the Field-to-Finish code library | [[Commands/f2flibrary]] |
| `F2FREBUILD` | `FIELDTOFINISH` | Rebuild live Field-to-Finish linework and symbols from point codes | [[Commands/f2frebuild]] |
| `F2FRELINK` | — | Clear detached Field-to-Finish overrides and rebuild all strings | [[Commands/f2frelink]] |
| `F2FSURFACE` | `F2FGROUND` | Create or link a live TIN surface driven by Field-to-Finish ground points and breaklines | [[Commands/f2fsurface]] |
| `F2FTEMPLATE` | `F2FTEMPLATES`, `CODETEMPLATE` | Open the Field-to-Finish Template Creator window (Excel, Google Sheets, JSON code sets) | [[Commands/f2ftemplate]] |
| `FIELDREVIEW` | `F2FREVIEW` | Open the Field Review panel to inspect and fix suspicious field shots | [[Commands/fieldreview]] |
| `ID` | — | Identify point coordinates | [[Commands/id]] |
| `IMPORTPOINTS` | `IMPPTS` | Import survey points | [[Commands/importpoints]] |
| `INVERSE` | `INV` | Inverse between two points | [[Commands/inverse]] |
| `LIST` | `LI` | List type, layer, space and geometry of selected objects | [[Commands/list]] |
| `SURFELEV` | `SE` | Surface elevation at a point; grade between two | [[Commands/surfelev]] |
| `LSAEDITOR` | `LSA`, `TRAVERSE`, `TRAV`, `TRAVERSEEDITOR` | Open the LSA Editor | [[Commands/traverse]] |
| `VIEWPOINTS` | `VWPTS` | View / edit survey points | [[Commands/viewpoints]] |

### Alignments

| Command | Aliases | Description | Details |
|---|---|---|---|
| `ALIGNMENT` | `CREATEALIGNMENT`, `CREATEALIGNMENTLAYOUT` | Create an alignment: no arguments opens Create Alignment - Layout; ALIGNMENT <name>[, <description>[, <station>[, <layer>[, <style>]]]][, TYPE=][, LABELSET=][, CRITERIA=][, SPEED=] | [[Commands/alignment]] |
| `ALIGNMENTLAYOUT` | — | Lay out an alignment by PIs: ALIGNMENTLAYOUT <name>[, CURVES\|NOCURVES][, FROM=<x> <y>][, DIRECTION=<deg>] | [[Commands/alignmentlayout]] |
| `ALIGNMENTCURVESETTINGS` | — | Curve and spiral settings for the layout: ALIGNMENTCURVESETTINGS [RADIUS=][, SPIRALIN=][, SPIRALOUT=] | [[Commands/alignmentcurvesettings]] |
| `ALIGNMENTADD` | — | Add tangent, curve or spiral: ALIGNMENTADD <name>, TANGENT\|TANGENTTO\|CURVE\|CURVELEN\|SPIRAL, ... | [[Commands/alignmentadd]] |
| `ALIGNMENTLIST` | — | Report alignments, stations and entities: ALIGNMENTLIST [<name>] | [[Commands/alignmentlist]] |
| `ALIGNMENTDELETE` | — | Delete an alignment: ALIGNMENTDELETE <name> | [[Commands/alignmentdelete]] |
| `CREATEPROFILEFROMSURFACE` | — | Sample a surface profile along an alignment and place its profile view | [[Commands/createprofilefromsurface]] |
| `CREATEVIEWFRAMES` | — | Create view frames along an alignment: CREATEVIEWFRAMES <alignment>, <start station>, <end station>, <sheet>, <scale or AUTO>, <overlap>[, CENTRED, LEFT or RIGHT] | [[Commands/createviewframes]] |
| `CREATESHEETS` | — | Create paper sheets from view frames: CREATESHEETS <alignment>[, <frames>] (frames: ALL or names such as VF-1 VF-3) | [[Commands/createsheets]] |
| `CREATESAMPLELINES` | — | Create sample lines along an alignment: CREATESAMPLELINES <alignment>, <start station>, <end station>, <interval>, <left swath>, <right swath>[, <surface>] | [[Commands/createsamplelines]] |
| `CREATESECTIONSHEETS` | — | Create section sheets from sample lines: CREATESECTIONSHEETS <alignment>, <sample lines>, <sections per sheet>, <axis elevation> | [[Commands/createsectionsheets]] |
| `CREATEDESIGNPROFILE` | — | Create an empty design profile on an alignment: CREATEDESIGNPROFILE <alignment>, <profile name> | [[Commands/createdesignprofile]] |
| `EDITALIGNMENTSTYLE` | — | Open the Alignment Style editor: EDITALIGNMENTSTYLE [<style>] | [[Commands/editalignmentstyle]] |
| `PROFILEPVI` | — | Add or edit a vertical point of a design profile: PROFILEPVI <profile>, <station>, <elevation>[, <curve length>] | [[Commands/profilepvi]] |
| `PROFILEDELPVI` | — | Remove a vertical point from a design profile: PROFILEDELPVI <profile>, <station> | [[Commands/profiledelpvi]] |
| `PROFILEQUERY` | — | Report a design profile at a station: PROFILEQUERY <profile>, <station> | [[Commands/profilequery]] |
| `PROFILELIST` | — | List the design profiles in the drawing: PROFILELIST | [[Commands/profilelist]] |
| `PROFILEDELETE` | — | Delete a design profile: PROFILEDELETE <profile> | [[Commands/profiledelete]] |
| `GETSTATIONOFFSET` | — | Station and offset of a point: GETSTATIONOFFSET <alignment>[, <x>, <y> \| , POINT, <number>][, SURFACE=<surface>] (alignment alone: pick until ESC) | [[Commands/getstationoffset]] |
| `GETPOINTFROMSTATIONOFFSET` | — | Point at a station and offset: GETPOINTFROMSTATIONOFFSET <alignment>, <station>, <offset> | [[Commands/getpointfromstationoffset]] |
| `CREATEALIGNMENTFROMOBJECTS` | `CREATEALIGNMENTENTITIES` | Alignment from lines/arcs/polylines: CREATEALIGNMENTFROMOBJECTS (pick them) \| <name>[, START=][, FILLET=][, REVERSE][, ERASE] | [[Commands/createalignmentfromobjects]] |
| `ALIGNMENTEDIT` | — | Edit an alignment parameter: ALIGNMENTEDIT <name>, <entity#>, BEARING\|LENGTH\|RADIUS\|STARTRADIUS\|DELTA\|DIRECTION\|CONSTRAINT\|DEGREE\|TANGENTLENGTH\|CHORD\|EXTERNAL\|MIDORDINATE\|A, <value> \| THROUGH, <x>, <y> | [[Commands/alignmentedit]] |
| `ALIGNMENTLOCK` | — | Lock a parameter: ALIGNMENTLOCK <name>, <entity#>, RADIUS\|LENGTH\|BEARING\|STATION, ON\|OFF | [[Commands/alignmentlock]] |
| `ALIGNMENTINSERT` | — | Insert tangent, curve or spiral: ALIGNMENTINSERT <name>, <after#>, TANGENT\|CURVE\|SPIRAL, ... | [[Commands/alignmentinsert]] |
| `ALIGNMENTREMOVE` | — | Remove an entity: ALIGNMENTREMOVE <name>, <entity#> | [[Commands/alignmentremove]] |
| `ALIGNMENTCONTINUITY` | — | Continuity check level: ALIGNMENTCONTINUITY <name>, C0\|C1\|C2 \| LIST | [[Commands/alignmentcontinuity]] |
| `PROFILEVIEW` | — | Place or move a surface profile view | [[Commands/profileview]] |
| `REVERSEALIGNMENT` | `REVERSEALIGNDIRECTION` | Reverse alignment direction and stationing: REVERSEALIGNMENT <name> | [[Commands/reversealignment]] |
| `ALIGNMENTSTATION` | — | Starting station, reference point and station equations: ALIGNMENTSTATION <name>, START\|REFERENCE\|EQ, ... | [[Commands/alignmentstation]] |
| `OFFSETALIGNMENT` | — | Create offset alignments: OFFSETALIGNMENT <parent>, <distance>[, <distance>...] (L12 left, R12 right) | [[Commands/offsetalignment]] |
| `ALIGNMENTDETACH` | — | Make a linked offset independent: ALIGNMENTDETACH <name> | [[Commands/alignmentdetach]] |
| `ALIGNMENTINTERSECT` | — | Intersections: ALIGNMENTINTERSECT <a>, <b> \| <a>, LINE, ... \| <a>, CIRCLE, ... | [[Commands/alignmentintersect]] |
| `ALIGNMENTSTYLE` | — | Alignment display styles: ALIGNMENTSTYLE LIST\|NEW\|DELETE\|ASSIGN\|SHOW\|HIDE\|COLOR\|SET\|CURRENT\|MARKER, ... | [[Commands/alignmentstyle]] |
| `EDITALIGNMENT` | — | Open the Alignment Layout table: EDITALIGNMENT [<name>] | [[Commands/editalignment]] |
| `ALIGNMENTREPORT` | — | Report an alignment as text or CSV: ALIGNMENTREPORT [<name>][, TXT\|CSV[, <path>]] | [[Commands/alignmentreport]] |
| `ALIGNMENTSURFACE` | — | Ground elevation along an alignment from a surface: ALIGNMENTSURFACE <alignment>, <surface>, STATION=<sta>[, OFFSET=<off>] \| INTERVAL=<n> | [[Commands/alignmentsurface]] |
| `ALIGNMENTLABEL` | — | Label an alignment's segments (needed for tables): ALIGNMENTLABEL <name>, SEGMENTS \| SEGMENT, <entity#> \| CLEAR | [[Commands/alignmentlabel]] |
| `ALIGNMENTLABELSET` | — | Alignment label sets | [[Commands/alignmentlabelset]] |
| `ALIGNMENTLABELSTYLE` | — | Alignment label styles (text style, height, colour, precision, prefix/suffix, orientation): ALIGNMENTLABELSTYLE LIST\|NEW\|DELETE\|SET, ... | [[Commands/alignmentlabelstyle]] |
| `ALIGNMENTTABLE` | — | Insert a line, curve, spiral, segment or equation table: ALIGNMENTTABLE <name>, LINE\|CURVE\|SPIRAL\|SEGMENT\|EQUATIONS[, STATIC\|DYNAMIC][, SPLIT=<rows>][, STYLE=<name>][, <x>, <y>] | [[Commands/alignmenttable]] |
| `FEATURELINEFROMALIGNMENT` | — | Feature line from an alignment: FEATURELINEFROMALIGNMENT <alignment>[, INTERVAL=<n>][, TOL=<n>][, SURFACE=<name> \| Z=<value>] | [[Commands/featurelinefromalignment]] |
| `ALIGNMENTPROPS` | — | Alignment properties: ALIGNMENTPROPS <alignment>, NAME\|DESCRIPTION\|STYLE\|LAYER\|START, <value> | [[Commands/alignmentprops]] |
| `ALIGNMENTINVERSE` | — | Distance along an alignment: ALIGNMENTINVERSE <alignment>, STA\|PT, ... [, CHORD] | [[Commands/alignmentinverse]] |
| `ALIGNMENTBEARING` | — | Bearing at a station: ALIGNMENTBEARING <alignment>, <station> | [[Commands/alignmentbearing]] |
| `ALIGNMENTDISTANCE` | — | Distance along an alignment to a point: ALIGNMENTDISTANCE <alignment>, <x>, <y> | [[Commands/alignmentdistance]] |
| `ALIGNMENTCHECKSET` | — | Design check sets: ALIGNMENTCHECKSET NEW\|DELETE\|LIST\|SET\|LOAD\|SAVE, ... | [[Commands/alignmentcheckset]] |
| `ALIGNMENTCRITERIA` | — | Apply a check set to an alignment: ALIGNMENTCRITERIA <alignment>, <set>\|NONE | [[Commands/alignmentcriteria]] |
| `ALIGNMENTSPEED` | — | Design speed from a station: ALIGNMENTSPEED <alignment>, <station>, <speed>\|CLEAR | [[Commands/alignmentspeed]] |
| `ALIGNMENTCHECK` | — | Check an alignment against its design criteria: ALIGNMENTCHECK <alignment> | [[Commands/alignmentcheck]] |
| `ALIGNMENTMETA` | — | Alignment metadata | [[Commands/alignmentmeta]] |
| `STATIONFORMAT` | — | How stations are written | [[Commands/stationformat]] |
| `VIEWFRAMEDELETE` | — | Delete an alignment's view frame groups: VIEWFRAMEDELETE <alignment> | [[Commands/viewframedelete]] |

### Surfaces and volumes

| Command | Aliases | Description | Details |
|---|---|---|---|
| `CATCHMENT` | `CATCH` | Catchment at an outlet: CATCHMENT <name>[, <x>, <y>] \| CATCHMENT EXTRACT | [[Commands/catchment]] |
| `CREATEDATASHORTCUT` | — | Register a project surface source: CREATEDATASHORTCUT <surface> | [[Commands/createdatashortcut]] |
| `CREATESURFACEREFERENCE` | — | Create a read-only project surface reference | [[Commands/createsurfacereference]] |
| `DESIGNATEBOUNDARY` | `DBD` | Add a picked closed polyline as a surface boundary (outer/hide/show/clip) | [[Commands/designateboundary]] |
| `DESIGNATEBREAKLINE` | `DBL` | Add a picked line/polyline as a surface breakline | [[Commands/designatebreakline]] |
| `DESIGNATECONTOUR` | `DCON` | Add a picked line/polyline as a surface contour source | [[Commands/designatecontour]] |
| `DRAIN` | — | Place a drain for Grading Optimization: DRAIN <name>, <x>, <y>[, Rim <elev> / Range <low> <high>][, Sump <depth> <radius>] | [[Commands/drain]] |
| `DRAPE` | — | Drape selected geometry onto a surface: DRAPE <surface>[, LINK] | [[Commands/drape]] |
| `DRAPELINKS` | — | List entities linked to follow surface rebuilds | [[Commands/drapelinks]] |
| `EXTRACT` | — | Bake a surface's displayed contours into polylines: EXTRACT <surface>[, <layer>] | [[Commands/extract]] |
| `FLELEV` | — | Feature line elevations: FLELEV <n> [SET\|GRADEAHEAD\|GRADEBACK\|RAISE\|INSERT\|DELETE …] | [[Commands/flelev]] |
| `FLELEVEDIT` | — | Open the feature line elevation editor: FLELEVEDIT [<n>] | [[Commands/flelevedit]] |
| `GRADING` | `GRD` | Side slopes from a feature line out to a surface, giving the daylight line | [[Commands/grading]] |
| `GRADINGGROUP` | — | Grading group: GRADINGGROUP <name>[, Add/Remove/List/Mode <m>/Edge <e>/Lock <x> <y>/Unlock <x> <y>] with selected gradings | [[Commands/gradinggroup]] |
| `GRADINGINFILL` | — | Create a grading infill from selected closed feature lines: GRADINGINFILL <group> | [[Commands/gradinginfill]] |
| `GRADINGRULE` | — | Rules Grading Optimization judges a group by: GRADINGRULE <group>[, List \| <rule>[, Should] \| Remove/Must/Should, <n>] | [[Commands/gradingrule]] |
| `GRADINGOPTIMIZE` | — | Move a grading group's members to balance cut and fill with the least earthwork: GRADINGOPTIMIZE <ground>, <group>[, <net yd3>][, Preview][, Rigid/Redaylight][, Tolerance <yd3>][, Ponding <ft>][, Time <s>][, Answer <n>] | [[Commands/gradingoptimize]] |
| `MOVETOSURFACE` | — | Move selected block references to a surface: MOVETOSURFACE <surface> | [[Commands/movetosurface]] |
| `PADSOLID` | `PAD` | Build cut and fill solids for a building pad: PADSOLID [<surface>, <pad elevation>] | [[Commands/padsolid]] |
| `QUICKPROFILE` | `QPROF` | Quick profile along two points: QUICKPROFILE <surface>[, <x1>, <y1>, <x2>, <y2>] | [[Commands/quickprofile]] |
| `SURFACEADDFILE` | `SFADDFILE` | Link a point file into a surface: SURFACEADDFILE <surface>, <path>[, <layout>[, HEADER]] | [[Commands/surfaceaddfile]] |
| `SURFACEADDPOINT` | `SFADDPT` | Add a TIN definition point: SURFACEADDPOINT <surface>[, <x>, <y>, <z>] | [[Commands/surfaceaddpoint]] |
| `SURFACECREATE` | `SFCREATE` | Create a surface from point groups: SURFACECREATE <name>, <group>[, <group>…] | [[Commands/surfacecreate]] |
| `SURFACECREATECORR` | `SFCORR` | Create a corridor surface: SURFACECREATECORR <name> | [[Commands/surfacecreatecorr]] |
| `SURFACECREATEGRID` | `SFGRID` | Create a grid surface: SURFACECREATEGRID <name>, ox, oy, sx, sy, cols, rows[, z…] | [[Commands/surfacecreategrid]] |
| `SURFACECREATEVOLGRID` | `SFVOLGRID` | Grid volume surface: SURFACECREATEVOLGRID <name>, <base>, <comparison> | [[Commands/surfacecreatevolgrid]] |
| `SURFACEDELETE` | `SFDELETE` | Delete a surface: SURFACEDELETE <name> | [[Commands/surfacedelete]] |
| `SURFACEDELPOINT` | `SFDELPT` | Delete nearest TIN definition point: SURFACEDELPOINT <surface>[, <x>, <y>] | [[Commands/surfacedelpoint]] |
| `SURFACEIMPORTFILE` | `SFIMPORTFILE` | Import a linked point file into the drawing and break the link | [[Commands/surfaceimportfile]] |
| `SURFACELEGEND` | — | Insert a surface analysis legend table | [[Commands/surfacelegend]] |
| `SURFACELIST` | `SFLIST` | List every surface and its full definition | [[Commands/surfacelist]] |
| `SURFACEMOVEPOINT` | `SFMOVEPT` | Move a TIN definition point: SURFACEMOVEPOINT <surface>[, <x1>, <y1>, <x2>, <y2>, <z2>] | [[Commands/surfacemovepoint]] |
| `SURFACEREBUILD` | `SFREBUILD` | Rebuild a surface now (all surfaces if no name): SURFACEREBUILD [<name>] | [[Commands/surfacerebuild]] |
| `SURFACERENAME` | `SFRENAME` | Rename a surface: SURFACERENAME <old>, <new> | [[Commands/surfacerename]] |
| `SURFACESTATS` | `SFSTATS` | Surface statistics: SURFACESTATS [<name>] | [[Commands/surfacestats]] |
| `SURFACEVISIBILITY` | `SURFVIS` | Surface line-of-sight or zone-of-visual-influence analysis | [[Commands/surfacevisibility]] |
| `SURFCROSSBL` | — | List or resolve surface-local breakline crossings | [[Commands/surfcrossbl]] |
| `SURFDELLINE` | `SFDELLINE` | Delete an interior TIN edge: SURFDELLINE <surface>[, <x>, <y>] | [[Commands/surfdelline]] |
| `SURFDRAPE` | — | Drape an image onto a surface: SURFDRAPE <surface>, <image-id> | [[Commands/surfdrape]] |
| `SURFLABEL` | — | Place spot, slope, contour or watershed labels on a surface | [[Commands/surflabel]] |
| `SURFLODHIGH` | — | Set a surface to full viewport detail: SURFLODHIGH <surface> | [[Commands/surflodhigh]] |
| `SURFLODLOW` | — | Set a surface to reduced viewport detail: SURFLODLOW <surface> | [[Commands/surflodlow]] |
| `SURFSTYLE` | `SS` | Surface style editor: contours, triangles, border (REQ-070) | [[Commands/surfstyle]] |
| `SURFSWAPEDGE` | `SFSWAP` | Swap a TIN interior edge: SURFSWAPEDGE <surface>[, <x>, <y>] | [[Commands/surfswapedge]] |
| `UNDESIGNATE` | `UNDES` | Remove one definition item: UNDESIGNATE <surface>, <BREAKLINE\|BOUNDARY\|POINTFILE\|CONTOUR>, <n> | [[Commands/undesignate]] |
| `VOLCSV` | — | Write CSV of volume results: VOLCSV [<path>] | [[Commands/volcsv]] |
| `VOLDASH` | — | Volume Dashboard: live cut/fill/net panel between two surfaces (REQ-073) | [[Commands/voldash]] |
| `VOLREPORT` | — | Insert MTEXT of the last volume report: VOLREPORT [TABLE] | [[Commands/volreport]] |
| `VOLTABLE` | — | Insert a TABLE of the last volume report: VOLTABLE | [[Commands/voltable]] |
| `VOLUMES` | `VOL` | Cut/fill/net volume between two surfaces: VOLUMES <base>, <comparison>[, <clip id>] | [[Commands/volumes]] |
| `VOLUMESURFACE` | `VOLSURF` | Create a TIN volume surface: VOLUMESURFACE <name>, <base>, <comparison> | [[Commands/volumesurface]] |
| `WATERDROP` | `WDROP` | Water-drop path: WATERDROP <name>[, <x>, <y>] \| WATERDROP EXTRACT | [[Commands/waterdrop]] |
| `WATERSHED` | `WSHED` | Watershed basins: WATERSHED [<name>] | [[Commands/watershed]] |

### Paper space and plotting

| Command | Aliases | Description | Details |
|---|---|---|---|
| `LAYOUT` | — | Create, copy, rename or delete paper layouts | [[Commands/layout]] |
| `MSPACE` | `MS` | Edit the model through the selected viewport (floating model space) | [[Commands/mspace]] |
| `MVIEW` | `RECTVIEWPORT`, `RECTVP` | Rectangular paper-space viewport (two clicks) | [[Commands/mview]] |
| `PAGESETUP` | — | Open the page setup for the current layout | [[Commands/pagesetup]] |
| `PLOTSCALE` | `PSCALE` | Set the plot scale | [[Commands/plotscale]] |
| `PSPACE` | `PS` | Return to paper space from a floating viewport | [[Commands/pspace]] |
| `VPMATCHSCALE` | — | Apply a named drawing scale to selected viewports: VPMATCHSCALE 1:50 | [[Commands/vpmatchscale]] |
| `VPSCALE` | — | Set the current viewport's scale: VPSCALE 1:20 | [[Commands/vpscale]] |

### Blocks and attributes

| Command | Aliases | Description | Details |
|---|---|---|---|
| `ATTDEF` | — | Attribute definition (in BEDIT) | [[Commands/attdef]] |
| `ATTEDIT` | — | Edit attribute values on selected inserts | [[Commands/attedit]] |
| `ATTEXT` | — | Extract attributes to the command log / file | [[Commands/attext]] |
| `ATTSYNC` | — | Synchronize attributes from definitions | [[Commands/attsync]] |
| `BACTION` | — | Bind an action to a parameter: BACTION <kind>, <param>[, ox, oy, dx, dy, thresh] | [[Commands/baction]] |
| `BCLOSE` | — | Close the block editor | [[Commands/bclose]] |
| `BCONNECT` | — | Add a connection port (in BEDIT) | [[Commands/bconnect]] |
| `BCONNECTEDIT` | — | Edit or remove a connection port (in BEDIT) | [[Commands/bconnectedit]] |
| `BCONNECTMODE` | — | Add, edit or remove a smart connection mode on a port (in BEDIT) | [[Commands/bconnectmode]] |
| `BEDIT` | — | Open the block editor: BEDIT <name> | [[Commands/bedit]] |
| `BTESTBLOCK` | — | Test the current block, including unsaved edits | [[Commands/btestblock]] |
| `BEDITADD` | — | Add a line to the block being edited: BEDITADD LINE, x1, y1, x2, y2[, visState] | [[Commands/beditadd]] |
| `BGRIP` | — | Dynamic-block grips on the selected insert | [[Commands/bgrip]] |
| `BLOCK` | — | Define a block from the selection: BLOCK <name>, <x>, <y>[, CONVERT\|DELETE\|RETAIN][, <z>] | [[Commands/block]] |
| `BLOCKFAV` | — | Favorite blocks | [[Commands/blockfav]] |
| `BLOCKFITTING` | — | Tag the block being edited as a piping fitting (in BEDIT) | [[Commands/blockfitting]] |
| `BLOCKIMPORT` | — | Import block definitions (.dxf/.dwg/.sat); omit the path to browse | [[Commands/blockimport]] |
| `BLOCKLIB` | `BLOCKBROWSER` | List the drawing block library with previews | [[Commands/blocklib]] |
| `BLOCKLIST` | — | List block definitions | [[Commands/blocklist]] |
| `BLOCKMODEL` | — | Switch to model space | [[Commands/blockmodel]] |
| `BLOCKNEST` | — | Nest one block inside another: BLOCKNEST <host>, <child> | [[Commands/blocknest]] |
| `BLOCKPAPER` | — | Switch to the first paper layout | [[Commands/blockpaper]] |
| `BLOCKRECENT` | — | Recently used blocks | [[Commands/blockrecent]] |
| `BLOCKREDEF` | `REDEFINE` | Redefine a block from the selection: BLOCKREDEF <name>, <baseX>, <baseY>[, <baseZ>] | [[Commands/blockredef]] |
| `BLOCKRENAME` | — | Rename a block definition: BLOCKRENAME <old>, <new> | [[Commands/blockrename]] |
| `BLOCKSEARCH` | — | Search block names | [[Commands/blocksearch]] |
| `BLOCKSTATS` | — | Definition statistics | [[Commands/blockstats]] |
| `BLOCKUNITS` | — | Set a block's units: BLOCKUNITS <name>, <units> | [[Commands/blockunits]] |
| `BPARAM` | — | Add a dynamic-block parameter: BPARAM <name>, <kind>[, <value>] | [[Commands/bparam]] |
| `BSAVE` | — | Save the block being edited | [[Commands/bsave]] |
| `BSAVEAS` | — | Save the edited block under a new name | [[Commands/bsaveas]] |
| `BSETPARAM` | — | Set a parameter on selected references: BSETPARAM <name>, <value> | [[Commands/bsetparam]] |
| `BSETVIS` | — | Set the visibility state of selected references: BSETVIS <state> | [[Commands/bsetvis]] |
| `BVISIBILITY` | — | Add a visibility state: BVISIBILITY <state> | [[Commands/bvisibility]] |
| `COPYCLIP` | — | Copy the selection to the CAD clipboard | [[Commands/copyclip]] |
| `COPYSEL` | — | Copy selected inserts: COPYSEL dx, dy | [[Commands/copysel]] |
| `INSERT` | `I` | Insert a block (dialog); or INSERT <name>, <x>, <y>[, sx, sy, rotDeg[, sz, z]] | [[Commands/insert]] |
| `LIBEXPORT` | — | Export a fitting block to the library: LIBEXPORT <name>[, <path.dwg>] | [[Commands/libexport]] |
| `MAKEBLOCK` | — | Create an empty block definition: MAKEBLOCK <name> | [[Commands/makeblock]] |
| `MIRRORSEL` | — | Mirror selected inserts: MIRRORSEL x0, y0, x1, y1 | [[Commands/mirrorsel]] |
| `MKLINE` | — | Add a line: MKLINE x0, y0, x1, y1 | [[Commands/mkline]] |
| `MOVESEL` | — | Move selected inserts: MOVESEL dx, dy | [[Commands/movesel]] |
| `PASTEBLOCK` | — | Paste clipboard block references: PASTEBLOCK dx, dy | [[Commands/pasteblock]] |
| `PURGE` | `-PURGE` | Purge unused block definitions | [[Commands/purge]] |
| `ROTATESEL` | — | Rotate selected inserts: ROTATESEL x, y, deg | [[Commands/rotatesel]] |
| `SCALESEL` | — | Scale selected inserts: SCALESEL x, y, factor | [[Commands/scalesel]] |
| `SELBLOCK` | — | Select the last block reference | [[Commands/selblock]] |
| `SELLINE` | — | Select the last line | [[Commands/selline]] |
| `WBLOCK` | — | Write a block definition to its own .dwg file | [[Commands/wblock]] |

### Settings and utilities

| Command | Aliases | Description | Details |
|---|---|---|---|
| `ADDDRAWING` | — | Add Drawing to Project: bring an existing drawing and its points into this project | [[Commands/adddrawing]] |
| `DRAWINGSETTINGS` | `EDITDRAWINGSETTINGS` | Drawing Settings: units, scale and the drawing's settings | [[Commands/drawingsettings]] |
| `ELEV` | `UCS` | Elevation new geometry is drawn at (W = world Z 0) | [[Commands/elev]] |
| `GEOMARKLATLONG` | — | Place a Position Marker at a typed latitude and longitude | [[Commands/geomarklatlong]] |
| `GEOMARKPOINT` | — | Place a Position Marker at a picked point (geolocated drawing) | [[Commands/geomarkpoint]] |
| `GEOREORIENTMARKER` | — | Set the geographic marker: a design point, then north | [[Commands/georeorientmarker]] |
| `HELP` | — | Show command help | — |
| `INSUNITS` | — | Show or set the drawing unit | [[Commands/insunits]] |
| `OPENPACK` | — | Open a project you were sent: unpack a .gspack into a folder of its own and open it | [[Commands/openpack]] |
| `OPTIONS` | `OP`, `SETTINGS` | Open the Options dialog | [[Commands/options]] |
| `PACKPROJECT` | — | Share Project: put the whole project in one .gspack file to send | [[Commands/packproject]] |
| `PROJECTHEALTH` | — | Project Health: linked, missing and unsaved files | [[Commands/projecthealth]] |
| `PROJECTSETTINGS` | — | Project Settings: the project's coordinate system, units and defaults | [[Commands/projectsettings]] |
| `TOOLSPACE` | `TS` | Open the Toolspace: TOOLSPACE [PROJECT\|PROSPECTOR\|SETTINGS\|LIST\|CLOSE] | [[Commands/toolspace]] |
| `TURNOVER` | — | Create Turnover: put sheets, drawings and points in one ZIP to send, and record who got what, and when | [[Commands/turnover]] |
| `UNITS` | `UN`, `DDUNITS` | Drawing units: display precision & angle format | [[Commands/units]] |

### Import and reference geometry

| Command | Aliases | Description | Details |
|---|---|---|---|
| `EXPORTLANDXML` | — | Export points, TIN surfaces and feature lines to LandXML 1.2 | [[Commands/exportlandxml]] |
| `EXPORTLAS` | — | Export point clouds to a LAS file | [[Commands/exportlas]] |
| `EXPORTLAZ` | — | Export point clouds to a LAZ file | [[Commands/exportlaz]] |
| `EXPORTPTS` | — | Export point clouds to a PTS file | [[Commands/exportpts]] |
| `EXPORTPTX` | — | Export point clouds to a PTX file | [[Commands/exportptx]] |
| `EXTRACTCENTERLINE` | — | Place a centerline along a scanned pipe, pole or column | [[Commands/extractcenterline]] |
| `IMAGEATTACH` | — | Attach a model-space image: IMAGEATTACH <path>, x, y, width, height, rotation | [[Commands/imageattach]] |
| `IMPORTLANDXML` | — | Import points, TIN surfaces and feature lines from LandXML 1.2 | [[Commands/importlandxml]] |
| `IMPORTMODEL` | `GLTF`, `IMPORT3D` | Import a glTF/GLB 3D model as reference geometry | [[Commands/importmodel]] |
| `PDFATTACH` | `PA` | Attach a PDF underlay | [[Commands/pdfattach]] |
| `PDFSPLIT` | — | Save chosen pages of the open PDF as a new PDF | [[Commands/pdfsplit]] |
| `PDFVIEW` | `PV` | Open a PDF in the built-in viewer (REQ-387) | [[Commands/pdfview]] |
| `POINTCLOUDATTACH` | `IMPORTPOINTCLOUD` | Import a point cloud (E57, PTS, PTX, LAS or LAZ) as reference geometry | [[Commands/pointcloudattach]] |
| `POINTCLOUDCLASS` | `PCCLASS` | Give scan points a class, by rectangle, polygon or box | [[Commands/pointcloudclass]] |
| `POINTCLOUDCLASSES` | `PCCLASSES` | Show, hide and color scan points by class | [[Commands/pointcloudclasses]] |
| `POINTCLOUDCLIP` | `PCCLIP` | Show only part of a point cloud: rectangle, polygon or 3D box | [[Commands/pointcloudclip]] |
| `POINTCLOUDCLASH` | `PCCLASH` | List what of the design runs into a scan or comes too close to it | [[Commands/pointcloudclash]] |
| `POINTCLOUDCOMPARE` | `PCCOMPARE` | Color a scan by how far it is from a surface, solids or pipes, with a report | [[Commands/pointcloudcompare]] |
| `POINTCLOUDEDGE` | `PCEDGE` | Follow a curb, a pavement edge or a break in the ground in a scan | [[Commands/pointcloudedge]] |
| `POINTCLOUDFACE` | `PCFACE` | Outline a flat face in a scan, and draw where faces meet | [[Commands/pointcloudface]] |
| `POINTCLOUDFIT` | `PCFIT` | Move a scan onto control points or onto another scan, with a report | [[Commands/pointcloudfit]] |
| `POINTCLOUDFLANGE` | `PCFLANGE` | Place a standard flange or nozzle on a scanned one | [[Commands/pointcloudflange]] |
| `POINTCLOUDGRID` | `PCGRID` | Make survey points from a scan at the crossings of a grid | [[Commands/pointcloudgrid]] |
| `POINTCLOUDGROUND` | `PCGROUND` | Find the ground in a scan | [[Commands/pointcloudground]] |
| `POINTCLOUDPIPE` | `PCPIPE` | Follow a scanned pipe and draw it as a pipe run with its flanges | [[Commands/pointcloudpipe]] |
| `POINTCLOUDPOINT` | `PCPOINT` | Make a survey point at each scan point clicked | [[Commands/pointcloudpoint]] |
| `POINTCLOUDPOLE` | `PCPOLE` | Measure a scanned pole, tree or sign, draw it and put a survey point at its foot | [[Commands/pointcloudpole]] |
| `POINTCLOUDSLICE` | `PCSLICE` | Show only a thin slice of the scans, to draw on | [[Commands/pointcloudslice]] |
| `POINTCLOUDSTEEL` | `PCSTEEL` | Find the AISC or European shape of a scanned member and draw it | [[Commands/pointcloudsteel]] |
| `POINTCLOUDSTRAY` | `PCSTRAY` | Find stray scan points, mark them as Noise and hide them | [[Commands/pointcloudstray]] |
| `POINTCLOUDSURFACE` | `PCSURFACE` | Make a surface from a scan and keep the two linked | [[Commands/pointcloudsurface]] |
| `POINTCLOUDTANK` | `PCTANK` | Measure a scanned tank or vessel, with its volume by height, and draw it | [[Commands/pointcloudtank]] |
| `POINTCLOUDTHIN` | `PCTHIN` | Thin a point cloud to one point in each cube of a size | [[Commands/pointcloudthin]] |
| `POINTCLOUDUNCLIP` | `PCUNCLIP` | Take off the last clip, or all of them | [[Commands/pointcloudunclip]] |

### Diagnostics

| Command | Aliases | Description |
|---|---|---|
| `BENCH` | — | REQ-100 frame-budget benchmark: BENCH [segments] \| BENCH SURFACE [points] \| BENCH MESH [triangles] \| BENCH SOLID [count] |
| `PERFHUD` | `FRAMESTATS` | Toggle the frame-time overlay |
| `PIPEPERF` | — | Live pipe-routing timing profile |

---

## Alphabetical index

| Command | Aliases | Page |
|---|---|---|
| `3DMOVE` | — | [[Commands/3dmove]] |
| `3DPOLY` | `3DP`, `3DPOLYLINE` | [[Commands/3dpoly]] |
| `3DROTATE` | — | [[Commands/3drotate]] |
| `3DSCALE` | — | [[Commands/3dscale]] |
| `ADDDRAWING` | — | [[Commands/adddrawing]] |
| `ALIGN` | `AL` | [[Commands/align]] |
| `ALIGNMENT` | `CREATEALIGNMENT`, `CREATEALIGNMENTLAYOUT` | [[Commands/alignment]] |
| `ALIGNMENTADD` | — | [[Commands/alignmentadd]] |
| `ALIGNMENTBEARING` | — | [[Commands/alignmentbearing]] |
| `ALIGNMENTCONTINUITY` | — | [[Commands/alignmentcontinuity]] |
| `ALIGNMENTCURVESETTINGS` | — | [[Commands/alignmentcurvesettings]] |
| `ALIGNMENTDELETE` | — | [[Commands/alignmentdelete]] |
| `ALIGNMENTMETA` | — | [[Commands/alignmentmeta]] |
| `BACTION` | — | [[Commands/baction]] |
| `BCONNECT` | — | [[Commands/bconnect]] |
| `BCONNECTEDIT` | — | [[Commands/bconnectedit]] |
| `BCONNECTMODE` | — | [[Commands/bconnectmode]] |
| `BEDITADD` | — | [[Commands/beditadd]] |
| `BGRIP` | — | [[Commands/bgrip]] |
| `BLOCKFITTING` | — | [[Commands/blockfitting]] |
| `BLOCKNEST` | — | [[Commands/blocknest]] |
| `BLOCKREDEF` | `REDEFINE` | [[Commands/blockredef]] |
| `BLOCKRENAME` | — | [[Commands/blockrename]] |
| `BLOCKUNITS` | — | [[Commands/blockunits]] |
| `BPARAM` | — | [[Commands/bparam]] |
| `BSETPARAM` | — | [[Commands/bsetparam]] |
| `BSETVIS` | — | [[Commands/bsetvis]] |
| `BVISIBILITY` | — | [[Commands/bvisibility]] |
| `CENTERLINE` | — | [[Commands/centerline]] |
| `CENTERMARK` | — | [[Commands/centermark]] |
| `CHPROP` | — | [[Commands/chprop]] |
| `CREATEDATASHORTCUT` | — | [[Commands/createdatashortcut]] |
| `CREATEPROFILEFROMSURFACE` | — | [[Commands/createprofilefromsurface]] |
| `CREATESURFACEREFERENCE` | — | [[Commands/createsurfacereference]] |
| `CREATEVIEWFRAMES` | — | [[Commands/createviewframes]] |
| `CREATESHEETS` | — | [[Commands/createsheets]] |
| `CREATESAMPLELINES` | — | [[Commands/createsamplelines]] |
| `CREATESECTIONSHEETS` | — | [[Commands/createsectionsheets]] |
| `CREATEDESIGNPROFILE` | — | [[Commands/createdesignprofile]] |
| `DRAIN` | — | [[Commands/drain]] |
| `DRAPE` | — | [[Commands/drape]] |
| `DRAPELINKS` | — | [[Commands/drapelinks]] |
| `DRAWINGSETTINGS` | `EDITDRAWINGSETTINGS` | [[Commands/drawingsettings]] |
| `EDITALIGNMENTSTYLE` | — | [[Commands/editalignmentstyle]] |
| `EXPORTLANDXML` | — | [[Commands/exportlandxml]] |
| `EXPORTLAS` | — | [[Commands/exportlas]] |
| `EXPORTLAZ` | — | [[Commands/exportlaz]] |
| `EXPORTPTS` | — | [[Commands/exportpts]] |
| `EXPORTPTX` | — | [[Commands/exportptx]] |
| `EXTRACTCENTERLINE` | — | [[Commands/extractcenterline]] |
| `GEOMARKLATLONG` | — | [[Commands/geomarklatlong]] |
| `GEOMARKPOINT` | — | [[Commands/geomarkpoint]] |
| `GEOREORIENTMARKER` | — | [[Commands/georeorientmarker]] |
| `GRADING` | `GRD` | [[Commands/grading]] |
| `GRADINGGROUP` | — | [[Commands/gradinggroup]] |
| `GRADINGINFILL` | — | [[Commands/gradinginfill]] |
| `GRADINGOPTIMIZE` | — | [[Commands/gradingoptimize]] |
| `GRADINGRULE` | — | [[Commands/gradingrule]] |
| `IMAGEATTACH` | — | [[Commands/imageattach]] |
| `IMPORTLANDXML` | — | [[Commands/importlandxml]] |
| `INSUNITS` | — | [[Commands/insunits]] |
| `LAYMCUR` | — | [[Commands/laymcur]] |
| `LAYOUT` | — | [[Commands/layout]] |
| `LIBEXPORT` | — | [[Commands/libexport]] |
| `MASSPROP` | `MASSPROPERTIES`, `SOLIDMASSPROP`, `MASSP` | [[Commands/massprop]] |
| `MATCHPROP` | `MA`, `PAINTER` | [[Commands/matchprop]] |
| `MOVETOSURFACE` | — | [[Commands/movetosurface]] |
| `MSTY` | `MLEADERSTYLE`, `MLSTY` | [[Commands/msty]] |
| `OPENPACK` | — | [[Commands/openpack]] |
| `PACKPROJECT` | — | [[Commands/packproject]] |
| `PADSOLID` | `PAD` | [[Commands/padsolid]] |
| `PAGESETUP` | — | [[Commands/pagesetup]] |
| `PDFSPLIT` | — | [[Commands/pdfsplit]] |
| `PERFHUD` | `FRAMESTATS` | [[Commands/perfhud]] |
| `PIPECATALOG` | `PCAT` | [[Commands/pipecatalog]] |
| `PIPEFIT` | `PFIT` | [[Commands/pipefit]] |
| `PIPEJOIN` | `PJOIN` | [[Commands/pipejoin]] |
| `PIPEPALETTE` | `PIPEPAL` | [[Commands/pipepalette]] |
| `PIPEPERF` | — | [[Commands/pipeperf]] |
| `PIPEPROP` | `PPROP` | [[Commands/pipeprop]] |
| `PIPERUN` | `PIPE` | [[Commands/piperun]] |
| `PIPESPLIT` | `PSPLIT` | [[Commands/pipesplit]] |
| `PIPESYS` | `PIPENET`, `PIPINGSYSTEM` | [[Commands/pipesys]] |
| `POINTCLOUDATTACH` | `IMPORTPOINTCLOUD` | [[Commands/pointcloudattach]] |
| `POINTCLOUDCLASS` | `PCCLASS` | [[Commands/pointcloudclass]] |
| `POINTCLOUDCLASSES` | `PCCLASSES` | [[Commands/pointcloudclasses]] |
| `POINTCLOUDCLIP` | `PCCLIP` | [[Commands/pointcloudclip]] |
| `POINTCLOUDCLASH` | `PCCLASH` | [[Commands/pointcloudclash]] |
| `POINTCLOUDCOMPARE` | `PCCOMPARE` | [[Commands/pointcloudcompare]] |
| `POINTCLOUDEDGE` | `PCEDGE` | [[Commands/pointcloudedge]] |
| `POINTCLOUDFACE` | `PCFACE` | [[Commands/pointcloudface]] |
| `POINTCLOUDFIT` | `PCFIT` | [[Commands/pointcloudfit]] |
| `POINTCLOUDFLANGE` | `PCFLANGE` | [[Commands/pointcloudflange]] |
| `POINTCLOUDGRID` | `PCGRID` | [[Commands/pointcloudgrid]] |
| `POINTCLOUDGROUND` | `PCGROUND` | [[Commands/pointcloudground]] |
| `POINTCLOUDPIPE` | `PCPIPE` | [[Commands/pointcloudpipe]] |
| `POINTCLOUDPOINT` | `PCPOINT` | [[Commands/pointcloudpoint]] |
| `POINTCLOUDPOLE` | `PCPOLE` | [[Commands/pointcloudpole]] |
| `POINTCLOUDSLICE` | `PCSLICE` | [[Commands/pointcloudslice]] |
| `POINTCLOUDSTEEL` | `PCSTEEL` | [[Commands/pointcloudsteel]] |
| `POINTCLOUDSTRAY` | `PCSTRAY` | [[Commands/pointcloudstray]] |
| `POINTCLOUDSURFACE` | `PCSURFACE` | [[Commands/pointcloudsurface]] |
| `POINTCLOUDTANK` | `PCTANK` | [[Commands/pointcloudtank]] |
| `POINTCLOUDTHIN` | `PCTHIN` | [[Commands/pointcloudthin]] |
| `POINTCLOUDUNCLIP` | `PCUNCLIP` | [[Commands/pointcloudunclip]] |
| `PROFILEPVI` | — | [[Commands/profilepvi]] |
| `PROFILEDELPVI` | — | [[Commands/profiledelpvi]] |
| `PROFILEQUERY` | — | [[Commands/profilequery]] |
| `PROFILELIST` | — | [[Commands/profilelist]] |
| `PROFILEDELETE` | — | [[Commands/profiledelete]] |
| `ALIGNMENTDETACH` | — | [[Commands/alignmentdetach]] |
| `ALIGNMENTDISTANCE` | — | [[Commands/alignmentdistance]] |
| `ALIGNMENTCHECKSET` | — | [[Commands/alignmentcheckset]] |
| `ALIGNMENTCRITERIA` | — | [[Commands/alignmentcriteria]] |
| `ALIGNMENTSPEED` | — | [[Commands/alignmentspeed]] |
| `ALIGNMENTCHECK` | — | [[Commands/alignmentcheck]] |
| `ALIGNMENTEDIT` | — | [[Commands/alignmentedit]] |
| `ALIGNMENTINSERT` | — | [[Commands/alignmentinsert]] |
| `ALIGNMENTINTERSECT` | — | [[Commands/alignmentintersect]] |
| `ALIGNMENTINVERSE` | — | [[Commands/alignmentinverse]] |
| `ALIGNMENTLABEL` | — | [[Commands/alignmentlabel]] |
| `ALIGNMENTLABELSET` | — | [[Commands/alignmentlabelset]] |
| `ALIGNMENTLABELSTYLE` | — | [[Commands/alignmentlabelstyle]] |
| `ALIGNMENTLAYOUT` | — | [[Commands/alignmentlayout]] |
| `ALIGNMENTLIST` | — | [[Commands/alignmentlist]] |
| `ALIGNMENTLOCK` | — | [[Commands/alignmentlock]] |
| `ALIGNMENTPROPS` | — | [[Commands/alignmentprops]] |
| `ALIGNMENTREMOVE` | — | [[Commands/alignmentremove]] |
| `ALIGNMENTREPORT` | — | [[Commands/alignmentreport]] |
| `ALIGNMENTSTATION` | — | [[Commands/alignmentstation]] |
| `ALIGNMENTSTYLE` | — | [[Commands/alignmentstyle]] |
| `ALIGNMENTSURFACE` | — | [[Commands/alignmentsurface]] |
| `ALIGNMENTTABLE` | — | [[Commands/alignmenttable]] |
| `ARC` | — | [[Commands/arc]] |
| `AREA` | `AA` | [[Commands/area]] |
| `ARRAY` | `AR` | [[Commands/array]] |
| `ATTDEF` | — | [[Commands/attdef]] |
| `ATTEDIT` | — | [[Commands/attedit]] |
| `ATTEXT` | — | [[Commands/attext]] |
| `ATTSYNC` | — | [[Commands/attsync]] |
| `BCLOSE` | — | [[Commands/bclose]] |
| `BEDIT` | — | [[Commands/bedit]] |
| `BENCH` | — | [[Commands/bench]] |
| `BLOCK` | — | [[Commands/block]] |
| `BLOCKFAV` | — | [[Commands/blockfav]] |
| `BLOCKIMPORT` | — | [[Commands/blockimport]] |
| `BLOCKLIB` | `BLOCKBROWSER` | [[Commands/blocklib]] |
| `BLOCKLIST` | — | [[Commands/blocklist]] |
| `BLOCKMODEL` | — | [[Commands/blockmodel]] |
| `BLOCKPAPER` | — | [[Commands/blockpaper]] |
| `BLOCKRECENT` | — | [[Commands/blockrecent]] |
| `BLOCKSEARCH` | — | [[Commands/blocksearch]] |
| `BLOCKSTATS` | — | [[Commands/blockstats]] |
| `BOX` | — | [[Commands/box]] |
| `BREAK` | `BR` | [[Commands/break]] |
| `BSAVE` | — | [[Commands/bsave]] |
| `BSAVEAS` | — | [[Commands/bsaveas]] |
| `CATCHMENT` | `CATCH` | [[Commands/catchment]] |
| `CHAMFER` | `CHA` | [[Commands/chamfer]] |
| `CIRCLE` | `C` | [[Commands/circle]] |
| `CONE` | — | [[Commands/cone]] |
| `COPY` | `CP` | [[Commands/copy]] |
| `COPYCLIP` | — | [[Commands/copyclip]] |
| `COPYSEL` | — | [[Commands/copysel]] |
| `CREATEALIGNMENTFROMOBJECTS` | `CREATEALIGNMENTENTITIES` | [[Commands/createalignmentfromobjects]] |
| `CREATEPOINTS` | `CRTPTS` | [[Commands/createpoints]] |
| `CROSSHAIR3D` | `CURSOR3D`, `XHAIR3D` | [[Commands/crosshair3d]] |
| `CYLINDER` | `CYL` | [[Commands/cylinder]] |
| `DELETE` | `DEL` | [[Commands/delete]] |
| `DESIGNATEBOUNDARY` | `DBD` | [[Commands/designateboundary]] |
| `DESIGNATEBREAKLINE` | `DBL` | [[Commands/designatebreakline]] |
| `DESIGNATECONTOUR` | `DCON` | [[Commands/designatecontour]] |
| `DIMALIGNED` | `DAL` | [[Commands/dimaligned]] |
| `DIMANGULAR` | `DAN` | [[Commands/dimangular]] |
| `DIMLINEAR` | `DLI` | [[Commands/dimlinear]] |
| `DIMSTY` | `DIMSTYLE`, `DSTY` | [[Commands/dimsty]] |
| `DIST` | `DI` | [[Commands/dist]] |
| `DIVIDE` | `DIV` | [[Commands/divide]] |
| `EDITALIGNMENT` | — | [[Commands/editalignment]] |
| `ELEV` | `UCS` | [[Commands/elev]] |
| `ELLIPSE` | `EL` | [[Commands/ellipse]] |
| `EXPLODE` | `X` | [[Commands/explode]] |
| `EXPORTPOINTS` | `EXPPTS` | [[Commands/exportpoints]] |
| `EXTEND` | `EX` | [[Commands/extend]] |
| `EXTRACT` | — | [[Commands/extract]] |
| `EXTRUDE` | `EXT` | [[Commands/extrude]] |
| `FEATURELINE` | `FL` | [[Commands/featureline]] |
| `FEATURELINEFROMALIGNMENT` | — | [[Commands/featurelinefromalignment]] |
| `FEATURELINELIST` | `FLLIST` | [[Commands/featurelinelist]] |
| `FILLET` | `F` | [[Commands/fillet]] |
| `FINDOUTLIERS` | — | [[Commands/findoutliers]] |
| `FLELEV` | — | [[Commands/flelev]] |
| `FLELEVEDIT` | — | [[Commands/flelevedit]] |
| `FOV` | `LENS` | [[Commands/fov]] |
| `GETPOINTFROMSTATIONOFFSET` | — | [[Commands/getpointfromstationoffset]] |
| `GETSTATIONOFFSET` | — | [[Commands/getstationoffset]] |
| `GIZMO` | — | [[Commands/gizmo]] |
| `HATCH` | `H`, `BHATCH` | [[Commands/hatch]] |
| `HELP` | — | [[Commands/help]] |
| `HIDEOBJECTS` | — | [[Commands/hideobjects]] |
| `ID` | — | [[Commands/id]] |
| `IMPORTMODEL` | `GLTF`, `IMPORT3D` | [[Commands/importmodel]] |
| `IMPORTPOINTS` | `IMPPTS` | [[Commands/importpoints]] |
| `INSERT` | `I` | [[Commands/insert]] |
| `INTERSECT` | `IN` | [[Commands/intersect]] |
| `INVERSE` | `INV` | [[Commands/inverse]] |
| `ISOLATEOBJECTS` | `ISOLATE` | [[Commands/isolateobjects]] |
| `ISOLINES` | — | [[Commands/isolines]] |
| `JOIN` | `J` | [[Commands/join]] |
| `LAYER` | `LA` | [[Commands/layer]] |
| `LEADER` | `LE` | [[Commands/leader]] |
| `LENGTHEN` | `LEN` | [[Commands/lengthen]] |
| `LINE` | `L` | [[Commands/line]] |
| `LIST` | `LI` | [[Commands/list]] |
| `LOFT` | `LFT` | [[Commands/loft]] |
| `MAKEBLOCK` | — | [[Commands/makeblock]] |
| `MEASURE` | `ME` | [[Commands/measure]] |
| `MIRROR` | `MI` | [[Commands/mirror]] |
| `MIRRORSEL` | — | [[Commands/mirrorsel]] |
| `MKLINE` | — | [[Commands/mkline]] |
| `MLEADER` | `ML` | [[Commands/mleader]] |
| `MOVE` | `M` | [[Commands/move]] |
| `MOVESEL` | — | [[Commands/movesel]] |
| `MSPACE` | `MS` | [[Commands/mspace]] |
| `MTEXT` | `MT` | [[Commands/mtext]] |
| `MVIEW` | `RECTVIEWPORT`, `RECTVP` | [[Commands/mview]] |
| `OFFSET` | `O` | [[Commands/offset]] |
| `OFFSETALIGNMENT` | — | [[Commands/offsetalignment]] |
| `OPTIONS` | `OP`, `SETTINGS` | [[Commands/options]] |
| `ORBIT` | `3DORBIT`, `3DO` | [[Commands/orbit]] |
| `OVERKILL` | `OK` | [[Commands/overkill]] |
| `PAN` | `P` | [[Commands/pan]] |
| `PASTE` | — | [[Commands/paste]] |
| `PASTEBLOCK` | — | [[Commands/pasteblock]] |
| `PASTEORIG` | `PO` | [[Commands/pasteorig]] |
| `PDFATTACH` | `PA` | [[Commands/pdfattach]] |
| `PDFVIEW` | `PV` | [[Commands/pdfview]] |
| `PEDIT` | `PE` | [[Commands/pedit]] |
| `PDMODE` | — | [[Commands/pdmode]] |
| `PDSIZE` | — | [[Commands/pdsize]] |
| `PERSPECTIVE` | `PROJECTION`, `PERSP` | [[Commands/perspective]] |
| `PLAN` | — | [[Commands/plan]] |
| `PLOTSCALE` | `PSCALE` | [[Commands/plotscale]] |
| `POINT` | — | [[Commands/point]] |
| `POLYLINE` | `PL`, `PLINE` | [[Commands/polyline]] |
| `POLYSOLID` | `PSOLID` | [[Commands/polysolid]] |
| `PRESSPULL` | `PP` | [[Commands/presspull]] |
| `PROFILEVIEW` | — | [[Commands/profileview]] |
| `PROJECTHEALTH` | — | [[Commands/projecthealth]] |
| `PROJECTSETTINGS` | — | [[Commands/projectsettings]] |
| `PSPACE` | `PS` | [[Commands/pspace]] |
| `PURGE` | `-PURGE` | [[Commands/purge]] |
| `PYRAMID` | `PYR` | [[Commands/pyramid]] |
| `QUICKPROFILE` | `QPROF` | [[Commands/quickprofile]] |
| `QUICKSELECT` | `QS` | [[Commands/quickselect]] |
| `RECT` | `RECTANG`, `RECTANGLE` | [[Commands/rect]] |
| `REDO` | — | [[Commands/redo]] |
| `REGEN` | `RE` | [[Commands/regen]] |
| `REVCLOUD` | — | [[Commands/revcloud]] |
| `REVERSEALIGNMENT` | `REVERSEALIGNDIRECTION` | [[Commands/reversealignment]] |
| `REVOLVE` | `REV` | [[Commands/revolve]] |
| `ROTATE` | `RO` | [[Commands/rotate]] |
| `ROTATESEL` | — | [[Commands/rotatesel]] |
| `SCALE` | `SC` | [[Commands/scale]] |
| `SCALESEL` | — | [[Commands/scalesel]] |
| `SECTION` | — | [[Commands/section]] |
| `SECTIONCLIP` | `SCLIP`, `CLIP` | [[Commands/sectionclip]] |
| `SECTIONPLANE` | `SPLANE` | [[Commands/sectionplane]] |
| `SELBLOCK` | — | [[Commands/selblock]] |
| `SELECT` | — | [[Commands/select]] |
| `SELECTSIMILAR` | `SESIM` | [[Commands/selectsimilar]] |
| `SELLINE` | — | [[Commands/selline]] |
| `SLICE` | `SL` | [[Commands/slice]] |
| `SOLIDCHECK` | `SCHECK` | [[Commands/solidcheck]] |
| `SOLIDLIST` | `SOLIDS` | [[Commands/solidlist]] |
| `SPHERE` | `SPH` | [[Commands/sphere]] |
| `SPLINE` | `SPL` | [[Commands/spline]] |
| `STATIONFORMAT` | — | [[Commands/stationformat]] |
| `STRETCH` | `S` | [[Commands/stretch]] |
| `STYLE` | `ST`, `DDSTYLE` | [[Commands/style]] |
| `SUBTRACT` | `SU` | [[Commands/subtract]] |
| `SURFACEADDFILE` | `SFADDFILE` | [[Commands/surfaceaddfile]] |
| `SURFACEADDPOINT` | `SFADDPT` | [[Commands/surfaceaddpoint]] |
| `SURFACECREATE` | `SFCREATE` | [[Commands/surfacecreate]] |
| `SURFACECREATECORR` | `SFCORR` | [[Commands/surfacecreatecorr]] |
| `SURFACECREATEGRID` | `SFGRID` | [[Commands/surfacecreategrid]] |
| `SURFACECREATEVOLGRID` | `SFVOLGRID` | [[Commands/surfacecreatevolgrid]] |
| `SURFACEDELETE` | `SFDELETE` | [[Commands/surfacedelete]] |
| `SURFACEDELPOINT` | `SFDELPT` | [[Commands/surfacedelpoint]] |
| `SURFACEIMPORTFILE` | `SFIMPORTFILE` | [[Commands/surfaceimportfile]] |
| `SURFACELEGEND` | — | [[Commands/surfacelegend]] |
| `SURFACELIST` | `SFLIST` | [[Commands/surfacelist]] |
| `SURFACEMOVEPOINT` | `SFMOVEPT` | [[Commands/surfacemovepoint]] |
| `SURFACEREBUILD` | `SFREBUILD` | [[Commands/surfacerebuild]] |
| `SURFACERENAME` | `SFRENAME` | [[Commands/surfacerename]] |
| `SURFACESTATS` | `SFSTATS` | [[Commands/surfacestats]] |
| `SURFACEVISIBILITY` | `SURFVIS` | [[Commands/surfacevisibility]] |
| `SURFCROSSBL` | — | [[Commands/surfcrossbl]] |
| `SURFDELLINE` | `SFDELLINE` | [[Commands/surfdelline]] |
| `SURFDRAPE` | — | [[Commands/surfdrape]] |
| `SURFELEV` | `SE` | [[Commands/surfelev]] |
| `SURFLABEL` | — | [[Commands/surflabel]] |
| `SURFLODHIGH` | — | [[Commands/surflodhigh]] |
| `SURFLODLOW` | — | [[Commands/surflodlow]] |
| `SURFSTYLE` | `SS` | [[Commands/surfstyle]] |
| `SURFSWAPEDGE` | `SFSWAP` | [[Commands/surfswapedge]] |
| `SWEEP` | `SWP` | [[Commands/sweep]] |
| `TABLESTYLE` | `TSTY` | [[Commands/tablestyle]] |
| `TEXT` | — | [[Commands/text]] |
| `TOOLSPACE` | `TS` | [[Commands/toolspace]] |
| `TORUS` | `TOR` | [[Commands/torus]] |
| `LSAEDITOR` | `LSA`, `TRAVERSE`, `TRAV`, `TRAVERSEEDITOR` | [[Commands/traverse]] |
| `TRIM` | `TR` | [[Commands/trim]] |
| `TRIMSTATE` | — | [[Commands/trimstate]] |
| `TURNOVER` | — | [[Commands/turnover]] |
| `UCS` | — | [[Commands/ucs]] |
| `UCSFOLLOW` | — | [[Commands/ucsfollow]] |
| `UNDESIGNATE` | `UNDES` | [[Commands/undesignate]] |
| `UNDO` | — | [[Commands/undo]] |
| `UNION` | `UNI` | [[Commands/union]] |
| `UNISOLATEOBJECTS` | `UNISOLATE` | [[Commands/unisolateobjects]] |
| `UNITS` | `UN`, `DDUNITS` | [[Commands/units]] |
| `VIEW` | `V`, `DDVIEW` | [[Commands/view]] |
| `VIEWFRAMEDELETE` | — | [[Commands/viewframedelete]] |
| `VIEWPOINTS` | `VWPTS` | [[Commands/viewpoints]] |
| `VISUALSTYLE` | `VS`, `VSCURRENT` | [[Commands/visualstyle]] |
| `VOLCSV` | — | [[Commands/volcsv]] |
| `VOLDASH` | — | [[Commands/voldash]] |
| `VOLREPORT` | — | [[Commands/volreport]] |
| `VOLTABLE` | — | [[Commands/voltable]] |
| `VOLUMES` | `VOL` | [[Commands/volumes]] |
| `VOLUMESURFACE` | `VOLSURF` | [[Commands/volumesurface]] |
| `VPFREEZE` | `VPF` | [[Commands/vpfreeze]] |
| `VPMATCHSCALE` | — | [[Commands/vpmatchscale]] |
| `VPSCALE` | — | [[Commands/vpscale]] |
| `VPTHAW` | `VPT` | [[Commands/vpthaw]] |
| `WATERDROP` | `WDROP` | [[Commands/waterdrop]] |
| `WATERSHED` | `WSHED` | [[Commands/watershed]] |
| `WBLOCK` | — | [[Commands/wblock]] |
| `WEDGE` | `WE` | [[Commands/wedge]] |
| `ZOOM` | `Z` | [[Commands/zoom]] |
| `ZOOMEXTENTS` | `ZE` | [[Commands/zoomextents]] |
| `ZOOMWINDOW` | `ZW` | [[Commands/zoomwindow]] |

---

## Commands that accept arguments on one line

Most commands prompt step by step. These also accept everything on a single line:

| Form | Effect |
|---|---|
| `TRIMSTATE 1` | Sets the value without prompting |
| `ELEV 125.4` | Sets the work-plane elevation |
| `ELEV W` / `UCS W` | Returns to the world XY plane |
| `VS SHADED` | Sets the visual style (`2D`, `HIDDEN`, `SHADED`) |
| `PSCALE 50` | Sets the plot scale to 1 plotted inch = 50 model units |
| `IMPORTMODEL "C:\path\model.glb" 0.0833 100 200 0` | Path, unit scale, then insertion X Y Z |
| `BENCH 250000 900` | Segment count and frame count |

Typing the bare command instead opens the prompt or a file dialog.

---

## Features with no command

Some things are only reachable from the interface:

| Feature | Where |
|---|---|
| New / Open / Save / Save As | **File** menu, `Ctrl+S` runs `QSAVE` |
| Import and Export DXF / DWG | **File** menu |
| Undo / Redo | `Ctrl+Z` / `Ctrl+Shift+Z`, Edit menu, ribbon |
| Copy / Paste to clipboard | `Ctrl+C` / `Ctrl+V`, Edit menu, ribbon |
| Options | **View → Settings…** |
| Plot and Batch Plot | **Layout ribbon** in paper space |
| Page Setup Manager, Viewports, Move or Copy layout | Right-click a layout tab |
| LSA Editor | Ribbon **Survey → LSA Editor** (`LSAEDITOR`) |
| Point Groups, Surfaces | Ribbon **Survey → Groups / Surfaces** |
| Selection panel | Status bar **SEL** |
| Select similar, Clear selection | Right-click in the viewport with a selection |
