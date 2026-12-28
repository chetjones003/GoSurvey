#pragma once

/// Drawing TABLE layout helpers (REQ-148). Header-only so Catch2 can cover cell geometry without GL.
/// CadTable is a first-class entity (D-2026-08-28-i): insertion, size, rotation, and cell strings.

#include <GoSurvey/Math/ray3d.hpp>
#include <GoSurvey/Math/ucs.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct CadTableCellRect {
  double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
};

/// Model-space TABLE. Local origin is the unrotated top-left (\ref insX, \ref insY). Local +X is
/// along the top edge; local +Y-down is toward the bottom edge. World (when \ref localYFlipped is
/// false):
///   wx = insX + lx * cos(r) + lyDown * sin(r)
///   wy = insY + lx * sin(r) - lyDown * cos(r)
/// When \ref localYFlipped is true the \c lyDown terms are negated so the body lies on the opposite
/// side of the top edge (needed after an odd number of reflections).
///
/// A table tipped out of plan (issue #1700) stores its plane's normal (\ref nx, \ref ny, \ref nz,
/// AutoCAD group 210; +Z in plan). Its insertion and angle are then in that plane's own
/// coordinates (the Arbitrary Axis frame of the normal) and \ref insZ is its elevation along the
/// normal, as for a tilted TEXT. In plan those coordinates are the drawing's.
/// A dynamic point table split into segments (one CadTable each). Rows added later get new segments.
struct CadPointTableSplit {
  std::uint64_t setId = 0;  ///< Shared by a split table's segments; 0 = not split.
  int firstRow = 0;         ///< This segment shows rows [firstRow, firstRow + maxRows) of the table's list.
  int maxRows = 0;          ///< Rows per segment; 0 = no limit.
  int stack = 0;            ///< Segments per stack when placing; 0 continues an imported set's spacing.
  bool tileAcross = true;   ///< Stacks run across (else down).
  double gap = 0.0;          ///< Between segments, in drawing units.
};

struct CadTable {
  double insX = 0.0;
  double insY = 0.0;
  double insZ = 0.0;
  double nx = 0.0, ny = 0.0, nz = 1.0;
  double width = 48.0;
  double height = 4.0;
  double rotationRad = 0.0;
  bool localYFlipped = false;
  int cols = 2;
  std::vector<std::string> cells;
  double plottedHeightInches = 0.125;
  std::string fontFamily;
  /// Table style name (REQ-475). Empty for tables made before table styles existed; they draw as Standard.
  std::string styleName;
  std::vector<double> columnWeights;
  std::vector<double> rowWeights;
  std::vector<double> rowTextHeightsInches;
  std::vector<double> cellTextHeightsInches;  // Optional native cell overrides in row-major order.
  std::vector<int> cellAlignments;            // The same for alignment: 1 (top left) to 9 (bottom right), 0 = the style's.
  bool mergeTitleRow = false;
  /// A table imported from a native AutoCAD DWG. Preserve its editable identity when writing R2018.
  bool nativeDwgTable = false;
  double styleMarginScale = 1.0;  // The style's cell margins times this: a DWG's sheet table takes them in sheet units.
  bool centerText = false;
  /// When true, data rows are filled from survey points; cell text must not be edited in place.
  bool surveyPointDataRows = false;
  /// A dynamic point table lists these points (in this order) and the current members of
  /// surveyPointGroups (then sorted by point number). Both empty for a static point table.
  std::vector<int> surveyPointIds;
  std::vector<std::string> surveyPointGroups;
  CadPointTableSplit pointSplit;
  int surveyPointPrecision = 4;
  /// Live surface-analysis legend link (REQ-516). Rows are refreshed from the referenced surface.
  std::uint64_t surfaceLegendForId = 0;
  std::string surfaceLegendKind;
  /// Live Field-to-Finish utility structure table (issue #1866). Rows refresh on F2F rebuilds.
  bool utilityStructureTable = false;
  /// Live Field-to-Finish tree inventory table (issue #1867). Rows refresh on F2F rebuilds.
  bool treeTable = false;
};

