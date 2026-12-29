# Drafting Aids

Ortho, grid, dynamic input, the work plane, and the aids that are present but not finished.

---

## Ortho — `F8`

**Toggle:** `F8`, or the status-bar **ORTHO** button.

Constrains picks and rubber-band previews to **horizontal or vertical** from the current anchor.
Which of the two you get follows the cursor: move mostly sideways and you get horizontal, mostly up
or down and you get vertical.

A faint line shows the direction Ortho has locked. It runs across the whole view, underneath the
drawing, so it never hides the line you are drawing.

In an orbited 3D view, Ortho picks the UCS axis that is closest **on screen** to the cursor.
Under the World UCS, the line stays at the same height as its first point. Under a tilted UCS, it
follows the UCS axes in the plane through its first point, which can change its height.

Ortho affects:

- draw commands (LINE, POLYLINE, RECT and the rest),
- **grip drags** — the dragged point is constrained to the horizontal or vertical line through the
  grip start,
- the TRIM trim-line,
- typed distances: with Ortho on and **no bearing lock**, a bare number is a distance along the
  horizontal or vertical toward the cursor.

**An object snap always beats Ortho.** If the cursor snaps to something, the constraint is skipped —
the same rule in draw commands and grip drags, so the two never disagree.

`F8` works even while the command line has keyboard focus, because it is a mode key rather than a
character.

---

## Polar tracking — `F10`

**Toggle:** `F10`, or the status-bar **Polar** button.

Pulls the cursor onto fixed angles from the last point. **Right-click Polar** to choose the increment
(90, 45, 30, 22.5, 18, 15, 10 or 5 degrees) and to add angles of your own. Angles follow the active UCS.
Turning Polar on turns Ortho off, and the other way round.

The pipe compass uses these angles too, and always stops at every 45°. See [[Commands/piperun]].

---

## Grid

**Toggle:** the status-bar **GRID** button.

A minor grid follows the view and rescales as you zoom. It is a **visual reference only** — there
is no snap-to-grid, and the grid spacing is not user-configurable.

---

## Dynamic input

A quiet, see-through line beside the crosshair says what the step wants and holds the values you can type. The
command's name, options and key hints are on the command line; hide the command line (`Ctrl+9`) and the options
move to the crosshair. A value that follows the cursor reads quieter than one you typed, which is held and
underlined. The line is dark over a dark drawing background and light over a light one, whatever the theme.

While a command expects a **coordinate point**, two live fields follow the crosshair showing the
current **world** X and Y at the display precision from `UNITS`. The active field is highlighted.

| Key | Effect |
|---|---|
| Type | Locks the active field to what you type |
| `Tab` | Moves between the X and Y fields |
| `Enter` | Commits the point |
| Click in the viewport | Also commits the point |

The fields take your typing as soon as a point is asked for — from the drawing, from an empty
command line (where the cursor stays after you type the command), or from any panel you are not
typing into. **Space** still acts as Enter there.

Prompts that expect a bearing, angle, distance, option, or command name show a **single** field.

**Near an alignment**, the dynamic input adds a line with the alignment's name and the cursor's station, offset
(right of travel positive) and bearing, for example `Main Road  STA 2+83.70  OFF 7.6470  BRG 90°00'00.0"`. It shows
while a point is being picked, and on its own while you drag an alignment's grip (then it reads the alignment as it
was when you picked the grip). The status bar shows the same line.

---

## Elevation and the work plane — `ELEV` / `UCS`

**Command:** `ELEV`, `UCS`

Sets the Z that new geometry is drawn at. The status bar always reports the current plane:

| Readout | Meaning |
|---|---|
| `UCS: World` | New geometry lands on the world XY plane, Z = 0 |
| `UCS: Elev 125.400` | New geometry lands at Z = 125.400 |

### Usage

| Input | Effect |
|---|---|
| `ELEV 125.4` | Sets the elevation in one line |
| `ELEV` then a value | Prompted form |
| `ELEV` then blank **Enter** | Keeps the current value — `Elevation unchanged (125.4000).` |
| `ELEV W` or `UCS W` | Back to world — `UCS = World — new geometry is drawn on the world XY plane.` |

Non-numeric input answers `ELEV — usage: ELEV <elevation>, or ELEV W for world.`

> **Why the readout matters.** With a raised work plane, geometry you draw is not at Z = 0 and
> nothing in a plan view says so. The status bar is the one place that tells you. If new linework
> refuses to snap to older linework, check this field first.

---

## Bearing lock

Not a mode toggle but the main drafting aid for survey work: `A <bearing>` and `2P` in LINE and
POLYLINE lock the direction so you can enter a distance. Full detail in [[Coordinate Input]].

---

## Object snap

`F3` and the **Snap** button for 2D snaps, `F4` and the **3D Snap** button for faces, edges and corners of
solids. **Right-click** either button to choose which snaps stay on. Object snap tracking is `F11` and the
**Track** button. See [[Object Snaps]].

---

## Aids that GoSurvey does not have

| Aid | State |
|---|---|
| **Temporary tracking points** | Not present |
| **Snap-to-grid** | Not present — the grid is display only |
| **Parametric constraints** | Not present |
| **Construction geometry** (XLINE / RAY) | Not present |

See [[Known Limitations]].

---

## Related

[[Coordinate Input]] · [[Object Snaps]] · [[Drawing Tools]] · [[Views and Navigation]]
