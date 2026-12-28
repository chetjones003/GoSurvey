// Command-layer entity picking and pixel-to-world tolerance helpers.
// Extracted from CadCommands.cpp as part of ADR-0012 / Issue #1578.
// Uses a local WorldToleranceFromPixels helper so Commands does not include Interaction/CadSnap.hpp.

#include "CadCommands.hpp"
#include "CadCommandsInternal.hpp"
#include "CadDimStroke.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace {

double WorldToleranceFromPixels(double viewportHeightPx, float orthoHalfHeightWorld, double pixelRadius) {
  if (viewportHeightPx <= 1.f)
    return std::max(orthoHalfHeightWorld * 0.02f, 1.e-6f);
  return std::max<double>(1.e-6f, pixelRadius * (2.f * orthoHalfHeightWorld / viewportHeightPx));
}

float CadGizmoOrthoHalfHeightWorld(const AppCommandState& st) {
  return CadViewCamera(st).orthoHalfH;
}

/// Where a pick meets a tilted TEXT or MTEXT (issue #1700), in the text's plane coordinates: the
/// camera ray, or in plan the vertical line through the cursor, meets the text's plane. Returns 1
/// with \p px, \p py set; 2 when the text is seen nearly edge-on (within about 3 degrees) and the
/// pick passes within \p tol of its outline, as it shows on screen (a hit); 0 for neither.
int TiltedTextPick(const AppCommandState& cmd, const CadAnnotation& a, double wx, double wy, const ray3d::Ray* ray,
                   double tol, double* px, double* py) {
  const ucs::Ucs u = CadAnnotationPlaneAxes(a);
  const double elev = static_cast<double>(a.insZ);
  ray3d::Vec3 o{wx, wy, 0.0}, d{0.0, 0.0, -1.0};
  if (ray) {
    o = ray->origin;
    d = ray->dir;
  }
  const double dLen = ray3d::Length(d);
  if (!(dLen > 1e-12))
    return 0;
  const ray3d::Vec3 dn = ray3d::Scale(d, 1.0 / dLen);
  const double denom = ray3d::Dot(dn, u.zAxis);
  if (std::fabs(denom) < 0.05) {
    // Nearly edge-on: the text is a sliver on screen, so the pick is tested against its outline,
    // measured across the line of sight.
    double xs[4], ys[4];
    CadAnnotationTextPickQuad(cmd, a, xs, ys);
    ray3d::Vec3 q[4];
    CadAnnotationQuadToLocal(a, xs, ys, q);
    std::vector<std::pair<ray3d::Vec3, ray3d::Vec3>> outline;
    for (int i = 0; i < 4; ++i)
      outline.emplace_back(q[i], q[(i + 1) % 4]);
    // A dimension is picked by its extension lines and dimension line too, not only its label.
    double sx1 = 0.0, sy1 = 0.0, sx2 = 0.0, sy2 = 0.0, tx = 0.0, ty = 0.0, nx = 0.0, ny = 0.0, meas = 0.0;
    if ((a.kind == CadAnnotation::Kind::DimLinear || a.kind == CadAnnotation::Kind::DimAligned) &&
        CadDimAnyGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas)) {
      const auto at = [&](double x, double y) { return CadAnnotationPlaneToLocal(a, x, y); };
      outline.emplace_back(at(a.dimExt1X, a.dimExt1Y), at(sx1, sy1));
      outline.emplace_back(at(a.dimExt2X, a.dimExt2Y), at(sx2, sy2));
      outline.emplace_back(at(sx1, sy1), at(sx2, sy2));
    }
    if (a.kind == CadAnnotation::Kind::DimAngular) {  // its rays, from the vertex
      const ray3d::Vec3 v = CadAnnotationPlaneToLocal(a, a.dimAngVertexX, a.dimAngVertexY);
      outline.emplace_back(v, CadAnnotationPlaneToLocal(a, a.dimExt1X, a.dimExt1Y));
      outline.emplace_back(v, CadAnnotationPlaneToLocal(a, a.dimExt2X, a.dimExt2Y));
    }
    auto across = [&](const ray3d::Vec3& p) {
      const ray3d::Vec3 r = ray3d::Sub(p, o);
      return ray3d::Sub(r, ray3d::Scale(dn, ray3d::Dot(r, dn)));
    };
    for (const auto& edge : outline) {
      const ray3d::Vec3 p0 = across(edge.first);
      const ray3d::Vec3 v = ray3d::Sub(across(edge.second), p0);
      const double len2 = ray3d::Dot(v, v);
      const double t = len2 > 1e-18 ? std::clamp(-ray3d::Dot(p0, v) / len2, 0.0, 1.0) : 0.0;
      if (ray3d::Length(ray3d::Add(p0, ray3d::Scale(v, t))) <= tol)
        return 2;
    }
  }
  if (std::fabs(denom) < 1e-9)
    return 0;  // parallel to the plane: it never meets it
  const double t = (elev - ray3d::Dot(o, u.zAxis)) / denom;
  const ucs::Point2D q = CadAnnotationLocalToPlane(a, ray3d::Add(o, ray3d::Scale(dn, t)));
  *px = q.x;
  *py = q.y;
  return 1;
}

} // namespace

