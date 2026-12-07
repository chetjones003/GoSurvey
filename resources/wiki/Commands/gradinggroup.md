# GRADINGGROUP

**Command:** `GRADINGGROUP`
**Category overview:** [[Point Groups and Surfaces]]

Collects grading results into a named group surface.

Select grading results, then:

| Usage | Effect |
|---|---|
| `GRADINGGROUP <name>` or `GRADINGGROUP <name>, Add` | Add them (creates the group) |
| `GRADINGGROUP <name>, Remove` | Remove them |
| `GRADINGGROUP <name>, List` | List the members, with each one's mode and edge, and the locks |
| `GRADINGGROUP <name>, Mode <Auto/Fixed/Shift/Tilt>[, <member>]` | Set how [[Commands/gradingoptimize]] may move them |
| `GRADINGGROUP <name>, Edge <Slope/Hard>[, <member>]` | Set whether their side slopes re-run when they move |
| `GRADINGGROUP <name>, Lock <x> <y>` | Hold the member vertex nearest the point (within 0.5 ft) at its elevation |
| `GRADINGGROUP <name>, Unlock <x> <y>` | Let the lock nearest the point go |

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

Use [[Commands/volumes]] with the group for cut, fill and net.

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]
