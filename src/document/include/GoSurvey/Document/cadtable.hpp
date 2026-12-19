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
  float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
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
  float gap = 0.f;          ///< Between segments, in drawing units.
};

struct CadTable {
  float insX = 0.f;
  float insY = 0.f;
  float insZ = 0.f;
  float nx = 0.f, ny = 0.f, nz = 1.f;
  float width = 48.f;
  float height = 4.f;
  float rotationRad = 0.f;
  bool localYFlipped = false;
  int cols = 2;
  std::vector<std::string> cells;
  float plottedHeightInches = 0.125f;
  std::string fontFamily;
  /// Table style name (REQ-475). Empty for tables made before table styles existed; they draw as Standard.
  std::string styleName;
  std::vector<float> columnWeights;
  std::vector<float> rowWeights;
  std::vector<float> rowTextHeightsInches;
  std::vector<float> cellTextHeightsInches;  // Optional native cell overrides in row-major order.
  bool mergeTitleRow = false;
  /// A table imported from a native AutoCAD DWG. Preserve its editable identity when writing R2018.
  bool nativeDwgTable = false;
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

[[nodiscard]] inline float CadTableHeightWorld(const CadTable& t, float modelUnitsPerPlottedInch) {
  return t.plottedHeightInches * std::max(modelUnitsPerPlottedInch, 1.e-6f);
}

/// A band boundary scaled to the current table size. Invalid/incomplete weights use equal bands.
[[nodiscard]] inline float CadTableBandBoundary(const std::vector<float>& weights, int bands,
                                               int boundary, float extent) {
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
    if (valid && total > 0) return static_cast<float>(extent * before / total);
  }
  return extent * static_cast<float>(boundary) / static_cast<float>(bands);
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

/// The table-local Y of cell \p r's top edge as the cell's text reads, and of its bottom edge. Rows run
/// down from the top edge, or up from it when \ref CadTable::localYFlipped (AutoCAD's flow direction
/// "up", which MIRROR gives; issue #1700): the text still reads upright.
[[nodiscard]] inline float CadTableCellTextTop(const CadTable& t, const CadTableCellRect& r) {
  return t.localYFlipped ? r.y1 : r.y0;
}
[[nodiscard]] inline float CadTableCellTextBottom(const CadTable& t, const CadTableCellRect& r) {
  return t.localYFlipped ? r.y0 : r.y1;
}

/// True when \p t is tipped out of plan (issue #1700).
[[nodiscard]] inline bool CadTableTilted(const CadTable& t) { return !(t.nx == 0.f && t.ny == 0.f && t.nz == 1.f); }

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
inline void CadTablePlaneDelta(const CadTable& t, float dx, float dy, float dz, float* px, float* py, float* pz) {
  if (!CadTableTilted(t)) {
    *px = dx;
    *py = dy;
    *pz = dz;
    return;
  }
  const ucs::Ucs u = CadTablePlaneAxes(t);
  const ray3d::Vec3 d{dx, dy, dz};
  *px = static_cast<float>(ray3d::Dot(d, u.xAxis));
  *py = static_cast<float>(ray3d::Dot(d, u.yAxis));
  *pz = static_cast<float>(ray3d::Dot(d, u.zAxis));
}

/// A table-local point (\p lx along the top edge, \p lyDown toward the bottom) in plane coordinates.
inline void CadTableLocalToPlane(const CadTable& t, float lx, float lyDown, float* px, float* py) {
  if (!px || !py)
    return;
  const float c = std::cos(t.rotationRad);
  const float s = std::sin(t.rotationRad);
  const float ly = t.localYFlipped ? -lyDown : lyDown;
  *px = t.insX + lx * c + ly * s;
  *py = t.insY + lx * s - ly * c;
}

/// A table-local point where it stands in the drawing, in 3D (in its plane when tilted).
[[nodiscard]] inline ray3d::Vec3 CadTableLocalToPoint3(const CadTable& t, float lx, float lyDown) {
  float px = 0.f, py = 0.f;
  CadTableLocalToPlane(t, lx, lyDown, &px, &py);
  return CadTablePlaneToLocal(t, px, py);
}

/// A table-local point in plan: where it stands, seen from above (its plane coordinates in plan).
inline void CadTableLocalToWorld(const CadTable& t, float lx, float lyDown, float* wx, float* wy) {
  if (!wx || !wy)
    return;
  CadTableLocalToPlane(t, lx, lyDown, wx, wy);
  if (CadTableTilted(t)) {
    const ray3d::Vec3 q = CadTablePlaneToLocal(t, *wx, *wy);
    *wx = static_cast<float>(q.x);
    *wy = static_cast<float>(q.y);
  }
}

/// Where the text of cell \p r starts as the table shows from above: the top-left corner of the cell
/// as its text reads, moved \p inset into it, and the direction its row shows (\p rot). For a table in
/// plan at any angle, rows running either way, and for a tilted one (issue #1700).
inline void CadTableCellPlanTextTop(const CadTable& t, const CadTableCellRect& r, float inset, float* x, float* y,
                                    float* rot) {
  const ray3d::Vec3 a = CadTableLocalToPoint3(t, r.x0, r.y0), b = CadTableLocalToPoint3(t, r.x0, r.y1);
  const ray3d::Vec3 e = CadTableLocalToPoint3(t, r.x0 + 1.f, r.y0);
  double dx = e.x - a.x, dy = e.y - a.y;
  const double len = std::hypot(dx, dy);
  dx = len > 1e-9 ? dx / len : 1.0;
  dy = len > 1e-9 ? dy / len : 0.0;
  const bool aIsTop = (a.x - b.x) * -dy + (a.y - b.y) * dx >= 0.0;  // further up the page, across the row
  const ray3d::Vec3& top = aIsTop ? a : b;
  *x = static_cast<float>(top.x + inset * (dx + dy));
  *y = static_cast<float>(top.y + inset * (dy - dx));
  *rot = static_cast<float>(std::atan2(dy, dx));
}

/// Lays a tilted \p t flat where it shows from above (a sheet, a block's content): its insertion
/// where its top-left stands, its angle the plan direction its top edge shows, its normal +Z.
inline void CadTableFlattenToPlan(CadTable& t) {
  if (!CadTableTilted(t))
    return;
  const ray3d::Vec3 p = CadTableLocalToPoint3(t, 0.f, 0.f);
  const ray3d::Vec3 q = CadTableLocalToPoint3(t, 1.f, 0.f);
  const ray3d::Vec3 down = CadTableLocalToPoint3(t, 0.f, 1.f);  // the body's side of the top edge
  t.nx = 0.f;
  t.ny = 0.f;
  t.nz = 1.f;
  t.insX = static_cast<float>(p.x);
  t.insY = static_cast<float>(p.y);
  t.insZ = static_cast<float>(p.z);
  if (std::hypot(q.x - p.x, q.y - p.y) > 1e-9)
    t.rotationRad = static_cast<float>(std::atan2(q.y - p.y, q.x - p.x));
  // Seen from above a plane facing down is mirrored: keep the body on the side it shows.
  const double s = std::sin(static_cast<double>(t.rotationRad)), c = std::cos(static_cast<double>(t.rotationRad));
  const double bodyAlong = (down.x - p.x) * s - (down.y - p.y) * c;  // > 0: the unflipped side
  if (std::fabs(bodyAlong) > 1e-9 && (bodyAlong > 0.0) == t.localYFlipped)
    t.localYFlipped = !t.localYFlipped;
}

/// A plan point in table-local coordinates. For a table in plan only: a tilted table has no plan
/// inverse (it may stand edge-on), so callers test it through its corners.
inline void CadTableWorldToLocal(const CadTable& t, float wx, float wy, float* lx, float* lyDown) {
  if (!lx || !lyDown)
    return;
  const float dx = wx - t.insX;
  const float dy = wy - t.insY;
  const float c = std::cos(t.rotationRad);
  const float s = std::sin(t.rotationRad);
  *lx = dx * c + dy * s;
  const float ly = dx * s - dy * c;
  *lyDown = t.localYFlipped ? -ly : ly;
}

/// Corners in world: 0 = top-left, 1 = top-right, 2 = bottom-right, 3 = bottom-left.
inline void CadTableWorldCorner(const CadTable& t, int corner, float* wx, float* wy) {
  const float w = std::max(t.width, 1.e-3f);
  const float h = std::max(t.height, 1.e-3f);
  float lx = 0.f;
  float ly = 0.f;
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

inline void CadTableWorldAabb(const CadTable& t, float* mnX, float* mnY, float* mxX, float* mxY) {
  if (!mnX || !mnY || !mxX || !mxY)
    return;
  float x = 0.f, y = 0.f;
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
inline void CadTableLayoutCells(float boxMinX, float boxMinY, float boxMaxX, float boxMaxY, int cols,
                                const std::vector<std::string>& cells, std::vector<CadTableCellRect>* out) {
  if (!out)
    return;
  out->clear();
  if (cols <= 0)
    return;
  const int rows = std::max(1, CadTableRowCount(cols, cells));
  const float x0 = std::min(boxMinX, boxMaxX);
  const float x1 = std::max(boxMinX, boxMaxX);
  const float y0 = std::min(boxMinY, boxMaxY);
  const float y1 = std::max(boxMinY, boxMaxY);
  const float w = std::max(x1 - x0, 1.e-3f);
  const float h = std::max(y1 - y0, 1.e-3f);
  const float cw = w / static_cast<float>(cols);
  const float rh = h / static_cast<float>(rows);
  const int n = rows * cols;
  out->resize(static_cast<size_t>(n));
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      CadTableCellRect cell;
      cell.x0 = x0 + static_cast<float>(c) * cw;
      cell.x1 = cell.x0 + cw;
      cell.y1 = y1 - static_cast<float>(r) * rh;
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
      const float lx0 = local.x0, ly0 = local.y0;
      const float cw = local.x1 - local.x0, rh = local.y1 - local.y0;
      float x00 = 0.f, y00 = 0.f, x10 = 0.f, y10 = 0.f, x01 = 0.f, y01 = 0.f, x11 = 0.f, y11 = 0.f;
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
inline constexpr float kCadTableEmPerHeight = 0.78f;
/// Horizontal padding on each side of a cell, in text-heights.
inline constexpr float kCadTableCellPadXEm = 0.45f;
/// Row height as a multiple of text height (leading + padding).
inline constexpr float kCadTableRowToText = 1.60f;

[[nodiscard]] inline float CadTableEstimatedTextWidth(std::string_view s, float textHeightWorld) {
  const float h = std::max(textHeightWorld, 1.e-6f);
  const int n = std::max(1, CadTableVisibleCharCount(s));
  return static_cast<float>(n) * h * kCadTableEmPerHeight;
}

/// Size the axis-aligned box so equal-width columns and equal-height rows contain the cell strings
/// at the table's plotted height. Grows from insertion (top-left); does not move `insX`/`insY`.
/// When Civil column widths are absent, distribute the table width by each column's widest cell.
inline void CadTableFitColumnWeightsFromContent(CadTable* t, float modelUnitsPerPlottedInch) {
  if (!t || t->cols <= 0)
    return;
  const int rows = CadTableRowCount(*t);
  if (rows <= 0)
    return;
  const float mupi = modelUnitsPerPlottedInch > 1.e-6f ? modelUnitsPerPlottedInch : 1.f;
  std::vector<float> widest(static_cast<size_t>(t->cols), 0.f);
  for (int row = 0; row < rows; ++row) {
    const float rowHeightInches = row < static_cast<int>(t->rowTextHeightsInches.size()) ?
        t->rowTextHeightsInches[static_cast<size_t>(row)] : t->plottedHeightInches;
    const float textHeightWorld = rowHeightInches * mupi;
    for (int column = 0; column < t->cols; ++column) {
      if (t->mergeTitleRow && row == 0 && column != 0)
        continue;
      const std::size_t index = static_cast<size_t>(row * t->cols + column);
      if (index >= t->cells.size())
        break;
      widest[static_cast<size_t>(column)] = std::max(
          widest[static_cast<size_t>(column)], CadTableEstimatedTextWidth(t->cells[index], textHeightWorld));
    }
  }
  const float pad = t->plottedHeightInches * mupi * kCadTableCellPadXEm * 2.f;
  t->columnWeights.clear();
  for (float width : widest)
    t->columnWeights.push_back(std::max(width + pad, 1.f));
}

inline void CadTableFitToContent(CadTable* t, float modelUnitsPerPlottedInch) {
  if (!t || t->cols <= 0)
    return;
  const float hText = CadTableHeightWorld(*t, modelUnitsPerPlottedInch);
  const float padX = hText * kCadTableCellPadXEm * 2.f;
  float maxInner = hText;
  for (const std::string& cell : t->cells)
    maxInner = std::max(maxInner, CadTableEstimatedTextWidth(cell, hText));
  const int rows = CadTableRowCount(*t);
  t->width = std::max(static_cast<float>(t->cols) * (maxInner + padX), 1.e-3f);
  t->height = std::max(static_cast<float>(rows) * hText * kCadTableRowToText, 1.e-3f);
}

[[nodiscard]] inline bool CadTableContainsLocal(const CadTable& t, float wx, float wy, float tol) {
  if (CadTableTilted(t)) {
    // Its plan outline where it stands (issue #1700): inside, or within tol of an edge (a sliver
    // when it stands edge-on).
    const float w = std::max(t.width, 1.e-3f), h = std::max(t.height, 1.e-3f);
    const float lxs[4] = {0.f, w, w, 0.f}, lys[4] = {0.f, 0.f, h, h};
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
  float lx = 0.f, ly = 0.f;
  CadTableWorldToLocal(t, wx, wy, &lx, &ly);
  const float w = std::max(t.width, 1.e-3f);
  const float h = std::max(t.height, 1.e-3f);
  return lx >= -tol && lx <= w + tol && ly >= -tol && ly <= h + tol;
}

/// Row-major cell index, or -1 if the point is outside the table.
[[nodiscard]] inline int CadTableHitCell(const CadTable& t, float wx, float wy) {
  if (t.cols <= 0 || CadTableTilted(t))  // a tilted table's cells are edited in plan (issue #1700)
    return -1;
  float lx = 0.f, ly = 0.f;
  CadTableWorldToLocal(t, wx, wy, &lx, &ly);
  const float w = std::max(t.width, 1.e-3f);
  const float h = std::max(t.height, 1.e-3f);
  if (lx < 0.f || lx > w || ly < 0.f || ly > h)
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
  float sum = 0.f;
  for (float weight : t->columnWeights) sum += weight;
  if (sum > t->width) t->width = sum;
}

/// Recompute column weights for point tables when layout metadata is missing.
inline void CadTableEnsurePointTableLayout(CadTable* t, float modelUnitsPerPlottedInch) {
  if (!t || t->cols <= 0) return;
  if (t->columnWeights.size() != static_cast<std::size_t>(t->cols))
    CadTableFitColumnWeightsFromContent(t, modelUnitsPerPlottedInch);
}

[[nodiscard]] inline CadTable CadTableFromAxisAlignedBox(float boxMinX, float boxMinY, float boxMaxX,
                                                         float boxMaxY, int cols,
                                                         std::vector<std::string> cells, float insZ,
                                                         float plottedHeightInches, std::string fontFamily) {
  CadTable t;
  t.insX = std::min(boxMinX, boxMaxX);
  t.insY = std::max(boxMinY, boxMaxY);
  t.insZ = insZ;
  t.width = std::max(std::fabs(boxMaxX - boxMinX), 1.e-3f);
  t.height = std::max(std::fabs(boxMaxY - boxMinY), 1.e-3f);
  t.cols = cols;
  t.cells = std::move(cells);
  t.plottedHeightInches = plottedHeightInches;
  t.fontFamily = std::move(fontFamily);
  return t;
}

/// Moves \p t by a plan displacement (and \p dz up), in its plane's coordinates when tilted.
inline void CadTableTranslate(CadTable* t, float dx, float dy, float dz = 0.f) {
  if (!t)
    return;
  float px = 0.f, py = 0.f, pz = 0.f;
  CadTablePlaneDelta(*t, dx, dy, dz, &px, &py, &pz);
  t->insX += px;
  t->insY += py;
  t->insZ += pz;
}

inline void CadTableRotateAround(CadTable* t, float bx, float by, float rad) {
  if (!t)
    return;
  const float c = std::cos(rad);
  const float s = std::sin(rad);
  const float dx = t->insX - bx;
  const float dy = t->insY - by;
  t->insX = bx + dx * c - dy * s;
  t->insY = by + dx * s + dy * c;
  t->rotationRad += rad;
}

inline void CadTableScaleAround(CadTable* t, float bx, float by, float sc) {
  if (!t)
    return;
  t->insX = bx + sc * (t->insX - bx);
  t->insY = by + sc * (t->insY - by);
  t->width = std::max(t->width * sc, 1.e-3f);
  t->height = std::max(t->height * sc, 1.e-3f);
  t->plottedHeightInches = std::max(t->plottedHeightInches * sc, 1.e-6f);
}

inline void CadTableReflectAcrossLine(CadTable* t, float ax, float ay, float bx, float by) {
  if (!t)
    return;
  auto reflect = [&](float* px, float* py) {
    const float vx = bx - ax;
    const float vy = by - ay;
    const float len2 = vx * vx + vy * vy;
    if (len2 < 1.e-18f)
      return;
    const float wx = *px - ax;
    const float wy = *py - ay;
    const float proj = (wx * vx + wy * vy) / len2;
    const float qx = ax + proj * vx;
    const float qy = ay + proj * vy;
    *px = 2.f * qx - *px;
    *py = 2.f * qy - *py;
  };
  float tlx = 0.f, tly = 0.f, trx = 0.f, try_ = 0.f, blx = 0.f, bly = 0.f;
  CadTableLocalToWorld(*t, 0.f, 0.f, &tlx, &tly);
  CadTableLocalToWorld(*t, std::max(t->width, 1.e-3f), 0.f, &trx, &try_);
  CadTableLocalToWorld(*t, 0.f, std::max(t->height, 1.e-3f), &blx, &bly);
  reflect(&tlx, &tly);
  reflect(&trx, &try_);
  reflect(&blx, &bly);
  t->insX = tlx;
  t->insY = tly;
  t->width = std::max(std::hypot(trx - tlx, try_ - tly), 1.e-3f);
  t->height = std::max(std::hypot(blx - tlx, bly - tly), 1.e-3f);
  t->rotationRad = std::atan2(try_ - tly, trx - tlx);
  t->localYFlipped = !t->localYFlipped;
}
