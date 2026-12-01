#pragma once

#include <GoSurvey/Document/CadDimGeom.hpp>
#include "DimensionStyle.hpp"
#include "PaperSpace.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

/// World-space (local storage) strokes for a dimension so Paper Space viewports and plots can
/// project them the same way as linework (issue #110 / REQ-027).

struct CadDimWorldSeg {
  float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
  enum class Kind { Extension, DimLine, Arrow } kind = Kind::DimLine;
};

struct CadDimWorldTri {
  float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f, x2 = 0.f, y2 = 0.f;
};

struct CadDimWorldStrokes {
  std::vector<CadDimWorldSeg> segs;
  std::vector<CadDimWorldTri> arrows;
  float labelX = 0.f;
  float labelY = 0.f;
  float labelRotRad = 0.f;
  bool ok = false;
};

struct CadDimStrokeParams {
  float modelUnitsPerPlottedInch = 1.f;
  float arrowSizeInches = 0.10f;
  float arrowScale = 1.f;
  DimArrowType arrowType = DimArrowType::ClosedFilled;
  const DimensionStyle* style = nullptr;
};

inline bool CadAnnotationIsDimension(const CadAnnotation& a) {
  return a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear ||
         a.kind == CadAnnotation::Kind::DimAngular;
}

/// Issue #1676: the ONE scale a dimension is sized by — text, arrows, lines, offsets and label
/// placement all read it, so they can no longer disagree. Annotative when the dimension OR its style
/// says so: the viewport's annotation scale on a sheet (\p vp), the current annotation scale in model
/// space. Otherwise the drawing plot scale times the style's Overall scale (DIMSCALE).
[[nodiscard]] inline float CadDimModelUnitsPerPlottedInch(const CadAnnotation& a, const DimensionStyle* style,
                                                         float drawingMup,
                                                         const std::vector<CadAnnotationScale>* scales,
                                                         int currentScaleIndex, const Viewport* vp,
                                                         bool modelSpace) {
  const bool annotative = a.annotative || (style != nullptr && StyleFlag(style->props, "annotative"));
  if (annotative) {
    if (vp != nullptr)
      return ViewportAnnotationScaleModelUnitsPerPaperInch(*vp, scales);
    if (modelSpace)
      return ModelSpaceAnnotativeModelUnitsPerPlottedInch(drawingMup, scales, currentScaleIndex);
    return drawingMup;
  }
  const double overall = style != nullptr ? StyleNumber(style->props, "overallScale", 1) : 1.0;
  return drawingMup * static_cast<float>((std::isfinite(overall) && overall > 0.0) ? overall : 1.0);  // 0 = AutoCAD's "scale to layout"
}

/// Issue #1676: populate CadDimStrokeParams from the dimension, its style, and the active scale.
[[nodiscard]] inline CadDimStrokeParams CadDimStrokeParamsFor(
    const CadAnnotation& a, const DimensionStyle& style, float drawingMup,
    const std::vector<CadAnnotationScale>* scales, int currentScaleIndex, const Viewport* vp, bool modelSpace,
    float arrowScale) {
  CadDimStrokeParams p;
  p.modelUnitsPerPlottedInch =
      CadDimModelUnitsPerPlottedInch(a, &style, drawingMup, scales, currentScaleIndex, vp, modelSpace);
  p.arrowSizeInches = style.arrowSizeInches;
  p.arrowScale = arrowScale;
  p.arrowType = style.arrowType;
  p.style = &style;
  return p;
}

/// Issue #1676: label height in model units. A per-dimension override (model units) wins outright;
/// otherwise the style's height (or a per-dimension plotted-inch override) at scale \p mup.
[[nodiscard]] inline float CadDimTextHeightWorld(const CadAnnotation& a, const DimensionStyle* style, float mup) {
  if (std::isfinite(a.dimTextHeightModel) && a.dimTextHeightModel > 0.0)
    return static_cast<float>(a.dimTextHeightModel);
  const float inches = (style != nullptr && !a.ovHeight) ? style->textSizeInches : a.plottedHeightInches;
  return inches * (std::max)(mup, 1.e-6f);
}

