#pragma once

// The plan boxes of the kinds that size themselves from drawing state (issue #1700 phase 4,
// ADR-0011): annotations (their text height follows the drawing scale), multileaders and Position
// Markers. \ref GoSurvey::Document::EntityBounds is built on these; hit testing and the paper-space
// overlay use them too. Moved unchanged from Commands.

// CadAnnotation and the multileader and marker records come in through cadblock.hpp (ADR-0010).
#include <GoSurvey/Document/CadDimGeom.hpp>
#include <GoSurvey/Document/cadblock.hpp>

#include <algorithm>
#include <cmath>

/// World height of \p a's text at the drawing scale \p modelUnitsPerPlottedInch.
inline float CadAnnotationHeightWorld(const CadAnnotation& a, float modelUnitsPerPlottedInch) {
  // Issue #1676: a dimension's model-unit text override is the same size at every scale.
  if (std::isfinite(a.dimTextHeightModel) && a.dimTextHeightModel > 0.0 &&
      (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear ||
       a.kind == CadAnnotation::Kind::DimAngular))
    return static_cast<float>(a.dimTextHeightModel);
  return a.plottedHeightInches * std::max(modelUnitsPerPlottedInch, 1.e-6f);
}

/// Axis-aligned rough bounds for hit-testing / zoom (TEXT uses estimated glyph width).
inline void CadAnnotationRoughBounds(const CadAnnotation& a, float modelUnitsPerPlottedInch, float* outMnX, float* outMnY,
                              float* outMxX, float* outMxY) {
  const float h = CadAnnotationHeightWorld(a, modelUnitsPerPlottedInch);
  if (CadAnnotationHasTextBox(a.kind)) {
    // Delegated, not duplicated — CadTextAnnotationBounds returns the same stored box. Kept as an
    // explicit early-out only because the dimension branch below must not fall through to it.
    CadTextAnnotationBounds(a, h, outMnX, outMnY, outMxX, outMxY);
    return;
  }
  if ((a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear ||
       a.kind == CadAnnotation::Kind::DimAngular) &&
      CadAnnotationTilted(a)) {
    // A tilted dimension (issue #1700): its box in its own plane, where its corners show in plan.
    CadAnnotation inPlane = a;
    inPlane.nx = 0.f;
    inPlane.ny = 0.f;
    inPlane.nz = 1.f;
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
    CadAnnotationRoughBounds(inPlane, modelUnitsPerPlottedInch, &x0, &y0, &x1, &y1);
    // Its box corners and its measured points (an angular dimension's vertex and rays).
    const double xs[7] = {x0, x1, x1, x0, a.dimExt1X, a.dimExt2X, a.dimAngVertexX};
    const double ys[7] = {y0, y0, y1, y1, a.dimExt1Y, a.dimExt2Y, a.dimAngVertexY};
    const int n = a.kind == CadAnnotation::Kind::DimAngular ? 7 : 6;
    for (int i = 0; i < n; ++i) {
      const ray3d::Vec3 q = CadAnnotationPlaneToLocal(a, xs[i], ys[i]);
      const float qx = static_cast<float>(q.x), qy = static_cast<float>(q.y);
      *outMnX = i == 0 ? qx : std::min(*outMnX, qx);
      *outMxX = i == 0 ? qx : std::max(*outMxX, qx);
      *outMnY = i == 0 ? qy : std::min(*outMnY, qy);
      *outMxY = i == 0 ? qy : std::max(*outMxY, qy);
    }
    return;
  }
  if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear) {
    float sx1 = 0.f, sy1 = 0.f, sx2 = 0.f, sy2 = 0.f, tx = 0.f, ty = 0.f, nx = 0.f, ny = 0.f, meas = 0.f;
    if (!CadDimAnyGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas)) {
      *outMnX = *outMxX = a.insX;
      *outMnY = *outMxY = a.insY;
      return;
    }
    auto expandSeg = [&](float ax, float ay, float bx, float by) {
      *outMnX = std::min(*outMnX, std::min(ax, bx));
      *outMxX = std::max(*outMxX, std::max(ax, bx));
      *outMnY = std::min(*outMnY, std::min(ay, by));
      *outMxY = std::max(*outMxY, std::max(ay, by));
    };
    *outMnX = *outMxX = sx1;
    *outMnY = *outMxY = sy1;
    expandSeg(sx1, sy1, sx2, sy2);
    const float gap = std::clamp(0.012f * meas, 1.e-5f * meas, 0.12f * meas);
    const float over = std::clamp(0.02f * meas, 1.e-5f * meas, 0.1f * meas);
    const float leg1 = std::hypot(sx1 - a.dimExt1X, sy1 - a.dimExt1Y);
    const float u1 = leg1 > 1.e-8f ? gap / leg1 : 0.f;
    const float ex1 = a.dimExt1X + (sx1 - a.dimExt1X) * u1;
    const float ey1 = a.dimExt1Y + (sy1 - a.dimExt1Y) * u1;
    const float leg2 = std::hypot(sx2 - a.dimExt2X, sy2 - a.dimExt2Y);
    const float u2 = leg2 > 1.e-8f ? gap / leg2 : 0.f;
    const float ex2 = a.dimExt2X + (sx2 - a.dimExt2X) * u2;
    const float ey2 = a.dimExt2Y + (sy2 - a.dimExt2Y) * u2;
    expandSeg(ex1, ey1, sx1 + nx * over, sy1 + ny * over);
    expandSeg(ex2, ey2, sx2 + nx * over, sy2 + ny * over);
    const float tw = CadTextEstimatedWidth(a.text, h);  // the dimension LABEL's own quad
    const float c = std::cos(a.rotationRad);
    const float s = std::sin(a.rotationRad);
    auto corner = [&](float lx, float ly, float* ox, float* oy) {
      const float rx = lx * c - ly * s;
      const float ry = lx * s + ly * c;
      *ox = a.insX + rx;
      *oy = a.insY + ry;
    };
    float xs[4]{};
    float ys[4]{};
    corner(0.f, 0.f, &xs[0], &ys[0]);
    corner(tw, 0.f, &xs[1], &ys[1]);
    corner(tw, -h, &xs[2], &ys[2]);
    corner(0.f, -h, &xs[3], &ys[3]);
    for (int i = 0; i < 4; ++i)
      expandSeg(xs[i], ys[i], xs[i], ys[i]);
    return;
  }
  // Plain TEXT: the shared rule, one definition with paper space (TASK-198).
  CadTextAnnotationBounds(a, h, outMnX, outMnY, outMxX, outMxY);
}

