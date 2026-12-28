# Transparent Commands

Transparent commands let you compute a **point, bearing, angle, station/offset, or calculated value** *inside* another running command — such as `LINE`, `POLYLINE`, `CIRCLE`, `ARC`, `MOVE`, or `COPY` — without cancelling the parent command.

All transparent commands start with a leading apostrophe (**`'`**, e.g. `'BD`, `'AD`, `'SO`, `'PN`, `'CAL`).

---

## How to Use Transparent Commands

1. Start any command that asks for a point or numeric value (for example `L` for `LINE` or `PL` for `POLYLINE`).
2. Press **`'`** (apostrophe) at any point or value prompt:
   - The **Transparent Command Quick-Picker** pops up automatically with fuzzy filtering — keep typing (e.g. `bd`, `ad`, `cal`) and press **`Enter`** or **`Tab`**, or click an item.
3. The command bar shows a nested amber breadcrumb pill — for example:
   `POLYLINE › 'BD Bearing & Distance`
4. Live surveyor **canvas overlays** (compass rose, backsight protractor arc, station/offset rail, point-chain ghost, and closure HUD) guide each pick in the viewport.
5. **Two-stage `Esc`**:
   - First `Esc` exits **only** the transparent command and returns cleanly to the parent command (`LINE`, `POLYLINE`, etc.).
   - Second `Esc` cancels the parent command.

---

## Quick Reference — All Transparent Commands

### Direction & Distance
| Command | Name | What it does |
|---|---|---|
| `'BD` | Bearing & Distance | Quadrant (`1`=NE, `2`=SE, `3`=SW, `4`=NW) + bearing + distance, or one-shot `N45-30-15E 125.5` / `1 45.3015 125.5` |
| `'AD` | Angle & Distance | Pick backsight (or use last segment), turn horizontal angle right (AR), enter distance |
| `'SS` | Side Shot | Same as `'AD` without advancing the occupied station — ideal for radial shots from one setup |
| `'ZD` | Azimuth & Distance | Azimuth clockwise from North (`0°`–`360°`) + distance |
| `'DD` | Deflection & Distance | Deflection angle left (`-`) or right (`+`) from the last segment + distance |

### Coordinates & Elevation
| Command | Name | What it does |
|---|---|---|
| `'NE` | Northing / Easting | Enter `Northing, Easting` (surveyor N,E order) |
| `'GN` | Grid Northing / Easting | Grid coordinates with active drawing Combined Scale Factor (CSF) |
| `'LL` | Latitude / Longitude | Geographic coordinates (when a coordinate system / zone is configured). `39.7555 -105.2211` or `39.7555N 105.2211W` |
| `'SE` | Station & Elevation | Set Z elevation from a station/elevation pair |
| `'GR` | Grade & Distance | Enter grade `%` (or `H:V` slope) and horizontal distance to compute the next 3D point |

### Survey Points & Alignments
| Command | Name | What it does |
|---|---|---|
| `'PN` | Point Number / Range | Connect survey points by number or range, e.g. `101`, `101-105`, or `101,103,108-112` |
| `'PA` | Point Name | Reference a survey point by description / name |
| `'PO` | Point Object | Click any survey point object in the drawing to use its exact coordinates |
| `'SO` | Station & Offset | Pick an alignment (or polyline), then enter `Station` and `Offset` (`-` left, `+` right) |

### COGO Intersections & Matching
| Command | Name | What it does |
|---|---|---|
| `'BI` | Bearing-Bearing Intersection | Intersect two rays defined by base points and bearings/azimuths |
| `'DI` | Distance-Distance Intersection | Intersect two circles (two distances from two known points) and pick the desired solution side |
| `'BDX` | Bearing-Distance Intersection | Intersect a bearing ray from Point 1 with a distance arc from Point 2 |
| `'ML` | Match Length | Pick an existing line/segment in the drawing to reuse its length |
| `'MR` | Match Radius | Pick an existing circle/arc in the drawing to reuse its radius |

### Inline Expression Calculator
| Command | Name | What it does |
|---|---|---|
| `'CAL` | Inline Calculator | Evaluate math, trig, 3D vectors, and 3-letter OSNAP placeholders inline and feed the result to the active command |

---

## DMS & Angle Input Formats

GoSurvey accepts all standard surveying angle formats anywhere an angle or bearing is requested:

| Format | Example | Meaning |
|---|---|---|
| Standard DMS | `45d30'30"` | 45° 30′ 30″ |
| Dash DMS | `45-30-30` or `45-30` | 45° 30′ 30″ (or 45° 30′ 00″) |
| Quadrant Bearing | `N45-30-15E` or `S12d05'40"W` | Quadrant bearing directly |
| Decimal Degrees | `45.508333` | 45.508333° |
| Packed DD.MMSS | `45.3030` | 45° 30′ 30″ when **"Always enter DMS (DD.MMSS)"** is enabled in `UNITS` / Settings → Display |

