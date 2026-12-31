# Import and Export

| Format | Import | Export | Where |
|---|---|---|---|
| **DWG** — GoSurvey drawing | ✔ | ✔ | File → Open / Save |
| **DXF** (ASCII) | ✔ | ✔ | File → Import DXF… / Export DXF… |
| **DWG** | ✔ | ✔ | File → Import DWG… / Export DWG… |
| **CSV** — survey points | ✔ | ✔ | `IMPORTPOINTS` / `EXPORTPOINTS` |
| **Excel `.xlsx`, Google Sheets `.csv`, Carlson `.fld`, Civil 3D `.fdb_x`/`.f2f_x`/Desc Keys, GoSurvey `.json`** — Field-to-Finish code libraries & template sets | ✔ | ✔ *(`.xlsx`, `.csv`, `.json`)* | `F2FLIBRARY` / `F2FTEMPLATE` → Import… / Export… |
| **JSON** — survey point database | ✔ | ✔ | Viewpoints / Create points panel |
| **FBK** — Autodesk Field Book | ✔ | — | Traverse Editor → Import .fbk… |
| **STAR\*NET .dat** — MicroSurvey raw data | ✔ | — | Traverse Editor → Import StarNet .dat… |
| **RW5** — Carlson/SurvCE/SurvPC/TDS raw data | ✔ | — | Traverse Editor → Import RW5… |
| **JobXML** — Trimble raw field data | ✔ | — | Traverse Editor → Import JobXML… |
| **.gstrav** — GoSurvey traverse | ✔ | ✔ | Traverse Editor → Save / Load… |
| **PDF** | ✔ *(as underlay)* | ✔ *(as a plot)* | `PDFATTACH` / Layout ribbon → Plot |
| **LandXML 1.2** — points, TIN surfaces, feature lines | ✔ | ✔ | Insert → Import → LandXML / Output → Export → Export to LandXML; `IMPORTLANDXML` / `EXPORTLANDXML` |
| **glTF / GLB** | ✔ | — | `IMPORTMODEL` |
| **STL** | ✔ | — | `IMPORTMODEL` |

---

## DXF

Use `OPEN` to open an ASCII DXF as a drawing. The `SAVE` and `SAVEAS` dialogs offer AutoCAD 2018 ASCII DXF. With `FILEDIA` at `0`, enter `DXF` at the format prompt. `SAVEAS` makes the DXF current, so subsequent `QSAVE` commands write to it. DXF can omit GoSurvey-specific drawing data. Save to DWG to retain the complete drawing.

The main exchange route with AutoCAD, Civil 3D, and everything else.

### Export — File → Export DXF…

Writes **ASCII DXF tagged AC1032** (AutoCAD 2018 class).

Paper-space viewport state round-trips using native CAD viewport data, including its camera,
view direction, visual style, frozen layers and layer color overrides, UCS, lock/on-off state, and
independent annotative scale. DXF export uses the R2018 format so this viewport state is retained.

| Section | Contents |
|---|---|
| **HEADER** | Drawing limits, extents, system variables, `$HANDSEED`, `$INSUNITS` from the `UNITS` insertion-units setting, and — when survey points are present — `$PDMODE` / `$PDSIZE` so POINT entities display as an X |
| **TABLES** | LAYER (with plot-style pointers), VIEW, UCS, VPORT, APPID, DIMSTYLE, BLOCK_RECORD with canonical `*Model_Space` / `*Paper_Space` names |
| **ENTITIES** | Lines, circles, arcs, ellipses and elliptical arcs, polylines, text, mtext, aligned dimensions, with layers, colors, lineweights, hatches, and model-space ownership |
| **OBJECTS** | A minimal named-object dictionary, so hosts like Civil 3D accept the file |

**Survey points** are written as native `POINT` / `AcDbPoint` entities at world coordinates, with
per-point layer and ByLayer colour. Each carries its identity in `GOSURVEY` **XDATA** — point ID,
label style, description — so a GoSurvey DXF round-trips with full survey identity, while any other
DXF reader still sees a plain valid POINT.

**Text** is placed by its baseline, as AutoCAD places it (TEXT group 10), in DXF and DWG alike: in
model space, in blocks and on sheets, so text read from an AutoCAD file lands where AutoCAD shows it.

**Colors, lineweights and layers** survive in both directions. ByLayer and ByBlock objects stay that way, index
colors keep their number, and true colors are written exactly. So is an object's transparency. A layer keeps its color,
linetype, lineweight and plot setting, and stays off, frozen or locked.

