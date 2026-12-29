# Paper Space and Layouts

A **layout** is a sheet. It has a paper size, an orientation, its own geometry drawn in paper
inches, and **viewports** — windows onto model space at a chosen scale.

![Paper layout](wiki-img:15-paper-layout.png)

*A paper layout with a title block on the sheet. The status bar reads **PAPER**, and `Layout1` is the
active tab beside `Model`.*

---

## Spaces

| Space | Status bar | What you are editing |
|---|---|---|
| **Model** | `MODEL` | The drawing itself, in model units |
| **Paper** | `PAPER` | The sheet: borders, titleblock text, viewport frames, in paper inches |
| **Floating model space** | `FLOAT` | The model, seen and edited *through* a viewport |

### Switching

| Method | Effect |
|---|---|
| Status bar **MODEL / PAPER** button | Toggles between model and the current layout |
| Status bar **layout tabs** | Switch directly to `Model` or any layout |
| **☰** hamburger menu | Model space · every layout · New paper layout |
| **+** button | Adds a layout |
| **Double-click inside a viewport** | Enter floating model space |
| Click **FLOAT**, or press `Esc` | Leave floating model space |
| `MSPACE` / `MS` | Edit the model through the selected viewport |
| `PSPACE` / `PS` | Return to paper space |

---

## Managing layouts

**Right-click a layout tab:**

| Item | What it does |
|---|---|
| **Rename** | Inline text field |
| **Move or Copy…** | Reorder the layout, or duplicate it. Choose **Before layout:** (`(move to end)` is offered) and tick **Create a copy** |
| **Page Setup Manager…** | Paper size, orientation, plot settings — below |
| **Viewports…** | The viewport list for this layout |
| **Delete** | Removes the layout |
| **Duplicate** | Makes a full copy with a unique name; the current layout remains active |

`LAYOUT COPY` duplicates the current layout. `LAYOUT COPY <source> <new name>` duplicates a named
layout; the new name must be unused. Copies include sheet setup, viewport settings, and paper-space
objects. Undo and redo work as usual.

### Editing paper-space geometry

`MOVE`, `COPY`, `ROTATE`, `SCALE`, `MIRROR` and `STRETCH` treat sheet objects exactly as they treat
the same objects in model space: a multileader rotates, scales and mirrors, mirrored text stays
readable, a scaled dimension re-measures, and `STRETCH` moves an insert, multileader, spline or
table by the same rules (see [[Commands/stretch]]). `MIRROR` on a sheet always keeps the source.
Picking and box selection follow each object's drawn shape too: an arc is picked on its sweep, and a
window must enclose a polyline's curved segments.

`ARRAY` can duplicate selected objects on the active layout with rectangular or polar spacing. One
undo restores the sheet before the array. `OVERKILL` cleans supported duplicate and degenerate
geometry on the active layout. Neither command changes model geometry or other layouts.

---

## Page Setup Manager

The per-layout sheet and plot settings.

