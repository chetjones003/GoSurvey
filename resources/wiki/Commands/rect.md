# RECT


![RECT command overview](wiki-img:commands/rect.png)
**Command:** `RECT` — aliases: `RECTANG`, `RECTANGLE`
**Category overview:** [[Drawing Tools]]

**Ribbon:** Draw → Rectangle **Command:** `RECT`

Two opposite corners. The result is stored as a **closed polyline**, so it hatches, offsets, and
snaps like any other polyline.

```
RECT — pick the first corner (or type X,Y):
```

1. **First corner** — click or type `X,Y`. The rectangle lies at this corner's elevation.
2. **Opposite corner** — click, type a size, or type a point:
   - **Length and Width.** The boxes beside the cursor open on **Length** and **Width** and show the
     size as you move. Type the length, press `Tab`, type the width, press `Enter`. The preview draws
     the size you type, on the side of the first corner the cursor is on. Type only one and click: the
     other follows the cursor. A typed sign fixes the side instead: `-150` goes left or down, `+150`
     goes right or up.
   - **A point.** Type `X,Y` — the comma switches the boxes to **X** and **Y** — or `@dx,dy` for an
     offset from the first corner.

Length runs along X and Width along Y. Under a UCS turned about Z the rectangle is square to the UCS.
On a tilted UCS the boxes stay **X** and **Y**.

If the two corners give a zero width or zero height, the log says
`RECT — corners give a zero-width or zero-height rectangle; pick again.` and you pick again.

**Example — a 200 × 150 rectangle from a known corner:**

```
RECT
1000,2000
@200,150
```

**Example — the same size at the cursor:** start `RECT`, click the first corner, move the cursor up and
to the right, then type `200`, `Tab`, `150`, `Enter`.

---

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]