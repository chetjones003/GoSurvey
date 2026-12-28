# POINTCLOUDEDGE

**Command:** `POINTCLOUDEDGE` — alias: `PCEDGE`
**Category overview:** [[Point Clouds]]

Click a curb, a pavement edge or a break in the ground. GoSurvey follows it both ways, round bends and corners, and draws
it as 3D polylines.

**Ribbon:** Point Cloud tab > Steel, Tanks & Edges > **Curb & Edge**.

1. Click the face of the curb, or its top close to the edge. The lines are shown over the scan.
2. Check the report.
3. **Place**, or **Enter**. Click the next one, or **Done**.

| Setting | What it does |
|---|---|
| **Straighten, within** | Off: drawn with every bend that was scanned. On: drawn with as few straights as stay this close to the scan, in feet |
| **Lines** | **Top** of the curb's face, **Bottom**, which is the flow line, or **Both** |

While the command runs, `SQUARE` (straighten), `SCANNED`, `TOLERANCE 0.1`, `LINES TOP`, `LINES BOTTOM` and `LINES BOTH` do
the same.

## The report

| Row | What it tells |
|---|---|
| **Off the scan** | How far the places measured along the edge are from the lines as drawn |
| **Height** | Of the step: the usual one, the least and the greatest |
| **Grade** | From one end to the other |
| **Drawn** | How many polylines and points |

## Good to know

- A step has to be about 0.06 feet high. Without one, a change of slope of about 4 degrees is followed, with one line.
- Pavement that is flush with the gravel or grass beside it has neither, and is not found. Draw that by the color of the points,
  with the Point cloud snap on.
- Gaps of up to 3 feet, behind a parked car or a post, are bridged. A driveway cut ends the curb: click the other side.
- An edge that comes round to where it began, such as an island, is closed.
- Run [[Commands/pointcloudground]] first and show only the ground if grass or cars get in the way.
- Make the lines breaklines of a surface with [[Commands/designatebreakline]].
- Each **Place** is one undo step. The drawing has to be in feet.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudface]]
- [[Commands/pointcloudground]]
- [[Command Reference]]
