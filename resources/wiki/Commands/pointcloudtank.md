# POINTCLOUDTANK

**Command:** `POINTCLOUDTANK` — alias: `PCTANK`
**Category overview:** [[Point Clouds]]

Click the shell of a scanned tank or vessel. GoSurvey measures its diameter, height, lean and roundness, finds its ends,
draws it as a solid, and lists its volume by height.

**Ribbon:** Point Cloud tab > Steel, Tanks & Edges > **Tank**.

1. Click a clear part of the shell. The tank is outlined over the scan.
2. Check the report and the ends.
3. **Copy Table** puts the volumes on the clipboard, to paste into a spreadsheet.
4. **Place**, or **Enter**. Click the next one, or **Done**.

| Setting | What it does |
|---|---|
| **Square up, within** | Off: drawn exactly as scanned, with its lean and its own radius at every height. On: made plumb or level when it is this close, with one diameter to a whole inch |
| **Ends** | **Auto**: as scanned, and flat where an end was not seen. **Flat**, **Cone**, **2:1** (dished, half as deep as the radius) and **Hemi** (half a ball) are for an end the scanner could not see. A tank that stands gets it on top, a vessel that lies at both ends. A cone that was not scanned rises 3/4 inch a foot |
| **Volume every** | The step of the volume table, in feet. Any step from 0.1 to 50 can be typed |

While the command runs, `SQUARE`, `SCANNED`, `TOLERANCE 2`, `HEADS CONE`, `HEADS AUTO` and `INTERVAL 0.5` do the same.

## The report

| Row | What it tells |
|---|---|
| **Off the scan** | How far the scan points are from the shell as it will be drawn, on average and at worst |
| **Diameter** | Measured, the middle one of the whole shell, and what is drawn when squared up |
| **Shell height**, **Shell length** | Without the ends |
| **Plumb**, **Level**, **Kept sloping** | How the axis lies, in degrees |
| **Lean** | How far the top is from above the bottom, and which way |
| **Out of round** | The difference between the least and the greatest radius where it is worst, and where that is |
| **Seen** | How much of the way round was scanned |
| **Top**, **Bottom** or **One end**, **Other end** | Its shape and depth, and whether it was seen |
| **Volume** | Full, in cubic feet and US gallons |

The table has the height above the lowest point, the elevation, and the volume below it.

> **Volumes are of the outside.** The scan sees the outside of the steel or the insulation. The wall, and whatever is in
> the tank, is not taken off. This is not a strapping table for custody transfer.

## Good to know

- About a sixth of the way round must have been scanned. The more, the surer the roundness and the diameter.
- Shells from about 1.4 to 400 feet across. Smaller ones are pipe: use [[Commands/pointcloudpipe]].
- Gaps of up to 4 feet, behind platforms and pipes, are bridged.
- Out of round is only measured on the part that was seen.
- Nozzles are placed by [[Commands/pointcloudflange]].
- Each **Place** is one undo step. The drawing has to be in feet.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudflange]]
- [[Commands/pointcloudpipe]]
- [[Command Reference]]
