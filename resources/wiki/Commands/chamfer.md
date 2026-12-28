# CHAMFER


![CHAMFER command overview](wiki-img:commands/chamfer.png)
**Command:** `CHAMFER` — aliases: `CHA`
**Category overview:** [[Modify Tools]]

Connect two curves with a straight bevel (Distance/Angle/Trim)

Pick each line on the part you want to **keep**.

- **Distance**: how far back from the corner the bevel starts on the first line, then on the second.
- **Angle**: the distance back along the first line, and the angle between that line and the bevel. On a square corner,
  3 at 45° cuts 3 off each line; 3 at 30° cuts 3 off the first and 1.732 off the second.
- Two sides of one polyline: the bevel becomes part of the polyline.
- **An edge of a solid**: pick the edge, then give the distance. The rim of a cylinder works too. Where two edges of a
  square corner are cut and the third is not, the bevels meet in a miter.
- **Trim** off leaves the lines as they are and only draws the bevel.

See [[Modify Tools]] for related tools and workflows.

---

## Related

- [[Modify Tools]]
- [[Command Reference]]