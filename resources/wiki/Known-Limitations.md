# Known Limitations

Things that are visible in the interface but do not work yet, and things a CAD user might reasonably
expect that GoSurvey does not have. This page exists so you find out here rather than halfway
through a deadline.

Current as of **version 0.7.6**.

---

## Controls that respond but do nothing

| Control | Where | State |
|---|---|---|
| **Poly VP** | Layout ribbon | Button is **disabled**. *"Polygonal viewport — coming in a later increment"* |
| **Layer Lock** | Layer Properties Manager | Stored and round-tripped, **not enforced**: objects on a locked layer can still be selected and edited |
| **Insert Field…** (`Ctrl+F`) | MTEXT editor | *"Fields are not supported yet"* |
| **Background Mask…** | MTEXT editor | *"Background masking is not supported yet"* |
| **Paragraph…**, Paragraph Alignment, Bullets and Lists, Columns, Combine Paragraphs | MTEXT editor | *"Paragraph and column properties are not stored yet"* |
| **Visual style `SHADED`** on a **TIN surface** | View ribbon / `VS SHADED` | The value is accepted and reported, but surfaces are drawn as **triangle edges in all three styles** — verified by capturing a TIN at `2D`, `HIDDEN`, and `SHADED` and finding the three frames pixel-identical. `SHADED` fills only **imported meshes** (`IMPORTMODEL`) and **hatches**. Lit surfaces are a planned feature |
| **Xref display** fade | Settings → Display | *"Reserved: fade is a placeholder; no fade pass is applied yet"* |
| **Segments in a polyline curve** | Settings → Display | *"Hint for spline-fit polylines (not currently consumed; reserved)"* |
| **Rendered object smoothness**, **Contour lines per surface** | Settings → Display | *"Reserved for 3D pipeline"* |
| Raster/OLE and 3D display performance options | Settings → Display | Marked as placeholders |
| **Import…** page setups | Page Setup Manager | *"Import page setups from another drawing — coming in a later update"* |
| Plotter selection and PDF options | Page Setup Manager | *"Plotter selection / PDF options arrive with PDF plotting (a later update)"* |

---

## Settings tabs with no controls

These tabs exist for structure and are empty — *"(No GoSurvey-specific controls in this section
yet.)"*

- **Open and Save** — file-format and recovery options
- **Plot and Publish** — plot settings live per layout instead
- **3D Modeling** — labelled *"GoSurvey is 2D; 3D options are reserved."* The label predates the
  3D work; elevations, orbit, visual styles, TIN surfaces, and model import all work, they are just
  not configured here
- **Profiles** — saved option profiles
- **AEC Editor**

---

## Commands that do not exist

### Drawing

