# LAYER


![LAYER command overview](wiki-img:commands/layer.png)
**Command:** `LAYER` — aliases: `LA`
**Category overview:** [[Layers]]

## Layer Properties Manager

**Command:** `LAYER`, `LA`

The Layer Properties Manager is a panel that stays open while you draw. It floats at first; drag
it to an edge of the window to dock it. It remembers its size and place.

### Toolbar

| Button | Keys | What it does |
|---|---|---|
| **New** | `Alt+N` | Adds a layer with the selected layer's properties and starts renaming it |
| **New VP frozen** | — | Adds a layer frozen in every layout viewport |
| **Delete** | `Alt+D` | Deletes the selected layers. Their objects move to layer `0` |
| **Set current** | `Alt+C`, or double-click | Makes the selected layer current |
| **Filters** | — | Shows or hides the filter list |

`F2` renames the selected layer. Right-click a row for the same actions, or right-click a column
heading to show, hide or reset columns. Drag a heading to reorder columns, click it to sort.

### Columns

| Column | What it does |
|---|---|
| **Status** | Filled sheets when objects are on the layer; empty when it holds nothing |
| **Name** | The layer name. Editable, except for layer `0`. The current layer has an accent bar |
| **On** | Off hides the layer's objects |
| **Freeze** | Frozen hides the layer's objects. The current layer cannot be frozen |
| **Lock** | Object grips (Stretch, Lengthen, Add and Remove Vertex), Quick Trim and text editing leave the layer's objects alone. Text, MText and dimension grips and other edit commands do not check it yet |
| **Plot** | When off, the layer's geometry, and any viewports on it, are left out of plots |
| **Color** | Opens **Select Color** |
| **Linetype** | A list of every linetype, each with a sample of its pattern |
| **Lineweight** | AutoCAD's lineweight list, or Default |
| **Transparency** | 0 to 90 percent |
| **VP Freeze** | Freezes the layer **in the current viewport only** |
| **VP Color** | Overrides the layer's colour **in the current viewport only** |

**Several layers at once:** select rows with `Ctrl` or `Shift`, then change any cell of one of
them. The change goes to every selected layer, as one undo step.

### Filters and search

The list at the left shows **All layers**, **In use**, **Empty**, **Off**, **Frozen**, **Locked**
and **Not plotted**, each with its count. **Name groups** lists the prefixes your layer names share
(`V-NODE-TREE` and `V-NODE-CURB` are both in `V`). **Invert filter** shows the layers a filter
leaves out.

The search box matches part of a name, or a pattern with `*` and `?`, such as `C-*-TEXT`.

### Select Color

Clicking a **Color** cell opens **Select Color**. On the left is the AutoCAD Color Index palette:
the 240 shades, the 9 standard colours and the 6 greys. Point at a swatch to see its number and
RGB value. Type into **Color** an index from 1 to 255, a name, or `#RRGGBB`. On the right is the
true-colour picker, for any colour off the palette.

A palette colour is shown by its number everywhere, as in AutoCAD; a true colour by its
`#RRGGBB`. The Properties panel's **Color → More colors...** and the ribbon's hatch colour open
the same dialog, with **ByLayer** and **ByBlock** where they apply.

### Colour, linetype, lineweight, transparency

An object set to ByLayer follows its layer; an object with its own value keeps it. Set an object
back to ByLayer in [[Properties]] to hand control back to the layer.

**Linetypes** come from the drawing first. A DWG's own linetype definitions are read on open and
saved with the drawing, so its patterns (`FENCELINE`, `GAS_LINE` with its text, `BATTING` with its
shapes) draw as they do in AutoCAD, in the viewport, in plots and in the panel's samples. Names the
drawing does not define come from the bundled `acad.lin`.

### Rules

- **Layer `0` cannot be renamed or deleted.**
- A layer referenced by an object always appears in the table.

---

---

## Related

- [[Layers]]
- [[Command Reference]]