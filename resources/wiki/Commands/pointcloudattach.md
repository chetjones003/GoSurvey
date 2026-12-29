# POINTCLOUDATTACH

**Command:** `POINTCLOUDATTACH` — aliases: `IMPORTPOINTCLOUD`
**Category overview:** [[Import and Export]]

Imports a point cloud as reference geometry. Formats: E57, PTS, PTX, LAS, LAZ.

`POINTCLOUDATTACH "<path>"`, or `POINTCLOUDATTACH` alone to browse for the file.

Click the cloud to open the **Point Cloud** tab: point size, detail, coloring by scan color or elevation,
**Distance**, **Isolate Objects** and [[Commands/extractcenterline]].

## Where the scan lands

- A scan goes to its own coordinates, in every format. When it is the first thing in the drawing, the view goes to it.
  Otherwise the view stays; use Zoom Extents to find a scan that is far from your work.
- E57 files are always in meters. They are scaled to the units of the drawing, and the command line says by how much.
  In feet, that is the US survey or the international foot, as the drawing is set.
- An E57 with several setups is put together by the position each setup has in the file.
- PTS, PTX, LAS and LAZ files do not reliably say their units, so their numbers are used as they are. For one in meters, use
  `SCALE` about 0,0 in a drawing in feet.

- An E57 that was attached with an earlier version stays where it was, in meters. Attach the file again and erase the old one.

## Move it afterwards

An attached point cloud can be moved, copied, rotated (in plan or with `3DROTATE`), scaled and
arrayed like other objects, as in AutoCAD. Only its placement changes, so even a very large scan
moves at once, and the drawing remembers the placement when it is saved. `MIRROR` and `STRETCH` leave
a point cloud where it is, as AutoCAD does. `EXPORTPTS` and the other point-cloud exports write the
points where the cloud now sits.

---

## Related

- [[Point Clouds]]
- [[Import and Export]]
- [[Command Reference]]
