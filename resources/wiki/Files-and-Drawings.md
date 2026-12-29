# Files and Drawings

---

## DWG drawing files

GoSurvey drawings are saved as **DWG** files. GoSurvey stores its survey-specific document data
inside the DWG alongside the CAD entities, so a GoSurvey drawing remains one file.

One DWG drawing holds:

- CAD geometry — lines, polylines, circles, arcs, ellipses, hatches, meshes
- Annotations — text, MTEXT, dimensions
- The layer table with colours, linetypes, lineweights, and transparency
- The **survey point database**, including raw descriptions and label styles
- **Point groups** and **surfaces**
- **Paper layouts**, their page setups, and their viewports
- Text styles, plot scale, and insertion units
- PDF underlay references

Use **File → Export DXF…** when you need a text-based, diffable interchange file.

---

## Drawing tabs

GoSurvey opens on Start without an active drawing. After you create or open one, drawings appear as
tabs above the viewport (`Drawing 1`, `Drawing 2`, `+`). The first new drawing is named `Drawing 1`.

**Each tab is a completely independent document.** Geometry, layers, survey points, paper layouts,
plot scale, and undo history are all per-tab. Switching tabs switches all of it.

Tabs can be hidden with **Settings → Display → Display File Tabs**.

---

## Projects

A project keeps a job's drawings, survey points, PDFs and scans in one folder, with one coordinate system.

Choose **New project** on the Start page to create one. Only the name is required:

| On the New Project form | What it does |
|---|---|
| **Name**, **Job number**, **Client**, **Location** | Say what the job is. Clients and locations from your other projects are offered as you type |
| **Save in** | The folder the project's own folder is created in. It starts at the folder of your last project |
| **Settings from** | Copies the settings of an earlier project, or starts from the standard ones |
| **Coordinates** | Type part of a coordinate system's name or code and pick it from the list. Clear the field to choose later |
| **Units** | Follow the coordinate system you pick. A note appears if you change them to something else |
| **Bring in what you already have** | Drop or browse for DWG drawings, CSV or TXT point files, PDFs and scans. Each one says what will happen to it |

Files are copied, and the points in a point file are added to the project's shared points; the originals are only read.
A point file shows its first point, so you can check that the northing and easting are the right way round and change
the column order if not. A point number already used for a different point gets a new number, so both are kept; an exact repeat of a
point is left out. A drawing in
another coordinate system or unit is converted as it is copied. If a file cannot come in, untick it or fix it.

If anything fails while the project is being created, nothing is left behind and the form keeps what you typed.
Change the job number, client or location later under **Details** in [[Commands/projectsettings]].

Every drawing of a project shows the same points, but **each drawing keeps its own point styles, label styles and
label positions**. Restyling a point in one drawing leaves the others as they are. A drawing knows a
shared point by its number, so if the point is renumbered while a drawing is closed, that drawing shows it in the
default style.

Opening a project shows its **Home** page. No drawing is created, and the project stays open until you close
its Home tab.

| On the Home page | What it does |
|---|---|
| **Drawings** | Click a card to open the drawing. **New drawing** and **Add existing…** add one to the project. Right-click a card for **Show in folder** |
| **Needs attention** | Lists what could cause trouble later, with its fix: **Save** unsaved changes, **Find…** or **Remove** a missing file, **Copy in** files outside the project folder, **Add…** files found in the folder |
| **Turnovers** | Every past turnover, compared with the files as they are now: **Still current**, or which files changed since. **Show** opens the folder with its ZIP file; see [[Commands/turnover]] |
| **Survey points** | Opens the points every drawing shares, or imports more from a point file |
| **Files** | The project's PDFs, point clouds and other files. Click a count to list them |
| **Open folder**, **Settings…**, **Share…**, **Create turnover** | Open the project folder, [[Commands/projectsettings]], [[Commands/packproject]] and [[Commands/turnover]] |