inline bool CadClipSegToRect(float xmin, float ymin, float xmax, float ymax, float& x0, float& y0, float& x1,
                             float& y1) {
  float t0 = 0.f, t1 = 1.f;
  const float dx = x1 - x0, dy = y1 - y0;
  auto clip = [&](float p, float q) {
    if (p == 0.f)
      return q >= 0.f;
    const float r = q / p;
    if (p < 0.f) {
      if (r > t1)
        return false;
      if (r > t0)
        t0 = r;
    } else {
      if (r < t0)
        return false;
      if (r < t1)
        t1 = r;
    }
    return true;
  };
  if (clip(-dx, x0 - xmin) && clip(dx, xmax - x0) && clip(-dy, y0 - ymin) && clip(dy, ymax - y0)) {
    const float nx0 = x0 + t0 * dx, ny0 = y0 + t0 * dy;
    const float nx1 = x0 + t1 * dx, ny1 = y0 + t1 * dy;
    x0 = nx0;
    y0 = ny0;
    x1 = nx1;
    y1 = ny1;
    return true;
  }
  return false;
}

inline void CadDimPushSeg(CadDimWorldStrokes* out, float x0, float y0, float x1, float y1, CadDimWorldSeg::Kind k) {
  if (!out)
    return;
  CadDimWorldSeg s;
  s.x0 = x0;
  s.y0 = y0;
  s.x1 = x1;
  s.y1 = y1;
  s.kind = k;
  out->segs.push_back(s);
}

inline float CadDimArrowHalfWidth(DimArrowType type, float length) {
  // AutoCAD's built-in closed arrowheads are one third as wide as they are long.
  if (type == DimArrowType::ClosedFilled || type == DimArrowType::ClosedBlank)
    return length / 6.f;
  return length * 0.48f;
}

inline void CadDimPushArrow(CadDimWorldStrokes* out, DimArrowType type, float tipx, float tipy, float dirx, float diry,
                            float alen) {
  if (!out)
    return;
  const float len = std::hypot(dirx, diry);
  if (len < 1.e-8f)
    return;
  const float ux = dirx / len, uy = diry / len;
  const float hw = CadDimArrowHalfWidth(type, alen);
  const float ox = -uy * hw, oy = ux * hw;
  const float bx = tipx + ux * alen, by = tipy + uy * alen;
  if (type == DimArrowType::None)
    return;
  if (type == DimArrowType::Tick) {
    const float dx = (ux - uy) * hw, dy = (uy + ux) * hw;
    CadDimPushSeg(out, tipx - dx, tipy - dy, tipx + dx, tipy + dy, CadDimWorldSeg::Kind::Arrow);
    return;
  }
  if (type == DimArrowType::Dot) {
    constexpr int sides = 16;
    for (int i = 0; i < sides; ++i) {
      const float a = i * 6.28318530718f / sides, b = (i + 1) * 6.28318530718f / sides;
      const float x0 = tipx + std::cos(a) * hw, y0 = tipy + std::sin(a) * hw;
      const float x1 = tipx + std::cos(b) * hw, y1 = tipy + std::sin(b) * hw;
      CadDimPushSeg(out, x0, y0, x1, y1, CadDimWorldSeg::Kind::Arrow);
      out->arrows.push_back({tipx, tipy, x0, y0, x1, y1});
    }
    return;
  }
  CadDimWorldTri t;
  t.x0 = tipx;
  t.y0 = tipy;
  t.x1 = bx + ox;
  t.y1 = by + oy;
  t.x2 = bx - ox;
  t.y2 = by - oy;
  if (type == DimArrowType::ClosedFilled) out->arrows.push_back(t);
  CadDimPushSeg(out, t.x0, t.y0, t.x1, t.y1, CadDimWorldSeg::Kind::Arrow);
  if (type != DimArrowType::Open) CadDimPushSeg(out, t.x1, t.y1, t.x2, t.y2, CadDimWorldSeg::Kind::Arrow);
  CadDimPushSeg(out, t.x2, t.y2, t.x0, t.y0, CadDimWorldSeg::Kind::Arrow);
}