int PickCadAnnotationAt(double wxIn, double wyIn, const AppCommandState& cmd, float orthoHalfHeightWorld,
                        double viewportHeightPx, const ray3d::Ray* ray) {
  const double tol =
      WorldToleranceFromPixels(viewportHeightPx, orthoHalfHeightWorld, cmd.objectSnapAperturePx);
  const double tol2 = tol * tol;
  auto distSqSeg = [](double px, double py, double ax, double ay, double bx, double by) -> double {
    const double vx = bx - ax;
    const double vy = by - ay;
    const double len2 = vx * vx + vy * vy;
    if (len2 < 1.0e-18) {
      const double dx = px - ax;
      const double dy = py - ay;
      return dx * dx + dy * dy;
    }
    const double t = std::clamp(((px - ax) * vx + (py - ay) * vy) / len2, 0.0, 1.0);
    const double qx = ax + t * vx;
    const double qy = ay + t * vy;
    const double dx = px - qx;
    const double dy = py - qy;
    return dx * dx + dy * dy;
  };
  for (int i = static_cast<int>(cmd.drawing.cadAnnotations.size()) - 1; i >= 0; --i) {
    if (static_cast<size_t>(i) < cmd.drawing.cadAnnotationAttrs.size()) {
      const EntityAttributes& attrs = cmd.drawing.cadAnnotationAttrs[static_cast<size_t>(i)];
      if (!cmd.hiddenEntityIds.empty() && CadEntityIdHidden(&cmd.hiddenEntityIds, attrs.id))
        continue;
      const CadLayerRow* layer = FindDrawingLayerRowCi(cmd, attrs.layer);
      if (layer && (!layer->on || layer->frozen))
        continue;
    }
    const CadAnnotation& a = cmd.drawing.cadAnnotations[static_cast<size_t>(i)];
    if (cmd.fieldReplay.active && a.surveyPointLabelForId > 0 &&
        cmd.fieldReplay.visiblePointIds.find(a.surveyPointLabelForId) == cmd.fieldReplay.visiblePointIds.end()) {
      continue;
    }
    double wx = wxIn;
    double wy = wyIn;
    if (CadAnnotationTilted(a)) {
      const int met = TiltedTextPick(cmd, a, wxIn, wyIn, ray, tol, &wx, &wy);
      if (met == 2)
        return i;
      if (met == 0)
        continue;
    } else if (ray && !RayAtElevation(*ray, static_cast<double>(a.insZ), &wx, &wy)) {
      continue;
    }
    if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear) {
      double sx1 = 0.0, sy1 = 0.0, sx2 = 0.0, sy2 = 0.0, tx = 0.0, ty = 0.0, nx = 0.0, ny = 0.0, meas = 0.0;
      if (!CadDimAnyGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas))
        continue;
      double best = tol2 + 1.0;
      auto upd = [&](double ax, double ay, double bx, double by) {
        best = std::min(best, distSqSeg(wx, wy, ax, ay, bx, by));
      };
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
      upd(ex1, ey1, sx1 + nx * over, sy1 + ny * over);
      upd(ex2, ey2, sx2 + nx * over, sy2 + ny * over);
      upd(sx1, sy1, sx2, sy2);
      const DimensionStyle& dimStyle = CadDimensionStyleForAnnotation(cmd, a);
      const double dimMup = CadDimModelUnitsPerPlottedInch(
          a, &dimStyle, cmd.drawing.modelUnitsPerPlottedInch, &cmd.drawing.annotationScales,
          cmd.currentAnnotationScaleIndex, nullptr, cmd.activeSpaceIndex == kModelSpaceIndex);
      const double h = CadDimTextHeightWorld(a, &dimStyle, dimMup);  // issue #1676
      double labelX = a.insX, labelY = a.insY;
      CadDimModelSpaceLabelPosition(cmd, a, &labelX, &labelY);
      const double charFactor = 0.55;
      const double tw = std::max<double>(h * charFactor * std::max<double>(1.0, static_cast<double>(a.text.size())), h * 2.0);
      const double c = std::cos(a.rotationRad);
      const double s = std::sin(a.rotationRad);
      auto corner = [&](double lx, double ly, double* ox, double* oy) {
        const double rx = lx * c - ly * s;
        const double ry = lx * s + ly * c;
        *ox = static_cast<double>(labelX) + rx;
        *oy = static_cast<double>(labelY) + ry;
      };
      double xs[4]{};
      double ys[4]{};
      corner(0.0, 0.0, &xs[0], &ys[0]);
      corner(tw, 0.0, &xs[1], &ys[1]);
      corner(tw, -h, &xs[2], &ys[2]);
      corner(0.0, -h, &xs[3], &ys[3]);
      for (int e = 0; e < 4; ++e) {
        const int e2 = (e + 1) % 4;
        upd(xs[e], ys[e], xs[e2], ys[e2]);
      }
      if (best <= tol2)
        return i;
      continue;
    }
    if (a.kind == CadAnnotation::Kind::Table)
      continue;
    // Test in the text's own frame; its world AABB includes empty corners after rotation.
    CadAnnotation unrotated = a;
    const bool box = CadAnnotationHasTextBox(a.kind);
    const double ax = box ? a.boxMinX : a.insX, ay = box ? a.boxMaxY : a.insY;
    const double dx = wx - ax, dy = wy - ay;
    const double c = std::cos(a.rotationRad), s = std::sin(a.rotationRad);
    wx = ax + dx * c + dy * s;
    wy = ay - dx * s + dy * c;
    unrotated.rotationRad = 0.0;
    double xs[4], ys[4];
    // Cheap reject first: the estimated box, padded by its own size to cover any measured-width
    // difference, so hovering a drawing full of text doesn't lay out every string on each move.
    CadAnnotationTextPickQuad(cmd, unrotated, xs, ys, /*measure=*/false);
    double mnX = *std::min_element(xs, xs + 4), mxX = *std::max_element(xs, xs + 4);
    double mnY = *std::min_element(ys, ys + 4), mxY = *std::max_element(ys, ys + 4);
    const double pad = std::max(mxX - mnX, mxY - mnY) + tol;
    if (wx < mnX - pad || wx > mxX + pad || wy < mnY - pad || wy > mxY + pad)
      continue;
    CadAnnotationTextPickQuad(cmd, unrotated, xs, ys);
    mnX = *std::min_element(xs, xs + 4); mxX = *std::max_element(xs, xs + 4);
    mnY = *std::min_element(ys, ys + 4); mxY = *std::max_element(ys, ys + 4);
    if (wx >= mnX - tol && wx <= mxX + tol && wy >= mnY - tol && wy <= mxY + tol)
      return i;
  }
  return -1;
}