To send the whole project to a coworker, choose **Share…**. It makes one `.gspack` file that they double-click
to open the project; see [[Commands/packproject]] and [[Commands/openpack]]. Double-clicking a project's
`.gsproj` file opens it too.

**Remove** only takes a missing file off the project's list; nothing on disk is deleted. **Find…** copies the
file you choose to the place the project expects it.

Closing the Home tab closes the project's drawings first and asks about unsaved changes. **Cancel** keeps the
project open. While someone else has the project open, it opens read-only and its Home page says so.

---

## New, Open, Save

| Action | How | Behaviour |
|---|---|---|
| **New** | File → New | Opens the **New Drawing** chooser. Choose Blank Drawing or a template; the result opens in a new, active tab |
| **Open** | File → Open or `Ctrl+O` | Opens the selected DWG directly in a new, active tab, named after the file. Does not show the New Drawing chooser or replace what you are working on |
| **Save** | `Ctrl+S`, File → Save | Writes to the current path. With no path yet, the Save-As dialog opens first |
| **Save As** | File → Save As… | New name and location; the tab is renamed to the file stem and later saves go to the new path |
| **Save as Template** | File → Save as Template… | Saves reusable styles/settings, point-group rules, supported model/paper linework, and layout border blocks as a `.gst`; omits survey-point instances and non-linework objects, and does not change the drawing's path or saved state |

If another application holds the drawing open for writing, GoSurvey explains why the save
failed and identifies the application when Windows can report it. Close the drawing in the
other application or use **Save As** to save your changes to another path.

GoSurvey includes **automatic recovery saves (autosave)** enabled by default (every 5 minutes). Recovery copies are stored separately under `%APPDATA%\GoSurvey\autosave` so your `.dwg` files are never overwritten automatically. After an unexpected exit, GoSurvey offers to restore any unsaved drawings on the next launch (also accessible anytime via **File → Drawing Recovery…** or `DRAWINGRECOVERY`). Configure or disable autosave under **Settings → Files → Autosave**.

There is no recent-files list.

---

## Closing and unsaved changes

**File → Quit Application**, or the window close button.

If any tab has unsaved changes, an **Unsaved Changes** dialog appears listing them:

> *The following drawings have unsaved changes:*

| Button | Effect |
|---|---|
| **Save All & Close** | Saves every listed drawing, then exits |
| **Close Without Saving** | Discards the changes and exits |
| **Cancel** | Returns to the program |

The same prompt appears when an update is about to install, so an update can never take unsaved
work with it. Cancelling the save prompt cancels the update too — the verified installer stays on
disk for the next offer.

---

## Templates

The standalone **New Drawing** chooser offers **Blank Drawing** and `.gst` templates discovered in
the bundled and personal template folders. Selecting a template loads its content into a fresh
drawing tab; it does not modify the source template. If a project's Home page or one of its drawings is active,
creating a new drawing starts empty with that project's defaults and skips the standalone chooser.

Use **File → Save as Template…** to save reusable setup from the current drawing. Templates keep
layers and their linetypes, text and annotation styles, layouts and page setups, plot scale,
insertion units, and drawing settings. Model and paper geometry, survey points, and point groups
are left out. The save dialog starts in the personal template folder; a saved template is available
in the New Drawing chooser. A `.gst` is not opened with File → Open.

The startup workspace template is a separate setting. It is used for the startup workspace and is
not automatically listed in the New Drawing chooser.

**Settings → Files:**

> *Search paths, file locations, and startup template. GoSurvey loads a `.gst` template at startup;
> an empty Custom path uses the bundled `resources/default-template.gst` next to the executable.
> Preferences are saved in `%APPDATA%\GoSurvey\gosurvey-user.json`.*

| Control | What it does |
|---|---|
| **Startup template (.gst)** — Custom template path | Point at your own template |
| **Browse** | File dialog (Windows only in this build) |
| **Clear path (use bundled)** | Fall back to `resources/default-template.gst` |
| **Save startup preferences** | Writes `gosurvey-user.json` |

