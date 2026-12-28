# POINTCLOUDATTACH

**Command:** `POINTCLOUDATTACH` — aliases: `IMPORTPOINTCLOUD`
**Category overview:** [[Import and Export]]

Imports a point cloud as reference geometry. Formats: E57, PTS, PTX, LAS, LAZ.

`POINTCLOUDATTACH "<path>"`, or `POINTCLOUDATTACH` alone to browse for the file.

Click the cloud to open the **Point Cloud** tab: point size, detail, coloring by scan color or elevation,
**Distance**, **Isolate Objects** and [[Commands/extractcenterline]]. Attaching does not move the view; use Zoom
Extents to find a scan that is far from your work.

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
