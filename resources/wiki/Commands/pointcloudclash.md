# POINTCLOUDCLASH

**Command:** `POINTCLOUDCLASH` — alias: `PCCLASH`
**Category overview:** [[Point Clouds]]

Check new pipe, steel and equipment against a scan of what is there. Lists what runs into the scan, what comes too close to it, and
the closest gap of the rest.

**Ribbon:** Point Cloud tab > Compare & Clash > **Clash**.

1. Select the solids, pipes, blocks or meshes to check, or none to check all that are shown.
2. Set the **Clearance** and press **Check**. The whole scan is read, in the background.
3. Click a row to go to its worst place, which is marked in the drawing.
4. **Draw Lines** draws a line from the scan to the object at each clash and each place that is too close, on the current layer.
   Dimension it, or keep it as a mark. **Copy Table** puts the list on the clipboard.

| Setting | What it does |
|---|---|
| **Clearance** | An object with a scan point closer than this is **Too close** |
| **Overlap allowed** | Scan points this little inside an object are not a **Clash**. A scan is never exact, and parts that touch are not a clash |

## The list

| Column | What it tells |
|---|---|
| **Result** | **Clash**, **Too close**, **Clear**, or **Nothing near** when no scan point is within 20 feet. **Not checked**: the shape of the object could not be worked out |
| **Gap** | From the nearest scan point to the object. For a clash: how deep the deepest scan point is inside it |
| **Points inside** | Scan points deeper in the object than the overlap allowed |
| **Points too close** | Other scan points nearer than the clearance |
| **Place** | The scan point the gap was measured from |

## By typing

`POINTCLOUDCLASH CLEARANCE 0.5 OVERLAP 0.02`, then `SHOW 1` for the first row, `DRAW` or `OFF`.

## Good to know

- Hide stray points first ([[Commands/pointcloudstray]]). One of them inside a pipe is listed as a clash, with 1 in **Points inside**.
- Hide what is to be taken out too, with a clip or a class. The scan cannot tell old pipe from pipe that stays.
- **A pipe drawn from this scan is on its own points**, so it is listed. Select the new ones only.
- The inside of a pipe or a fitting counts as inside it, bore and all.
- An imported mesh with gaps has no inside. What runs through it is **Too close**, never a **Clash**.
- The scan only has what the scanner saw. **Clear** means clear of that, not of what was hidden behind something.
- Insulation, flanges and bolts that are not drawn are not checked: add them to the clearance.
- The list is not saved with the drawing. **Draw Lines** is one undo step. When the scan or an object changes, or a new object is
  shown after everything was checked, the window says
  **Out of date**, and lines can only be drawn after another **Check**.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudcompare]]
- [[Commands/pointcloudpipe]]
- [[Command Reference]]
