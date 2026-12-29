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
| **Square up, within** | Off: drawn exactly as scanned. On: straights this close to level or plumb, and bends this close to 45 or 90 degrees, are made exactly that. The pipe gets its standard diameter when it is within 8 percent of it or you choose the **Size**, and those bends become long-radius butt-weld elbows |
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
| **Nearly straight** | Joints that turn by less than the tolerance. They are no bends |
| **Bend radius** | Measured, the middle one where they differ, and what a long-radius elbow has |
| **Elbows** | How many bends became elbows |
| **Left as bent pipe** | Bends near 45 or 90 degrees that did not, and why: an elbow would run into the next one, a flange or the end, both straights slope so the turn is not exact, or the pipe is not of standard diameter |
| **Closed up** | Elbows measured up to 0.04 ft too near or too far from the fitting they are welded to. The pipe beyond was moved along by that much |
| **Diameter** | Measured, and the standard one |
| **Left out** | Rings that fit no standard flange, such as clamps, and flanges of another class or without room |

The report is there whether you square up or not, so you can see what squaring up would change. Points farther from
the wall than about an eighth of the radius are taken for a support or a neighbour and are not counted.

## What you get

An ordinary pipe run: [[Commands/pipesplit]], [[Commands/pipejoin]] and [[Commands/pipeprop]] work on it. As scanned,
its bends are bent pipe with the measured radius. Squared up, its 45 and 90 degree bends
are elbows from the standard parts wherever they fit, and each length of pipe between fittings is a run of its own. **Measured OD (in)** in Properties is its real diameter. Each
**Place** is one undo step.

## Good to know

- Pipe from 1/2 to 24 inches. About a third of the way round must have been scanned where you click.
- Gaps of up to 3 feet, at a hanger or in a shadow, are bridged.
- Socket-weld and threaded elbows are not told apart from butt-weld ones. Replace them from [[Commands/pipefit]] if you need to.
- Something round but uneven, such as a ladder cage, is refused.
- Branches are not found from the main pipe. Click each one.
- The drawing has to be in feet.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudflange]]
- [[Commands/piperun]]
- [[Commands/extractcenterline]]
- [[Command Reference]]
