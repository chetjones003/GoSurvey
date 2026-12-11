#include "CadCommandsInternal.hpp"
#include "engine/StepEngine.hpp"
#include "annotation/CadAnnotationInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include "TextStyle.hpp"
#include "CadField.hpp"
#include "CadDimStroke.hpp"
#include "GoSurvey/Document/MtextRichFormat.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

void CadDimAlignedApplyInsFromLocalOffset(CadAnnotation* ann, float alongN, float alongT) {
  if (!ann)
    return;
  if (ann->kind == CadAnnotation::Kind::DimAngular) {
    const float vx = ann->dimAngVertexX, vy = ann->dimAngVertexY;
    float a1 = 0.f, a2 = 0.f, sweep = 0.f, theta = 0.f, bisx = 0.f, bisy = 0.f;
    if (!CadDimAngularComputeFrame(*ann, &a1, &a2, &sweep, &bisx, &bisy, &theta))
      return;
    const float R = std::max(ann->dimSignedOffset, 1.e-6);
    const float mid = a1 + 0.5f * sweep;
    const float mx = vx + std::cos(mid) * R;
    const float my = vy + std::sin(mid) * R;
    const float tx = -std::sin(mid);
    const float ty = std::cos(mid);
    ann->insX = mx + bisx * alongN + tx * alongT;
    ann->insY = my + bisy * alongN + ty * alongT;
    ann->rotationRad = 0.f;  // angular text is horizontal (REQ-477, issue #804)
    return;
  }
  if (ann->kind != CadAnnotation::Kind::DimAligned && ann->kind != CadAnnotation::Kind::DimLinear)
    return;
  float sx1 = 0.f, sy1 = 0.f, sx2 = 0.f, sy2 = 0.f, tx = 0.f, ty = 0.f, nx = 0.f, ny = 0.f, ml = 0.f;
  if (!CadDimAnyGeometry(*ann, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &ml))
    return;
  const float dmx = 0.5f * (sx1 + sx2);
  const float dmy = 0.5f * (sy1 + sy2);
  ann->insX = dmx + nx * alongN + tx * alongT;
  ann->insY = dmy + ny * alongN + ty * alongT;
}

bool CadDimAlignedBuildDraft(const AppCommandState& st, double cursorWx, double cursorWy, CadAnnotation* out) {
  const auto* ds = st.sessionAs<stepengine::DimSession>();
  if (!out || !ds || ds->linear || ds->phase != stepengine::DimPhase::WaitDimLinePt)
    return false;
  const double x1 = ds->e1x, y1 = ds->e1y, x2 = ds->e2x, y2 = ds->e2y;
  const double lx = cursorWx, ly = cursorWy;
  double vx = x2 - x1;
  double vy = y2 - y1;
  const double len = std::hypot(vx, vy);
  if (len < 1.e-8)
    return false;
  vx /= len;
  vy /= len;
  const double cmx = 0.5 * (x1 + x2);
  const double cmy = 0.5 * (y1 + y2);
  const double n0x = -vy;
  const double n0y = vx;
  const double dOff = (lx - cmx) * n0x + (ly - cmy) * n0y;
  const double dmx = cmx + n0x * dOff;
  const double dmy = cmy + n0y * dOff;
  CadAnnotation d{};
  d.kind = CadAnnotation::Kind::DimAligned;
  d.dimensionStyleName = st.drawing.activeDimensionStyle.name;
  d.insZ = CadCommitElevation(st);
  d.dimExt1X = x1;
  d.dimExt1Y = y1;
  d.dimExt2X = x2;
  d.dimExt2Y = y2;
  d.dimSignedOffset = dOff;
  d.plottedHeightInches = std::max(st.drawing.activeDimensionStyle.textSizeInches, 1.e-6f);
  d.fontFamily = st.drawing.activeDimensionStyle.textFont;
  d.text = DimensionStyles::FormatLinearDim(static_cast<double>(len), st.drawing.activeDimensionStyle);
  d.rotationRad = CadDimReadableTextRotation(std::atan2(vy, vx));
  const float hWorld = CadAnnotationHeightWorld(d, st.drawing.modelUnitsPerPlottedInch);
  CadDimAlignedPlaceTextBeyondDimLine(cmx, cmy, dmx, dmy, n0x, n0y, hWorld, &d.insX, &d.insY);
  *out = std::move(d);
  return true;
}

