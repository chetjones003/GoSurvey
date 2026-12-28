# POINTCLOUDGROUND

**Command:** `POINTCLOUDGROUND` — alias: `PCGROUND`
**Category overview:** [[Point Clouds]]

Tells the ground in a scan from what stands on it: buildings, plants, vehicles, tanks and pipe racks.
The ground gets class 2, Ground.

**Ribbon:** Point Cloud tab > Ground & Surface > **Find Ground**.
**Command line:** `POINTCLOUDGROUND [<widest object> [<steepest ground, percent> [<height>]]] [REDO]`

| Setting | What it means |
|---|---|
| **Widest object** | The width of the widest thing standing on the ground. Too small, and the middle of a large roof is taken as ground. Too large, and a small hill can be cut off |
| **Steepest ground** | Anything rising faster than this is taken as standing on the ground |
| **Height from ground** | How far a point may be above or below the ground and still be part of it |

Lengths are in drawing units. The settings start at 60 ft, 20 % and 0.5 ft, or round lengths near those in
a metric drawing. After that they are the ones you used last.

A LAS or LAZ scan often comes with its ground already marked. The dialog then says so and offers
**Use These**. On the command line, `POINTCLOUDGROUND` uses them and `POINTCLOUDGROUND REDO` finds the
ground again. When only some of the scans in the drawing have their ground, the others are searched and
those are left as they are.

## Check it before you build on it

When the search is done, the scan is colored by class and the **Classes** window opens. Ground is brown.
To correct it, pick a class in the window and draw around the points: see [[Commands/pointcloudclass]].

The search reads the whole scan in the background, with a window that shows progress and has a **Cancel**
button. Points hidden by a clip or a class are left as they are. **Undo** puts everything back. The scan
file is not changed.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudsurface]]
- [[Commands/pointcloudclasses]]
- [[Command Reference]]
