# SURFLABEL

**Command:** `SURFLABEL`
**Category overview:** [[Point Groups and Surfaces]]

Places linked labels on a surface.

| Usage | Label |
|---|---|
| `SURFLABEL <surface>, SPOT, x, y` | Spot elevation |
| `SURFLABEL <surface>, SLOPE, x1, y1, x2, y2` | Slope between two points |
| `SURFLABEL <surface>, CONTOUR, elevation, x, y` | One contour label |
| `SURFLABEL <surface>, CONTOUR, elevation, GUIDE, x1, y1, …` | Repeated labels where a guide crosses the contour |
| `SURFLABEL <surface>, WATERSHED` | Watershed basins |
| `SURFLABEL <surface>, AUTO` | Enable automatic spot elevations with the saved settings |
| `SURFLABEL <surface>, AUTO, relief, slope-change, spacing, HIGH+LOW+BREAK` | Set thresholds and choose label types |
| `SURFLABEL <surface>, AUTO, OFF` | Remove automatic spots from this surface |

Automatic spots refresh with the surface. Highs and lows are TIN vertices strictly above or below their
direct neighbors. Relief is the smallest elevation difference to those neighbors. Grade breaks are interior
vertices of the surface's breaklines and feature lines where the incoming and outgoing slopes change.
The slope-change threshold is in percentage points. Relief and minimum plan spacing use drawing units.
The defaults are 0.5 units of relief, 2 percentage points of slope change, and 10 units of spacing, with all
three types enabled when first turned on. Highs and lows with greater relief take priority, followed by
grade breaks. A visible survey shot label showing the same elevation at the same location takes precedence.

`SURFLABEL <surface>, SPOT` with no coordinates, or **Add Labels** on the surface's ribbon tab, asks you to click
each place. Enter finishes.

The surface needs a built TIN; points must lie on it.

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]