void CadDimLinearUpdateDraftOrientation(AppCommandState& st, double cursorWx, double cursorWy) {
  auto* ds = st.sessionAs<stepengine::DimSession>();
  if (!ds || !ds->linear || ds->phase != stepengine::DimPhase::WaitDimLinePt || ds->linearRotated)
    return;
  const double cmx = 0.5 * (ds->e1x + ds->e2x);
  const double cmy = 0.5 * (ds->e1y + ds->e2y);
  const double chord = std::hypot(ds->e2x - ds->e1x, ds->e2y - ds->e1y);
  const double unlockTol = 1.e-3 * std::max(1.0, chord);

  const double dxSpan = std::fabs(ds->e2x - ds->e1x);
  const double dySpan = std::fabs(ds->e2y - ds->e1y);
  const double spanTol =
      std::max(1e-8, 1e-12 * std::max(std::max(std::fabs(ds->e1x), std::fabs(ds->e1y)),
                                        std::max(std::fabs(ds->e2x), std::fabs(ds->e2y))));
  const bool mustVertical = dxSpan <= spanTol && dySpan > spanTol;
  const bool mustHorizontal = dySpan <= spanTol && dxSpan > spanTol;
  if (mustVertical || mustHorizontal) {
    ds->linearDraftVertical = mustVertical;
    ds->linearOrientUserLock = false;
    return;
  }

  if (ds->linearOrientUserLock) {
    if (std::hypot(cursorWx - ds->lockCursorWx, cursorWy - ds->lockCursorWy) > unlockTol)
      ds->linearOrientUserLock = false;
  }
  if (!ds->linearOrientUserLock) {
    const double adx = std::fabs(cursorWx - cmx);
    const double ady = std::fabs(cursorWy - cmy);
    ds->linearDraftVertical = adx > ady;
  }
}

void CadDimLinearApplyHVHotkey(AppCommandState& st, bool vertical, std::vector<std::string>& log) {
  auto* ds = st.sessionAs<stepengine::DimSession>();
  if (!ds || !ds->linear || ds->phase != stepengine::DimPhase::WaitDimLinePt)
    return;
  ds->linearDraftVertical = vertical;
  ds->linearOrientUserLock = true;
  ds->lockCursorWx = st.uiCursorWorldX;
  ds->lockCursorWy = st.uiCursorWorldY;
  log.push_back(vertical ? "DIMLINEAR — vertical span (V). Move crosshair to unlock orientation."
                         : "DIMLINEAR — horizontal span (H). Move crosshair to unlock orientation.");
  BumpCadGpuCache(st);
}

bool CadDimLinearBuildDraft(AppCommandState& st, double cursorWx, double cursorWy, CadAnnotation* out) {
  auto* ds = st.sessionAs<stepengine::DimSession>();
  if (!out || !ds || !ds->linear || ds->phase != stepengine::DimPhase::WaitDimLinePt)
    return false;
  CadDimLinearUpdateDraftOrientation(st, cursorWx, cursorWy);
  const double x1 = ds->e1x, y1 = ds->e1y, x2 = ds->e2x, y2 = ds->e2y;
  const double cmx = 0.5 * (x1 + x2);
  const double cmy = 0.5 * (y1 + y2);
  const double ang = ds->linearAngleRad();
  double ux = 1.0, uy = 0.0;
  CadDimLinearAxis(ang, &ux, &uy);  // exact at H and V
  const double meas = std::fabs((x2 - x1) * ux + (y2 - y1) * uy);
  if (meas < 1.e-8)
    return false;
  const double n0x = -uy;
  const double n0y = ux;
  const double dOff = (cursorWx - cmx) * n0x + (cursorWy - cmy) * n0y;
  const double dmx = cmx + n0x * dOff;
  const double dmy = cmy + n0y * dOff;
  CadAnnotation d{};
  d.kind = CadAnnotation::Kind::DimLinear;
  d.dimensionStyleName = st.drawing.activeDimensionStyle.name;
  d.insZ = CadCommitElevation(st);  // the draft previews at the elevation it will commit to (REQ-058)
  d.dimExt1X = x1;
  d.dimExt1Y = y1;
  d.dimExt2X = x2;
  d.dimExt2Y = y2;
  d.dimSignedOffset = dOff;
  d.dimLinearRotationRad = ang;
  d.plottedHeightInches = std::max(st.drawing.activeDimensionStyle.textSizeInches, 1.e-6f);
  d.fontFamily = st.drawing.activeDimensionStyle.textFont;
  d.text = DimensionStyles::FormatLinearDim(static_cast<double>(meas), st.drawing.activeDimensionStyle);
  float tx = static_cast<float>(ux), ty = static_cast<float>(uy);
  d.rotationRad = CadDimReadableTextRotation(std::atan2(ty, tx));
  const float hWorld = CadAnnotationHeightWorld(d, st.drawing.modelUnitsPerPlottedInch);
  CadDimAlignedPlaceTextBeyondDimLine(cmx, cmy, dmx, dmy, n0x, n0y, hWorld, &d.insX, &d.insY);
  *out = std::move(d);
  return true;
}

