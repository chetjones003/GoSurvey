# GRADINGOPTIMIZE

**Command:** `GRADINGOPTIMIZE`
**Ribbon:** Home > Optimize > Grading Optimization
**Category overview:** [[Point Groups and Surfaces]]

Raises or lowers a whole grading group so its earthwork balances, or reaches a net volume you set.

Every member of the group moves by the same amount. Plan positions, footprints and the source
gradings do not change. Only the area where the group and the ground overlap counts.

## The window

Typing `GRADINGOPTIMIZE`, or clicking the ribbon button, opens the Grading Optimization window.

1. Pick the **Ground surface** and the **Grading group**.
2. Choose **Balance cut and fill**, or **Target net volume** and enter it in cubic yards. Net is
   fill minus cut, so a positive target brings material in.
3. The search starts on its own and plays back one step at a time. Change an input and it starts
   again. **Stop** ends it; **Run again** repeats it.
4. Click **Apply** to move the group. One undo puts it back. **Close** leaves the drawing as it was.

What the window shows:

- **3D view**: the ground and the group, with heights exaggerated so slopes show. Blue is fill (the
  group sits above the ground), red is cut (it sits below). Labels give each volume. A dashed
  outline marks where the group started. Drag to turn the view; double-click to reset it.
- **Plan**: the same cut and fill seen from above, with ground contours and the section line A–A′.
- **Section A–A′**: a cut through the middle of the group: the ground, the group where it started
  (dashed) and where it is now.
- **Search**: each trial's net volume against its elevation change. Moving the whole group changes
  net volume by the overlap area for every foot, so the trials fall on one straight line and the
  search usually lands on the target at its first estimate.
- **Drainage**: whether water would stand on the result. Low areas that touch the group and hold
  water 0.05 ft deep or more show in the water colour in both views, with the deepest one labelled.
  It is a warning, not a refusal: sometimes holding water is the plan.
- The figures, the step table, a progress bar and the time left.

## Typed form

| Usage | Effect |
|---|---|
| `GRADINGOPTIMIZE <ground>, <group>` | Balance cut and fill |
| `GRADINGOPTIMIZE <ground>, <group>, <net yd3>` | Reach that net volume |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Preview` | Report the move without making it |

The target is met within 0.01 yd3. GoSurvey refuses, and changes nothing, when the group is not
built, the two surfaces do not overlap, or no elevation change reaches the target. A read-only
drawing accepts only `Preview`.

A read-only drawing still opens the window, so you can watch the solve, but Apply stays off. A
group that is a data shortcut cannot be applied either: open its source drawing to move it.

When the result holds water, the command adds a warning with the number of low areas and the
deepest one's depth and area. Water is taken to leave the site 20% of the group's size beyond its
edges; a low area farther out than that, or in the ground away from the group, is not reported.

The move is stored in the group, not in the source feature lines. Editing a member's grading, or
re-adding a member, rebuilds that member from its source and drops it back to its own elevations
while the rest of the group stays moved. Run the optimization again afterwards to move the whole
group together.

Daylight side slopes move with the group as they are; they are not re-run against the ground, so
after a move a slope's outer edge sits above or below the ground by the same amount.

---

## Related

- [[Commands/gradinggroup]]
- [[Commands/volumes]]
- [[Point Groups and Surfaces]]
- [[Command Reference]]
