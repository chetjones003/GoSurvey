# PIPEPALETTE

**Command:** `PIPEPALETTE` — aliases: `PIPEPAL`
**Category overview:** [[Drawing Tools]]

**Ribbon:** Modeling → Piping → Library

Shows or hides the Pipe Fittings palette, which lists the fittings that match the run's size. Parts tagged for
another pressure class are left out; untagged parts stay listed, after the exact matches.

### Standard parts

These are built in, from 1/2 in to 24 in, and are drawn hollow at schedule 40:

| Kind | Made to | Sizes |
| --- | --- | --- |
| 90 elbows, long and short radius; 45 elbows | ASME B16.9, butt weld | 1/2 to 24 in |
| Tees and reducing tees, concentric and eccentric reducers, caps | ASME B16.9, butt weld | 1/2 to 24 in |
| 90 and 45 elbows, tees, couplings, caps | ASME B16.11 class 3000, socket weld (`SW`) and threaded (`THD`) | 1/2 to 4 in |
| Weldolets, sockolets, threadolets | MSS SP-97 | up to 24 in runs |
| Nozzles with a weld neck flange | ASME B16.5, CS150 and CS300 | 1/2 to 24 in |

A nozzle's length is a common one (6 in up to 4 in pipe, 8 in up to 12 in, 10 in above), because no standard
sets it.

Pick a part, then click where it goes:

- **Along a pipe**: a tee, reducer or coupling is cut into it. An olet is set on its side. A tee or olet faces
  the way you click from the centreline.
- **On a pipe's end or a connection point**: the part joins it and turns to line up. A weld neck flange is welded to
  a fitting and bolted to another flange's face. An end of another size
  is not joined: the part is set down there as it is, and the command line says so.
- **Anywhere else**: it is placed there as it is.

A reducer is listed for both of its sizes.

Modeling → Piping → **Fitting** is the same list as a drop-down, with a picture of each part. Pick one,
then click where it goes.

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]