std::string CadFormatAngleDegMinSecFromRad(float angleRad) {
  double deg = static_cast<double>(angleRad) * (180.0 / 3.14159265358979323846);
  if (deg < 0.0)
    deg = -deg;
  if (deg > 180.0)
    deg = 360.0 - deg;
  int id = static_cast<int>(std::floor(deg + 1.e-9));
  double minf = (deg - static_cast<double>(id)) * 60.0;
  if (minf < 0.0)
    minf = 0.0;
  int im = static_cast<int>(std::floor(minf + 1.e-9));
  double sec = (minf - static_cast<double>(im)) * 60.0;
  if (sec < 0.0)
    sec = 0.0;
  if (im >= 60) {
    im = 0;
    id = std::min(id + 1, 359);
  }
  if (sec >= 59.95) {
    sec = 0.0;
    ++im;
    if (im >= 60) {
      im = 0;
      ++id;
    }
  }
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%d\xc2\xb0%d'%.1f\"", id, im, static_cast<double>(sec));
  return std::string(buf);
}

std::string CadFormatBearingCwNorthDegMinSec(float bearingDegClockwiseFromNorth) {
  double deg = std::fmod(static_cast<double>(bearingDegClockwiseFromNorth), 360.0);
  if (deg < 0.0)
    deg += 360.0;
  int id = static_cast<int>(std::floor(deg + 1.e-9));
  double minf = (deg - static_cast<double>(id)) * 60.0;
  if (minf < 0.0)
    minf = 0.0;
  int im = static_cast<int>(std::floor(minf + 1.e-9));
  double sec = (minf - static_cast<double>(im)) * 60.0;
  if (sec < 0.0)
    sec = 0.0;
  if (im >= 60) {
    im = 0;
    id = (id + 1) % 360;
  }
  if (sec >= 59.95) {
    sec = 0.0;
    ++im;
    if (im >= 60) {
      im = 0;
      id = (id + 1) % 360;
    }
  }
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%d\xc2\xb0%d'%.1f\"", id, im, static_cast<double>(sec));
  return std::string(buf);
}

void CadDimRefreshMeasurementText(CadAnnotation* ann, const DimensionStyle& style, const AngleDisplaySettings& angle) {
  if (!ann || !ann->dimensionTextOverride.empty())
    return;
  if (ann->kind == CadAnnotation::Kind::DimAligned || ann->kind == CadAnnotation::Kind::DimLinear) {
    float sx1 = 0.f, sy1 = 0.f, sx2 = 0.f, sy2 = 0.f, tx = 0.f, ty = 0.f, nx = 0.f, ny = 0.f;
    double ml = 0.0;
    if (!CadDimAnyGeometry(*ann, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &ml))
      return;
    // REQ-459 (issue #804): the value uses the dimension style's unit scale, format and precision, the same
    // formatting the commit path uses, so moving a dimension never changes its number.
    ann->text = DimensionStyles::FormatLinearDim(ml, style);
  } else if (ann->kind == CadAnnotation::Kind::DimAngular) {
    float a1 = 0.f, a2 = 0.f, sweep = 0.f, bisx = 0.f, bisy = 0.f;
    double theta = 0.0;
    if (!CadDimAngularComputeFrame(*ann, &a1, &a2, &sweep, &bisx, &bisy, &theta))
      return;
    ann->text = FormatSweptAngle(theta * (180.0 / 3.14159265358979323846), angle);
  }
}

void CadDimAngularSyncTextPlacement(CadAnnotation* ann, float mupi) {
  if (!ann || ann->kind != CadAnnotation::Kind::DimAngular)
    return;
  const float vx = ann->dimAngVertexX, vy = ann->dimAngVertexY;
  float a1 = 0.f, a2 = 0.f, sweep = 0.f, theta = 0.f, bisx = 0.f, bisy = 0.f;
  if (!CadDimAngularComputeFrame(*ann, &a1, &a2, &sweep, &bisx, &bisy, &theta))
    return;
  const float R = std::max(ann->dimSignedOffset, 1.e-6);
  const float mid = a1 + 0.5f * sweep;
  const float mx = vx + std::cos(mid) * R;
  const float my = vy + std::sin(mid) * R;
  const float hWorld = CadAnnotationHeightWorld(*ann, mupi);
  const float lift = 1.12f * hWorld;
  ann->insX = mx + bisx * lift;
  ann->insY = my + bisy * lift;
  ann->rotationRad = 0.f;  // angular text is horizontal (REQ-477, issue #804)
}