int PickCadTableAt(double wx, double wy, const AppCommandState& cmd, float orthoHalfHeightWorld,
                   double viewportHeightPx) {
  const double tol =
      WorldToleranceFromPixels(viewportHeightPx, orthoHalfHeightWorld, cmd.objectSnapAperturePx);
  for (int i = static_cast<int>(cmd.drawing.cadTables.size()) - 1; i >= 0; --i) {
    if (!cmd.hiddenEntityIds.empty() && static_cast<size_t>(i) < cmd.drawing.cadTableAttrs.size() &&
        CadEntityIdHidden(&cmd.hiddenEntityIds, cmd.drawing.cadTableAttrs[static_cast<size_t>(i)].id))
      continue;
    if (CadTableContainsLocal(cmd.drawing.cadTables[static_cast<size_t>(i)], wx, wy, tol))
      return i;
  }
  return -1;
}

namespace CadCmdGeom {

double DistSqPointSegment(double px, double py, double ax, double ay, double bx, double by) {
  const double vx = bx - ax;
  const double vy = by - ay;
  const double len2 = vx * vx + vy * vy;
  if (len2 < 1.0e-18) {
    const double dx = px - ax;
    const double dy = py - ay;
    return dx * dx + dy * dy;
  }
  const double t = std::clamp(((px - ax) * vx + (py - ay) * vy) / len2, 0.0, 1.0);
  const double qx = ax + t * vx;
  const double qy = ay + t * vy;
  const double dx = px - qx;
  const double dy = py - qy;
  return dx * dx + dy * dy;
}

double MinDistSqSegSeg(double ax, double ay, double bx, double by, double cx, double cy, double dx, double dy) {
  double best = DistSqPointSegment(ax, ay, cx, cy, dx, dy);
  best = std::min(best, DistSqPointSegment(bx, by, cx, cy, dx, dy));
  best = std::min(best, DistSqPointSegment(cx, cy, ax, ay, bx, by));
  best = std::min(best, DistSqPointSegment(dx, dy, ax, ay, bx, by));
  constexpr int N = 28;
  for (int i = 1; i < N; ++i) {
    const double t = static_cast<double>(i) / static_cast<double>(N);
    const double px = ax + t * (bx - ax);
    const double py = ay + t * (by - ay);
    best = std::min(best, DistSqPointSegment(px, py, cx, cy, dx, dy));
    const double qx = cx + t * (dx - cx);
    const double qy = cy + t * (dy - cy);
    best = std::min(best, DistSqPointSegment(qx, qy, ax, ay, bx, by));
  }
  return best;
}

} // namespace CadCmdGeom

