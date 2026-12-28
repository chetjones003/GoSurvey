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
- A polyline that stands upright or slopes is bevelled in the plane its two sides share. Pick it in a 3D view.
- **An edge of a solid**: pick the edge, then give the distance. The rim of a cylinder works too. See
  [Edges of a solid](#edges-of-a-solid).
- **Trim** off leaves the lines as they are and only draws the bevel.

## Edges of a solid

Hold **Ctrl** and click the edges, run `CHAMFER`, and type the distance. The bevel cuts back that far into both faces.

- At a corner you can bevel one, two or all three of its edges, whether or not its faces are square to each other. With
  two, the third stays sharp.
- **Not supported yet**: curved edges other than a cylinder's rim, inside (concave) edges, an edge that ends on a curved face, and a corner where
  more than three edges meet. Two edges are refused where the faces beside the third lean differently, because the two
  bevels would miss each other.

See [[Modify Tools]] for related tools and workflows.

---

## Related

- [[Modify Tools]]
- [[Command Reference]]