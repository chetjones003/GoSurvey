# WATERDROP


![WATERDROP command overview](wiki-img:commands/waterdrop.png)
**Command:** `WATERDROP` — aliases: `WDROP`
**Category overview:** [[Point Groups and Surfaces]]

Water-drop path: WATERDROP <name>[, <x>, <y>] | WATERDROP EXTRACT

The drop runs straight down each face of the surface. Where two faces slope toward each other it follows the ditch between
them. It ends at a low spot, on level ground or where it leaves the surface, and the command line gives that place in
drawing coordinates. The line is drawn on the ground, at its true elevation.

- Typed coordinates are the drawing's coordinates, as with any other command.
- A ditch that is dead level empties by the nearest way out along it.
- On a ridge, the drop takes the steeper side.

See [[Point Groups and Surfaces]] for related tools and workflows.

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]