**Hatches** keep their pattern, angle and scale in model space, on sheets and inside blocks, and arcs in a hatch's
boundary are followed. A pattern that is not in GoSurvey's pattern library keeps its name but has no lines, and the log
names it.

**Dimensions** in model space, on sheets and in blocks are written as described below.

The log reports `DXF export — wrote <path>`. Anything excluded is stated:
`DXF export — excluded …`.

> Standard DXF exports show dimensions as **lines plus text** in other CAD applications.
> GoSurvey restores editable dimensions when the file still contains its dimension definitions.
> Check the export log for exclusions and see [[Known Limitations]].

### Import — File → Import DXF…

Brings in model-space geometry: lines, circles, arcs, ellipses and elliptical arcs, polylines, and common annotations.

| Behaviour | Detail |
|---|---|
| **Paper space** | Layouts, viewports, and supported sheet entities import in paper inches, including paper `POINT` and `SPLINE`. Unsupported entity types are reported in the log. |
| **Unsupported types** | `N unsupported ENTITIES record(s).` — reported, never silently dropped |
| **No ENTITIES section** | Falls back to the `*MODEL_SPACE` block and says so |
| **Large coordinates** | State-plane values are imported at **full precision**; an internal local origin is set automatically |
| **View** | Zoom extents is applied after import |

The log prints the imported bounding box, and a robust box that excludes outliers, so a stray
entity at a wild coordinate is visible immediately.

**Binary DXF is not supported** — `Binary DXF is not supported — in AutoCAD use Save As → ASCII
DXF.`

### Survey points on DXF import

| Case | Result |
|---|---|
| A `POINT` **with** GoSurvey XDATA | Rebuilt as a survey point with ID, coordinates, elevation, description, layer, and label style; its label is re-linked |
| A `POINT` **without** that XDATA — from another program | Imported as a small snappable **cross marker**, unchanged |

**Importing a DXF keeps the survey points already in the session.** Only the CAD geometry is
replaced. So importing CSV points then a DXF, or a DXF then points, both keep everything.

Reconstructed points are **merged** with the existing ones. Non-colliding IDs are added directly; a
colliding ID opens a prompt to **overwrite** the existing point or **offset** the imported IDs —
`N imported survey point ID(s) conflict with existing points; choose overwrite or offset.`

### Civil 3D

Open the Civil 3D DWG directly to import supported feature lines, including certain sites that
contain a single feature line. They appear under
**Feature Lines** in Toolspace, with their layer, name, description, curves, and elevation points.
For surface-relative points, GoSurvey preserves the source offsets and the saved absolute elevations.
The source surface is recorded for reference, and its later changes do not update the feature line.

The import log identifies unsupported feature lines and references. GoSurvey omits cached graphics
for unsupported feature lines because Civil 3D can save preview rectangles for objects it hides.

GoSurvey imports visible TIN triangles from Civil 3D DWG surfaces with a supported table layout.
If a surface cannot be read, the import log includes the object revision and the surface name when
available. When the name is unavailable, the log identifies the object by its DWG handle.

Civil 3D **COGO points are custom objects** and are not written as standard DXF entities, so they
cannot be recovered from a plain DXF, no matter which program reads it.

**The route that works:** export the points from Civil 3D as a **PNEZD or PENZD CSV** and use
`IMPORTPOINTS`; use DXF for the linework. Either order is safe.

The same applies to Plant 3D drawings, whose contents are largely `AcPp*` custom objects requiring
Autodesk's object enabler. No third-party reader can reach them.

---

## DWG

