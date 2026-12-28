# POINTCLOUDPIPE

**Command:** `POINTCLOUDPIPE` — alias: `PCPIPE`
**Category overview:** [[Point Clouds]]

Click a scanned pipe once. GoSurvey follows it both ways through its bends and draws it as a pipe run, with
its flanges.

**Ribbon:** Point Cloud tab > Pipe & Slice > **Pipe**.

1. Click the pipe. It is outlined over the scan, and the window shows what was found.
2. Check the report. Change the settings if you want; the outline follows.
3. **Place**, or **Enter**. Click the next pipe, or **Done**.

| Setting | What it does |
|---|---|
| **Square up, within** | Off: drawn exactly as scanned. On: straights this close to level or plumb, and bends this close to 45 or 90 degrees, are made exactly that. The bends become long-radius ones, and the pipe gets its standard diameter when it is within 8 percent of it or you choose the **Size** |
| **Add the flanges on it** | Puts a weld-neck flange where the scan has one. The pipe is cut there |
| **Size** | The standard size nearest to the measured diameter. Insulated pipe measures wide: choose what is inside |
| **Flange class** | 150 or 300, by how wide the flanges are |

While the command runs, `SQUARE`, `SCANNED`, `TOLERANCE 2`, `SIZE 4in`, `SIZE AUTO`, `CLASS 300`, `CLASS AUTO` and
`FLANGES OFF` do the same.

## The report

| Row | What it tells |
|---|---|
| **Off the scan** | How far the scan points are from the pipe as it will be drawn, on average and at worst |
| **Level**, **Plumb**, **At 45 degrees**, **45 and 90** | How many straights and bends are within the tolerance of that, and the worst of them |
| **Kept sloping**, **Kept as bent** | The ones too far off to square up, and by how much |
| **Bend radius** | Measured, the middle one where they differ, and what a long-radius elbow has |
| **Diameter** | Measured, and the standard one |
| **Left out** | Rings that fit no standard flange, such as clamps, and flanges of another class or without room |

The report is there whether you square up or not, so you can see what squaring up would change. Points farther from
the wall than about an eighth of the radius are taken for a support or a neighbour and are not counted.

## What you get

An ordinary pipe run: [[Commands/pipesplit]], [[Commands/pipejoin]] and [[Commands/pipeprop]] work on it. Its bends are bent
pipe, not elbow parts: with the measured radius, or a long radius when squared up. **Measured OD (in)** in Properties is its real diameter. Each
**Place** is one undo step.

## Good to know

- Pipe from 1/2 to 24 inches. About a third of the way round must have been scanned where you click.
- Gaps of up to 3 feet, at a hanger or in a shadow, are bridged.
- Branches are not found from the main pipe. Click each one.
- The drawing has to be in feet.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudflange]]
- [[Commands/piperun]]
- [[Commands/extractcenterline]]
- [[Command Reference]]