[[nodiscard]] inline bool CadTableIsDynamicPointTable(const CadTable& table) {
  return !table.surveyPointIds.empty() || !table.surveyPointGroups.empty();
}

[[nodiscard]] inline const char* CadTableDefaultTextAlignment(const CadTable& table, std::size_t row) {
  return table.centerText || table.surveyPointDataRows || (table.mergeTitleRow && row == 0)
      ? "Middle Center" : "Top Left";
}

[[nodiscard]] inline int CadTableRowCount(int cols, const std::vector<std::string>& cells) {
  if (cols <= 0)
    return 0;
  const int n = static_cast<int>(cells.size());
  return (n + cols - 1) / cols;
}

[[nodiscard]] inline int CadTableRowCount(const CadTable& t) {
  return std::max(1, CadTableRowCount(t.cols, t.cells));
}

[[nodiscard]] inline double CadTableHeightWorld(const CadTable& t, float modelUnitsPerPlottedInch) {
  return t.plottedHeightInches * std::max(modelUnitsPerPlottedInch, 1.e-6f);
}

/// A band boundary scaled to the current table size. Invalid/incomplete weights use equal bands.
[[nodiscard]] inline double CadTableBandBoundary(const std::vector<double>& weights, int bands,
                                               int boundary, double extent) {
  if (bands <= 0) return 0;
  boundary = std::clamp(boundary, 0, bands);
  if (weights.size() == static_cast<std::size_t>(bands)) {
    double total = 0, before = 0;
    bool valid = true;
    for (int i = 0; i < bands; ++i) {
      if (!std::isfinite(weights[i]) || weights[i] <= 0) { valid = false; break; }
      total += weights[i];
      if (i < boundary) before += weights[i];
    }
    if (valid && total > 0) return extent * before / total;
  }
  return extent * static_cast<double>(boundary) / static_cast<double>(bands);
}

/// Cell rectangle in local coordinates, with y increasing downwards. Covered title cells are empty.
[[nodiscard]] inline CadTableCellRect CadTableLocalCellRect(const CadTable& t, int index) {
  CadTableCellRect rect;
  const int rows = CadTableRowCount(t);
  if (t.cols <= 0 || index < 0 || index >= rows * t.cols) return rect;
  const int row = index / t.cols, column = index % t.cols;
  if (t.mergeTitleRow && row == 0 && column != 0) return rect;
  rect.x0 = CadTableBandBoundary(t.columnWeights, t.cols, column, t.width);
  rect.x1 = t.mergeTitleRow && row == 0 ? t.width :
      CadTableBandBoundary(t.columnWeights, t.cols, column + 1, t.width);
  rect.y0 = CadTableBandBoundary(t.rowWeights, rows, row, t.height);
  rect.y1 = CadTableBandBoundary(t.rowWeights, rows, row + 1, t.height);
  return rect;
}

/// The plotted text height of cell \p index: its own, then its row's, then \p styleHeight.
[[nodiscard]] inline double CadTableCellTextHeight(const CadTable& t, std::size_t index, double styleHeight) {
  if (index < t.cellTextHeightsInches.size() && t.cellTextHeightsInches[index] > 0.0)
    return t.cellTextHeightsInches[index];
  const std::size_t row = t.cols > 0 ? index / static_cast<std::size_t>(t.cols) : 0;
  return row < t.rowTextHeightsInches.size() && t.rowTextHeightsInches[row] > 0.0 ? t.rowTextHeightsInches[row]
                                                                                  : styleHeight;
}

/// Middle Center in \ref CadTable::cellAlignments: keeps text off the lines of a table that has no style.
inline constexpr int kCadTableMiddleCenter = 5;

/// The stored colour cell \p index of a surface legend stands for, or nullptr. Such a cell is drawn filled with
/// that colour in place of its text.
[[nodiscard]] inline const std::string* CadTableLegendSwatch(const CadTable& t, std::size_t index) {
  if (t.surfaceLegendForId == 0 || t.cols != 3 || index < 3 || index % 3 != 2 || index >= t.cells.size()) return nullptr;
  const std::string& cell = t.cells[index];
  return cell.size() == 7 && cell[0] == '#' ? &cell : nullptr;
}

