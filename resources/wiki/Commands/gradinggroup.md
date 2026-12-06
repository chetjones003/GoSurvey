# GRADINGGROUP

**Command:** `GRADINGGROUP`
**Category overview:** [[Point Groups and Surfaces]]

Collects grading results into a named group surface.

Select grading results, then:

| Usage | Effect |
|---|---|
| `GRADINGGROUP <name>` or `GRADINGGROUP <name>, Add` | Add them (creates the group) |
| `GRADINGGROUP <name>, Remove` | Remove them |
| `GRADINGGROUP <name>, List` | List the members, with each one's mode and edge |
| `GRADINGGROUP <name>, Mode <Auto/Fixed/Shift/Tilt>` | Set how [[Commands/gradingoptimize]] may move them |
| `GRADINGGROUP <name>, Edge <Slope/Hard>` | Set whether their side slopes re-run when they move |

Selecting a grading's baseline sets the mode or edge of the grading built from it, and of an infill
bounded by it. An infill always follows its grading.

### Modes and edges

- **Auto** (the default): Shift for a member drawn flat, Shift + tilt for one drawn on a slope.
- **Fixed**: the member stays where it is drawn.
- **Shift** and **Tilt** (Shift + tilt): the member moves up or down. For now every moving member
  takes the group's one lift; tilt and separate moves per member are still to come.
- **Slope** (the default): the side slopes re-run to the ground when the member moves, so its
  footprint follows.
- **Hard edge**: the member moves whole and keeps its footprint, like a retaining wall or a curb.

Mode and edge changes are one undo step each and are saved with the drawing.

Use [[Commands/volumes]] with the group for cut, fill and net.

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]
