# SUBTRACT


![SUBTRACT command overview](wiki-img:commands/subtract.png)
**Command:** `SUBTRACT` — aliases: `SU`
**Category overview:** [[Drawing Tools]]

Subtract the second selected solid from the first. To make a stepped bore in a
round solid such as a flange, subtract a narrow coaxial through-bore and a wider
coaxial cylinder that reaches partway into one end. Either cut can come first.
A coaxial circle can make the through-bore. Existing bolt holes are preserved
when they clear the new cut. A hole that stops partway through a solid, stepped or not, is cut as well.

## Selecting

1. Select the solids to subtract from, then press Enter.
2. Select the solids or circles to subtract, then press Enter.

During step 2 the source solids are ignored: a click passes through them to a solid or circle inside,
and a press on them starts a selection window. In 2D Wireframe the object nearest the cursor is
picked, even when it lies inside another solid's outline.

See [[Drawing Tools]] for related tools and workflows.

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]
