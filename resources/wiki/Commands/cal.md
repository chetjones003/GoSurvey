# CAL

**Command:** `CAL` · transparent form: **`'CAL`**
**Full guide:** [[Transparent Commands]]

Evaluates scalar, trigonometric, and 3D vector expressions — including 3-letter OSNAP placeholders (`end`, `mid`, `cen`, `int`, `per`, `srv`, `nea`, `qua`, `nod`, `cur`) that prompt for snapped points in the drawing and feed the result directly into an active command.

### Examples
- `'cal (cen + cen + cen) / 3` — centroid of three circles
- `'cal end + cen + int + [0, 1, 0]` — sum three snapped points and add `+1` to Northing (Y)
- `'cal dist(end, end) / 2` — half the 3D distance between two endpoints
- `cal sin(45) * 120` — standalone expression evaluation in the command log

---

## Related

- [[Transparent Commands]]
- [[Surveyor Calculator]]
- [[Coordinate Input]]
- [[Command Reference]]
