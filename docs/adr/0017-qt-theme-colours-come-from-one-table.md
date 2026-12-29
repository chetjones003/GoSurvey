# Qt theme colours come from one table

- Status: Accepted
- Date: 2026-12-16

## Context

Lightening the dark appearance for outdoor use (issue #1820) meant changing about 670 hard-coded colours in 30 Qt files. The dark appearance used 244 distinct colours, 140 of them only once, most of them near-duplicates such as `#2b343d`, `#2b343c` and `#2b333b`. Retheming needed a script, and a few blocks were still missed because their dark/light condition used another variable name. The owner asked for the theme to live in one place so future theming is easier, and chose named roles, accepting small shade shifts where near-duplicates merge.

## Decision

Qt chrome colours come from `src/qt/QtTheme.hpp` (public header `GoSurvey/Qt/QtTheme.hpp`):

- **Neutral scale.** Each appearance has 20 graphite steps, evenly spaced in OKLab lightness and covering the range the chrome used. Step 1 is the deepest background (near-black in Dark, white in Light) and step 20 the strongest text, so a step plays the same role in both. Code uses `QtNeutral(dark, step)`, or `QtNeutral(dark, darkStep, lightStep)` where the two appearances want different steps. Stylesheets use `@n<step>@` or `@n<darkStep>/<lightStep>@`.
- **Accent.** The amber accent (REQ-436) keeps its named roles in `QtAccent` and adds `fillPressed`, `selection`, `selectionHover` and `onTint`. Stylesheets use `@selection@` and the other accent tokens.
- **Resolution.** `QtApplyTheme(qss, dark)` (formerly `QtApplyAccent`) resolves every token. `tools/check_qt_theme_tokens.py`, run by PR checks, rejects a token string that never reaches `QtApplyTheme` and any step outside 1..20.

Each existing grey was snapped to its nearest step (largest change 0.03 OKLab, about one shade). Status and data colours (success, warning and error indicators, icon tints, drawing and preview colours) stay where they are used and are not part of the theme.

## Amendment (2026-12-22, issue #1904)

Light step 1 is now a pale blue-grey (`#eff2f7`) instead of white, and both scales are neutral greys with a slight blue cast. Scrollbar thumbs are see-through, so they are not neutral steps; they have their own tokens, `@scroll@` and `@scrollHover@`.

## Consequences

Retheming an appearance means editing its row of 20 neutrals and its accent struct. Where dark and light differ only in colour, the two stylesheet branches merge into one with dual-step tokens. New chrome code picks a step instead of a hex value. Dark and light still keep separate stylesheet branches where their structure differs, and the dark scale is denser at the background end than the light one, so the two step numbers for one role often differ.