`XLINE` · `RAY` · `DONUT` · `SOLID` · `WIPEOUT` · `MLINE`. `REVCLOUD`, `SPLINE` and `POINT` are
available (issue #1019). `POINT` is a CAD marker, not a survey point — use `CREATEPOINTS` for those.

### Modifying

`ALIGN` exists but is the **coordinate-transformation** command, not AutoCAD's align

### Blocks

- A block's dimensions, tables and multileaders are not drawn until it is exploded.
- DXF export does not write attributes.
- A drawing saved by an older version can hold an attribute height read from a DWG in drawing units; it now
  shows too large by the drawing scale. Import the block again to correct it.
- A block's text is picked by its linework or insertion point, not by the text itself.

### View

`DVIEW` · multiple model-space viewports · isometric view
presets

### Other

`XREF` / external references · `LAYOUT` command (layouts are managed from the status bar) ·
`AUDIT` · `RECOVER` · `SCRIPT` · `LISP` or any scripting

`PURGE` removes unused block definitions and requires the Block Editor to be closed.

---

## Features that are missing

| Missing | Notes |
|---|---|
| **Recent files list** | Use File → Open |
| **Customisable keyboard shortcuts or aliases** | Fixed in the program. Right-click behaviour *is* configurable |
| **Command macros or scripting** | None |
| **Printing to a Windows printer** | Output is vector PDF only |
| **Snap-to-grid** | The grid is a visual reference only |
| **Temporary tracking points** | Not present. Object snap tracking (`F11`) is |
| **Polar coordinate entry** (`@100<45`) | Use bearing lock: `A 45` then the distance |
| **Parametric constraints** | Not present |
| **Annotative scaling of existing text** | Changing the plot scale does not resize existing text; it does reposition survey point labels. In model space the annotation scale resizes annotative objects only |
| **Coordinate system / projection library** | Coordinates are unprojected numbers. Use `ALIGN` to fit to control |
| **Unit conversion** | The `UNITS` insertion setting is a **relabel only** — coordinates are never scaled |
| **Table styles** | Styles can be created and modified in the table style manager and are stored in GoSurvey drawing data; they are not written to DWG table-style records |
| **DATAEXTRACTION into a drawing table** | Output goes to a `.xlsx` or `.csv` file only |
| **Linked spreadsheets (`DATALINK`)** | Not available |
| **Point table layout** | The `NameNEZD` column list has not yet been checked against Civil 3D |
| **Surfaces across a gap in a scan** | A surface from a point cloud spans gaps and hollow sides with long triangles. Add an outer or a hide boundary. See [[Commands/pointcloudsurface]] |
| **Fillets on every solid corner** | `FILLET` refuses curved and inside edges, and all three edges of a corner where no face is square to the other two. See [[Commands/fillet]] |
| **Return shots and ties together with GPS vectors** | A loop or linked traverse with usable GPS vectors is adjusted from its averaged legs; the result names the checks left out. See [[Traverse Editor]] |
| **Associative dimensions in standard DXF exports** | Other CAD applications see lines plus text. GoSurvey restores editable dimensions from the exported definition data. |

---

## Import and export gaps

| Gap | Detail |
|---|---|
| **Binary DXF** | Not supported. *"in AutoCAD use Save As → ASCII DXF"* |
| **DXF paper space** | Layouts, viewports, and supported sheet entities — including paper `POINT` and `SPLINE` — import and export in paper inches. Unsupported paper-space types are reported |
| **Unsupported DXF entities** | Reported as `N unsupported ENTITIES record(s)`, never silently dropped |
| **DXF export coverage** | Some entity types, model-space multileaders among them, have no export branch yet and are absent from the file. The log names what was excluded |
| **DWG export losses** | Bulges of a polyline that stands on edge, block attributes, multileader extra branches (R2000 and R2004 only), proxies, and unsupported Civil 3D classes (GoSurvey writes COGO points, TIN surfaces, alignments, and siteless feature lines natively in AutoCAD 2018 DWG and lists remaining unsupported Civil 3D objects before it saves). Imported flat AutoCAD tables remain editable in an AutoCAD 2018 DWG. Cell-level formatting, formulas, linked data, and some merge patterns can change. Older formats and GoSurvey-created tables use grid lines and cell text |
| **Civil 3D COGO points** | Custom objects — **not in a DXF at all**. Use a PNEZD/PENZD CSV |
| **Plant 3D drawings** | Largely `AcPp*` custom objects requiring Autodesk's object enabler; unreachable by any third-party reader |
| **Model import** | `IMPORTMODEL` brings in **geometry only**. Materials, animations, and cameras are named in the log as not imported |

---

## Behaviour worth knowing

Not defects, but they surprise people:

| Behaviour | Why |
|---|---|
| **Open always uses a new tab** | It never replaces what you are working on |
| **DXF import keeps existing survey points** | Only CAD geometry is replaced, so CSV-then-DXF and DXF-then-CSV both work |
| **FBK import replaces the whole traverse** | Commit or export first |
| **An empty point-group rule matches nothing** | Treating "no filter" as "everything" is how a whole drawing ends up in a surface by accident |
| **Changing the plot scale moves every point label** | Labels are laid out in plotted inches, so the sheet keeps looking the same at any scale |
| **Surfaces are not rebuilt automatically** | Press **Rebuild** after importing points |
| **Previews follow the cursor; picks commit at the snapped point** | Watch the snap glyph, not the rubber band |
| **DELETE and ZOOMWINDOW ignore snaps** | A nearby snap point would drag a window corner off target |
| **`PLOT` has no typed command** | Use the Layout ribbon button |

---

## Reporting

Something here out of date, or something missing that should be listed?
[Open an issue](https://github.com/chetjones003/GoSurvey/issues).

---

## Related

[[Troubleshooting]] · [[FAQ]] · [[Command Reference]] · [[Import and Export]]
