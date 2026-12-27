# PDF Underlays

**Ribbon:** Draw → PDF Attach **Command:** `PDFATTACH`, `PA`

Attaches a PDF page as a raster underlay you can **snap to**. This is how you trace a recorded
plat, a utility as-built, or a GIS export without redrawing it first.

GoSurvey saves the PDF reference, selected page, placement, and display and snap settings in the
DWG. Keep the source PDF available at its saved path when reopening the drawing. For project-managed
PDFs, GoSurvey can resolve the copy tracked by the project.

---

## Attaching a PDF

```
PDFATTACH — select PDF file and options in the dialog, then place the underlay.
```

The **Attach PDF Underlay** dialog:

| Section | Controls |
|---|---|
| **Name** | The PDF, and **Browse...** |
| **Pages** | Thumbnails of every page. Click the page you want |
| **Path type** | Relative, full or no path |
| **Insertion point** | **Specify on-screen**, or type X and Y |
| **Scale** | **Specify on-screen**, or type how many drawing units one inch of the sheet covers |
| **Rotation** | **Specify on-screen**, or type the angle |
| **Details** | **Raster DPI** (72–300) and which features to recognize for snapping: **Lines**, **Circles** |

Then press **Attach**. With **Specify on-screen** ticked, the page follows the cursor until you click.

On success: `PDFATTACH — underlay placed.`

### Raster DPI

Higher DPI means sharper geometry and more snap targets, at the cost of memory and rasterisation
time. 150 is a reasonable default for a plan sheet; go to 300 for a dense GIS export where the
lines are thin.

---

## Background handling

Both light-background PDFs (white paper) and dark-background PDFs (CAD exports) work. The
background is detected automatically and made transparent, so the underlay floats cleanly over your
drawing at any opacity.

The **Background** toggle on the PDF Underlay ribbon section switches this:

| State | Tooltip |
|---|---|
| **Background ON** | *lines visible, paper transparent. Click to show paper.* |
| **Background OFF** | *full raster image visible. Click to hide paper.* |

---

## The PDF Underlay ribbon section

Appears when a PDF attachment is selected.

| Control | What it does |
|---|---|
| **Show Underlay** | Shows or hides the underlay raster background |
| **Enable Snap** | Enables or disables snap targets from the selected underlay |
| **Align to Drawing** | Moves, turns and scales the sheet onto matching points in the drawing (`ALIGN`). The quickest way to put a plan on state plane coordinates |
| **Import as Objects** | Adds PDF snap-line geometry as drawing entities on the current layer |
| **Fade** | 0–100% opacity slider |
| **Snap: L / C / T** | Per-underlay snap toggles for **L**ines, **C**ircles, **T**ext |

### Vectorize

**Vectorize** converts the snap-lines GoSurvey detected in the raster into **real drawing entities**
on the current layer. It is a bulk trace: instead of drawing over every line by hand, you get
geometry you can then trim, join, and clean up with `OVERKILL`.

Set the current layer before you press it — everything lands there.

---

## Snapping to a PDF

The underlay uses the PDF viewer's snap-point index for vector endpoints, corners and circle
centers. It prefers stable features over clusters of tiny curve vertices. Legacy attachments
without that index use raster-derived targets and the existing visibility mask.

| Target | How it is recognised |
|---|---|
| **Endpoints** | Line ends and stroke terminals — one foreground neighbour in the raster topology |
| **Corners** | Bends and junctions where two lines meet at an angle — two non-opposite neighbours |
| **Junctions** | T-intersections and crossings — three or more neighbours |
| **Midpoints** | On detected PDF line segments |
| **Perpendicular** | On detected PDF line segments |

Candidates are filtered through a visibility mask so only points in areas with visible content are
offered, and a spatial grid keeps lookup fast even on PDFs with thousands of targets.

Object snap must be on (`F3`) and **Enable Snap** must be enabled for the underlay. Line and circle
targets respect the corresponding snap options. Page vector endpoints/corners and circle centers
use the PDF viewer's snap-point index, with a raster-derived fallback for legacy attachments.
See [[Object Snaps]].

---

## Multiple underlays

Several PDFs can be attached at once. Each has independent position, scale, rotation, opacity, and
snap toggles.

Selecting several at once gives a bulk **Fade** control in the Properties panel:
*"N PDF underlays selected."*

---

## Properties

Select an underlay and the Properties panel shows:

| Field |
|---|
| File name and page number |
| Insert X · Insert Y |
| Scale · Rotation (deg) |
| Fade |
| Object Snap — Lines · Circles |

---

## A tracing workflow

**Goal:** get a recorded plat into a drawing at real-world coordinates.

1. `PA` and attach the plat PDF at, say, 200 DPI. Place it roughly.
2. Select it and choose **Align to Drawing**. Click two corners on the sheet, each followed by the survey
   point it belongs to. The sheet moves, turns and scales to fit. See [[Coordinate Alignment]].
