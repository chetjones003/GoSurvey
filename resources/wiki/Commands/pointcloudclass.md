# POINTCLOUDCLASS

**Command:** `POINTCLOUDCLASS` — alias: `PCCLASS`
**Category overview:** [[Point Clouds]]

Gives the scan points inside a shape a class, such as Ground or Noise.

**Ribbon:** Point Cloud tab > Clean Up > **Classes**. Pick the class under *Change points to*, then
**Rectangle**, **Polygon** or **Box**.
**Command line:** `POINTCLOUDCLASS [<class>] [Rectangle|Polygon|Box]`. A class is a number from 0 to 255
or a standard name.

The shapes are drawn as in [[Commands/pointcloudclip]]. Points behind a clip or of a
hidden class keep their class. Points left out by thinning do change, so the whole area has its new class
when thinning is turned off. The command stays active for the next shape until you press **Enter** or **Esc**, and
each shape is one undo step. The scan file is not changed.

---

## Related

- [[Point Clouds]]
- [[Command Reference]]
