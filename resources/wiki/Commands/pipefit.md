# PIPEFIT

**Command:** `PIPEFIT` — aliases: `PFIT`
**Category overview:** [[Drawing Tools]]

Places a fitting on a pipe run. The library has the standard ones built in; see [[Commands/pipepalette]].

1. Select exactly one pipe run.
2. Run `PIPEFIT <part type>`. Part types: `elbow-90`, `elbow-45`, `tee`, `olet`, `cross`, `reducer`,
   `flange`, `valve`, `coupling`, `cap`, `nozzle`, `other`. A reducer, a reducing tee and an olet need the
   other size too, larger or smaller for a reducer: `PIPEFIT reducer 3in`, `PIPEFIT olet 1in`.
3. Pick a point on the run, or type `X,Y,Z`. **Esc** cancels.

A tee or olet faces its branch towards the point you pick, in steps of 45 degrees round the pipe. A point on
the pipe's centreline faces it up. Beyond a reducer the run carries on at the new size. An elbow or an
eccentric reducer goes on the end of a pipe, not into the middle of one. An olet needs straight pipe under all of it.

A part of your own is used ahead of a standard one of the same type and sizes. The sizes on its connection points
say what its branch or other end is.

The ribbon's pipe-fitting flyout runs the same command. See [[Commands/pipepalette]].

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]
