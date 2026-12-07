# GRADINGOPTIMIZE

**Command:** `GRADINGOPTIMIZE`
**Ribbon:** Home > Optimize > Grading Optimization
**Category overview:** [[Point Groups and Surfaces]]

Moves the members of a grading group so its earthwork balances, or reaches a net volume you set,
with as little cut and fill as it can find.

Each member moves on its own: up or down, and tilted too when its mode allows it
([[Commands/gradinggroup]]). Members joined as one feature (an infill on a grading's baseline) move
together. Side slopes re-run to the ground as members move, so each grading's footprint follows, and
Apply moves the source feature lines with it. Only the area where the group and the ground overlap
counts.

## How the answer is chosen

The net target is always met. Among the moves that meet it, GoSurvey searches for the one that:

1. breaks the group's Must rules ([[Commands/gradingrule]]) the least, then
2. breaks its Should rules the least, then
3. moves the least earth (cut plus fill), then
4. changes the drawn design the least.

The search starts from the drawn design and from several seeded random starts, so the same drawing
gives the same answer every time. It stops when more starts find nothing better, or at the time limit
(30 s unless you set another), and keeps the best answer so far. It also keeps the next two best
answers that differ from it by at least 0.05 ft; `Answer 2` and `Answer 3` show them.

A lock on a member that may tilt is a pivot: the locked vertex stays put and the member tilts about
it. A member that may only shift, or that has locks it cannot tilt around, stays put.

## The window

Typing `GRADINGOPTIMIZE`, or clicking the ribbon button, opens the Grading Optimization window.

1. Pick the **Ground surface** and the **Grading group**.
2. Choose **Balance cut and fill**, or **Target net volume** and enter it in cubic yards. Net is
   fill minus cut, so a positive target brings material in.
3. Leave **Re-daylight side slopes** on to re-run each grading's slopes to the ground at every trial.
   Turn it off to move the group as one rigid piece with every footprint fixed.
   **Target within ±** sets how close to the target counts as met (default 0.01 yd³; a looser
   tolerance stops sooner). **Report water deeper than** sets the shallowest standing water the
   window warns about (default 0.05 ft).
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
  water at least the ponding depth (0.05 ft by default) show in the water colour in both views, with the deepest one labelled.
  It is a warning, not a refusal: sometimes holding water is the plan.
- The figures, the step table, a progress bar and the time left.

## Typed form

| Usage | Effect |
|---|---|
| `GRADINGOPTIMIZE <ground>, <group>` | Balance cut and fill |
| `GRADINGOPTIMIZE <ground>, <group>, <net yd3>` | Reach that net volume |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Preview` | Report the move without making it |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Rigid` | Move the group only; keep every footprint and source line |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Redaylight` | Move the sources and re-run side slopes (the default) |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Tolerance <yd3>` | Count the target as met within this many yd3 (default 0.01) |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Ponding <ft>` | Warn only about water at least this deep (default 0.05) |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Time <s>` | Let the search run up to this many seconds (default 30, at most 3600) |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Answer <n>` | Use the second or third best answer instead of the best |

With one member that only shifts, the report says "raise by" or "lower by" as one number. Otherwise
it lists each member: `"West": raise 0.4982 ft, tilted 5.00% falling toward 180 deg`, where the
direction is the plan bearing measured counter-clockwise from east.

Rigid or Redaylight, the tolerance, the ponding depth and the time limit are saved with the group when you apply,
and a later run that leaves them out uses the saved ones. The window opens with them too.

The target is met within the tolerance, 0.01 yd3 unless you set another. GoSurvey refuses, and changes nothing, when the group is not
built, the two surfaces do not overlap, or no elevation change reaches the target. A read-only
drawing accepts only `Preview`.

A read-only drawing still opens the window, so you can watch the solve, but Apply stays off. A
group that is a data shortcut cannot be applied either: open its source drawing to move it.

The answer is judged against the group's rules ([[Commands/gradingrule]]). Each broken rule is listed
with how far off it is, Must or Should, then a tally. A broken rule does not stop Apply.

When the result holds water, the command adds a warning with the number of low areas and the
deepest one's depth and area. Water shallower than the ponding depth (0.05 ft unless you set
another) is a puddle and is not reported. Water is taken to leave the site 20% of the group's size beyond its
edges; a low area farther out than that, or in the ground away from the group, is not reported.

## What Apply changes

By default Apply raises, lowers or tilts each grading's baseline feature line and every infill
boundary by its own member's move, re-runs each daylight line to the ground with that grading's own slopes and target, and rebuilds the
group. All of it is one undo step. Because the sources moved, editing a member's grading later keeps
the move.

- A member set to Fixed with [[Commands/gradinggroup]] stays put, and so does a member held by its
  locks: locked vertices, or [[Commands/drain]]s with a Fixed rim, that leave it no way to move. If
  nothing is left to move, the command refuses. A line shared by a Fixed member and a moving one is refused too.
- A grading with a Hard edge, or whose target surface is gone, or whose baseline no longer matches
  its daylight line, keeps its footprint and moves whole. The command says how many did.
- A grading built from another member's daylight line (a chained grading) cannot re-run yet; the
  command refuses and suggests a Hard edge or `Rigid`.
- When a moved slope can no longer reach the ground at every station, the command refuses and says
  which grading, rather than leave a gap.

With `Rigid`, or the window option off, the move is stored in the group only (Fixed members still
stay put). Daylight side slopes
move as they are, so after a move a slope's outer edge sits above or below the ground by the same
amount. Editing a member's grading, or re-adding a member, rebuilds that member from its unmoved
source; run the optimization again afterwards to move the whole group together.

---

## Related

- [[Commands/gradinggroup]]
- [[Commands/gradingrule]]
- [[Commands/drain]]
- [[Commands/volumes]]
- [[Point Groups and Surfaces]]
- [[Command Reference]]
