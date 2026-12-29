# POINTCLOUDCOMPARE

**Command:** `POINTCLOUDCOMPARE` — alias: `PCCOMPARE`
**Category overview:** [[Point Clouds]]

Compare a scan with the design. Each scan point is colored by how far it is from a surface, or from solids and pipes, and a
report tells how much of it is within tolerance.

**Ribbon:** Point Cloud tab > Compare & Clash > **Compare**.

1. Pick what to compare with: a surface, or **Solids and pipes**. Select some solids, pipes, blocks or meshes first to compare with
   only those.
2. Set the **Tolerance** and press **Compare**. The whole scan is read, in the background.
3. Read the colors and the report. **Highest** and **Lowest** go to the worst places. **Copy Report** puts the numbers on the
   clipboard, to paste into a spreadsheet.
4. **Close** gives the scan its colors back.

| Setting | What it does |
|---|---|
| **Compare with** | A surface: how far above or below it each point is, straight up and down. Solids and pipes: how far each point is outside or inside the nearest one |
| **Tolerance** | Points this close or closer are green. Change it at any time: the scan is not read again |
| **Compare within** | Points farther off than this are left grey and out of the numbers: trees over the ground, or a building beside the pipes |

## The colors

| Color | How far off |
|---|---|
| Red | More than 4 times the tolerance above or outside |
| Orange | 2 to 4 times |
| Yellow | 1 to 2 times |
| Green | Within the tolerance |
| Light blue | 1 to 2 times the tolerance below or inside |
| Blue | 2 to 4 times |
| Purple | More than 4 times |
| Grey | Not compared: too far off, or past the edge of the surface |

## The report

| Row | What it tells |
|---|---|
| **Points compared**, **Not compared** | All the percentages are of the points compared |
| **Within**, **More above**, **More below** | How many points, against the tolerance. For solids: outside and inside |
| **Average** | With above and below taken off each other: whether the whole scan is high or low |
| **Average off**, **Root mean square** | How far off the points are, whichever way. The root mean square counts large ones more |
| **95 percent within** | All but the worst 1 in 20 are this close |
| **Farthest above**, **Farthest below** | The two worst points, and where they are |

## By typing

`POINTCLOUDCOMPARE SURFACE Design Grade, TOLERANCE 0.05, WITHIN 1`, or `OBJECTS` in place of the surface. `TOLERANCE 0.02` alone
only colors again. A surface with a comma in its name needs quotes: `"SURFACE Pond,North"`. `HIGHEST`, `LOWEST` and `OFF` do what the buttons do.

## Good to know

- Hidden points are left out. Hide stray points and vegetation first ([[Commands/pointcloudstray]],
  [[Commands/pointcloudclasses]]), or they are counted.
- Points that thinning leaves out ([[Commands/pointcloudthin]]) are still counted: every point of the scan that is not clipped or hidden by
  class is read.
- Nothing in the drawing changes, and the comparison is not saved with it. There is nothing to undo.
- When the surface, the solids or the scan change, or more of the scan is clipped or hidden, the window says **Out of date**. The colors
  and numbers are still the old ones. Press **Compare** again.
- It stays with the drawing while you work in another tab, until you close it.
- A slope is measured straight up and down, so a steep bank looks farther off than it is across the slope.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudclash]]
- [[Commands/pointcloudsurface]]
- [[Command Reference]]
