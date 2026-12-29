# Point Groups and Surfaces

A **point group** is a named rule that selects survey points. A **surface** is a TIN triangulated
from one or more point groups. Groups feed surfaces, so build them in that order.

---

## Point Groups

**Ribbon:** Survey → Groups

A group stores a **rule**, never a member list. Membership is recomputed from the current points
every time it is asked for — so a point imported after the group was defined joins it with no edit,
and a deleted point leaves nothing behind.

### Creating a group

Press **New point group**. Give it a name — names are unique within the drawing, and an empty name
is refused (*"Point group name cannot be empty…"*, *"A point group named … already exists — rename
refused."*).

### The rule

> **Include points matching ANY of:**

The criteria combine as a **union (OR)**. A point joins the group if it matches **any** filled-in
criterion.

| Criterion | What it matches |
|---|---|
| **Point numbers** | Ranges and singles, e.g. `1-500, 1200, 1400-1450`. Reversed ranges are normalised |
| **Description matches** | Wildcard against the point's **description** |
| **Raw description matches** | Wildcard against the point's **raw field code**. Separate several with commas, e.g. `EG*, TOP, TOE` |
| **Group picks** | Points picked by hand in the drawing. Always members, whatever the other criteria say |

**Wildcards** are case-insensitive: `*` matches any run of characters including none, `?` matches
exactly one, everything else is literal. Case-insensitivity is deliberate — field codes are typed
in the field, and `eg` meaning something different from `EG` would be a trap.

![Point Groups](wiki-img:08-point-groups.png)

*A group keyed on **Raw description matches** = `EG`, so office edits to the description cannot
break it.*

> **An empty rule matches nothing, not every point.** The dialog says so:
> *"No criteria set — this group contains 0 points."* Treating "no filter" as "match everything" is
> how a whole drawing ends up in a surface by accident.

### Working with a group

| Control | What it does |
|---|---|
| **Add selection** | Adds the currently selected points to the group as explicit picks — *"Added N point(s) to …"* |
| **Clear picks** / **Clear group picks** | Removes the explicit picks, leaving the rule criteria |
| **Delete** | Deletes the group |
| Live count | The dialog reports `Matches N of M points.` as you type |

### Description versus raw description

This is the reason both fields exist.

A crew codes a point `EG`. The office expands the description to `EXISTING GROUND — SW CORNER`. A
group keyed on **description** stops matching. A group keyed on **raw description** keeps matching,
because the raw code is never rewritten by an edit to the description.

**Key surface-building groups on raw description.**

Points saved before raw descriptions existed have an empty raw field; those fall back to the
description rather than being skipped.

---

## Surfaces

**Ribbon:** Survey → Surfaces

> *A surface is built from point groups — create one in Survey ▸ Groups first.*

A surface is a **TIN** — a triangulation of the points in the groups you choose.

### Creating a surface

1. Open **Surfaces** and press **New from group…**
2. Name the surface. Names are unique; an empty name is refused.
3. Under **Build from point groups:**, tick the groups to include. The dialog reports the total —
   `N point(s) selected.`
4. Press **Create**.

**At least three points are required.** With fewer, the dialog says
`N point(s) selected — need at least 3.` and Create is unavailable.

![Create Surface dialog](wiki-img:09b-surfaces-panel.png)

*The Create Surface dialog — choose **TIN surface**, name, style, and layer. After **OK**, assign
point groups in the Surfaces manager.*

![Surface Style dialog](wiki-img:09-surfaces.png)

*The Surface Style dialog — Display tab — controlling contour colours, triangle visibility, and
other surface display components.*

### The surface list

Open **Surfaces** from the Survey ribbon or Toolspace to see every surface, its point/triangle
counts, elevation range, and the groups it was built from. **Surface Properties → Statistics**
reports the same numbers in full. For a volume surface it also reports cut and fill, in cubic yards for a
drawing in feet or inches and in cubic metres for a metric drawing.

![Surface Properties — Statistics](wiki-img:09c-surfaces-list.png)

*Surface Properties for a built TIN — 500 points, 982 triangles, elevation 103.52 to 136.62, with
plan area and slope statistics.*

| Element | Meaning |
|---|---|
| `%d points, %d triangles.` | What the surface was built from |
| `Elevation %.2f to %.2f (%.2f range).` | The elevation range covered |
| **Built from:** | The groups feeding it. A group that has since been deleted shows as `(missing)` |
| `Not built.` | The surface exists but has never been triangulated |

### Rebuilding

**Rebuild** re-triangulates from the **current** points in the listed groups.

> *Rebuilds from the current points in the groups above.*

Because groups are rules, importing more points that match a group and then pressing **Rebuild** is
all it takes to bring a surface up to date. Nothing needs re-selecting.

A surface made from a scan is marked **out of date** when the scan changes, and **Rebuild** reads the scan
again. See [[Commands/pointcloudsurface]].

### Renaming and deleting

**Rename surface** and **Delete surface** are on the right of the panel. Both are confirmed in the
command log.

### Displaying a surface

A surface is drawn as its **triangle edges** — a wireframe mesh over the points.

> **Visual style does not shade a TIN.** Setting **Visual style** to `SHADED` has **no effect on
> surfaces**: they render as triangle edges in all three styles. `SHADED` fills *imported meshes*
> (`IMPORTMODEL`) and *hatches*, not TIN surfaces. Lit surfaces are a planned feature, not a
> current one — see [[Known Limitations]].

To read a surface in three dimensions, **orbit it**. Type `ORBIT` (`3DO`) and drag: the elevation
differences become obvious as the mesh tilts, which is the check that catches a bad shot or a spike
in the triangulation. `SURFELEV` gives you the numbers.

![Orbited TIN surface](wiki-img:11-surface-3d.png)

*The same surface after `ORBIT`. The ViewCube (top right) shows the view is no longer plan — major
and minor contours, survey points, and the Toolspace surface definition are all visible.*

See [[Views and Navigation]].

---

## Reading elevations off a surface — `SURFELEV` (`SE`)

**Ribbon:** Inquiry → Elev/Grade **Command:** `SURFELEV`, `SE`

```
SURFELEV — pick a point for its surface elevation; pick a second for grade. ESC cancels.
SURFELEV: Pick a point for its surface elevation | ESC cancel
SURFELEV: Second point for grade | ESC stops after the elevation
```

- **First pick** — reports the interpolated elevation on **every surface covering that point**.
- **Second pick** — reports the grade, slope, and distances between the two.

A pick that falls **outside** a surface says so rather than extrapolating a number you should not
trust.

With no surfaces in the drawing the command refuses to start:
`SURFELEV — there are no surfaces in the drawing. Build one from a point group first.`

---

## A worked example

**Goal:** a ground surface from field shots, excluding the control points.

1. **Survey → Groups → New point group.** Name it `EG`.
2. Set **Raw description matches** to `EG*`. The dialog reports how many points match.
3. **Survey → Surfaces → New from group…** Name it `Existing Ground`.
4. Tick the `EG` group and press **Create**. The panel reports the point and triangle counts and
   the elevation range.
5. Type `ORBIT` and drag to tilt the view — a 3/4 angle exposes spikes and bad shots that a plan
   view hides.
6. Use `SURFELEV` to spot-check elevations against known shots.

Later, after importing a second day of shots coded `EG`:

7. **Survey → Surfaces**, select `Existing Ground`, press **Rebuild**. The new points are already
   in the group.

## Surface contextual tools

With a surface selected, **Add Data → Point Files** opens Surface Manager. Under **Point Files**, use
**Add...** to link a CSV with its explicit column layout. The source remains linked and is read again
when the surface is rebuilt. This does not add the rows to the drawing's survey point database.

**Reduced LOD** and **High LOD** change the selected surface's viewport triangle detail. Reduced LOD
keeps every fourth TIN face for display; the full surface remains in use for elevation queries,
selection, plotting, and export. The choice is saved with the drawing.
The command-line forms are `SURFLODLOW <surface name>` and `SURFLODHIGH <surface name>`.

**Move to Surface** changes only the elevation of selected block references. Every selected block
must fall inside the selected surface; if any block is outside, none are moved.
To use the command line, select the block references and run `MOVETOSURFACE <surface name>`.

**Edit Surface → Add Point** and **Move Point** ask for the elevation after you click.

**Add Labels** places linked spot elevations, slopes between two points, contour labels and watershed basin
labels. Choose one and click in the drawing; keep clicking for more, and press Enter to finish. **Contours
Along a Line** labels every contour a line you draw crosses. **Add Legend** inserts a table with a color swatch per
range for the elevation, slope, slope-arrow, contour or watershed analysis: choose one and click where it
goes. Run the analysis in **Surface Properties** first. Typed forms are
`SURFLABEL <surface>, SPOT, x, y`, `SURFLABEL <surface>, SLOPE, x1, y1, x2, y2`,
`SURFLABEL <surface>, CONTOUR, elevation, x, y`, `SURFLABEL <surface>, WATERSHED`, and
`SURFACELEGEND <surface>, <ELEVATION|SLOPE|SLOPEARROW|CONTOUR|WATERSHED>, x, y`.
Surface-linked labels and legends refresh when the source surface is rebuilt.

**Crossing BL** opens a list of the places where two breaklines cross at different elevations. Pick one, then
**Higher**, **Lower** or **Average**. The typed form is `SURFCROSSBL <surface>, RESOLVE, x, y, HIGHER|LOWER|AVERAGE|TRIM-A|TRIM-B|elevation`.
Your lines are not changed. **Visibility** answers what can be seen: click the eye and the target for a line of
sight, or one spot and a radius for the area seen from it. It asks for the heights above the ground. Typed, `SURFACEVISIBILITY <surface>, LOS, eyeX, eyeY, eyeHeight, targetX, targetY,
targetHeight`.

**Volumes** opens a window with **Before** and **After** surfaces. It shows cut, fill and net, says whether that is
dirt to bring in or haul away, and stays current while it is open. **Use selected line** counts only the dirt
inside a closed polyline. Keep a result to compare designs, make a surface of the depths, place the numbers in
the drawing as a table, or export a CSV.

**Drape Lines** lays selected lines and polylines on the surface. They follow it when it changes.

**Water Drop**, **Catchment** and **Quick Profile** use the selected surface. Click in the drawing. Quick Profile
opens a window with the profile graph.

**Drape Image** attaches a readable PNG, JPEG, or BMP at a model-space location and clips it to the
selected TIN. Rebuilding the TIN updates the drape. The ribbon prompts for the image, lower-left
placement, size, and rotation; the command forms are `IMAGEATTACH <path>, x, y, width, height,
rotation-degrees` and `SURFDRAPE <surface>, <image-id>`.

**Create Profile** samples a saved existing-ground profile along a horizontal alignment and places
its profile view. Supply the alignment, profile name, sample interval, view origin, and positive
horizontal and vertical scales. Every triangle edge the alignment crosses is added to the
samples, so ridges and ditches are never stepped over. Profiles keep uncovered stations as gaps and refresh when the
surface is rebuilt. `SURFACELIST` reports the stable surface ID used by project references.

**Data Shortcut** is available only in a writable project. Save the source drawing in the project,
select its surface, and create the shortcut. In another project drawing, create a read-only surface
reference using the project-relative source drawing path and ID, for example
`CREATESURFACEREFERENCE Drawings/site.dwg, 42, Existing Ground`. References refresh when opened;
if the source is missing, the last saved display remains available. Surface definition edits are
refused on references, while their local name and display style can be changed.

---

## Grading groups and earthwork volumes

Create grading results with `GRADING`, then select the daylight feature lines to group.
Type `GRADINGGROUP Earthwork` to create a named group and add the selected gradings.
The group appears as an ordinary surface in Surface Manager and supports `SURFELEV`.
You can also open any ribbon **Grading** tool and type `Group Earthwork` at its prompt;
`Group Earthwork, Remove` and `Group Earthwork, List` work there too.

- `GRADINGGROUP Earthwork, Add` adds selected grading results, moving them out of any previous group.
- `GRADINGGROUP Earthwork, Remove` removes selected members and rebuilds the surface.
- `GRADINGGROUP Earthwork, List` lists the group's members, with each one's mode and edge.
- `GRADINGGROUP Earthwork, Mode Fixed` keeps the selected members still during Grading
  Optimization; `Edge Hard` keeps their footprint when they move.
- `DRAIN Inlet 1, 100, 50, Rim 101.5` places a drain the grade must meet; see [[Commands/drain]].
- **New rule…** in the Grading Optimization window adds a rule the answer is judged by. Choose the rule and fill in
  its numbers; a rule about a place asks you to click it. Typed: `GRADINGRULE Earthwork, Slope, Pad Edge, 1, 2`.
  See [[Commands/gradingrule]].
- `VOLUMES Ground, Earthwork` reports cut, fill and net against the existing-ground surface.
- **Home > Optimize > Grading Optimization** (`GRADINGOPTIMIZE Ground, Earthwork`) moves each member
  of the group, up or down and tilted where allowed, to balance cut and fill (or reach a net volume
  you enter) with the least earthwork.
  Side slopes re-run to the ground as it moves, and Apply moves the source feature lines too. Its window shows the best three answers in a 3D view, a plan and a section, with the group's rules, before you Apply;
  Apply is one undo step. See [[Commands/gradingoptimize]].

The design surface covers the slopes between each baseline and its daylight line. It does not
fill the interior of a closed pad or bridge the land between separate gradings. A group without
members has no surface triangles. Membership and the baked surface survive DWG save/reopen.

Baseline and target-surface edits do not automatically regrade a member or change its group's
surface. Explicitly rebuild a grading with `GRADING`, or re-add it after rebuilding, to refresh
its contribution. Incomplete daylight lines must be rebuilt before they can be grouped.

The **Grading** palette also supports distance, absolute-elevation and relative-elevation targets.
Use **Copy criteria to new baseline** to make a separate grading from an existing result's values.
Named criteria are saved with the drawing; saving, updating or deleting one can be undone. Applying
a preset creates a new result and does not link it to the preset. If its saved target surface has
been deleted, GoSurvey reports the missing target instead of choosing another surface.

The same palette can add or remove group members, add a closed feature line as an infill boundary,
list a group's members and delete a feature line together with its group contribution. The
**FLELEVEDIT** table shows station, elevation, length ahead and grades; edit elevations or grades,
raise/lower elevations, and insert or delete elevation points. Each applied edit is one undo step.

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| `New from group…` is unavailable | No point groups exist | Create one first in **Survey → Groups** |
| A group matches 0 points | Every criterion is empty, or the wildcard is wrong | An empty rule matches nothing by design. Try `*EG*` rather than `EG` |
| A group stopped matching after description edits | The rule is keyed on **description** | Key it on **Raw description matches** |
| Create is greyed out | Fewer than three points selected | Add more points or more groups |
| The surface is stale after an import | Surfaces are not rebuilt automatically | Press **Rebuild** |
| A group shows `(missing)` under Built from | The group was deleted after the surface was built | Recreate the group, or rebuild from a different one |
| `SURFELEV` refuses to start | No surfaces in the drawing | Build one first |
| `SURFELEV` says a pick is off the surface | The point is outside the TIN | It will not extrapolate. Add shots, or pick inside |

---

## Related

[[Survey Points]] · [[Views and Navigation]] · [[Inquiry Commands]] · [[Traverse Editor]]
