# GoSurvey 0.8.84

## New in 0.8.84

### 3D modeling

- **Solid placement:** Typed elevations and tilted UCSs now work consistently.
- **Hollow solids:** Create hollow revolved solids and subtract stepped bores.
- **Solid picking:** Improved 2D Wireframe picking and SUBTRACT cutter selection.
- **Center snaps:** Snap to the center of solid rims.

### Drafting and editing

- **ORTHO:** Works better in orbited views, and guides no longer cover drawn lines.
- **Dynamic input:** What you type is preserved during viewport refreshes.

### Interface and performance

- **Refreshed look:** Updated the Start workspace, Settings, and window appearance.

## New in 0.8.66

### Drafting and editing

- **Exact distances:** Draw lines and polylines at exactly the distance you type.
- **Exact readings:** DIST, INVERSE and ID report exact values.

### Interface and performance

- **Fittings:** Work smoothly in drawings with many fittings.

## New in 0.8.64

### Files, import and export

- **Civil 3D alignments:** Import and edit supported alignments from DWG.
- **Surfaces:** Retain supported Civil 3D surface triangles and names and preserve visible faces in LandXML imports.
- **Scanned PDFs:** Recognize and review coordinates in scanned PDFs.
- **DWG export:** Preserve more drawing settings, tilted polylines, and supported native tables.

### Drafting and editing

- **Text and labels:** Edit text styles and MTEXT lists and reposition Civil 3D survey point labels with grips.
- **Grips and annotation:** Use more grip editing options, manage annotative scales, and select SHX text more accurately.
- **Object snap tracking:** Press F11 to turn on tracking and line up points with ones you have snapped to.
- **Fitting library:** Choose from 124 new Class 150 flanges.

### Sheets and plotting

- **PDF plots:** Plot PDF viewport borders and clipped text more accurately.

### Interface and performance

- **Command prompts:** Follow clearer cursor prompts and command-line options.

## New in 0.8.53

### Interface and performance

- **Large Windows text:** Fixed the Start page and What's New formatting at larger Windows text sizes.
- **Command matches:** Fuzzy command matches now appear on a solid theme-matched background.
- **Geolocation tools:** Icons are clearer, and the Online Map button reflects the selected map.
- **Ribbon buttons:** Buttons are larger and easier to select.

## New in 0.8.52

### Files, import and export

- **Dimensions:** More precise dimensions in DWG and editable dimensions in DXF.
- **Fittings:** Export fittings with their nested block definitions.
- **SHX text in PDFs:** Extract coordinates from PDFs containing SHX text.
- **Feature lines:** Import supported Civil 3D feature lines and edit them.
- **Civil 3D points:** Improved imports, annotation display, and save-failure messages.

### Interface and performance

- **Display settings:** Drawing display settings stay with each drawing.
- **Toolspace:** Polished Toolspace and editor controls in both themes.

---

## Drawing and layout

- Create view frames and sample lines along alignments, then generate plan and section sheets.
- Preview and export layouts to PDF with page setup offsets, centering, fit-to-paper scaling, and plot ratios.
- Manage paper layouts and viewports, including viewport scale and clipping.
- Save paper-space dimensions, points, splines, and raster images as native DWG objects.

## Survey, surfaces, and design

- Copy and paste survey points, with options for point-number conflicts and coordinate-system mismatches.
- Create and manage grading presets and groups, copy grading results, and edit feature-line elevations and grades.
- Create vertical design profiles along alignments and save them with the drawing.
- Create and edit alignments with transition spirals, stationing, grips, and design-criteria checks.
- Import LandXML survey points, TIN surfaces, and feature lines, with unit conversion when units are known.

## Drafting and drawing exchange

- Use additive click and box selection, live text and PDF transforms, and magnetic snaps.
- Set model-space annotation scale without changing the viewport zoom.
- Use DIMALIGNED and DIMLINEAR with the active dimension style.
- Run CUT from the ribbon, context menu, Ctrl+X, or command line; Undo restores cut objects.
- Open and save R2010 or R2018 DWG files with improved support for layouts, viewports, and drawing data.

## Editor and startup

- See clearer input focus, command history, selection feedback, and PDF workflow guidance in the editor and panels.
- The start screen shows update-checking progress before an available update is offered.

See the [0.8.84 release notes](https://github.com/chetjones003/GoSurvey/releases/tag/v0.8.84) for the full list of changes.