> **Tip:** Open **`UNITS`** (Drawing Settings) or **Settings → Display** and check **Always enter DMS (DD.MMSS: 45.3030 = 45°30'30")** if you prefer fast numeric-keypad entry like `45.3030` everywhere.

---

## Inline `'CAL` Calculator

`'CAL` parses full scalar, trigonometric, and 3D vector expressions — including **3-letter OSNAP placeholders** that prompt you in the viewport one by one with the matching one-shot object snap armed automatically.

### Supported OSNAP Tokens
`end` (Endpoint) · `mid` (Midpoint) · `cen` (Center) · `int` (Intersection) · `per` (Perpendicular) · `qua` (Quadrant) · `srv` (Survey Point) · `nea` (Nearest) · `nod` (Node) · `geo` (Geometric Center) · `app` (Apparent Intersection) · `srf` (Surface) · `sta` (Station) · `cur` (Any Point)

### Supported Functions & Vectors
- **Feet and inches, and angles, inside an expression**: `(2'6" + 4) / 2`, `100*sin(45d30'30")`
- **Elevation**: a snapped point keeps its own elevation, so `end + [0, 0, 4]` is four feet above that corner
- **3D vectors**: `[dx, dy, dz]` or `[dx, dy]` (e.g. `[0, 1, 0]`, `end + [10, 0, 0]`)
- **Trig (degrees)**: `sin(x)`, `cos(x)`, `tan(x)`, `asin(x)`, `acos(x)`, `atan(x)`, `atan2(y, x)`
- **Math**: `sqrt(x)`, `sqr(x)`, `abs(x)`, `ln(x)`, `log(x)`, `exp(x)`, `round(x)`, `floor(x)`, `ceil(x)`, `dms(DD.MMSS)`, `pi`, `e`
- **Geometry**: `dist(p1, p2)` (3D distance), `hdist(p1, p2)` (2D horizontal distance), `ang(p1, p2)` (azimuth), `mid(p1, p2)` (midpoint), `pld(p1, p2, d)` (point at distance `d` along line), `plt(p1, p2, t)` (point at fraction `t`), `len(v)`, `unit(v)`, `dot(a, b)`, `cross(a, b)`

---

## Step-by-Step Usage Examples

### Example 1 — Deed / Boundary Traverse with `'BD`
1. Type `PL` (`POLYLINE`) and click your Point of Beginning (POB).
2. Type `'BD` and press `Enter`.
3. Type **`N45-30-15E 125.5`** and press `Enter` (one-shot bearing + distance) — or enter Quadrant `1`, Bearing `45-30-15`, Distance `125.5`.
4. Continue entering calls (`S44-29-45E 200`, `S45-30-15W 125.5`, `N44-29-45W 200`). Watch the live **compass rose** and **closure HUD** update in real time.
5. Press `Esc` once to exit `'BD`, then `C` to close the polyline.

### Example 2 — Turned Angles from a Total Station with `'AD`
1. Start `POLYLINE` and pick your occupied station (OCC).
2. Type `'AD` and press `Enter`.
3. Pick your backsight (BS) point — a live **protractor arc** appears from the backsight ray.
4. Type **`90-15-30`** (or `90.1530` with DD.MMSS enabled) for the angle right, then **`142.85`** for the distance.
5. Each subsequent leg automatically uses the previous line as its backsight.

### Example 3 — Center a Circle at the Centroid of Three Circles with `'CAL`
1. Type `C` (`CIRCLE`).
2. At `Pick or type center:`, type **`'cal (cen + cen + cen) / 3`** and press `Enter`.
3. GoSurvey prompts you for **CENTER (1 of 3)**, **CENTER (2 of 3)**, and **CENTER (3 of 3)** with CENTER OSNAP armed automatically.
4. After clicking the 3rd circle, the centroid is fed directly into `CIRCLE` as the center — now enter the radius.

### Example 4 — Combine Multiple Snaps + Vector Offset with `'CAL`
1. Start `LINE` or `MOVE`.
2. At the point prompt, type **`'cal end + cen + int + [0, 1, 0]`** and press `Enter`.
3. Click the requested Endpoint, Center, and Intersection in the drawing.
4. GoSurvey sums the three snapped points, adds `[0, 1, 0]` (`+1` to Northing/Y), and feeds the final point to the active command.

### Example 5 — Connect a Range of Survey Points with `'PN`
1. Type `PL` (`POLYLINE`).
2. Type `'PN` and press `Enter`.
3. Type **`101-105`** (or **`101,103,105`**) and press `Enter`.
4. GoSurvey previews the point chain on the canvas and draws the polyline through points 101 → 102 → 103 → 104 → 105.

### Example 6 — Plot Road Offset Points with `'SO`
1. Start `POLYLINE` or `POINT`.
2. Type `'SO` and press `Enter`.
3. Click an alignment in the drawing.
4. Enter Station **`12+50`** (or `1250`) and Offset **`-12`** (12 ft left of centerline) or **`+24`** (24 ft right).

---

## Related

[[Surveyor Calculator]] · [[Coordinate Input]] · [[Object Snaps]] · [[Command Line]] · [[Keyboard Shortcuts]]
