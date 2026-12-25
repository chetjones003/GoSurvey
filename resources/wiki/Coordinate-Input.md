# Coordinate Input

Everything you can type when GoSurvey asks for a point, a distance, or an angle.

---

## The coordinate frame

| Axis | Survey meaning |
|---|---|
| **X** | **Easting** |
| **Y** | **Northing** |
| **Z** | **Elevation** |

Coordinates you type and coordinates you read are **world** coordinates — the state-plane or
project values, not any internal frame. The status-bar readout, dynamic input, Properties, the
Viewpoints table, and every report all show world values.

Large state-plane coordinates are handled at full precision. GoSurvey sets an internal local origin
automatically when a drawing first sees big numbers, and does the subtraction in double precision
before storing, so an imported CSV point lands exactly on the matching DXF geometry.

Points, distances and angles keep about 15 significant digits through every command, so two points on
the same easting read exactly 0° or 180°.

---

## Point entry

At any prompt that asks for a point:

| Form | Meaning | Example |
|---|---|---|
| **A click** | The cursor position, snapped if a snap fires | — |
| `X,Y` | Absolute world coordinates | `1543268.25,483112.90` |
| `X Y` | Same, space separated | `1543268.25 483112.90` |
| `@dx,dy` | **Relative** to the previous point, at its elevation in LINE and POLYLINE | `@100,0` |
| `@dx dy` | Same, space separated | `@100 0` |

### Distance and measurement formats

Anywhere a command asks for a distance, offset, radius, height, elevation, or comma-separated
coordinate, you can type plain decimals, fractions, or feet-and-inches:

| Form | Example | Value (in a Feet drawing) |
|---|---|---|
| Decimal | `5.5` | `5.5` ft |
| Fraction / mixed number | `3/4`, `8 1/2`, `8-1/2` | `0.75`, `8.5` (drawing units) |
| Feet and inches | `5'8"`, `5' 8"`, `5'-8"`, `5'8` | `5.6667` ft (`68` in when `INSUNITS` is Inches) |
| Fractional inches | `5' 8 1/2"`, `5'-8-1/2"`, `8 1/2"` | `5.7083` ft, `0.7083` ft |
| Explicit unit suffix | `250 ft`, `6 in`, `5.5'` | Converted to the drawing's `INSUNITS` |

Explicit feet/inches convert automatically into the drawing's active `INSUNITS` (Feet, Inches,
Meters, or Millimeters); plain decimals and unitless fractions are always in drawing units.

Relative entry is only accepted where a previous point exists to measure from — the second point of
a LINE segment, the destination of a MOVE, the second extension line of a dimension. At a first
point there is no anchor, so `@` is refused.

> **Polar coordinate entry (`@100<45`) is not supported.** To go a distance along a bearing, use
> the **bearing lock** described below.

### Z and elevation

Point prompts take X and Y. The **Z of new geometry** comes from the current work plane, set with
`ELEV` and shown on the status bar as `UCS: World` or `UCS: Elev <z>`. See [[Drafting Aids]].

You can also type `X,Y,Z`. A typed Z is the **elevation itself**: `ELEV` is only the default for a
point typed without one. At `ELEV 10`, `LINE` from `0,0,5` starts at elevation 5, and from `0,0`
it starts at 10. This holds for every command, and for a UCS that is only moved or turned in plan.
The status-bar coordinates, the dynamic-input boxes and `ID` show Z the same way, so a number you
read off the screen can be typed back to reach the same point.

Under a **tilted** UCS all three numbers are UCS coordinates: Z is the distance along the UCS Z
axis. That includes the 3D commands — `BOX`, `CYLINDER`, `CONE`, `SPHERE`, `TORUS`, `WEDGE`,
`PYRAMID`, `POLYSOLID`, `SLICE`, `SECTION`, `SECTIONPLANE`, `PIPERUN`, `PIPEFIT` and `PIPESPLIT`.
With `UCS X -90` (UCS Z points along world +Y), `CYLINDER 0,0,-2 4 10` puts the base at world
`(0, -2, 0)` and runs the cylinder along world +Y. `3DPOLY` and `FEATURELINE` are the exceptions:
they always read Z as an elevation.

---

## Angle and bearing entry

**North is 0°. Angles increase clockwise.**

| Direction | Value |
|---|---|
| North | `0` |
| East | `90` |
| South | `180` |
| West | `270` |

This entry convention is fixed. How angles are **displayed** — decimal degrees, DMS, or surveyor's
bearings — is a separate setting in `UNITS`, and changing it does not change what you type.

