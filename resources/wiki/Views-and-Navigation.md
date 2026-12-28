# Views and Navigation

---

## Mouse navigation

| Input | Action |
|---|---|
| **Middle mouse drag** | Pan |
| **Mouse wheel** | Zoom, smooth and cursor-centred |

The wheel zoom factor is set in **Settings → Display → Wheel zoom factor**, from `1.01x` to `3.00x`
per notch. The same page reports the current zoom and pan values.

---

## Zoom commands

### Annotation scale in model space

The status bar's **annotation scale** list is the same control in model space and paper space, as in
AutoCAD. Choosing a scale resizes annotative objects (survey points, markers and labels, and any text,
dimension or multileader marked annotative) so they keep their plotted size at that scale. **The view
does not move, pan or zoom.** Wheel zoom and the view commands are the only way to change the view.

A new drawing starts with AutoCAD's standard list: the imperial list (`1" = 1"` to `1" = 5000'`) for
inch or foot drawings, or the metric list (`1:1` to `100:1`) for other units. A list already in the drawing
is kept as it is.

### ZOOM (`Z`)

**Command:** `ZOOM`, `Z` **Menu:** Right-click ▸ Zoom

```
ZOOM: Specify corner of window or scale factor (nX) [All/Center/Extents/Object/Previous/Scale/Window] <Extents> | ESC cancel
```

Starts the standard AutoCAD-style zoom prompt. At the prompt you can click two corners for a zoom
window, type a scale factor (`2X`, `0.5X`, or `1/50XP` inside an unlocked layout viewport), press
**Enter** for **Extents**, or choose an option:

- **`A` / `All`** — frames all visible content without outlier skipping, unioned with imported drawing limits.
- **`C` / `Center`** — centers the view on a picked or typed point with an optional magnification (`nX`) or view height.
- **`E` / `Extents`** — frames visible drawing content (same as `ZOOMEXTENTS` / `ZE`).
- **`O` / `Object`** — zooms to the current selection (or prompts to select objects first).
- **`P` / `Previous`** — steps back through the last 10 views in the current space or layout viewport.
- **`S` / `Scale`** — zooms by a relative factor (`nX`) or layout viewport paper scale (`nXP`).
- **`W` / `Window`** — zooms to a rectangle picked with two clicks or typed coordinates.

Single-line shortcuts work too: `ZOOM E`, `Z A`, `Z P`, `Z O`, `Z 2X`, `Z 1/50XP`, `ZOOM W 0,0 100,100`.

### ZOOMEXTENTS (`ZE`)

**Ribbon:** View → Extents **Command:** `ZOOMEXTENTS`, `ZE`

Fits all drawing content — geometry, survey point markers, everything — in the view. The first
thing to reach for after an import or a large edit.

It counts lines, curves, polylines, text, dimensions, tables, multileaders, block inserts,
hatches, meshes, solids, pipe runs, Position Markers, survey points, alignments, feature lines,
surfaces and point clouds. PDF underlays are not counted yet. Text is measured by its box at the
current drawing scale. In a large drawing, an object far from everything else (often a stray point
at 0,0 left by an import) is left out of the fit, so one outlier does not shrink the drawing to a
dot.

### ZOOMWINDOW (`ZW`)

**Ribbon:** View → Window **Command:** `ZOOMWINDOW`, `ZW`

```
ZOOM WINDOW: Two corners (unsnapped) — rubber previews fit area | ESC cancel
```

Two clicks define the rectangle to zoom to. The rectangle becomes the view: it fills the drawing area in one
direction, with no margin, and the other direction shows whatever else fits.
The corners use the **unsnapped** cursor, so a nearby snap point cannot pull one off target.

Zoom commands refuse to start while another command is running —
`ZOOM — finish or cancel the active command first.`

---

## PAN (`P`)

**Command:** `PAN`, `P` **Menu:** Right-click ▸ Pan

```
PAN — drag with the left mouse button. Press Esc, Enter, or right-click to exit.
```

A modal pan. Most of the time the middle-mouse drag is quicker — this command exists for when the
middle button is not available.

---

## ORBIT (`3DORBIT`, `3DO`)

**Command:** `ORBIT`, `3DORBIT`, `3DO` **Menu:** Right-click ▸ Free Orbit

```
ORBIT — drag with the left mouse button to tumble. Press Esc, Enter, or right-click to exit.
```

Free-orbits the model view. **Model space only** — `ORBIT — model space only; a paper sheet is 2D.`
While ORBIT runs the pointer shows an orbit symbol instead of the crosshair, as PAN shows a hand.

Orbit is how you check elevations. A plan view cannot show you that two lines which appear to cross
are at different heights, or that a surface has a spike in it. Tumbling the view makes both
obvious in seconds.

---

## ViewCube

A compass in the corner of the viewport, **model space only**. Click a ball to swing the view to that
side: **Z** (top), **B** (bottom), **N**, **E**, **S** or **W**. The arrows below turn the view a
quarter turn, and the house goes to the south-west isometric view.

The ring lies level through the middle, with an orange mark at north. Balls farther from you are dimmer,
and one that passes behind another fades out. In a rotated UCS the compass points follow the UCS.

The view **eases** into place rather than jumping, so you keep your bearings. The compass turns
with the view.

To get back to plan view, click **Z**.

---

## Visual styles

**Ribbon:** View → Visual style **Command:** `VISUALSTYLE`, `VS`, `VSCURRENT`

The top-left corner of the drawing area shows the space, view, projection and visual style in force.
Click any of them to change it, even in the middle of a command. On a layout, the style applies to the
selected viewports, or to the only one; with several and none selected, select one first.

How the viewport draws. Inside a layout viewport (model space through a paper-space viewport), the
style applies to **that viewport**; in model space it applies to the model view.

| Style | Effect |
|---|---|
| **2D Wireframe** | Every edge visible, no depth testing — the classic CAD view. Draw order decides what sits on top |
| **Hidden** | Depth testing on, so near geometry hides far geometry |
| **Shaded** | Depth testing on, **plus** lit fills for 3D solids, pipes, imported meshes and hatches |

**What "Shaded" actually fills.** 3D solids and pipe runs, **imported meshes** (`IMPORTMODEL`) and
**hatches / filled regions**. In a shaded view, a click on a solid replaces the selection; hold **Shift** to add. It does **not** fill TIN surfaces — those are drawn as triangle edges
in all three styles, so switching styles on a surface changes nothing you can see. See
[[Known Limitations]].

On a purely 2D drawing the three styles also look alike, because nothing occludes anything.

Usage:

```
VS SHADED
VS 2D
VISUALSTYLE            ← reports the current value and the options
```

A bare `VISUALSTYLE` answers `Visual style = 2D Wireframe. Usage: VS 2D | HIDDEN | SHADED.` and
anything unrecognised answers `VISUALSTYLE — enter 2D, HIDDEN or SHADED.`

To read a **TIN surface** in three dimensions, use `ORBIT` — not the visual style. Tilting the view
is what exposes elevation, spikes, and bad shots.

---

## Elevation and the work plane

`ELEV` / `UCS` sets the Z that new geometry is drawn at, reported on the status bar as `UCS: World`
or `UCS: Elev <z>`. See [[Drafting Aids]].

---

## Model and paper space

| Control | Effect |
|---|---|
| Status bar **MODEL / PAPER** button | Toggle between model space and the current layout |
| Status bar layout tabs | Switch directly to any layout |
| **☰** menu | Model space · each layout · New paper layout |
| Double-click a viewport | Enter floating model space (**FLOAT**) |
| `MSPACE` / `MS`, `PSPACE` / `PS` | The same, from the command line |

See [[Paper Space and Layouts]].

---

## REGEN (`RE`)

**Command:** `REGEN`, `RE`

Regenerates the drawing and refreshes the GPU caches. Use it if the display looks stale after a
large edit — geometry that should have disappeared but is still drawn, or an edit that has not
shown up.

---

## Isolating what you can see

`ISOLATEOBJECTS`, `HIDEOBJECTS`, `UNISOLATEOBJECTS` temporarily reduce a dense drawing to what you
are working on. **VP Freeze** does the same per viewport in a layout. See [[Object Selection]] and
[[Layers]].

---

## Panel layouts

**View → Reset layout** restores the built-in panel arrangement.

**View → Layout ▸** saves and recalls named panel layouts:

- **Save current as…** — *Saves the current panel layout as a named .ini file.* Names may contain
  letters, digits, dash, and underscore
- **Switch to** — pick from the saved layouts

The log confirms `UI layout: saved as "<name>"` and `UI layout: switched to "<name>"`.

---

## Display settings that affect the viewport

**Settings → Display** (see [[Settings and Options]]):

| Setting | Effect |
|---|---|
| **Color theme** | Dark or Light |
| **Wheel zoom factor** | Zoom per wheel notch |
| **Display scroll bars in drawing window** | Scroll bars |
| **Display printable area**, **Display paper background**, **Display paper shadow** | Paper-space appearance |
| **Smooth line display** | Removes the jagged look on diagonal lines and curved edges |
| **Accelerated font display** | GPU-accelerated TrueType rendering |

---

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| Zoom extents shows a huge empty area | Something is at a wild coordinate — often a stray point from a bad import | Find and delete the outlier, then `ZE` again |
| The drawing looks stale | GPU cache | `REGEN` / `RE` |
| ORBIT will not start | You are in a paper layout | Switch to model space |
| Lines that should cross do not connect | They are at different elevations | Orbit to check, and see [[Object Snaps]] on apparent intersections |
| A surface is a flat mess of triangle edges | Surfaces render as edges in every style; `SHADED` does not fill them | Expected. `ORBIT` to read the shape |
| Panels are in the wrong place | Layout drift | **View → Reset layout** |

---

## Related

[[Drafting Aids]] · [[Paper Space and Layouts]] · [[Point Groups and Surfaces]] · [[Settings and Options]]
