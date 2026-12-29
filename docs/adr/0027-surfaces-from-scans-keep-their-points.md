# 0027. Surfaces from scans keep their points and wait for a rebuild

- Status: Accepted
- Date: 2026-12-28

## Context

Every other surface is built again whenever the drawing changes, from sources that are all in memory. A scan is hundreds
of millions of points on disk. Reading it takes from seconds to minutes, the surface needs perhaps one point in a
thousand, and the scan may not be there when the drawing is opened on another machine. Issue #1953 asks for a surface that
stays linked to its scan, is marked out of date when the scan, a clip or a setting changes, and is rebuilt when asked.

## Decision

1. **The surface keeps the points it took.** `CadSurfaceScan` holds the linked clouds, the settings and the thinned points,
   and all of it is saved with the drawing. The points join point groups, breaklines and boundaries as one more source, so
   those still rebuild the surface by themselves, without the scan.
2. **A fingerprint tells when it is out of date.** `SurfaceScanFingerprint` is a hash of what the clouds show the surface:
   the scan's name, size and file version, placement, clips, thinning and, as far as they matter, classes. It is compared, not notified,
   so undo, redo and opening a drawing need no code of their own. A change that cannot reach the surface does not mark it.
3. **Only the user starts a read.** `SurfaceState::ScanChanged` is shown and logged once; Rebuild reads the scan in the
   background and replaces the points in one undo step.
4. **Thinning to a tolerance is greedy insertion** (Garland and Heckbert): a grid of up to a million cells takes
   the scan point nearest the average height of each cell, an even cover of them is triangulated, and the farthest from the
   surface are added until all are within the tolerance or the limit is met. The average keeps scanner noise out, yet every
   point kept is a real one. Even spacing takes all the points of a coarser grid.
5. **The fit is measured, not assumed.** The finished surface is compared with about 300,000 scan points that thinning did
   not choose by, and the average and worst distance are reported.
6. **Ground is a simple morphological filter** (Pingel, Clarke and McBride, 2013) on a grid of the lowest points. Its memory
   goes with the area, not the number of points, and its three settings are ones a surveyor can judge by eye. The result is a
   class layer (ADR 0026), so it is reviewed, corrected and undone like any other.

## Consequences

- A drawing grows by about 24 bytes for each point a linked surface keeps, more as text, and undo shares them.
- The tolerance is held against the points of that grid. Another scan point can be farther off, which the report shows.
- Terrain with overhangs keeps one height for each place, like any TIN.
- Hull triangles can span a gap in the scan. The user adds a boundary; nothing guesses which gaps are real.
- A cloud deleted from the drawing leaves its surface with the points it has, and marked out of date.
