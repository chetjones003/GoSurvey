# Survey Points

Survey points are **not ordinary CAD geometry**. They live in their own database inside the
drawing, each with an ID, coordinates, an elevation, a description, a layer, and a label style.
Deleting a point removes its label with it; importing a DXF keeps them.

**World X = Easting, World Y = Northing, World Z = Elevation.**

| Command | Alias | What it opens |
|---|---|---|
| `CREATEPOINTS` | `CRTPTS` | The Create points panel |
| `VIEWPOINTS` | `VWPTS` | The Viewpoints table |
| `IMPORTPOINTS` | `IMPPTS` | CSV import |
| `EXPORTPOINTS` | `EXPPTS` | CSV export |
| `F2FLIBRARY` | `CODELIBRARY` | Field-to-Finish Code Library editor |
| `F2FREBUILD` | `FIELDTOFINISH` | Rebuild live Field-to-Finish linework & symbols |
| `F2FDETACH` | — | Detach selected Field-to-Finish linework into ordinary geometry |
| `F2FRELINK` | — | Clear detached overrides and rebuild all strings |
| `F2FSURFACE` | `F2FGROUND` | Create or link a live TIN surface from Field-to-Finish ground points & breaklines |
| `FIELDREVIEW` | `F2FREVIEW` | Open the Field Review dock to inspect and fix suspicious shots |

---

## What a point holds

| Field | Notes |
|---|---|
| **ID** | The point number. A whole number, unique in the drawing |
| **Easting** · **Northing** · **Elevation** | World coordinates |
| **Description** | The office description. Editable |
| **Raw description** | The field code collected in the field. Drives **Field-to-Finish** live linework; editable in **Properties** and `VIEWPOINTS` to fix mis-coded shots |
| **Layer** | Per point |
| **Label style** | Which fields the on-drawing label shows |

Points are drawn as a screen-facing **X** marker, sized from the plot scale so it stays readable at
any zoom and any view orientation.

---

## Creating points

**Ribbon:** Survey → Points **Command:** `CREATEPOINTS`, `CRTPTS`

> *Click in the drawing to place points. Clicks on existing markers select them.*

The panel stays open and **every click in the drawing places a point** — there is no separate
toggle to arm. Clicking an existing marker selects it rather than stacking a new point on it.

![Create points panel](wiki-img:07-create-points.png)

### Panel fields

| Field | What it does |
|---|---|
| **Next point ID** | The number the next point gets. Increments as you place |
| **Layer** | Layer for new points |
| **Description** | Default description for new points |
| **Elevation** | Default elevation for new points |
| **If ID exists** | The duplicate-ID policy — see below |
| **File** · **Save** / **Load** | Save or load the point database as JSON (`gosurvey_points.json`) |

### Duplicate-ID policy

Used when a new or moved point would collide with an existing ID:

| Policy | Effect |
|---|---|
| **Notify (skip)** | Leave the existing point alone and report it |
| **Renumber (next free)** | Give the incoming point the next unused number |
| **Merge (update coords)** | Keep the existing point, update its coordinates |
| **Overwrite** | Replace the existing point |

The same policy applies when copying or moving points.

Press **Esc** to close the panel — the log says `Selection cleared; CREATEPOINTS closed.`

---

## Viewing and editing points — `VIEWPOINTS` (`VWPTS`)

Opens **Viewpoints — survey database**, a table of every point with a footer count
(`N point(s)`).

![Viewpoints table](wiki-img:02-viewpoints.png)

| Column | Editable |
|---|---|
| **ID** | Yes — must be a whole number, and unique |
| **Easting** | Yes |
| **Northing** | Yes |
| **Elev** | Yes |
| **Layer** | Yes |
| **Description** | Yes |
| **Del** | Deletes that row |

Coordinates are shown and edited in **world** values.

Rejected edits are reported: `VIEWPOINTS — ID must be a whole number (no spaces or extra text).`
and `VIEWPOINTS — duplicate ID …`.

**Save** and **Load** write and read the whole database as JSON, defaulting to
`gosurvey_points.json`.

---

## Point styles

A point style sets how a point's **marker** is drawn. It works like a label style, but for the point
itself. Manage point styles in **Toolspace → Settings → Point → Point Styles**:

- Double-click a style, or right-click it and choose **Edit...**, to open the **Point Style** dialog.
- Right-click a style and choose **Copy...** to start from it, or right-click the folder and choose
  **New...**.
- **Delete...** asks first. Points and point groups that used the style switch to **Standard**, or
  to another remaining style if there is no Standard. The last style cannot be deleted.