double CadGizmoHandleLenWorld(const AppCommandState& st) {
  const float vph = st.uiViewportHeightPx > 1.f ? st.uiViewportHeightPx : 700.f;
  return std::max<double>(1.e-6f, WorldToleranceFromPixels(vph, CadGizmoOrthoHalfHeightWorld(st), kGizmoHandleLenPx));
}

double CadOffsetEntityPickTolWorld(const AppCommandState& st) {
  if (st.offsetPickTolGeomRevision != st.cadGpuRevision) {  // once per drawing change, not per hover
    double mnX = 0.;
    double mxX = 0.;
    double mnY = 0.;
    double mxY = 0.;
    double geom = 1e-3;
    int skipped = 0;
    if (ComputeRobustWorldExtents(st, &mnX, &mxX, &mnY, &mxY, &skipped))
      geom = std::max(1e-5, 2.5e-5 * std::max(mxX - mnX, mxY - mnY));
    st.offsetPickTolGeom = geom;
    st.offsetPickTolGeomRevision = st.cadGpuRevision;
  }
  const double geom = st.offsetPickTolGeom;
  const double px = WorldToleranceFromPixels(st.viewportLastSurveyLayoutHeightPx,
                                            st.viewportLastSurveyLayoutOrthoHalfH, st.objectSnapAperturePx);
  return std::max(geom, px * 1.5);
}

double CadHoverEntityPickTolWorld(const AppCommandState& st) {
  const float apPx = std::clamp(st.objectSnapAperturePx, 4.f, 64.f) * 0.5f;
  return std::max<double>(1e-6f, WorldToleranceFromPixels(st.viewportLastSurveyLayoutHeightPx,
                                                  st.viewportLastSurveyLayoutOrthoHalfH, apPx));
}
