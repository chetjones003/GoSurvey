# 0031. A fitted scan is moved in the drawing, never scaled, bent or rewritten

- Status: Accepted
- Date: 2026-12-28

## Context

Issue #1953 asks to fit a scan to control or to another scan, with a fit report. Survey software differs in what it lets such a fit change.
A scan can have hundreds of millions of points, and other drawings can use the same file.

## Decision

1. **Only the placement of the cloud in the drawing changes** (`CadPointCloud::placement`), by the same path as MOVE and ROTATE. Neither the scan
   file nor its cache is written. It is one undo step.
2. **The fit moves and turns, and never scales.** A laser scanner measures distances well; a scale other than 1 means a wrong unit, a
   wrong point, or grid against ground distances. With two or more pairs the report tells the scale that would fit best, and leaves it to the
   user. Laying a scan on others does not: worked out from the flat faces, a scan 0.1 percent too large came out as too small, and one with a wrong
   unit does not lie on the others at all.
3. **It keeps the scan level unless told otherwise.** Scanners level themselves better than a few clicked points can.
4. **Pairs can be left out of the fit and only checked.** Residuals of the pairs that were used always look better than the fit is.
5. **A scan is laid on others by point to plane between flat pieces**, each the middle and direction of the points in a cube of 0.25 ft or more.
   That averages the noise of the scan away, and takes the same memory however dense it is. Only where the scans can overlap is read.
6. **What the faces do not hold is reported and left alone.** Flat ground says nothing about where along it a scan belongs. The fit works out which
   ways are loose, does not move the scan that way, and says so.
7. **Nothing moves before the user has seen the residuals.** The command has its own session and window: unlike the tools of ADR 0029 it
   takes pairs of clicks and changes the cloud, where those take one click and add an object.
8. **Poles, trees and signs are a tool of ADR 0029**, with a finder and a session. What was measured is kept as the description of a survey point,
   which reports, exports and point groups already take.

## Consequences

- Objects taken from the scan before the fit do not follow it. Linked surfaces are marked out of date.
- Each scan is one rigid body. A scan put together from several setups with errors between them cannot be straightened here.
- Several scans are fitted one after the other. There is no adjustment of all of them at once, so errors add up along a chain of scans.
- The fit needs a start within its reach, 3 ft at first. Farther off, three pairs come first. Matching without a start is not tried.