/// The alignment of cell \p index: its own, then \p styleAlignment.
[[nodiscard]] inline std::string CadTableCellAlignment(const CadTable& t, std::size_t index, const std::string& styleAlignment) {
  static constexpr const char* kNames[] = {"Top Left", "Top Center", "Top Right", "Middle Left", "Middle Center",
                                           "Middle Right", "Bottom Left", "Bottom Center", "Bottom Right"};
  const int own = index < t.cellAlignments.size() ? t.cellAlignments[index] : 0;
  return own >= 1 && own <= 9 ? kNames[own - 1] : styleAlignment;
}

/// The table-local Y of cell \p r's top edge as the cell's text reads, and of its bottom edge. Rows run
/// down from the top edge, or up from it when \ref CadTable::localYFlipped (AutoCAD's flow direction
/// "up", which MIRROR gives; issue #1700): the text still reads upright.
[[nodiscard]] inline double CadTableCellTextTop(const CadTable& t, const CadTableCellRect& r) {
  return t.localYFlipped ? r.y1 : r.y0;
}
[[nodiscard]] inline double CadTableCellTextBottom(const CadTable& t, const CadTableCellRect& r) {
  return t.localYFlipped ? r.y0 : r.y1;
}

/// \p t as a view at \p factor times the drawing's scale shows it, grown from its insertion. A Civil point table
/// keeps its plotted size in every viewport, as Civil labels do; any other table is drawn as it is. \p scaled holds
/// the resized copy, when there has to be one.
[[nodiscard]] inline const CadTable& CadTableAsDrawn(const CadTable& t, double factor, CadTable& scaled) {
  if (!t.surveyPointDataRows || factor == 1.0 || !(factor > 0.0) || !std::isfinite(factor))
    return t;
  scaled = t;
  scaled.width *= factor;
  scaled.height *= factor;
  return scaled;
}

/// True when \p t is tipped out of plan (issue #1700).
[[nodiscard]] inline bool CadTableTilted(const CadTable& t) { return !(t.nx == 0.0 && t.ny == 0.0 && t.nz == 1.0); }

/// The axes of \p t's plane through the origin (world axes in plan).
[[nodiscard]] inline ucs::Ucs CadTablePlaneAxes(const CadTable& t) {
  ucs::Ucs u;
  if (CadTableTilted(t) &&
      ucs::FromNormal({0.0, 0.0, 0.0}, {static_cast<double>(t.nx), static_cast<double>(t.ny), static_cast<double>(t.nz)}, &u))
    return u;
  return ucs::Ucs{};
}

/// A point of \p t's plane (plane coordinates \p x, \p y) where it stands in the drawing.
[[nodiscard]] inline ray3d::Vec3 CadTablePlaneToLocal(const CadTable& t, double x, double y) {
  if (!CadTableTilted(t))
    return {x, y, static_cast<double>(t.insZ)};
  return ucs::UcsToWorld(CadTablePlaneAxes(t), {x, y, static_cast<double>(t.insZ)});
}

/// A drawing displacement read in \p t's plane coordinates (and along its normal, \p pz).
inline void CadTablePlaneDelta(const CadTable& t, double dx, double dy, double dz, double* px, double* py, double* pz) {
  if (!CadTableTilted(t)) {
    *px = dx;
    *py = dy;
    *pz = dz;
    return;
  }
  const ucs::Ucs u = CadTablePlaneAxes(t);
  const ray3d::Vec3 d{dx, dy, dz};
  *px = ray3d::Dot(d, u.xAxis);
  *py = ray3d::Dot(d, u.yAxis);
  *pz = ray3d::Dot(d, u.zAxis);
}

/// A table-local point (\p lx along the top edge, \p lyDown toward the bottom) in plane coordinates.
inline void CadTableLocalToPlane(const CadTable& t, double lx, double lyDown, double* px, double* py) {
  if (!px || !py)
    return;
  const double c = std::cos(t.rotationRad);
  const double s = std::sin(t.rotationRad);
  const double ly = t.localYFlipped ? -lyDown : lyDown;
  *px = t.insX + lx * c + ly * s;
  *py = t.insY + lx * s - ly * c;
}

