# POINTCLOUDGRID

**Command:** `POINTCLOUDGRID` — alias: `PCGRID`
**Category overview:** [[Point Clouds]]

Makes a numbered survey point at every crossing of a grid laid over a scan.

**Ribbon:** Point Cloud tab > Ground & Surface > **Point Grid**.
**Command line:** `POINTCLOUDGRID <spacing> [GROUND|ALL] [<code>]`

Each survey point is a point of the scan: the one nearest the crossing in plan. It is not moved onto the
crossing, and its elevation is not averaged. The command line tells how far off the crossings the points are.
Grid lines are at whole multiples of the spacing. Where the scan has no point within half a spacing of a
crossing, none is made.

**Ground only** uses points of class 2: see [[Commands/pointcloudground]]. It is the default when the scan has
any.

One run makes 20,000 points at most. Use a larger spacing, or clip the scan first. All of them are one undo
step.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudpoint]]
- [[Survey Points]]
- [[Command Reference]]