### Accepted formats

| Form | Meaning |
|---|---|
| `132.5` | Decimal degrees |
| `132d30m00s` / `45d30'30"` | Degrees, minutes, seconds |
| `45-30-30` / `45-30` | Dash-separated degrees, minutes, seconds |
| `45.3030` | `DD.MMSS` dot notation when **Always enter DMS** is enabled in `UNITS` / Settings |
| `132d30m` | Degrees and minutes; seconds default to 0 |
| `132d` | Degrees only |
| `-45` | Negative, i.e. counter-clockwise |

Angles are used by LINE and POLYLINE bearing lock, `ROTATE`, `ALIGN`, and TEXT rotation.

---

## Bearing lock — distance and direction

The survey way to draw. Available in **LINE** and **POLYLINE** after the first point.

| Input | Effect |
|---|---|
| `A <bearing>` | Lock the direction. `A 132d15m30s` |
| `A` alone | Enter bearing-lock mode; type the bearing on the next line. Blank Enter cancels |
| `A <bearing> +90` | Bearing plus a turn on one line. `-45` works too |
| `A` again | Clears the lock |
| `2P` (or `AP`, `ANGLEPICK`) | Define the direction by picking two points |
| `+90` / `-45` after a `2P` pick | Adjust the picked direction, then lock |
| **Enter** after a `2P` pick | Lock the picked direction unchanged |
| A number, while locked | Distance along the locked ray. Negative runs backwards |

### Example — a traverse leg

```
LINE
1543268.25,483112.90
A 132d15m30s
248.55
```

### Example — turning off an existing line

```
LINE
(snap to the start point)
2P                     ← pick two points along the existing line
(click, click)
+90                    ← turn 90° right from that direction, and lock
150                    ← run 150 units
```

---

## Distance entry

A bare number is interpreted as a **distance** when the command knows a direction:

- **With a bearing locked** — distance along the locked ray. A negative value runs the other way.
- **With Ortho on and no lock** — distance along the horizontal or vertical **toward the cursor**.
- **With neither** — there is no direction, so a bare number does nothing useful. Lock a bearing or
  turn on Ortho.

Distances are in **model units**, whatever unit your drawing is in. GoSurvey does not convert
units; the `UNITS` insertion-units setting is a label only.

---

## Dynamic input

A quiet, see-through line beside the crosshair says what the step wants and holds the values you can type. The
command's name, options and key hints are on the command line; hide the command line (`Ctrl+9`) and the options
move to the crosshair. A value that follows the cursor reads quieter than one you typed, which is held and
underlined. The line is dark over a dark drawing background and light over a light one, whatever the theme.

While a command expects a **coordinate point**, two live fields follow the crosshair showing the
current **world** X and Y at the configured display precision.

| Key | Effect |
|---|---|
| **Type** | Locks the active field to what you type |
| **Tab** | Moves between the X and Y fields |
| **Enter** | Commits the point |
| **A click in the viewport** | Also commits the point |

The fields take your typing as soon as a point is asked for — from the drawing, from an empty
command line (where the cursor stays after you type the command), or from any panel you are not
typing into. **Space** still acts as Enter there.

At the opposite corner of `RECT` the two fields are **Length** and **Width** instead, and the preview
draws the size you type. Typing a comma switches them to **X** and **Y**. See [[Drawing Tools]].

Prompts that expect a bearing, angle, distance, option, or command name show a **single** field
instead of two.

---

## Display precision and format

Set in the **Drawing Units** dialog — type `UNITS`, `UN`, or `DDUNITS`.

![Drawing Units dialog](wiki-img:04-drawing-units.png)

*Note the **Sample Output** box at the bottom: it previews a coordinate and an angle in the formats
you have chosen, before you accept them.*

| Setting | Controls |
|---|---|
| **Length → Precision** | Decimal places for coordinates, distances, and lengths across the status bar, Properties, dynamic input, and reports |
| **Survey-point precision** | An independent decimal count for survey-point coordinates and labels (Settings → Drafting) |
| **Angle → Type** | Decimal Degrees · Deg/Min/Sec · Surveyor's Units |
| **Angle → Precision** | Decimals on the smallest unit shown |
| **Angle → Base (0°)** and **Clockwise** | The direction base and sense used for **display** |
| **Insertion scale** | Feet · Meters · Unitless. A **relabel only** — written to the DWG and DXF `$INSUNITS`; **coordinates are never scaled** |

Length **Type** is fixed at `Decimal` — GoSurvey works in decimal units, the survey and civil norm.
The other length formats are reserved.

