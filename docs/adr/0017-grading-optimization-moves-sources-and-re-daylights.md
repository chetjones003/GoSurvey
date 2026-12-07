# 0017. Grading Optimization moves source feature lines and re-daylights side slopes

- **Status:** Accepted (2026-12-06, owner decision in the #1783 design session)
- **Supersedes:** D-2026-11-10-b ("footprints and source gradings unchanged") for Grading Optimization

## Context

Grading Optimization v1 (#813) moves a whole grading group by one vertical shift. It edits only the
group's baked member strips, so footprints never move. That made the solve linear and exact in one
step, but it has two real costs:

- A member cut into a slope keeps a vertical bank where its side slope should be, and can trap water
  against it.
- The move lives only in the group. Editing a member's grading rebuilds that member from its
  unmoved source, so it silently drops back.

Level B (#1783) moves members separately: shift, tilt, rules and drains. That needs the design inputs
themselves to move.

## Decision

1. Each member has an **edge**:
   - **Slope**: its daylight grading re-runs against the ground at every trial, using the grading's
     own cut and fill slopes, so its footprint follows the move.
   - **Hard edge**: the footprint stays fixed (a wall or curb).
   - A member without a daylight grading can only be a hard edge. The optimizer never creates
     gradings.
2. **Re-daylight side slopes** is a window option, on by default, for level A and level B. Off keeps
   the v1 rigid behaviour.
3. **Apply edits the sources.** It changes the pad and baseline feature-line elevations, re-runs each
   affected grading from its `CadGradingDefinition`, rebuilds the group, and refreshes dependent
   volume surfaces and labels. All of that is one undo step.
4. Member modes, edges, locks, rules and drains are saved in the drawing with the grading group, so
   they survive DWG save and reopen and level C can reuse them.

## Consequences

- Net volume is no longer linear in a member's shift, so the solve becomes an iterative search: the
  window's step-by-step playback shows real steps. A trial costs a grading rebuild, so a solve takes
  seconds, not milliseconds. The search runs off the UI thread, has a time limit, and Stop keeps the
  best result so far.
- Members joined as one feature (an infill on a grading's baseline) form one unit with one move:
  dz + sx(x - cx) + sy(y - cy), its tilt allowed by the member's mode. Locks and Fixed-rim drains are
  constraints on that move, so a lock on a tilting unit is a pivot; a unit with no move left is held.
- The answer comes from a seeded multi-start pattern search over the units' moves, each shape getting
  its own 1-D solve for the net target. Answers rank by Must excess, Should excess, earthwork, then
  change, so a run repeats exactly; a sweep's probes are judged in parallel but taken in order.
- Moved members survive later edits to their gradings, because their sources moved.
- A typed `GRADINGOPTIMIZE` and the window keep one code path. Apply still goes through the command.
- Rigid mode stays available, so drawings and transcripts that rely on v1 behaviour still work.

## Alternatives considered

- **Keep footprints fixed and move only the baked strips** (v1): cheap and exact, but it leaves
  vertical banks and loses the move on the next member edit.
- **Store a per-member offset next to the unmoved sources:** keeps sources intact, but every consumer
  of a grading would have to apply the offset, and re-daylighting still needs the moved baseline.
