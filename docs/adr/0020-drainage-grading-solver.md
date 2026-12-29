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

1. **Fixed topology, z only.** Plan positions come from the member boundary, an interior
   triangular (hex) lattice at the chosen spacing, drains, each sump's rim points, outlet endpoints
   and shed points, triangulated once. Only elevations change, so every condition is linear in z.
   The lattice has no four co-circular points, so the surface the group later builds from the
   saved spots triangulates the same way the solver did; the sump rim points are nodes for the
   same reason.
2. **Flow tree.** A multi-source Dijkstra from the outlets over the triangle edges gives each point
   the next point downhill and its path length. Area groups restrict which outlets a point may
   reach. A point with no allowed path is reported, not guessed.
3. **Conditions** (all in feet):
   - flow: `z_i - z_next >= valleyGrade * L` along the tree;
   - maximum slope: each triangle's gradient inside an inscribed octagon (8 rows, `max * cos(pi/8)`);
   - minimum slope: along the triangle's mean flow direction, only where its corners agree. The
     default is half the valley grade, so no triangle is left flat. A triangle whose corners drain
     to different outlets (a divide) that the first solve leaves flatter than that gets a fall row
     along its solved gradient, and the solve runs again;
   - bounds, linear rules, and the net as an equality.
4. **Solver.** Augmented Lagrangian with L-BFGS (in `gradingdrainage.cpp`, no new library). The
   objective is pseudo-Huber earthwork against the ground, plus a small change penalty and an
   umbrella-Laplacian smoothness term scaled by the user's smoothness. A point miss under
   `kDrainageToleranceFt` (0.001 ft) counts as met.
5. **Invocation.** `GRADINGOPTIMIZE` gains a `Drainage` option (`Spacing`, `Smooth`). It applies to
   infill members whose mode is Auto, and runs after level B's search: B picks each unit's shift
   and tilt, then C refines the infill points. Fixed, Shift and Tilt members keep level B
   behaviour.
6. **Net.** The net is measured on the group as it builds, and the solve is repeated with each
   infill's target moved by its area's share of the miss, up to four rounds, until the miss is
   within the run's tolerance.
7. **Output.** Apply stores the solved elevations as the member's spots and creates the ridge and
   valley feature lines in the drawing, baked into the member like its strips. A valley is a run of
   flow-tree edges that carries at least 4 cells or 10% of the member's area; a ridge is where
   neighbouring points drain to different outlets. Either is dropped when shorter than two
   spacings. `GRADINGINFILL` refresh re-reads them, so the design survives a rebuild, and a rerun
   replaces them. Each point is then traced over the member as built, sumps and all, and the run
   reports how many reach an outlet.
8. **Rules.** Two rules judge drainage like any other: `Flow, <member>` (the share of the member
   whose water reaches no outlet, sampled from at most 256 triangle centres per trial) and
   `Valley[, <min %>]` (the flattest segment of any valley line). A Valley rule also sets the
   valley grade the solve uses; Slope, Depth, Elevation, Range and Same rules become rows or
   bounds of the solve.

## Consequences

- The result is a design the user can edit: spots and feature lines, not a hidden mesh.
- Plan positions never move in level C; a finer answer needs a smaller spacing.
- The solver is local: it finds a good answer near the level B start, not a proven global optimum.
- Infeasible inputs still return elevations, the closest found, with the worst miss reported.
