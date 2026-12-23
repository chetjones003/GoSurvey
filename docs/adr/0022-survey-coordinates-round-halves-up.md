# 0022. Survey coordinates round halves up, not as Civil 3D prints them

- Status: Accepted
- Date: 2026-12-23
- Decided by: the project owner, a surveyor, as an informed decision after seeing how the two rules differ

## Context

Civil 3D and GoSurvey print a different last digit when a coordinate lies exactly halfway between two printed values. Civil 3D 2026 takes the value to 15 significant digits and rounds a half to the even digit in its point tables and point labels: easting 2100512.165 prints as 2100512.16, and 2100900.035 as 2100900.04. AutoCAD's dimensions and readouts round halves up. This was measured by having Civil 3D print about 300 values.

On one real drawing with 109 points, 13 of 218 table coordinates differed from Civil 3D, each by one in the last printed digit (0.01 ft).

GoSurvey was first changed to follow Civil 3D. The owner, knowing the differences above, then chose to go back.

## Decision

Coordinates and elevations round **up or down by whether the rest is above or below half, and an exact half rounds up** (away from zero). This is how surveyors round by hand. It holds in point tables, point labels, text fields and the Points list, the same as every other readout (`FormatLinear`).

## Consequences

A GoSurvey point table can differ from Civil 3D's by one in the last digit, only where the stored value is an exact half. That is expected. Do not report or "fix" it as a bug. Stored coordinates are not affected.

Every number in GoSurvey follows one rounding rule.
