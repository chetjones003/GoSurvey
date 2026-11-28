# Annotative text in DWG follows AutoCAD

- Status: Accepted
- Date: 2026-11-28

## Context

AutoCAD stores an annotative TEXT or MTEXT's height and frame at the scale of the object's default
annotation context (DXF 290 = 1). Each other scale has its own context record with the frame sized for
that scale. Fixtures made with AutoCAD 2025 in issue #1685 confirm this: an MTEXT made at 1:20 and saved
with CANNOSCALE 1:50 keeps height 2.0 and width 30 in the entity, while AutoCAD shows it 5.0 high and
75 wide at 1:50.

GoSurvey used to read and write that size at the drawing plot scale, while writing CANNOSCALE as the
status-bar scale. AutoCAD drawings then opened 10–50× too small. GoSurvey's own DWGs showed in AutoCAD
at a size that did not match GoSurvey, and each round trip compounded the error.

## Decision

GoSurvey reads a model-space annotative TEXT/MTEXT at the scale of its default context. Without a
default context that names a scale, it reads at CANNOSCALE, taking the wrap width from the CANNOSCALE
context when one exists. Text in blocks, on layout sheets, and text that is not annotative keeps the
drawing plot scale.

GoSurvey writes annotative TEXT/MTEXT at the status-bar annotation scale, which it also writes as
CANNOSCALE and as the default context. Each context record holds the frame sized for its own scale.

This rule applies to DWGs saved by earlier GoSurvey versions as well.

## Consequences

AutoCAD and GoSurvey show the same annotative text at the same size, in both directions. A DWG saved by
an earlier GoSurvey with the status-bar scale different from the plot scale opens at the size AutoCAD
already shows for it. That can differ from how the earlier GoSurvey showed it. GoSurvey `.gs` files are
unaffected.