inline bool CadDimDirectionalArrow(DimArrowType type) {
  return type == DimArrowType::ClosedFilled || type == DimArrowType::ClosedBlank || type == DimArrowType::Open;
}

inline DimArrowType CadDimSecondArrowType(const CadDimStrokeParams& p) {
  if (p.style) {
    const auto name = StyleProperty(p.style->props, "arrow2");
    for (int i = 0; i <= static_cast<int>(DimArrowType::None); ++i) {
      const auto type = static_cast<DimArrowType>(i);
      if (name == DimArrowTypeName(type)) return type;
    }
  }
  return p.arrowType;
}

inline bool CadDimBuildLinearStrokes(const CadAnnotation& a, const CadDimStrokeParams& p, CadDimWorldStrokes* out) {
  if (!out)
    return false;
  float sx1 = 0.f, sy1 = 0.f, sx2 = 0.f, sy2 = 0.f, tx = 0.f, ty = 0.f, nx = 0.f, ny = 0.f, meas = 0.f;
  if (!CadDimAnyGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas))
    return false;
  const float mup = std::max(p.modelUnitsPerPlottedInch, 1.e-6f);
  const float gap = p.style ? static_cast<float>(StyleNumber(p.style->props, "offsetFromOrigin",
      std::clamp(0.012f * meas, 1.e-5f * meas, 0.12f * meas) / mup)) * mup :
      std::clamp(0.012f * meas, 1.e-5f * meas, 0.12f * meas);
  const float over = p.style ? static_cast<float>(StyleNumber(p.style->props, "extendBeyondDimLines",
      std::clamp(0.02f * meas, 1.e-5f * meas, 0.1f * meas) / mup)) * mup :
      std::clamp(0.02f * meas, 1.e-5f * meas, 0.1f * meas);
  const float leg1 = std::hypot(sx1 - a.dimExt1X, sy1 - a.dimExt1Y);
  const float fixed = p.style && StyleFlag(p.style->props, "fixedLengthExt") ?
      static_cast<float>(StyleNumber(p.style->props, "fixedLengthExtValue", 1)) * mup : -1.f;
  const float u1 = leg1 > 1.e-8f ? (fixed >= 0 ? std::max(0.f, leg1 - fixed) : std::min(gap, leg1)) / leg1 : 0.f;
  const float ex1 = a.dimExt1X + (sx1 - a.dimExt1X) * u1;
  const float ey1 = a.dimExt1Y + (sy1 - a.dimExt1Y) * u1;
  const float leg2 = std::hypot(sx2 - a.dimExt2X, sy2 - a.dimExt2Y);
  const float u2 = leg2 > 1.e-8f ? (fixed >= 0 ? std::max(0.f, leg2 - fixed) : std::min(gap, leg2)) / leg2 : 0.f;
  const float ex2 = a.dimExt2X + (sx2 - a.dimExt2X) * u2;
  const float ey2 = a.dimExt2Y + (sy2 - a.dimExt2Y) * u2;
  // Each extension line runs past the dimension line, away from its own measured point (AutoCAD
  // DIMEXE). A linear dimension's two points can lie on opposite sides of its line.
  const auto sideOf = [&](double px, double py, float lx, float ly) {
    const double d = (lx - px) * nx + (ly - py) * ny;
    return d < -1.e-12 ? -1.f : d > 1.e-12 ? 1.f : (a.dimSignedOffset < 0.0 ? -1.f : 1.f);
  };
  const float side1 = sideOf(a.dimExt1X, a.dimExt1Y, sx1, sy1);
  const float side2 = sideOf(a.dimExt2X, a.dimExt2Y, sx2, sy2);
  if (!p.style || !StyleFlag(p.style->props, "suppressExt1"))
    CadDimPushSeg(out, ex1, ey1, sx1 + nx * side1 * over, sy1 + ny * side1 * over, CadDimWorldSeg::Kind::Extension);
  if (!p.style || !StyleFlag(p.style->props, "suppressExt2"))
    CadDimPushSeg(out, ex2, ey2, sx2 + nx * side2 * over, sy2 + ny * side2 * over, CadDimWorldSeg::Kind::Extension);
  const float styleArrowWorld = p.arrowSizeInches * (std::max)(p.modelUnitsPerPlottedInch, 1.e-6f);
  const float alenW = (std::isfinite(a.dimArrowSizeModel) && a.dimArrowSizeModel > 0.0)
      ? static_cast<float>(a.dimArrowSizeModel)  // issue #1676
      : p.style ? styleArrowWorld * p.arrowScale :
      (std::max)(styleArrowWorld * p.arrowScale * 0.10f, p.arrowScale * 0.012f * meas);
  const float dlen = std::hypot(sx2 - sx1, sy2 - sy1);
  if (dlen > 1.e-6f) {
    const float ux = (sx2 - sx1) / dlen, uy = (sy2 - sy1) / dlen;
    const bool first = !p.style || !StyleFlag(p.style->props, "suppressDim1");
    const bool second = !p.style || !StyleFlag(p.style->props, "suppressDim2");
    const DimArrowType secondArrow = CadDimSecondArrowType(p);
    const float arrowLength = (std::max)(0.f, alenW);
    const float firstLength = first && CadDimDirectionalArrow(p.arrowType) ? arrowLength : 0.f;
    const float secondLength = second && CadDimDirectionalArrow(secondArrow) ? arrowLength : 0.f;
    // Fit by moving directional arrows outside the extension lines, preserving their size.
    const bool outside = firstLength + secondLength > dlen;
    if (outside) {
      // Leave a dimension-line stub one arrow length beyond each outside arrow's base.
      if (firstLength > 0.f)
        CadDimPushSeg(out, sx1 - ux * 2.f * firstLength, sy1 - uy * 2.f * firstLength,
                     sx1 - ux * firstLength, sy1 - uy * firstLength, CadDimWorldSeg::Kind::DimLine);
      if (secondLength > 0.f)
        CadDimPushSeg(out, sx2 + ux * secondLength, sy2 + uy * secondLength,
                     sx2 + ux * 2.f * secondLength, sy2 + uy * 2.f * secondLength, CadDimWorldSeg::Kind::DimLine);
    } else {
      const float base1x = sx1 + ux * firstLength, base1y = sy1 + uy * firstLength;
      const float base2x = sx2 - ux * secondLength, base2y = sy2 - uy * secondLength;
      const float mx = (base1x + base2x) * .5f, my = (base1y + base2y) * .5f;
      if (first && second) CadDimPushSeg(out, base1x, base1y, base2x, base2y, CadDimWorldSeg::Kind::DimLine);
      else if (first) CadDimPushSeg(out, base1x, base1y, mx, my, CadDimWorldSeg::Kind::DimLine);
      else if (second) CadDimPushSeg(out, mx, my, base2x, base2y, CadDimWorldSeg::Kind::DimLine);
    }
    const float dir = outside ? -1.f : 1.f;
    if (first && arrowLength > 0.f)
      CadDimPushArrow(out, p.arrowType, sx1, sy1, ux * dir, uy * dir, arrowLength);
    if (second && arrowLength > 0.f)
      CadDimPushArrow(out, secondArrow, sx2, sy2, -ux * dir, -uy * dir, arrowLength);
  }
  return true;
}