The dialog shows a live **Sample Output** so you can see the effect before you accept it. Display
precision and angle format are saved as user preferences (`gosurvey-user.json`); plot scale and
insertion units are stored per drawing.

---

## Coordinate readout

The status bar shows `X … Y … Z …` for the crosshair, plus the current work plane:

- `UCS: World` — new geometry goes on the world XY plane (Z = 0).
- `UCS: Elev 125.400` — new geometry goes at that elevation.

`ID` reports the coordinates of a picked point into the command log. `INVERSE` reports ΔE, ΔN,
distance, and bearing between two picks. See [[Inquiry Commands]].

---

## Transparent commands (`'BD`, `'AD`, `'SO`, `'PN`, …)

While any command (`LINE`, `PLINE`, `FEATURELINE`, `MOVE`, `COPY`, `CIRCLE`, `PIPERUN`, etc.) asks
for a **point** or **distance**, type a leading apostrophe `'` to open the **Transparent Command
Quick-Picker** or invoke a surveyor command directly without cancelling the active command.

- Press **`Esc` once** to exit only the transparent command and return to the parent command.
- Press **`Esc` twice** to cancel the parent command.

| Command | Name | Examples / Notes |
|---|---|---|
| `'BD` | Bearing & Distance | Quadrant `1`–`4` then bearing & distance, or one-shot `N67.0015E 179.25`. Options: `R` (Reverse +180°), `G` (Grid/Ground CSF), `D` (DD.MMSS / Decimal), `C` (Close to POB). |
| `'AD` | Angle & Distance | Turned horizontal angle Right (`R`) or Left (`L`) from a backsight, advancing along the traverse. |
| `'SS` | Side Shot | Fixed occupied point + backsight for rapid radial angle & distance shots. |
| `'ZD` | Azimuth & Distance | Azimuth clockwise from North + horizontal distance. |
| `'DD` | Deflection & Distance | Deflection Right (`+`) or Left (`-`) from the incoming segment tangent. |
| `'NE` | Northing / Easting | Survey order `N, E [, Z]`. |
| `'GN` | Grid Northing / Easting | Projected CRS Grid `N, E [, Z]` converted via the active drawing transform. |
| `'LL` | Latitude / Longitude | Geographic `Lat, Lon` (decimal or DMS) via the drawing's CRS. |
| `'SE` | Surface Elevation | Pick/type XY and sample Z live from a built TIN surface (+ optional `O` vertical offset). |
| `'GR` | Grade / Slope | Set next point Z by `%` grade (`2.5%`) or `H:V` slope (`-3:1`) from the previous vertex. |
| `'PN` | Point Number | Single (`104`), comma list (`104,108,112`), range (`101-106`), or code-filtered range (`101-150 EP`). |
| `'PA` | Point Name | Find COGO point by description / code prefix. |
| `'PO` | Point Object | Click any COGO point to feed its exact 3D N, E, Z. |
| `'SO` | Station & Offset | Pick an alignment once, then enter `12+50 -25` (`-` LT / `+` RT). Option `S` samples surface Z. |
| `'BI` / `'DI` / `'BDX` | COGO Intersections | Inline Bearing–Bearing, Distance–Distance, and Bearing–Distance intersections (`F` flips between 2 solutions). |
| `'CAL` | Inline Calculator | Evaluate math, trig (degrees), 3D vectors, and 3-letter OSNAP picks inline (e.g. `end + cen + int + [0, 1, 0]` or `dist(end, end)/2`). Press **`Ctrl+8`** (or `QUICKCALC` / `QC`) for the Surveyor GUI Calculator. |
| `'ML` / `'MR` | Match Length / Radius | Click an existing line/segment (`'ML`) or arc/circle (`'MR`) to inject its length or radius into a distance prompt. |

---

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| `@100,50` is refused | The prompt has no previous point to measure from | Use absolute `X,Y` for the first point |
| `@100<45` does nothing | Polar entry is not supported | Use `A 45` to lock the bearing, then `100` |
| The line went the wrong way | Bearings are clockwise from north, not counter-clockwise from east | `90` is east; `270` is west |
| Typed coordinates land in the wrong place | Typed values are always **world** coordinates | Check the status-bar readout; if the drawing was imported in local coordinates, use `ALIGN` |
| The readout shows too few decimals | Display precision | `UNITS` → **Length → Precision** |

---

## Related

[[Object Snaps]] · [[Drafting Aids]] · [[Drawing Tools]] · [[Inquiry Commands]] · [[Settings and Options]]
