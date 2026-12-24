# Modify Tools

Editing commands live on the **Modify** ribbon section, in the right-click **Basic Modify Tools**
submenu, and on the command line.

Most modify commands begin with a **two-click window selection** if nothing is already selected. If
you select objects first, the command uses that selection and skips straight to its own prompts.

Every modify command pushes a single **undo step** — `Ctrl+Z` reverses the whole operation.

---

## MOVE (`M`)

**Ribbon:** Modify → Move **Command:** `MOVE`, `M`

```
MOVE/COPY: Click opposite corners of selection window | ESC cancel
MOVE/COPY: Base point — click or X,Y | ESC cancel
MOVE/COPY: Second point — click or X,Y or @dx,dy from base | ESC cancel
```

1. **Select** — use the current selection, or add objects by clicking and/or box selection, then
   press **Enter**. Hold **Shift** to remove objects from the selection.
2. **Base point** — click or type `X,Y`. Snap to a corner or a survey point for an exact move.
3. **Second point** — click, type `X,Y`, or type `@dx,dy` for an exact displacement from the base.

**Live preview.** MOVE, COPY, ROTATE, SCALE, MIRROR, ARRAY, STRETCH and the gizmo show a ghost of
the result while you pick. The ghost is the command's own operation applied to a copy of the
selection, so it shows what the click will produce: SCALE grows the elevation too, a tilted ROTATE
or polar ARRAY turns about the UCS Z axis, and anything the command refuses (for example text under
a tilted rotation) is left out of the ghost. Linework, curves, splines, hatch outlines, block
inserts, solids, pipe runs, imported models, feature lines and alignments draw as wireframe; tables
draw their outline, multileaders their leaders, and points and Position Markers their marker; TEXT
and MTEXT draw as ghost text; PDF underlays draw as a faded copy of the page.

Two things the ghost cannot know in advance: a solid the modelling kernel rejects at the click is
still drawn, and the click then reports it unchanged. A very large ARRAY ghost stops adding copies
at about a million segments, so the viewport stays responsive; the array itself is complete.
PASTE shows the clipboard's objects at the cursor too, but text copied from a sheet previews at
its sheet height and is resized only when it lands in model space.

**Example — shift everything 5 feet east and 2 feet north:**

```
MOVE
(window-select)
0,0
@5,2
```

**Duplicate survey-point IDs.** If moving would land a survey point on an ID that already exists, a
dialog asks what to do: **skip**, **renumber**, **merge**, or **overwrite**.

---

## COPY (`CP`)

**Ribbon:** Modify → Copy **Command:** `COPY`, `CP`

Identical to MOVE, but the originals stay put. Same prompts, same duplicate-ID dialog.

> `COPY` duplicates objects **inside the drawing** by base and second point. It is not the
> clipboard — that is `Ctrl+C` / `Ctrl+V`, further down this page.

---

## ROTATE (`RO`)

**Ribbon:** Modify → Rotate **Command:** `ROTATE`, `RO`

```
ROTATE: Window-select — click two corners | ESC cancel
ROTATE: Base point — click or X,Y | ESC cancel
ROTATE: ° clockwise / DMS | R ref | C copy | ESC (north=0° CW)
```

1. **Select**, then **base point** (the pivot).
2. **Angle** — one of:

| Input | Effect |
|---|---|
| A number | Rotate by that many degrees **clockwise**. DMS accepted (`45d30m00s`) |
| `R` or `REF` or `REFERENCE` | Reference mode: pick two points that define the *current* direction, then give the *new* direction |
| `C` | Toggles **copy mode** — the rotated result is a copy and the original stays |
| `P` (after a reference) | Give the new direction by picking two points instead of typing it |

### Reference mode prompts

```
ROTATE ref: First point | C toggles copy | ESC cancel
ROTATE ref: Second point | C toggles copy | ESC cancel
ROTATE ref: New bearing ° from north (like props) | P two pts | C copy | ESC
```

Reference mode is the practical one for surveying: snap along an existing line to capture its
bearing, then type the bearing you want it to have.

---

## SCALE (`SC`)

**Ribbon:** Modify → Scale **Command:** `SCALE`, `SC`

Uniform scaling about a base point.

```
SCALE: Window-select — click two corners | ESC cancel
SCALE: Base point — click or X,Y | ESC cancel
SCALE: Second point or type factor (>0) — dist/base-ref | R = two-point ref length | ESC
```

| Input at the factor prompt | Effect |
|---|---|
| A number greater than 0 | Scale by that factor. `2` doubles, `0.5` halves |
| A click | Factor is the picked distance divided by the base reference distance |
| `R` or `REFERENCE` | Reference-length mode |
| `C` | Toggles copy mode |