void CadDimModelSpaceLabelPosition(const AppCommandState& st, const CadAnnotation& a, double* x, double* y) {
  if (!x || !y)
    return;
  *x = a.insX;
  *y = a.insY;
  if (a.dimTextUserPlaced)
    return;
  const DimensionStyle& style = CadDimensionStyleForAnnotation(st, a);
  const CadDimStrokeParams p = CadDimStrokeParamsFor(
      a, style, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
      st.currentAnnotationScaleIndex, nullptr, true, st.viewportDimArrowScale);
  CadDimWorldStrokes strokes;
  if (CadDimBuildWorldStrokes(a, p, &strokes)) {
    *x = strokes.labelX;
    *y = strokes.labelY;
  }
}

bool CadDimAngularBuildDraft(const AppCommandState& st, double cursorWx, double cursorWy, CadAnnotation* out) {
  const auto* ds = st.sessionAs<stepengine::DimAngularSession>();
  if (!out || !ds || ds->phase != stepengine::DimAngularPhase::WaitArc)
    return false;
  const double vx = ds->vx, vy = ds->vy;  // double: the preview must measure what the commit will
  CadAnnotation d{};
  d.kind = CadAnnotation::Kind::DimAngular;
  d.dimensionStyleName = st.drawing.activeDimensionStyle.name;
  d.insZ = CadCommitElevation(st);
  d.dimAngVertexX = vx;
  d.dimAngVertexY = vy;
  d.dimExt1X = ds->e1x;
  d.dimExt1Y = ds->e1y;
  d.dimExt2X = ds->e2x;
  d.dimExt2Y = ds->e2y;
  double a1 = 0.0, a2 = 0.0, sweep = 0.0, bisx = 0.0, bisy = 0.0;
  double theta = 0.0;
  if (!CadDimAngularComputeFrame(d, &a1, &a2, &sweep, &bisx, &bisy, &theta))
    return false;
  const double leg = std::min(std::hypot(d.dimExt1X - vx, d.dimExt1Y - vy), std::hypot(d.dimExt2X - vx, d.dimExt2Y - vy));
  const double rMax = std::max(1.e-4, 0.92 * leg);
  const double rMin = std::max(1.e-4, 0.02 * leg);
  d.dimSignedOffset = CadDimAngularPickRadius(vx, vy, bisx, bisy, cursorWx, cursorWy, rMin, rMax);
  d.plottedHeightInches = std::max(st.drawing.activeDimensionStyle.textSizeInches, 1.e-6f);
  d.fontFamily = st.drawing.activeDimensionStyle.textFont;
  d.text = FormatSweptAngle(theta * (180.0 / 3.14159265358979323846), CadAngleDisplaySettings(st));
  CadDimAngularSyncTextPlacement(&d, st.drawing.modelUnitsPerPlottedInch);
  *out = std::move(d);
  return true;
}


