#include "CadCommandsInternal.hpp"
#include "CadBlocks.hpp"
#include "CadCoordinateFrame.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Geometry/meshgeom.hpp>
#include <GoSurvey/Geometry/spline.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <charconv>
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

void ClearPendingViewportZoom(AppCommandState& st) {
  st.pendingZoomExtents = false;
  st.pendingZoomAll = false;
  st.pendingZoomObject = false;
  st.pendingZoomWindow = false;
}

namespace {

Camera FramedRecentDrawingCamera(const AppCommandState& state, float aspect, double outlierTailFraction) {
  Camera camera = CadViewCamera(state);
  float zoom = state.viewportZoom;
  if (CadViewIsSheet(state)) {
    const auto& layout = state.drawing.paperLayouts[static_cast<std::size_t>(state.activeSpaceIndex)];
    zoomframing::FrameWorldRect(0., layout.sheetWidthIn(), 0., layout.sheetHeightIn(), aspect,
                                &camera.targetX, &camera.targetY, &zoom);
  } else {
    double minX, maxX, minY, maxY;
    if (CadViewIsPlan(state) && std::abs(camera.rollDeg) <= 1e-4f &&
        camera.projection == Camera::Projection::Orthographic &&
        ComputeRobustWorldExtents(state, &minX, &maxX, &minY, &maxY, nullptr, nullptr, outlierTailFraction)) {
      zoomframing::FrameWorldRect(minX, maxX, minY, maxY, aspect, &camera.targetX, &camera.targetY, &zoom);
    } else {
      ray3d::Vec3 min, max;
      if (ComputeWorldExtents3d(state, &min, &max, nullptr, outlierTailFraction)) {
        float rotation[16];
        camera.ViewRotation(rotation);
        const double right[] = {rotation[0], rotation[4], rotation[8]};
        const double up[] = {rotation[1], rotation[5], rotation[9]};
        const double back[] = {rotation[2], rotation[6], rotation[10]};
        const double boundsMin[] = {min.x, min.y, min.z};
        const double boundsMax[] = {max.x, max.y, max.z};
        double target[3];
        if (zoomframing::FrameBoxInView(boundsMin, boundsMax, right, up, back, aspect,
                                       camera.projection == Camera::Projection::Perspective,
                                       camera.fovDeg, target, &zoom)) {
          camera.targetX = target[0];
          camera.targetY = target[1];
          camera.targetZ = static_cast<decltype(camera.targetZ)>(target[2]);
        }
      }
    }
  }
  camera.orthoHalfH = zoomframing::kOrthoHalfHRef / std::max(zoom, 1.e-9f);
  return camera;
}
}  // namespace

Camera RecentDrawingCamera(const AppCommandState& state, float aspect, float* outZoom) {
  const Camera extents = FramedRecentDrawingCamera(state, aspect, 0.05);
  if (CadViewIsSheet(state)) {
    if (outZoom) *outZoom = zoomframing::kOrthoHalfHRef / extents.orthoHalfH;
    return extents;
  }
  // At thumbnail size, an outlying group can shrink the main drawing to a few pixels.
  const Camera mainDrawing = FramedRecentDrawingCamera(state, aspect, 0.20);
  const Camera& chosen = extents.orthoHalfH > 100.f * mainDrawing.orthoHalfH ? mainDrawing : extents;
  if (outZoom) *outZoom = zoomframing::kOrthoHalfHRef / chosen.orthoHalfH;
  return chosen;
}

void RequestZoomExtents(AppCommandState& st) {
  ClearPendingViewportZoom(st);
  st.pendingZoomExtents = true;
}

void RequestZoomAll(AppCommandState& st) {
  ClearPendingViewportZoom(st);
  st.pendingZoomAll = true;
}

void RequestZoomObject(AppCommandState& st) {
  ClearPendingViewportZoom(st);
  st.pendingZoomObject = true;
}


namespace {

// REQ-123 (GitHub #100). "Visible through this viewport" means the same thing here as it does to
// the viewport renderer and to the plotter: an entity whose layer is frozen in the viewport is not
// there. Both of those read a MISSING attribute entry as the default — layer "0" — rather than as
// "no layer", so this does too; otherwise freezing layer "0" would hide geometry on screen and
// still drag the extents out to it.
//
/// Plan (X/Y) bounds of a TIN's `double` vertex store (Phase G, ADR-054) — `meshgeom::ComputeBounds`
/// stays `float`, matching the GPU-mesh types it otherwise serves, so this stays a tiny local helper
/// rather than widening that shared utility for its one non-mesh caller.
struct TinPlanBounds {
  bool valid = false;
  double mnX = 0.0, mxX = 0.0, mnY = 0.0, mxY = 0.0;
};

[[nodiscard]] TinPlanBounds ComputeTinPlanBounds(const std::vector<double>& vertsXyz) {
  TinPlanBounds b;
  if (vertsXyz.size() < 3)
    return b;
  b.valid = true;
  b.mnX = b.mxX = vertsXyz[0];
  b.mnY = b.mxY = vertsXyz[1];
  for (size_t i = 3; i + 2 < vertsXyz.size(); i += 3) {
    b.mnX = std::min(b.mnX, vertsXyz[i]);
    b.mxX = std::max(b.mxX, vertsXyz[i]);
    b.mnY = std::min(b.mnY, vertsXyz[i + 1]);
    b.mxY = std::max(b.mxY, vertsXyz[i + 1]);
  }
  return b;
}

// A null p vp means no filter at all, which is every caller but the floating-viewport one.
[[nodiscard]] bool EntityHiddenInViewport(const Viewport* vp, const std::vector<EntityAttributes>& attrs,
                                          size_t idx) {
  if (!vp)
    return false;
  static const EntityAttributes kDef{};
  const EntityAttributes& a = idx < attrs.size() ? attrs[idx] : kDef;
  return IsLayerFrozenInViewport(*vp, a.layer);
}

[[nodiscard]] bool LayerHiddenInViewport(const Viewport* vp, const std::string& layer) {
  return vp && IsLayerFrozenInViewport(*vp, layer);
}

}  // namespace

