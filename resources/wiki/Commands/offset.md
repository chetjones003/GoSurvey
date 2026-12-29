# OFFSET


![OFFSET command overview](wiki-img:commands/offset.png)
**Command:** `OFFSET` — aliases: `O`
**Category overview:** [[Modify Tools]]

**Ribbon:** Modify → Offset **Command:** `OFFSET`, `O`

Creates a parallel copy at a distance. Works on **lines, circles, arcs, ellipses, and polylines**.

```
OFFSET: Specify offset distance or [Through] | ESC cancel
OFFSET: Pick line, circle, arc, ellipse, or polyline | Enter to finish | ESC cancel
OFFSET: Pick side of object (polyline/ellipse use closest edge) | ESC cancel
```

1. **Type a positive distance**, or choose **Through** (`T`) to click a point the offset must pass through
   (lines, circles, and arcs only).
2. **Pick the object.**
3. **Click the side** to offset toward, or the through-point.

In a tilted view the side is judged at the object's own height.

Circles and arcs offset **concentrically**. Polylines and ellipses offset as a whole, using the
closest edge to decide the side.

---

---

## Related

- [[Modify Tools]]
- [[Command Reference]]