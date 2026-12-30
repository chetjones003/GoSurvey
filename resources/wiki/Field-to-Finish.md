# Field-to-Finish

Field-to-Finish turns raw field codes on survey points into live 3D CAD linework, point symbols, expanded descriptions, and live TIN surface breaklines. Fixing a mis-coded point rebuilds the affected strings and linked surfaces automatically — in one undoable step.

---

## How it works

1. **Import or create survey points** with field codes in **Raw code** (`SurveyPoint::rawDescription`), for example `EP1 BEG`, `EP1`, `EP1 PC`, `EP1 PT`, `EP1 END`, `MH`, or `TREE 18 OAK`.
2. GoSurvey matches each code against the drawing's **Field Code Library** (`F2FLIBRARY`) and connects line-type codes in **ascending point-number order**.
3. Generated polylines and block symbols are ordinary CAD entities (`CadPolyline` and `CadBlockRef`) tagged with stable provenance keys (such as `EP:1@101` or `SYM:105:MH`). They snap, plot, export to DWG/DXF, and feed TIN surfaces like any other entity.
4. Edit a point's **Raw code**, **Elevation**, or coordinates in **Properties**, the **Point Table** (`VIEWPOINTS`), or the **Field Review** dock (`FIELDREVIEW`) to rebuild linework and linked surfaces live.

---

## Control code syntax

Field codes are **case-insensitive** (`ep1 beg` and `EP1 BEG` are identical). Control codes work in either **suffix** or **prefix** position:

| Control code | Alias | Meaning | Examples |
|---|---|---|---|
| `BEG` | `B` | Start a fresh line string (line codes also auto-start if no string is active) | `EP1 BEG`, `B EP1` |
| `END` | `E` | End the active line string after this shot | `EP1 END`, `E EP1` |
| `CLO` | `CLS`, `C` | Close the active line string back to its first shot and end it | `BLDG1 CLO`, `C BLDG1` |
| `PC` | — | Begin a circular arc; GoSurvey fits a true arc keeping **every surveyed shot and elevation** | `EP1 PC`, `PC EP1` |
| `PT` | — | End the circular arc at this shot | `EP1 PT`, `PT EP1` |
| `RECT` | — | Build a closed rectangle from 2 shots + width (`+`/R = right of travel, `-`/L = left) or 3 shots | `BLDG1 RECT 40`, `BLDG1 RECT L 40`, `BLDG1 RECT` |

> **Tip:** Single-letter shorthands (`B`, `E`, `C`) automatically yield if your library defines that letter as a feature code.

### String numbers, multi-code shots, and notes

- **String numbers:** Append digits to run parallel strings at the same time. `EP1`, `EP01`, `EP-1`, and `EP_1` all join the same string (`EP:1`), separate from `EP2`.
- **Multi-code shots:** Record multiple features on one shot separated by `/` or spaces — for example `EP1 END / TBC1 BEG` or `EP1 BEG TBC2 CLO`.
- **Trailing notes:** Non-code text after a feature code stays attached to the expanded description without creating bogus codes — for example `TREE 18 OAK` expands to `Tree 18 OAK`.

### True circular arcs (`PC` .. `PT`)

Between `PC` and `PT`, GoSurvey fits a circular arc in XY (exact 3-point circle for 3 shots; least-squares circle fit for 4+ shots) and computes exact sub-arc bulges between consecutive shots. Every surveyed shot remains a polyline vertex at its exact surveyed Z elevation so 3D breaklines stay faithful to field elevations.

### Automatic arcs (no `PC` / `PT` needed)

Crews often forget `PC` and `PT`. For codes whose **Auto arc** setting is on, GoSurvey looks for 3 or more shots in a row that lie on a circle and draws them as a true arc of that circle. The straight segments beside the curve stay straight.

