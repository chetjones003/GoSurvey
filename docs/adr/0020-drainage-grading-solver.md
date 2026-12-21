# 0020. Point-level drainage grading solves elevations on a fixed triangulation

- **Status:** Accepted (2026-12-21, #1784 design session)

## Context

Levels A and B (#813, #1783) move whole members: a shift, a tilt, a re-daylight. They cannot shape
the inside of an infill, so a flat pad still ponds wherever its boundary does not fall to a drain.
Level C (#1784) grades the infill point by point so every point drains to an outlet. The design
needs a solver that:

- holds slope limits, rules and the earthwork net together;
- respects drainage areas (a point may only use the outlets its area allows);
- adds no new dependency;
- stops honestly, with the closest answer, when the conditions cannot all be met.

## Decision

1. **Fixed topology, z only.** Plan positions come from the member boundary, an interior grid at
   the chosen spacing, drains, outlet endpoints and shed points, triangulated once. Only elevations
   change, so every condition is linear in z.
2. **Flow tree.** A multi-source Dijkstra from the outlets over the triangle edges gives each point
   the next point downhill and its path length. Area groups restrict which outlets a point may
   reach. A point with no allowed path is reported, not guessed.
3. **Conditions** (all in feet):
   - flow: `z_i - z_next >= valleyGrade * L` along the tree;
   - maximum slope: each triangle's gradient inside an inscribed octagon (8 rows, `max * cos(pi/8)`);
   - minimum slope: along the triangle's mean flow direction, only where its corners agree;
   - bounds, linear rules, and the net as an equality.
4. **Solver.** Augmented Lagrangian with L-BFGS (in `gradingdrainage.cpp`, no new library). The
   objective is pseudo-Huber earthwork against the ground, plus a small change penalty and an
   umbrella-Laplacian smoothness term scaled by the user's smoothness. A point miss under
   `kDrainageToleranceFt` (0.001 ft) counts as met.
5. **Invocation.** `GRADINGOPTIMIZE` gains a `Drainage` option (`Spacing`, `Smooth`). It applies to
   infill members whose mode is Auto, and runs after level B's search: B picks each unit's shift
   and tilt, then C refines the infill points. Fixed, Shift and Tilt members keep level B
   behaviour.
6. **Exact net.** After the solve, a final correction makes the net exact: a uniform shift when no
   point is pinned, otherwise a secant re-solve on the net target.
7. **Output.** Apply stores the solved elevations as the member's spots and creates the ridge and
   valley feature lines in the drawing, baked into the member like its strips. `GRADINGINFILL`
   refresh re-reads them, so the design survives a rebuild.

## Consequences

- The result is a design the user can edit: spots and feature lines, not a hidden mesh.
- Plan positions never move in level C; a finer answer needs a smaller spacing.
- The solver is local: it finds a good answer near the level B start, not a proven global optimum.
- Infeasible inputs still return elevations, the closest found, with the worst miss reported.