On the **Output** tab, **View Details** opens a compact read-only summary of the active layout's
effective Page Setup: output device, named setup (or the layout's own settings), paper size and
orientation, plot area, scale, centering and offsets, and selected CTB/STB table. It is available
only while a paper layout is active and does not change the drawing.

**Current layout:** and **Current page setup:** are shown at the top.

### Page setups

A named collection of settings. **New…**, **Modify…**, **Set Current**, and **Import…** (which
reports *"Import page setups from another drawing — coming in a later update."*).

Creating one asks for a **New page setup name** and a **Start with:** template — `<None>`,
`<Previous plot>`, `<Default output device>`, or an existing setup.

**Display when creating a new layout** controls whether this dialog opens automatically for new
layouts; the same option is in **Settings → Display → Show Page Setup Manager for new layouts**.

### Printer / plotter

```
Plotter:  PDF (vector) — built in        Where:  File
Device name:   GoSurvey PDF (DWG To PDF)
```

There is one output device: the built-in vector PDF writer. GoSurvey does not print to a Windows
printer.

> *Plotter selection / PDF options arrive with PDF plotting (a later update).*

### Paper size

| Preset | Size (portrait) |
|---|---|
| ANSI A | 8.5" × 11" |
| **ANSI B** | 11" × 17" *(default)* |
| ANSI C | 17" × 22" |
| ANSI D | 22" × 34" |
| ANSI E | 34" × 44" |
| ARCH A | 9" × 12" |
| ARCH B | 12" × 18" |
| ARCH C | 18" × 24" |
| ARCH D | 24" × 36" |
| ARCH E | 36" × 48" |
| **Custom** | Enter width and height |

**Drawing orientation** — **Portrait** or **Landscape**. The presets are portrait sizes;
orientation is applied per layout.

The dialog reports the result: `Plot size: 17.00 x 11.00 inches (ANSI B (11" x 17"))`.

### Plot area, scale, and offset

| Setting | Notes |
|---|---|
| **What to plot** / **Plot area** | What part of the sheet is plotted |
| **Plot scale** | Plot ratio **1 : N**. The whole sheet, text sizes included, is drawn at 1 / N |
| **Fit to paper** | Scales the sheet content to fill the sheet |
| **Plot offset (inches)** — X, Y | Shifts the plot on the sheet |
| **Center the plot** | Centres the sheet content on the sheet and ignores the offsets |
| **Plot object lineweights** | Honour lineweights |
| **Plot transparency** | Honour transparency |
| **Plot paperspace last** | Drawing order |

Fit to paper, centre, offset and the plot ratio all act on the PDF. Fit and centre measure the sheet's
content (viewport frames, lines, circles, polylines and text anchors). Lineweights keep their width.
PDF plots preserve the transparency of solid fills on the sheet. The page setup options
**Plot transparency** and **Plot paperspace last** are recorded for future use.

---

## Viewports

A viewport is a rectangular window on the sheet showing model space at a fixed scale. Its text,
dimensions, multileaders and tables show on the sheet as they plot.

### Creating one

**Ribbon (Layout):** Rect VP **Command:** `MVIEW`, `RECTVIEWPORT`, `RECTVP`

Two clicks define the rectangle.

**Poly VP** — polygonal viewports — is on the ribbon but **disabled**: *"Polygonal viewport —
coming in a later increment."*

### The Viewports window

Right-click a layout tab ▸ **Viewports…**, or the Viewports button.

If you are in model space it says *Switch to a paper layout to manage its viewports.*

Per viewport:

| Field | Meaning |
|---|---|
| **X**, **Y** | Lower-left corner, paper inches, sheet origin at (0,0) |
| **W**, **H** | Size in paper inches |
| **Center X**, **Center Y** | The model point shown at the viewport centre |
| **Scale (model/in)** | Model units per paper inch — the AutoCAD viewport scale. `50` gives 1" = 50' |
| **Viewport drawing scale** | Choose a named drawing scale to change the selected viewport(s)' model-to-paper scale while keeping their centers and paper frames in place |
| **Annotative scale** | The annotation scale used by this viewport, selected independently from its zoom scale. New viewports start with the drawing's current annotation scale |
| **On** | Shows model contents through this viewport. Off viewports keep their paper frame but show no model contents |
| **Display locked** | Prevents pan, zoom, and scale changes to the model view while keeping the viewport selectable and its paper frame editable |
| **Hide in plots** | Keeps model contents visible while editing but omits them from PDF output |
| **Layer** | The viewport's own layer. **If that layer is not plottable, the viewport border is omitted from plots** — this is how you get a borderless viewport |

**+ Add viewport** and **Delete viewport** manage the list.

Select one or more viewport rows and choose **Viewport drawing scale** to apply one named scale to
the selection. The command line equivalent is `VPMATCHSCALE <scale name>` (for example,
`VPMATCHSCALE 1:50`). The operation is undoable. `VPSCALE` remains available for entering a free-form
ratio on the current floating or single selected viewport.

The viewport's **Annotative scale** controls which scale-dependent annotations appear through that
viewport. It is separate from **Scale (model/in)**, which controls the model framing. Choose it from
the drawing's annotation scale list; changing it does not zoom the viewport.

### Editing the model through a viewport

**Double-click inside a viewport** to enter floating model space. The status bar shows **FLOAT**,
and the **normal model ribbon returns** so the draw and modify tools are available. Click **FLOAT**
or press `Esc` to leave.

### VPLOCK

The status-bar **VPLOCK** button decides what pan and zoom do while a viewport is being edited in
place:

| VPLOCK | Effect |
|---|---|
| **ON** | Pan and zoom always move the **sheet** — the viewport's model framing is protected |
| **OFF** | Pan and zoom adjust **that viewport's** model framing |

Turn VPLOCK **on** once a viewport is framed and scaled the way you want it. It is the difference
between nudging the sheet and silently rescaling a finished view.

### Per-viewport layers

A layer can be frozen or recoloured in one viewport only:

- Layer Manager → **VP Freeze** and **VP Color** columns act on the **current** viewport.
- `VPFREEZE` / `VPF` and `VPTHAW` / `VPT` freeze and thaw the picked entities' layers in the
  current viewport.

See [[Layers]].

---

## Drawing on the sheet

In paper space, draw and modify commands act on **paper geometry** measured in paper inches. This
is where a border, a titleblock, and sheet notes belong. `LINE`, `POLYLINE`, `SPLINE`, `POINT`,
`LEADER`, `PEDIT`, `MEASURE`, `DIVIDE`, `AREA`, and `LIST` all run on the sheet without changing
model geometry. Paper `POINT`, `SPLINE`, and `LEADER` round-trip through DXF and DWG. On a sheet a
leader's Mtext box is sized in paper inches.

DXF keeps the order of the layout tabs and which layout was open. Reopening the DXF shows the same tabs in
the same order and returns to the layout that was current; if the file does not name a current layout, or
names one that is not in the file, GoSurvey opens in Model space.

DWG saves each sheet object as a native AutoCAD object on its layout: `SPLINE`, `POINT`, `DIMENSION`
and raster `IMAGE`. Sheet leaders are `MULTILEADER` in R2010 and later DWG files, and `LEADER` with
`MTEXT` in R2000 DWG. A sheet image is saved by file path: if its file is moved or deleted, the image
unloads when the drawing reopens and the log says so, and the rest of the sheet still loads. A sheet
point's size and style follow the drawing's point mode (`PDMODE`) and size (`PDSIZE`).

- The clipboard moves objects between model and paper space at 1:1 raw coordinates — copy in model
  space, switch to the layout, and **Paste**. See [[Modify Tools]].
- Selecting, hover highlighting and the Properties panel all work on paper objects. They show no grips yet, and
  a multileader's text is edited in Properties.
- `DELETE` in paper space requires a selection first —
  `DELETE — select paper object(s) or viewport(s) first.`
- `ROTATE` likewise — `ROTATE — select paper object(s) first.`
- `ORBIT` refuses — a sheet is 2D.

---

## Plotting a layout

Layout ribbon → **Plot** (single layout) or **Batch** (several into one PDF). See [[Plotting]].

---

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| Draw tools have vanished from the ribbon | You are in paper space, which shows the Layout section | Switch to Model, or double-click into a viewport |
| Zooming rescaled my viewport | VPLOCK was off while editing in place | Undo, turn **VPLOCK** on, and reframe with the Viewports window |
| The viewport border prints | Its layer is plottable | Put the viewport on a non-plottable layer |
| A layer I want hidden shows in one view | Layer On/Freeze are not enforced yet | Use **VP Freeze**, or `VPFREEZE` |
| DELETE does nothing on the sheet | Paper-space DELETE needs a selection | Select the objects or viewports first |
| The sheet is the wrong size | Page setup | Right-click the layout tab ▸ **Page Setup Manager…** |
| Poly VP is greyed out | Not implemented yet | Use a rectangular viewport |

---

## Related

[[Plotting]] · [[Layers]] · [[Views and Navigation]] · [[Modify Tools]] · [[Annotation]]
