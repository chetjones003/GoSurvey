# 0023. Architectural and Engineering dimensions read a scaled length as inches

- Status: Accepted
- Date: 2026-12-23

## Context

GoSurvey's Architectural and Engineering formats took a scaled length to be in feet and multiplied it by 12. AutoCAD takes it to be in inches, so a drawing in feet needs a scale factor (DIMLFAC) of 12 there. The same DWG style therefore read 12 times apart in the two programs.

## Decision

Follow AutoCAD: these formats read the scaled length as inches. The style editor fills in the scale that gives inches in the drawing's unit when one of them is chosen.

`.gs` files record the rule as `dimensionFeetInchesFrom: "inches"`. A file without it gets the factor of 12 moved into its styles when it opens: the scale factor, round-off, limits, and the alternate units' multiplier and round-off.

## Consequences

Styles agree with AutoCAD in both directions, and dimensions in older `.gs` files read as they did. An older GoSurvey that opens a newer `.gs` file shows these dimensions 12 times too large.
