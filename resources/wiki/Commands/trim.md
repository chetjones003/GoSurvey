# TRIM


![TRIM command overview](wiki-img:commands/trim.png)
**Command:** `TRIM` — aliases: `TR`
**Category overview:** [[Modify Tools]]

**Ribbon:** Modify → Trim **Command:** `TRIM`, `TR`

```
TRIM: Click a piece to remove it, or click empty space for a fence | Shift+click extends | [T] cutting edges [L] trim line | Enter done
```

Every visible object is a cutting edge. Move over an object and the piece that would go is highlighted.

- **Click** a piece to remove it: from the pick to the nearest crossing on either side.
- **Click empty space** and click again, or drag, for a **fence**: every piece it crosses goes.
- **Shift+click** an object near its end to extend it to the next object instead.
- **Enter** ends the command. **Enter** again repeats it.

Lines, polylines (arcs included), circles, arcs and ellipses can be trimmed, and end exactly on the object
that cut them. A circle or closed shape must be crossed at least twice. An object nothing crosses is
erased. Splines and blocks cut but are not trimmed. Objects on off, frozen or locked layers are left alone.

### Choosing the cutting edges

Type `T` at the prompt, or set `TRIMSTATE 1` to always start this way. Click the objects that cut, press
**Enter**, then click each piece to remove. Only the chosen edges cut, and nothing is erased.

### Drawing a trim line

Type `L` and draw a line along the piece to remove; the dashed part of the preview goes.

| `TRIMSTATE` | TRIM starts by |
|---|---|
| `0` (default) | Removing the pieces you click |
| `1` | Asking for cutting edges first |

---

---

## Related

- [[Modify Tools]]
- [[Command Reference]]