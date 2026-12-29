# PADSOLID

**Command:** `PADSOLID` — aliases: `PAD`
**Category overview:** [[Point Groups and Surfaces]]

Builds cut and fill solids between a building pad and a surface.

### Workflow

1. Select ONE closed polyline that bounds the pad (before or after starting).
2. Type `S` to choose the surface, then the **pad elevation**.

Or give both on one line: `PADSOLID <surface>, <pad elevation>`.

Cut and fill are exact: the surface's own triangles are clipped to the boundary and split where the ground meets the
pad, and the volume of each piece is added up. They match `VOLUMES` for the same pad. If part of the boundary is not
over the surface, that part is left out and the command says how much. Over 50,000 triangles the volumes are still
reported but the solids are not drawn.

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]
