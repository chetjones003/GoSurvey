# ADDLINELABELS

**Command:** `ADDLINELABELS` — aliases `LINELABEL`, `ADDLINELABEL`
**Ribbon:** Annotate → Labels & Tables → Add Labels (also Survey → Labels & Tables → Add Labels)
**Category overview:** [[Annotation]]

Label lines and straight polyline segments with their bearing, distance, grade or slope, as Civil 3D's
**Add Labels ▸ Line and Curve ▸ Single Segment** does. A label stays attached to its line: move,
stretch or grip-edit the line and the label moves and updates with it. Erase the line and its labels
go too.

## In the editor: the Add Labels window

**Add Labels** opens a window that stays open while you work:

- **Feature** — **Line and Curve**. The other features Civil 3D lists (Note, Alignment, Parcel,
  Profile View, Section View, Surface, Pipe Network, Pressure Pipe Network, Intersection, Survey
  Figure, Catchment) are shown but not available yet.
- **Label type** — **Single Segment**.
- **Line label style** — one of the twelve styles below.
- **Marker style** and **Reference text object prompt method** are shown as Civil 3D shows them and
  are fixed at `<none>` and **Command Line**.

Press **Add**, then click each line or polyline segment to label. A style chosen in the window applies
to the next click. Clicking an existing label labels its line again. **Close** ends the picking it
started; **Enter** or **ESC** also end the command. **Help** opens this page.

## Typed

```
ADDLINELABELS [<style>]
```

`<style>` is a style name such as `Bearing over Distance` (case and spaces ignored) or its number
1–12. Without it, the last style used is kept (**Bearing over Distance** at first). While picking,
type another style name to switch.

## Line label styles

| # | Style | Shows |
|---|---|---|
| 1 | Bearing and Distance | The quadrant bearing and the distance on one line |
| 2 | Bearing Only | The quadrant bearing |
| 3 | Bearing over Distance | The bearing above the line, the distance below |
| 4 | Distance Only | The horizontal length |
| 5 | Geodetic Azimuth over Distance | The azimuth from true north, over the distance |
| 6 | Geodetic Bearing over Distance | The bearing from true north, over the distance |
| 7 | Grade Only | Rise over run as a percent, `7.07%` (signed in the line's direction) |
| 8 | Grade over Distance | The grade over the distance |
| 9 | Grid Azimuth over Distance | The azimuth from grid north, over the distance |
| 10 | Grid Bearing over Distance | The bearing from grid north, over the distance |
| 11 | Slope Only | Run to rise, `14.14:1` (`Flat` for a level line) |
| 12 | Slope over Distance | The slope over the distance |

- The distance is the segment's horizontal length at the drawing's linear precision, with `'` in a
  feet drawing and ` m` in a meters drawing.
- Bearings and azimuths use the angle precision from the drawing's units settings.
- **Grid** directions are measured from grid north of the drawing's coordinate zone. **Geodetic**
  directions are measured from true north at the segment's midpoint. A drawing with no coordinate
  zone has neither, so those styles show the drawing's own directions.
- The label is placed at the picked point along the segment, oriented along the line and turned so it
  never reads upside down. Two-line styles straddle the line; one-line styles sit just above it.

## Limits

- Arc segments of a polyline are refused: curve labels are not available yet.
- A label moved along its line keeps its new place there. Moved off the line, it returns to the line
  at the nearest point. Typed edits to its text are replaced by the measured values.
- Adding or removing polyline vertices keeps a label on the segment it sits on.
- Labels are saved with the drawing. In a DWG they are written as MTEXT, which other programs show
  as plain text. Civil 3D's own line labels (`AECC_GENERAL_SEGMENT_LABEL`) are not read from DWG files
  yet.

## Related

- [[Annotation]]
- [[Point-Groups-and-Surfaces]] (surface labels)
- [[Command Reference]]