namespace {

/// \p a as it is drawn (style, annotation scale) and the height it is drawn at, in model units.
CadAnnotation DrawnAnnotation(const AppCommandState& st, const CadAnnotation& a, bool measure, float* h) {
  // MTEXT occupies its content-fitted frame, at the current annotation scale when annotative (issue #1667).
  CadAnnotation fitted = a;
  CadMtextFitHeight(st, fitted, measure);
  CadAnnotation effective = CadAnnotationAsDrawn(fitted, nullptr, st.drawing.modelUnitsPerPlottedInch,
      &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
  const auto* style = TextStyles::IsStyleableText(a) ? TextStyles::Find(st.drawing.textStyles, a.styleName) : nullptr;
  if (style) TextStyles::RebakeAnnotation(effective, *style);
  const float mup = AnnotativeModelUnitsPerPlottedInch(effective, nullptr, st.drawing.modelUnitsPerPlottedInch,
      &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
  *h = CadAnnotationHeightWorld(effective, mup);
  return effective;
}

}  // namespace

float CadAnnotationDrawnTextHeight(const AppCommandState& st, const CadAnnotation& a) {
  float h = 0.f;
  (void)DrawnAnnotation(st, a, /*measure=*/false, &h);
  return h;
}

void CadAnnotationTextPickQuad(const AppCommandState& st, const CadAnnotation& a, float* xs, float* ys,
                               bool measure) {
  float h = 0.f;
  CadAnnotation effective = DrawnAnnotation(st, a, measure, &h);
  const auto* style = TextStyles::IsStyleableText(a) ? TextStyles::Find(st.drawing.textStyles, a.styleName) : nullptr;
  float w = -1.f, measuredHeight = -1.f;
  const auto measureText = st.measureDrawnText ? st.measureDrawnText : st.measureAnnotationText;
  if (measure && effective.kind == CadAnnotation::Kind::Text && measureText) {
    // Use the renderer's fixed layout size, then scale back into drawing coordinates.
    measureText(100.f, CadAnnotationResolvedText(st, effective), effective.fontFamily, &w, &measuredHeight);
    w *= h / 100.f; measuredHeight *= h / 100.f;
    if (style) w *= style->widthFactor;
    if (!std::isfinite(w) || !std::isfinite(measuredHeight)) w = measuredHeight = -1.f;
  }
  CadTextAnnotationQuad(effective, h, xs, ys, w, measuredHeight);
}

float CadMtextModelDisplayFactor(const AppCommandState& st, const CadAnnotation& a) {
  return CadMtextDisplayFactor(a, nullptr, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
                               st.currentAnnotationScaleIndex);
}

float CadMtextContentHeight(const AppCommandState& st, const CadAnnotation& a, bool useFrontend) {
  if (a.kind != CadAnnotation::Kind::Mtext) return -1.f;
  CadAnnotation effective = a;  // the style-resolved font and height the renderer draws with
  if (const auto* style = TextStyles::Find(st.drawing.textStyles, a.styleName)) {
    TextStyles::RebakeAnnotation(effective, *style);
    if (style->heightInches == 0) effective.plottedHeightInches = a.plottedHeightInches;
  }
  // The stored frame is at the drawing scale (annotative frames scale with their text), so measure there.
  const float textWorld = CadAnnotationHeightWorld(effective, st.drawing.modelUnitsPerPlottedInch);
  const float width = CadMtextFrameWidth(a);
  if (!(textWorld > 0.f) || !std::isfinite(textWorld)) return -1.f;
  std::string wire = CadAnnotationResolvedText(st, effective);
  if (effective.bold) wire = "[[b]]" + wire + "[[/b]]";
  if (effective.italic) wire = "[[i]]" + wire + "[[/i]]";
  if (effective.underline) wire = "[[u]]" + wire + "[[/u]]";
  float height = -1.f;
  if (useFrontend && st.measureMtextHeight) {
    constexpr float kPx = 100.f;
    height = st.measureMtextHeight(kPx, wire, effective.fontFamily, width / textWorld * kPx) * textWorld / kPx;
  } else {  // headless: greedy word wrap on the estimated advance, SHX line pitch
    std::size_t lines = 0;
    std::istringstream paragraphs(MtextRichFlattenToPlain(wire));
    for (std::string paragraph; std::getline(paragraphs, paragraph);) {
      std::istringstream words(paragraph);
      std::string line;
      ++lines;
      for (std::string word; words >> word;) {
        const std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && CadTextEstimatedWidth(candidate, textWorld) > width) { ++lines; line = word; }
        else line = candidate;
      }
    }
    height = textWorld * (1.3f + 1.4f * static_cast<float>(std::max<std::size_t>(lines, 1) - 1));
  }
  return std::isfinite(height) && height > 0.f ? height : -1.f;
}

void CadMtextFitHeight(const AppCommandState& st, CadAnnotation& a, bool useFrontend) {
  if (a.kind != CadAnnotation::Kind::Mtext || a.surveyPointLabelForId >= 0) return;
  const float height = CadMtextContentHeight(st, a, useFrontend);
  if (!(height > 0.f)) return;
  const float width = CadMtextFrameWidth(a);
  CadMtextSyncInsertion(a);
  CadMtextPlaceFrame(a, width, height);
}

void CadMtextDrawnCorners(const AppCommandState& st, const CadAnnotation& a, float xs[4], float ys[4]) {
  CadAnnotation fitted = a;  // grips enclose the text even when a stored height predates auto-height
  CadMtextFitHeight(st, fitted);
  const CadAnnotation drawn = CadMtextScaledFrame(fitted, CadMtextModelDisplayFactor(st, fitted));
  CadTextAnnotationQuad(drawn, 0.f, xs, ys);
}

void CadMtextGripPoints(const AppCommandState& st, const CadAnnotation& a, float xs[5], float ys[5]) {
  CadMtextDrawnCorners(st, a, xs, ys);
  CadMtextInsertionFromBox(a, &xs[4], &ys[4]);
}

void CadMtextResizeFromGrip(CadAnnotation& a, float displayFactor, float fixedX, float fixedY, float cursorX,
                            float cursorY) {
  const float c = std::cos(a.rotationRad), s = std::sin(a.rotationRad);
  const float dx = cursorX - fixedX, dy = cursorY - fixedY;
  const float du = dx * c + dy * s;   // along the text
  const float dv = -dx * s + dy * c;  // text "up"
  const float w = std::fabs(du), h = std::fabs(dv);
  if (!(w > 1.e-6f) || !(h > 1.e-6f) || !std::isfinite(w) || !std::isfinite(h)) return;
  // Top-left of the new drawn frame: the leftmost, topmost of the two corners in the text's frame.
  const float leftU = std::min(0.f, du), topV = std::max(0.f, dv);
  const float left = fixedX + leftU * c - topV * s, top = fixedY + leftU * s + topV * c;
  a.boxMinX = left; a.boxMaxX = left + w;
  a.boxMaxY = top; a.boxMinY = top - h;
  // The insertion is the fixed point of the annotative scaling, so it reads the same off the drawn
  // frame; the stored frame is the drawn one at the drawing scale.
  CadMtextSyncInsertion(a);
  const float f = displayFactor > 0.f && std::isfinite(displayFactor) ? displayFactor : 1.f;
  CadMtextPlaceFrame(a, w / f, h / f);
}

void CancelTableCellEditor(AppCommandState& st) {
  st.tableCellEditorOpen = false;
  st.tableCellEditorIndex = -1;
  st.tableCellEditorCell = -1;
  st.tableCellEditorBuf.clear();
  st.tableCellEditorFocusRequest = false;
}

void OpenTableCellEditor(AppCommandState& st, int tableIndex, int cellIndex) {
  if (tableIndex < 0 || static_cast<size_t>(tableIndex) >= st.drawing.cadTables.size() || cellIndex < 0)
    return;
  CadTable& t = st.drawing.cadTables[static_cast<size_t>(tableIndex)];
  if (CadTableCellIsSurveyPointData(st.drawing.tableStyles, t, cellIndex))
    return;
  const int n = CadTableRowCount(t) * std::max(t.cols, 1);
  if (cellIndex >= n)
    return;
  while (static_cast<int>(t.cells.size()) <= cellIndex)
    t.cells.emplace_back();
  st.tableCellEditorOpen = true;
  st.tableCellEditorIndex = tableIndex;
  st.tableCellEditorCell = cellIndex;
  st.tableCellEditorBuf = t.cells[static_cast<size_t>(cellIndex)];
  st.tableCellEditorFocusRequest = true;
}

void CommitTableCellEditor(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.tableCellEditorOpen)
    return;
  const int ti = st.tableCellEditorIndex;
  const int ci = st.tableCellEditorCell;
  if (ti >= 0 && static_cast<size_t>(ti) < st.drawing.cadTables.size() && ci >= 0) {
    CadTable& t = st.drawing.cadTables[static_cast<size_t>(ti)];
    if (CadTableCellIsSurveyPointData(st.drawing.tableStyles, t, ci)) {
      CancelTableCellEditor(st);
      return;
    }
    PushUndoSnapshot(st, "Edit table cell");
    while (static_cast<int>(t.cells.size()) <= ci)
      t.cells.emplace_back();
    t.cells[static_cast<size_t>(ci)] = st.tableCellEditorBuf;
    CadTableFitToContent(&t, st.drawing.modelUnitsPerPlottedInch);
    BumpCadGpuCache(st);
    log.push_back("TABLE — cell updated.");
  }
  CancelTableCellEditor(st);
}