bool ComputeWorldExtents(const AppCommandState& st, double* outMnX, double* outMxX, double* outMnY, double* outMxY,
                         const Viewport* vpFilter) {
  bool any = false;
  double mnX = 0.;
  double mxX = 0.;
  double mnY = 0.;
  double mxY = 0.;
  auto consider = [&](double x, double y) { ExpandExtents(x, y, &mnX, &mxX, &mnY, &mxY, &any); };

  if (st.drawing.lineStoreWellFormed()) {
    for (size_t i = 0; i < st.drawing.lineCount(); ++i) {
      const CadLineRecord ln = st.drawing.line(i);
      if (EntityHiddenInViewport(vpFilter, st.drawing.userLineAttrs, i))
        continue;
      consider(static_cast<double>(ln.x0), static_cast<double>(ln.y0));
      consider(static_cast<double>(ln.x1), static_cast<double>(ln.y1));
    }
  }
  if (st.drawing.circleStoreWellFormed()) {
    for (size_t ci = 0; ci < st.drawing.circleCount(); ++ci) {
      if (EntityHiddenInViewport(vpFilter, st.drawing.userCircleAttrs, ci))
        continue;
      const CadCircleRecord c = st.drawing.circle(ci);
      const double cx = c.cx;
      const double cy = c.cy;
      const double r = std::fabs(c.r);
      if (r <= 1e-12)
        continue;
      consider(cx - r, cy - r);
      consider(cx + r, cy - r);
      consider(cx - r, cy + r);
      consider(cx + r, cy + r);
    }
  }
  for (const SurveyPoint& p : st.drawing.surveyPoints) {
    if (LayerHiddenInViewport(vpFilter, p.layer))
      continue;
    consider(static_cast<double>(p.easting), static_cast<double>(p.northing));
  }
  for (size_t mi = 0; mi < st.drawing.cadPositionMarkers.size(); ++mi) {  // REQ-359: marker + label
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadPositionMarkerAttrs, mi))
      continue;
    double mnX = 0.0, mnY = 0.0, mxX = 0.0, mxY = 0.0;
    CadPositionMarkerLocalBox(st, mi, &mnX, &mnY, &mxX, &mxY);
    consider(mnX, mnY);
    consider(mxX, mxY);
  }
  for (size_t li = 0; li < st.drawing.cadMultileaders.size(); ++li) {  // REQ-367: path + label
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadMultileaderAttrs, li))
      continue;
    double mnX = 0.0, mnY = 0.0, mxX = 0.0, mxY = 0.0;
    CadMultileaderLocalBox(st.drawing.cadMultileaders[li], &mnX, &mnY, &mxX, &mxY);
    consider(mnX, mnY);
    consider(mxX, mxY);
  }

  for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadAnnotationAttrs, ai))
      continue;
    const CadAnnotation& a = st.drawing.cadAnnotations[ai];
    double amnX = 0.0;
    double amnY = 0.0;
    double amxX = 0.0;
    double amxY = 0.0;
    CadAnnotationRoughBounds(a, st.drawing.modelUnitsPerPlottedInch, &amnX, &amnY, &amxX, &amxY);
    consider(static_cast<double>(amnX), static_cast<double>(amnY));
    consider(static_cast<double>(amxX), static_cast<double>(amxY));
  }

  for (size_t ti = 0; ti < st.drawing.cadTables.size(); ++ti) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadTableAttrs, ti))
      continue;
    double tmnX = 0.0, tmnY = 0.0, tmxX = 0.0, tmxY = 0.0;
    CadTableWorldAabb(st.drawing.cadTables[ti], &tmnX, &tmnY, &tmxX, &tmxY);
    consider(static_cast<double>(tmnX), static_cast<double>(tmnY));
    consider(static_cast<double>(tmxX), static_cast<double>(tmxY));
  }

  for (size_t bi = 0; bi < st.drawing.cadBlockRefs.size(); ++bi) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadBlockRefAttrs, bi))
      continue;
    double bmnX = 0.0, bmnY = 0.0, bmxX = 0.0, bmxY = 0.0;
    CadBlockWorldAabb(st.drawing.blockDefs, st.drawing.cadBlockRefs[bi], &bmnX, &bmnY, &bmxX, &bmxY);
    consider(static_cast<double>(bmnX), static_cast<double>(bmnY));
    consider(static_cast<double>(bmxX), static_cast<double>(bmxY));
  }

  for (size_t arcIx = 0; arcIx < st.drawing.userArcs.size(); ++arcIx) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.userArcAttrs, arcIx))
      continue;
    const CadArc& a = st.drawing.userArcs[arcIx];
    const double dcx = static_cast<double>(a.cx);
    const double dcy = static_cast<double>(a.cy);
    const double dr = std::fabs(static_cast<double>(a.r));
    if (dr <= 1e-12)
      continue;
    const int n = std::max(8, static_cast<int>(std::fabs(static_cast<double>(a.sweepRad)) / (3.14159265 / 16.0)) + 1);
    // Sampled in the arc's own plane (REQ-312). A tilted arc does not pass through the points its
    // XY parametrisation names, so bounds taken from those are not bounds at all — they can come
    // out SMALLER than the arc, cropping it out of ZOOM EXTENTS rather than merely approximating it.
    const bool arcFlat = IsFlatNormal(a.nx, a.ny, a.nz);
    const ucs::Ucs arcPlane = arcFlat ? ucs::Ucs{} : CurvePlane(a);
    for (int i = 0; i <= n; ++i) {
      const double t = CurveSampleAngle(static_cast<double>(a.startRad), static_cast<double>(a.sweepRad), i, n);
      if (!arcFlat) {
        const ray3d::Vec3 p = CurvePointAt(arcPlane, dr, t);
        consider(p.x, p.y);
        continue;
      }
      double wx = 0.;
      double wy = 0.;
      CirclePointWorld(dcx, dcy, dr, t, &wx, &wy);
      consider(wx, wy);
    }
  }

  for (size_t elIx = 0; elIx < st.drawing.userEllipses.size(); ++elIx) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.userEllAttrs, elIx))
      continue;
    const CadEllipse& el = st.drawing.userEllipses[elIx];
    // The same ellipse the DXF header sweep in DxfIo.cpp uses (issue #113): the file states every
    // value in full, so neither side rounds.
    const double ma = std::hypot(el.majVx, el.majVy);
    if (ma < 1e-12)
      continue;
    constexpr int n = 48;
    constexpr double kTwoPi = 6.283185307179586;
    const double ux = el.majVx / ma;
    const double uy = el.majVy / ma;
    const double px = -uy;
    const double py = ux;
    const double mb = ma * el.ratio;
    const double ecx = static_cast<double>(el.cx);
    const double ecy = static_cast<double>(el.cy);
    for (int i = 0; i < n; ++i) {
      const double ang = kTwoPi * static_cast<double>(i) / static_cast<double>(n);
      const double c = std::cos(ang);
      const double s = std::sin(ang);
      consider(ecx + ux * (ma * c) + px * (mb * s), ecy + uy * (ma * c) + py * (mb * s));
    }
  }

  // REQ-443: the curve itself, not its control polygon - a control point can sit well outside it.
  {
    std::vector<ray3d::Vec3> sp;
    for (size_t si = 0; si < st.drawing.cadSplines.size(); ++si) {
      if (EntityHiddenInViewport(vpFilter, st.drawing.cadSplineAttrs, si))
        continue;
      spline::Tessellate(st.drawing.cadSplines[si], kSplineSampleTolerance, &sp);
      for (const ray3d::Vec3& v : sp)
        consider(v.x, v.y);
    }
  }
  // REQ-480 alignments: the exact geometry's bounds (arcs bounded by their extreme points), so ZOOM EXTENTS
  // frames a drawing that holds only an alignment, grown to take in its labels (D-2026-11-04-c).
  for (const alignment::Alignment& al : st.drawing.alignments) {
    alignment::Point2 mn{}, mx{};
    if (!AlignmentLabelSets::LabelledBounds(al, CadAlignmentLabelContext(st), &mn, &mx))
      continue;
    consider(mn.x, mn.y);
    consider(mx.x, mx.y);
  }
  for (size_t pi = 0; pi < st.drawing.cadPoints.size(); ++pi) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadPointAttrs, pi))
      continue;
    consider(st.drawing.cadPoints[pi].x, st.drawing.cadPoints[pi].y);
  }

  const auto& PO = st.drawing.userPolylineOffsets;
  if (PO.size() >= 2) {
    for (size_t pi = 0; pi + 1 < PO.size(); ++pi) {
      if (EntityHiddenInViewport(vpFilter, st.drawing.userPolylineAttrs, pi))
        continue;
      const int v0 = PO[pi];
      const int v1 = PO[pi + 1];
      for (int vi = v0; vi < v1; ++vi) {
        consider(st.drawing.vertex(static_cast<size_t>(vi)).x, st.drawing.vertex(static_cast<size_t>(vi)).y);
      }
    }
  }

  // Feature lines (REQ-087). This is the SMALL-drawing path — under 16 entities — and a drawing
  // holding only feature lines lands here, so missing it would mean ZOOM EXTENTS reporting
  // "nothing to frame" on a drawing that plainly has content.
  {
    std::vector<ray3d::Vec3> path;
    const auto& FO = st.drawing.featureLineOffsets;
    for (size_t fi = 0; fi + 1 < FO.size(); ++fi) {
      if (EntityHiddenInViewport(vpFilter, st.drawing.featureLineAttrs, fi))
        continue;
      SampleFeatureLinePath(st.drawing, fi, path);
      for (const auto& point : path)
        consider(point.x, point.y);
    }
  }

  for (size_t fri = 0; fri < st.drawing.cadFilledRegions.size(); ++fri) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadFilledRegionAttrs, fri))
      continue;
    const CadFilledRegion& fr = st.drawing.cadFilledRegions[fri];
    for (size_t i = 0; i + 2 < fr.vertsXyz.size(); i += 3)
      consider(static_cast<double>(fr.vertsXyz[i]), static_cast<double>(fr.vertsXyz[i + 1]));
  }

  // Meshes (REQ-063). Their precomputed bounds, not their vertices: this path runs for small
  // drawings, and "small" counts entities — one mesh can still hold two million triangles.
  for (size_t mi = 0; mi < st.drawing.cadMeshes.size(); ++mi) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadMeshAttrs, mi))
      continue;
    const auto& mp = st.drawing.cadMeshes[mi];
    if (!mp)
      continue;
    const meshgeom::Bounds mb = meshgeom::ComputeBounds(mp->vertsXyz);
    if (!mb.valid)
      continue;
    consider(static_cast<double>(mb.mnX), static_cast<double>(mb.mnY));
    consider(static_cast<double>(mb.mxX), static_cast<double>(mb.mxY));
  }

  // Point clouds (REQ-171). Only the points currently resident are known here (ADR-060 — the
  // out-of-core cache may hold more than is loaded), so extents reflect what is actually resident,
  // same as any other geometry store.
  for (size_t pci = 0; pci < st.drawing.cadPointClouds.size(); ++pci) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadPointCloudAttrs, pci))
      continue;
    const auto& pc = st.drawing.cadPointClouds[pci];
    if (!pc)
      continue;
    for (size_t i = 0; i + 2 < pc->pointsXyz.size(); i += 3)
      consider(pc->pointsXyz[i], pc->pointsXyz[i + 1]);
  }

  // B-rep solids (REQ-313). Their ANALYTIC bounds, not their tessellation: a sphere has two
  // vertices and a torus four, so a bounds walk over stored points would miss almost the whole
  // solid, and the tessellation may not have been generated yet at all.
  for (size_t soi = 0; soi < st.drawing.cadSolids.size(); ++soi) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadSolidAttrs, soi))
      continue;
    const CadSolidPtr& sp = st.drawing.cadSolids[soi];
    if (!sp)
      continue;
    const brep::Bounds sb = brep::ComputeBounds(*sp);
    if (!sb.valid)
      continue;
    consider(sb.mn.x, sb.mn.y);
    consider(sb.mx.x, sb.mx.y);
  }

  for (size_t bi = 0; bi < st.drawing.cadBlockRefs.size(); ++bi) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadBlockRefAttrs, bi))
      continue;
    std::vector<CadBlockWorldSolid> ws;
    CadBlockCollectWorldSolids(st.drawing.blockDefs, st.drawing.cadBlockRefs[bi],
                               bi < st.drawing.cadBlockRefAttrs.size() ? st.drawing.cadBlockRefAttrs[bi] : EntityAttributes{},
                               &ws);
    for (const CadBlockWorldSolid& w : ws) {
      if (!w.solid)
        continue;
      const brep::Bounds sb = brep::ComputeBounds(*w.solid);
      if (!sb.valid)
        continue;
      consider(sb.mn.x, sb.mn.y);
      consider(sb.mx.x, sb.mx.y);
    }
  }

  // Pipe runs (REQ-345): the centreline widened by the pipe's radius, as EntityBounds gives it. DXF
  // does not carry pipe runs, so the DXF header sweep has nothing here to agree with.
  for (size_t ri = 0; ri < st.drawing.cadPipeRuns.size(); ++ri) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadPipeRunAttrs, ri))
      continue;
    const GoSurvey::Document::EntityBounds3d pb =
        GoSurvey::Document::EntityBounds(st.drawing, EntityRef{EntityKind::PipeRun, static_cast<int>(ri)},
                                         CadEntityBoundsContext(st));
    if (!pb.valid)
      continue;
    consider(pb.min.x, pb.min.y);
    consider(pb.max.x, pb.max.y);
  }

  // TIN surfaces (REQ-068: "surfaces are included in zoom-extents and in the drawing's bounding
  // box"). Their bounds, not their vertices, for the same reason meshes use theirs above — a single
  // surface can hold 200k triangles.
  for (size_t si = 0; si < st.drawing.cadSurfaces.size(); ++si) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadSurfaceAttrs, si))
      continue;
    const CadSurface& s = st.drawing.cadSurfaces[si];
    if (!s.tin)
      continue;
    const TinPlanBounds sb = ComputeTinPlanBounds(s.tin->vertsXyz);
    if (!sb.valid)
      continue;
    consider(sb.mnX, sb.mnY);
    consider(sb.mxX, sb.mxY);
  }

  if (!any)
    return false;
  *outMnX = mnX;
  *outMxX = mxX;
  *outMnY = mnY;
  *outMxY = mxY;
  return true;
}

GoSurvey::Document::EntityBoundsContext CadEntityBoundsContext(const AppCommandState& st) {
  GoSurvey::Document::EntityBoundsContext ctx;
  ctx.modelUnitsPerPlottedInch = st.drawing.modelUnitsPerPlottedInch;
  ctx.positionMarkerRadius = PositionMarkerRadiusWorld(st);
  if (st.activeSpaceIndex == kModelSpaceIndex)
    ctx.annotationFactor = AnnotativeDisplayScaleFactor(nullptr, ctx.modelUnitsPerPlottedInch,
        &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
  return ctx;
}

namespace {

struct EntityBox {
  double cx;
  double cy;
  double mnX;
  double mxX;
  double mnY;
  double mxY;
  /// The entity's elevation range (GitHub issue #564 §1, D-2026-09-28-d). Read ONLY by the 3D
  /// extents behind an orbited ZOOM EXTENTS; the plan-view path reads X/Y alone, unchanged.
  double mnZ = 0.;
  double mxZ = 0.;
  SelectedEntity selection;
  bool surveyPoint = false;
};

/// Widen \p b's elevation range to include \p z (the box's first Z sets both ends when \p first).
inline void EntityBoxGrowZ(EntityBox& b, double z, bool first) {
  if (first) {
    b.mnZ = b.mxZ = z;
  } else {
    b.mnZ = std::min(b.mnZ, z);
    b.mxZ = std::max(b.mxZ, z);
  }
}

[[nodiscard]] double NthPercentile(std::vector<double>& v, double p) {
  if (v.empty())
    return 0.;
  const size_t n = v.size();
  const double idxF = p * static_cast<double>(n - 1);
  const size_t k = std::clamp(static_cast<size_t>(idxF), size_t{0}, n - 1);
  std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
  return v[k];
}

/// One entity's box for the outlier statistic: its plan centre is the box's centre.
[[nodiscard]] EntityBox EntityBoxFromBounds(const GoSurvey::Document::EntityBounds3d& eb) {
  EntityBox b{};
  b.mnX = eb.min.x;
  b.mxX = eb.max.x;
  b.mnY = eb.min.y;
  b.mxY = eb.max.y;
  b.mnZ = eb.min.z;
  b.mxZ = eb.max.z;
  b.cx = 0.5 * (b.mnX + b.mxX);
  b.cy = 0.5 * (b.mnY + b.mxY);
  return b;
}

// \p vpFilter as on ComputeWorldExtents (REQ-123): both sweeps must agree, or the robust path and
// the small-drawing path would answer differently for the same viewport.
//
// One box per entity. Every Document kind's box is its per-kind EntityBounds (ADR-0011, issue #1700
// phase 4); the kinds other systems own (survey points, alignments, feature lines, point clouds,
// surfaces) are boxed here.
void CollectEntityBoxes(const AppCommandState& st, std::vector<EntityBox>& out, const Viewport* vpFilter,
                        bool visibleOnly = false) {
  namespace doc = GoSurvey::Document;
  const doc::EntityBoundsContext ctx = CadEntityBoundsContext(st);
  const auto visible = [&](const std::vector<EntityAttributes>* attrs, size_t i) {
    if (!visibleOnly) return true;
    const auto* attr = attrs && i < attrs->size() ? &(*attrs)[i] : nullptr;
    return CadLayerAllowsViewportDisplay(st, attr && !attr->layer.empty() ? attr->layer : "0") &&
           (!attr || !CadEntityIdHidden(&st.hiddenEntityIds, attr->id));
  };
  doc::ForEachDocumentKind([&](EntityKind kind) {
    // A corrupt flat store (not a whole number of records) is skipped whole, as it always was.
    if ((kind == EntityKind::Line && !st.drawing.lineStoreWellFormed()) ||
        (kind == EntityKind::Circle && !st.drawing.circleStoreWellFormed()))
      return;
    const std::vector<EntityAttributes>* attrs = doc::EntityAttrsForKind(st.drawing, kind);
    const size_t n = doc::EntityCountForKind(st.drawing, kind);
    for (size_t i = 0; i < n; ++i) {
      if ((attrs && EntityHiddenInViewport(vpFilter, *attrs, i)) || !visible(attrs, i))
        continue;
      const doc::EntityBounds3d eb = doc::EntityBounds(st.drawing, EntityRef{kind, static_cast<int>(i)}, ctx);
      if (eb.valid) {
        auto box = EntityBoxFromBounds(eb);
        box.selection = {SelectionTypeForEntityKind(kind), static_cast<int>(i)};
        out.push_back(box);
      }
    }
  });
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    const auto& p = st.drawing.surveyPoints[i];
    if (LayerHiddenInViewport(vpFilter, p.layer) || (visibleOnly && !CadLayerAllowsViewportDisplay(st, p.layer)))
      continue;
    EntityBox b{};
    b.mnX = b.mxX = b.cx = static_cast<double>(p.easting);
    b.mnY = b.mxY = b.cy = static_cast<double>(p.northing);
    EntityBoxGrowZ(b, p.elevation, true);
    b.selection.index = static_cast<int>(i);
    b.surveyPoint = true;
    out.push_back(b);
  }
  for (size_t i = 0; i < st.drawing.alignments.size(); ++i) {  // REQ-480, including labels
    const auto& al = st.drawing.alignments[i];
    if (visibleOnly && (CadEntityIdHidden(&st.hiddenEntityIds, al.id) ||
                        !CadLayerAllowsViewportDisplay(st, al.layer.empty() ? "0" : al.layer)))
      continue;
    alignment::Point2 mn{}, mx{};
    if (!AlignmentLabelSets::LabelledBounds(al, CadAlignmentLabelContext(st), &mn, &mx))
      continue;
    EntityBox b{};
    EntityBoxGrowZ(b, 0.0, true);
    b.mnX = mn.x;
    b.mxX = mx.x;
    b.mnY = mn.y;
    b.mxY = mx.y;
    b.cx = 0.5 * (b.mnX + b.mxX);
    b.cy = 0.5 * (b.mnY + b.mxY);
    b.selection = {SelectedEntity::Type::Alignment, static_cast<int>(i)};
    out.push_back(b);
  }
  // Feature lines (REQ-087) — same CSR walk. Without this, ZOOM EXTENTS frames a drawing as though
  // its feature lines were not there, which is the quiet kind of miss ADR-035 (g) warns about.
  const auto& FO = st.drawing.featureLineOffsets;
  std::vector<ray3d::Vec3> featurePath;
  if (FO.size() >= 2) {
    for (size_t fi = 0; fi + 1 < FO.size(); ++fi) {
      if (EntityHiddenInViewport(vpFilter, st.drawing.featureLineAttrs, fi) || !visible(&st.drawing.featureLineAttrs, fi))
        continue;
      SampleFeatureLinePath(st.drawing, fi, featurePath);
      EntityBox b{};
      bool any = false;
      for (const auto& point : featurePath) {
        const double vx = point.x, vy = point.y;
        EntityBoxGrowZ(b, point.z, !any);
        if (!any) {
          b.mnX = b.mxX = vx;
          b.mnY = b.mxY = vy;
          any = true;
        } else {
          b.mnX = std::min(b.mnX, vx);
          b.mxX = std::max(b.mxX, vx);
          b.mnY = std::min(b.mnY, vy);
          b.mxY = std::max(b.mxY, vy);
        }
      }
      if (!any)
        continue;
      b.cx = 0.5 * (b.mnX + b.mxX);
      b.cy = 0.5 * (b.mnY + b.mxY);
      b.selection = {SelectedEntity::Type::FeatureLine, static_cast<int>(fi)};
      out.push_back(b);
    }
  }

  // Point clouds (REQ-171), one box per cloud — over the resident points (ADR-060: the full cloud
  // may not be loaded): one box per entity, not per vertex, so one cloud does not swamp the statistic.
  for (size_t pci = 0; pci < st.drawing.cadPointClouds.size(); ++pci) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadPointCloudAttrs, pci) || !visible(&st.drawing.cadPointCloudAttrs, pci))
      continue;
    const auto& pc = st.drawing.cadPointClouds[pci];
    if (!pc || pc->pointsXyz.size() < 3)
      continue;
    EntityBox b{};
    b.mnX = b.mxX = pc->pointsXyz[0];
    b.mnY = b.mxY = pc->pointsXyz[1];
    EntityBoxGrowZ(b, pc->pointsXyz[2], true);
    for (size_t i = 3; i + 2 < pc->pointsXyz.size(); i += 3) {
      b.mnX = std::min(b.mnX, pc->pointsXyz[i]);
      b.mxX = std::max(b.mxX, pc->pointsXyz[i]);
      b.mnY = std::min(b.mnY, pc->pointsXyz[i + 1]);
      b.mxY = std::max(b.mxY, pc->pointsXyz[i + 1]);
      EntityBoxGrowZ(b, pc->pointsXyz[i + 2], false);
    }
    b.cx = 0.5 * (b.mnX + b.mxX);
    b.cy = 0.5 * (b.mnY + b.mxY);
    b.selection = {SelectedEntity::Type::PointCloud, static_cast<int>(pci)};
    out.push_back(b);
  }

  // TIN surfaces (REQ-068), one box per surface, not per vertex: one surface can hold 200k triangles.
  for (size_t si = 0; si < st.drawing.cadSurfaces.size(); ++si) {
    if (EntityHiddenInViewport(vpFilter, st.drawing.cadSurfaceAttrs, si) || !visible(&st.drawing.cadSurfaceAttrs, si))
      continue;
    const CadSurface& s = st.drawing.cadSurfaces[si];
    if (!s.tin)
      continue;
    const TinPlanBounds sb = ComputeTinPlanBounds(s.tin->vertsXyz);
    if (!sb.valid)
      continue;
    EntityBox b{};
    b.mnX = sb.mnX;
    b.mxX = sb.mxX;
    b.mnY = sb.mnY;
    b.mxY = sb.mxY;
    const std::vector<double>& tv = s.tin->vertsXyz;
    for (size_t i = 2; i < tv.size(); i += 3)
      EntityBoxGrowZ(b, tv[i], i == 2);
    b.cx = 0.5 * (b.mnX + b.mxX);
    b.cy = 0.5 * (b.mnY + b.mxY);
    b.selection = {SelectedEntity::Type::Surface, static_cast<int>(si)};
    out.push_back(b);
  }
}

} // namespace

