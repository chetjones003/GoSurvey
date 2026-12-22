#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// Pure stroke helpers for the PDF plot's lineweight and linetype path (REQ-446). Header-only and free of
// PDFium so the width and dash-unit rules are unit-testable (the PlotFont / OrthoConstrain precedent).
// PdfPlot pairs these with the viewport geometry and the shared linetype tessellator; those stay in the .cpp.
namespace plotstroke {

constexpr double kPtPerIn = 72.0;
constexpr double kPtPerMm = kPtPerIn / 25.4;

// Stroke width of a line whose lineweight is unset (ByLayer resolving to none). This is the fixed width every
// plotted line had before REQ-446, so a plot with only default lineweights and continuous linetypes is unchanged.
constexpr double kDefaultWidthPt = 0.5;

// Plotted stroke width in points for an effective lineweight in millimetres. A negative value means no lineweight
// is set anywhere (entity or layer) and plots at kDefaultWidthPt.
inline double WidthPt(float lineweightMm) {
  return lineweightMm < 0.f ? kDefaultWidthPt : lineweightMm * kPtPerMm;
}

// Strokes are grouped into one PDF path per (colour, width). Width is kept to 1/100 pt so equal widths from
// different entities share a path; the default 0.5 pt maps to exactly 50.
inline uint32_t WidthKey(double widthPt) {
  return static_cast<uint32_t>(std::lround(std::max(widthPt, 0.0) * 100.0));
}

// Linetype scale. The drawing has no LTSCALE setting yet, so it is fixed at 1, the value the DXF export writes.
constexpr double kLtScale = 1.0;

// Dash unit in paper inches (one linetype pattern unit) for a viewport at \p modelUnitsPerPaperIn. AutoCAD's rule:
// a model-space pattern unit is LTSCALE model units, and the viewport shrinks it by its scale. Clamped away from
// zero so the dash tessellator always advances.
inline double DashUnitIn(double modelUnitsPerPaperIn) {
  return std::max(kLtScale / std::max(modelUnitsPerPaperIn, 1.0e-6), 1.0e-4);
}

// Dash unit on the sheet itself. Paper-space geometry is already in paper inches, so one pattern unit is LTSCALE
// inches (AutoCAD's PSLTSCALE default).
constexpr double kSheetDashUnitIn = kLtScale;

}  // namespace plotstroke
