# Surveyor Calculator (`Ctrl+8`)

GoSurvey includes a modeless **Surveyor Scientific & COGO Calculator** designed for live CAD and surveying work. Open or hide it at any time with **`Ctrl+8`** or by typing **`QUICKCALC`** (alias **`QC`**).

It supports both **Standard Algebraic (ALG)** and **Reverse Polish Notation (RPN)** entry, real **`DEG | RAD | GRAD`** trig modes, live **viewport OSNAP picks**, **1-click object property grabbing**, **3D vector math**, and surveyor unit conversions.

---

## Modes & Display

### Algebraic (`ALG`) vs. RPN (`RPN`)
Use the **`ALG | RPN`** segmented toggle at the top-left of the display:

- **ALG (Standard Scientific Calculator)**
  - Clean 2-line display: previous expression on top, editable entry/result below, and a **`=`** key.
  - Type full expressions such as `sin(45)*120`, `100*sin(45d30'30")`, `(12'-7 1/2") + 4.25`, or `(cen + cen + cen)/3` and press `Enter` or `=`.
  - After evaluating: typing a new digit or function starts a fresh entry automatically; typing `+`, `-`, `*`, `/`, or `^` chains directly onto the displayed result.
- **RPN (Reverse Polish Notation Stack)**
  - Expands the display to show the traditional **`LASTx`**, **`T`**, **`Z`**, **`Y`**, and **`X`** registers above the entry line, and switches the action key to **`ENTER`**.
  - Type a number and press **`Enter`** to push it onto **`X`** (shifting `X → Y → Z → T`) and clear the entry line.
  - Press **`+`**, **`-`**, **`*`**, or **`/`** on your keyboard (or click the key) to commit any pending input and immediately operate on `Y` and `X` (with classic `T`-replication and `LASTx` tracking).
  - Pressing **`Enter`** on an empty line duplicates **`X`**; pressing **`Backspace`** on an empty line drops **`X`**.
  - Click any visible register (`LASTx`, `T`, `Z`, `Y`, `X`) to insert its value into the entry line.

### Angle Modes (`DEG | RAD | GRAD`)
Switch between **Degrees (`DEG`)**, **Radians (`RAD`)**, and **Gradians / 400 gon (`GRAD`)** directly in the display bar. `SIN`, `COS`, `TAN`, `ASIN`, `ACOS`, `ATAN`, and `atan2` automatically honor the active angle mode.

### Calculator Settings (`⚙`)
Click the **`⚙`** button in the top-right of the display to open **Calculator Settings** (saved automatically across sessions):
- **Visible stack registers**: `1 (X)`, `2 (Y, X)`, `3 (Z, Y, X)`, or `4 (T, Z, Y, X)`
- **Show `LASTx` register in display**: on / off
- **Display decimals**: `Auto`, `2`, `3`, `4`, or `6` decimal places
- **Feet-inches rounding**: nearest `1/8"`, `1/16"`, or `1/32"`
- **Auto-parse DD.MMSS on Enter**: automatically convert `45.3030` → `45°30′30″` on `Enter`

---

## Live Drawing Tools & Snaps

### Action Toolbar
| Button | What it does |
|---|---|
| **`Pick Obj`** | Switches the viewport to the **select-objects pickbox cursor** (pausing active command rubber-banding without cancelling the command!). Click any drawing object to open a floating property card and grab its measurements directly into `X` or your expression |
| **`Dist/Brg`** | Pick 2 points in the drawing to compute horizontal distance, bearing (DMS), and grade `%` |
| **`3-Pt ∠`** | Pick 3 points (`Backsight → Occupied → Foresight`) to compute the turned horizontal angle right |
| **`Tape`** | Show or hide the scrollable calculation history tape (double-click any line to reuse its value) |
| **`Copy`** | Copy **`X`** (or current input) to the Windows clipboard |
| **`Send`** | Send **`X`** (or evaluate & send current input) straight into the active CAD command line |

### What `Pick Obj` Can Grab
| Object Type | Available Properties |
|---|---|
| **Circle** | Radius, Diameter, Circumference, Area, Center `[E, N, Z]` |
| **Arc** | Radius, Arc Length, Delta Angle (DMS + deg), Chord Length, Center `[E, N, Z]` |
| **Line** | Length (2D & 3D), Azimuth / Bearing (DMS + deg), Angle (CCW from +X), Grade `%`, Delta `[dE, dN, dZ]` |
| **Polyline** | Total Length, Area (sq ft + acres), Vertex Count |
| **Ellipse** | Major Radius, Minor Radius, Area, Center `[E, N, Z]` |
| **Block Insert** | Scale X / Y / Z, Rotation (deg), Insertion Pt `[E, N, Z]` |
| **Text / MText** | Plotted Height, Rotation (deg), Insertion Pt `[E, N, Z]` |
| **Survey Point** | Elevation (Z), Northing (N), Easting (E), Coordinates `[E, N, Z]` |