- `QSAVE` writes the current DWG. The File menu's **Save** action and Ctrl+S use this command.
- `SAVE` prompts for a DWG destination. For a named drawing it saves a copy and keeps the current drawing open under its original name. For an unnamed drawing it names and saves the current drawing.
- `SAVEAS` prompts for a DWG destination and makes that file the current drawing.
- The save dialog offers the DWG versions supported by GoSurvey's writer. `QSAVE` preserves the version of a named DWG when the writer supports it.
- Set `FILEDIA` to `0` to use command-line prompts for drawing saves that need a destination. At the format prompt, press Enter to keep the default or enter a supported DWG release year. Paths can contain spaces. Enter `~` to open the save dialog, or set `FILEDIA` back to `1` to use dialogs by default.
- Saving a DWG that came from AutoCAD or Civil 3D keeps its units (including US Survey Feet), limits, current layer, annotation scale list and current annotation scale, layout names and AutoCAD's standard visual styles. A polyline drawn on a tilted plane is saved as the same tilted polyline.
- Blocks are saved as blocks, wherever they are turned, tilted, mirrored or stretched, and AutoCAD can explode them.
- Dimension text that AutoCAD stores with formatting codes, such as an angular dimension's `90°01'33"`, opens as the text AutoCAD shows and saves back with the same formatting. Text below the dimension line (`\X`) opens as a second line.
- Supported AutoCAD 2010 and later tables open with their cell text and row and column sizes. Saving a flat imported table as an AutoCAD 2018 DWG keeps it editable. Older DWG formats and DXF use grid lines and cell text.
- An object's transparency, and a layer's, is the same number in GoSurvey and AutoCAD, and ByLayer objects stay ByLayer. A DWG saved by GoSurvey 0.9.0 or older opens with the transparency it had; save it once more so AutoCAD shows it too.
- Saving to an AutoCAD 2018 DWG writes GoSurvey's survey points, built TIN surfaces, alignments, and siteless feature lines as native, editable Civil 3D objects (`AECC_COGO_POINT`, `AECC_TIN_SURFACE`, `AECC_ALIGNMENT`, and `AECC_FEATURE_LINE`). Other Civil 3D object classes (such as pipe networks, point tables, and Civil 3D styles/labels), older DWG formats (R2000–R2013), and DXF exports continue using portable blocks, polylines, meshes, and text.
- Before a save that would lose Civil 3D, AutoCAD Architecture or table data, GoSurvey lists what will be lost, such as `36 feature lines`. **Show Details** gives the exact classes. To keep the original, choose **Cancel** and save under a new name. A drawing restored after a crash gives the same warning, and so do a DXF export, a rebuilt deliverable copy and a drawing that is converted when you add it to a project. The command log records the details after a save.

During Test Block, run `BCLOSE` to return to the block editor and again to return to the drawing before saving.

**File → Import DWG… / Export DWG…**

GoSurvey reads and writes DWG itself. No AutoCAD, ODA File Converter or other program is needed. The one
exception is `IMPORTMODEL` on a `.dwg`, which turns 3D solids into a mesh and needs `accoreconsole.exe`
from an installed AutoCAD, or another converter named by `GOSURVEY_DWG_CONVERTER`.

Anything a DWG cannot hold is listed before the file is written. A failed import names the cause, for example
`is not a DWG file (no AC#### format tag)`.

---

## Survey point CSV

`IMPORTPOINTS` / `IMPPTS` and `EXPORTPOINTS` / `EXPPTS`.

| Preset | Columns |
|---|---|
| `P,N,E,Z,D` | Point ID, northing, easting, Z, description |
| `P,E,N,Z,D` | Point ID, easting, northing, Z, description |
| `N,E,Z` | Northing, easting, Z — IDs assigned on import |
| `E,N,Z` | Easting, northing, Z — IDs assigned on import |

Import gives a live preview, a validation summary, an optional header-row skip, and a per-row
problem report. Export offers the same presets plus an optional header row, and adds a tab to the
**Reports** panel.

CSV coordinates are **world** values, converted into the drawing's frame in double precision.

Full detail: [[Survey Points]]

---

## Survey point JSON

The Create points panel and the Viewpoints table both have **Save** and **Load** buttons that write
and read the whole point database as JSON, defaulting to `gosurvey_points.json`. Useful for moving
a point set between drawings without going through CSV.

---

## FBK — Autodesk Field Book

**Traverse Editor → Import .fbk…**

> *Import an Autodesk Field Book (.fbk) raw data file. Replaces the current traverse with the
> imported stations, backsight and observations.*

**This replaces the current traverse.** Traverse format fixtures are in the repository under `tests/fixtures/`.

Full detail: [[Traverse Editor]]

---

## STAR\*NET, RW5, and JobXML — raw field data

**Traverse Editor → Import StarNet .dat… / Import RW5… / Import JobXML…**

Three more raw-format importers, alongside FBK, each reading a different total-station/GNSS data
logger's own field-data file straight into the Traverse Editor — no manual re-typing of angles and
distances. **STAR\*NET .dat** also carries GPS vector records; **RW5** is one importer covering the
shared record format used by Carlson SurvCE, SurvPC, and TDS. All three **replace the current
traverse**, same as FBK.

Full detail, including exactly which record types each importer supports and which are a defined
gap: [[Traverse Editor]].

---

## LandXML 1.2 — `IMPORTLANDXML` / `EXPORTLANDXML`

**Command:** `IMPORTLANDXML "<file>"` (import) and `EXPORTLANDXML "<file>"` (export). Typed without a file,
the Qt editor opens a file dialog.

