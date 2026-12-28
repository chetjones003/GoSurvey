# Object Snaps

Object snap (**OSNAP**) pulls the cursor onto exact features of existing geometry, so a picked
point lands on a real endpoint or intersection instead of near it.

---

## Turning snap on and off

| Method | Notes |
|---|---|
| **`F3`** | Toggles OSNAP. Works **even while you are typing in the command line**, because it is a mode key rather than a character |
| **Status bar `OSNAP` button** | Same toggle; the button is lit when snap is on |
| **Settings → Drafting → Enable object snap** | Same setting |

---

## Choosing which snaps are active

**Right-click the `OSNAP` button** on the status bar for a checklist, or open
**Settings → Object Snap**. Both edit the same settings. The **3D Snap** button (`F4`) has a checklist of its own,
for the corners, edges and faces of solids.

![Object snap settings](wiki-img:13-options-drafting.png)

| Snap | Snaps to | Default | Priority |
|---|---|---|---|
| **Endpoint** | The ends of lines, arcs, polyline segments | **On** | Highest |
| **Intersection** | Points where two objects **genuinely meet in 3D** — their paths cross in plan *and* their elevations agree there. Curves count where they are drawn: a polyline bulge along its arc, an elliptical arc only over its own part | **On** | Highest |
| **Center** | The centre of a circle, arc, or ellipse (including circular and elliptical edges on standalone 3D solids). Hover near the centre or over the outline/rim to snap; hovering the rim keeps the crosshair at the mouse while the centre marker shows where the click will land | **On** | High |
| **Survey point** | The marker position of a survey point | **On** | High |
| **Midpoint** | The middle of a line or polyline segment | **On** | Medium |
| **Node** | A POINT object, and an alignment's PIs — where two tangents meet, over a curve or a spiral group — drawn as a circle with a cross | **On** | Medium |
| **Geometric center** | The centroid of a closed polyline | **On** | Medium |
| **Quadrant** | The 0°, 90°, 180° and 270° points of a circle or arc | **Off** | Medium |
| **Station** | Whole stations along an alignment | **Off** | Medium |
| **Surface** | A point on a surface, at the ground's elevation | **On** | Low |
| **Point cloud** | A measured point of an attached scan | **Off** | Low |
| **Apparent intersection** | Points where objects cross **as seen in the current view** but need not meet in space | **Off** | Medium |
| **Perpendicular** | The foot of a perpendicular from a reference point onto an object | **On** | Lowest |
| **Nearest** | The closest point of a line, straight polyline segment, spline or alignment (one-shot override only) | — | Lowest |

**Quadrant**, **Station**, **Apparent intersection** and **Point cloud** ship **off** — if you want one, tick it first.
Turn **Point cloud** off again when you finish with a scan: with millions of points on screen it finds one everywhere.

Two related settings live in **Settings → Drafting**: **Aperture (screen px)** (default 14.0), the size of
the diameter of the snap target circle — a snap is offered within half of it (7 px by default) of the cursor — and **Snap indicator half-size (px)** (default
15.0), the size of the glyph drawn at the candidate.

When two candidates are equally close, the higher-priority one wins. **Grips of selected objects
beat every geometry snap** and work regardless of the OSNAP toggle; no glyph is drawn for them.

### Object snap tracking (OTRACK)

Toggle with **`F11`** or the status-bar **OTRACK** button (on by default). While a command asks for a
point, **rest the cursor for a quarter of a second** on any running snap — an endpoint, midpoint,
intersection, centre and so on — to acquire it as a **tracking point**, drawn as a small green **+**.
Hovering the outline of a circle, arc, ellipse or closed polyline shows its centre marker without
moving the crosshair; clicking snaps to the centre, and resting there acquires it as a tracking
point. To drop an acquired point, move away from it,
then rest on the point itself again — crossing the outline again never drops its centre.

When the cursor comes within the aperture of the horizontal or vertical line through a tracking
point, it locks onto that line and a dotted path is drawn from the point through the cursor. Where the path
runs along the line you are drawing, it leaves the part between the line's first point and the cursor
clear, so the line stays visible. Along a path the cursor is drawn to:

- the **crossing of two paths**;
- where the path **crosses an object** (with **Intersection** snap on), marked with an X;
- the **foot of the perpendicular** from the command's reference point — for example the previous
  LINE point — onto the path (with **Perpendicular** snap on), marked with the perpendicular symbol.

Tracking works in a tilted 3D view as well, at the height of the acquired point, and on top of a solid.
To start a set distance from a corner, type `'CAL end + [6,5]` at the point prompt and click the corner. See
[[Transparent Commands]].

