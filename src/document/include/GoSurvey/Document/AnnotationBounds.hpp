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
inline double CadAnnotationHeightWorld(const CadAnnotation& a, double modelUnitsPerPlottedInch) {
  // Issue #1676: a dimension's model-unit text override is the same size at every scale.
  if (std::isfinite(a.dimTextHeightModel) && a.dimTextHeightModel > 0.0 &&
      (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear ||
       a.kind == CadAnnotation::Kind::DimAngular))
    return a.dimTextHeightModel;
  return a.plottedHeightInches * std::max(modelUnitsPerPlottedInch, 1.0e-6);
}

/// Axis-aligned rough bounds for hit-testing / zoom (TEXT uses estimated glyph width).
inline void CadAnnotationRoughBounds(const CadAnnotation& a, double modelUnitsPerPlottedInch, double* outMnX, double* outMnY,
                              double* outMxX, double* outMxY) {
  const double h = CadAnnotationHeightWorld(a, modelUnitsPerPlottedInch);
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
    inPlane.nx = 0.0;
    inPlane.ny = 0.0;
    inPlane.nz = 1.0;
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
    CadAnnotationRoughBounds(inPlane, modelUnitsPerPlottedInch, &x0, &y0, &x1, &y1);
    // Its box corners and its measured points (an angular dimension's vertex and rays).
    const double xs[7] = {x0, x1, x1, x0, a.dimExt1X, a.dimExt2X, a.dimAngVertexX};
    const double ys[7] = {y0, y0, y1, y1, a.dimExt1Y, a.dimExt2Y, a.dimAngVertexY};
    const int n = a.kind == CadAnnotation::Kind::DimAngular ? 7 : 6;
    for (int i = 0; i < n; ++i) {
      const ray3d::Vec3 q = CadAnnotationPlaneToLocal(a, xs[i], ys[i]);
      const double qx = q.x, qy = q.y;
      *outMnX = i == 0 ? qx : std::min(*outMnX, qx);
      *outMxX = i == 0 ? qx : std::max(*outMxX, qx);
      *outMnY = i == 0 ? qy : std::min(*outMnY, qy);
      *outMxY = i == 0 ? qy : std::max(*outMxY, qy);
    }
    return;
  }
  if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear) {
    double sx1 = 0.0, sy1 = 0.0, sx2 = 0.0, sy2 = 0.0, tx = 0.0, ty = 0.0, nx = 0.0, ny = 0.0, meas = 0.0;
    if (!CadDimAnyGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas)) {
      *outMnX = *outMxX = a.insX;
      *outMnY = *outMxY = a.insY;
      return;
    }
    auto expandSeg = [&](double ax, double ay, double bx, double by) {
      *outMnX = std::min(*outMnX, std::min(ax, bx));
      *outMxX = std::max(*outMxX, std::max(ax, bx));
      *outMnY = std::min(*outMnY, std::min(ay, by));
      *outMxY = std::max(*outMxY, std::max(ay, by));
    };
    *outMnX = *outMxX = sx1;
    *outMnY = *outMxY = sy1;
    expandSeg(sx1, sy1, sx2, sy2);
    const double gap = std::clamp(0.012 * meas, 1.0e-5 * meas, 0.12 * meas);
    const double over = std::clamp(0.02 * meas, 1.0e-5 * meas, 0.1 * meas);
    const double leg1 = std::hypot(sx1 - a.dimExt1X, sy1 - a.dimExt1Y);
    const double u1 = leg1 > 1.0e-8 ? gap / leg1 : 0.0;
    const double ex1 = a.dimExt1X + (sx1 - a.dimExt1X) * u1;
    const double ey1 = a.dimExt1Y + (sy1 - a.dimExt1Y) * u1;
    const double leg2 = std::hypot(sx2 - a.dimExt2X, sy2 - a.dimExt2Y);
    const double u2 = leg2 > 1.0e-8 ? gap / leg2 : 0.0;
    const double ex2 = a.dimExt2X + (sx2 - a.dimExt2X) * u2;
    const double ey2 = a.dimExt2Y + (sy2 - a.dimExt2Y) * u2;
    expandSeg(ex1, ey1, sx1 + nx * over, sy1 + ny * over);
    expandSeg(ex2, ey2, sx2 + nx * over, sy2 + ny * over);
    const double tw = CadTextEstimatedWidth(a.text, h);  // the dimension LABEL's own quad
    const double c = std::cos(a.rotationRad);
    const double s = std::sin(a.rotationRad);
    auto corner = [&](double lx, double ly, double* ox, double* oy) {
      const double rx = lx * c - ly * s;
      const double ry = lx * s + ly * c;
      *ox = a.insX + rx;
      *oy = a.insY + ry;
    };
    double xs[4]{};
    double ys[4]{};
    corner(0.0, 0.0, &xs[0], &ys[0]);
    corner(tw, 0.0, &xs[1], &ys[1]);
    corner(tw, -h, &xs[2], &ys[2]);
    corner(0.0, -h, &xs[3], &ys[3]);
    for (int i = 0; i < 4; ++i)
      expandSeg(xs[i], ys[i], xs[i], ys[i]);
    return;
  }
  // Plain TEXT: the shared rule, one definition with paper space (TASK-198).
  CadTextAnnotationBounds(a, h, outMnX, outMnY, outMxX, outMxY);
}

