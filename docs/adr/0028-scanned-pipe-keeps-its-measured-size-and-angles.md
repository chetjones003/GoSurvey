# 0028. Scanned pipe keeps its measured size and angles

- Status: Accepted
- Date: 2026-12-28

## Context

A routed pipe run is ideal: a standard size, and bends of 45 or 90 degrees that get an elbow. Pipe in a scan is neither
quite level, nor quite square, nor quite its nominal diameter. Issue #1953 asks for pipe drawn exactly as scanned by
default, a switch that squares it up, a report of the difference either way, and flanges and nozzles ready to connect.

## Decision

1. **A scanned pipe is a pipe run, not a solid of its own.** `CadPipeRun` gets three optional fields: `measuredOdIn`,
   `bendRadiusFt` and `exactBends`. With `exactBends` the run is bent by the real angle at each corner and passes through
   every vertex. Every pipe command works on it, and a drawing without the fields reads as before.
2. **It keeps its nominal size as well.** Class, flange tables and what is joined to it go by that. Only the drawn diameter
   is the measured one. Squared up, it gets the standard diameter when it is within 8 percent of it or its size was chosen by
   hand, and long-radius bends (see 8).
3. **The tracer knows only points.** `pipetrace::TracePipe` gets the scan through a function that returns the points near a
   place. It has no cache, drawing or units, so tests give it made-up scans.
4. **It follows the pipe from one click**: a cylinder fitted near the click, then a circle of that radius fitted in one
   cross-section after another, both ways. Straights are the stretches that fit a line. A corner is where two of their
   axes meet, which is what a pipe run has as a vertex. Then the radius is measured again on the straights and the pipe is
   followed once more with it.
5. **What cannot be a pipe is refused, not drawn.** A flat wall fits a line as well as a circle, and the rim of a flange
   goes round in one wide circle. Clicking a flange, or a neck too short to follow, looks for the pipe from points round about.
6. **Squaring up turns straights, it does not move ends at will.** Straights within the tolerance of level, plumb or 45 degrees
   up or down are turned to it, and so are bends near 45 or 90. The others are kept. The report counts both, with degrees.
7. **Flanges are standard library parts, cut into the run.** The class is the one whose rim is nearest what was measured. A
   collar no class fits is left out and counted, also when the user chooses the class.
8. **Squared up, bends of 45 and 90 degrees are elbows of the standard library, cut into the run as flanges are.** Only on
   pipe of standard diameter, only where the turn is within 0.03 degrees of it (two straights that fall 1/4" per foot are
   0.025 off at a square turn), and only where the elbow has room. Two that would overlap both stay bent pipe, as does one
   that would run into a flange or the end; the report counts them. An elbow within 0.04 ft
   of touching the next fitting is taken to be welded to it: what lies beyond is moved along to close the joint. As scanned, every bend is bent pipe.
9. **A slice is a way of looking, not a clip.** It limits what is drawn, snapped to and clicked, on this screen only. It is
   not saved, nor is the UCS it brings, and it is not an undo step. Extraction, surfaces and exports still see all that the scan view (ADR 0026) shows.

## Consequences

- One bend radius is measured for a whole pipe, the middle one of its bends. Where they differ, the report shows it.
- Points farther than about an eighth of the radius from the wall are taken for a support, a clamp or a neighbour, and are not in
  the report.
- A run drawn as scanned gets no elbows. Those of the library turn 45 or 90 degrees exactly, and would leave gaps at any
  other angle.
- Every elbow is long radius, butt weld. The scan does not tell a socket-weld or threaded one from it.
- An older GoSurvey ignores the new fields and draws such a run with its nominal size, and its bends the old way.
- About a third of the way round the pipe must be seen. Gaps up to 3 feet are bridged in a
  straight line.
- Tees are not found. Each branch is clicked by itself.