3. Set **Fade** so you can see your own linework against it.
4. Turn **OSNAP** on (`F3`) and check the underlay's **Lines** snap toggle.
5. Draw the boundary with `LINE` or `POLYLINE`, snapping to the PDF corners. Or press
   **Vectorize** to convert the detected lines in bulk, then clean up.
6. Run `OVERKILL` to remove duplicates and merge collinear segments.
7. Delete or fade the underlay once you are done.

---

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| `Unable to open PDF.` | The file is corrupt, encrypted, or not a PDF | Re-export it, or open and re-save it from a PDF reader |
| `PDFATTACH — failed to rasterize page.` | The page could not be rendered | Try a lower **Raster DPI**, or a different page |
| Nothing to snap to | The underlay's **Lines** toggle is off, or OSNAP is off | Check both; press `F3` |
| Snap targets are sparse or blobby | The raster DPI is too low for the line weight | Re-attach at a higher DPI |
| The underlay hides the drawing | Fade is at 0% and Background is on | Raise **Fade**, or turn **Background** off |
| The traced geometry is the wrong size | The insertion scale was a guess | **Align to Drawing** before you trace, or `SCALE` with **R** (reference length) across a known dimension |
| Vectorize produced a mess of short segments | Raster tracing always does, on a busy sheet | `OVERKILL`, then `JOIN` |

---

## Checking a sheet and its revisions in the PDF viewer

Open a PDF with `PDFVIEW` (see [[Commands/pdfview]]). Two tools on the **Review** tab read the sheet for you.

**Audit scale** reads the dimensions printed on the page, measures the same lines, and lists each one with
the scale it implies and a verdict: **Good**, **Check** or **Blunder**. Set the page scale first. When most
dimensions agree on a different scale, **Use consensus scale** sets it, and the list is judged again. Click a
row to see that dimension on the sheet. What stays marked **Blunder** is a dimension that does not match its
own line. To test one dimension by hand, use **Measure → Check**.

**Compare revisions** opens a second PDF over this one.

1. The revision opens at the same page as the base. **Base page** and **Revision page** change them.
2. The status line says what share of the marks line up. If it is low, use **Align automatically**, or
   **Pick one matching point** or **Pick two matching points**. A scan that is turned or resized needs two points.
3. **Find changes** boxes what was added, removed or changed and lists it. Text that reads differently is
   listed even when the drawn digits nearly overlap, such as 101.90 against 101.09.
4. **Show** switches between the tinted overlay, the base and the revision. **Tolerance** and **Minimum
   region** hide small differences.

---

## Extract coordinates in the PDF viewer

Open the PDF from a drawing and choose **Extract Coordinates** in the PDF viewer. Drag over the
table or coordinate labels. Review the source text before accepting
any candidate. **Accept** creates geometry in the drawing; **Deny** leaves it unchanged.

Tables can use **Northing / Easting** columns in either order, alongside **Mark**, **Drawing** and
**Equipment** columns. Numeric coordinates with a trailing foot mark, such as **626.319'**, are
accepted. Rows with blank cells or notes such as **SEE DWG…** appear separately under **Skipped
table rows**, with the missing coordinate reported. Valid rows remain available for review.
Rows with both a description and elevation create survey points; other valid coordinate pairs
create circles.

Extract Coordinates supports AutoCAD and Civil 3D SHX plots. It reads selectable PDF text first,
then embedded AutoCAD SHX comments, then matching vector strokes from supported SHX fonts such
as Romans. Rows with unreadable northing or easting glyphs appear under **Skipped table rows**.
The viewer reports unreadable vector text, including rotated, mirrored, or oblique stroke-only
labels it cannot match.

When the selected region has neither selectable text nor SHX, Extract Coordinates can read
printed coordinate text from a scan. Use a clear, dark-on-light scan at 200 dpi or higher with skew within
5°. Handwriting is outside the supported input. A coordinate with an unclear digit goes to
**Skipped table rows**. Compare each candidate with its cropped scan and use **Correct
coordinates** to fix values before accepting.

## Related

[[Object Snaps]] · [[Coordinate Alignment]] · [[Modify Tools]] · [[Import and Export]]

## Dimensions in the PDF editor

The PDF editor's **Annotate → Dimensions** panel provides **Linear dimension** (`D`), **Polyline
length** (`P`), **Area** (`A`) and **Angular dimension** (`G`). The Measure tab has the same tools.
The bottom bar says what to click next. Enter or right-click finishes a polyline length or area.
For a linear dimension, pick both measured endpoints, then the dimension-line location. Both
dimensions are drawn on the page as they will be saved: extension lines, arrowheads, the angle's arc, and
the value along the dimension line. While you place one, a preview follows the pointer. If
the page has no scale, the first click opens **Set scale** so you can choose one before measuring.
