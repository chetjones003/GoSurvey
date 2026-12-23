#include "ViewportZoomScale.hpp"

#include "CadCommands.hpp"
#include "CadCoordinateFrame.hpp"
#include "GoSurvey/Document/PlotScales.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>

namespace {

[[nodiscard]] std::string NormalizeScaleName(const std::string& name) {
  std::string out;
  out.reserve(name.size());
  for (unsigned char ch : name) {
    if (!std::isspace(ch))
      out.push_back(static_cast<char>(ch));
  }
  return out;
}

}  // namespace

void EnsureDefaultViewportZoomScales(std::vector<CadAnnotationScale>& scales) {
  if (!scales.empty())
    return;
  const CadAnnotationScale defaults[] = {
      {"1:1000", 1.0, 1000.0}, {"1:500", 1.0, 500.0}, {"1:200", 1.0, 200.0}, {"1:100", 1.0, 100.0},
      {"1:50", 1.0, 50.0},     {"1:20", 1.0, 20.0},   {"1:10", 1.0, 10.0},   {"1:1", 1.0, 1.0},
  };
  scales.assign(std::begin(defaults), std::end(defaults));
}

bool TryParseViewportZoomRatio(const std::string& text, double* paperUnits, double* drawingUnits) {
  if (paperUnits == nullptr || drawingUnits == nullptr)
    return false;
  const std::string trimmed = NormalizeScaleName(text);
  const auto colon = trimmed.find(':');
  if (colon == std::string::npos || colon == 0 || colon + 1 >= trimmed.size())
    return false;
  try {
    const std::string paperText = trimmed.substr(0, colon);
    const std::string drawingText = trimmed.substr(colon + 1);
    std::size_t paperEnd = 0, drawingEnd = 0;
    const double paper = std::stod(paperText, &paperEnd);
    const double drawing = std::stod(drawingText, &drawingEnd);
    if (paperEnd != paperText.size() || drawingEnd != drawingText.size() ||
        !CadCoord::IsStorableMagnitude(paper) || !CadCoord::IsStorableMagnitude(drawing) || !(paper > 0.0) ||
        !(drawing > 0.0) || !CadCoord::IsStorableMagnitude(drawing / paper) || !(drawing / paper > 0.0))
      return false;
    *paperUnits = paper;
    *drawingUnits = drawing;
    return true;
  } catch (...) {
    return false;
  }
}

bool AddViewportZoomScale(AppCommandState& st, const std::string& name, double paperUnits, double drawingUnits) {
  const std::string normalized = NormalizeScaleName(name);
  if (normalized.empty() || !std::isfinite(paperUnits) || !std::isfinite(drawingUnits) ||
      !(paperUnits > 0.0) || !(drawingUnits > 0.0) ||
      !std::isfinite(drawingUnits / paperUnits) || !(drawingUnits / paperUnits > 0.0))
    return false;
  EnsureDefaultViewportZoomScales(st.drawing.viewportZoomScales);
  for (std::size_t i = 0; i < st.drawing.viewportZoomScales.size(); ++i) {
    if (NormalizeScaleName(st.drawing.viewportZoomScales[i].name) == normalized) {
      st.currentViewportZoomScaleIndex = static_cast<int>(i);
      return true;
    }
  }
  CadAnnotationScale entry;
  entry.name = normalized;
  entry.paperUnits = paperUnits;
  entry.drawingUnits = drawingUnits;
  st.drawing.viewportZoomScales.push_back(std::move(entry));
  st.currentViewportZoomScaleIndex = static_cast<int>(st.drawing.viewportZoomScales.size()) - 1;
  return true;
}

float ViewportZoomForModelUnitsPerInch(double modelUnitsPerInch, float viewportHeightPx, double dpiY) {
  if (!(modelUnitsPerInch > 0.f) || !(viewportHeightPx > 0.f) || !(dpiY > 0.f))
    return 1.0;
  const double screenInches = viewportHeightPx / dpiY;
  const double visibleWorld = modelUnitsPerInch * screenInches;
  return static_cast<float>(100.0 / std::max(visibleWorld, 1.0e-6));
}

