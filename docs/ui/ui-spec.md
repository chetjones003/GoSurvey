# GoSurvey UI Specification

Target look and design contract for the Qt UI overhaul ([#1896](https://github.com/chetjones003/GoSurvey/issues/1896)).
Extends the existing single-table theme (`src/qt/QtTheme.hpp`, [ADR-0017](../adr/0017-qt-theme-colours-come-from-one-table.md)), `QtAccent`, and `CompactStyle` (`src/qt/CompactStyle.hpp`). No earlier ADR is overturned.

**Approved reference mockup (2026-12-21):** [`ui-mockup.png`](ui-mockup.png) · [`ui-mockup.html`](ui-mockup.html)

---

## 1. Type Scale (3 sizes and one micro label)

Font family: `Segoe UI` (fallbacks `Inter`, `Arial`). Use tabular figures (`tabular-nums`) for all coordinates, counts, and table numbers.

| Role | Size | Weight | Usage |
| --- | --- | --- | --- |
| **Caption** | `11 px` | 500–600 | Ribbon group labels, uppercase panel section headers (`0.08em` tracking), table headers, status bar text & coordinates, keycaps |
| **Body** | `12 px` | 400–600 | Buttons, ribbon items, inputs, dropdowns, tabs, tree/table rows, tooltips, toasts |
| **Title** | `13 px` | 600–700 | Panel/dock titles, selection header card title, document title, dialog headings *(Start page headings may step up to `16 px`, a dialog's one large title to `17 px`, and the Properties selection title to `14 px`)* |
| **Micro** | `10 px` | 600–700 | Labels inside a control only: ribbon panel captions, axis badges and the field names at the cursor |

---

## 2. Spacing & Corner Radius

- **4 px spacing grid:** use multiples of `4 px` (`4`, `8`, `12`, `16`). `CompactStyle` keeps `4 px` layout spacing, `6 px` panel margins and a `10 px` margin at a dialog's own edge. Icon-to-label gap: `6–8 px`.
- **One corner radius (`6 px`):** buttons, inputs, dropdowns, tabs, panels, cards, popups, tooltips, toasts, and floating bars all use `6 px`. Large cards (start page tiles, the ribbon tray, the floating command line) use `7–8 px`, and controls nested in a card `5 px`, so the corners stay concentric.
- **Windows** have the rounded corners Windows 11 gives them, custom-framed windows included.
  - *Exception:* micro-elements only (checkbox indicators, colour swatches, scrollbar thumbs, keycaps) use `3 px`; circular dots and radio indicators use `50%`.

---

## 3. Colour Tokens

All chrome colours come from `QtNeutral(dark, step)` (`@n1@`..`@n20@`) and `QtAccentFor(dark)` in `src/qt/QtTheme.hpp`, checked by `tools/check_qt_theme_tokens.py`.

| Surface / Role | Token (`dark/light`) | Notes |
| --- | --- | --- |
| Deepest chrome (title bar, ribbon tab bar, status bar, viewport bg) | `@n1/2@` | Viewport model background stays dark unless user overrides |
| Recessed input / doc tab strip / segmented track | `@n2/1@` | Inputs, search boxes, tree/table base |
| Panel / ribbon / dock surface | `@n3/1@` | Properties, Toolspace, ribbon body |
| Hover / active pill / header | `@n4/2@` – `@n5/3@` | Active segmented tab, hover states |
| Divider / control border / hover border | `@n5/4@`, `@n6/5@`, `@n8/8@` | 1 px hairline borders |
| Text: primary / secondary / muted (units, counts) / disabled | `@n19@`, `@n14/15@`, `@n11/12@`, `@n10/11@` | High contrast in both Dark and Light |
| **Amber accent** (active state & primary action only) | `@strong@`, `@fill@`, `@selection@`, `@edge@`, `@link@` | Active tab bar, active tool icon, checked drafting toggle fill + icon, focused input border, selection outline/grips, Undo link, and **one** primary filled button per dialog or floating bar. Never use amber decoratively. |

**Semantic & viewport colours** (outside the neutral table per ADR-0017):
- **Hover pre-highlight:** `#8fd3ff` outline + soft glow + compact tooltip (`Type · LAYER`).
- **Selection highlight:** `#f29b44` outline + subtle translucent fill/glow, square corner grips (dark fill, amber stroke), round midpoint grips (solid amber).
- **Success:** `#7fd1a0` (Dark) / `#1e7e45` (Light). **Destructive / close hover:** `#c42b1c`.

---

## 4. Controls

No stock/unstyled Qt controls (`QPushButton`, tab bars, tables, scrollbars) may remain in `src/qt/`.

- **Buttons:** secondary buttons use neutral surface, 1 px border, `6 px` radius, `24–28 px` height (`4 px 12 px` padding). Flat/icon buttons are transparent at rest and fill on hover. Primary action buttons use `@fill@` with high-contrast text.
- **Ribbon:** 6 tabs (**Home**, **Survey**, **Design**, **Annotate**, **View**, **Output**) with task-named groups (e.g. *Ground Data*, *Design*, *Draw*, *Modify*, *Layers*). Large buttons use `32 px` icons stacked over labels; small buttons use `20 px` icons with visible labels (no bare `16 px` icon grids). The **Layers** control shows a `12×12 px` colour swatch and the full layer name (no truncation), plus compact icon toggles for On/Off, Freeze, Lock, and `ByLayer` swatch.
- **Tabs & segmented controls:** ribbon and sheet tabs mark the active tab with a `2 px` amber bar. Document tabs use an active pill, amber modified dot, and close button. Panel view switchers (e.g. Toolspace `Project / Prospector / Settings`) use a segmented control track (`@n2/1@`) with an elevated active pill (`@n4/3@`).
- **Raised cards:** ribbon groups, dialog group boxes, Properties sections and the command line share one card (`QtCardRules`): a slight top-to-bottom gradient, a hairline border and a lighter top edge.
- **Dialogs:** use the app's cards, tabs and buttons (`DialogStyle`), never a per-dialog palette. Status text takes its colour from `QtSetTone` (`secondary`, `warning`, `error`, `good`).
- **Tables, trees & Properties:** `24–30 px` row height, subtle hover fill, `@selection@` active row, `11 px` semibold headers. Properties starts with a selection header card (icon tile, type and count), then one card per section with key-value rows; coordinates carry an X, Y or Z badge in the axis colour. A section with nothing to show is hidden. Toolspace includes a filter input and right-aligned object counts per tree node.
- **Inputs & colour fields:** `24–28 px` height, `6 px` radius, `@strong@` focus border. Colour values always render as a colour swatch + name (`ByLayer`, layer/colour name), never raw hex strings (`#00FFFF`).
- **Scrollbars:** `8 px` wide, transparent track, no step arrow buttons, `3 px` rounded thumb brightening on hover.
- **Status bar (`28–32 px`):** sheet tabs on the left with full names (horizontal scroll on overflow; never `SHEET…`), divider, compact drafting toggles (`16 px` icon + label; subtle amber tint and amber icon when on — no heavy amber boxes), annotation scale dropdown, and right-aligned coordinates (`N`, `E`, `Z` with units) + `Grid/Ground · CRS`.

---

## 5. Viewport & Signature Overlays

- **View chip:** single top-left pill (`Top · Orthographic · Wireframe ▾`) opening a menu; replaces the `[Model] [Top] [Orthographic] [2D Wireframe]` bracket labels.
- **Navigation strip:** compact top-right vertical icon bar (Zoom Extents, Zoom In, Zoom Out, Orbit, View Cube); replaces the compass cube.
- **Smooth navigation:** animated zoom and pan for mouse wheel, Zoom Extents, and Zoom Window. Hover pre-highlight and picking must stay within existing hover-pick time budgets.
- **Floating action bar:** appears above/near a selection with the 4–5 most relevant actions for that object type (primary action filled amber) plus overflow (`…`).
- **Command line:** one floating card at the bottom of the viewport. From the top: the log (`F2`), what the running command wants with its options as buttons, and the input. The card border is amber while the input has focus. Log text is coloured by meaning (typed, source, problem) without changing the text that is copied.
- **Prompt at the cursor:** one see-through line, without border or shadow: what the step wants and its values. It never repeats what the command line shows (name, icon, options, hints), except the options while the command line is hidden. It takes its light or dark colours from the drawing background, not from the theme.
- **Result toasts:** bottom-right transient pill above the command bar (e.g. `✓ Deleted 108 objects · Undo ×`), auto-dismissing without stealing focus.

---

## 6. Number Formatting

Always show units (styled in muted text), use fixed decimals per quantity, include thousands separators where appropriate, and **right-align** all numeric values in tables and property panels. Never display raw unformatted floats or `0 × 0` / mixed-decimal pairs.

| Quantity | Default Format | Example |
| --- | --- | --- |
| Coordinates (N, E), lengths, distances | 2 decimals + linear unit *(or drawing linear precision)* | `1,993,385.38`, `412.38 ft` |
| Elevations (Z) | 2 decimals + linear unit | `812.40 ft` |
| Area (linear² / land) | 2 decimals (`sq ft`, `m²`) · 4 decimals (`ac`, `ha`) | `10,214.62 sq ft` · `0.2345 ac` |
| Angles & bearings | DMS (or configured angular precision) | `N 89°58′12″ E` |
| Grades / slopes | 2 decimals `%` or 1-decimal ratio | `2.50%` · `3.0:1` |
| Lineweights | 2 decimals `mm` | `0.35 mm` |
| Counts & vertices | Integer with thousands separator | `1,284` |

---

## 7. Icon Rules (Step 2)

- **Format:** SVG only. All legacy raster PNGs in `resources/icons/` and generated `c3d_*` placeholders are removed once unreferenced.
- **Geometry:** drawn on a `20 px` grid (`24×24` viewBox) with a uniform `1.5 px` stroke, round caps and joins. Command icons are two-tone: `currentColor` for the subject and one accent for the part the command acts on, chosen by tool family in `SvgIconEngine.cpp`. Large ribbon buttons put the icon in a tinted tile coloured by its group. Amber (`@strong@`) still marks the active state.
- **Sizes:** `16 px` (status bar, panel headers, tree rows, title bar, inputs), `20 px` (small ribbon buttons, toolbars), `32 px` (large ribbon buttons). Must render crisply at **100%, 150%, and 200%** DPI scaling.
- **Source & licence:** generic UI and drafting actions come from **Tabler Icons** (MIT licence; recorded in Step 2). Survey/civil domain icons (points, surface, traverse, feature line, grading, alignment, profile, parcel, pipe network) are drawn in-house to match Tabler's exact `24×24` grid and `1.5 px` stroke.

---

## 8. Density & Verification (#1734)

Preserve all #1734 low-resolution rules: minimizable ribbon (`Ctrl+F1`), sheet tabs sharing the status bar row, compact dialogs fitting small screens, `820×540` minimum window size, and zero unreachable commands. Every UI PR in Steps 2–5 requires owner-approved screenshots in Dark and Light themes at:

- **`1366×728`** (standard laptop)
- **`1280×680`** (compact desktop)
- **`820×600`** (minimum window)