/// Plan box of a Position Marker's circle (radius \p r, world units) and its label.
inline void CadPositionMarkerBox(const CadPositionMarker& m, double r, double* mnX, double* mnY, double* mxX, double* mxY) {
  const double cx = m.x;
  const double cy = m.y;
  *mnX = std::min(cx - r, m.label.boxMinX);
  *mnY = std::min(cy - r, m.label.boxMinY);
  *mxX = std::max(cx + r, m.label.boxMaxX);
  *mxY = std::max(cy + r, m.label.boxMaxY);
}

/// The four corners of a multileader's label where it stands: its MTEXT frame turned by its angle,
/// in its own plane when tilted (issue #1700). A label is always an MTEXT frame.
inline void CadMultileaderLabelCorners(const CadMultileader& ml, ray3d::Vec3* out, double annotationFactor = 1.0) {
  CadAnnotation label = ml.label;
  label.kind = CadAnnotation::Kind::Mtext;
  if (ml.annotative) label = CadMtextScaledFrame(label, annotationFactor);
  CadAnnotationFrameCornersLocal(label, out);
}

/// Plan bounds of the multileader label in its own text plane.
inline void CadMultileaderLabelPlanBox(const CadMultileader& ml, double* mnX, double* mnY, double* mxX, double* mxY) {
  ray3d::Vec3 q[4];
  CadMultileaderLabelCorners(ml, q);
  *mnX = *mxX = q[0].x;
  *mnY = *mxY = q[0].y;
  for (const ray3d::Vec3& v : q) {
    *mnX = std::min(*mnX, v.x);
    *mxX = std::max(*mxX, v.x);
    *mnY = std::min(*mnY, v.y);
    *mxY = std::max(*mxY, v.y);
  }
}

/// Plan box of a multileader: its leader paths, extra branches and label frame.
inline void CadMultileaderLocalBox(const CadMultileader& ml, double* mnX, double* mnY, double* mxX, double* mxY,
                                  double annotationFactor = 1.0) {
  bool any = false;
  auto grow = [&](double x, double y) {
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
  for (const std::vector<double>& branch : ml.extraLeaderPaths) {
    for (size_t i = 0; i + 2 < branch.size(); i += 3)
      grow(branch[i], branch[i + 1]);
  }
  {  // the label's frame where it stands (issue #1700)
    ray3d::Vec3 q[4];
    CadMultileaderLabelCorners(ml, q, annotationFactor);
    for (const ray3d::Vec3& v : q)
      grow(v.x, v.y);
  }
  if (!any) {
    *mnX = *mnY = *mxX = *mxY = 0.0;
  }
}
