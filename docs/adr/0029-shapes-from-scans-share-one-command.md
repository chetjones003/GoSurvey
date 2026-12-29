# 0029. Tools that take a shape from a scan share one command and one window

- Status: Accepted
- Date: 2026-12-28

## Context

Issue #1953 adds tools that click a scan and draw what was scanned: pipe and flanges (ADR 0028), and now steel, tanks, flat
faces, curbs and edges. The rules are the same for all: drawn exactly as scanned by default, a switch that squares it up
within a tolerance, a report of the difference either way, and nothing placed before the user has looked at it.

## Decision

1. **One command session does what they share.** `stepengine::ScanShapeSession` has the click, the worker that reads the scan, the
   review, the words, the prompt and the undo-safe placing. A tool says how to find its shape, what to report and what to place.
2. **One window shows any of them.** A tool describes its settings, report and table as data (`ScanShapeOption`,
   `ScanShapeReview`). The window has no code for a single tool, and sends the words a user could type.
3. **The finders know only points.** Each gets the scan through `pointcloud::PointsNear`, as the pipe tracer does. They have no
   cache, drawing, units or steel table. Tests give them made-up scans.
4. **Square up is one setting for everything with a direction, in degrees.** An edge has none: it is straightened within a distance
   in feet, and has its own switch.
5. **Steel is matched to the AISC tables by its whole cross-section**, not by a measured depth and width. A scan rarely shows both
   sides of either. All shapes that fit are ranked and offered. Two sizes can differ by less than the scan's noise, so the window
   says which others fit nearly as well and never claims to be sure. European HE and IPE sizes are in tables of their own, which
   the user chooses (issue #1988): some are a tenth of an inch from an AISC size, so with both at once each would be named as the other.
6. **Steel and tanks are plain solids.** They are not new object types. Fillets and flange slopes are left out, and a dished head is
   eight straight bands.
7. **A tank as scanned has the radius that was measured at each height.** Its volume by height is worked out from the same shape,
   cut by a level plane, so a leaning tank is right too. It is the volume of the outside.
8. **Faces, edges and curbs are lines and 3D polylines**, which breaklines, profiles and dimensions already take. A face remembers the ones
   placed before it in the same command, so that the line where they meet can be drawn.

## Consequences

- All of these work in feet only, as pipe does.
- The size of steel, the name of a tank and what was measured are not kept in the drawing. The report is shown before placing and is in
  the command log.
- Openings in a face are counted, not outlined. Round tube is traced as pipe. Connections, plates and bolts are not found.
- The next tools of this kind, for poles and trees, need a finder and a session, and no window.
