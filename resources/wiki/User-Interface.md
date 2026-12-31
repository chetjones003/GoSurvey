# User Interface

![GoSurvey start screen](wiki-img:01-main-window.png)

*The start screen when GoSurvey opens: the actions on the left, and your recent drawings and projects as cards.*

The window is laid out top to bottom: **title bar**, **ribbon**, **drawing tabs**, **drawing
viewport** (with the **Properties / Reports** panel docked left), **command line**, and the
**status bar** across the bottom. GoSurvey opens on Start without an active drawing; create or open
one before entering drawing commands.

---

## Start page

Your projects come first, then your recent drawings, both as cards. **New project** opens the
New Project form (see [[Files and Drawings]]), and a project card opens the project's Home page. A drawing's card names the
project it is in; a DWG drawing that is in none offers **Make a project from this**. **New drawing** and
**Open drawing** work without a project. Use the search box to filter projects by name, job number, client, location or
path, and drawings by name or path, or switch to the list view to scan the details. **Getting started**
walks through a first drawing. **User guide** opens the documentation index.

## File picker

Use **Quick Access** on the left to reach the folders you pin in Windows File Explorer. The sidebar also shows your home folder and the drives under **This PC**.

When no folder is supplied, the picker opens in the last folder used for that action. For example, **Import points** returns to the folder where you last chose a point file. If there is no saved folder or it is unavailable, the picker opens in your Windows home folder. Canceling the picker keeps the previous folder.

## Title bar

Select **GoSurvey** or press `Alt+F` to open the application menu. With a drawing open, the
adjacent buttons give quick access to New, Open, Save, Undo, and Redo.

### File

| Item | Shortcut | What it does |
|---|---|---|
| **New** | — | Creates a new drawing from the configured default template |
| **Open** | `Ctrl+O` | Opens a DWG drawing directly in a new, active tab |
| **Save** | `Ctrl+S` | Saves to the current path; prompts for one if there is none |
| **Save As…** | — | Saves under a new name and renames the tab |
| **Save as Template…** | — | Saves reusable standards and setup as a `.gst` without changing the drawing |
| **Import DXF…** | — | Replaces the CAD geometry from a DXF; keeps survey points ([[Import and Export]]) |
| **Export DXF…** | — | Writes an ASCII DXF (AC1032) |
| **Import DWG…** | — | Reads a DWG into this drawing |
| **Export DWG…** | — | Writes a DWG copy; lists anything the format cannot hold |
| **Quit Application** | — | Prompts if any tab has unsaved changes |

### Edit

| Item | Shortcut |
|---|---|
| **Copy** | `Ctrl+C` |
| **Paste** | `Ctrl+V` |
| **Paste at Original Coordinates** | — |
| **Undo: \<last action\>** | `Ctrl+Z` |
| **Redo** | `Ctrl+Shift+Z` |

The Undo item names the action it will reverse, for example *Undo: Edit hatch*.

### View

![View menu](wiki-img:14-view-menu.png)

| Item | Shortcut | What it does |
|---|---|---|
| **Reset layout** | — | Restores the built-in panel arrangement |
| **Layout ▸ Save current as… / Switch to** | — | Saves and recalls named panel layouts as `.ini` files |
| **Command line** | `Ctrl+9` | Shows and hides the floating command bar |
| **Classic command dock** | — | Switches the command line between the floating bar and a docked panel |
| **Toolspace** | — | Shows and hides the Toolspace panel (Project, Prospector and Settings tabs) |
| **Toolbars** | — | Creates, edits, shows, and hides custom toolbars |
| **Settings…** | — | Opens the Options dialog ([[Settings and Options]]) |

---

## Custom toolbars

Open **GoSurvey → View → Toolbars → Customize Toolbars…** to create a named toolbar. Search
by command name, alias, or description. Add commands and separators, arrange them with
**Move Up** and **Move Down**, then choose how to show the buttons and click **Save**.
Commands without icons always have text labels.

Use the **Toolbars** menu to show or hide each toolbar. Drag its handle to any side of the
drawing area, or drag it away from the main window to float it. GoSurvey remembers each
toolbar's location and visibility on this computer.

Use **Export…** and **Import…** in the customization dialog to share one toolbar at a time.
The recipient chooses where to place it. If a toolbar with the same name already exists,
choose **Keep Both** or **Replace**. A command unavailable in the installed version appears
as a disabled button in its original position.

## Ribbon

Sections change with what you are doing. In model space you get:

| Section | Contains |
|---|---|
| **Edit** | Paste (large), Copy, Undo, Redo |
| **Draw** | Line, Circle, Polyline, Rectangle, Arc, Ellipse, Hatch, PDF Attach |
| **Modify** | Move (large), Copy, Rotate, Scale, Erase, Trim, Offset, Join, Mirror *(disabled)* |
| **Annotate** | Text, Mtext, and the **Text style** flyout with thumbnail previews |
| **Inquiry** | Aligned dimension, Linear dimension, ID Point, Elev/Grade |
| **Survey** | Points (large), Inverse, Traverse, Surfaces, Groups |
| **View** | Zoom Extents, Zoom Window, and the **Visual style** dropdown |

