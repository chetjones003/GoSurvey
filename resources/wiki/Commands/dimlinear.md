# DIMLINEAR


![DIMLINEAR command overview](wiki-img:commands/dimlinear.png)
**Command:** `DIMLINEAR` — aliases: `DLI`
**Category overview:** [[Annotation]]

Linear dimension: the distance between two points measured along the dimension line, which is
horizontal, vertical, or at an angle you type.

| Option | Does |
|---|---|
| `H` | Horizontal dimension line, wherever the cursor goes |
| `V` | Vertical dimension line, wherever the cursor goes |
| `R` | Rotated: asks for the angle of the dimension line, then measures along it |

`H` or `V` holds until you place the dimension; the other letter or `R` changes it. Two points with the
same X have no horizontal distance, so their dimension stays vertical (and the same Y stays horizontal).

`ROTATE`, `MIRROR` and `ALIGN` turn the dimension line's angle with the dimension, as AutoCAD does.

See [[Annotation]] for related tools and workflows.

---

## Text

The measurement text reads upright whichever way the two extension points are picked. Picking the right-hand
point first, or the top point first, does not turn the number upside down.

Moving the dimension with its grips keeps the number it had, and the number follows the drawing's unit scale and
precision from the dimension style.

## Related

- [[Annotation]]
- [[Command Reference]]