| Auto arc | Use it for | How close each shot must be to the circle |
|---|---|---|
| **Off** | Buildings, fences, walls, toe and top of slope | Never fitted |
| **Hard edge** | Curb, pavement, walks | Within the arc tolerance (0.10 ft / 0.030 m) |
| **Soft edge** | Shoulder, gravel | Within 3 times the arc tolerance |

- **Which codes:** In the built-in library, `EP`, `TBC`, `BC`, `TC`, `FL`, `GUT`, `CL`, `DWY` and `SW` are **Hard edge**, `SHLD` is **Soft edge**, and every other code is **Off**. Change it per code in `F2FLIBRARY` or `F2FTEMPLATE`. Drawings and libraries saved before this feature keep every code **Off** until you switch it on.
- **`PC` and `PT` always win.** Shots between them are never refitted.
- **Compound and reverse curves** become one arc each.
- **Short curves:** Three shots always fit some circle, and so do four around an evenly cut corner. A curve that short must therefore also be tangent to the segments beside it. A string of only 3 shots stays straight; use `PC` and `PT` there.
- **Limits:** Shots more than 75 degrees apart around the centre, such as building corners, and curves too flat to tell from a straight line stay straight. A regular outline of 5 or more equal sides does lie on a circle; choose **Keep straight segments** for it. Set the tolerance and the smallest and largest radius (2 ft and 5000 ft) under **Thresholds** in Field Review.
- **Labels:** Each automatic arc gets a radius label, for example `R=50.00'`. Under **Arc labels** in `F2FLIBRARY`, choose **Off**, **Radius**, or **Radius, length, delta**. Labels are rebuilt with the linework and locked like it; `F2FDETACH` frees one to move or edit.
- **Review:** `FIELDREVIEW` lists each automatic arc with its largest miss. **Accept arc** keeps it and clears it from the list. **Keep straight segments** draws those shots straight, also after later rebuilds. To change your mind, click **Restore dismissed**, then **Draw the arc again**.

### Building squaring and `RECT` shape codes

Building shots rarely land on exact 90° angles, and crews often cannot reach all four corners.

- **Square up buildings:** For any line code with **Square corners** enabled (`BLDG` by default; toggle per code in `F2FLIBRARY` or `F2FTEMPLATE`), GoSurvey runs a global orthogonal least-squares fit on near-90° corners so rectangles, L/U/T buildings, and open building strings come out to exact 90° while intentional angled walls (such as 45° bay windows) stay untouched. Raw `SurveyPoint` coordinates never move — only the generated polyline moves.
- **Tolerances and flags:** By default, corners within **±5°** of 90° and moving **≤ 0.50 ft** (0.15 m) are squared. Corners **5°–15°** off 90° or exceeding the max corner move limit are flagged as **Out-of-square corner** in `FIELDREVIEW` and left at their surveyed positions rather than forced. Adjust both tolerances under **Thresholds** in Field Review.
- **Residual review & override:** `FIELDREVIEW` lists each squared building with its largest corner move, RMS move, and per-corner residuals. Click **Accept squared building** to clear it, or **Keep as surveyed** to leave that building at its raw shots across rebuilds (reversible via **Restore dismissed** → **Square building corners again**).
- **2-shot rectangle (`RECT <width>`):** Shoot two corners of one wall and add `RECT` plus the perpendicular width on either shot (works on any line code):
  - Positive width or `R` offsets **right of travel** (`BLDG1 BEG` → `BLDG1 RECT 40`, `BLDG1 RECT R 40`, `BLDG1 RECT 40R`, or `RECT 40 BLDG1`).
  - Negative width or `L` offsets **left of travel** (`BLDG1 RECT -40`, `BLDG1 RECT L 40`, `BLDG1 RECT 40L`, or `RECT L 40 BLDG1`).
- **3-shot rectangle (`RECT`):** Shoot two corners of one wall and a third shot on the opposite side with bare `RECT` (`BLDG1 BEG` → `BLDG1` → `BLDG1 RECT`); GoSurvey projects the perpendicular depth and closes all four exact-90° corners.