/// A table-local point where it stands in the drawing, in 3D (in its plane when tilted).
[[nodiscard]] inline ray3d::Vec3 CadTableLocalToPoint3(const CadTable& t, double lx, double lyDown) {
  double px = 0.0, py = 0.0;
  CadTableLocalToPlane(t, lx, lyDown, &px, &py);
  return CadTablePlaneToLocal(t, px, py);
}

/// A table-local point in plan: where it stands, seen from above (its plane coordinates in plan).
inline void CadTableLocalToWorld(const CadTable& t, double lx, double lyDown, double* wx, double* wy) {
  if (!wx || !wy)
    return;
  CadTableLocalToPlane(t, lx, lyDown, wx, wy);
  if (CadTableTilted(t)) {
    const ray3d::Vec3 q = CadTablePlaneToLocal(t, *wx, *wy);
    *wx = q.x;
    *wy = q.y;
  }
}

/// Where the text of cell \p r starts as the table shows from above: the top-left corner of the cell
/// as its text reads, moved \p inset into it, and the direction its row shows (\p rot). For a table in
/// plan at any angle, rows running either way, and for a tilted one (issue #1700).
inline void CadTableCellPlanTextTop(const CadTable& t, const CadTableCellRect& r, double inset, double* x, double* y,
                                    double* rot) {
  const ray3d::Vec3 a = CadTableLocalToPoint3(t, r.x0, r.y0), b = CadTableLocalToPoint3(t, r.x0, r.y1);
  const ray3d::Vec3 e = CadTableLocalToPoint3(t, r.x0 + 1.0, r.y0);
  double dx = e.x - a.x, dy = e.y - a.y;
  const double len = std::hypot(dx, dy);
  dx = len > 1e-9 ? dx / len : 1.0;
  dy = len > 1e-9 ? dy / len : 0.0;
  const bool aIsTop = (a.x - b.x) * -dy + (a.y - b.y) * dx >= 0.0;  // further up the page, across the row
  const ray3d::Vec3& top = aIsTop ? a : b;
  *x = top.x + inset * (dx + dy);
  *y = top.y + inset * (dy - dx);
  *rot = std::atan2(dy, dx);
}

/// Lays a tilted \p t flat where it shows from above (a sheet, a block's content): its insertion
/// where its top-left stands, its angle the plan direction its top edge shows, its normal +Z.
inline void CadTableFlattenToPlan(CadTable& t) {
  if (!CadTableTilted(t))
    return;
  const ray3d::Vec3 p = CadTableLocalToPoint3(t, 0.0, 0.0);
  const ray3d::Vec3 q = CadTableLocalToPoint3(t, 1.0, 0.0);
  const ray3d::Vec3 down = CadTableLocalToPoint3(t, 0.0, 1.0);  // the body's side of the top edge
  t.nx = 0.0;
  t.ny = 0.0;
  t.nz = 1.0;
  t.insX = p.x;
  t.insY = p.y;
  t.insZ = p.z;
  if (std::hypot(q.x - p.x, q.y - p.y) > 1e-9)
    t.rotationRad = std::atan2(q.y - p.y, q.x - p.x);
  // Seen from above a plane facing down is mirrored: keep the body on the side it shows.
  const double s = std::sin(static_cast<double>(t.rotationRad)), c = std::cos(static_cast<double>(t.rotationRad));
  const double bodyAlong = (down.x - p.x) * s - (down.y - p.y) * c;  // > 0: the unflipped side
  if (std::fabs(bodyAlong) > 1e-9 && (bodyAlong > 0.0) == t.localYFlipped)
    t.localYFlipped = !t.localYFlipped;
}

