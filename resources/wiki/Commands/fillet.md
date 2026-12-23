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
- **Trim** off leaves the objects as they are and only draws the arc.

See [[Modify Tools]] for related tools and workflows.

---

## Related

- [[Modify Tools]]
- [[Command Reference]]