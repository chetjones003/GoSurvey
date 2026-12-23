# DIMSTY


![DIMSTY command overview](wiki-img:commands/dimsty.png)
**Command:** `DIMSTY` — aliases: `DIMSTYLE`, `DSTY`
**Category overview:** [[Annotation]]

Opens the drawing's dimension style manager. Select a named style to set it current, modify it, or
create a new named style. The editor has seven tabs (Lines, Symbols and Arrows, Text, Fit, Primary
Units, Alternate Units, Tolerances) with a live preview. Core values are saved with the drawing and
mapped to DWG `DIMSTYLE` records; the remaining settings are stored with the style in the drawing data.
Verify units, fit, tolerance, override and compare behavior in AutoCAD.

## Fractions

On **Primary Units**, the **Unit format** decides how a length reads and what **Precision** offers:

| Unit format | 0.9775 ft reads | Precision |
|---|---|---|
| **Decimal** | `0.98` | decimal places |
| **Engineering** | `11.73"` | decimal places of an inch |
| **Architectural** | `11 3/4"` | the smallest fraction of an inch, `0'-0 1/2"` to `0'-0 1/256"` |
| **Fractional** | `1` | the smallest fraction of a unit, `0 1/2` to `0 1/256` |

Architectural and Engineering read a length as inches, as AutoCAD does, so a drawing in feet needs a
**Scale factor** of 12. GoSurvey fills it in when you choose one of these formats and puts it back to 1
when you leave them; a scale you typed yourself stays. **Alternate Units** follow the same rules, with
**Multiplier for alt units**. Drawings saved by earlier versions get the 12 when they open, so their
dimensions read the same. To get inches in **Fractional**, set **Scale factor** to 12 and **Suffix** to `"`.

Fractions are reduced, so `4/8` reads `1/2`. **Fraction format** draws them stacked, diagonal or on one
line. Text styles that use a TrueType font always show them on one line.

Existing dimensions that use the style change when you choose **OK**. Changing where the style puts its
text also moves back the labels you had dragged; **Undo** restores them.

![Modify Dimension Style](wiki-img:commands/modify-dimension-style-lines.png)

See [[Annotation]] for related tools and workflows.

---

## Related

- [[Annotation]]
- [[Command Reference]]
