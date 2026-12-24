# JOIN


![JOIN command overview](wiki-img:commands/join.png)
**Command:** `JOIN` — aliases: `J`
**Category overview:** [[Modify Tools]]

**Ribbon:** Modify → Join **Command:** `JOIN`, `J`

```
JOIN — window-select lines/polylines that meet at endpoints. ESC cancels.
JOIN: Window-select — click two corners | ESC cancel
```

Window-select lines, arcs and open polylines that **meet at their endpoints**, within 0.001 drawing units and at
the same height. Each chain becomes one polyline, arcs included, with every corner where it was drawn. Where
an arc meets a line, the line's end is the one kept.

Objects that only cross, or that are near-but-not-touching, are not joined. Use `OVERKILL` for
duplicate and overlapping cleanup instead.

---

---

## Related

- [[Modify Tools]]
- [[Command Reference]]