A real snap inside the aperture always wins. At most seven tracking points are kept (the oldest goes
first). They are cleared when you pick a point, when the command ends, and when you move away:
off every tracking path and well outside the area the points span. Heading toward the crossing of
two paths keeps them. Passing over objects without resting acquires nothing.

### Intersection versus apparent intersection

This distinction matters as soon as a drawing has elevations.

- **Intersection** is a real crossing: the two objects meet in space. This is as precise a feature
  as an endpoint, and is ranked as such.
- **Apparent intersection** is a crossing *in the current view only*. Two lines at different
  elevations look like they cross in plan view; they do not touch. Where the two candidate points
  differ, the one nearer the camera is offered.

A plan view cannot distinguish the two. Orbit the model (`ORBIT`) and the difference becomes
obvious. If you are working in 3D and want only genuine intersections, turn **Apparent
intersection** off.

### Perpendicular

Perpendicular only fires when the running command supplies a **reference point** to be
perpendicular *from* — the previous LINE point, the circle centre while sizing a radius, an earlier
3-point pick, and so on. Without a reference there is nothing to be perpendicular to, and the snap
offers nothing.

---

## One-shot snap override

**Shift + right-click** in the viewport opens the *Snap once — next pick* menu.

1. Pick a snap type. **Perpendicular** appears only when the running command has a reference point.
2. Your next pick snaps to that type alone, whatever the running snaps are set to. The command line
   says, for example, *"Midpoint snap locked for the next pick."*

This is how you reach a snap type you do not keep switched on, or one that a stronger snap keeps
winning over. **Nearest** is reached only this way: it lands on the closest point of the line,
straight polyline segment, spline or alignment under the cursor.

For a 3D solid, choose **Center** and hover its circular or elliptical rim to see the centre
marker. Click to place the point at the rim's centre and elevation. **Center of face** uses the
face under the cursor as its target.

---

## Snapping to PDF underlays

Object snap also works on attached PDFs. Vector endpoints, corners and circle centers use the
PDF viewer's snap-point index. Its ranking favors stable features over dense clusters of tiny
curve vertices. Legacy attachments without that index use raster-derived targets and a visibility mask.

| Target | How it is recognised |
|---|---|
| **Endpoints** | Line ends and stroke terminals — one foreground neighbour in the raster topology |
| **Corners** | Bends and junctions where two lines meet at an angle — two non-opposite neighbours |
| **Junctions** | T-intersections and crossings — three or more neighbours |
| **Midpoints** | On detected PDF line segments |
| **Perpendicular** | On detected PDF line segments |

Candidates are filtered through a visibility mask, so only points in areas with visible content are
offered.

Each attachment has an **Enable Snap** switch on its PDF Underlay ribbon. The corresponding
line/circle options decide which targets are offered; disabling circle targets does not turn
their centers into endpoints. See [[PDF Underlays]].

The raster fallback is useful when a PDF has no usable vector targets, including scanned drawings.

---

## Snap and the commands that ignore it

A few operations deliberately use the **unsnapped** cursor, because a nearby snap point would drag
a corner off target:

- `DELETE` selection windows
- `ZOOMWINDOW` corners

---

## Preview versus commit

During point-entry commands, the visible crosshair follows the active **snap point**, so it agrees
with the snap marker and the committed point. Object-selection steps deliberately use the raw
cursor and suppress object snapping, making it easier to pick the intended object.

If a result lands somewhere unexpected, look at the snap glyph before you click: the glyph marks
where the pick will actually go.

---

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| Nothing snaps | OSNAP is off | Press `F3`, or click the status-bar **OSNAP** button |
| An object offers no snaps | It is hidden by isolation | Run `UNISOLATE` to show it and snap to it again |
| It snaps, but never to the feature I want | That snap type is unticked | Right-click **OSNAP** and tick it |
| It keeps grabbing the wrong feature | Two candidates are close and the wrong one has higher priority | Use **Shift + right-click** for a one-shot override |
| Perpendicular offers nothing | The command has no reference point | Perpendicular needs a previous point; start from one |
| Lines that cross in plan will not give an intersection | They are at different elevations, so it is an *apparent* intersection | Enable **Apparent intersection**, or orbit to check the elevations |
| A snap marker floats away from the geometry when I orbit | Not a defect — the glyph is drawn at the snapped point's own elevation | Confirm the elevation in the status-bar readout |

---

## Related

[[Coordinate Input]] · [[Drafting Aids]] · [[PDF Underlays]] · [[Object Selection]]