**In a paper layout** the Draw/Modify/Annotate/Inquiry/Survey sections are replaced by a single
**Layout** section: Rect VP, Poly VP *(disabled)*, Plot, Batch. Double-click into a viewport
(floating model space) and the normal model ribbon comes back.

Two sections appear only when they are relevant:

- **PDF Underlay** — when a PDF attachment is selected: Background toggle, Vectorize, a Fade
  slider, and per-underlay snap toggles (**L**ines / **C**ircles / **T**ext).
- **Hatch** — while HATCH is running, or when hatches are selected: pattern, colour, transparency,
  layer, angle, scale. With hatches selected the controls edit them live and undoably.

On the far right is the **Layers** section, with the **Current layer** dropdown. New geometry is
created on whatever layer is shown there.

**Hover any ribbon button** for a tooltip that says what it does and gives the command-line
equivalent. Tooltips can be turned off in **Settings → Display**.

**Minimize the ribbon** to give its height to the drawing: double-click a ribbon tab, press `Ctrl+F1`,
or click the arrow at the right of the tabs. Only the tabs stay. Click a tab, or use the arrow or
`Ctrl+F1` again, to bring the ribbon back. GoSurvey remembers the choice. The PDF viewer's ribbon works the same
way and remembers its own choice.

---

## Drawing tabs

Above the viewport. Each tab is an independent document — geometry, layers, survey points, paper
layouts, plot scale, and undo history are all per-tab. Switching tabs switches all of it.

An open project has a tab too, with a folder icon, which shows its Home page. The tabs stay visible on
**Start** and on a project's Home page while anything is open. See [[Files and Drawings]].

The active tab is raised, with an amber line under it. **Start** cannot be closed; each project and drawing has its
own close button, and **+** opens a new drawing, in the project when its Home page is showing. Long names are shortened to keep the close button visible;
scroll buttons appear when the open drawings do not fit.

Tabs can be hidden with **Settings → Display → Display File Tabs**.

---

## Drawing viewport

The drawing area. A CAD crosshair replaces the mouse pointer inside it. Set its size to
**100%** to extend both lines to the edges of the viewport from any cursor position.

![Main window with a drawing open](wiki-img:01b-main-window-drawing.png)

*Model space with a survey drawing loaded: ribbon on top, Properties docked left, the floating
command line over the viewport while `LINE` runs, Toolspace on the right, and the status bar
along the bottom.*

| Input | Action |
|---|---|
| **Middle mouse drag** | Pan |
| **Mouse wheel** | Zoom, cursor-centred and smooth. The per-notch factor is set in **Settings → Display** |
| **Left click** | Pick a point, or select an object |
| **Right click** | Repeat the last command, or open the shortcut menu — see [[Object Selection]] |
| **Shift + right click** | One-shot object-snap override menu — see [[Object Snaps]] |
| **Double-click a viewport** *(paper space)* | Enter floating model space |
| **Double-click an MTEXT** | Open the in-drawing rich-text editor |

A minor **grid** follows the view when GRID is on. While a command expects a point, **dynamic
input** fields track the crosshair.

### ViewCube

A compass in the corner of the viewport, **model space only** — a paper sheet is 2D and has no
orientation to show. Click a ball — **Z** (top), **B** (bottom), **N**, **E**, **S**, **W** —
and the view eases to that orientation rather than jumping. See [[Views and Navigation]].

---

## Properties / Reports panel

Docked on the left, two tabs.

**Properties** shows and edits the current selection. A card at the top names what is selected, and the
properties are grouped in sections below it:

- **General** — layer, colour, linetype, lineweight, transparency, plot style. With nothing
  selected it shows the **current text style** and the **default text height (in)** used for new
  TEXT and MTEXT.
- **Geometry** — fields for the selected object type: start and end X/Y for a line, centre and
  radius for a circle, insertion and rotation for annotation, and so on.
- Selecting several objects of one type shows the shared fields with `(mixed)` where they differ;
  typing a value applies it to all of them. A mixed-type selection shows a count summary instead.
- Selecting a **survey point** shows its ID, coordinates, elevation, description, layer, and label
  style. Bulk editing is done in `VIEWPOINTS`.
- Selecting a **PDF underlay** shows its file, page, insertion, scale, rotation, fade, and snap
  toggles.

**Reports** collects generated reports as tabs: ALIGN transformation reports, traverse results, and
exported-point reports. They appear here automatically when the command that produces them runs.

Full detail: [[Properties]]

---

## Command line

By default a **floating bar** near the bottom of the viewport, with:

- the last few **messages** above it (they fade when idle),
- an **input box** with fuzzy autocomplete,
- a **prompt line** saying what the current step wants, with its options as buttons.