/// A plan point in table-local coordinates. For a table in plan only: a tilted table has no plan
/// inverse (it may stand edge-on), so callers test it through its corners.
inline void CadTableWorldToLocal(const CadTable& t, double wx, double wy, double* lx, double* lyDown) {
  if (!lx || !lyDown)
    return;
  const double dx = wx - t.insX;
  const double dy = wy - t.insY;
  const double c = std::cos(t.rotationRad);
  const double s = std::sin(t.rotationRad);
  *lx = dx * c + dy * s;
  const double ly = dx * s - dy * c;
  *lyDown = t.localYFlipped ? -ly : ly;
}

/// Corners in world: 0 = top-left, 1 = top-right, 2 = bottom-right, 3 = bottom-left.
inline void CadTableWorldCorner(const CadTable& t, int corner, double* wx, double* wy) {
  const double w = std::max(t.width, 1.0e-3);
  const double h = std::max(t.height, 1.0e-3);
  double lx = 0.0;
  double ly = 0.0;
  switch (corner) {
  case 1:
    lx = w;
    break;
  case 2:
    lx = w;
    ly = h;
    break;
  case 3:
    ly = h;
    break;
  default:
    break;
  }
  CadTableLocalToWorld(t, lx, ly, wx, wy);
}

inline void CadTableWorldAabb(const CadTable& t, double* mnX, double* mnY, double* mxX, double* mxY) {
  if (!mnX || !mnY || !mxX || !mxY)
    return;
  double x = 0.0, y = 0.0;
  CadTableWorldCorner(t, 0, &x, &y);
  *mnX = *mxX = x;
  *mnY = *mxY = y;
  for (int i = 1; i < 4; ++i) {
    CadTableWorldCorner(t, i, &x, &y);
    *mnX = std::min(*mnX, x);
    *mxX = std::max(*mxX, x);
    *mnY = std::min(*mnY, y);
    *mxY = std::max(*mxY, y);
  }
}

/// Equal-width, equal-height cells filling [boxMinX, boxMaxX] x [boxMinY, boxMaxY].
/// Row 0 is the top of the box (larger Y). Used for axis-aligned legacy annotation tables.
inline void CadTableLayoutCells(double boxMinX, double boxMinY, double boxMaxX, double boxMaxY, int cols,
                                const std::vector<std::string>& cells, std::vector<CadTableCellRect>* out) {
  if (!out)
    return;
  out->clear();
  if (cols <= 0)
    return;
  const int rows = std::max(1, CadTableRowCount(cols, cells));
  const double x0 = std::min(boxMinX, boxMaxX);
  const double x1 = std::max(boxMinX, boxMaxX);
  const double y0 = std::min(boxMinY, boxMaxY);
  const double y1 = std::max(boxMinY, boxMaxY);
  const double w = std::max(x1 - x0, 1.0e-3);
  const double h = std::max(y1 - y0, 1.0e-3);
  const double cw = w / static_cast<double>(cols);
  const double rh = h / static_cast<double>(rows);
  const int n = rows * cols;
  out->resize(static_cast<size_t>(n));
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      CadTableCellRect cell;
      cell.x0 = x0 + static_cast<double>(c) * cw;
      cell.x1 = cell.x0 + cw;
      cell.y1 = y1 - static_cast<double>(r) * rh;
      cell.y0 = cell.y1 - rh;
      (*out)[static_cast<size_t>(r * cols + c)] = cell;
    }
  }
}

/// World AABB of each cell (unrotated local layout mapped through the table's insertion/rotation).
inline void CadTableLayoutWorldCells(const CadTable& t, std::vector<CadTableCellRect>* out) {
  if (!out)
    return;
  out->clear();
  if (t.cols <= 0)
    return;
  const int rows = CadTableRowCount(t);
  const int n = rows * t.cols;
  out->resize(static_cast<size_t>(n));
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < t.cols; ++c) {
      const auto local = CadTableLocalCellRect(t, r * t.cols + c);
      const double lx0 = local.x0, ly0 = local.y0;
      const double cw = local.x1 - local.x0, rh = local.y1 - local.y0;
      double x00 = 0.0, y00 = 0.0, x10 = 0.0, y10 = 0.0, x01 = 0.0, y01 = 0.0, x11 = 0.0, y11 = 0.0;
      CadTableLocalToWorld(t, lx0, ly0, &x00, &y00);
      CadTableLocalToWorld(t, lx0 + cw, ly0, &x10, &y10);
      CadTableLocalToWorld(t, lx0, ly0 + rh, &x01, &y01);
      CadTableLocalToWorld(t, lx0 + cw, ly0 + rh, &x11, &y11);
      CadTableCellRect cell;
      cell.x0 = std::min(std::min(x00, x10), std::min(x01, x11));
      cell.x1 = std::max(std::max(x00, x10), std::max(x01, x11));
      cell.y0 = std::min(std::min(y00, y10), std::min(y01, y11));
      cell.y1 = std::max(std::max(y00, y10), std::max(y01, y11));
      (*out)[static_cast<size_t>(r * t.cols + c)] = cell;
    }
  }
}