inline bool CadDimBuildAngularStrokes(const CadAnnotation& a, const CadDimStrokeParams& p, CadDimWorldStrokes* out) {
  if (!out)
    return false;
  float a1 = 0.f, a2 = 0.f, sweep = 0.f, theta = 0.f, bisx = 0.f, bisy = 0.f;
  if (!CadDimAngularComputeFrame(a, &a1, &a2, &sweep, &bisx, &bisy, &theta))
    return false;
  const float R = (std::max)(a.dimSignedOffset, 1.e-6);
  const float vx = a.dimAngVertexX, vy = a.dimAngVertexY;
  const float hWorld = CadDimTextHeightWorld(a, p.style, p.modelUnitsPerPlottedInch);  // issue #1676
  const float gapWorld = p.style ? static_cast<float>(StyleNumber(p.style->props, "offsetFromOrigin", .012)) * p.modelUnitsPerPlottedInch :
      (std::max)(0.12f * hWorld, 0.015f * R);
  const float overWorld = p.style ? static_cast<float>(StyleNumber(p.style->props, "extendBeyondDimLines", .02)) * p.modelUnitsPerPlottedInch :
      (std::max)(0.08f * hWorld, 0.01f * R);
  const float startWorld = p.style && StyleFlag(p.style->props, "fixedLengthExt") ?
      std::max(0.f, R - static_cast<float>(StyleNumber(p.style->props, "fixedLengthExtValue", 1)) * p.modelUnitsPerPlottedInch) : gapWorld;
  if (!p.style || !StyleFlag(p.style->props, "suppressExt1"))
    CadDimPushSeg(out, vx + std::cos(a1) * startWorld, vy + std::sin(a1) * startWorld, vx + std::cos(a1) * (R + overWorld),
                vy + std::sin(a1) * (R + overWorld), CadDimWorldSeg::Kind::Extension);
  if (!p.style || !StyleFlag(p.style->props, "suppressExt2"))
    CadDimPushSeg(out, vx + std::cos(a2) * startWorld, vy + std::sin(a2) * startWorld, vx + std::cos(a2) * (R + overWorld),
                vy + std::sin(a2) * (R + overWorld), CadDimWorldSeg::Kind::Extension);
  constexpr int kSegs = 32;
  const bool centeredText = p.style && StyleProperty(p.style->props, "textVertical") == "Centered";
  const float gapAng = centeredText ? (hWorld * 1.8f) / R : 0.f;
  const float mid = a1 + sweep * 0.5f;
  for (int i = 0; i < kSegs; ++i) {
    if (p.style && StyleFlag(p.style->props, i < kSegs / 2 ? "suppressDim1" : "suppressDim2")) continue;
    const float aa = a1 + sweep * (static_cast<float>(i) / kSegs);
    const float ab = a1 + sweep * (static_cast<float>(i + 1) / kSegs);
    if (std::fabs(aa - mid) < gapAng * 0.5f || std::fabs(ab - mid) < gapAng * 0.5f)
      continue;
    if (centeredText && ((aa < mid && ab > mid) || (aa > mid && ab < mid)))
      continue;
    CadDimPushSeg(out, vx + std::cos(aa) * R, vy + std::sin(aa) * R, vx + std::cos(ab) * R, vy + std::sin(ab) * R,
                  CadDimWorldSeg::Kind::DimLine);
  }
  const float styleArrowWorld = p.arrowSizeInches * (std::max)(p.modelUnitsPerPlottedInch, 1.e-6f);
  const float arcLen = R * std::fabs(sweep);
  const float arrowWorld = (std::isfinite(a.dimArrowSizeModel) && a.dimArrowSizeModel > 0.0)
      ? static_cast<float>(a.dimArrowSizeModel)  // issue #1676
      : p.style ? styleArrowWorld * p.arrowScale :
      (std::max)(styleArrowWorld * p.arrowScale * 0.10f, p.arrowScale * 0.012f * arcLen);
  const bool first = !p.style || !StyleFlag(p.style->props, "suppressDim1");
  const bool second = !p.style || !StyleFlag(p.style->props, "suppressDim2");
  const DimArrowType secondArrow = CadDimSecondArrowType(p);
  const float arrowLength = (std::max)(0.f, arrowWorld);
  const float firstLength = first && CadDimDirectionalArrow(p.arrowType) ? arrowLength : 0.f;
  const float secondLength = second && CadDimDirectionalArrow(secondArrow) ? arrowLength : 0.f;
  // The arrowheads follow the endpoint tangents. Their projections onto the chord
  // must fit without crossing, including the inward corner of each arrowhead.
  const float halfSweep = 0.5f * std::fabs(sweep);
  const float sinHalf = std::sin(halfSweep);
  const float widths = CadDimArrowHalfWidth(p.arrowType, firstLength) + CadDimArrowHalfWidth(secondArrow, secondLength);
  const float combinedReach = (firstLength + secondLength) * std::cos(halfSweep) + widths * sinHalf;
  const bool outside = firstLength + secondLength > arcLen || combinedReach > 2.f * R * sinHalf;
  const float dir = sweep < 0.f ? -1.f : 1.f;
  const float t1x = -std::sin(a1) * dir, t1y = std::cos(a1) * dir;
  const float t2x = std::sin(a2) * dir, t2y = -std::cos(a2) * dir;
  const float x1 = vx + std::cos(a1) * R, y1 = vy + std::sin(a1) * R;
  const float x2 = vx + std::cos(a2) * R, y2 = vy + std::sin(a2) * R;
  if (outside) {
    if (firstLength > 0.f)
      CadDimPushSeg(out, x1 - t1x * firstLength, y1 - t1y * firstLength, x1, y1, CadDimWorldSeg::Kind::DimLine);
    if (secondLength > 0.f)
      CadDimPushSeg(out, x2 - t2x * secondLength, y2 - t2y * secondLength, x2, y2, CadDimWorldSeg::Kind::DimLine);
  }
  const float arrowDir = outside ? -1.f : 1.f;
  if (first && arrowLength > 0.f)
    CadDimPushArrow(out, p.arrowType, x1, y1, t1x * arrowDir, t1y * arrowDir, arrowLength);
  if (second && arrowLength > 0.f)
    CadDimPushArrow(out, secondArrow, x2, y2, t2x * arrowDir, t2y * arrowDir, arrowLength);
  return true;
}

