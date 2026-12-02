# HATCH


![HATCH command overview](wiki-img:commands/hatch.png)
**Command:** `HATCH` — aliases: `H`, `BHATCH`
**Category overview:** [[Drawing Tools]]

**Ribbon:** Draw → Hatch **Command:** `HATCH`, `H`, `BHATCH`

Fills a closed area.

```
HATCH — pick an internal point inside a closed area (Esc to cancel).
```

**Pick a point inside the area you want filled.** GoSurvey traces the boundary from the
surrounding geometry and creates a filled region. As you move the cursor, the area under it and its
pattern are previewed, so you see what a click will fill. Object snaps are off during the pick: it
chooses an area, not a point. **Enter** or **Esc** ends the command without hatching.

Closed shapes inside the area (islands) are left open. Click inside an island to hatch it instead.

The boundary can be drawn the way real linework usually is: lines that cross each other, end partway
along another line, or overshoot a corner all still close an area, and short spurs and tick marks
are ignored. Polyline arcs, splines and elliptical arcs are followed along the curve, and the
linework inside blocks counts as a boundary too. Objects you cannot see — on an off or frozen layer,
or hidden by isolation — do not bound a hatch. Boundary geometry must lie at the current hatch elevation.

### The Hatch ribbon section

While HATCH is running, a contextual **Hatch** section appears on the ribbon carrying the creation
defaults:

| Control | What it sets |
|---|---|
| **Pattern** | The hatch pattern, chosen from thumbnails. 83 patterns from the bundled `acadiso.pat` library — `SOLID`, the `ANSI31`–`ANSI38` family, `AR-*` architectural patterns, `EARTH`, `GRAVEL`, `NET`, and the rest |
| **Colour** | The fill colour; the button shows a swatch and hex code of the current colour |
| **Transparency** | Slider plus an exact value box, 0–100%. Solid fills blend with whatever is behind them |
| **Layer** | Layer for the new hatch |
| **Angle** | Pattern rotation in degrees: slider (0–359°) plus an exact value box (−360 to 360) |
| **Scale** | Pattern spacing multiplier: logarithmic slider (0.01–100) plus an exact value box for any scale |

### Editing hatches after the fact

Select one or more hatches and the same ribbon section returns, titled **Hatch (selected)**. Now
the controls edit the selected objects **live**, and each change is a single undo step — a slider drag applies once, when released (`Undo: Edit
hatch`).

### Hatches in 3D

A hatch lies in a plane. HATCH makes it in plan; `3DROTATE`, or ROTATE about a tilted UCS axis,
stands it up, and its pattern is then drawn in its new plane, as AutoCAD draws it. The pattern
angle is measured in that plane the way AutoCAD measures it, so a hatch turned out of plan and
back reads its original angle again. MIRROR keeps the pattern angle (AutoCAD's `MIRRHATCH 0`).
A hatch pasted onto a sheet lies flat on the sheet.

Solid fills on a sheet use the hatch's colour and transparency in the layout and in PDF plots.
Properties set to **ByLayer** use the hatch layer's values.

### Common problems

| Problem | Cause | Fix |
|---|---|---|
| Nothing fills | The area is not actually closed — a gap between segments (lines that cross or overlap are fine; a gap is not) | Zoom in and check the corners; `JOIN` the chain or redraw with `POLYLINE` / `RECT` |
| The pattern looks solid or invisible | The pattern scale is far too small or too large for the drawing | Adjust **Scale** in the Hatch ribbon section |

---

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]
