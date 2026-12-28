# POINTCLOUDSLICE

**Command:** `POINTCLOUDSLICE` — alias: `PCSLICE`
**Category overview:** [[Point Clouds]]

Shows only a thin slice of the scans, to trace walls, columns, pipes and sections on.

**Ribbon:** Point Cloud tab > Pipe & Slice > **Slice**.
**Command line:** `POINTCLOUDSLICE [LEVEL|VERTICAL|UCS|MOVE <distance>|THICKNESS <thickness>|OFF]`

| Button | What it does |
|---|---|
| **Level** | Click the scan at the height you want, or type an elevation |
| **Vertical** | Pick two points; the slice stands on the line between them |
| **Current UCS** | Slices along the XY plane of the UCS in use |

The view turns to look straight at the slice, and the UCS moves onto it, so what you draw lies on the slice. Snapped to a
scan point, it takes that point's own place within the slice. Drag the
slider, press the arrows or type a number to move the slice through the scan. Set its **Thickness** to see more or less.

**Close** shows the whole scan again and puts back the UCS you had, unless you changed it meanwhile.

A slice is only a way of looking. It is not saved, nor is its UCS, and it is not an undo step. Only the slice is snapped to and clicked, but
surfaces, survey point grids, pipes and exports still use the whole scan. To leave points out of those, use
[[Commands/pointcloudclip]].

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudclip]]
- [[Commands/polyline]]
- [[Command Reference]]