### Top Snap Row (`END`, `MID`, `CEN`, `INT`, `PER`, `SRV`, `NEA`, `PT`)
- Clicking any snap button immediately arms that **one-shot OSNAP** in the viewport.
- **In RPN mode**: the picked 3D point `[E, N, Z]` is pushed straight onto **`X`**, ready for native RPN vector math:
  - `Point + Point` · `Point - Point` · `Point * Scalar` · `Point / Scalar` · `+/-` (negate) · `√x` (3D vector length)
- **In ALG mode**: the picked `[E, N, Z]` vector literal is inserted directly at the cursor.
- You can also **type** expressions with snap tokens (like `(cen + cen + cen) / 3`) and press `Enter` — the calculator interactively prompts for each snap in the viewport and computes the result right inside the calculator.

---

## Dual-Shift Keypad & Surveyor Conversions

The keypad uses two color-coded shift keys (hover any key for a full tooltip):
- **`↰` Amber Shift** — activates the **gold legend above** each key
- **`↱` Cyan Shift** — activates the **blue legend at the bottom** of each key

| Category | Keys & Functions |
|---|---|
| **Feet-Inches** | Primary **`'`** and **`"`** keys, `↰ /` (on `.`), `↰ ␣` (on `⌫`) for clicking fractional feet-inches (e.g. `12' 7 1/2"`). On **`7`**: `↰ →FT-IN` (decimal feet → `12'-7 1/2"`), `↱ →DEC FT` (feet-inches → decimal feet) |
| **DMS Angles** | On **`8`**: `↰ HMS→` (DD.MMSS / `45-30-30` → decimal degrees), `↱ →HMS` (decimal degrees → DMS). On **`'`**: `↰ d`, `↱ -` |
| **US Survey & Intl Feet** | On **`9`**: `↰ →M US` / `↱ →US FT` (`1200/3937`). On **`4`**: `↰ →M INT` / `↱ →INT FT` (`0.3048`) |
| **Area** | On **`5`**: `↰ →ACRE` / `↱ →SQ FT` (`43,560`). On **`6`**: `↰ →HA` / `↱ →SQ M` (`10,000`) |
| **Grid ↔ Ground (CSF)** | On **`×`**: `↰ ×CSF` (Ground → Grid). On **`÷`**: `↰ ÷CSF` (Grid → Ground) using the drawing's active Combined Scale Factor |
| **Slopes & Grades** | On **`−`**: `↰ SLOPE%` (`H:V → %`), `↱ H:V` (`% → H:V`). On **`+`**: `↰ GRADE∠` (`% → vertical angle`), `↱ ∠→%` (`angle → %`) |
| **Memory & Stack** | `ENTER`/`=` (`↰ LASTx`, `↱ x<>y`), `ANS` (`↰ STO`, `↱ RCL`), `C` (`↰ CLR ALL`, `↱ R↓`), `⌫` (`↱ DROP`) |

---

## Step-by-Step Usage Examples

### Example 1 — Centroid of 3 Circles in RPN Mode → `CIRCLE`
1. Start `CIRCLE` (`C`) in the drawing and press **`Ctrl+8`** (switch calculator to **`RPN`**).
2. Click **`CEN`** → click Circle 1 (`X` now holds Center 1).
3. Click **`CEN`** → click Circle 2 → press **`+`** on your keyboard.
4. Click **`CEN`** → click Circle 3 → press **`+`**.
5. Type **`3`** → press **`/`** (`X` now holds the exact centroid `[E, N]`).
6. Click **`Send`** → the centroid is submitted directly as the new circle's center!

### Example 2 — Grab a Circle's Radius, Add `2'-6"`, and Draw a New Circle
1. While `CIRCLE` is asking for a radius (`Click edge for radius`), click **`Pick Obj`** in the calculator.
2. Notice the cursor switches to the **select-objects pickbox** and the rubber-band pauses. Click an existing circle.
3. Click **`Radius`** in the floating property card (e.g. `6.8559` pushes to `X`).
4. Type **`2'6"`** (or click `2`, `'`, `6`, `"`) and press **`+`** (in RPN) → `X` becomes `9.3559`.
5. Click **`Send`** → the new circle finishes with radius `9.3559`!

### Example 3 — Measure Distance Between Two Snapped Points in RPN
1. Click **`END`** → click Endpoint 1.
2. Click **`END`** → click Endpoint 2.
3. Press **`-`** (`X` now holds the delta vector `[dE, dN, dZ]`).
4. Click **`√x`** → `X` becomes the exact 3D distance!

### Example 4 — Convert a 4:1 Cut Slope to % Grade and Vertical Angle
1. Type **`4`** and press **`Enter`**.
2. Click **`↰`** then **`−`** (`SLOPE%`) → displays **`25.000%`**.
3. Click **`↰`** then **`+`** (`GRADE∠`) → displays **`14°02'10"`** (`14.0362°`).

---

## Related

[[Transparent Commands]] · [[Coordinate Input]] · [[Inquiry Commands]] · [[Keyboard Shortcuts]]
