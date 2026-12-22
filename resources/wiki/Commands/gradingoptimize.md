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

1. breaks the fewest of the group's Must rules ([[Commands/gradingrule]]), then breaks them by the
   least (each rule's miss measured in its own units: 1% of slope, 0.1 ft of elevation, 10 degrees
   of fall, 0.1 ft of standing water), then
2. does the same for its Should rules, then
3. moves the least earth (cut plus fill), then
4. changes the drawn design the least.

The search starts from the drawn design and from up to eight seeded random starts, so the same
drawing gives the same answer every time. It stops when two starts in a row find nothing better,
after 1200 tries, or at the time limit (30 s unless you set another), and keeps the best answer so
far. It also keeps the next two best answers that differ from it by at least 0.05 ft; `Answer 2` and
`Answer 3` show them.

A lock on a member that may tilt is a pivot: the locked vertex stays put and the member tilts about
it. A member that may only shift, or that has locks it cannot tilt around, stays put. When the locks
and Fixed drain rims on a feature disagree, or leave nothing free to reach the target, the command
refuses and names the point or group; unlock a vertex or give a drain a Range rim.

## The window

Typing `GRADINGOPTIMIZE`, or clicking the ribbon button, opens the Grading Optimization window. It
stays open beside the drawing, so you can pick points and edit rules while it runs.

1. Pick the **Ground surface** and the **Grading group**.
2. Choose **Balance cut and fill**, or **Target net volume** and enter it in cubic yards. Net is
   fill minus cut, so a positive target brings material in.
3. Leave **Re-daylight side slopes** on to re-run each grading's slopes to the ground as members
   move. Turn it off to move the group with every footprint fixed.
   **Target within ±** sets how close to the target counts as met (default 0.01 yd³).
   **Report water deeper than** sets the shallowest standing water the window warns about (default
   0.05 ft). **Search for at most** sets the time limit (default 30 s).
   **Regrade infills so every point drains** turns on [Drainage](#drainage): once the search settles,
   each kept answer is regraded point by point. **Point spacing** and **Smoothness** set its spacing
   and how much a smooth surface matters against earthwork.
4. The search starts on its own and the views show its best answer as it goes. Change an input or a
   rule and it starts again. **Stop** keeps the best answers found so far; **Run again** repeats it.
5. Pick **1 · best**, **2** or **3** to show an answer, then click **Apply** to move the group. One
   undo puts it back. **Close** leaves the drawing as it was. If a member's line was edited since
   the search, Apply refuses and asks you to run it again rather than write a stale answer.

The **Rules** tab lists the group's rules ([[Commands/gradingrule]]) with whether the answer on show
keeps each one; broken rules show in red, and the Rules figure turns red when a Must rule breaks. Type a rule the way `GRADINGRULE` takes it and click **Add**; **Pick point** adds a
clicked point's coordinates to it. **Must / Should** switches the selected rule and **Remove**
deletes it. **Pick lock…** locks the member vertex you click, and **Pick drain…** places a drain
([[Commands/drain]]) where you click. Each of these is an ordinary command in the drawing, so undo
takes it back. The **Members** tab lists each member with its Mode and Edge
([[Commands/gradinggroup]]) to change in place, and how the answer on show moves it. A member whose
feature line is gone shows greyed out.

What the window shows:

- **Figures**: the answer's earthwork (cut plus fill), net against the target, cut, fill, how many
  rules it breaks, and whether water would stand on it.
- **3D view**: the ground and the group, drawn by the same renderer and shading as the drawing.
  Heights are exaggerated so slopes show; the factor is in the corner. The group's top is blue
  where it is fill (above the ground) and red where it is cut (below it), deeper colour for more
  depth, with walls where it meets the ground. Contours, the group's outline, a light outline where
  it started, the section line A–A′ and the rules' symbols (locks, drains, the way a member must
  fall) are drawn on it. Drag to turn the view, scroll to zoom, double-click to reset it.
- **Plan**: the same cut and fill seen from above, with ground contours, the rules' symbols and the
  section line A–A′.
- **Section A–A′**: a cut through the middle of the group: the ground, the group where it started
  (dashed) and where the answer puts it.
- **Search**: the earthwork of every answer tried, in order, coloured by whether it breaks a Must or
  a Should rule. The line is the best so far, and the kept answers are numbered.
- **Drainage**: whether water would stand on the answer. Low areas that touch the group and hold
  water at least the ponding depth show in the water colour, with the deepest one described. It is
  a warning, not a refusal: sometimes holding water is the plan. With Drainage on, it shows how many
  of the regraded points drain and how many valleys and ridges were drawn.
- **Outlets, valleys and ridges**: marked edge outlets are drawn as thick water-coloured lines and
  shed points as small triangles. With Drainage on, the answer's valleys are drawn in the water
  colour and its ridges as dashed lines, on the plan and in the 3D view.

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
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Drainage` | Also regrade each Auto infill point by point so every point drains (see below) |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Drainage Off` | Move members only (the default) |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Drainage, Spacing <ft>` | Space the regraded points this far apart (default 10, 1 to 1000) |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Drainage, Smooth <0-1>` | Prefer a smoother surface over less earthwork (default 0.5) |

With one member that only shifts, the report says "raise by" or "lower by" as one number. Otherwise
it lists each member: `"West": raise 0.4982 ft, tilted 5.00% falling toward 180 deg`, where the
direction is the plan bearing measured counter-clockwise from east.

Rigid or Redaylight, the tolerance, the ponding depth, the time limit and Drainage with its spacing and smoothness are saved with the group when you apply,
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

## Drainage

Moving whole members cannot shape the inside of a pad or lot, so a flat infill still holds water
wherever its edge does not fall to a drain. With `Drainage`, after the search picks each member's
move, GoSurvey regrades every infill whose mode is Auto ([[Commands/gradinggroup]]) point by point
so every point drains to an outlet: a [[Commands/drain]] on it, or an edge or shed point marked with
`GRADINGGROUP <group>, Outlet`.

- The points sit on a triangular lattice at the spacing you set, plus the infill's boundary
  vertices, drains, sump rims, outlets and spot elevations. Only their elevations change.
- Water falls at least 0.5% along every path to an outlet unless a `Valley` rule sets another, and
  no triangle is left flatter than half that. Slope, Depth, Elevation, Range and Same rules
  ([[Commands/gradingrule]]) are kept as the regrade's conditions.
- Apply requires the net to meet the target tolerance. The report says how many points drain and how many valleys
  and ridges it drew: `drainage on "Lot Edge": 433 of 433 points drain to an outlet; 1 valley,
  1 ridge.` When not every condition can be met, it names the worst miss and still shows the
  closest answer it found. Answers outside the net tolerance are available for preview only.

Apply writes the regraded points as the infill's spot elevations, moves its boundary vertices, and
draws each valley and ridge as a feature line named after the infill (`Lot Edge Valley 1`,
`Lot Edge Ridge 1`). They are ordinary feature lines, built into the group: edit one and refresh
the infill with [[Commands/gradinginfill]] to keep the change. Running again replaces them. An
infill whose boundary is shared with a grading keeps its boundary as drawn and only its inside is
regraded.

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
- A grading built from another member's daylight line (a chained grading) is one feature with the
  member it is built on, so the two move together.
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