### Reference-length mode

```
SCALE ref: First point of reference length | ESC cancel
SCALE ref: Second point (reference length) | ESC cancel
SCALE ref: Type new length (model units) or pick first point of new length | ESC
SCALE ref: Second point of new length (preview) | ESC cancel
```

Pick two points across something whose real length you know, then type that real length. This is
how you scale a traced or imported drawing to a known dimension.

SCALE is uniform in X, Y **and Z** about the base point, as in AutoCAD. A line at elevation 3 scaled
by 2 from a base at elevation 0 ends up at elevation 6. Survey points and feature lines scale with
everything else, so a breakline stays on the linework it was traced from.

---

## What MOVE, COPY, ROTATE, SCALE, MIRROR and ARRAY do to each object

Every one of these commands applies the same move, turn, resize or flip to every selected object,
the way AutoCAD does. COPY, rotate-copy, MIRROR and ARRAY make the copies first, then transform them.

| Object | Behaviour |
|---|---|
| Lines, circles, arcs, ellipses, polylines, splines, points, solids, pipe runs, imported models | Every command, including ROTATE about a tilted UCS axis and MIRROR across a tilted mirror plane |
| Block references | Every command. A mirrored block gets a negative X scale, as AutoCAD stores it |
| Hatch fills | Every command, including ROTATE about a tilted UCS axis and MIRROR across a tilted mirror plane. ROTATE turns the pattern with the boundary, SCALE scales the pattern spacing, and MIRROR keeps the pattern angle (AutoCAD's `MIRRHATCH 0`). A hatch stood up by `3DROTATE` keeps its own plane: its pattern is drawn in that plane, and DWG, DXF and `.gs` files keep the plane |
| TEXT, MTEXT | Every command, including `3DROTATE`, ROTATE about a tilted UCS axis and MIRROR across a tilted plane: text tipped out of plan keeps its own plane, as in AutoCAD, and DWG, DXF and `.gs` files keep that plane. Copied onto a sheet, a tilted text lies flat where it shows from above. MIRROR keeps text readable (AutoCAD's `MIRRTEXT 0`): the text lands on the mirror image of where it was and reads normally. TEXT and MTEXT are turned end for end when the mirror reverses their left-to-right direction, and top for bottom otherwise, as in AutoCAD, so text mirrored across a horizontal line keeps its angle. As in AutoCAD, TEXT is judged in its own plane, while MTEXT is judged against the current UCS |
| Tables | Every command, including `3DROTATE`, ROTATE about a tilted UCS axis and MIRROR across a tilted plane: the table stands in its own plane, turned rigidly, and `.gs` files keep that plane (DWG and DXF write its grid and cell text in that plane). A tilted table's cells are edited after turning it back into plan. MIRROR keeps it readable, as AutoCAD does: turned end for end when its rows would otherwise read more than 90 degrees from before, else with its rows running up from its title |
| Dimensions | Linear, aligned and angular dimensions take every command, including `3DROTATE`, ROTATE about a tilted UCS axis and MIRROR across a tilted plane: they stand in their own plane, as in AutoCAD, and DWG, DXF and `.gs` files keep that plane. A tilted linear or aligned dimension's grips drag in its own plane. Their text is always turned end for end by MIRROR |
| Multileaders | Every command, including `3DROTATE`, ROTATE about a tilted UCS axis and MIRROR across a tilted plane: the leaders turn in 3D and the label stands in its own plane, as in AutoCAD, and DWG and `.gs` files keep that plane. The label stays readable under MIRROR, turned back the same way as MTEXT |
| PDF underlays | MOVE, COPY, ROTATE, SCALE and MIRROR. A mirrored underlay shows its page mirrored, as AutoCAD stores it (a negative X scale) |
| Position Markers | MOVE and COPY only (they mark a surveyed position) |
| Point clouds | MOVE, COPY, ROTATE, 3DROTATE, SCALE and ARRAY, as AutoCAD does: the scan is not rewritten, only where it sits in the drawing. MIRROR and STRETCH leave a point cloud where it is (AutoCAD does the same), and the command line says so |
| Surfaces | Refused: a surface is rebuilt from its definition |

Anything a command cannot transform is left alone and named in the command line, for example
`ROTATE — 1 survey point label(s) excluded: it stores no plane normal, so it cannot be tipped out of plan yet.`
A survey point's label stays in plan with its point. A tilted MTEXT's or dimension's grips drag in
its own plane, except while you look at that plane edge-on. A block keeps tilted TEXT and MTEXT as they
stand; a tilted dimension goes into a block laid flat.

---

## OFFSET (`O`)

**Ribbon:** Modify → Offset **Command:** `OFFSET`, `O`

Creates a parallel copy at a distance. Works on **lines, circles, arcs, ellipses, and polylines**.

```
OFFSET: Specify offset distance or [Through] | ESC cancel
OFFSET: Pick line, circle, arc, ellipse, or polyline | Enter to finish | ESC cancel
OFFSET: Pick side of object (polyline/ellipse use closest edge) | ESC cancel
```

1. **Type a positive distance**, or choose **Through** (`T`) to click a point the offset must pass through
   (lines, circles, and arcs only).
2. **Pick the object.**
3. **Click the side** to offset toward, or the through-point.

Circles and arcs offset **concentrically**. Polylines and ellipses offset as a whole, using the
closest edge to decide the side.

---

## TRIM (`TR`)

**Ribbon:** Modify → Trim **Command:** `TRIM`, `TR`

TRIM has **two modes**, controlled by the `TRIMSTATE` system variable.

### TRIMSTATE

| Value | TRIM starts by | Default |
|---|---|---|
| `0` | Asking you to **draw a trim line** — two clicks | ✔ |
| `1` | Asking you to **pick cutting edges**, Civil 3D style | |

Set it with `TRIMSTATE 1` on one line, or type `TRIMSTATE` alone for a prompt (blank Enter keeps the
current value).

### Mode 0 — draw the trim line

```
TRIM: First point of the trim line | [T] edges
TRIM: Second point of the trim line | Dashed part is removed
```

Draw a line across what you want cut. The **dashed** part of the preview is the part that will be
removed — the midpoint of your trim line decides which side goes. Ortho applies.

### Mode 1 — pick cutting edges

```
TRIM: Pick cutting edges | [L] line | Enter done
TRIM: Pick a piece to remove | Enter done
```

1. Click the objects that act as cutting edges — hovering highlights them.
2. Press **Enter**.
3. Click each segment **near the end you want removed**.
4. Press **Enter** when done.

Typing `L` at the cutting-edge prompt switches to the draw-a-line mode; typing `T` at the trim-line
prompt switches back.

---

## JOIN (`J`)

**Ribbon:** Modify → Join **Command:** `JOIN`, `J`

```
JOIN — window-select lines/polylines that meet at endpoints. ESC cancels.
JOIN: Window-select — click two corners | ESC cancel
```

Window-select collinear lines, or coaxial arcs and polylines, that **meet at their endpoints**.
Touching chains merge into single objects.

Objects that only cross, or that are near-but-not-touching, are not joined. Use `OVERKILL` for
duplicate and overlapping cleanup instead.

---

## DELETE (`DEL`)

**Ribbon:** Modify → Erase **Command:** `DELETE`, `DEL` **Key:** `Delete`

**With objects already selected**, DELETE erases them immediately — no prompt. Selected survey
points are removed together with their linked labels.

**With nothing selected**, it asks for a window:

```
DELETE — click two corners to window-select objects to erase. ESC cancels.
```

Two clicks define a window over the geometry to remove. The window uses the **unsnapped** cursor
position, so a nearby snap point cannot pull a corner off target.

Pressing the `Delete` key with nothing else happening starts this command. In paper space, DELETE
requires that you select the paper objects or viewports first —
`DELETE — select paper object(s) or viewport(s) first.`

---

## OVERKILL (`OK`)

**Ribbon:** — **Command:** `OVERKILL`, `OK`

Cleans the **entire drawing** in one pass. It takes no selection and asks nothing — run it and read
the counts in the log.

| Object type | What is removed or merged |
|---|---|
| **Lines** | Zero-length segments; exact duplicates; collinear overlapping or touching segments merged into the shortest covering segment |
| **Circles** | Exact duplicates — same centre and radius within tolerance |
| **Arcs** | Arcs whose underlying circle already exists as a full circle; exact duplicate arcs |
| **Polylines** | Zero-length (coincident) vertex steps |

**Tolerance** is derived from the drawing size: `1 × 10⁻⁴ × max(x-span, y-span)`. Removal counts
are reported in the command log.

> **Tip** — run `OVERKILL` after a DXF import or a long manual cleanup. Imported linework routinely
> carries stacked duplicates that are invisible until you try to trim or join.

---

## Clipboard — Cut, Copy, Paste

| Action | Shortcut | Menu | Command |
|---|---|---|---|
| **Cut** | `Ctrl+X` | Right-click ▸ Clipboard ▸ Cut, ribbon Cut | `CUT` |
| **Copy** | `Ctrl+C` | Edit ▸ Copy, ribbon Copy | — |
| **Paste** | `Ctrl+V` | Edit ▸ Paste, ribbon Paste | `PASTE` |
| **Paste at Original Coordinates** | — | Right-click ▸ Clipboard ▸ Paste at Original Coordinates | `PASTEORIG`, `PO` |
| **Paste Special** | — | Home ribbon ▸ Clipboard ▸ Paste Special: Paste Block References, or Paste at Original Coordinates | `PASTEBLOCK`, `PASTEORIG` |

**Paste Block References** imports the definitions used by the copied blocks, including nested
blocks. GoSurvey gives imported definitions unique names when those names are already in use.

> **Note on Cut** — Cut copies the selection to the clipboard, then erases it, so one Undo brings
> the objects back. It needs a selection. Cut works only when the clipboard can carry every selected
> object. Otherwise Cut does nothing, erases nothing, and names the first object it cannot carry: for example a surface, feature line, alignment, mesh, solid, pipe run, point cloud or PDF
> underlay in model space, or a table, block or leader in a paper layout. A selected section plane
> or paper viewport also refuses Cut. Deselect those objects first. Cut is refused in a read-only
> drawing.

- **Paste** places the copied objects at the cursor, with a live preview before you click:
  `PASTE: Click destination point | ESC cancel`
- **Paste at Original Coordinates** puts them back exactly where they were copied from — the right
  choice when moving objects between drawing tabs or between model and paper space.

The clipboard carries geometry **between model space and paper layouts** at 1:1 raw coordinates,
and between drawing tabs. Paper-space edits made this way are undoable.

---

## Grips

Selected objects show **grips** — small blue squares at endpoints, centres, and midpoints. Drag one
to edit the geometry directly.

- Grips honour **object snap**, so you can drag an endpoint onto another endpoint exactly.
- **Ortho** constrains a grip drag to horizontal or vertical from the grip start — unless a snap
  fires, which wins.
- **Esc** during a drag cancels it and restores the original position (`Grip edit canceled.`).
- Grip size is set in **Settings → Selection → Grip size (px)**.

Grips follow AutoCAD's set:

- **Joined objects stretch together.** When the selected lines and polylines share an endpoint or
  vertex, dragging it moves every one of them. Points at different heights are not joined.
- **Circles** have a centre grip (move) and four quadrant grips (radius).
- **Arcs** have a centre grip (move) and one at each end. Drag an end and the other end stays put: the arc still
  passes through its old middle point.
- **Polylines, rectangles and 3D polylines** have a grip on every vertex and on the middle of every
  straight segment. Dragging a segment grip moves the whole segment. An arc beside a moved vertex or
  segment still passes through its old middle point. Hover a grip for its menu. It opens beside the
  grip, so you can ignore it and click or drag the grip as usual:
  - vertex — **Stretch Vertex**, **Add Vertex**, **Remove Vertex**;
  - segment middle — **Stretch**, **Add Vertex**.

  **Add Vertex** inserts a vertex after the grip and lets you place it; Esc removes it again.
  **Remove Vertex** keeps at least two vertices (three on a closed polyline) and draws the merged
  segment straight.

  An object on a locked layer shows a padlock instead of its grips and has no grip menu. Its grips can't
  change it: Stretch, Lengthen, Add Vertex and Remove Vertex leave it as it is and the command line says why.

---

## Object isolation

| Command | Aliases | Effect |
|---|---|---|
| `ISOLATEOBJECTS` | `ISOLATE` | Hide everything except the current selection |
| `HIDEOBJECTS` | — | Hide the selected objects |
| `UNISOLATEOBJECTS` | `UNISOLATE` | Show everything that isolation hid |

Also available from the viewport right-click menu under **Isolate Objects**.

---

## ALIGN (`AL`)

Transforms objects onto a real-world coordinate system from control-point pairs. It is a survey
tool rather than an ordinary edit, and has its own page: [[Coordinate Alignment]].

---

## Undo and Redo

| Action | Shortcut |
|---|---|
| Undo | `Ctrl+Z` |
| Redo | `Ctrl+Shift+Z` or `Ctrl+Y` |

The **Edit** menu names the step: *Undo: Edit hatch*, *Undo: Import model*.

Undo history is **per drawing tab** and is cleared when the tab is closed. The number of steps kept
is set in **Settings → User Preferences**; a history log is written to
`%APPDATA%\GoSurvey\history.log`.

---

### TRIM hover feedback

With smart TRIM active, hovering over a line or polyline segment previews the portion that would
be removed before the first trim-line point is picked. Moving away clears that hint. After the
first point, the existing trim-line preview follows the second point. TRIM is recorded for
**Repeat last command**.
