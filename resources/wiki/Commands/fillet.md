# FILLET


![FILLET command overview](wiki-img:commands/fillet.png)
**Command:** `FILLET` — aliases: `F`
**Category overview:** [[Modify Tools]]

Round a corner between two curves with a tangent arc (Radius/Trim)

Pick each object on the part you want to **keep**. Each one is cut back, or run on, to where the arc touches it.

- **Radius** is remembered. Radius 0 joins the two objects at a sharp corner.
- Two sides of one polyline: the rounded corner becomes part of the polyline, so its area and length include it.
- Two parallel lines are joined by a half circle, whatever the radius is set to.
- A radius that needs more line than there is gets refused.
- Lines at different elevations are rounded in the plane they share, and stay on their own grade.
- Where several arcs of the radius would touch a curve, you get the one whose ends are nearest your two picks.
- A polyline that stands upright or slopes is rounded in the plane its two sides share. Pick it in a 3D view.
- **Trim** off leaves the objects as they are and only draws the arc.

## Edges of a solid

Hold **Ctrl** and click the edges, run `FILLET`, and type the radius.

- At a corner you can round one, two or all three of its edges. With two, the third stays sharp and the two rounds
  meet in a clean mitre, at outside and inside corners alike.
- Rounding an edge that ends on a slanted flat face works too.
- **Not supported yet**: curved edges, inside (concave) edges, an edge that ends on a curved face, a corner where more
  than three edges meet, and all three edges of a corner where no face is square to the other two, such as the base
  of a pyramid. Two edges are refused where the faces beside the third lean differently, because the two rounds would
  miss each other. The command line says which one it is, and nothing changes.

See [[Modify Tools]] for related tools and workflows.

---

## Related

- [[Modify Tools]]
- [[Command Reference]]