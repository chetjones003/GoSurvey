# MTEXT


![MTEXT command overview](wiki-img:commands/mtext.png)
**Command:** `MTEXT` — aliases: `MT`
**Category overview:** [[Annotation]]

**Ribbon:** Annotate → Mtext **Command:** `MTEXT`, `MT`

Multiline text inside a frame, edited **on the drawing** in a WYSIWYG editor.

```
MTEXT: First corner | ESC cancel
MTEXT: Opposite corner | ESC cancel
MTEXT: Type in the box — Ctrl+Enter or click outside to place | Esc cancel
```

1. **Two corners** define the frame.
2. The rich-text editor opens **in place** on the drawing, along with the contextual **Text Editor**
   ribbon tab, the floating **Text Formatting** toolbar, and the **Ruler**.
3. Type. **Enter** breaks a line; **Ctrl+Enter**, **OK** / **Close Text Editor**, or clicking
   outside the box keeps the edit; **Esc** cancels (prompting to save if modified).

**Double-click an existing MTEXT** (or single-line **TEXT**) to reopen the in-place editor on it.

### The Text Editor ribbon tab & floating Text Formatting toolbar

Both the contextual **Text Editor** tab and the draggable **Text Formatting** toolbar (with its own
title bar and close button) expose the same formatting tools:

| Group / Control | What it does |
|---|---|
| **Style** | Text style, **Annotative** toggle, and **Height** (selection height or whole-object height) |
| **Formatting** | **Bold** (`Ctrl+B`), **Italic** (`Ctrl+I`), **Strikethrough**, **Underline** (`Ctrl+U`), **Overline**, **Superscript** / **Subscript**, **Stack** (`1/2`, `1#2`, `1^2`), **All Caps**, **Change Case** (`UPPERCASE` / `lowercase`), **Font**, **Color** (Select Color / `ByLayer`), **Oblique**, **Tracking**, and **Width** factor |
| **Paragraph** | **Justification** (9 attachment points), **Bullets and Numbering** (bulleted, numbered, lettered), and paragraph alignment (**Default**, **Left**, **Center**, **Right**, **Justify**, **Distribute**) |
| **Insert** | **Symbol** menu (degree, plus/minus, diameter, delta, centerline, omega, etc.) |
| **Tools** | **Find and Replace…** (`Ctrl+R`) within the active MTEXT |
| **Options** | **More** (**Remove Character / Paragraph / All Formatting**, **Combine Paragraphs**, **Show Text Formatting Toolbar**), **Ruler** toggle, **Undo** / **Redo** |
| **Close** | **Close Text Editor** / **OK** — keeps the edit and closes the editor |

> Select characters first to apply character formatting to **just them**. With no selection, the
> setting applies to what you type next. Drag the right-end handle on the **Ruler** to change the
> wrap width in place. Formatting round-trips through DWG and DXF MTEXT codes.

### Editing keys

| Key | Effect |
|---|---|
| `Enter` | New line |
| `Ctrl+Enter` | Keep edit and close editor |
| `Ctrl+B` / `Ctrl+I` / `Ctrl+U` | Bold / Italic / Underline |
| `Ctrl+R` | Find and Replace |
| `Ctrl+Z` / `Ctrl+Y` | Undo / redo **inside the text box** |
| `Ctrl+C` / `Ctrl+X` | Copy / cut **inside the text box** |
| `Esc` | Cancel the edit |

### Grips

A selected MTEXT shows a grip at each corner of its frame and one at its insertion point. The corner
grips sit on the frame as drawn, so they follow the text's rotation and, for annotative text, the
annotation scale. Drag a corner to change the wrap width along the text's own direction; the opposite
corner stays put and the rotation is kept. The frame's height always follows the wrapped text, as in
AutoCAD, so the grips enclose everything that is drawn. Drag the insertion grip to move the text. `Esc` during a
drag cancels it.

MOVE, ROTATE, MIRROR, SCALE, STRETCH and ALIGN keep the insertion point, attachment, rotation and
frame together. MIRROR keeps the text readable: the insertion point is mirrored, the text is not.

---

---

## Related

- [[Annotation]]
- [[Command Reference]]