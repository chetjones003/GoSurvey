# POINTCLOUDFACE

**Command:** `POINTCLOUDFACE` — alias: `PCFACE`
**Category overview:** [[Point Clouds]]

Click a flat face in a scan, such as a wall, a slab, a pad or a plate, to outline it. Click the one beside it for the line
where they meet.

**Ribbon:** Point Cloud tab > Steel, Tanks & Edges > **Flat Face**.

1. Click the face. Its outline is shown over the scan.
2. **Place**, or **Enter**.
3. Click a face next to it. The line where the two meet comes with it.

| Setting | What it does |
|---|---|
| **Square up, within** | Off: drawn exactly as scanned. On: a face this close to level, plumb or 45 degrees is made exactly that, and so are its corners near 45 or 90 degrees |
| **Draw its outline** | A closed 3D polyline round the face. Turn it off to get only the lines where faces meet |
| **Draw where it meets the faces before** | A line along each face you placed since the command began, where the two really come together |

While the command runs, `SQUARE`, `SCANNED`, `TOLERANCE 2`, `OUTLINE OFF` and `MEET OFF` do the same.

## The report

| Row | What it tells |
|---|---|
| **Off the scan** | How far the scan points are from the plane, on average and at worst |
| **Level**, **Plumb**, **At 45 degrees**, **Kept sloping** | How the face lies, and by how much it misses |
| **Corners** | How many are within the tolerance of 45 or 90 degrees, and the worst of them |
| **Outline** | Its length, and how close the scan's points are. The edges cannot be surer than that |
| **Outline moved** | The most a corner moved to square it up |
| **Cut off** | The face goes on, but more than 150 feet from the click is not looked at. Click again farther on |
| **Not drawn** | Openings and shadows inside the outline |
| **Meets** | How many of the faces before it meets, and along what length |

## Good to know

- The face ends where the scan does, or 150 feet from the click. Something that hides its edge is cut out of it.
- The outline leaves out notches and spurs narrower than the scan can show, and has up to about 40 sides on a small face.
- Round shells are refused: use [[Commands/pointcloudtank]] or [[Commands/pointcloudpipe]].
- Two faces meet when both come within about 3 inches of the line, so a fillet or caulk between them does no harm. A
  wall with a doorway gets a line on each side of it.
- A face that was erased or changed is not met any more. An undo ends the command, and with it the faces before.
- Each **Place** is one undo step. With the outline off, a face that meets none is only kept for the next one. The drawing has to be in feet.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudedge]]
- [[Commands/pointcloudsteel]]
- [[Command Reference]]