/// Plan box of a Position Marker's circle (radius \p r, world units) and its label.
inline void CadPositionMarkerBox(const CadPositionMarker& m, float r, float* mnX, float* mnY, float* mxX, float* mxY) {
  const float cx = static_cast<float>(m.x);
  const float cy = static_cast<float>(m.y);
  *mnX = std::min(cx - r, m.label.boxMinX);
  *mnY = std::min(cy - r, m.label.boxMinY);
  *mxX = std::max(cx + r, m.label.boxMaxX);
  *mxY = std::max(cy + r, m.label.boxMaxY);
}

/// The four corners of a multileader's label where it stands: its MTEXT frame turned by its angle,
/// in its own plane when tilted (issue #1700). A label is always an MTEXT frame.
inline void CadMultileaderLabelCorners(const CadMultileader& ml, ray3d::Vec3* out, float annotationFactor = 1.f) {
  CadAnnotation label = ml.label;
  label.kind = CadAnnotation::Kind::Mtext;
  if (ml.annotative) label = CadMtextScaledFrame(label, annotationFactor);
  CadAnnotationFrameCornersLocal(label, out);
}

/// Plan bounds of the multileader label in its own text plane.
inline void CadMultileaderLabelPlanBox(const CadMultileader& ml, float* mnX, float* mnY, float* mxX, float* mxY) {
  ray3d::Vec3 q[4];
  CadMultileaderLabelCorners(ml, q);
  *mnX = *mxX = static_cast<float>(q[0].x);
  *mnY = *mxY = static_cast<float>(q[0].y);
  for (const ray3d::Vec3& v : q) {
    *mnX = std::min(*mnX, static_cast<float>(v.x));
    *mxX = std::max(*mxX, static_cast<float>(v.x));
    *mnY = std::min(*mnY, static_cast<float>(v.y));
    *mxY = std::max(*mxY, static_cast<float>(v.y));
  }
}

/// Plan box of a multileader: its leader paths, extra branches and label frame.
inline void CadMultileaderLocalBox(const CadMultileader& ml, float* mnX, float* mnY, float* mxX, float* mxY,
                                  float annotationFactor = 1.f) {
  bool any = false;
  auto grow = [&](float x, float y) {
    if (!any) {
      *mnX = *mxX = x;
      *mnY = *mxY = y;
      any = true;
    } else {
      *mnX = std::min(*mnX, x);
      *mnY = std::min(*mnY, y);
      *mxX = std::max(*mxX, x);
      *mxY = std::max(*mxY, y);
    }
  };
  for (size_t i = 0; i + 2 < ml.pathXyz.size(); i += 3)
    grow(ml.pathXyz[i], ml.pathXyz[i + 1]);
  for (const std::vector<float>& branch : ml.extraLeaderPaths) {
    for (size_t i = 0; i + 2 < branch.size(); i += 3)
      grow(branch[i], branch[i + 1]);
  }
  {  // the label's frame where it stands (issue #1700)
    ray3d::Vec3 q[4];
    CadMultileaderLabelCorners(ml, q, annotationFactor);
    for (const ray3d::Vec3& v : q)
      grow(static_cast<float>(v.x), static_cast<float>(v.y));
  }
  if (!any) {
    *mnX = *mnY = *mxX = *mxY = 0.f;
  }
}
