# SURFCOVERAGE — Surface Coverage Map

**Aliases:** `COVERAGE`, `SURFACECOVERAGE`

**Ribbon:** Surface → Analyze → **Coverage Map**, or Survey → Analyze → **Coverage Map**

Shades TIN surface triangles by shot-density quality so office reviewers can immediately spot sparse interior pockets where the surface is guessing — and export those areas as closed boundaries for the next field visit.

## Quality metrics
- **Max Edge Length (default):** Longest 2D edge of each triangle (`Good <= 50 ft` / `15 m`, `Poor > 100 ft` / `30 m`).
- **Distance to Shot (Circumradius):** Exact maximum 2D distance from any point inside the triangle to its nearest surveyed vertex (`Good <= 30 ft` / `10 m`, `Poor > 60 ft` / `20 m`).
- **Triangle Area:** 2D plan-view triangle area (`Good <= 1,000 sq ft` / `100 sq m`, `Poor > 4,000 sq ft` / `400 sq m`).
- **Aspect Ratio:** Dimensionless quality ratio `R / (2r)` where `1.0` is equilateral and thin slivers rise past `5.0:1`.

## Workflow
1. Run `SURFCOVERAGE` (or click **Coverage Map**) to open the dockable **Surface Coverage Map** panel.
2. Choose a TIN surface, quality metric, and **Good / Poor** thresholds. **Exclude outer hull triangles** is enabled by default so perimeter slivers do not mask interior gaps.
3. Review the traffic-light shading (**Green** = Good, **Amber** = Marginal, **Red** = Poor) and live triangle count, area, and percentage summary.
4. Click **Place Legend Table** to insert a formatted CAD legend `CadTable`, or **Export Poor Boundaries** to merge contiguous poor triangles into closed 3D polylines on layer `S-COVERAGE-GAP` for stakeout or field pickup.
5. Closing the panel (or running `SURFCOVERAGE OFF`) removes the overlay and leaves the surface's original style untouched.

## Command-line usage
- `SURFCOVERAGE` — open the dockable Surface Coverage Map panel.
- `SURFCOVERAGE OFF` — clear the coverage overlay.
- `SURFCOVERAGE <surface>[, EDGE|DIST|AREA|ASPECT[, good[, poor[, INCLUDEHULL|EXCLUDEHULL]]]]` — activate coverage shading and log the report.
- `SURFCOVERAGE <surface>, LEGEND[, x, y]` — place a coverage legend table.
- `SURFCOVERAGE <surface>, EXPORT[, layer]` — export merged poor-area boundary polylines (default layer `S-COVERAGE-GAP`).