[[nodiscard]] inline int CadTableVisibleCharCount(std::string_view s) {
  int best = 0;
  int n = 0;
  for (unsigned char c : s) {
    if (c == '\n') {
      best = std::max(best, n);
      n = 0;
      continue;
    }
    if ((c & 0xC0) != 0x80)
      ++n;
  }
  return std::max(best, n);
}

/// Glyph width as a fraction of text height (wider than average so TTF text stays inside the cell).
inline constexpr double kCadTableEmPerHeight = 0.78;
/// Horizontal padding on each side of a cell, in text-heights.
inline constexpr double kCadTableCellPadXEm = 0.45;
/// Row height as a multiple of text height (leading + padding).
inline constexpr double kCadTableRowToText = 1.60;

[[nodiscard]] inline double CadTableEstimatedTextWidth(std::string_view s, double textHeightWorld) {
  const double h = std::max(textHeightWorld, 1.0e-6);
  const int n = std::max(1, CadTableVisibleCharCount(s));
  return static_cast<double>(n) * h * kCadTableEmPerHeight;
}

/// Size the axis-aligned box so equal-width columns and equal-height rows contain the cell strings
/// at the table's plotted height. Grows from insertion (top-left); does not move `insX`/`insY`.
/// When Civil column widths are absent, distribute the table width by each column's widest cell.
inline void CadTableFitColumnWeightsFromContent(CadTable* t, double modelUnitsPerPlottedInch) {
  if (!t || t->cols <= 0)
    return;
  const int rows = CadTableRowCount(*t);
  if (rows <= 0)
    return;
  const double mupi = modelUnitsPerPlottedInch > 1.e-6f ? modelUnitsPerPlottedInch : 1.f;
  std::vector<double> widest(static_cast<size_t>(t->cols), 0.0);
  for (int row = 0; row < rows; ++row) {
    const double rowHeightInches = row < static_cast<int>(t->rowTextHeightsInches.size()) ?
        t->rowTextHeightsInches[static_cast<size_t>(row)] : t->plottedHeightInches;
    const double textHeightWorld = rowHeightInches * mupi;
    for (int column = 0; column < t->cols; ++column) {
      if (t->mergeTitleRow && row == 0 && column != 0)
        continue;
      const std::size_t index = static_cast<size_t>(row * t->cols + column);
      if (index >= t->cells.size())
        break;
      widest[static_cast<size_t>(column)] = std::max<double>(
          widest[static_cast<size_t>(column)], CadTableEstimatedTextWidth(t->cells[index], textHeightWorld));
    }
  }
  const double pad = t->plottedHeightInches * mupi * kCadTableCellPadXEm * 2.0;
  t->columnWeights.clear();
  for (double width : widest)
    t->columnWeights.push_back(std::max(width + pad, 1.0));
}

inline void CadTableFitToContent(CadTable* t, float modelUnitsPerPlottedInch) {
  if (!t || t->cols <= 0)
    return;
  const double hText = CadTableHeightWorld(*t, modelUnitsPerPlottedInch);
  const double padX = hText * kCadTableCellPadXEm * 2.0;
  double maxInner = hText;
  for (const std::string& cell : t->cells)
    maxInner = std::max(maxInner, CadTableEstimatedTextWidth(cell, hText));
  const int rows = CadTableRowCount(*t);
  t->width = std::max(static_cast<double>(t->cols) * (maxInner + padX), 1.0e-3);
  t->height = std::max(static_cast<double>(rows) * hText * kCadTableRowToText, 1.0e-3);
}