Import reads the three kinds of ground data that LandXML carries:

| LandXML | GoSurvey | Notes |
|---|---|---|
| `CgPoints/CgPoint` | Survey points | The `name` must be a positive whole number (the point number). `desc` and `code` are kept. |
| `Surfaces/Surface` with `surfType="TIN"` | TIN surface | Keeps the source triangle faces when supplied and omits faces marked invisible. Point-only surfaces are triangulated on import. A surface whose name already exists is skipped. |
| `PlanFeatures/PlanFeature` | Feature lines | Consecutive `Line` and circular `Curve` segments become one feature line, with its curves kept as true arcs. A gap starts a new feature line. A closing segment marks it closed. |

- **Units.** The file's `linearUnit` is converted to the drawing's unit (inch, foot, US survey foot, millimeter, meter). A file with no unit, or a unitless drawing, keeps the values as written and says so in the log.
- **Point numbers that already exist.** Those points are not written at once. The Qt editor asks **Overwrite** (replace the existing point) or **Offset** (keep both, adding the number you enter). Cancel writes none of them.
- **Skipped items.** Spirals, curves with no centre point, grid or non-TIN surfaces, repeated point numbers, and non-numeric coordinates are skipped. Each one is named in the log, and the rest of the file still imports.
- **Failures.** A file that cannot be read, is not XML, or is not LandXML changes nothing.
- **Undo.** The import is one undo step. A point-number answer is a separate step.

Export writes the drawing's survey points, built TIN surfaces and feature lines as LandXML 1.2, in northing-easting-elevation order. Curves in a feature line are written as true arcs.

## 3D models — `IMPORTMODEL`

**Command:** `IMPORTMODEL`, `GLTF`, `IMPORT3D`

Imports a mesh as **reference geometry**.

| Extension | Reader |
|---|---|
| `.glb`, `.gltf` | Built in |
| `.stl` | Built in |
| `.dwg` | Through the DWG converter — extracts 3D solids as a mesh |

### Usage

```
IMPORTMODEL                                          ← file browser, unit scale 1 at 0,0,0
IMPORTMODEL "C:\models\tank.glb" 0.0833 1000 2000 0  ← path, scale, insertion X Y Z
```

The bare form opens a file browser and states what it assumed:
*IMPORTMODEL — unit scale 1, insertion 0,0,0. Use IMPORTMODEL "\<path\>" \<scale\> \<x\> \<y\> \<z\>
to place it otherwise.*

A DWG import warns first — *Converting the DWG's 3D solids via \<converter\> — this can take a few
minutes on a large model.*

On success:

```
Imported tank.glb — 184320 triangles, 12 parts, scale 0.0833.
```

**Anything not imported is named**, never dropped in silence:

```
Not imported (geometry only): materials, animations, cameras.
```

The unit scale must be a non-zero finite number.

Set the visual style to **Shaded** and use `ORBIT` to look at an imported model. See
[[Views and Navigation]].

---

## PDF

- **In** — as a snappable raster underlay, `PDFATTACH`. See [[PDF Underlays]].
- **Out** — as a plotted sheet, from the Layout ribbon. See [[Plotting]].

---

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| DXF import brings in nothing | Binary DXF, or the geometry is all in paper space | Save as **ASCII** DXF; read the log for the paper-space count |
| Imported geometry is miles from the survey points | Different coordinate systems | `ALIGN` with control pairs |
| Civil 3D points did not import | They are custom objects, absent from the DXF | Export a PNEZD CSV from Civil 3D |
| DXF import wiped my points | It should not — points are kept by design | Check the log; if IDs collided you were prompted to overwrite or offset |
| Some entities did not export | The type has no export branch yet | Read the `DXF export — excluded …` line; see [[Known Limitations]] |
| `IMPORTMODEL` refuses the scale | Zero or non-finite | Give a non-zero finite number |
| A DXF import zoomed out to nothing | An outlier entity at a wild coordinate | The log prints both the full and the outlier-excluded bounding box — find and delete it, then `ZE` |
| LandXML import asked about point numbers | The file has point numbers already used in this drawing | Choose Overwrite to replace them, or Offset to keep both |
| A LandXML surface looks different from the source | The file contains a point-only surface | Export with **Points and Faces** in Civil 3D to preserve the triangulation |

---

## Related

[[Survey Points]] · [[Files and Drawings]] · [[Coordinate Alignment]] · [[PDF Underlays]] · [[Traverse Editor]]
