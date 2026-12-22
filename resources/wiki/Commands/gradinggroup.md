# GRADINGGROUP

**Command:** `GRADINGGROUP`
**Category overview:** [[Point Groups and Surfaces]]

Collects grading results into a named group surface.

Select grading results, then:

| Usage | Effect |
|---|---|
| `GRADINGGROUP <name>` or `GRADINGGROUP <name>, Add` | Add them (creates the group) |
| `GRADINGGROUP <name>, Remove` | Remove them |
| `GRADINGGROUP <name>, List` | List members, modes, edges, interior spot elevations and locks |
| `GRADINGGROUP <name>, Mode <Auto/Fixed/Shift/Tilt>[, <member>]` | Set how [[Commands/gradingoptimize]] may move them |
| `GRADINGGROUP <name>, Edge <Slope/Hard>[, <member>]` | Set whether their side slopes re-run when they move |
| `GRADINGGROUP <name>, Lock <x> <y>` | Hold the member vertex nearest the point (within 0.5 ft) at its elevation |
| `GRADINGGROUP <name>, Unlock <x> <y>` | Let the lock nearest the point go |
| `GRADINGGROUP <name>, Spot <x> <y> <z>, <member>` | Set the elevation of a point inside an infill |
| `GRADINGGROUP <name>, Unspot <x> <y>, <member>` | Remove an interior spot from an infill |
| `GRADINGGROUP <name>, Outlet <x> <y> [<x2> <y2>], <member>` | Mark a shed point or a segment of one infill edge as an allowed outlet |
| `GRADINGGROUP <name>, Unoutlet <x> <y> [<x2> <y2>], <member>` | Remove a marked outlet |
| `GRADINGGROUP <name>, Flow <x> <y>, <member>` | Trace the fall line from a point on the infill to an outlet or drain, or report that it is blocked |
| `GRADINGGROUP <name>, Flow, <member>` | Estimate the plan area draining to each outlet or drain and the blocked area |
| `GRADINGGROUP <name>, Area <drain>, <closed feature line>` | Send everything inside the line to that drain when Drainage regrades the group |
| `GRADINGGROUP <name>, Unarea <drain>[, <closed feature line>]` | Remove one drainage area or clear every area assigned to the named drain |

Mode and Edge act on the selected members, or on the one member named by its feature line. A name
picks the member listed under it; selecting a grading's baseline sets the mode or edge of the
grading built from it and of an infill bounded by it. An infill always follows its grading. Edge
Slope is refused for a member with no side slopes, since it always keeps its footprint. A group that
is a data shortcut cannot be changed here: open its source drawing.

### Modes and edges

- **Auto** (the default): Shift for a member drawn flat, Shift + tilt for one drawn on a slope. A
  member a Fall rule ([[Commands/gradingrule]]) names may tilt even when drawn flat.
- **Fixed**: the member stays where it is drawn.
- **Shift**: the member moves up or down by its own amount.
- **Tilt** (Shift + tilt): the member moves up or down and may also tilt as a flat plane, for example
  to follow the ground's fall.
- **Slope** (the default): the side slopes re-run to the ground when the member moves, so its
  footprint follows.
- **Hard edge**: the member moves whole and keeps its footprint, like a retaining wall or a curb.

### Locks

A lock is a called spot elevation that Grading Optimization must keep. A member that may tilt pivots
about its locks: one lock lets it tilt any way about that point, two let it hinge about the line
between them. A member that may only shift, or that has three or more locks not in a line, stays where
it is, and so does an infill on the same line. A [[Commands/drain]] with a Fixed rim counts as a lock
on the member it sits on. Locks show as a padlock in the drawing. If an edit removes a locked vertex,
Grading Optimization refuses until you unlock it. It also refuses, and says which point, when the
locks and Fixed rims on a feature disagree (no shift or tilt meets them all), or when they hold every
member that could move so nothing is left to reach the target.

Mode, edge and lock changes are one undo step each and are saved with the drawing.

### Interior spot elevations

Name the infill by its boundary feature line and enter drawing coordinates. `Spot` sets the finished elevation at
that position, including inside a sump. To edit a boundary elevation, edit the feature line.
`Unspot` removes the point and rebuilds the surface. Each edit is one undo step and survives save and reopen.

### Outlets and flow

A shed point can be anywhere on the infill. To mark an edge outlet, enter two points on the same edge.
`List` shows the outlet numbers `Flow` reports. Drains on the member whose rims meet the grade are also allowed destinations.
`Flow` follows falling valley edges where faces meet. With coordinates it checks one starting point. Without
coordinates it estimates areas by tracing four equally weighted samples per TIN triangle. Outlet edits are saved
with the drawing and can be undone.

### Drainage areas

When [[Commands/gradingoptimize]] regrades with `Drainage`, each point drains to the nearest outlet it can reach.
`Area` overrides that: every point inside the closed feature line drains to the named drain and nowhere else, and
any other drain or outlet inside it takes no water. Name an infill's own boundary to send the whole infill to one
drain. The drain must be inside the line. `List` shows the areas; each edit is one undo step and is saved with the
drawing. If the line or drain was deleted, use `Unarea <drain>` to clear the assignment by its saved drain name.

Use [[Commands/volumes]] with the group for cut, fill and net.

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]