std::optional<std::vector<DrawingOutlier>> FindOutliers(const AppCommandState& st, std::vector<std::string>& log) {
  if (st.activeSpaceIndex != kModelSpaceIndex || st.active != AppCommandState::Kind::None || st.blockEditActive) {
    log.push_back("FINDOUTLIERS — run from the Model tab with no active command.");
    return std::nullopt;
  }
  std::vector<EntityBox> boxes;
  CollectEntityBoxes(st, boxes, nullptr, true);
  if (boxes.size() < 3) {
    log.push_back("FINDOUTLIERS — at least three visible objects are needed to identify a main cluster.");
    return std::vector<DrawingOutlier>{};
  }
  std::vector<double> xs, ys, distances;
  for (const auto& box : boxes) {
    xs.push_back(box.cx);
    ys.push_back(box.cy);
  }
  const double x = NthPercentile(xs, 0.5), y = NthPercentile(ys, 0.5);
  for (const auto& box : boxes)
    distances.push_back(std::hypot(box.cx - x, box.cy - y));
  const double radius = 8. * std::max(1., NthPercentile(distances, 0.75));
  std::vector<DrawingOutlier> outliers;
  for (const auto& box : boxes) {
    const double distance = std::hypot(std::max(std::abs(box.mnX - x), std::abs(box.mxX - x)),
                                       std::max(std::abs(box.mnY - y), std::abs(box.mxY - y)));
    if (distance > radius)
      outliers.push_back({box.selection, box.surveyPoint, {box.mnX, box.mnY, box.mnZ},
                          {box.mxX, box.mxY, box.mxZ}, distance});
  }
  if (outliers.empty()) {
    log.push_back("FINDOUTLIERS — no distant objects found.");
    return outliers;
  }
  std::stable_sort(outliers.begin(), outliers.end(), [](const auto& left, const auto& right) {
    return left.distance > right.distance;
  });
  log.push_back("FINDOUTLIERS — found " + std::to_string(outliers.size()) + " possible outliers.");
  return outliers;
}

void FocusDrawingOutliers(AppCommandState& st, const std::vector<DrawingOutlier>& outliers, float zoomFactor) {
  if (outliers.empty()) return;
  st.selection.clear();
  st.selectedSurveyPointIndices.clear();
  GoSurvey::Document::EntityBounds3d bounds;
  for (const auto& outlier : outliers) {
    if (outlier.surveyPoint) st.selectedSurveyPointIndices.push_back(outlier.entity.index);
    else st.selection.push_back(outlier.entity);
    bounds.expand(outlier.min);
    bounds.expand(outlier.max);
  }
  ClearPendingViewportZoom(st);
  const float aspect = std::max(1.f, st.uiViewportWidthPx) / std::max(1.f, st.uiViewportHeightPx);
  const Camera camera = CadViewCamera(st);
  const auto across = camera.RightWorld(), up = camera.UpWorld(), forward = camera.ForwardWorld();
  const double right[] = {across.x, across.y, across.z}, vertical[] = {up.x, up.y, up.z};
  const double back[] = {-forward.x, -forward.y, -forward.z};
  const double minimum[] = {bounds.min.x, bounds.min.y, bounds.min.z};
  const double maximum[] = {bounds.max.x, bounds.max.y, bounds.max.z};
  double target[3];
  float newZoom = st.viewportZoom;
  if (zoomframing::FrameBoxInView(minimum, maximum, right, vertical, back, aspect,
                                camera.projection == Camera::Projection::Perspective, camera.fovDeg,
                                target, &newZoom)) {
    PushViewHistory(st);
    st.viewportPanX = target[0];
    st.viewportPanY = target[1];
    st.viewportPanZ = target[2];
    st.viewportZoom = newZoom * zoomFactor;
    BumpCadGpuCacheOnly(st);
  }
}

bool ComputeRobustWorldExtents(const AppCommandState& st, double* outMnX, double* outMxX, double* outMnY,
                               double* outMxY, int* outSkipped, const Viewport* vpFilter, double outlierTailFraction) {
  if (outSkipped)
    *outSkipped = 0;
  std::vector<EntityBox> ents;
  CollectEntityBoxes(st, ents, vpFilter);

  if (ents.size() < 16)
    return ComputeWorldExtents(st, outMnX, outMxX, outMnY, outMxY, vpFilter);

  std::vector<double> xs;
  std::vector<double> ys;
  xs.reserve(ents.size());
  ys.reserve(ents.size());
  for (const EntityBox& b : ents) {
    xs.push_back(b.cx);
    ys.push_back(b.cy);
  }

  std::vector<double> xsCopy = xs;
  std::vector<double> ysCopy = ys;
  const double xLow = NthPercentile(xsCopy, outlierTailFraction);
  xsCopy = xs;
  const double xHigh = NthPercentile(xsCopy, 1. - outlierTailFraction);
  const double yLow = NthPercentile(ysCopy, outlierTailFraction);
  ysCopy = ys;
  const double yHigh = NthPercentile(ysCopy, 1. - outlierTailFraction);

  const double bulkSpanX = std::max(xHigh - xLow, 0.);
  const double bulkSpanY = std::max(yHigh - yLow, 0.);
  const double midX = 0.5 * (xLow + xHigh);
  const double midY = 0.5 * (yLow + yHigh);

  // Outlier window: entities whose center is within ±5× the bulk span from the bulk midpoint are kept.
  // A 5× pad is generous enough to retain legitimate sparse content while still rejecting (0,0)-anchored
  // strays in large DXFs.
  const double radX = std::max(bulkSpanX * 5.0, 1.0);
  const double radY = std::max(bulkSpanY * 5.0, 1.0);

  bool any = false;
  double mnX = 0., mxX = 0., mnY = 0., mxY = 0.;
  int skipped = 0;
  for (const EntityBox& b : ents) {
    if (std::fabs(b.cx - midX) > radX || std::fabs(b.cy - midY) > radY) {
      ++skipped;
      continue;
    }
    if (!any) {
      mnX = b.mnX;
      mxX = b.mxX;
      mnY = b.mnY;
      mxY = b.mxY;
      any = true;
    } else {
      mnX = std::min(mnX, b.mnX);
      mxX = std::max(mxX, b.mxX);
      mnY = std::min(mnY, b.mnY);
      mxY = std::max(mxY, b.mxY);
    }
  }

  if (!any)
    return ComputeWorldExtents(st, outMnX, outMxX, outMnY, outMxY, vpFilter);

  *outMnX = mnX;
  *outMxX = mxX;
  *outMnY = mnY;
  *outMxY = mxY;
  if (outSkipped)
    *outSkipped = skipped;
  return true;
}