The dialog reports where the bundled template resolved to, or says it could not be found.

**To make your own template:** set up a drawing with your standard layers, text styles, layouts,
and page setups. Choose **File → Save as Template…**, then point the Startup template setting at
the saved `.gst` if you want it used for the startup workspace.

---

## Where files live

| Path | Contents |
|---|---|
| `%LOCALAPPDATA%\Programs\GoSurvey` | The installed program (since 0.7.5) |
| `%APPDATA%\GoSurvey` | `gosurvey-user.json`, `history.log`, and `autosave/` — user preferences, undo history log, and crash-recovery autosave files |
| Beside the executable — `resources/` | `default-template.gst`, `fonts/`, `hatches/`, `icons/`, `layouts/`, `linetypes/` |

Resources are resolved **relative to the executable**.

The 0.7.5 update moves an older Program Files installation to the per-user path above. Windows
asks once for permission to remove the protected old copy. Your settings and user data stay in
place; future updates do not need administrator approval.

---

## Version compatibility

GoSurvey **opens drawings saved by any older version**, converting them as it loads. The file on
disk is not modified until you save.

Two cases are called out in the update dialog before you accept an update:

- If the update **changes the drawing file format**, you are told that drawings saved afterwards
  cannot be opened by the version you have now.
- In the rare case an update genuinely **cannot open existing drawings**, that appears as a
  prominent warning with an explanation, so you can back up first or decline.

---

## Updates

GoSurvey checks for a newer version each time it opens. Nothing downloads or installs on its own.

**Settings → System → Updates:**

| Setting | Default | Effect |
|---|---|---|
| **Check for updates on startup** | On | Turn it off and GoSurvey makes no network requests at all |
| **Include beta releases** | Off | Turn on to receive pre-release builds |

The dialog reports the current version, and any version you have chosen to skip.

Choosing **Update Now** downloads the installer, verifies it against a SHA-256 published with the
release, prompts you to save open drawings, then installs and reopens GoSurvey. The installer is
not code-signed yet, so Windows will ask for permission.

Since 0.7.5, GoSurvey installs under `%LOCALAPPDATA%\Programs\GoSurvey`. The first update from a
Program Files installation explains this move before the release notes and asks once for Windows
permission to remove the protected old copy. Settings and user data stay in place, and later
updates do not need administrator approval.

Betas are published more often and are less tested than stable releases. They are real working
builds — they are also where problems get found.

---

## Panel layouts

Separate from drawings: **View → Layout ▸ Save current as…** stores the arrangement of panels as a
named `.ini` file, and **Switch to** recalls one. **View → Reset layout** restores the built-in
arrangement.

---

## Common problems

| Problem | Cause | Solution |
|---|---|---|
| Opening a drawing did not replace the current one | Open always uses a new tab, by design | Close the tab you no longer want |
| Work was lost after a crash | GoSurvey closed before you manually saved | Relaunch GoSurvey to open the **Drawing Recovery** dialog (or choose **File → Drawing Recovery…**) to restore the latest autosaved copy. Check **Settings → Files → Autosave** to verify autosave is enabled |
| A DWG will not open | The file may be damaged or use unsupported DWG content | Check the message and log; try opening a copy or importing through DXF |
| New drawings do not have my layers | No startup template is configured | Settings → Files → **Startup template (.gst)** |
| Preferences do not stick | `gosurvey-user.json` could not be written | *"Error: failed to write gosurvey-user.json (check directory permissions)"* — `%APPDATA%\GoSurvey` needs to be writable |
| An update prompt appeared mid-work | The startup check found a newer version | **Remind Me Later**, or turn the check off in Settings → System |

---

## Related

[[Import and Export]] · [[Settings and Options]] · [[Getting Started]] · [[Paper Space and Layouts]]
