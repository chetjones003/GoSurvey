# ZOOM

**Command:** `ZOOM` — aliases: `Z`
**Category overview:** [[Views and Navigation]]

Zoom the view using AutoCAD-style options, direct window corners, or a scale factor.

```
ZOOM: Specify corner of window or scale factor (nX) [All/Center/Extents/Object/Previous/Scale/Window] <Extents> | ESC cancel
```

## Options

| Option | Shortcut | Effect |
|---|---|---|
| **All** | `A` | Frame all visible drawing content (including distant outliers) and drawing limits |
| **Center** | `C` | Center the view on a picked or typed point with an optional magnification (`nX`) or height |
| **Extents** | `E` | Fit visible drawing content in view (default on blank Enter; same as `ZOOMEXTENTS` / `ZE`) |
| **Object** | `O` | Zoom to the currently selected objects (or prompt to select objects first) |
| **Previous** | `P` | Step back through the last 10 views for the active space or layout viewport |
| **Scale** | `S` | Scale the current view by `nX` (e.g. `2X`, `0.5X`), or set a layout viewport scale with `nXP` (e.g. `1/50XP`) |
| **Window** | `W` | Zoom to a rectangle defined by two clicks or typed coordinates (same as `ZOOMWINDOW` / `ZW`) |

You can also click two corners directly in the viewport at the `ZOOM` prompt to zoom to a window, or pass an option on one line (for example `ZOOM E`, `Z P`, `Z 2X`, `ZOOM 1/50XP`).

See [[Views and Navigation]] for related tools and workflows.

---

## Related

- [[Commands/zoomextents]]
- [[Commands/zoomwindow]]
- [[Views and Navigation]]
- [[Command Reference]]