`F2` opens the command log inside the bar. `Ctrl+9` hides and restores the bar. The classic docked
panel is available from **View → Classic command dock**.

**Pressing Enter submits the command input from anywhere** — you never have to click into the box
first.

Full detail: [[Command Line]]

---

## Status bar

Bottom of the window.

### Left side

| Element | What it does |
|---|---|
| **Model** / layout tabs | Switch space. Tabs that do not fit scroll. **Right-click a layout tab** for Rename, Move or Copy…, Page Setup Manager…, Viewports…, Delete |
| **☰** | Opens the Layout Manager |
| **X / Y / Z readout** | Live crosshair coordinates at the display precision set in `UNITS` |
| **UCS: World** / **UCS: Elev \<z\>** | The current work plane. Shows `World` on the world XY plane, otherwise the elevation new geometry will be drawn at |

### Right side

| Button | What it does |
|---|---|
| **MODEL / PAPER / FLOAT** | Current space. Click to toggle model against the current layout. **FLOAT** means you are editing the model through a viewport — click it, or press `Esc`, to leave |
| **VPLOCK** | Viewport zoom lock. ON = pan and zoom always move the sheet. OFF = while editing a viewport in place, pan and zoom adjust that viewport model framing |
| **OSNAP** | Object snap on and off (`F3`). **Right-click it** for the snap-type checklist. **3D Snap** (`F4`) has a checklist of its own |
| **ORTHO** | Ortho constraint on and off (`F8`) |
| **GRID** | Drawing grid on and off |
| **POLAR** | Polar tracking on and off (`F10`). **Right-click it** for the increment and extra angles |
| **Plot scale** | Annotation-scale dropdown, e.g. `1" = 50'`. Same as `PLOTSCALE` |
| **Annotation scale** | Sets the scale that annotative objects are sized for, in model space and paper space. It never moves the view. A new drawing starts with AutoCAD's standard list. See [[Views and Navigation]] |
| **MULTI** | Multi Selection: choose between objects that overlap where you click |
| **SEL** | Opens the Selection panel, which lists the selected entities so you can toggle each one |

---

## Help (F1)

Press **`F1`** anywhere to open the in-app **GoSurvey User Manual**. The window that opens depends
on context:

| Context | Page opened |
|---|---|
| Command bar showing suggestions | The page for the suggestion under the mouse, else the highlighted one |
| Hovering a ribbon button, flyout entry or status-bar control | That command's page, or the topic for the control |
| A command is running (or ran last) | That command's page |
| Otherwise | **Home** |

Aliases resolve to their command (`L` opens **LINE**). A command without its own page opens the
topic page that documents it, scrolled to its heading, or the [[Command Reference]].

Type in **Search the manual** above the page list to search every page, including the individual
command pages. All words must appear; pages with a word in the title come first. Press **Enter** to
open the top result. The page scrolls to the first match. Clear the box to return to the contents.

The bar above the page has **Back** and **Forward** (`Alt+←` / `Alt+→`), **Home**, and the page's place
in the manual (for example *Commands › LINE*). Each command page opens with a card listing the
command and, where they exist, its aliases, ribbon location and overview page.

![In-app user manual](wiki-img:20-in-app-wiki.png)

*The bundled wiki reader — sidebar navigation on the left, markdown content on the right. The same
content ships in `resources/wiki/` and syncs from the GitHub wiki.*

See [[Keyboard Shortcuts]] and [[Command Line]].

---

## Dialogs and panels

These open as separate windows.

| Window | Opened by |
|---|---|
| **GoSurvey User Manual** | `F1`, or `HELP` for a command-line reminder |
| **Options** | View → Settings… · `OPTIONS` / `OP` / `SETTINGS` |
| **Drawing Units** | `UNITS` / `UN` / `DDUNITS` |
| **Layer Manager** | `LAYER` / `LA` |
| **Text Style Manager** | `STYLE` / `ST` / `DDSTYLE`, or ribbon Text style flyout → *Manage Text Styles…* |
| **Create points** | `CREATEPOINTS` / `CRTPTS`, or ribbon Survey → Points |
| **Viewpoints — survey database** | `VIEWPOINTS` / `VWPTS` |
| **Import points** / **Export points** | `IMPORTPOINTS` / `EXPORTPOINTS` |
| **Point Groups** | Ribbon Survey → Groups |
| **Surfaces** | Ribbon Survey → Surfaces |
| **LSA Editor** | `LSAEDITOR` / `LSA`, or ribbon Survey → LSA Editor |
| **Quick Select** | `QUICKSELECT` / `QS` |
| **Selection panel** | Status bar **SEL** |
| **Align results** | Automatically, once `ALIGN` has pairs |
| **PDF Attach** | `PDFATTACH` / `PA` |
| **Page Setup Manager**, **Viewports**, **Move or Copy** | Right-click a layout tab |
| **Batch Plot** | Layout ribbon → Batch |
| **Right-click Customization** | Settings → User Preferences |