inline bool CadDimBuildWorldStrokes(const CadAnnotation& a, const CadDimStrokeParams& p, CadDimWorldStrokes* out) {
  if (!out)
    return false;
  out->segs.clear();
  out->arrows.clear();
  out->ok = false;
  out->labelX = a.insX;
  out->labelY = a.insY;
  out->labelRotRad = CadDimReadableTextRotation(a.rotationRad);
  // p.modelUnitsPerPlottedInch is already the dimension's own scale, Overall scale included
  // (CadDimModelUnitsPerPlottedInch, issue #1676) — callers resolve it, nothing rescales it here.
  const CadDimStrokeParams& effective = p;
  bool built = false;
  if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear)
    built = CadDimBuildLinearStrokes(a, effective, out);
  else if (a.kind == CadAnnotation::Kind::DimAngular)
    built = CadDimBuildAngularStrokes(a, effective, out);
  const float mup = (std::max)(effective.modelUnitsPerPlottedInch, 1.e-6f);
  const float h = (std::max)(CadDimTextHeightWorld(a, p.style, mup), 1.e-6f);
  // Issue #1676: a label nobody has moved sits just beyond the dimension line at the CURRENT text
  // height (the placement DIM* commits with), so a larger annotation scale lifts it clear of the line
  // instead of growing it over the line. A styled placement below still takes precedence.
  if (built && !a.dimTextUserPlaced) {
    if (a.kind == CadAnnotation::Kind::DimAngular) {
      float a1 = 0, a2 = 0, sweep = 0, bx = 0, by = 0, theta = 0;
      if (CadDimAngularComputeFrame(a, &a1, &a2, &sweep, &bx, &by, &theta)) {
        const float R = (std::max)(a.dimSignedOffset, 1.e-6);
        const float midAng = a1 + 0.5f * sweep;
        out->labelX = static_cast<float>(a.dimAngVertexX + std::cos(midAng) * R + bx * 1.12f * h);
        out->labelY = static_cast<float>(a.dimAngVertexY + std::sin(midAng) * R + by * 1.12f * h);
      }
    } else {
      float x1 = 0, y1 = 0, x2 = 0, y2 = 0, tx = 0, ty = 0, nx = 0, ny = 0, measured = 0;
      if (CadDimAnyGeometry(a, &x1, &y1, &x2, &y2, &tx, &ty, &nx, &ny, &measured)) {
        const float side = a.dimSignedOffset < -1.e-8f ? -1.f : 1.f;
        out->labelX = 0.5f * (x1 + x2) + nx * side * 1.08f * h;
        out->labelY = 0.5f * (y1 + y2) + ny * side * 1.08f * h;
      }
    }
  }
  if (built && p.style) {
    const auto& style = *p.style;
    const float gap = static_cast<float>(StyleNumber(style.props, "textOffset", .0625)) * mup;
    const auto vertical = StyleProperty(style.props, "textVertical",
        style.textAlign == DimTextAlign::Above ? "Above" : style.textAlign == DimTextAlign::Beside ? "Outside" : "Centered");
    if (a.kind == CadAnnotation::Kind::DimAngular) {
      float a1=0, a2=0, sweep=0, bx=0, by=0, theta=0;
      if (CadDimAngularComputeFrame(a, &a1, &a2, &sweep, &bx, &by, &theta) &&
          (style.props.count("textVertical") || style.textAlign != DimTextAlign::Center)) {
        const float radius = a.dimSignedOffset + (vertical == "Centered" ? 0 : gap + h * .5f);
        out->labelX = a.dimAngVertexX + bx * radius; out->labelY = a.dimAngVertexY + by * radius;
      }
    } else {
      float x1=0,y1=0,x2=0,y2=0,tx=0,ty=0,nx=0,ny=0,measured=0;
      if (CadDimAnyGeometry(a, &x1, &y1, &x2, &y2, &tx, &ty, &nx, &ny, &measured)) {
        if (style.props.count("textVertical") || style.props.count("textHorizontal") || style.textAlign != DimTextAlign::Center) {
          out->labelX = (x1 + x2) * .5f; out->labelY = (y1 + y2) * .5f;
          const auto horizontal = StyleProperty(style.props, "textHorizontal", "Centered");
          const float halfLabel = std::max(h, static_cast<float>(a.text.size()) * h * .3f);
          if (horizontal == "At Ext Line 1" || horizontal == "Over Ext Line 1") {
            out->labelX = x1 + tx * (halfLabel + gap); out->labelY = y1 + ty * (halfLabel + gap);
          } else if (horizontal == "At Ext Line 2" || horizontal == "Over Ext Line 2") {
            out->labelX = x2 - tx * (halfLabel + gap); out->labelY = y2 - ty * (halfLabel + gap);
          }
          if (vertical != "Centered") {
            const float sign = a.dimSignedOffset < 0 ? -1.f : 1.f;
            out->labelX += nx * sign * (gap + h * .5f); out->labelY += ny * sign * (gap + h * .5f);
          }
        }
      }
    }
    if (StyleProperty(style.props, "textAlignment") == "Horizontal") out->labelRotRad = 0;
  }
  out->ok = built;
  return built;
}
