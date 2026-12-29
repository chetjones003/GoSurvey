# LEGEND

**Aliases:** `F2FLEGEND`, `AUTOLEGEND`

Places or updates a live-updating drawing legend block (`F2F_AUTO_LEGEND`) built automatically from the Field-to-Finish codes currently present in the drawing.

## Behaviour
- Scans all survey points (honoring remembered typo aliases and per-point code overrides) and includes **only** the codes actively used in the drawing.
- Draws each code's actual symbol block, point marker, or styled line sample alongside its description from the Code Library.
- **Live updates:** whenever survey points are added, edited, or deleted and Field-to-Finish rebuilds, `F2F_AUTO_LEGEND` updates automatically in place without moving or rescaling placed inserts.
- **Active space placement:** places in **Paper Space** (sheet inches, scale `1.0`) when on a Layout tab, or in **Model Space** (scaled by the drawing's plotted scale) when on Model.
- **Layout options:** editable title (default `LEGEND`), `1`–`4` columns, sort **By Category** or **Alphabetical**, category header toggle, and optional toggles for non-code items (**Surface Contours**, **Utility Pipes**, **Property / Boundary Lines**).

## Syntax
- `LEGEND` — opens the **Automatic Drawing Legend** dialog with a live preview of detected entries.
- `LEGEND PLACE[, x, y]` or `LEGEND x, y` — places the legend block in the active space (default placement if coordinates are omitted).
- `LEGEND UPDATE` — refreshes all placed legend blocks immediately.
- `LEGEND COLS <1-4>` — sets the number of legend columns and refreshes placed legends.
- `LEGEND SORT CATEGORY|ALPHA` — changes row ordering and refreshes placed legends.
- `LEGEND TITLE <text>` — sets the legend title and refreshes placed legends.