namespace {

bool ComputeWorldExtents3dImpl(const AppCommandState& st, ray3d::Vec3* outMin, ray3d::Vec3* outMax,
                               int* outSkipped, double outlierTailFraction, bool filterOutliers,
                               const Viewport* vpFilter = nullptr) {
  if (outSkipped)
    *outSkipped = 0;
  if (!outMin || !outMax)
    return false;
  std::vector<EntityBox> ents;
  CollectEntityBoxes(st, ents, vpFilter);
  if (ents.empty())
    return false;

  // The same outlier rule as ComputeRobustWorldExtents, on the same statistic (entity centres in
  // plan), so a stray entity at (0,0) is dropped from an orbited frame exactly as from a plan one.
  // Below 16 entities there is no bulk to measure an outlier against, and every box counts.
  double midX = 0.;
  double midY = 0.;
  double radX = std::numeric_limits<double>::infinity();
  double radY = std::numeric_limits<double>::infinity();
  if (filterOutliers && ents.size() >= 16) {
    std::vector<double> xs;
    std::vector<double> ys;
    xs.reserve(ents.size());
    ys.reserve(ents.size());
    for (const EntityBox& b : ents) {
      xs.push_back(b.cx);
      ys.push_back(b.cy);
    }
    std::vector<double> c = xs;
    const double xLow = NthPercentile(c, outlierTailFraction);
    c = xs;
    const double xHigh = NthPercentile(c, 1. - outlierTailFraction);
    c = ys;
    const double yLow = NthPercentile(c, outlierTailFraction);
    c = ys;
    const double yHigh = NthPercentile(c, 1. - outlierTailFraction);
    midX = 0.5 * (xLow + xHigh);
    midY = 0.5 * (yLow + yHigh);
    radX = std::max(std::max(xHigh - xLow, 0.) * 5.0, 1.0);
    radY = std::max(std::max(yHigh - yLow, 0.) * 5.0, 1.0);
  }

  bool any = false;
  int skipped = 0;
  ray3d::Vec3 mn{};
  ray3d::Vec3 mx{};
  for (const EntityBox& b : ents) {
    if (filterOutliers && (std::fabs(b.cx - midX) > radX || std::fabs(b.cy - midY) > radY)) {
      ++skipped;
      continue;
    }
    if (!any) {
      mn = ray3d::Vec3{b.mnX, b.mnY, b.mnZ};
      mx = ray3d::Vec3{b.mxX, b.mxY, b.mxZ};
      any = true;
      continue;
    }
    mn = ray3d::Vec3{std::min(mn.x, b.mnX), std::min(mn.y, b.mnY), std::min(mn.z, b.mnZ)};
    mx = ray3d::Vec3{std::max(mx.x, b.mxX), std::max(mx.y, b.mxY), std::max(mx.z, b.mxZ)};
  }
  if (!any)
    return false;
  *outMin = mn;
  *outMax = mx;
  if (outSkipped)
    *outSkipped = skipped;
  return true;
}

bool ComputeSelectedExtents3d(const AppCommandState& st, const Viewport* vpFilter,
                              ray3d::Vec3* outMin, ray3d::Vec3* outMax) {
  if (!outMin || !outMax)
    return false;
  if (st.selection.empty() && st.selectedSurveyPointIndices.empty())
    return false;
  const auto entityKey = [](SelectedEntity::Type type, int index) -> std::uint64_t {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(type)) << 32) |
           static_cast<std::uint64_t>(static_cast<std::uint32_t>(index));
  };
  std::unordered_set<std::uint64_t> selectedEntities;
  selectedEntities.reserve(st.selection.size());
  for (const SelectedEntity& sel : st.selection)
    selectedEntities.insert(entityKey(sel.type, sel.index));
  std::unordered_set<int> selectedSurvey(st.selectedSurveyPointIndices.begin(),
                                         st.selectedSurveyPointIndices.end());

  std::vector<EntityBox> boxes;
  CollectEntityBoxes(st, boxes, vpFilter, /*visibleOnly=*/true);
  bool any = false;
  ray3d::Vec3 mn{};
  ray3d::Vec3 mx{};
  for (const EntityBox& b : boxes) {
    const bool matched = b.surveyPoint
                             ? (selectedSurvey.find(b.selection.index) != selectedSurvey.end())
                             : (selectedEntities.find(entityKey(b.selection.type, b.selection.index)) !=
                                selectedEntities.end());
    if (!matched)
      continue;
    if (!any) {
      mn = ray3d::Vec3{b.mnX, b.mnY, b.mnZ};
      mx = ray3d::Vec3{b.mxX, b.mxY, b.mxZ};
      any = true;
    } else {
      mn = ray3d::Vec3{std::min(mn.x, b.mnX), std::min(mn.y, b.mnY), std::min(mn.z, b.mnZ)};
      mx = ray3d::Vec3{std::max(mx.x, b.mxX), std::max(mx.y, b.mxY), std::max(mx.z, b.mxZ)};
    }
  }
  if (!any)
    return false;
  *outMin = mn;
  *outMax = mx;
  return true;
}

bool GetSourceLimitsLocal(const AppCommandState& st, double* mnX, double* mxX, double* mnY, double* mxY) {
  const auto& src = st.drawing.sourceDrawing;
  if (!src.present)
    return false;
  const double lx0 = src.limitsMin[0] - st.drawing.worldDocumentOriginX;
  const double ly0 = src.limitsMin[1] - st.drawing.worldDocumentOriginY;
  const double lx1 = src.limitsMax[0] - st.drawing.worldDocumentOriginX;
  const double ly1 = src.limitsMax[1] - st.drawing.worldDocumentOriginY;
  if (!std::isfinite(lx0) || !std::isfinite(ly0) || !std::isfinite(lx1) || !std::isfinite(ly1))
    return false;
  if (!(lx1 > lx0) || !(ly1 > ly0))
    return false;
  *mnX = lx0;
  *mxX = lx1;
  *mnY = ly0;
  *mxY = ly1;
  return true;
}

} // namespace

bool ComputeWorldExtents3d(const AppCommandState& st, ray3d::Vec3* outMin, ray3d::Vec3* outMax,
                           int* outSkipped, double outlierTailFraction) {
  return ComputeWorldExtents3dImpl(st, outMin, outMax, outSkipped, outlierTailFraction, /*filterOutliers=*/true);
}


/// reject (REQ-201). Accepts the AutoCAD-ish spellings a user is likely to try.
bool ApplyVisualStyleValue(AppCommandState& st, const std::string& raw, std::vector<std::string>& log) {
  VisualStyle s = st.drawing.display.viewportVisualStyle;
  if (!VisualStyleFromName(StringUtil::trimCopy(raw), &s)) {
    log.push_back("VISUALSTYLE — enter 2D, HIDDEN or SHADED.");
    return false;
  }
  // Like AutoCAD's VSCURRENT, the style belongs to the viewport being worked in: a layout viewport (floating
  // model space, or the one selected on the sheet) carries its own, and it is what that viewport draws with.
  if (st.activeSpaceIndex >= 0 && st.activeSpaceIndex < static_cast<int>(st.drawing.paperLayouts.size())) {
    std::vector<Viewport>& all = st.drawing.paperLayouts[static_cast<size_t>(st.activeSpaceIndex)].viewports;
    std::vector<Viewport*> targets;
    if (Viewport* viewport = CurrentViewport(st)) {
      targets.push_back(viewport);
    } else if (!st.selectedViewports.empty()) {
      for (int i : st.selectedViewports)
        if (i >= 0 && i < static_cast<int>(all.size()))
          targets.push_back(&all[static_cast<size_t>(i)]);
    } else if (all.size() == 1) {
      targets.push_back(&all.front());
    }
    if (targets.empty()) {
      // Setting model space's style from here would change nothing on the sheet.
      log.push_back("VISUALSTYLE — select a viewport, or double-click inside one, first.");
      return false;
    }
    if (std::any_of(targets.begin(), targets.end(), [&](const Viewport* v) { return v->visualStyle != s; })) {
      PushUndoSnapshot(st, "Viewport visual style");
      for (Viewport* v : targets)
        v->visualStyle = s;
      BumpCadGpuCache(st);
    }
    log.push_back(std::string(targets.size() > 1 ? "Viewports' visual style = " : "Viewport visual style = ") +
                  VisualStyleName(s) + ".");
    return true;
  }
  if (st.drawing.display.viewportVisualStyle != s) {
    PushUndoSnapshot(st, "Visual style");
    st.drawing.display.viewportVisualStyle = s;
    BumpCadGpuCache(st);
  }
  log.push_back(std::string("Visual style = ") + VisualStyleName(s) + ".");
  return true;
}

/// Shared by the prompt and the inline `CROSSHAIR3D ON` form (REQ-310), like the two above.
///
/// Reuses \ref ProjectionFromName's ON/OFF spellings via its own small table rather than borrowing
/// that function: the two settings are unrelated, and a shared parser would make `CROSSHAIR3D
/// PERSPECTIVE` legal.
bool ApplyCrosshair3dValue(AppCommandState& st, const std::string& raw, std::vector<std::string>& log) {
  std::string v;
  for (char c : StringUtil::trimCopy(raw)) {
    if (c == ' ' || c == '\t')
      continue;
    v.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c));
  }
  if (v == "on" || v == "1" || v == "3d" || v == "yes")
    st.viewportCrosshair3d = true;
  else if (v == "off" || v == "0" || v == "2d" || v == "no")
    st.viewportCrosshair3d = false;
  else {
    log.push_back("CROSSHAIR3D - enter ON or OFF.");
    return false;
  }
  log.push_back(st.viewportCrosshair3d
                    ? "3D crosshair = ON - the cursor shows the UCS X/Y/Z axes."
                    : "3D crosshair = OFF - the cursor is the standard two-arm crosshair.");
  return true;
}

/// Canonical name of a projection, for the command line, the ribbon and `internal document payload` (REQ-309).
const char* ProjectionName(Camera::Projection p) {
  return p == Camera::Projection::Perspective ? "Perspective" : "Orthographic";
}

/// Parse a user-typed projection name. Case-insensitive and tolerant of the spellings someone
/// actually types, mirroring \ref VisualStyleFromName — including the raw ordinals, and the two
/// senses of the bare command (`PERSPECTIVE ON`).
bool ProjectionFromName(const std::string& raw, Camera::Projection* out) {
  if (!out)
    return false;
  std::string v;
  v.reserve(raw.size());
  for (char c : raw) {
    if (c == ' ' || c == '\t')
      continue;
    v.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c));
  }
  if (v == "o" || v == "ortho" || v == "orthographic" || v == "parallel" || v == "off" || v == "0")
    *out = Camera::Projection::Orthographic;
  else if (v == "p" || v == "persp" || v == "perspective" || v == "on" || v == "1")
    *out = Camera::Projection::Perspective;
  else
    return false;
  return true;
}

/// Shared by the prompt and the inline `PERSPECTIVE ON` form so neither can set a value the other
/// would reject (REQ-201) — the same reason \ref ApplyVisualStyleValue exists.
///
/// Switching projection touches no stored coordinate: it changes only how the drawing is looked
/// at, the rule REQ-154 states for the UCS and REQ-309 restates here.
bool ApplyProjectionValue(AppCommandState& st, const std::string& raw, std::vector<std::string>& log) {
  Camera::Projection p = st.viewportProjection;
  if (!ProjectionFromName(StringUtil::trimCopy(raw), &p)) {
    log.push_back("PERSPECTIVE - enter ON (perspective) or OFF (orthographic).");
    return false;
  }
  st.viewportProjection = p;
  log.push_back(std::string("Projection = ") + ProjectionName(p) + ".");
  return true;
}

/// Set the perspective field of view (REQ-309).
///
/// Refuses anything outside [kMinFovDeg, kMaxFovDeg] rather than clamping, because a clamp would
/// silently accept a typo: `FOV 400` is not a request for 179 degrees, it is a mistake, and
/// REQ-201 wants it refused with the previous value intact. Non-finite input is caught by the same
/// bound test, which is why it is written as a positive range check.
bool ApplyFovValue(AppCommandState& st, const std::string& raw, std::vector<std::string>& log) {
  double v = 0.0;
  if (!ParseOneFloat(raw, &v) || !std::isfinite(v) || !(v >= kMinFovDeg && v <= kMaxFovDeg)) {
    char buf[128];
    PrintRounded(buf, sizeof(buf), "FOV - enter an angle between %.0f and %.0f degrees.",
                  static_cast<double>(kMinFovDeg), static_cast<double>(kMaxFovDeg));
    log.push_back(buf);
    return false;
  }
  st.viewportFovDeg = static_cast<float>(v);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "FOV = %.4g degrees.", static_cast<double>(st.viewportFovDeg));
  log.push_back(buf);
  return true;
}