### Utility structures, gravity pipes, and structure tables

Turn manhole and catch-basin shots with rim and invert attributes into a drafted gravity utility network without typing `=` on a data collector (`=` is still accepted if pasted or imported).

- **Structure attributes:** Codes marked **Utility structure** (`MH` and `CB` by default; editable in `F2FLIBRARY` / `F2FTEMPLATE`) — or any point shot with explicit `RIM`, `INV`, or `DIP` attributes — create a utility structure:
  - **Rim:** uses the shot's surveyed Z by default, or `RIM 812.4` to override.
  - **Inverts:** `INV N 804.2 18RCP`, `INVN 804.2`, `INV1 804.2 N`, or measure-down from rim `DIP N 8.2 18RCP` (`rim - 8.2`). Compass directions (`N`, `NE`, `E`, `SE`, `S`, `SW`, `W`, `NW`) match each invert to the right connecting pipe automatically.
  - **Size & material:** `18RCP`, `12PVC`, `24CMP`, `15HDPE`, `18 RCP`, or `SIZE 18 MAT RCP`.
- **Connecting pipes:** Connect structures in the field by sharing a utility line string (`MH INV S 804.0 18RCP / STM1` → `CB INV N 803.2 / STM1`), numbering structures (`MH1` → `MH1`), adding `TO <pt#>` (`MH INV S 804.0 TO 102`), or in CAD via **`F2FCONNECTPIPE`** (`F2FCONNECTPIPE 101 102 18RCP` / `F2FCONNECTPIPE REMOVE 101 102`).
- **Drafted geometry & labels:** Each rebuild generates managed structure symbols (circular manhole / square catch basin unless your code specifies its own block), 3D invert-to-invert pipe polylines, downhill flow arrows, and slope/length/size/material MTEXT labels (`18" RCP · 125.4' @ 0.64%`). Detaching a pipe with `F2FDETACH` frees its arrow and label with it.
- **Live structure table (`F2FSTRUCTTABLE`):** Run `F2FSTRUCTTABLE [x y]` to place a model-space `CadTable` listing every structure, point #, rim, depth, inverts with compass direction & size/material, and outgoing pipe slopes. Editing any shot refreshes the table automatically.
- **Field Review checks:** `FIELDREVIEW` flags **Invert above rim**, **Reverse-slope pipe** (adverse grade, with one-click **Reverse pipe direction** on `F2FCONNECTPIPE` links), **Flat pipe** (0.00% slope), and **Missing invert** pipes.

### Trees from attribute codes, scaled symbols, and tree tables

Turn tree shots with diameter, species, canopy, and condition notes into scaled CAD symbols, dripline circles, labels, and a live tree inventory table.

