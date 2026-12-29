# POINTCLOUDFIT

**Command:** `POINTCLOUDFIT` — alias: `PCFIT`
**Category overview:** [[Point Clouds]]

Move a scan onto control points, or onto another scan, by least squares. You see what is left over at every point before anything moves.

**Ribbon:** Point Cloud tab > Poles & Control > **Fit Scan**.

## Onto control

1. Select the scan to move, if more than one is shown.
2. Click a place on it that you know, such as a target or a corner. With the **Point cloud** snap on it is the point the snap shows.
3. Click where that place belongs: a survey point, or anything you can snap to. Or type a point number or X,Y,Z.
4. Do the same for more places, well apart. Three or more tell you how good the fit is.
5. Look at the list. Untick a pair to leave it out of the fit and only check it.
6. **Move Scan**, or **Enter**.

## Onto another scan

1. Select the scan to move.
2. If it is off by more than a few feet, click three places on it and the same places on the other scan first.
3. Press **Fit to Other Scans**. It is laid on every other scan that is shown, by their flat faces: ground, walls, slabs, steel.
4. Check the report, then **Move Scan**.

| Setting | What it does |
|---|---|
| **Keep it level** | On: the scan is moved, and turned in plan only. That is right for a scanner that levels itself. Off: it may be tipped too, which takes three pairs that are not in one line, or another scan |
| **when it is off by no more than** | How far off the other scans it may be before the fit, after the pairs are used. 3 feet at first. A face farther off than that is not used. Too much can find the wrong face |

The box in the drawing shows where the scan would go. A click on a pair in the list goes to it.

## The report

| Row | What it tells |
|---|---|
| **East**, **North**, **Up**, **Off** in the list | How far the scan would be from where it belongs, at each pair |
| **Pairs used**, **Pairs to check** | Root mean square and worst of those. The pairs that only check are the honest test |
| **Off the other scans** | How far the flat pieces of the scan are from the other scans: average, root mean square, and what 95 percent are within |
| **Laid on them** | How many flat pieces that is, and how much of those where the scans overlap |
| **Not held** | A way the scan can still be moved without a difference. Flat ground alone does not say where along it a scan belongs. It is left where it was that way: use pairs |
| **Size** | With two or more pairs: how many times larger the scan would fit best. Far from 1 means a wrong unit or a wrong point. The scan is never made larger |
| **Moves**, **Turns**, **Tips** | What will be done to it |

**Copy Report** puts it all on the clipboard. Moving the scan also writes the pairs to the command log.

## By typing

`SCANS`, `WITHIN 5`, `LEVEL OFF`, `CHECK 3`, `USE 3`, `SHOW 3` and `REMOVE 3` while the command runs.

## Good to know

- Only where the scan is placed in this drawing changes. The scan file does not, and one undo brings it back.
- Clips and classes move with the scan. Hidden points are not used.
- What was already taken from the scan, such as pipes and survey points, stays where it is. Fit the scan first. A surface linked to it is marked
  out of date.
- Laying a scan on another does not tell its size: the faces hold that too loosely. Check it with pairs that are far apart.
- One pair only shifts the scan, two also turn it, three also tip it.
- Works in any drawing unit.
- The fit is by the flat faces the scans share. Woods and rubble have few: use pairs there.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudattach]]
- [[Commands/pointcloudcompare]]
- [[Survey Points]]
- [[Command Reference]]