namespace {

constexpr const char* kZoomPrompt =
    "ZOOM — specify corner of window or scale factor (nX), or "
    "[All/Center/Extents/Object/Previous/Scale/Window] <Extents>:";

Viewport* ActiveFloatingViewportMutable(AppCommandState& st) {
  if (!InFloatingModelSpace(st) || st.viewportZoomLocked)
    return nullptr;
  if (st.floatingViewportLayout < 0 ||
      static_cast<size_t>(st.floatingViewportLayout) >= st.drawing.paperLayouts.size())
    return nullptr;
  PaperLayout& L = st.drawing.paperLayouts[static_cast<size_t>(st.floatingViewportLayout)];
  if (st.floatingViewportIndex < 0 || static_cast<size_t>(st.floatingViewportIndex) >= L.viewports.size())
    return nullptr;
  return &L.viewports[static_cast<size_t>(st.floatingViewportIndex)];
}

bool SameHistoryTarget(const ViewHistoryEntry& a, const ViewHistoryEntry& b) {
  if (a.floatingViewport != b.floatingViewport)
    return false;
  if (a.floatingViewport)
    return a.floatingLayout == b.floatingLayout && a.floatingIndex == b.floatingIndex;
  return a.spaceIndex == b.spaceIndex;
}

bool ViewHistoryEntriesMatch(const ViewHistoryEntry& a, const ViewHistoryEntry& b) {
  if (!SameHistoryTarget(a, b))
    return false;
  constexpr double kPanTol = 1e-6;
  constexpr double kAngTol = 1e-3;
  if (std::fabs(a.azimuthDeg - b.azimuthDeg) > kAngTol ||
      std::fabs(a.elevationDeg - b.elevationDeg) > kAngTol ||
      std::fabs(a.rollDeg - b.rollDeg) > kAngTol)
    return false;
  if (a.projection != b.projection)
    return false;
  if (a.projection == Camera::Projection::Perspective && std::fabs(a.fovDeg - b.fovDeg) > kAngTol)
    return false;
  if (a.floatingViewport) {
    const double scaleRef = std::max(1e-6, static_cast<double>(std::max(a.vpScaleModelPerPaperIn,
                                                                        b.vpScaleModelPerPaperIn)));
    return std::fabs(a.vpModelCenterX - b.vpModelCenterX) <= kPanTol &&
           std::fabs(a.vpModelCenterY - b.vpModelCenterY) <= kPanTol &&
           std::fabs(static_cast<double>(a.vpScaleModelPerPaperIn) -
                     static_cast<double>(b.vpScaleModelPerPaperIn)) <= scaleRef * 1e-5;
  }
  const double zoomRef = std::max(1e-8, static_cast<double>(std::max(a.zoom, b.zoom)));
  return std::fabs(a.panX - b.panX) <= kPanTol && std::fabs(a.panY - b.panY) <= kPanTol &&
         std::fabs(a.panZ - b.panZ) <= kPanTol &&
         std::fabs(static_cast<double>(a.zoom) - static_cast<double>(b.zoom)) <= zoomRef * 1e-5;
}

bool ParseStrictPositiveDecimal(std::string_view raw, double* out) {
  if (!out || raw.empty())
    return false;
  // Reject leading/trailing whitespace, signs, hex floats, and commas.
  const unsigned char first = static_cast<unsigned char>(raw.front());
  if (!std::isdigit(first) && first != '.')
    return false;
  for (char c : raw) {
    if (c == ',' || std::isspace(static_cast<unsigned char>(c)) || c == 'x' || c == 'X')
      return false;
  }
  double v = 0.0;
  const char* begin = raw.data();
  const char* end = begin + raw.size();
  const auto res = std::from_chars(begin, end, v);
  if (res.ec != std::errc{} || res.ptr != end)
    return false;
  if (!std::isfinite(v) || !(v > 0.0))
    return false;
  *out = v;
  return true;
}

bool ParsePositiveZoomNumber(std::string_view raw, double* out) {
  if (!out || raw.empty())
    return false;
  const size_t slash = raw.find('/');
  if (slash == std::string_view::npos)
    return ParseStrictPositiveDecimal(raw, out);
  if (raw.find('/', slash + 1) != std::string_view::npos)
    return false;
  double num = 0.0;
  double den = 0.0;
  if (!ParseStrictPositiveDecimal(raw.substr(0, slash), &num) ||
      !ParseStrictPositiveDecimal(raw.substr(slash + 1), &den))
    return false;
  const double q = num / den;
  if (!std::isfinite(q) || !(q > 0.0))
    return false;
  *out = q;
  return true;
}

/// Parse `2`, `0.5`, `2x`, `0.5X`, `1/2x`, `1/50xp`, `0.02XP`.
bool ParseZoomScaleToken(const std::string& raw, double* outFactor, bool* outIsXp, bool* outHasSuffix) {
  if (!outFactor || !outIsXp || !outHasSuffix)
    return false;
  const std::string trimmed = StringUtil::trimCopy(raw);
  if (trimmed.empty())
    return false;
  std::string low = StringUtil::toLowerAsciiCopy(trimmed);
  bool isXp = false;
  bool hasSuffix = false;
  if (low.size() >= 2 && low.substr(low.size() - 2) == "xp") {
    isXp = true;
    hasSuffix = true;
    low.resize(low.size() - 2);
  } else if (low.size() >= 1 && low.back() == 'x') {
    hasSuffix = true;
    low.pop_back();
  }
  double val = 0.0;
  if (!ParsePositiveZoomNumber(low, &val))
    return false;
  *outFactor = val;
  *outIsXp = isXp;
  *outHasSuffix = hasSuffix;
  return true;
}

bool ParseZoomPointToken(AppCommandState& st, const std::string& raw, ray3d::Vec3* outLocal,
                         bool requireComma = false) {
  if (!outLocal)
    return false;
  const std::string s = StringUtil::trimCopy(raw);
  if (s.empty())
    return false;
  if (requireComma && s.find(',') == std::string::npos)
    return false;
  if (CadViewIsSheet(st)) {
    double px = 0.0;
    double py = 0.0;
    if (!ParseWorldPointD(s, &px, &py, /*allowRelative=*/false, 0.0, 0.0))
      return false;
    if (!std::isfinite(px) || !std::isfinite(py))
      return false;
    *outLocal = {px, py, 0.0};
    return true;
  }
  double lx = 0.0;
  double ly = 0.0;
  if (!ParseStoragePoint(st, s, &lx, &ly, /*allowRelative=*/false, 0.0, 0.0))
    return false;
  const double lz = st.resolvedPointZValid ? static_cast<double>(st.resolvedPointZ) : st.viewportPanZ;
  if (!std::isfinite(lx) || !std::isfinite(ly) || !std::isfinite(lz))
    return false;
  *outLocal = {lx, ly, lz};
  return true;
}

bool TrySplitTwoTokens(const std::string& s, std::string* first, std::string* second) {
  std::istringstream iss(s);
  std::string a;
  std::string b;
  std::string extra;
  if (!(iss >> a >> b))
    return false;
  if (iss >> extra)
    return false;
  *first = std::move(a);
  *second = std::move(b);
  return true;
}

void QueueZoomWindowRect(AppCommandState& st, double x0, double y0, double x1, double y1) {
  ClearPendingViewportZoom(st);
  st.pendingZoomCorner = {x0, y0, 0.0};
  st.pendingZoomOpposite = {x1, y1, 0.0};
  st.selBoxWaitingSecond = false;
  st.pendingZoomWindow = true;
}

bool ApplyFrameBox3dToCamera(AppCommandState& st, const ray3d::Vec3& bmn, const ray3d::Vec3& bmx,
                             float viewportAspect, double* panX, double* panY, float* zoom) {
  float rot[16];
  CadViewCamera(st).ViewRotation(rot);
  const double right[3] = {rot[0], rot[4], rot[8]};
  const double up[3] = {rot[1], rot[5], rot[9]};
  const double back[3] = {rot[2], rot[6], rot[10]};
  const double mn3[3] = {bmn.x, bmn.y, bmn.z};
  const double mx3[3] = {bmx.x, bmx.y, bmx.z};
  double target[3] = {0., 0., 0.};
  float newZoom = st.viewportZoom;
  if (!zoomframing::FrameBoxInView(mn3, mx3, right, up, back, viewportAspect,
                                   st.viewportProjection == Camera::Projection::Perspective,
                                   st.viewportFovDeg, target, &newZoom))
    return false;
  PushViewHistory(st);
  st.viewportPanX = target[0];
  st.viewportPanY = target[1];
  st.viewportPanZ = target[2];
  st.viewportZoom = newZoom;
  BumpCadGpuCache(st);
  if (panX)
    *panX = st.viewportPanX;
  if (panY)
    *panY = st.viewportPanY;
  if (zoom)
    *zoom = st.viewportZoom;
  return true;
}

bool ApplyFrameRect2dToCamera(AppCommandState& st, double mnX, double mxX, double mnY, double mxY,
                              float viewportAspect, double* panX, double* panY, float* zoom) {
  double nextPanX = st.viewportPanX;
  double nextPanY = st.viewportPanY;
  float nextZoom = st.viewportZoom;
  if (!zoomframing::FrameWorldRect(mnX, mxX, mnY, mxY, viewportAspect, &nextPanX, &nextPanY, &nextZoom))
    return false;
  PushViewHistory(st);
  st.viewportPanX = nextPanX;
  st.viewportPanY = nextPanY;
  st.viewportZoom = nextZoom;
  BumpCadGpuCache(st);
  if (panX)
    *panX = st.viewportPanX;
  if (panY)
    *panY = st.viewportPanY;
  if (zoom)
    *zoom = st.viewportZoom;
  return true;
}

/// ZOOM Window: the rectangle the user drew becomes the view. It was drawn square to the screen, so it is
/// measured along the camera's own axes, which holds in a rotated or orbited view as well as in plan.
struct ZoomWindowFrame {
  ray3d::Vec3 center;
  ray3d::Vec3 back;  ///< from the target toward the eye
  double halfU = 0.0, halfV = 0.0;
  /// False for two clicks on the same spot, which mark no rectangle.
  [[nodiscard]] bool drawn() const { return std::max(halfU, halfV) > 0.5 * zoomframing::kWindowFit.minSpan; }
};

ZoomWindowFrame ZoomWindowInView(const AppCommandState& st, const Camera& cam) {
  float rot[16];
  cam.ViewRotation(rot);
  const ray3d::Vec3 across = ray3d::Sub(st.pendingZoomOpposite, st.pendingZoomCorner);
  ZoomWindowFrame f;
  f.center = ray3d::Add(st.pendingZoomCorner, ray3d::Scale(across, 0.5));
  f.back = {rot[2], rot[6], rot[10]};
  f.halfU = 0.5 * std::fabs(ray3d::Dot(across, {rot[0], rot[4], rot[8]}));
  f.halfV = 0.5 * std::fabs(ray3d::Dot(across, {rot[1], rot[5], rot[9]}));
  return f;
}

bool ApplyZoomWindowToCamera(AppCommandState& st, float viewportAspect, double* panX, double* panY, float* zoom) {
  const ZoomWindowFrame f = ZoomWindowInView(st, CadViewCamera(st));
  double u = 0.0, v = 0.0;
  float nextZoom = st.viewportZoom;
  if (!std::isfinite(f.center.x) || !std::isfinite(f.center.y) || !std::isfinite(f.center.z) || !f.drawn() ||
      !zoomframing::FrameWorldRect(-f.halfU, f.halfU, -f.halfV, f.halfV, viewportAspect, &u, &v, &nextZoom,
                                   zoomframing::kWindowFit))
    return false;
  PushViewHistory(st);
  st.viewportPanX = f.center.x;
  st.viewportPanY = f.center.y;
  if (!CadViewIsPlan(st))
    st.viewportPanZ = f.center.z;
  st.viewportZoom = nextZoom;
  BumpCadGpuCache(st);
  if (panX)
    *panX = st.viewportPanX;
  if (panY)
    *panY = st.viewportPanY;
  if (zoom)
    *zoom = st.viewportZoom;
  return true;
}

bool ApplyZoomWindowToFloatingViewport(AppCommandState& st, Viewport& vp) {
  Camera cam;
  cam.azimuthDeg = st.viewportAzimuthDeg;
  cam.elevationDeg = st.viewportElevationDeg;
  cam.rollDeg = st.viewportRollDeg;
  const ZoomWindowFrame f = ZoomWindowInView(st, cam);
  ray3d::Vec3 center = f.center;
  if (std::fabs(f.back.z) > 1e-4)  // a viewport looks at elevation 0: slide there along the line of sight
    center = ray3d::Sub(center, ray3d::Scale(f.back, center.z / f.back.z));
  double u = 0.0, v = 0.0, scale = vp.scaleModelPerPaperIn;
  if (!std::isfinite(center.x) || !std::isfinite(center.y) || !f.drawn() ||
      !zoomframing::FrameWorldRectInViewport(-f.halfU, f.halfU, -f.halfV, f.halfV, vp.paperWIn, vp.paperHIn, &u, &v,
                                             &scale, zoomframing::kWindowFit))
    return false;
  PushViewHistory(st);
  vp.modelCenterX = center.x + st.drawing.worldDocumentOriginX;
  vp.modelCenterY = center.y + st.drawing.worldDocumentOriginY;
  vp.scaleModelPerPaperIn = scale;
  BumpCadGpuCache(st);
  return true;
}

bool ApplyFrameRectToFloatingViewport(AppCommandState& st, Viewport& vp, double mnX, double mxX,
                                      double mnY, double mxY) {
  double cx = 0.0;
  double cy = 0.0;
  double scale = vp.scaleModelPerPaperIn;
  if (!zoomframing::FrameWorldRectInViewport(mnX, mxX, mnY, mxY, vp.paperWIn, vp.paperHIn, &cx, &cy, &scale))
    return false;
  PushViewHistory(st);
  vp.modelCenterX = cx + st.drawing.worldDocumentOriginX;
  vp.modelCenterY = cy + st.drawing.worldDocumentOriginY;
  vp.scaleModelPerPaperIn = scale;
  BumpCadGpuCache(st);
  return true;
}

/// Frame a 3D local-space box inside a non-plan (orbited/front/perspective) floating viewport.
/// Viewport targets always lie on z = 0 (`CameraForViewport`), so tilted views project the box
/// centre along the camera's line of sight onto z = 0, while horizontal elevation views keep
/// targetZ = 0 and size the view height to cover the box's full Z extent with the standard margin.
bool ApplyFrameBox3dToFloatingViewport(AppCommandState& st, Viewport& vp, const ray3d::Vec3& bmn,
                                       const ray3d::Vec3& bmx) {
  if (!std::isfinite(vp.paperWIn) || !std::isfinite(vp.paperHIn) || vp.paperWIn <= 0.0 || vp.paperHIn <= 0.0)
    return false;
  const double mn3[3] = {std::min(bmn.x, bmx.x), std::min(bmn.y, bmx.y), std::min(bmn.z, bmx.z)};
  const double mx3[3] = {std::max(bmn.x, bmx.x), std::max(bmn.y, bmx.y), std::max(bmn.z, bmx.z)};
  for (int i = 0; i < 3; ++i) {
    if (!std::isfinite(mn3[i]) || !std::isfinite(mx3[i]) || !std::isfinite(mx3[i] - mn3[i]))
      return false;
  }
  Camera cam;
  cam.azimuthDeg = st.viewportAzimuthDeg;
  cam.elevationDeg = st.viewportElevationDeg;
  cam.rollDeg = st.viewportRollDeg;
  float rot[16];
  cam.ViewRotation(rot);
  const double right[3] = {rot[0], rot[4], rot[8]};
  const double up[3] = {rot[1], rot[5], rot[9]};
  const double back[3] = {rot[2], rot[6], rot[10]};
  const double c[3] = {0.5 * (mn3[0] + mx3[0]), 0.5 * (mn3[1] + mx3[1]), 0.5 * (mn3[2] + mx3[2])};
  double target[3] = {c[0], c[1], 0.0};
  if (std::fabs(back[2]) > 1e-4) {
    const double s = -c[2] / back[2];
    target[0] = c[0] + s * back[0];
    target[1] = c[1] + s * back[1];
  }
  if (!std::isfinite(target[0]) || !std::isfinite(target[1]))
    return false;

  const double aspect = static_cast<double>(std::max<double>(vp.paperWIn / vp.paperHIn, 1e-6f));
  const double keep = 1.0 - static_cast<double>(zoomframing::kMarginFraction);
  const double minHalf = 0.5 * zoomframing::kMinFrameSpan;
  const double tanHalf =
      vp.camPerspective
          ? std::tan(0.5 * std::clamp(static_cast<double>(vp.camFovDeg), 1.0, 170.0) * 3.14159265358979323846 / 180.0)
          : 0.0;
  double uMax = 0.0;
  double vMax = 0.0;
  double needHalfH = minHalf / keep;
  for (int i = 0; i < 8; ++i) {
    const double d[3] = {((i & 1) ? mx3[0] : mn3[0]) - target[0],
                         ((i & 2) ? mx3[1] : mn3[1]) - target[1],
                         ((i & 4) ? mx3[2] : mn3[2]) - target[2]};
    const double u = std::fabs(d[0] * right[0] + d[1] * right[1] + d[2] * right[2]);
    const double v = std::fabs(d[0] * up[0] + d[1] * up[1] + d[2] * up[2]);
    uMax = std::max(uMax, u);
    vMax = std::max(vMax, v);
    if (vp.camPerspective) {
      const double w = d[0] * back[0] + d[1] * back[1] + d[2] * back[2];
      needHalfH = std::max(needHalfH, std::max(u / (keep * aspect), v / keep) + w * tanHalf);
    }
  }
  if (!vp.camPerspective) {
    needHalfH = std::max(std::max(vMax, minHalf) / keep, std::max(uMax, minHalf) / (keep * aspect));
  }
  const double scale = (2.0 * needHalfH) / static_cast<double>(vp.paperHIn);
  if (!std::isfinite(scale) || !(scale > 0.0))
    return false;

  PushViewHistory(st);
  vp.modelCenterX = target[0] + st.drawing.worldDocumentOriginX;
  vp.modelCenterY = target[1] + st.drawing.worldDocumentOriginY;
  vp.scaleModelPerPaperIn = std::clamp(scale, 1.e-6, 1.e9);
  BumpCadGpuCache(st);
  return true;
}

} // namespace