The dialog has the same tabs as Civil 3D:

| Tab | What it sets |
|---|---|
| **Information** | Name, description, created by, and last modified by. The name must be unique. Names are not case-sensitive. |
| **Marker** | An AutoCAD POINT, a custom marker (dot, none, plus, X, or tick, with an optional square and/or circle), or a block symbol (see **Block markers** below). Also the marker rotation angle, size, and orientation reference (Object, View, or World Coordinate System). |
| **3D Geometry** | **Use Point Elevation**, **Flatten Points to Elevation** (uses Point Elevation), or **Exaggerate Points by Scale Factor** (uses Scale Factor). |
| **Display** | For each view direction (Plan, Model, Section): the marker and label visibility, layer, colour, linetype, linetype scale, and lineweight. Layer **0** means the point's own layer. |
| **Summary** | Every setting in one read-only list. |

**Size options:**

| Option | Size is |
|---|---|
| **Use drawing scale** | Plotted inches, scaled by the drawing or annotation scale |
| **Use fixed scale** | Plotted inches, with fixed X/Y/Z scale factors for block markers |
| **Use size in absolute units** | Drawing units |
| **Use size relative to screen** | A percentage of the view height |

**Block markers:** choose **Use AutoCAD BLOCK symbol for marker** and pick a block from the list:

- **This Drawing**: blocks already defined in the drawing.
- **Survey**, **Utilities**, **Vegetation**, **Signs and Site**, **Shapes**, **Arrows**: symbols that
  ship with GoSurvey.
- **User Symbols**: your own DWG or DXF symbol files. **Open Symbols Folder** opens
  `<user data>/blocks/point-markers`. Copy files there and reopen the dialog to list them.
- **Browse...**: any other DWG or DXF file.

A block you pick from a symbol library is copied into the drawing when you click **OK** or
**Apply**, together with any blocks nested inside it. If the drawing already has a block with that
name, the drawing's own block is used. The block is drawn at its base point, scaled so its larger
side matches the marker size.

**OK** and **Apply** update every point that uses the style. Renaming a style keeps its points and
point groups attached. The **Standard** style cannot be renamed or deleted, because new points use
it. Each change is one undo step. In a read-only drawing the dialog opens for
viewing only.

---

## Point labels

Each point can carry a label linked to it. The label follows the point when it moves, and is
removed when the point is deleted.

### Label styles

Set per point in the Properties panel:

- None
- Point number only
- Point number and description
- Description only
- Point number and elevation
- Point number, elevation, and description
- Northing and easting
- Point number, northing, and easting
- Point number, northing, easting, and elevation

Labels using `{north}` and `{east}` placeholders display **world** coordinates.

### Label templates and placement

**Settings → Drafting** carries the point-display settings:

| Setting | What it controls |
|---|---|
| **Show point ID in viewport** | Whether the number is drawn next to the marker |
| **Coordinate display precision (decimals)** | Decimals for survey-point coordinates and labels, independent of the general display precision |
| **Cross span (plotted inches)** | Horizontal span of the marker X **on paper**. World size = span × model units per plotted inch |
| **Leader arrow** — Color, Arrow half-width (px) | The leader shown when a label is dragged away from its point |

Use **Toolspace → Settings → Point → Label Styles** to position the individual components of a
named point label style. Choose an anchor and enter X and Y offsets in plotted inches for each
component. The drawing saves these settings with the style.

A component can print coordinates and elevations in metres, feet or inches. Feet and inches follow the
drawing's foot definition (US survey or international) in **Drawing Settings**.

Each label style has an **editable template**. Press **Edit Template** to open the editor, which
offers:

- **Insert attribute** — Number, Northing, Easting, Elevation, Description
- **Formatting** — Bold on/off, Italic on/off, colour tags
- Tags: `[[b]]`, `[[i]]`, `[[u]]`, `[[color:RRGGBB]]`, `[[/color]]`

**Apply to all points** / **Apply all templates to survey points** pushes the edited templates onto
the existing points.

Because labels are positioned in **plotted inches**, changing the plot scale repositions every
label so the sheet keeps looking the same. See [[Plotting]].

---

### Moving point labels

Select a point by its marker, label, or dragged leader. A crossing box can select the point by
touching its leader. The diamond grip moves the point and label together. The square grip moves the
label by itself. Both grips support snapping and show the objects moving before placement.
The point label style controls the dragged leader. To restore the style's normal placement, select
the point, right-click, and choose **Reset Label Position**.

## Importing points from CSV — `IMPORTPOINTS` (`IMPPTS`)

### The dialog

