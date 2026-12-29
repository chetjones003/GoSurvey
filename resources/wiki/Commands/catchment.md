# CATCHMENT


![CATCHMENT command overview](wiki-img:commands/catchment.png)
**Command:** `CATCHMENT` — aliases: `CATCH`
**Category overview:** [[Point Groups and Surfaces]]

Catchment at an outlet: CATCHMENT <name>[, <x>, <y>] | CATCHMENT EXTRACT

Gives the area, elevations and outline of the ground whose water passes the outlet.

- Pick a spot in a ditch and that spot is the outlet. Everything that joins the ditch above it counts, however far up.
- Pick open ground and the outlet is where water from there first joins a ditch. If it never joins one, you get the whole
  basin it drains to. On a ridge you get both sides.
- Pick a low spot, or a level pond with no way out, and you get everything that drains to it.
- The command line names the outlet used.
- The outline cuts across triangles where the water parts, so the area is not rounded to whole triangles.

`CATCHMENT EXTRACT` draws the outline as closed polylines at ground elevation.

See [[Point Groups and Surfaces]] for related tools and workflows.

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]