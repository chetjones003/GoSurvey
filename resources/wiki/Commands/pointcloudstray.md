# POINTCLOUDSTRAY

**Command:** `POINTCLOUDSTRAY` — alias: `PCSTRAY`
**Category overview:** [[Point Clouds]]

Finds stray points: birds, dust, reflections and other points with next to nothing around them. They get
class 7, Noise, and that class is hidden.

**Ribbon:** Point Cloud tab > Clean Up > **Stray Points**.
**Command line:** `POINTCLOUDSTRAY [<distance>|AUTO] [<neighbours>]`

A point is stray when fewer than *neighbours* other points are near it. The two boxes on the Clean Up
panel set how near (**Within**) and how many (**Fewer than**). *Auto* works the distance out from how
dense the scan is. The command line reports the distance used.

It reads the whole scan in the background, with a window that shows progress and has a **Cancel** button.
To see what was found, open **Classes** and check Noise. **Undo** puts everything back. The scan file is
not changed.

---

## Related

- [[Point Clouds]]
- [[Command Reference]]
