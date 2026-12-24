# EXPLODE


![EXPLODE command overview](wiki-img:commands/explode.png)
**Command:** `EXPLODE` — aliases: `X`
**Category overview:** [[Modify Tools]]

Takes block references apart into their objects, and polylines into lines and arcs, exactly where they were.

Curves in a block stay true curves: a circle in an unevenly scaled block becomes an ellipse, and a polyline with
arcs in one comes apart into lines and elliptical arcs.

An arc has one elevation, so a polyline arc on a slope becomes level at its start's elevation; the command log says so.

See [[Modify Tools]] for related tools and workflows.

---

## Related

- [[Modify Tools]]
- [[Command Reference]]