void PushViewHistory(AppCommandState& st) {
  ViewHistoryEntry entry;
  entry.azimuthDeg = st.viewportAzimuthDeg;
  entry.elevationDeg = st.viewportElevationDeg;
  entry.rollDeg = st.viewportRollDeg;
  if (Viewport* vp = ActiveFloatingViewportMutable(st); vp && !vp->locked) {
    entry.floatingViewport = true;
    entry.floatingLayout = st.floatingViewportLayout;
    entry.floatingIndex = st.floatingViewportIndex;
    entry.vpModelCenterX = vp->modelCenterX;
    entry.vpModelCenterY = vp->modelCenterY;
    entry.vpScaleModelPerPaperIn = vp->scaleModelPerPaperIn;
    entry.projection = vp->camPerspective ? Camera::Projection::Perspective : Camera::Projection::Orthographic;
    entry.fovDeg = vp->camFovDeg;
  } else {
    entry.floatingViewport = false;
    entry.spaceIndex = st.activeSpaceIndex;
    entry.panX = st.viewportPanX;
    entry.panY = st.viewportPanY;
    entry.panZ = st.viewportPanZ;
    entry.zoom = st.viewportZoom;
    entry.projection = st.viewportProjection;
    entry.fovDeg = st.viewportFovDeg;
  }
  for (auto it = st.viewPrevious.rbegin(); it != st.viewPrevious.rend(); ++it) {
    if (SameHistoryTarget(*it, entry)) {
      if (ViewHistoryEntriesMatch(*it, entry))
        return;
      break;
    }
  }
  st.viewPrevious.push_back(entry);
  const auto matchesTarget = [&entry](const ViewHistoryEntry& candidate) {
    return SameHistoryTarget(candidate, entry);
  };
  while (std::count_if(st.viewPrevious.begin(), st.viewPrevious.end(), matchesTarget) >
         static_cast<std::ptrdiff_t>(kViewPreviousDepth)) {
    st.viewPrevious.erase(std::find_if(st.viewPrevious.begin(), st.viewPrevious.end(), matchesTarget));
  }
  ++st.viewHistoryMutationSerial;
}

bool ApplyZoomPrevious(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  if (InFloatingModelSpace(st) && !st.viewportZoomLocked) {
    Viewport* vp = ActiveFloatingViewportMutable(st);
    if (!vp) {
      log.push_back("ZOOM PREVIOUS — no active viewport.");
      return false;
    }
    if (vp->locked) {
      log.push_back("ZOOM PREVIOUS — the viewport is locked; its view is unchanged.");
      return false;
    }
    for (size_t i = st.viewPrevious.size(); i-- > 0;) {
      const ViewHistoryEntry& e = st.viewPrevious[i];
      if (!e.floatingViewport || e.floatingLayout != st.floatingViewportLayout ||
          e.floatingIndex != st.floatingViewportIndex)
        continue;
      vp->modelCenterX = e.vpModelCenterX;
      vp->modelCenterY = e.vpModelCenterY;
      vp->scaleModelPerPaperIn = e.vpScaleModelPerPaperIn;
      vp->camPerspective = (e.projection == Camera::Projection::Perspective);
      vp->camFovDeg = e.fovDeg;
      st.viewportAzimuthDeg = e.azimuthDeg;
      st.viewportElevationDeg = e.elevationDeg;
      st.viewportRollDeg = e.rollDeg;
      st.viewportProjection = e.projection;
      st.viewportFovDeg = e.fovDeg;
      st.viewAnimActive = false;
      CadSyncFloatingView(st);
      st.viewPrevious.erase(st.viewPrevious.begin() + static_cast<std::ptrdiff_t>(i));
      ++st.viewHistoryMutationSerial;
      BumpCadGpuCache(st);
      log.push_back("Zoom previous applied in viewport.");
      return true;
    }
    log.push_back("ZOOM PREVIOUS — no previous view.");
    return false;
  }
  for (size_t i = st.viewPrevious.size(); i-- > 0;) {
    const ViewHistoryEntry& e = st.viewPrevious[i];
    if (e.floatingViewport || e.spaceIndex != st.activeSpaceIndex)
      continue;
    st.viewportPanX = e.panX;
    st.viewportPanY = e.panY;
    st.viewportPanZ = e.panZ;
    st.viewportZoom = e.zoom;
    st.viewportAzimuthDeg = e.azimuthDeg;
    st.viewportElevationDeg = e.elevationDeg;
    st.viewportRollDeg = e.rollDeg;
    st.viewportProjection = e.projection;
    st.viewportFovDeg = e.fovDeg;
    st.viewAnimActive = false;
    st.viewPrevious.erase(st.viewPrevious.begin() + static_cast<std::ptrdiff_t>(i));
    ++st.viewHistoryMutationSerial;
    BumpCadGpuCache(st);
    log.push_back("Zoom previous applied.");
    return true;
  }
  log.push_back("ZOOM PREVIOUS — no previous view.");
  return false;
}

bool ApplyZoomScale(AppCommandState& st, double factor, bool isXp, std::vector<std::string>& log) {
  if (!std::isfinite(factor) || !(factor > 0.0)) {
    log.push_back("ZOOM SCALE — enter a positive finite scale factor.");
    return false;
  }
  ClearPendingViewportZoom(st);
  if (isXp) {
    if (!InFloatingModelSpace(st) || st.viewportZoomLocked) {
      log.push_back("ZOOM XP — activate an unlocked layout viewport first.");
      return false;
    }
    Viewport* vp = ActiveFloatingViewportMutable(st);
    if (!vp) {
      log.push_back("ZOOM XP — no active viewport.");
      return false;
    }
    if (vp->locked) {
      log.push_back("ZOOM XP — the viewport is locked; its view is unchanged.");
      return false;
    }
    const double newScale = 1.0 / factor;
    if (!std::isfinite(newScale) || !(newScale > 0.0)) {
      log.push_back("ZOOM XP — scale factor is out of range.");
      return false;
    }
    PushViewHistory(st);
    vp->scaleModelPerPaperIn = std::clamp(newScale, 1.e-6, 1.e9);
    BumpCadGpuCache(st);
    char buf[160];
    std::snprintf(buf, sizeof(buf), "Zoom scale applied in viewport (%.6gXP, scale %.6g model units/in).",
                  factor, static_cast<double>(vp->scaleModelPerPaperIn));
    log.push_back(buf);
    return true;
  }
  if (InFloatingModelSpace(st) && !st.viewportZoomLocked) {
    Viewport* vp = ActiveFloatingViewportMutable(st);
    if (!vp) {
      log.push_back("ZOOM SCALE — no active viewport.");
      return false;
    }
    if (vp->locked) {
      log.push_back("ZOOM SCALE — the viewport is locked; its view is unchanged.");
      return false;
    }
    const double newScale = static_cast<double>(vp->safeScale()) / factor;
    if (!std::isfinite(newScale) || !(newScale > 0.0)) {
      log.push_back("ZOOM SCALE — scale factor is out of range.");
      return false;
    }
    PushViewHistory(st);
    vp->scaleModelPerPaperIn = std::clamp(newScale, 1.e-6, 1.e9);
    BumpCadGpuCache(st);
    char buf[160];
    std::snprintf(buf, sizeof(buf), "Zoom scale %.6gX applied in viewport (scale %.6g model units/in).",
                  factor, static_cast<double>(vp->scaleModelPerPaperIn));
    log.push_back(buf);
    return true;
  }
  const double newZoom = static_cast<double>(st.viewportZoom) * factor;
  if (!std::isfinite(newZoom) || !(newZoom > 0.0)) {
    log.push_back("ZOOM SCALE — scale factor is out of range.");
    return false;
  }
  PushViewHistory(st);
  st.viewportZoom = static_cast<float>(std::clamp(newZoom, 1.e-8, 1.e8));
  BumpCadGpuCache(st);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "Zoom scale %.6gX applied (zoom=%.6g).",
                factor, static_cast<double>(st.viewportZoom));
  log.push_back(buf);
  return true;
}

bool ApplyZoomCenter(AppCommandState& st, const ray3d::Vec3& centerLocal, double value, bool isMagnification,
                     bool hasValue, std::vector<std::string>& log) {
  if (!std::isfinite(centerLocal.x) || !std::isfinite(centerLocal.y) || !std::isfinite(centerLocal.z)) {
    log.push_back("ZOOM CENTER — center point is not finite; view unchanged.");
    return false;
  }
  if (hasValue && (!std::isfinite(value) || !(value > 0.0))) {
    log.push_back("ZOOM CENTER — magnification or height must be a positive finite number.");
    return false;
  }
  ClearPendingViewportZoom(st);
  if (InFloatingModelSpace(st) && !st.viewportZoomLocked) {
    Viewport* vp = ActiveFloatingViewportMutable(st);
    if (!vp) {
      log.push_back("ZOOM CENTER — no active viewport.");
      return false;
    }
    if (vp->locked) {
      log.push_back("ZOOM CENTER — the viewport is locked; its view is unchanged.");
      return false;
    }
    double newScale = static_cast<double>(vp->safeScale());
    if (hasValue) {
      if (isMagnification) {
        newScale = newScale / value;
      } else {
        if (!(vp->paperHIn > 0.0)) {
          log.push_back("ZOOM CENTER — viewport height is not valid.");
          return false;
        }
        newScale = value / static_cast<double>(vp->paperHIn);
      }
      if (!std::isfinite(newScale) || !(newScale > 0.0)) {
        log.push_back("ZOOM CENTER — magnification or height is out of range.");
        return false;
      }
    }
    PushViewHistory(st);
    vp->modelCenterX = centerLocal.x + st.drawing.worldDocumentOriginX;
    vp->modelCenterY = centerLocal.y + st.drawing.worldDocumentOriginY;
    vp->scaleModelPerPaperIn = std::clamp(newScale, 1.e-6, 1.e9);
    BumpCadGpuCache(st);
    log.push_back("Zoom center applied in viewport.");
    return true;
  }
  double newZoom = static_cast<double>(st.viewportZoom);
  if (hasValue) {
    if (isMagnification)
      newZoom = newZoom * value;
    else
      newZoom = (2.0 * static_cast<double>(zoomframing::kOrthoHalfHRef)) / value;
    if (!std::isfinite(newZoom) || !(newZoom > 0.0)) {
      log.push_back("ZOOM CENTER — magnification or height is out of range.");
      return false;
    }
  }
  PushViewHistory(st);
  st.viewportPanX = centerLocal.x;
  st.viewportPanY = centerLocal.y;
  if (!CadViewIsSheet(st))
    st.viewportPanZ = centerLocal.z;
  st.viewportZoom = static_cast<float>(std::clamp(newZoom, 1.e-8, 1.e8));
  BumpCadGpuCache(st);
  log.push_back("Zoom center applied.");
  return true;
}

void StartZoomCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  using K = AppCommandState::Kind;
  if (st.active != K::None && st.active != K::Zoom) {
    log.push_back("ZOOM — finish or cancel the active command first.");
    return;
  }
  ClearPendingViewportZoom(st);
  stepengine::BeginSession(
      st, std::make_unique<stepengine::ZoomSession>(stepengine::ZoomPhase::WaitOptionOrWindowCorner),
      /*recordAsLastCommand=*/false);
  if (!args.empty()) {
    ProcessZoomCommandLine(st, args, log);
    return;
  }
  log.push_back(kZoomPrompt);
}

bool ProcessZoomCommandLine(AppCommandState& st, const std::string& line, std::vector<std::string>& log) {
  auto* sess = st.sessionAs<stepengine::ZoomSession>();
  if (!sess)
    return false;
  const std::string in = StringUtil::trimCopy(line);
  using ZPh = stepengine::ZoomPhase;

  if (sess->phase == ZPh::WaitOptionOrWindowCorner) {
    if (st.selBoxWaitingSecond) {
      ray3d::Vec3 p2{};
      if (!in.empty() && ParseZoomPointToken(st, in, &p2)) {
        QueueZoomWindowRect(st, static_cast<double>(st.selBoxAnchorX), static_cast<double>(st.selBoxAnchorY),
                            p2.x, p2.y);
        stepengine::EndSession(st);
      } else {
        log.push_back("ZOOM WINDOW — click opposite corner (or type X,Y), or ESC to cancel.");
      }
      return true;
    }
    if (in.empty()) {
      RequestZoomExtents(st);
      stepengine::EndSession(st);
      return true;
    }
    std::istringstream iss(in);
    std::string tok;
    iss >> tok;
    std::string rest;
    std::getline(iss, rest);
    rest = StringUtil::trimCopy(rest);
    const std::string low = StringUtil::toLowerAsciiCopy(tok);

    if (low == "e" || low == "extents") {
      RequestZoomExtents(st);
      stepengine::EndSession(st);
      return true;
    }
    if (low == "a" || low == "all") {
      RequestZoomAll(st);
      stepengine::EndSession(st);
      return true;
    }
    if (low == "p" || low == "prev" || low == "previous") {
      ApplyZoomPrevious(st, log);
      stepengine::EndSession(st);
      return true;
    }
    if (low == "o" || low == "obj" || low == "object" || low == "objects") {
      if (CadViewIsSheet(st)) {
        log.push_back("ZOOM OBJECT — switch to Model space or activate a viewport to zoom to model objects.");
        stepengine::EndSession(st);
        return true;
      }
      if (!st.selection.empty() || !st.selectedSurveyPointIndices.empty()) {
        RequestZoomObject(st);
        stepengine::EndSession(st);
        return true;
      }
      sess->phase = ZPh::WaitObjectSelect;
      log.push_back("ZOOM OBJECT — select objects, then press Enter (or ESC to cancel).");
      return true;
    }
    if (low == "w" || low == "win" || low == "window") {
      sess->phase = ZPh::WaitWindowCorners;
      if (!rest.empty())
        return ProcessZoomCommandLine(st, rest, log);
      log.push_back(
          "ZOOM WINDOW — click two corners (or type X,Y; corners use cursor position, not object snap). ESC "
          "cancels.");
      return true;
    }
    if (low == "c" || low == "center") {
      sess->phase = ZPh::WaitCenterPoint;
      if (!rest.empty())
        return ProcessZoomCommandLine(st, rest, log);
      log.push_back("ZOOM CENTER — specify center point (click or type X,Y / X,Y,Z):");
      return true;
    }
    if (low == "s" || low == "scale") {
      sess->phase = ZPh::WaitScaleFactor;
      if (!rest.empty())
        return ProcessZoomCommandLine(st, rest, log);
      log.push_back("ZOOM SCALE — enter a scale factor (nX or nXP):");
      return true;
    }
    double factor = 0.0;
    bool isXp = false;
    bool hasSuffix = false;
    if (rest.empty() && ParseZoomScaleToken(tok, &factor, &isXp, &hasSuffix)) {
      ApplyZoomScale(st, factor, isXp, log);
      stepengine::EndSession(st);
      return true;
    }
    // Direct window corners: either two comma-points on one line (`0,0 100,100`) or first corner (`0,0`).
    std::string a;
    std::string b;
    if (TrySplitTwoTokens(in, &a, &b)) {
      ray3d::Vec3 p1{};
      ray3d::Vec3 p2{};
      if (ParseZoomPointToken(st, a, &p1, /*requireComma=*/true) &&
          ParseZoomPointToken(st, b, &p2, /*requireComma=*/true)) {
        QueueZoomWindowRect(st, p1.x, p1.y, p2.x, p2.y);
        stepengine::EndSession(st);
        return true;
      }
    }
    ray3d::Vec3 p1{};
    if (ParseZoomPointToken(st, in, &p1, /*requireComma=*/true)) {
      BeginSelectionBoxCorner(st, p1.x, p1.y, 0.0, 0.0);
      sess->phase = ZPh::WaitWindowCorners;
      log.push_back("ZOOM WINDOW — specify opposite corner (click or type X,Y):");
      return true;
    }
    log.push_back("ZOOM — unknown option '" + in +
                  "'. Enter [All/Center/Extents/Object/Previous/Scale/Window], a scale factor (nX), or pick a "
                  "window corner.");
    return true;
  }

  if (sess->phase == ZPh::WaitWindowCorners) {
    if (in.empty()) {
      log.push_back("ZOOM WINDOW — finish two clicks in the viewport, or ESC to cancel.");
      return true;
    }
    if (!st.selBoxWaitingSecond) {
      std::string a;
      std::string b;
      if (TrySplitTwoTokens(in, &a, &b)) {
        ray3d::Vec3 p1{};
        ray3d::Vec3 p2{};
        if (ParseZoomPointToken(st, a, &p1, /*requireComma=*/true) &&
            ParseZoomPointToken(st, b, &p2, /*requireComma=*/true)) {
          QueueZoomWindowRect(st, p1.x, p1.y, p2.x, p2.y);
          stepengine::EndSession(st);
          return true;
        }
      }
      ray3d::Vec3 p1{};
      if (ParseZoomPointToken(st, in, &p1)) {
        BeginSelectionBoxCorner(st, p1.x, p1.y, 0.0, 0.0);
        log.push_back("ZOOM WINDOW — specify opposite corner (click or type X,Y):");
        return true;
      }
      log.push_back("ZOOM WINDOW — click two corners (or type X,Y), or ESC to cancel.");
      return true;
    }
    ray3d::Vec3 p2{};
    if (ParseZoomPointToken(st, in, &p2)) {
      QueueZoomWindowRect(st, static_cast<double>(st.selBoxAnchorX), static_cast<double>(st.selBoxAnchorY),
                          p2.x, p2.y);
      stepengine::EndSession(st);
      return true;
    }
    log.push_back("ZOOM WINDOW — click opposite corner (or type X,Y), or ESC to cancel.");
    return true;
  }

  if (sess->phase == ZPh::WaitCenterPoint) {
    if (in.empty()) {
      log.push_back("ZOOM CENTER — specify a center point (click or type X,Y / X,Y,Z), or ESC to cancel.");
      return true;
    }
    std::string ptTok;
    std::string valTok;
    if (TrySplitTwoTokens(in, &ptTok, &valTok) && ptTok.find(',') != std::string::npos) {
      ray3d::Vec3 c{};
      double val = 0.0;
      bool isXp = false;
      bool hasSuffix = false;
      if (ParseZoomPointToken(st, ptTok, &c, /*requireComma=*/true) &&
          ParseZoomScaleToken(valTok, &val, &isXp, &hasSuffix)) {
        if (isXp) {
          log.push_back("ZOOM CENTER — enter a magnification (nX) or view height, not XP.");
          return true;
        }
        ApplyZoomCenter(st, c, val, /*isMagnification=*/hasSuffix, /*hasValue=*/true, log);
        stepengine::EndSession(st);
        return true;
      }
    }
    ray3d::Vec3 c{};
    if (!ParseZoomPointToken(st, in, &c)) {
      log.push_back("ZOOM CENTER — enter a valid center point (click or type X,Y / X,Y,Z).");
      return true;
    }
    sess->pendingCenterLocal = c;
    sess->phase = ZPh::WaitCenterScaleOrHeight;
    log.push_back("ZOOM CENTER — enter magnification (nX) or height (blank Enter keeps current zoom):");
    return true;
  }

  if (sess->phase == ZPh::WaitCenterScaleOrHeight) {
    if (in.empty()) {
      ApplyZoomCenter(st, sess->pendingCenterLocal, 1.0, /*isMagnification=*/true, /*hasValue=*/false, log);
      stepengine::EndSession(st);
      return true;
    }
    double val = 0.0;
    bool isXp = false;
    bool hasSuffix = false;
    if (!ParseZoomScaleToken(in, &val, &isXp, &hasSuffix) || isXp) {
      log.push_back(isXp
                        ? "ZOOM CENTER — enter a magnification (nX) or view height, not XP."
                        : "ZOOM CENTER — enter a positive magnification (e.g. 2X) or height (blank Enter keeps "
                          "current zoom).");
      return true;
    }
    ApplyZoomCenter(st, sess->pendingCenterLocal, val, /*isMagnification=*/hasSuffix, /*hasValue=*/true, log);
    stepengine::EndSession(st);
    return true;
  }

  if (sess->phase == ZPh::WaitScaleFactor) {
    if (in.empty()) {
      log.push_back("ZOOM SCALE — enter a positive scale factor (e.g. 2X, 0.5X, or 1/50XP), or ESC to cancel.");
      return true;
    }
    double val = 0.0;
    bool isXp = false;
    bool hasSuffix = false;
    if (!ParseZoomScaleToken(in, &val, &isXp, &hasSuffix)) {
      log.push_back("ZOOM SCALE — enter a positive scale factor (e.g. 2X, 0.5X, or 1/50XP).");
      return true;
    }
    ApplyZoomScale(st, val, isXp, log);
    stepengine::EndSession(st);
    return true;
  }

  if (sess->phase == ZPh::WaitObjectSelect) {
    if (in.empty()) {
      if (!st.selection.empty() || !st.selectedSurveyPointIndices.empty()) {
        RequestZoomObject(st);
      } else {
        log.push_back("ZOOM OBJECT — no objects selected.");
      }
      stepengine::EndSession(st);
      return true;
    }
    log.push_back("ZOOM OBJECT — select objects in the viewport, then press Enter (or ESC to cancel).");
    return true;
  }
  return false;
}

void StartZoomExtentsCommand(AppCommandState& st, std::vector<std::string>& log) {
  using K = AppCommandState::Kind;
  if (st.active != K::None) {
    log.push_back("ZOOM EXTENTS — finish or cancel the active command first.");
    return;
  }
  RequestZoomExtents(st);
}

void StartZoomWindowCommand(AppCommandState& st, std::vector<std::string>& log) {
  using K = AppCommandState::Kind;
  if (st.active != K::None && st.active != K::Zoom) {
    log.push_back("ZOOM WINDOW — finish or cancel the active command first.");
    return;
  }
  ClearPendingViewportZoom(st);
  stepengine::BeginSession(
      st, std::make_unique<stepengine::ZoomSession>(stepengine::ZoomPhase::WaitWindowCorners),
      /*recordAsLastCommand=*/false);
  log.push_back(
      "ZOOM WINDOW — click two corners (crossing window corners use cursor position, not object snap). ESC "
      "cancels.");
}

void StartPanCommand(AppCommandState& st, std::vector<std::string>& log) {
  using K = AppCommandState::Kind;
  // PAN coexists with any view state but is its own command; cancel an in-progress draw/edit first.
  if (st.active != K::None && st.active != K::Pan) {
    log.push_back("PAN — finish or cancel the active command first.");
    return;
  }
  stepengine::BeginSession(st, std::make_unique<stepengine::PanSession>(), /*recordAsLastCommand=*/true);
  log.push_back("PAN — drag with the left mouse button. Press Esc, Enter, or right-click to exit.");
}

void StartOrbitCommand(AppCommandState& st, std::vector<std::string>& log) {
  using K = AppCommandState::Kind;
  if (st.active != K::None && st.active != K::Orbit) {
    log.push_back("ORBIT — finish or cancel the active command first.");
    return;
  }
  // Paper space is 2D by definition (ADR-025 (g)) — a sheet has no orientation to tumble, and
  // letting it tilt would put the plot geometry somewhere the plot cannot follow.
  if (st.activeSpaceIndex != kModelSpaceIndex) {
    log.push_back("ORBIT — model space only; a paper sheet is 2D.");
    return;
  }
  stepengine::BeginSession(st, std::make_unique<stepengine::OrbitSession>(), /*recordAsLastCommand=*/true);
  log.push_back("ORBIT — drag with the left mouse button to tumble. Press Esc, Enter, or right-click to exit.");
}