[[nodiscard]] inline bool CadTableContainsLocal(const CadTable& t, double wx, double wy, double tol) {
  if (CadTableTilted(t)) {
    // Its plan outline where it stands (issue #1700): inside, or within tol of an edge (a sliver
    // when it stands edge-on).
    const double w = std::max(t.width, 1.0e-3), h = std::max(t.height, 1.0e-3);
    const double lxs[4] = {0.0, w, w, 0.0}, lys[4] = {0.0, 0.0, h, h};
    ray3d::Vec3 q[4];
    for (int i = 0; i < 4; ++i)
      q[i] = CadTableLocalToPoint3(t, lxs[i], lys[i]);
    double sign = 0.0;
    bool inside = true;
    for (int i = 0; i < 4; ++i) {
      const ray3d::Vec3& a = q[i];
      const ray3d::Vec3& b = q[(i + 1) % 4];
      const double vx = b.x - a.x, vy = b.y - a.y, len2 = vx * vx + vy * vy;
      const double u = len2 > 1e-18 ? std::clamp(((wx - a.x) * vx + (wy - a.y) * vy) / len2, 0.0, 1.0) : 0.0;
      if (std::hypot(wx - (a.x + u * vx), wy - (a.y + u * vy)) <= tol)
        return true;
      const double cross = vx * (wy - a.y) - vy * (wx - a.x);
      if (std::fabs(cross) < 1e-12)
        continue;
      if (sign != 0.0 && sign * cross < 0.0)
        inside = false;
      sign = cross;
    }
    return inside && sign != 0.0;
  }
  double lx = 0.0, ly = 0.0;
  CadTableWorldToLocal(t, wx, wy, &lx, &ly);
  const double w = std::max(t.width, 1.0e-3);
  const double h = std::max(t.height, 1.0e-3);
  return lx >= -tol && lx <= w + tol && ly >= -tol && ly <= h + tol;
}

/// Row-major cell index, or -1 if the point is outside the table.
[[nodiscard]] inline int CadTableHitCell(const CadTable& t, double wx, double wy) {
  if (t.cols <= 0 || CadTableTilted(t))  // a tilted table's cells are edited in plan (issue #1700)
    return -1;
  double lx = 0.0, ly = 0.0;
  CadTableWorldToLocal(t, wx, wy, &lx, &ly);
  const double w = std::max(t.width, 1.0e-3);
  const double h = std::max(t.height, 1.0e-3);
  if (lx < 0.0 || lx > w || ly < 0.0 || ly > h)
    return -1;
  const int rows = CadTableRowCount(t);
  int c = 0;
  int r = 0;
  while (c + 1 < t.cols && lx >= CadTableBandBoundary(t.columnWeights, t.cols, c + 1, w)) ++c;
  while (r + 1 < rows && ly >= CadTableBandBoundary(t.rowWeights, rows, r + 1, h)) ++r;
  if (t.mergeTitleRow && r == 0) return 0;
  return r * t.cols + c;
}

/// True when \p cellIndex is a survey-point data cell (not title/header) on a linked point table.
[[nodiscard]] inline bool CadTableCellIsSurveyPointData(const CadTable& t, int cellIndex) {
  if (!t.surveyPointDataRows || t.cols <= 0 || cellIndex < 0) return false;
  const int rows = CadTableRowCount(t);
  if (rows <= 0) return false;
  const int row = cellIndex / t.cols;
  const int firstDataRow = t.mergeTitleRow ? 2 : 1;
  return row >= firstDataRow && row < rows;
}

inline void CadTableExpandWidthForColumnWeights(CadTable* t) {
  if (!t || t->cols <= 0 || t->columnWeights.size() != static_cast<std::size_t>(t->cols)) return;
  double sum = 0.0;
  for (double weight : t->columnWeights) sum += weight;
  if (sum > t->width) t->width = sum;
}

