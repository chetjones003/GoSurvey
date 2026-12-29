# GRADING

**Command:** `GRADING` — aliases: `GRD`
**Category overview:** [[Point Groups and Surfaces]]

Grades side slopes from a feature line out to a target, giving the daylight line.

### Workflow

1. **Baseline**: select ONE feature line. Draw one with [[Commands/featureline]] first.
2. **Options**, then **Enter** to grade:
   - `C` / `F`: cut and fill slopes, as run:rise (`3:1`), a bare run (`3`), or a percent.
   - `S`: choose the target surface.
   - `T`: target type: `Surface`, `Distance` (then a grade percent), `Absolute` elevation, or `Relative` elevation change.
   - `Group <name>[, Add/Remove/List]`: manage the grading group of selected results.

### How the slope is measured

- The slope typed is measured square to the baseline in plan. At a corner it runs out along the line that splits the
  corner, far enough that the faces on both sides keep that slope. A 3:1 fill from a level 10 ft high pad onto level
  ground has its toe 30 ft out from every side.
- The slope stops at the first place it meets the ground, up to the edge of the surface.
- There is one daylight point for each point of the baseline, joined by straight lines. Over ground that rolls between
  them, add points to the baseline.

Select an existing grading result before running `GRADING` to edit it. **Esc** cancels.

See also [[Commands/gradinggroup]] and [[Commands/gradinginfill]].

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]