void EnsureStandardAnnotationScales(std::vector<CadAnnotationScale>& scales, int drawingInsUnits) {
  if (!scales.empty())
    return;
  // AutoCAD's Default Scale List in AutoCAD's order. Each entry is paper units : drawing units, so the
  // drawing units per plotted inch is drawing / paper, times the drawing's own unit size (below).
  // The imperial table is written in inches: 1" = 5' is 60.
  static const CadAnnotationScale kImperial[] = {
      {"1\" = 1\"", 1.0, 1.0},        {"1\" = 5'", 1.0, 60.0},        {"1\" = 10'", 1.0, 120.0},
      {"1\" = 20'", 1.0, 240.0},      {"1\" = 30'", 1.0, 360.0},      {"1\" = 40'", 1.0, 480.0},
      {"1\" = 50'", 1.0, 600.0},      {"1\" = 60'", 1.0, 720.0},      {"1\" = 70'", 1.0, 840.0},
      {"1\" = 75'", 1.0, 900.0},      {"1\" = 80'", 1.0, 960.0},      {"1\" = 100'", 1.0, 1200.0},
      {"1\" = 150'", 1.0, 1800.0},    {"1\" = 200'", 1.0, 2400.0},    {"1\" = 250'", 1.0, 3000.0},
      {"1\" = 500'", 1.0, 6000.0},    {"1\" = 1000'", 1.0, 12000.0},  {"1\" = 2000'", 1.0, 24000.0},
      {"1\" = 5000'", 1.0, 60000.0},
  };
  static const CadAnnotationScale kMetric[] = {
      {"1:1", 1.0, 1.0},     {"1:2", 1.0, 2.0},     {"1:4", 1.0, 4.0},     {"1:5", 1.0, 5.0},
      {"1:8", 1.0, 8.0},     {"1:10", 1.0, 10.0},   {"1:16", 1.0, 16.0},   {"1:20", 1.0, 20.0},
      {"1:30", 1.0, 30.0},   {"1:40", 1.0, 40.0},   {"1:50", 1.0, 50.0},   {"1:100", 1.0, 100.0},
      {"2:1", 2.0, 1.0},     {"4:1", 4.0, 1.0},     {"8:1", 8.0, 1.0},     {"10:1", 10.0, 1.0},
      {"100:1", 100.0, 1.0},
  };
  // Same unit rules as the Drawing Settings plot-scale list (util/PlotScales.hpp): metric 1:N is 25.4·N mm
  // or 0.0254·N m per plotted inch; every other drawing is imperial, where 1 drawing unit is 12 inches
  // for an inches drawing and a foot otherwise (INSUNITS 2 is the default).
  if (PlotScaleUnitsAreMetric(drawingInsUnits)) {
    const double unitsPerInch = MetricPlotScaleUnitsPerInch(drawingInsUnits);
    scales.assign(std::begin(kMetric), std::end(kMetric));
    for (auto& scale : scales)
      scale.drawingUnits *= unitsPerInch;
    return;
  }
  scales.assign(std::begin(kImperial), std::end(kImperial));
  if (drawingInsUnits != 1) {  // feet: 1 foot = 12 inches, so 1" = 5' is 5 feet per plotted inch
    for (auto& scale : scales)
      scale.drawingUnits /= 12.0;
  }
}

void SetCurrentViewportZoomScaleIndex(AppCommandState& st, int index) {
  EnsureDefaultViewportZoomScales(st.drawing.viewportZoomScales);
  if (index < 0 || index >= static_cast<int>(st.drawing.viewportZoomScales.size()))
    return;
  st.currentViewportZoomScaleIndex = index;
}

void ApplyViewportZoomScaleIndex(AppCommandState& st, int index, float viewportHeightPx, double dpiY) {
  EnsureDefaultViewportZoomScales(st.drawing.viewportZoomScales);
  if (index < 0 || index >= static_cast<int>(st.drawing.viewportZoomScales.size()))
    return;
  SetCurrentViewportZoomScaleIndex(st, index);
  const double mupi = CadViewportZoomScaleModelUnitsPerInch(st.drawing.viewportZoomScales[static_cast<std::size_t>(index)]);
  st.viewportZoom = ViewportZoomForModelUnitsPerInch(mupi, viewportHeightPx, dpiY);
  if (st.activeSpaceIndex == kModelSpaceIndex) {
    st.modelViewPanX = st.viewportPanX;
    st.modelViewPanY = st.viewportPanY;
    st.modelViewZoom = st.viewportZoom;
    st.modelViewSaved = true;
  }
  BumpCadGpuCache(st);
}

void EnsureViewportZoomScaleIndexForDisplay(AppCommandState& st) {
  EnsureDefaultViewportZoomScales(st.drawing.viewportZoomScales);
  if (st.drawing.viewportZoomScales.empty()) {
    st.currentViewportZoomScaleIndex = -1;
    return;
  }
  if (st.currentViewportZoomScaleIndex >= 0 &&
      st.currentViewportZoomScaleIndex < static_cast<int>(st.drawing.viewportZoomScales.size()))
    return;
  for (int i = 0; i < static_cast<int>(st.drawing.viewportZoomScales.size()); ++i) {
    if (st.drawing.viewportZoomScales[static_cast<std::size_t>(i)].name == "1:50") {
      st.currentViewportZoomScaleIndex = i;
      return;
    }
  }
  st.currentViewportZoomScaleIndex = 0;
}

std::string CadViewportZoomScaleStatusLabel(const CadAnnotationScale& scale) {
  return CadAnnotationScaleStatusLabel(scale);
}