/// Recompute column weights for point tables when layout metadata is missing.
inline void CadTableEnsurePointTableLayout(CadTable* t, float modelUnitsPerPlottedInch) {
  if (!t || t->cols <= 0) return;
  if (t->columnWeights.size() != static_cast<std::size_t>(t->cols))
    CadTableFitColumnWeightsFromContent(t, modelUnitsPerPlottedInch);
}

[[nodiscard]] inline CadTable CadTableFromAxisAlignedBox(double boxMinX, double boxMinY, double boxMaxX,
                                                         double boxMaxY, int cols,
                                                         std::vector<std::string> cells, double insZ,
                                                         double plottedHeightInches, std::string fontFamily) {
  CadTable t;
  t.insX = std::min(boxMinX, boxMaxX);
  t.insY = std::max(boxMinY, boxMaxY);
  t.insZ = insZ;
  t.width = std::max(std::fabs(boxMaxX - boxMinX), 1.0e-3);
  t.height = std::max(std::fabs(boxMaxY - boxMinY), 1.0e-3);
  t.cols = cols;
  t.cells = std::move(cells);
  t.plottedHeightInches = plottedHeightInches;
  t.fontFamily = std::move(fontFamily);
  return t;
}

/// Moves \p t by a plan displacement (and \p dz up), in its plane's coordinates when tilted.
inline void CadTableTranslate(CadTable* t, double dx, double dy, double dz = 0.0) {
  if (!t)
    return;
  double px = 0.0, py = 0.0, pz = 0.0;
  CadTablePlaneDelta(*t, dx, dy, dz, &px, &py, &pz);
  t->insX += px;
  t->insY += py;
  t->insZ += pz;
}

inline void CadTableRotateAround(CadTable* t, double bx, double by, double rad) {
  if (!t)
    return;
  const double c = std::cos(rad);
  const double s = std::sin(rad);
  const double dx = t->insX - bx;
  const double dy = t->insY - by;
  t->insX = bx + dx * c - dy * s;
  t->insY = by + dx * s + dy * c;
  t->rotationRad += rad;
}

inline void CadTableScaleAround(CadTable* t, double bx, double by, double sc) {
  if (!t)
    return;
  t->insX = bx + sc * (t->insX - bx);
  t->insY = by + sc * (t->insY - by);
  t->width = std::max(t->width * sc, 1.0e-3);
  t->height = std::max(t->height * sc, 1.0e-3);
  t->plottedHeightInches = std::max(t->plottedHeightInches * sc, 1.0e-6);
}

inline void CadTableReflectAcrossLine(CadTable* t, double ax, double ay, double bx, double by) {
  if (!t)
    return;
  auto reflect = [&](double* px, double* py) {
    const double vx = bx - ax;
    const double vy = by - ay;
    const double len2 = vx * vx + vy * vy;
    if (len2 < 1.0e-18)
      return;
    const double wx = *px - ax;
    const double wy = *py - ay;
    const double proj = (wx * vx + wy * vy) / len2;
    const double qx = ax + proj * vx;
    const double qy = ay + proj * vy;
    *px = 2.0 * qx - *px;
    *py = 2.0 * qy - *py;
  };
  double tlx = 0.0, tly = 0.0, trx = 0.0, try_ = 0.0, blx = 0.0, bly = 0.0;
  CadTableLocalToWorld(*t, 0.0, 0.0, &tlx, &tly);
  CadTableLocalToWorld(*t, std::max(t->width, 1.0e-3), 0.0, &trx, &try_);
  CadTableLocalToWorld(*t, 0.0, std::max(t->height, 1.0e-3), &blx, &bly);
  reflect(&tlx, &tly);
  reflect(&trx, &try_);
  reflect(&blx, &bly);
  t->insX = tlx;
  t->insY = tly;
  t->width = std::max(std::hypot(trx - tlx, try_ - tly), 1.0e-3);
  t->height = std::max(std::hypot(blx - tlx, bly - tly), 1.0e-3);
  t->rotationRad = std::atan2(try_ - tly, trx - tlx);
  t->localYFlipped = !t->localYFlipped;
}
