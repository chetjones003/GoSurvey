#pragma once

#include <algorithm>
#include <limits>

// Sheet placement for the PDF plot of a paper layout (REQ-445, D-2026-11-01-a). Header-only and free of PDFium so
// the placement rules are unit-testable (the PlotStroke / PlotFont precedent). PdfPlot gathers the sheet content into
// an Extent, builds one Transform per layout, and maps every sheet coordinate and text size through it before drawing.
//
// Rules, all in paper inches measured from the sheet's lower-left corner (no margins are modelled yet):
//   - scale:  fit-to-paper scales the content extent until it fills the sheet in its limiting direction;
//             otherwise the content is scaled by 1 / N for the plot ratio 1 : N.
//   - centre: when "centre the plot" is set, the scaled extent is centred on the sheet and the offsets are ignored.
//   - fit:    without centring, the scaled extent's lower-left corner moves to the sheet's lower-left corner.
//   - offset: otherwise the content moves by the stated X and Y offset.
// Lineweights are not scaled: they stay the width the style asks for, as in AutoCAD.
namespace plotsheet {

/// Bounding box of the sheet content in paper inches. Empty until a point is added.
struct Extent {
  double x0 = std::numeric_limits<double>::max();
  double y0 = std::numeric_limits<double>::max();
  double x1 = std::numeric_limits<double>::lowest();
  double y1 = std::numeric_limits<double>::lowest();

  bool empty() const { return x0 > x1 || y0 > y1; }
  void Add(double x, double y) {
    x0 = std::min(x0, x);
    y0 = std::min(y0, y);
    x1 = std::max(x1, x);
    y1 = std::max(y1, y);
  }
};

/// The layout's own Page Setup plot fields (PaperLayout), as the placement rules read them.
struct Settings {
  bool  fitToPaper = false;
  double plotRatio = 1.0;  ///< N in "1 : N"; values <= 0 plot at 1 : 1
  double offsetXIn = 0.0;
  double offsetYIn = 0.0;
  bool  centerPlot = false;
};

/// Maps a sheet point (paper inches) to its plotted position (paper inches). Text sizes are multiplied by k.
struct Transform {
  double k = 1.0;
  double dx = 0.0;
  double dy = 0.0;

  double X(double x) const { return x * k + dx; }
  double Y(double y) const { return y * k + dy; }
};

/// Placement of the content on a sheet of sheetW x sheetH inches. The default Settings give the identity transform,
/// so a layout with no Page Setup plot options plots exactly as before. An empty extent counts as the whole sheet.
inline Transform Compute(const Settings& s, double sheetW, double sheetH, const Extent& content) {
  double x0 = 0.0, y0 = 0.0, cw = sheetW, ch = sheetH;
  if (!content.empty()) {
    x0 = content.x0;
    y0 = content.y0;
    cw = std::max(content.x1 - content.x0, 1.0e-6);
    ch = std::max(content.y1 - content.y0, 1.0e-6);
  }
  Transform t;
  t.k = s.fitToPaper ? std::min(sheetW / cw, sheetH / ch) : 1.0 / (s.plotRatio > 0.0 ? s.plotRatio : 1.0);
  if (s.centerPlot) {
    t.dx = (sheetW - cw * t.k) * 0.5 - x0 * t.k;
    t.dy = (sheetH - ch * t.k) * 0.5 - y0 * t.k;
  } else {
    const double baseX = s.fitToPaper ? -x0 * t.k : 0.0;
    const double baseY = s.fitToPaper ? -y0 * t.k : 0.0;
    t.dx = baseX + s.offsetXIn;
    t.dy = baseY + s.offsetYIn;
  }
  return t;
}

}  // namespace plotsheet