void ProcessPendingViewportZoom(AppCommandState& st, double* panX, double* panY, float* zoom, int fbW, int fbH,
                                float viewportAspect, std::vector<std::string>& log) {
  // REQ-123 (GitHub #100): ZOOM through an ACTIVATED VIEWPORT frames the model into that
  // viewport's own rectangle, not onto the screen camera. Handled above the framebuffer guard
  // because the viewport's aspect is its rect on the sheet (`paperWIn / paperHIn`).
  if (InFloatingModelSpace(st) && !st.viewportZoomLocked &&
      (st.pendingZoomExtents || st.pendingZoomAll || st.pendingZoomObject || st.pendingZoomWindow)) {
    const bool doExtents = st.pendingZoomExtents;
    const bool doAll = st.pendingZoomAll;
    const bool doObject = st.pendingZoomObject;
    const bool doWindow = st.pendingZoomWindow;
    ClearPendingViewportZoom(st);
    const char* verb = doExtents ? "ZOOM EXTENTS" : doAll ? "ZOOM ALL" : doObject ? "ZOOM OBJECT" : "ZOOM WINDOW";
    Viewport* vp = ActiveFloatingViewportMutable(st);
    if (!vp) {
      log.push_back(std::string(verb) + " — no active viewport to frame into.");
      return;
    }
    if (vp->locked) {  // REQ-518.11: a locked viewport keeps its model centre and scale
      log.push_back(std::string(verb) + " — the viewport is locked; its view is unchanged.");
      return;
    }
    const bool use3dViewportFrame =
        !CadViewIsPlan(st) || std::fabs(st.viewportRollDeg) > 1e-4f || vp->camPerspective;
    double mnX = 0.;
    double mxX = 0.;
    double mnY = 0.;
    double mxY = 0.;
    ray3d::Vec3 bmn{};
    ray3d::Vec3 bmx{};
    bool frame3d = false;
    int skipped = 0;
    if (doExtents) {
      if (use3dViewportFrame) {
        if (!ComputeWorldExtents3dImpl(st, &bmn, &bmx, &skipped, 0.05, /*filterOutliers=*/true, vp)) {
          log.push_back("ZOOM EXTENTS — nothing to frame in this viewport.");
          return;
        }
        frame3d = true;
      } else if (!ComputeRobustWorldExtents(st, &mnX, &mxX, &mnY, &mxY, &skipped, vp)) {
        log.push_back("ZOOM EXTENTS — nothing to frame in this viewport.");
        return;
      }
    } else if (doAll) {
      if (use3dViewportFrame) {
        bool any = ComputeWorldExtents3dImpl(st, &bmn, &bmx, &skipped, 0.05, /*filterOutliers=*/false, vp);
        double limMnX = 0., limMxX = 0., limMnY = 0., limMxY = 0.;
        if (GetSourceLimitsLocal(st, &limMnX, &limMxX, &limMnY, &limMxY)) {
          if (any) {
            bmn.x = std::min(bmn.x, limMnX);
            bmx.x = std::max(bmx.x, limMxX);
            bmn.y = std::min(bmn.y, limMnY);
            bmx.y = std::max(bmx.y, limMxY);
          } else {
            bmn = {limMnX, limMnY, 0.0};
            bmx = {limMxX, limMxY, 0.0};
            any = true;
          }
        }
        if (!any) {
          log.push_back("ZOOM ALL — nothing to frame in this viewport.");
          return;
        }
        frame3d = true;
      } else {
        bool any = ComputeWorldExtents(st, &mnX, &mxX, &mnY, &mxY, vp);
        double limMnX = 0., limMxX = 0., limMnY = 0., limMxY = 0.;
        if (GetSourceLimitsLocal(st, &limMnX, &limMxX, &limMnY, &limMxY)) {
          if (any) {
            mnX = std::min(mnX, limMnX);
            mxX = std::max(mxX, limMxX);
            mnY = std::min(mnY, limMnY);
            mxY = std::max(mxY, limMxY);
          } else {
            mnX = limMnX;
            mxX = limMxX;
            mnY = limMnY;
            mxY = limMxY;
            any = true;
          }
        }
        if (!any) {
          log.push_back("ZOOM ALL — nothing to frame in this viewport.");
          return;
        }
      }
    } else if (doObject) {
      if (!ComputeSelectedExtents3d(st, vp, &bmn, &bmx)) {
        log.push_back("ZOOM OBJECT — no visible selected objects in this viewport.");
        return;
      }
      if (use3dViewportFrame) {
        frame3d = true;
      } else {
        mnX = bmn.x;
        mxX = bmx.x;
        mnY = bmn.y;
        mxY = bmx.y;
      }
    }
    const bool framed = doWindow  ? ApplyZoomWindowToFloatingViewport(st, *vp)
                        : frame3d ? ApplyFrameBox3dToFloatingViewport(st, *vp, bmn, bmx)
                                : ApplyFrameRectToFloatingViewport(st, *vp, mnX, mxX, mnY, mxY);
    if (!framed) {
      log.push_back(std::string(verb) + (doWindow ? " — those corners do not make a rectangle; view unchanged."
                                                  : " — the drawing extents are not a finite rectangle; view unchanged."));
      return;
    }
    if (doExtents) {
      char vbuf[256];
      const double spanX = frame3d ? (bmx.x - bmn.x) : (mxX - mnX);
      const double spanY = frame3d ? (bmx.y - bmn.y) : (mxY - mnY);
      std::snprintf(vbuf, sizeof(vbuf),
                    "Zoom extents applied in viewport — span %.6g x %.6g, scale %.6g model units/in, "
                    "centre %.6g, %.6g skipped=%d.",
                    spanX, spanY, static_cast<double>(vp->scaleModelPerPaperIn), vp->modelCenterX,
                    vp->modelCenterY, skipped);
      log.push_back(vbuf);
    } else if (doAll) {
      log.push_back("Zoom all applied in viewport.");
    } else if (doObject) {
      log.push_back("Zoom object applied in viewport.");
    } else {
      log.push_back("Zoom window applied in viewport.");
    }
    return;
  }

  if (fbW <= 0 || fbH <= 0)
    return;

  if (st.pendingZoomExtents || st.pendingZoomAll) {
    const bool isAll = st.pendingZoomAll && !st.pendingZoomExtents;
    const char* verb = isAll ? "ZOOM ALL" : "ZOOM EXTENTS";
    st.pendingZoomExtents = false;
    st.pendingZoomAll = false;
    double mnX = 0.;
    double mxX = 0.;
    double mnY = 0.;
    double mxY = 0.;
    int skipped = 0;

    const PaperLayout* sheet = nullptr;
    if (st.activeSpaceIndex >= 0 && static_cast<size_t>(st.activeSpaceIndex) < st.drawing.paperLayouts.size())
      sheet = &st.drawing.paperLayouts[static_cast<size_t>(st.activeSpaceIndex)];

    if (sheet) {
      mnX = 0.;
      mnY = 0.;
      mxX = static_cast<double>(sheet->sheetWidthIn());
      mxY = static_cast<double>(sheet->sheetHeightIn());
      if (!(mxX > mnX) || !(mxY > mnY)) {
        log.push_back(std::string(verb) + " — nothing to frame.");
        return;
      }
    } else if (!CadViewIsPlan(st) || std::fabs(st.viewportRollDeg) > 1e-4f) {
      ray3d::Vec3 bmn{};
      ray3d::Vec3 bmx{};
      bool any = ComputeWorldExtents3dImpl(st, &bmn, &bmx, &skipped, 0.05, /*filterOutliers=*/!isAll);
      if (isAll) {
        double limMnX = 0., limMxX = 0., limMnY = 0., limMxY = 0.;
        if (GetSourceLimitsLocal(st, &limMnX, &limMxX, &limMnY, &limMxY)) {
          if (any) {
            bmn.x = std::min(bmn.x, limMnX);
            bmx.x = std::max(bmx.x, limMxX);
            bmn.y = std::min(bmn.y, limMnY);
            bmx.y = std::max(bmx.y, limMxY);
          } else {
            bmn = {limMnX, limMnY, 0.0};
            bmx = {limMxX, limMxY, 0.0};
            any = true;
          }
        }
      }
      if (!any) {
        log.push_back(std::string(verb) + " — nothing to frame.");
        return;
      }
      if (!ApplyFrameBox3dToCamera(st, bmn, bmx, viewportAspect, panX, panY, zoom)) {
        log.push_back(std::string(verb) + " — the drawing extents are not a finite box; view unchanged.");
        return;
      }
      char buf3[256];
      std::snprintf(buf3, sizeof(buf3),
                    "%s applied (3D) — box %.6g x %.6g x %.6g, centre (%.6g, %.6g, %.6g) "
                    "zoom=%.6g skipped=%d.",
                    isAll ? "Zoom all" : "Zoom extents",
                    bmx.x - bmn.x, bmx.y - bmn.y, bmx.z - bmn.z, st.viewportPanX, st.viewportPanY,
                    st.viewportPanZ, static_cast<double>(st.viewportZoom), skipped);
      log.push_back(buf3);
      return;
    } else if (isAll) {
      bool any = ComputeWorldExtents(st, &mnX, &mxX, &mnY, &mxY);
      if (!any) {
        ray3d::Vec3 bmn{};
        ray3d::Vec3 bmx{};
        if (ComputeWorldExtents3dImpl(st, &bmn, &bmx, &skipped, 0.05, /*filterOutliers=*/false)) {
          mnX = bmn.x;
          mxX = bmx.x;
          mnY = bmn.y;
          mxY = bmx.y;
          any = true;
        }
      }
      double limMnX = 0., limMxX = 0., limMnY = 0., limMxY = 0.;
      if (GetSourceLimitsLocal(st, &limMnX, &limMxX, &limMnY, &limMxY)) {
        if (any) {
          mnX = std::min(mnX, limMnX);
          mxX = std::max(mxX, limMxX);
          mnY = std::min(mnY, limMnY);
          mxY = std::max(mxY, limMxY);
        } else {
          mnX = limMnX;
          mxX = limMxX;
          mnY = limMnY;
          mxY = limMxY;
          any = true;
        }
      }
      if (!any) {
        log.push_back("ZOOM ALL — nothing to frame.");
        return;
      }
    } else if (!ComputeRobustWorldExtents(st, &mnX, &mxX, &mnY, &mxY, &skipped)) {
      ray3d::Vec3 bmn{};
      ray3d::Vec3 bmx{};
      if (!ComputeWorldExtents3d(st, &bmn, &bmx, &skipped)) {
        log.push_back("ZOOM EXTENTS — nothing to frame.");
        return;
      }
      mnX = bmn.x;
      mxX = bmx.x;
      mnY = bmn.y;
      mxY = bmx.y;
    }

    if (!ApplyFrameRect2dToCamera(st, mnX, mxX, mnY, mxY, viewportAspect, panX, panY, zoom)) {
      log.push_back(std::string(verb) + " — the drawing extents are not a finite rectangle; view unchanged.");
      return;
    }
    char buf[256];
    const double spanX = mxX - mnX;
    const double spanY = mxY - mnY;
    std::snprintf(buf, sizeof(buf),
                  "%s applied — span %.6g x %.6g (local %.6g..%.6g, %.6g..%.6g) zoom=%.6g skipped=%d.",
                  isAll ? "Zoom all" : "Zoom extents",
                  spanX, spanY, mnX, mxX, mnY, mxY, static_cast<double>(st.viewportZoom), skipped);
    log.push_back(buf);
    return;
  }

  if (st.pendingZoomObject) {
    st.pendingZoomObject = false;
    if (CadViewIsSheet(st)) {
      log.push_back("ZOOM OBJECT — switch to Model space or activate a viewport to zoom to model objects.");
      return;
    }
    ray3d::Vec3 bmn{};
    ray3d::Vec3 bmx{};
    if (!ComputeSelectedExtents3d(st, nullptr, &bmn, &bmx)) {
      log.push_back("ZOOM OBJECT — no visible selected objects.");
      return;
    }
    if (!CadViewIsPlan(st) || std::fabs(st.viewportRollDeg) > 1e-4f) {
      if (!ApplyFrameBox3dToCamera(st, bmn, bmx, viewportAspect, panX, panY, zoom)) {
        log.push_back("ZOOM OBJECT — selected bounds are not finite; view unchanged.");
        return;
      }
    } else if (!ApplyFrameRect2dToCamera(st, bmn.x, bmx.x, bmn.y, bmx.y, viewportAspect, panX, panY, zoom)) {
      log.push_back("ZOOM OBJECT — selected bounds are not finite; view unchanged.");
      return;
    }
    log.push_back("Zoom object applied.");
    return;
  }

  if (st.pendingZoomWindow) {
    st.pendingZoomWindow = false;
    if (!ApplyZoomWindowToCamera(st, viewportAspect, panX, panY, zoom)) {
      log.push_back("ZOOM WINDOW — those corners do not make a rectangle; view unchanged.");
      return;
    }
    log.push_back("Zoom window applied.");
  }
}
