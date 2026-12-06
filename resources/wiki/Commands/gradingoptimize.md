# GRADINGOPTIMIZE

**Command:** `GRADINGOPTIMIZE`
**Ribbon:** Home > Optimize > Grading Optimization
**Category overview:** [[Point Groups and Surfaces]]

Raises or lowers a whole grading group so its earthwork balances, or reaches a net volume you set.

Every member of the group moves by the same amount. Side slopes re-run to the ground as the group
moves, so each grading's footprint follows, and Apply moves the source feature lines with it. Only the
area where the group and the ground overlap counts.

## The window

Typing `GRADINGOPTIMIZE`, or clicking the ribbon button, opens the Grading Optimization window.

1. Pick the **Ground surface** and the **Grading group**.
2. Choose **Balance cut and fill**, or **Target net volume** and enter it in cubic yards. Net is
   fill minus cut, so a positive target brings material in.
3. Leave **Re-daylight side slopes** on to re-run each grading's slopes to the ground at every trial.
   Turn it off to move the group as one rigid piece with every footprint fixed.
4. The search starts on its own and plays back one step at a time. Change an input and it starts
   again. **Stop** ends it; **Run again** repeats it.
5. Click **Apply** to move the group. One undo puts it back. **Close** leaves the drawing as it was.

What the window shows:

- **3D view**: the ground and the group, with heights exaggerated so slopes show. Blue is fill (the
  group sits above the ground), red is cut (it sits below). Labels give each volume. A dashed
  outline marks where the group started. Drag to turn the view; double-click to reset it.
- **Plan**: the same cut and fill seen from above, with ground contours and the section line A–A′.
- **Section A–A′**: a cut through the middle of the group: the ground, the group where it started
  (dashed) and where it is now.
- **Search**: each trial's net volume against its elevation change. Moving the whole group rigidly
  changes net volume by the overlap area for every foot, so those trials fall on one straight line
  and the search usually lands at its first estimate. Re-run side slopes grow or shrink the footprint
  as the group moves, so the line bends and the search takes a few more steps. The views play the
  steps on the starting footprint and show the moved footprint once the search ends.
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
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Rigid` | Move the group only; keep every footprint and source line |

The target is met within 0.01 yd3. GoSurvey refuses, and changes nothing, when the group is not
built, the two surfaces do not overlap, or no elevation change reaches the target. A read-only
drawing accepts only `Preview`.

A read-only drawing still opens the window, so you can watch the solve, but Apply stays off. A
group that is a data shortcut cannot be applied either: open its source drawing to move it.

When the result holds water, the command adds a warning with the number of low areas and the
deepest one's depth and area. Water is taken to leave the site 20% of the group's size beyond its
edges; a low area farther out than that, or in the ground away from the group, is not reported.

## What Apply changes

By default Apply raises or lowers each grading's baseline feature line and every infill boundary,
re-runs each daylight line to the ground with that grading's own slopes and target, and rebuilds the
group. All of it is one undo step. Because the sources moved, editing a member's grading later keeps
the move.

- A grading whose target surface is gone, or whose baseline no longer matches its daylight line,
  keeps its footprint and moves whole. The command says how many did.
- A grading built from another member's daylight line (a chained grading) cannot re-run yet; the
  command refuses and suggests `Rigid`.
- When a moved slope can no longer reach the ground at every station, the command refuses and says
  which grading, rather than leave a gap.

With `Rigid`, or the window option off, the move is stored in the group only. Daylight side slopes
move as they are, so after a move a slope's outer edge sits above or below the ground by the same
amount. Editing a member's grading, or re-adding a member, rebuilds that member from its unmoved
source; run the optimization again afterwards to move the whole group together.

---

## Related

- [[Commands/gradinggroup]]
- [[Commands/volumes]]
- [[Point Groups and Surfaces]]
- [[Command Reference]]