- **Order-independent attributes:** Codes marked **Tree** (`TREE` by default; toggle in `F2FLIBRARY` / `F2FTEMPLATE`) parse attributes in any order — `TREE 18 OAK`, `TREE OAK 18`, `TREE 18" LO D20 GOOD`, `TREE 45CM PINE DEAD`, or multi-trunk `TREE 12+10+8 OAK` / `TREE 12/10 OAK`:
  - **Trunk DBH & units:** Bare numbers default to inches in imperial drawings and centimeters in metric drawings (`45CM` or `18IN`/`18"` overrides anytime). Multi-trunk stems compute ISA equivalent DBH ($\sqrt{\sum d_i^2}$).
  - **Species table:** Abbreviations (such as `LO` → `Live Oak`, `PN` → `Pine`, `CY` → `Cypress`) expand from the editable **Tree Species & Canopy** tab in `F2FLIBRARY` (saved with your library/project/user standard). Unknown species pass through unchanged.
  - **Height:** `HT25.1` is kept in the description and is not taken for a species. [[Commands/pointcloudpole]] writes it.
  - **Canopy / dripline circle:** Draws a managed dashed dripline circle from an explicit radius (`D20`, `DRIP 20`, `CAN 20`) or from the configurable **Canopy radius / DBH ratio** (default `1.0` ft radius per 1" DBH; set to `0` for explicit driplines only).
  - **Condition tags:** Optional `GOOD`, `FAIR`, `POOR`, `DEAD`/`SNAG`, `DECLINING`, `PROTECTED`, `HERITAGE`, `REMOVE`, or `COND <note>`.
- **Scaled symbols & labels:** Auto-creates deciduous (`F2F_TREE`) and conifer (`F2F_TREE_CONIFER`) symbols scaled linearly to trunk DBH (or scales your code's custom `blockName`) plus centered upright MTEXT labels (`18" Live Oak`, `12"+10" Oak (Dead)`). Main survey-point labels are hidden by default on tree shots to avoid overlap; toggle **Show tree labels** and **Show main point labels on tree shots** independently in `F2FLIBRARY` → **Tree Species & Canopy** to show either, both, or neither. Detaching a tree symbol with `F2FDETACH` frees its canopy circle and label together.
- **Live tree table (`F2FTREETABLE`):** Run `F2FTREETABLE [x y]` (`TREETABLE`) to place a model-space `CadTable` listing Pt #, Species, DBH / Trunks (including ISA equivalent DBH for multi-trunk trees), Canopy, and Condition. Editing any shot refreshes the table automatically.

---

## Live edit lock, detaching, and re-linking

Generated polylines and symbols are **locked against direct geometry edits** (`MOVE`, `ROTATE`, `SCALE`, `STRETCH`, `ERASE`, `TRIM`, grips) so manual drafting cannot silently fight live field codes.

- **`COPY`** is always allowed and produces an ordinary, detached CAD copy.
- **`F2FDETACH`** detaches the selected Field-to-Finish polyline(s), symbol(s) or arc label(s) into ordinary editable geometry and records their provenance keys so subsequent rebuilds leave them alone.
- **`F2FRELINK`** clears detached keys and rebuilds all managed linework from the survey points.
- **`F2FREBUILD`** (`FIELDTOFINISH`) forces an immediate rebuild even if auto-rebuild is turned off.

---

## Live breaklines and surfaces (`F2FSURFACE`)

Any line code marked **Breakline** in the Field Code Library automatically feeds live TIN surfaces:

- Run **`F2FSURFACE`** (`F2FGROUND`) — or click **Create / Link Surface** in `F2FLIBRARY` — to create (or link) a live TIN surface (`Existing Ground` by default) driven by Field-to-Finish ground points and breaklines.
- Open **Surface Properties → Definition** on any writable TIN surface to toggle:
  - **Include Field-to-Finish breaklines (live)**
  - **Include Field-to-Finish ground points (live)**
- Whenever you fix a point's raw code or elevation, the linework and linked TIN surface (plus contours and profiles) update together.

---

## Field Review panel (`FIELDREVIEW`)

Run **`FIELDREVIEW`** (`F2FREVIEW`) to open the dockable **Field Review** QA panel. After a CSV point import, GoSurvey opens it automatically when findings exist. To keep plenty of canvas room alongside the wider two-column dock, a docked **Properties** panel auto-hides when Field Review opens (you can reopen Properties anytime from the ribbon or View menu).

The panel uses a resizable two-column layout: search, category filter, and the grouped findings tree on the left, with the selected finding's inspector and anchored action bar on the right.

### Built-in checks (unit-aware)

| Check | What it catches |
|---|---|
| **Unknown code** | Shots whose raw code is not in the active Field Code Library (suggests likely codes using edit distance and neighbouring shots on the same string) |
| **Auto-mapped code** | Informational notice whenever a remembered typo fix automatically mapped a raw field code on build or import, with one-click **Dismiss** (keep) or **Forget remembered mapping** |
| **Rod-height bust** | Consecutive line vertices jumping vertically past the configured threshold (default 15 ft / 5 m) |
| **Zig-zag / sequence** | Out-of-order shots causing a sharp reversal along a line string |
| **Crossing breaklines** | Two 3D breakline segments crossing in plan with an elevation mismatch |
| **Open BEG** | Line strings started with `BEG` that never received `END` or `CLO` |
| **Duplicate point** | Distinct shots within the horizontal tolerance (default 0.05 ft / 0.015 m) |
| **TIN surface spike** | Linked F2F surface vertices deviating sharply from surrounding neighbors (default 10 ft / 3 m) |
| **Fitted arc** | Arcs drawn without `PC` / `PT`, with the radius and the farthest shot from the circle, to accept or keep straight |
| **Squared building** | Buildings squared to exact 90° by least squares, with largest corner move and per-corner residuals, to accept or keep as surveyed |
| **Out-of-square corner** | Near-90° building corners outside the angle or max-move tolerance, flagged and left at their surveyed position |
| **Invert above rim** | Utility structure invert recorded higher than the structure's rim elevation |
| **Utility pipe slope** | Gravity utility pipe with a reverse (adverse) slope, flat 0.00% slope, or missing invert elevation |

### Typo-tolerant codes & remembered fixes

- **Case & trailing whitespace:** Leading/trailing spaces (such as `"EP "`) and lowercase codes (`ep1 beg`) are matched automatically.
- **Suggested codes:** When an unmatched code is selected in **Field Review** (or **Properties**), GoSurvey ranks likely intended codes using both **edit distance** (`EPP` → `EP`, `TCB` → `TBC`, `BULD` → `BLDG`) and **shot sequence context** (neighbouring shots immediately before and after on the same string).
- **Non-destructive overrides:** Applying a fix in Field Review stores the corrected code alongside the point so **`Raw code` (`rawDescription`) from the data collector is never overwritten**. **Properties** shows both the original `Raw code` and the active `Corrected code`.
- **Fix all in one step:** When the same mistyped base code appears on multiple shots (for example `EPP1` and `EPP2`), click **Fix all** to correct every matching shot in a single undoable step while preserving string numbers, control codes, and trailing notes.
- **Remembered typo fixes:** Leave **Remember for future imports** checked to save the mapping (`EPP → EP`) to your drawing, project, and user default library. Future imports into fresh drawings apply remembered mappings automatically and surface an **Auto-mapped code** notice in Field Review so nothing happens silently. Click **Fixes** in the Field Review toolbar anytime to review or delete remembered mappings.

### Fixing and dismissing findings

- Click any finding on the left to **zoom and highlight** the point or segment in the viewport (toggle **Auto-zoom** in the top bar anytime).
- Pick a one-click option under **Suggested fixes** (**Apply Suggested Fix**) or **Suggested codes**, or edit the shot's **Raw code** / **Elevation** directly and click **Apply Fix** (**Apply Shot Edit** when suggested fixes are present) to rebuild linework, surfaces, and checks in one undoable step.
- Click **Dismiss** on intentional field conditions (persisted with the drawing); click **Restore dismissed** at the bottom of the findings list to bring them back.
- Adjust tolerances anytime under **Thresholds** (a compact two-column drawer) or manage saved typo aliases under **Fixes** in the top bar.

---

## Code Library, Template Creator, and Spreadsheets

### Where libraries are stored

Each drawing stores its own embedded Field Code Library (undoable and saved inside the drawing). New drawings seed their library in order:

1. **Project library** saved inside the `.gsproj` file (**Save to project**)
2. **User default** saved in your GoSurvey profile (`gosurvey-field-codes.json`, **Save as user default**)
3. **Built-in GoSurvey Default** library

### In-app Template Creator (`F2FTEMPLATE`)

Run **`F2FTEMPLATE`** (`F2FTEMPLATES`, `CODETEMPLATE`) — or click **Template Creator…** in `F2FLIBRARY` — to build and test custom firm or project code template sets inside GoSurvey:

- **Starter presets:** Start from *GoSurvey Standard Topo*, *Roadway & Curb*, *Utilities & Drainage*, *Boundary & Control*, *Current Drawing*, or *Blank*.
- **Codes tab:** Edit codes, layers, colors, linetypes, full descriptions, breakline/3D flags, automatic arcs, point styles, and block symbols, with live validation for duplicate or blank codes and missing layers.
- **Live Code Tester tab:** Type sample field shots (such as `EP1 BEG PC` or `EP1 END / TREE 18 OAK`) to see the exact parsed actions, string keys, target layers, and expanded descriptions before going to the field.
- **Spreadsheets & Export tab:** Export your template set as **Excel (`.xlsx`)**, **Google Sheets (`.csv`)**, or **GoSurvey JSON (`.json`)**, import existing files, or open the bundled templates folder.

### Shipped Excel & Google Sheets templates

GoSurvey ships ready-to-edit spreadsheet templates in `resources/field-code-templates/` (open it directly from `F2FTEMPLATE → Open Templates Folder`):

- **`GoSurvey-Field-Code-Template.xlsx`** — Microsoft Excel workbook with `Field Codes` (frozen headers, filters, and dropdown validation for `Kind`, `Breakline`, `3D`, `Auto Arc`, `Square Corners`, `Utility Structure`, and `Tree`), `Instructions`, and `More Code Ideas`.
- **`GoSurvey-Field-Code-Template-Google-Sheets.xlsx`** — Google Sheets edition (`File → Import → Upload` in Google Sheets, then `File → Download → Microsoft Excel (.xlsx)` or `Comma Separated Values (.csv)`).
- **`GoSurvey-Field-Code-Template-Google-Sheets.csv`** — Direct UTF-8 CSV template for quick import into Google Sheets or GoSurvey.

### Importing third-party code libraries

In `F2FLIBRARY` or `F2FTEMPLATE`, click **Import…** (with **Merge** or **Replace**) to load:

- **GoSurvey Excel (`.xlsx`)** and **GoSurvey CSV (`.csv`)** templates
- **GoSurvey JSON (`.json`)** libraries
- **Carlson Field-to-Finish (`.fld`)** — delimited and `KEY=VALUE` / `[CODE]` block files
- **Civil 3D Figure Prefix Database (`.fdb_x`)**, **Linework Code Set (`.f2f_x`)**, and **Description Key Sets (`.xml`, `.csv`)**

---

## Raw observations & live HI / rod-height recompute (`IMPORTRW5`, `RAWDATA`)

Import Carlson SurvCE/SurvPC or TDS **`.rw5`** raw data with **`IMPORTRW5`** (or **Survey → Field-to-Finish → Import RW5**) to preserve setups, backsights, instrument heights (**HI**), rod heights (**HR**), angles, distances, traverse legs, and GNSS shots right inside the drawing alongside the reduced survey points.

- **Fix the cause, not each point:** Run **`RAWDATA`** (`RAWOBS`, `RAWEDITOR`) — or click **Raw Data…** from **Field Review** — to change a setup's **HI** or fix a **rod height (HR)** for one shot or a range of shots (for example *"rod went from 6.5 to 2.0 at shot 300..303"*).
- **Live recompute:** Affected survey points, downstream traverse setups, live 3D Field-to-Finish linework, and linked TIN surfaces recompute together in **one undoable step**.
- **Hand-edit protection:** Points you manually edited after import are preserved by default (flagged as **Hand-edited**) unless you check **Overwrite points hand-edited since import**.
- **Audit trail:** Every HI/HR change records the timestamp, user, original and new values, scope, and exact ΔE / ΔN / ΔZ / 3D movement per affected point, persisted with the drawing.

---

## Client CAD standards & multi-deliverable rebuild (`F2FSTANDARD`)

Run **`F2FSTANDARD`** (`F2FSWITCH`, `CLIENTSTANDARD`) — or click **Survey → Field-to-Finish → Client Standard** — to re-process the same survey points through a different code library or client CAD standard so one survey produces deliverables for multiple clients without touching point data:

- **Built-in & external standards:** Pick a built-in preset (*GoSurvey Standard (NCS / APWA)*, *State DOT / Highway Standard*, *Municipal / Utility Standard*, *ALTA / NSPS Land Title Standard*) or click **Load Standard File…** to load any GoSurvey (`.json`, `.xlsx`, `.csv`), Carlson (`.fld`), or Civil 3D (`.fdb_x`, `.f2f_x`, `.xml`) library.
- **Live impact preview:** Inspect every code's layer, linetype, block symbol, and point label style changes — plus any codes unmatched in the target standard — before applying.
- **Points stay untouched:** Point IDs, coordinates (N/E/Z), and `Raw code` (`rawDescription`) are never modified; only generated layers, linework, symbols, and styles update.
- **Hand-edited geometry policy:** Choose **Keep hand-edited (detached) geometry** (default) to preserve `F2FDETACH` edits, or **Reset & rebuild all** for a clean client deliverable.
- **In-place or side-by-side copy:** Click **Rebuild Current Drawing** (one undoable step) or **Save Copy as New Drawing…** to write a standalone `.dwg`/`.dxf` deliverable without altering your open drawing.

---

## Commands

| Command | Aliases | What it does |
|---|---|---|
| `F2FLIBRARY` | — | Open the drawing's Field-to-Finish Code Library dialog |
| `F2FTEMPLATE` | `F2FTEMPLATES`, `CODETEMPLATE` | Open the in-app Field-to-Finish Template Creator window |
| `F2FSTANDARD` | `F2FSWITCH`, `CLIENTSTANDARD` | Rebuild the drawing through another code library / client standard or save a side-by-side copy |
| `F2FREBUILD` | `FIELDTOFINISH` | Rebuild all live Field-to-Finish linework and symbols |
| `F2FDETACH` | — | Detach selected managed polylines/symbols into ordinary editable geometry |
| `F2FRELINK` | — | Clear detached keys and rebuild all managed Field-to-Finish geometry |
| `F2FSURFACE` | `F2FGROUND` | Create or link a live TIN surface driven by Field-to-Finish breaklines & ground points |
| `F2FSTRUCTTABLE` | `STRUCTTABLE`, `UTILITYTABLE` | Place a live model-space utility structure table (rim, depth, inverts, pipe slopes) |
| `F2FCONNECTPIPE` | `CONNECTPIPE`, `F2FPIPE` | Connect or disconnect a gravity utility pipe between two surveyed structures |
| `F2FTREETABLE` | `TREETABLE`, `F2FTREES` | Place a live model-space tree inventory table (point, species, DBH/trunks, canopy, condition) |
| `FIELDPHOTOS` | `PHOTOS`, `POINTPHOTOS`, `ATTACHPHOTOS` | Link field photos to survey points by filename or EXIF GPS, preview on hover, and view full-res images |
| `FIELDREPLAY` | `REPLAY`, `DAYREPLAY` | Open the dockable Field Day Replay timeline to animate shots in capture order with crew trail and gap markers |
| `FIELDREVIEW` | `F2FREVIEW` | Toggle the dockable Field Review QA panel |
| `IMPORTRW5` | `RW5IMPORT` | Import RW5 raw observations into the drawing with live HI/HR recompute |
| `RAWDATA` | `RAWOBS`, `RAWEDITOR`, `F2FRAW` | Open the Raw Observations Editor and HI/HR audit trail |

---

## Related

- [[Survey Points]]
- [[Point Groups and Surfaces]]
- [[Import and Export]]
- [[Command Reference]]
