#pragma once

#include <GoSurvey/Document/CadDimGeom.hpp>
#include <GoSurvey/Document/MtextRichFormat.hpp>
#include <GoSurvey/Document/cadtable.hpp>
#include "DimensionStyle.hpp"
#include "PaperSpace.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

/// World-space (local storage) strokes for a dimension so Paper Space viewports and plots can
/// project them the same way as linework (issue #110 / REQ-027).

struct CadDimWorldSeg {
  double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
  enum class Kind { Extension, DimLine, Arrow } kind = Kind::DimLine;
};

struct CadDimWorldTri {
  double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
};

struct CadDimWorldStrokes {
  std::vector<CadDimWorldSeg> segs;
  std::vector<CadDimWorldTri> arrows;
  double labelX = 0.0;
  double labelY = 0.0;
  double labelRotRad = 0.0;
  bool ok = false;
};

struct CadDimStrokeParams {
  double modelUnitsPerPlottedInch = 1.0;
  double arrowSizeInches = 0.10;
  double arrowScale = 1.0;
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
[[nodiscard]] inline double CadDimModelUnitsPerPlottedInch(const CadAnnotation& a, const DimensionStyle* style,
                                                         double drawingMup,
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
  return drawingMup * static_cast<double>((std::isfinite(overall) && overall > 0.0) ? overall : 1.0);  // 0 = AutoCAD's "scale to layout"
}

/// Issue #1676: populate CadDimStrokeParams from the dimension, its style, and the active scale.
[[nodiscard]] inline CadDimStrokeParams CadDimStrokeParamsFor(
    const CadAnnotation& a, const DimensionStyle& style, double drawingMup,
    const std::vector<CadAnnotationScale>* scales, int currentScaleIndex, const Viewport* vp, bool modelSpace,
    double arrowScale) {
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
[[nodiscard]] inline double CadDimTextHeightWorld(const CadAnnotation& a, const DimensionStyle* style, double mup) {
  if (std::isfinite(a.dimTextHeightModel) && a.dimTextHeightModel > 0.0)
    return a.dimTextHeightModel;
  const double inches = (style != nullptr && !a.ovHeight) ? style->textSizeInches : a.plottedHeightInches;
  return inches * (std::max)(mup, 1.0e-6);
}

inline bool CadClipSegToRect(double xmin, double ymin, double xmax, double ymax, double& x0, double& y0, double& x1,
                             double& y1) {
  double t0 = 0.0, t1 = 1.0;
  const double dx = x1 - x0, dy = y1 - y0;
  auto clip = [&](double p, double q) {
    if (p == 0.0)
      return q >= 0.0;
    const double r = q / p;
    if (p < 0.0) {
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
    const double nx0 = x0 + t0 * dx, ny0 = y0 + t0 * dy;
    const double nx1 = x0 + t1 * dx, ny1 = y0 + t1 * dy;
    x0 = nx0;
    y0 = ny0;
    x1 = nx1;
    y1 = ny1;
    return true;
  }
  return false;
}

inline void CadDimPushSeg(CadDimWorldStrokes* out, double x0, double y0, double x1, double y1, CadDimWorldSeg::Kind k) {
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

inline double CadDimArrowHalfWidth(DimArrowType type, double length) {
  // AutoCAD's built-in closed arrowheads are one third as wide as they are long.
  if (type == DimArrowType::ClosedFilled || type == DimArrowType::ClosedBlank)
    return length / 6.0;
  return length * 0.48;
}

inline void CadDimPushArrow(CadDimWorldStrokes* out, DimArrowType type, double tipx, double tipy, double dirx, double diry,
                            double alen) {
  if (!out)
    return;
  const double len = std::hypot(dirx, diry);
  if (len < 1.0e-8)
    return;
  const double ux = dirx / len, uy = diry / len;
  const double hw = CadDimArrowHalfWidth(type, alen);
  const double ox = -uy * hw, oy = ux * hw;
  const double bx = tipx + ux * alen, by = tipy + uy * alen;
  if (type == DimArrowType::None)
    return;
  if (type == DimArrowType::Tick) {
    const double dx = (ux - uy) * hw, dy = (uy + ux) * hw;
    CadDimPushSeg(out, tipx - dx, tipy - dy, tipx + dx, tipy + dy, CadDimWorldSeg::Kind::Arrow);
    return;
  }
  if (type == DimArrowType::Dot) {
    constexpr int sides = 16;
    for (int i = 0; i < sides; ++i) {
      const double a = i * 6.28318530718 / sides, b = (i + 1) * 6.28318530718 / sides;
      const double x0 = tipx + std::cos(a) * hw, y0 = tipy + std::sin(a) * hw;
      const double x1 = tipx + std::cos(b) * hw, y1 = tipy + std::sin(b) * hw;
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
  double sx1 = 0.0, sy1 = 0.0, sx2 = 0.0, sy2 = 0.0, tx = 0.0, ty = 0.0, nx = 0.0, ny = 0.0, meas = 0.0;
  if (!CadDimAnyGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas))
    return false;
  const double mup = std::max<double>(p.modelUnitsPerPlottedInch, 1.e-6f);
  const double gap = p.style ? static_cast<double>(StyleNumber(p.style->props, "offsetFromOrigin",
      std::clamp(0.012 * meas, 1.0e-5 * meas, 0.12 * meas) / mup)) * mup :
      std::clamp(0.012 * meas, 1.0e-5 * meas, 0.12 * meas);
  const double over = p.style ? static_cast<double>(StyleNumber(p.style->props, "extendBeyondDimLines",
      std::clamp(0.02 * meas, 1.0e-5 * meas, 0.1 * meas) / mup)) * mup :
      std::clamp(0.02 * meas, 1.0e-5 * meas, 0.1 * meas);
  const double leg1 = std::hypot(sx1 - a.dimExt1X, sy1 - a.dimExt1Y);
  const double fixed = p.style && StyleFlag(p.style->props, "fixedLengthExt") ?
      static_cast<double>(StyleNumber(p.style->props, "fixedLengthExtValue", 1)) * mup : -1.0;
  const double u1 = leg1 > 1.0e-8 ? (fixed >= 0 ? std::max(0.0, leg1 - fixed) : std::min(gap, leg1)) / leg1 : 0.0;
  const double ex1 = a.dimExt1X + (sx1 - a.dimExt1X) * u1;
  const double ey1 = a.dimExt1Y + (sy1 - a.dimExt1Y) * u1;
  const double leg2 = std::hypot(sx2 - a.dimExt2X, sy2 - a.dimExt2Y);
  const double u2 = leg2 > 1.0e-8 ? (fixed >= 0 ? std::max(0.0, leg2 - fixed) : std::min(gap, leg2)) / leg2 : 0.0;
  const double ex2 = a.dimExt2X + (sx2 - a.dimExt2X) * u2;
  const double ey2 = a.dimExt2Y + (sy2 - a.dimExt2Y) * u2;
  // Each extension line runs past the dimension line, away from its own measured point (AutoCAD
  // DIMEXE). A linear dimension's two points can lie on opposite sides of its line.
  const auto sideOf = [&](double px, double py, double lx, double ly) {
    const double d = (lx - px) * nx + (ly - py) * ny;
    return d < -1.e-12 ? -1.0 : d > 1.e-12 ? 1.0 : (a.dimSignedOffset < 0.0 ? -1.0 : 1.0);
  };
  const double side1 = sideOf(a.dimExt1X, a.dimExt1Y, sx1, sy1);
  const double side2 = sideOf(a.dimExt2X, a.dimExt2Y, sx2, sy2);
  if (!p.style || !StyleFlag(p.style->props, "suppressExt1"))
    CadDimPushSeg(out, ex1, ey1, sx1 + nx * side1 * over, sy1 + ny * side1 * over, CadDimWorldSeg::Kind::Extension);
  if (!p.style || !StyleFlag(p.style->props, "suppressExt2"))
    CadDimPushSeg(out, ex2, ey2, sx2 + nx * side2 * over, sy2 + ny * side2 * over, CadDimWorldSeg::Kind::Extension);
  const double styleArrowWorld = p.arrowSizeInches * (std::max)(p.modelUnitsPerPlottedInch, 1.0e-6);
  const double alenW = (std::isfinite(a.dimArrowSizeModel) && a.dimArrowSizeModel > 0.0)
      ? static_cast<double>(a.dimArrowSizeModel)  // issue #1676
      : p.style ? styleArrowWorld * p.arrowScale :
      (std::max)(styleArrowWorld * p.arrowScale * 0.10, p.arrowScale * 0.012 * meas);
  const double dlen = std::hypot(sx2 - sx1, sy2 - sy1);
  if (dlen > 1.0e-6) {
    const double ux = (sx2 - sx1) / dlen, uy = (sy2 - sy1) / dlen;
    const bool first = !p.style || !StyleFlag(p.style->props, "suppressDim1");
    const bool second = !p.style || !StyleFlag(p.style->props, "suppressDim2");
    const DimArrowType secondArrow = CadDimSecondArrowType(p);
    const double arrowLength = (std::max)(0.0, alenW);
    const double firstLength = first && CadDimDirectionalArrow(p.arrowType) ? arrowLength : 0.0;
    const double secondLength = second && CadDimDirectionalArrow(secondArrow) ? arrowLength : 0.0;
    // Fit by moving directional arrows outside the extension lines, preserving their size.
    bool outside = firstLength + secondLength > dlen;
    if (p.style && !outside) {  // or because the text needs the room, when the style moves arrows first
      const auto option = StyleProperty(p.style->props, "fitOption");
      if (option == "Arrows" || option == "Both text and arrows") {
        const std::string text = MtextRichFlattenToPlain(
            a.dimensionTextOverride.empty() ? DimensionStyles::FormatLinearDim(meas, *p.style) : a.dimensionTextOverride);
        const double textRoom = CadTableEstimatedTextWidth(text, CadDimTextHeightWorld(a, p.style, p.modelUnitsPerPlottedInch)) +
                                2.0 * StyleNumber(p.style->props, "textOffset", .0625) * mup;
        outside = firstLength + secondLength + textRoom > dlen;
      }
    }
    if (outside) {
      // Leave a dimension-line stub one arrow length beyond each outside arrow's base.
      if (firstLength > 0.0)
        CadDimPushSeg(out, sx1 - ux * 2.0 * firstLength, sy1 - uy * 2.0 * firstLength,
                     sx1 - ux * firstLength, sy1 - uy * firstLength, CadDimWorldSeg::Kind::DimLine);
      if (secondLength > 0.0)
        CadDimPushSeg(out, sx2 + ux * secondLength, sy2 + uy * secondLength,
                     sx2 + ux * 2.0 * secondLength, sy2 + uy * 2.0 * secondLength, CadDimWorldSeg::Kind::DimLine);
    } else {
      const double base1x = sx1 + ux * firstLength, base1y = sy1 + uy * firstLength;
      const double base2x = sx2 - ux * secondLength, base2y = sy2 - uy * secondLength;
      const double mx = (base1x + base2x) * .5, my = (base1y + base2y) * .5;
      if (first && second) CadDimPushSeg(out, base1x, base1y, base2x, base2y, CadDimWorldSeg::Kind::DimLine);
      else if (first) CadDimPushSeg(out, base1x, base1y, mx, my, CadDimWorldSeg::Kind::DimLine);
      else if (second) CadDimPushSeg(out, mx, my, base2x, base2y, CadDimWorldSeg::Kind::DimLine);
    }
    const double dir = outside ? -1.0 : 1.0;
    if (first && arrowLength > 0.0)
      CadDimPushArrow(out, p.arrowType, sx1, sy1, ux * dir, uy * dir, arrowLength);
    if (second && arrowLength > 0.0)
      CadDimPushArrow(out, secondArrow, sx2, sy2, -ux * dir, -uy * dir, arrowLength);
  }
  return true;
}

inline bool CadDimBuildAngularStrokes(const CadAnnotation& a, const CadDimStrokeParams& p, CadDimWorldStrokes* out) {
  if (!out)
    return false;
  double a1 = 0.0, a2 = 0.0, sweep = 0.0, theta = 0.0, bisx = 0.0, bisy = 0.0;
  if (!CadDimAngularComputeFrame(a, &a1, &a2, &sweep, &bisx, &bisy, &theta))
    return false;
  const double R = (std::max)(a.dimSignedOffset, 1.e-6);
  const double vx = a.dimAngVertexX, vy = a.dimAngVertexY;
  const double hWorld = CadDimTextHeightWorld(a, p.style, p.modelUnitsPerPlottedInch);  // issue #1676
  const double gapWorld = p.style ? static_cast<double>(StyleNumber(p.style->props, "offsetFromOrigin", .012)) * p.modelUnitsPerPlottedInch :
      (std::max)(0.12 * hWorld, 0.015 * R);
  const double overWorld = p.style ? static_cast<double>(StyleNumber(p.style->props, "extendBeyondDimLines", .02)) * p.modelUnitsPerPlottedInch :
      (std::max)(0.08 * hWorld, 0.01 * R);
  const double startWorld = p.style && StyleFlag(p.style->props, "fixedLengthExt") ?
      std::max(0.0, R - static_cast<double>(StyleNumber(p.style->props, "fixedLengthExtValue", 1)) * p.modelUnitsPerPlottedInch) : gapWorld;
  if (!p.style || !StyleFlag(p.style->props, "suppressExt1"))
    CadDimPushSeg(out, vx + std::cos(a1) * startWorld, vy + std::sin(a1) * startWorld, vx + std::cos(a1) * (R + overWorld),
                vy + std::sin(a1) * (R + overWorld), CadDimWorldSeg::Kind::Extension);
  if (!p.style || !StyleFlag(p.style->props, "suppressExt2"))
    CadDimPushSeg(out, vx + std::cos(a2) * startWorld, vy + std::sin(a2) * startWorld, vx + std::cos(a2) * (R + overWorld),
                vy + std::sin(a2) * (R + overWorld), CadDimWorldSeg::Kind::Extension);
  constexpr int kSegs = 32;
  const bool centeredText = p.style && StyleProperty(p.style->props, "textVertical") == "Centered";
  const double gapAng = centeredText ? (hWorld * 1.8) / R : 0.0;
  const double mid = a1 + sweep * 0.5;
  for (int i = 0; i < kSegs; ++i) {
    if (p.style && StyleFlag(p.style->props, i < kSegs / 2 ? "suppressDim1" : "suppressDim2")) continue;
    const double aa = a1 + sweep * (static_cast<double>(i) / kSegs);
    const double ab = a1 + sweep * (static_cast<double>(i + 1) / kSegs);
    if (std::fabs(aa - mid) < gapAng * 0.5 || std::fabs(ab - mid) < gapAng * 0.5)
      continue;
    if (centeredText && ((aa < mid && ab > mid) || (aa > mid && ab < mid)))
      continue;
    CadDimPushSeg(out, vx + std::cos(aa) * R, vy + std::sin(aa) * R, vx + std::cos(ab) * R, vy + std::sin(ab) * R,
                  CadDimWorldSeg::Kind::DimLine);
  }
  const double styleArrowWorld = p.arrowSizeInches * (std::max)(p.modelUnitsPerPlottedInch, 1.0e-6);
  const double arcLen = R * std::fabs(sweep);
  const double arrowWorld = (std::isfinite(a.dimArrowSizeModel) && a.dimArrowSizeModel > 0.0)
      ? static_cast<double>(a.dimArrowSizeModel)  // issue #1676
      : p.style ? styleArrowWorld * p.arrowScale :
      (std::max)(styleArrowWorld * p.arrowScale * 0.10, p.arrowScale * 0.012 * arcLen);
  const bool first = !p.style || !StyleFlag(p.style->props, "suppressDim1");
  const bool second = !p.style || !StyleFlag(p.style->props, "suppressDim2");
  const DimArrowType secondArrow = CadDimSecondArrowType(p);
  const double arrowLength = (std::max)(0.0, arrowWorld);
  const double firstLength = first && CadDimDirectionalArrow(p.arrowType) ? arrowLength : 0.0;
  const double secondLength = second && CadDimDirectionalArrow(secondArrow) ? arrowLength : 0.0;
  // The arrowheads follow the endpoint tangents. Their projections onto the chord
  // must fit without crossing, including the inward corner of each arrowhead.
  const double halfSweep = 0.5 * std::fabs(sweep);
  const double sinHalf = std::sin(halfSweep);
  const double widths = CadDimArrowHalfWidth(p.arrowType, firstLength) + CadDimArrowHalfWidth(secondArrow, secondLength);
  const double combinedReach = (firstLength + secondLength) * std::cos(halfSweep) + widths * sinHalf;
  const bool outside = firstLength + secondLength > arcLen || combinedReach > 2.0 * R * sinHalf;
  const double dir = sweep < 0.0 ? -1.0 : 1.0;
  const double t1x = -std::sin(a1) * dir, t1y = std::cos(a1) * dir;
  const double t2x = std::sin(a2) * dir, t2y = -std::cos(a2) * dir;
  const double x1 = vx + std::cos(a1) * R, y1 = vy + std::sin(a1) * R;
  const double x2 = vx + std::cos(a2) * R, y2 = vy + std::sin(a2) * R;
  if (outside) {
    if (firstLength > 0.0)
      CadDimPushSeg(out, x1 - t1x * firstLength, y1 - t1y * firstLength, x1, y1, CadDimWorldSeg::Kind::DimLine);
    if (secondLength > 0.0)
      CadDimPushSeg(out, x2 - t2x * secondLength, y2 - t2y * secondLength, x2, y2, CadDimWorldSeg::Kind::DimLine);
  }
  const double arrowDir = outside ? -1.0 : 1.0;
  if (first && arrowLength > 0.0)
    CadDimPushArrow(out, p.arrowType, x1, y1, t1x * arrowDir, t1y * arrowDir, arrowLength);
  if (second && arrowLength > 0.0)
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
  out->labelRotRad = a.rotationRad;  // set along the line, reading upright in the UCS it was drawn in
  // p.modelUnitsPerPlottedInch is already the dimension's own scale, Overall scale included
  // (CadDimModelUnitsPerPlottedInch, issue #1676) — callers resolve it, nothing rescales it here.
  const CadDimStrokeParams& effective = p;
  bool built = false;
  if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear)
    built = CadDimBuildLinearStrokes(a, effective, out);
  else if (a.kind == CadAnnotation::Kind::DimAngular)
    built = CadDimBuildAngularStrokes(a, effective, out);
  const double mup = (std::max)(effective.modelUnitsPerPlottedInch, 1.0e-6);
  const double h = (std::max)(CadDimTextHeightWorld(a, p.style, mup), 1.0e-6);
  // Issue #1676: a label nobody has moved sits just beyond the dimension line at the CURRENT text
  // height (the placement DIM* commits with), so a larger annotation scale lifts it clear of the line
  // instead of growing it over the line. A styled placement below still takes precedence; a label that was
  // moved, or that a drawing file placed, stays where it is.
  if (built && !a.dimTextUserPlaced) {
    if (a.kind == CadAnnotation::Kind::DimAngular) {
      double a1 = 0, a2 = 0, sweep = 0, bx = 0, by = 0, theta = 0;
      if (CadDimAngularComputeFrame(a, &a1, &a2, &sweep, &bx, &by, &theta)) {
        const double R = (std::max)(a.dimSignedOffset, 1.e-6);
        const double midAng = a1 + 0.5 * sweep;
        out->labelX = a.dimAngVertexX + std::cos(midAng) * R + bx * 1.12 * h;
        out->labelY = a.dimAngVertexY + std::sin(midAng) * R + by * 1.12 * h;
      }
    } else {
      double x1 = 0, y1 = 0, x2 = 0, y2 = 0, tx = 0, ty = 0, nx = 0, ny = 0, measured = 0;
      if (CadDimAnyGeometry(a, &x1, &y1, &x2, &y2, &tx, &ty, &nx, &ny, &measured)) {
        const double side = a.dimSignedOffset < -1.0e-8 ? -1.0 : 1.0;
        out->labelX = 0.5 * (x1 + x2) + nx * side * 1.08 * h;
        out->labelY = 0.5 * (y1 + y2) + ny * side * 1.08 * h;
      }
    }
  }
  if (built && p.style && !a.dimTextUserPlaced) {
    const auto& style = *p.style;
    const double gap = static_cast<double>(StyleNumber(style.props, "textOffset", .0625)) * mup;
    const auto vertical = StyleProperty(style.props, "textVertical",
        style.textAlign == DimTextAlign::Above ? "Above" : style.textAlign == DimTextAlign::Beside ? "Outside" : "Centered");
    if (a.kind == CadAnnotation::Kind::DimAngular) {
      double a1=0, a2=0, sweep=0, bx=0, by=0, theta=0;
      if (CadDimAngularComputeFrame(a, &a1, &a2, &sweep, &bx, &by, &theta) &&
          (style.props.count("textVertical") || style.textAlign != DimTextAlign::Center)) {
        const double radius = a.dimSignedOffset + (vertical == "Centered" ? 0 : gap + h * .5);
        out->labelX = a.dimAngVertexX + bx * radius; out->labelY = a.dimAngVertexY + by * radius;
      }
    } else {
      double x1=0,y1=0,x2=0,y2=0,tx=0,ty=0,nx=0,ny=0,measured=0;
      if (CadDimAnyGeometry(a, &x1, &y1, &x2, &y2, &tx, &ty, &nx, &ny, &measured)) {
        if (style.props.count("textVertical") || style.props.count("textHorizontal") || style.textAlign != DimTextAlign::Center) {
          out->labelX = (x1 + x2) * .5; out->labelY = (y1 + y2) * .5;
          const auto horizontal = StyleProperty(style.props, "textHorizontal", "Centered");
          const double halfLabel = std::max(h, static_cast<double>(a.text.size()) * h * .3);
          if (horizontal == "At Ext Line 1" || horizontal == "Over Ext Line 1") {
            out->labelX = x1 + tx * (halfLabel + gap); out->labelY = y1 + ty * (halfLabel + gap);
          } else if (horizontal == "At Ext Line 2" || horizontal == "Over Ext Line 2") {
            out->labelX = x2 - tx * (halfLabel + gap); out->labelY = y2 - ty * (halfLabel + gap);
          }
          if (vertical != "Centered") {
            const double sign = a.dimSignedOffset < 0 ? -1.0 : 1.0;
            out->labelX += nx * sign * (gap + h * .5); out->labelY += ny * sign * (gap + h * .5);
          }
        }
      }
    }
  }
  if (built && p.style && StyleProperty(p.style->props, "textAlignment") == "Horizontal") out->labelRotRad = 0;
  out->ok = built;
  return built;
}
