# POINTCLOUDSURFACE

**Command:** `POINTCLOUDSURFACE` — alias: `PCSURFACE`
**Category overview:** [[Point Clouds]]

Makes a TIN surface from a scan, and links the two.

**Ribbon:** Point Cloud tab > Ground & Surface > **Surface**.
**Command line:** `POINTCLOUDSURFACE <name>[, GROUND|ALL][, WITHIN <height>|EVERY <spacing>][, MAX <points>]`

| Setting | What it means |
|---|---|
| **Points** | **Ground only** uses class 2. **All points shown** uses every point no clip or class hides |
| **Thin by: Stay within a height** | Keeps as few points as it takes for the surface to stay within this height of the scan: many where the ground bends, few where it is flat |
| **Thin by: Even spacing** | Keeps one point in every square of a grid |
| **Most points** | The surface never has more points than this, 100 to 500,000 |

A scan has far more points than a surface needs, so it is always thinned. When it is done, the command
line tells how far the scan is from the surface, on average and at worst. Use those numbers to decide
whether to allow less height or more points.

Every point kept is a point of the scan. In each small square GoSurvey takes the one nearest the average
height, so the noise of the scanner does not end up in the surface.

## Out of date, and Rebuild

The surface remembers its scan. When you clip the scan, change its classes, move it or thin it, the surface
is marked **out of date** in the **Surfaces** window and the command line says so. It does not change by
itself. Press **Rebuild**, or use `SURFACEREBUILD`, to read the scan again. A change that makes no difference
to the surface, such as hiding a class it does not use, does not mark it.

Hiding the scan, or freezing its layer, makes no difference either: the surface still uses it. To leave
points out, clip them or hide their class.

To change the settings, open **Surfaces**, pick the **Point Cloud** row of the surface and press **Point cloud
settings...**, or run `POINTCLOUDSURFACE` with the surface's name. **Remove link** cuts the
surface loose from the scan. If it has other sources, such as point groups, it is rebuilt from those alone.
If the scan was all it had, it keeps its shape.

The points used are saved with the drawing, so the surface is there when the scan is not.

Breaklines, boundaries and point groups can be added to it like to any other surface.

## Gaps in the scan

A surface spans gaps and the hollow sides of a scan with long triangles. Add an **Outer** boundary to trim
the edge, and a **Hide** boundary for a hole.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudground]]
- [[Point Groups and Surfaces]]
- [[Command Reference]]