void MigrateLegacyAnnotationTables(AppCommandState& st) {
  for (int i = static_cast<int>(st.drawing.cadAnnotations.size()) - 1; i >= 0; --i) {
    const CadAnnotation& a = st.drawing.cadAnnotations[static_cast<size_t>(i)];
    if (a.kind != CadAnnotation::Kind::Table)
      continue;
    CadTable t = CadTableFromAxisAlignedBox(a.boxMinX, a.boxMinY, a.boxMaxX, a.boxMaxY, a.tableCols, a.tableCells,
                                            a.insZ, a.plottedHeightInches, a.fontFamily);
    st.drawing.cadTables.push_back(std::move(t));
    EntityAttributes at{};
    if (static_cast<size_t>(i) < st.drawing.cadAnnotationAttrs.size())
      at = st.drawing.cadAnnotationAttrs[static_cast<size_t>(i)];
    st.drawing.cadTableAttrs.push_back(std::move(at));
    EraseCadAnnotationAtIndex(st, static_cast<size_t>(i));
  }
  EnsureAttrCounts(st);
}


void ApplyCadAnnotationTextStyle(CadAnnotation& annotation, const TextStyle& style, bool fontOnly) {
  if (fontOnly) {
    annotation.styleName = style.name;
    annotation.fontFamily = style.fontFamily;
    annotation.ovFont = true;
  } else {
    TextStyles::Assign(annotation, style);
  }
}

void StartTextCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::TextSession>(DefaultAnnotationTextHeightWorld(st)),
                           /*recordAsLastCommand=*/false);
  log.push_back(
      "TEXT — pick insertion, then height / rotation / string on command line (defaults from plot scale). ESC "
      "cancels.");
}

void StartMtextCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::MtextSession>(), /*recordAsLastCommand=*/false);
  log.push_back("MTEXT — two corners for the box, then type in it; Ctrl+Enter or a click outside places it. Esc cancels.");
}