1. **Browse…** to the CSV file.
2. **Column order** — pick the layout that matches the file:

| Preset | Columns |
|---|---|
| `P,N,E,Z,D` | Point ID, northing, easting, Z, description |
| `P,E,N,Z,D` | Point ID, easting, northing, Z, description |
| `N,E,Z` | Northing, easting, Z — **IDs assigned on import** |
| `E,N,Z` | Easting, northing, Z — **IDs assigned on import** |

3. **First row is header (skip)** — tick if the file has a header line.
4. Check the **File preview** and the **Validation summary**. **Refresh preview** re-reads the file.
5. **Import**. If some rows are bad you are asked to confirm:
   *Import N valid row(s) and skip M bad row(s)?*

Per-row problems are reported in the command log with the line number and reason — for example
`E (easting) is not a valid number` or `duplicate ID …`. If the list is long, the log says
*(Additional problem lines omitted from this list.)*

### Precision

CSV coordinates are **world** (state-plane) values. GoSurvey converts them into the drawing's
internal frame in double precision before storing, so imported points land exactly on matching DXF
geometry rather than a fraction of a foot away.

### Getting points out of Civil 3D

Opening a Civil 3D DWG can import supported COGO points, their point and label styles, and
decoded point-group membership directly. Use CSV to exchange a plain point list.

Civil 3D COGO points are custom objects and are **not** written as standard DXF entities, so they
cannot be recovered from a plain DXF. Export them from Civil 3D as a **PNEZD or PENZD CSV** and
import that; use DXF for the linework. Either order works — see [[Import and Export]].

---

## Exporting points to CSV — `EXPORTPOINTS` (`EXPPTS`)

1. Choose the output path (defaults to `points.csv`).
2. **Column order** — the same four presets.
3. **Write header row** — optional.
4. **Export.**

Export writes **world** coordinates and adds a tab to the **Reports** panel with a summary.

Failures are reported plainly: `EXPORTPOINTS — could not write <path>` or
`EXPORTPOINTS — no file path.`

---

## Points and DXF

- **Export** writes each point as a native `POINT` / `AcDbPoint` at world coordinates with its own
  layer and ByLayer colour, plus `$PDMODE` / `$PDSIZE` in the header so it displays as an X. Point
  identity — ID, label style, description — travels in `GOSURVEY` XDATA, so a GoSurvey DXF
  round-trips with full survey identity while any other reader still sees a valid POINT.
- **Import** rebuilds a point from that XDATA. A `POINT` **without** it imports as a plain snappable
  cross marker.
- **Importing a DXF keeps the survey points already in the session** and replaces only the CAD
  geometry. Reconstructed points are merged with the existing ones; a colliding ID prompts you to
  **overwrite** or **offset** the imported IDs.

Full detail: [[Import and Export]]

---

## Points in other commands

| Command | Behaviour with points |
|---|---|
| **Object snap** | The **Survey point** snap targets marker positions |
| `MOVE` / `COPY` | Points move with the selection; duplicate IDs trigger the policy dialog |
| `PASTE` / `PASTEORIG` | Selected model-space points paste with geometry; number collisions offer **Overwrite / Renumber / Cancel** |
| `DELETE` | Deletes selected points **and** their labels in one step |
| `ALIGN` | Tags source points ` ADJ` and destination points ` CON` — see [[Coordinate Alignment]] |
| `INVERSE` | Snap to two points for distance and bearing |
| **Point groups** | Rule-based selections of points — see [[Point Groups and Surfaces]] |
| **Surfaces** | TIN surfaces are triangulated from point groups |

---

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| Import brings in nothing | Column order does not match the file, or every row failed validation | Check the **File preview**, change **Column order**, tick **First row is header** |
| Points land far from the linework | The CSV and the drawing are in different coordinate systems | Use `ALIGN` with control pairs |
| Point IDs collide after import | Two sources numbered from 1 | Choose **Renumber** in the duplicate policy, or **offset** at the DXF merge prompt |
| Labels overlap at some zoom levels | Labels are placed in plotted inches, so their spacing follows the plot scale | Set the plot scale you will actually plot at, then adjust the label offsets in Settings → Drafting |
| A point group stopped matching after editing descriptions | The group is keyed on **description**, not raw description | Key the rule on **Raw description matches** instead |
| Civil 3D points did not come through the DXF | They are custom objects and are not in the DXF | Export a PNEZD CSV from Civil 3D |

---

## Related

[[Point Groups and Surfaces]] · [[Coordinate Alignment]] · [[Traverse Editor]] · [[Import and Export]] · [[Inquiry Commands]]
