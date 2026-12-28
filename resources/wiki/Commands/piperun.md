# PIPERUN

**Command:** `PIPERUN` — aliases: `PIPE`
**Category overview:** [[Drawing Tools]]

Routes a 3D pipe run.

### Workflow

1. **Nominal size**, with an optional pressure class: e.g. `4in` or `4in CS150`.
   `4`, `4"`, `4 in` and `1-1/2` are read too. Sizes: 0.5in, 0.75in, 1in, 1.25in, 1.5in, 2in, 2.5in, 3in, 3.5in, 4in, 5in, 6in, 8in, 10in, 12in, 14in, 16in, 18in, 20in, 22in, 24in.
   Classes: `CS150`, `CS300`.
2. **Wall thickness** in inches. **Enter** uses schedule 40.
3. **Points**: click or type them. `U` undoes the last point. `COMPASS` toggles the compass. `FITTINGS` turns automatic fittings on or off.
   `END` or **Enter** finishes. Type `X,Y` or `X,Y,Z`; `@dx,dy` or `@dx,dy,dz` from the last point;
   `distance<bearing` (degrees clockwise from north); or a distance alone, along the cursor direction.

### Automatic fittings

When the run is finished, PIPERUN puts in:

- an elbow at each 90 or 45 degree bend, to within half a degree. The pipe itself is bent at any other angle,
  or where a leg is too short for the elbow;
- a tee where the run starts or ends on the side of another run, square to it: an equal tee for the same size, a
  reducing tee where one is made for the two sizes, and a weldolet for a smaller branch than that or
  where the pipe is too short for a tee.

To place fittings by hand instead, clear **Auto fittings** on Modeling → Piping, or type `FITTINGS` while
routing. The choice is remembered. See [[Commands/pipepalette]] for the parts.

Points snap to the faces of solids, pipe runs and block fittings, and to a fitting's ports. A snapped
point is taken as it is; the compass only guides a free cursor. Shift+right-click → **Center of face**
snaps once to the middle of a face.

The compass is a flat dial at the height of the last point. It stops at every 45° and at the
[[POLAR|Drafting Aids]] angles. While it is on, merely being over a solid's face does not snap the next
point; end points, centers and connection points still do. It does not point up: type a riser as
`@0,0,4`. A point the pipe cannot turn to is refused and the route is kept.

Run alone, `PIPERUN` opens a dialog with the size, pressure class and wall in drop-downs. Give them on
the command line to skip it: `PIPERUN 4in` (then asks the wall), `PIPERUN 4in CS150 SCH40` or
`PIPERUN 4in 0.237`. The run is drawn live from the second
point; **Esc** removes it.

Picking a part in the Pipe Fittings palette and clicking a pipe's end joins it there, turned to line up
with the pipe; clicking along the pipe splices it in. A part lines up by its connection points. A SAT
part without any takes them from its own faces.

While a pipe or a fitting is being placed, every connection point in the drawing shows as a ring with
a short line out of it, and the cursor snaps to them (3D OSNAP, `F4`). The fitting's preview turns to
line up as soon as it reaches one. The same happens with `INSERT` when the cursor snaps to a
connection point.

See also [[Commands/pipefit]], [[Commands/pipesplit]], [[Commands/pipejoin]], [[Commands/pipeprop]],
[[Commands/pipesys]].

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]