void OpenMtextRichEditorForPlacement(AppCommandState& st, std::vector<std::string>* log) {
  CloseMtextRichEditorUi(st);
  st.mtextRichEditorPlacement = true;
  st.mtextRichEditorAnnIndex = -1;
  st.mtextRichEditorBuf.clear();
  st.mtextRichEditorOpen = true;
  st.mtextRichEditorFocusRequest = true;
  if (log)
    log->push_back("MTEXT — type in the box; Ctrl+Enter or a click outside places it; Esc cancels.");
}

void OpenMtextRichEditorForAnnotation(AppCommandState& st, int annIndex, std::vector<std::string>* log) {
  if (annIndex < 0 || static_cast<size_t>(annIndex) >= st.drawing.cadAnnotations.size())
    return;
  CadAnnotation& a = st.drawing.cadAnnotations[static_cast<size_t>(annIndex)];
  // REQ-039 phase 2: double-click edits MTEXT (rich) or single-line TEXT (plain). Other kinds are not text.
  if (a.kind != CadAnnotation::Kind::Mtext && a.kind != CadAnnotation::Kind::Text)
    return;
  CloseMtextRichEditorUi(st);
  st.mtextRichEditorPlacement = false;
  st.mtextRichEditorPaper = false;
  st.mtextRichEditorPaperLayout = -1;
  st.mtextRichEditorPlain = (a.kind == CadAnnotation::Kind::Text);
  st.mtextRichEditorAnnIndex = annIndex;
  st.mtextRichEditorBuf = a.text;
  st.mtextRichEditorOpen = true;
  st.mtextRichEditorFocusRequest = true;
  if (log)
    log->push_back(st.mtextRichEditorPlain
                       ? "TEXT — edit in place; Enter or a click outside keeps it; Esc cancels."
                       : "MTEXT — edit in place; Ctrl+Enter or a click outside keeps it; Esc cancels.");
}

// In-place editor for a native paper-space text (REQ-039 phase 2): the SAME editor as model text, retargeted
// to the active layout's paperTexts store. Plain box for Kind::Text, rich box for Kind::Mtext.
void OpenPaperTextEditor(AppCommandState& st, int layoutIndex, int textIndex, std::vector<std::string>* log) {
  if (layoutIndex < 0 || static_cast<size_t>(layoutIndex) >= st.drawing.paperLayouts.size())
    return;
  PaperLayout& L = st.drawing.paperLayouts[static_cast<size_t>(layoutIndex)];
  if (textIndex < 0 || static_cast<size_t>(textIndex) >= L.paperTexts.size())
    return;
  CadAnnotation& a = L.paperTexts[static_cast<size_t>(textIndex)];
  CloseMtextRichEditorUi(st);
  st.mtextRichEditorPlacement = false;
  st.mtextRichEditorPaper = true;
  st.mtextRichEditorPaperLayout = layoutIndex;
  st.mtextRichEditorPlain = (a.kind == CadAnnotation::Kind::Text);
  st.mtextRichEditorAnnIndex = textIndex;
  st.mtextRichEditorBuf = a.text;
  st.mtextRichEditorOpen = true;
  st.mtextRichEditorFocusRequest = true;
  if (log)
    log->push_back(st.mtextRichEditorPlain
                       ? "Paper text — edit in place; Enter or a click outside keeps it; Esc cancels."
                       : "Paper MTEXT — edit in place; Ctrl+Enter or a click outside keeps it; Esc cancels.");
}

