# 0030. Checks of a scan against the design only look, and keep nothing in the drawing

- Status: Accepted
- Date: 2026-12-28

## Context

Issue #1953 adds comparing a scan with a surface or solids, in color, and finding clashes and gaps. A scan has up to hundreds of
millions of points, and each needs a distance. The result depends on the scan, what of it is hidden, and the design, all of which can change
right after.

## Decision

1. **Neither command changes the drawing.** The result belongs to the session. It is not saved, and there is no undo step. Only
   the lines of **Draw Lines** are drawing objects. It stays with its drawing while another tab is worked in.
2. **Every point that is not hidden is read, from the cache, by a worker**, also those that thinning leaves out. The preview is a sample,
   and a clash can be one pipe wide.
3. **A comparison is two bytes a point in a temporary file**, in the order of the cache, deleted with the comparison. The renderer reads
   it next to each leaf it loads. Colors are worked out from the distance when drawn, so a new tolerance costs nothing.
4. **What was compared is kept, and compared with the drawing when that changes.** A result that no longer fits is marked out of
   date. It is not worked out again by itself, and not thrown away. Clipping, hiding by class and new objects count as changes too, the
   last when everything shown was checked.
5. **A surface is measured straight up and down, objects at right angles to the nearest face.** That is how grade and steel are checked.
6. **Distances to objects come from a tree of triangles in Geometry**, which knows nothing of scans. Solids are cut to within 0.002 ft
   for it, in whatever units. A mesh with gaps is a sheet: nothing is inside it.
7. **The bore of a pipe or fitting counts as inside it.** A scan shows the outside of a pipe, and a pipe through a pipe is a clash. Its open
   ends get lids, so what touches the end of a pipe is as near as it looks.
8. **An object that could not be measured is listed as not checked**, never as clear. A comparison with one is refused.
9. **Pipe runs get entity ids like every other object.** They never did, so several of them could not be told apart. They come last in the
   id sweep, so no saved id changes.

## Consequences

- Reading a very large scan takes as long as reading its file, each time. It can be cancelled.
- The temporary file needs 2 bytes for each point of the scan on the disk with the temporary folder.
- What is stored is exact to a 32,000th of the farthest distance compared. The averages and the two worst points are
  worked out from the exact distances, and the counts from the stored ones, so they match the colors.
- Points clipped away after a comparison are still in its report, which then says that it is out of date.
- Where two solids touch, the faces between them are measured to as well. A scan point deep inside both reads as near a face.
- Hide Objects works on a selected pipe run too, because it goes by id. Isolate Objects still leaves solids and pipe runs that are not
  selected showing.
