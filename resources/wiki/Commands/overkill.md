# OVERKILL


![OVERKILL command overview](wiki-img:commands/overkill.png)
**Command:** `OVERKILL` — aliases: `OK`
**Category overview:** [[Modify Tools]]

**Ribbon:** — **Command:** `OVERKILL`, `OK`

Cleans supported geometry in one pass. In model space it processes the drawing's model geometry. In
paper space it processes only geometry on the active layout; model geometry and other layouts are
unchanged. It takes no selection and asks nothing — run it and read the result in the log.

| Object type | What is removed or merged |
|---|---|
| **Lines** | Zero-length segments; exact duplicates; collinear overlapping or touching segments merged into the shortest covering segment |
| **Circles** | Exact duplicates — same centre and radius within tolerance |
| **Arcs** | Arcs that lie on an existing full circle; arcs with the same ends and middle as another, drawn either way |
| **Polylines** | Zero-length (coincident) vertex steps |

**Tolerance** is 0.0001 drawing units, whatever the size of the drawing. Heights count: two lines one above
the other are two lines. Whatever is not a double keeps its ends, its direction and its place in the drawing.
Removal counts are reported in the command log.

> **Tip** — run `OVERKILL` after a DXF import or a long manual cleanup. Imported linework routinely
> carries stacked duplicates that are invisible until you try to trim or join.

---

---

## Related

- [[Modify Tools]]
- [[Command Reference]]