void CommitMtextRichEditor(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.mtextRichEditorOpen)
    return;
  using K = AppCommandState::Kind;
  if (st.mtextRichEditorPlacement) {
    auto* ms = st.sessionAs<stepengine::MtextSession>();
    if (!ms || ms->phase != stepengine::MtextPhase::WaitString) {
      CloseMtextRichEditorUi(st);
      return;
    }
    const std::string normalized = MtextRichNormalize(st.mtextRichEditorBuf);
    if (!StringUtil::trimCopy(MtextRichFlattenToPlain(normalized)).empty()) {
      PushUndoSnapshot(st, "MTEXT");
      CadAnnotation ann;
      ann.kind = CadAnnotation::Kind::Mtext;
      ann.boxMinX = std::min(ms->x1, ms->x2);
      ann.boxMinY = std::min(ms->y1, ms->y2);
      ann.boxMaxX = std::max(ms->x1, ms->x2);
      ann.boxMaxY = std::max(ms->y1, ms->y2);
      ann.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
      ann.text = normalized;
      ann.insZ = CadCommitElevation(st);
      StampActiveTextStyleOnNewText(st, ann);
      // Issue #1667: the insertion is the attachment point (top-left), and an annotative MTEXT stores
      // the box the user dragged at the drawing scale, so it draws exactly there at the current scale.
      CadMtextSyncInsertion(ann);
      const float factor = CadMtextModelDisplayFactor(st, ann);
      if (std::fabs(factor - 1.f) > 1.e-6f) CadMtextTransform(ann, [](float*, float*) {}, 0.f, 1.f / factor);
      CadMtextFitHeight(st, ann);  // the dragged width wraps; the height follows the text, as in AutoCAD
      st.drawing.cadAnnotations.push_back(std::move(ann));
      st.drawing.cadAnnotationAttrs.push_back(MakeNewEntityAttrs(st));
      BumpCadGpuCache(st);
      log.push_back("MTEXT placed.");
    } else
      log.push_back("MTEXT — empty; canceled.");
    stepengine::EndSession(st);
    CloseMtextRichEditorUi(st);
    return;
  }
  // Edit an existing text object (model cadAnnotations or paper paperTexts; MTEXT rich or TEXT plain).
  const bool paper = st.mtextRichEditorPaper;
  const bool plain = st.mtextRichEditorPlain;
  if (MtextRichEditorTargetAnnotation(st)) {
    const bool marker = st.mtextRichEditorMarkerIndex >= 0;  // a Position Marker's label (REQ-359)
    const bool multileader = st.mtextRichEditorMultileaderIndex >= 0;  // REQ-367
    // The label typed right after placing belongs to the placement's undo step.
    if (!(marker && st.mtextRichEditorMarkerJustPlaced) &&
        !(multileader && st.mtextRichEditorMultileaderJustPlaced))
      PushUndoSnapshot(st, marker ? "Position Marker label"
                                  : multileader ? "Multileader label"
                                                : paper ? "Paper text edit"
                                                        : (plain ? "TEXT edit" : "MTEXT edit"));
    // Re-resolve after the snapshot (it does not mutate the live stores, but keep the access pattern safe).
    CadAnnotation* ann = MtextRichEditorTargetAnnotation(st);
    if (ann) {
      if (plain) {
        // Single-line TEXT: store contents verbatim, collapsing any stray newlines (the box is single-line,
        // but paste can introduce them). No MTEXT normalization — that would inject [[…]] tags into TEXT.
        std::string t = st.mtextRichEditorBuf;
        for (char& c : t)
          if (c == '\n' || c == '\r')
            c = ' ';
        ann->text = std::move(t);
      } else {
        ann->text = MtextRichNormalize(st.mtextRichEditorBuf);
        const int linkedPi = paper ? -1 : SurveyPointIndexForId(st, ann->surveyPointLabelForId);
        if (linkedPi >= 0)
          RepositionSurveyLabelMtextForPoint(st, static_cast<size_t>(linkedPi));
        else if (!paper && !marker && !multileader)
          CadMtextFitHeight(st, *ann);  // issue #1667: the frame grows or shrinks with the new contents
      }
      BumpCadGpuCache(st);
      if (multileader && st.mtextRichEditorMultileaderJustPlaced && st.active == K::Mleader) {
        FinishMleaderCommand(st, log);
        return;
      }
      log.push_back(marker ? "Position Marker label updated."
                           : multileader ? "Multileader label updated."
                                         : paper ? "Paper text updated."
                                                 : (plain ? "TEXT updated." : "MTEXT updated."));
    }
  }
  CloseMtextRichEditorUi(st);
}

void CancelMtextRichEditor(AppCommandState& st, std::vector<std::string>* log) {
  if (!st.mtextRichEditorOpen)
    return;
  if (st.mtextRichEditorMultileaderIndex >= 0 && st.mtextRichEditorMultileaderJustPlaced) {
    AbandonJustPlacedMultileader(st);
    if (log)
      log->push_back("MLEADER — canceled.");
    stepengine::EndSession(st);
    CloseMtextRichEditorUi(st);
    return;
  }
  if (st.mtextRichEditorPlacement) {
    if (log)
      log->push_back("MTEXT — canceled.");
    stepengine::EndSession(st);
    CloseMtextRichEditorUi(st);
    return;
  }
  CloseMtextRichEditorUi(st);
}

void StartDimAlignedCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::DimSession>(false), /*recordAsLastCommand=*/true);
  log.push_back("DIMALIGNED — extension 1, extension 2, then offset (point away from measured line). ESC cancels.");
}

void StartDimLinearCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::DimSession>(true), /*recordAsLastCommand=*/true);
  log.push_back("DIMLINEAR — ortho distance in X or Y between extension points; third pick sets dimension line; "
                "cursor or H/V chooses horizontal vs vertical. ESC cancels.");
}

void StartDimAngularCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::DimAngularSession>(), /*recordAsLastCommand=*/true);
  log.push_back("DIMANGULAR — vertex, two ray points, then arc position (radius). Text is degrees/minutes/seconds. ESC "
                "cancels.");
}

void StartDimStyleCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.dimStyleDraft = st.drawing.activeDimensionStyle;
  st.showDimStyleDialog = true;
  log.push_back("DIMSTY — dimension style editor opened.");
}
