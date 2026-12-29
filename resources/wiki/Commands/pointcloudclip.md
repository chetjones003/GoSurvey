# POINTCLOUDCLIP

**Command:** `POINTCLOUDCLIP` — alias: `PCCLIP`
**Category overview:** [[Point Clouds]]

Shows only part of a scan. The rest is hidden, not deleted, and the scan file is never changed.

**Ribbon:** Point Cloud tab (select a scan) > Clip > **Clip Rectangle**, **Polygon** or **3D Box**.
**Command line:** `POINTCLOUDCLIP [Rectangle|Polygon|Box] [Inside|Outside]`

| Shape | How to draw it | What it cuts |
|---|---|---|
| Rectangle | Two opposite corners | Straight through the scan, along the direction you are looking |
| Polygon | A corner at a time, **Enter** to close, **Undo** to take the last one back | The same |
| 3D Box | Two corners in the current UCS, then a bottom and a top | Only between the two heights |

For the box's heights, click the scan at that height, type an elevation, or type both as
`bottom,top`. A click takes the scan point under the cursor nearest to you, or the object snap if one
shows. Press **Enter** at the bottom for no limit.

**Keep Inside / Keep Outside** on the Clip panel sets which side stays. Typing `Inside` or `Outside`
before the first corner does the same.

Clips stack: each one works on what the last one left. A clip works on the selected scans, or on every
visible scan when none is selected. It is one undo step, is saved with the drawing, and moves with the
scan. Use [[Commands/pointcloudunclip]] to take clips off.

Rectangle and Polygon need a parallel view. In a perspective view, use the box or turn perspective off.
A clip that leaves no points is refused.

---

## Related

- [[Point Clouds]]
- [[Command Reference]]
