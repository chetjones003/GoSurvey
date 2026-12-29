// CadCommands_Align.cpp — ALIGN (2D Helmert / similarity transform), split out
// of CadCommands.cpp (TASK-150 Phase 2, GitHub issue #142).
//
// Same TU conventions as CadCommands.cpp: the ALIGN entry points
// (StartAlignCommand / RecalcAlignResult / ApplyAlignCommand / ExecuteAlignCommand /
// AlignCommandFooterHint) are declared in CadCommands.hpp and dispatched from
// there; the Helmert solver and the geometry-walk helper are file-local statics.

#include "CadCommands.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Document/CadDimGeom.hpp>
#include "CadDimStroke.hpp"
#include "modify/CadModifyInternal.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

// ---------------------------------------------------------------------------
// ALIGN — 2D Helmert (similarity) transformation
// ---------------------------------------------------------------------------

// The least-squares fit X' = a*x - b*y + tx, Y' = b*x + a*y + ty. Worked about the two sets' centroids: squares of
// whole state-plane coordinates would use up the digits the fit needs (issue #1908).
// Returns false if the sources coincide.
static bool SolveHelmert(const std::vector<AppCommandState::AlignControlPt>& pts, double* outA, double* outB,
                         double* outTx, double* outTy) {
  const double n = static_cast<double>(pts.size());
  double cx = 0.0, cy = 0.0, cX = 0.0, cY = 0.0;
  for (const auto& p : pts) {
    cx += p.srcX / n;
    cy += p.srcY / n;
    cX += p.dstX / n;
    cY += p.dstY / n;
  }
  double spread = 0.0, dot = 0.0, cross = 0.0;
  for (const auto& p : pts) {
    const double x = p.srcX - cx, y = p.srcY - cy, X = p.dstX - cX, Y = p.dstY - cY;
    spread += x * x + y * y;
    dot += x * X + y * Y;
    cross += x * Y - y * X;
  }
  if (!(spread > 1e-12))
    return false;
  *outA = dot / spread;
  *outB = cross / spread;
  if (std::hypot(*outA, *outB) < 1e-12)  // the destinations coincide: a zero scale would crush the drawing
    return false;
  *outTx = cX - (*outA * cx - *outB * cy);
  *outTy = cY - (*outB * cx + *outA * cy);
  return true;
}

// How far the fit turns the drawing, clockwise, 0 to 360.
static double ClockwiseTurnDeg(double a, double b) {
  const double deg = -std::atan2(b, a) * (180.0 / 3.14159265358979323846);
  return deg < 0.0 ? deg + 360.0 : deg + 0.0;
}

// Applies X' = a*x - b*y + tx, Y' = b*x + a*y + ty to a 2D point.
template <class T>
static inline void HelmertPt(double a, double b, double tx, double ty, T* x, T* y) {
  const double ox = *x, oy = *y;
  *x = static_cast<T>(a * ox - b * oy + tx);
  *y = static_cast<T>(b * ox + a * oy + ty);
}

static void ApplyHelmertToAllGeometry(AppCommandState& st, double a, double b, double tx, double ty,
                                       const std::vector<SelectedEntity>* selEnts = nullptr,
                                       const std::vector<int>* selSurvey = nullptr) {
  const double sc  = std::sqrt(a * a + b * b);
  const double rad = std::atan2(b, a);
  const bool selective = selEnts != nullptr;
  std::unordered_set<int> sLines, sCircles, sArcs, sEllipses, sPolylines, sAnns, sTables;
  if (selective) {
    for (const auto& se : *selEnts) {
      switch (se.type) {
      case SelectedEntity::Type::LineSeg:    sLines.insert(se.index);    break;
      case SelectedEntity::Type::Circle:     sCircles.insert(se.index);  break;
      case SelectedEntity::Type::Arc:        sArcs.insert(se.index);     break;
      case SelectedEntity::Type::Ellipse:    sEllipses.insert(se.index); break;
      case SelectedEntity::Type::Polyline:   sPolylines.insert(se.index);break;
      case SelectedEntity::Type::Annotation: sAnns.insert(se.index);     break;
      case SelectedEntity::Type::Table:      sTables.insert(se.index);   break;
      default: break;
      }
    }
  }

  // Lines
  for (size_t li = 0; li < st.drawing.lineCount(); ++li) {
    if (selective && !sLines.count(static_cast<int>(li))) continue;
    CadLineRecord ln = st.drawing.line(li);
    HelmertPt(a, b, tx, ty, &ln.x0, &ln.y0);
    HelmertPt(a, b, tx, ty, &ln.x1, &ln.y1);
    st.drawing.setLine(li, ln);
  }

  // Circles
  for (size_t ci = 0; ci < st.drawing.circleCount(); ++ci) {
    if (selective && !sCircles.count(static_cast<int>(ci))) continue;
    CadCircleRecord cr = st.drawing.circle(ci);
    HelmertPt(a, b, tx, ty, &cr.cx, &cr.cy);
    cr.r *= sc;
    st.drawing.setCircle(ci, cr);
    double anx = 0.0, any = 0.0, anz = 1.0;   // REQ-312: the plane turns with the circle
    CircleNormalAt(st.drawing.userCircleNormals, ci, &anx, &any, &anz);
    RotateNormalAboutZ(rad, &anx, &any);
    if (ci * 3 + 2 < st.drawing.userCircleNormals.size()) {
      st.drawing.userCircleNormals[ci * 3 + 0] = anx;
      st.drawing.userCircleNormals[ci * 3 + 1] = any;
      st.drawing.userCircleNormals[ci * 3 + 2] = anz;
    }
  }

  // Arcs
  for (size_t ai = 0; ai < st.drawing.userArcs.size(); ++ai) {
    if (selective && !sArcs.count(static_cast<int>(ai))) continue;
    auto& arc = st.drawing.userArcs[ai];
    // The start point, taken through the arc's OWN plane before anything moves (REQ-312).
    // `HelmertPt` applies the same rotation + uniform scale + translation the centre gets, so a
    // tilted arc is re-anchored to where its start actually lands rather than trusting `+= rad`,
    // which is only exact while the arc is flat (see the ROTATE / MIRROR paths).
    ray3d::Vec3 sp = CurveWorldPointOnArc(arc, static_cast<double>(arc.startRad));
    double spx = sp.x, spy = sp.y;
    HelmertPt(a, b, tx, ty, &spx, &spy);   // Helmert is planar; the start point's Z is unchanged
    sp.x = static_cast<double>(spx);
    sp.y = static_cast<double>(spy);
    HelmertPt(a, b, tx, ty, &arc.cx, &arc.cy);
    arc.r        *= sc;
    arc.startRad += rad;
    RotateNormalAboutZ(rad, &arc.nx, &arc.ny);   // REQ-312: so does the arc plane
    CadReanchorArcStart(&arc, sp);   // REQ-312: a no-op on a flat arc, where += rad is exact
  }

  // Ellipses
  for (size_t ei = 0; ei < st.drawing.userEllipses.size(); ++ei) {
    if (selective && !sEllipses.count(static_cast<int>(ei))) continue;
    auto& el = st.drawing.userEllipses[ei];
    double mx = el.cx + el.majVx, my = el.cy + el.majVy;
    HelmertPt(a, b, tx, ty, &el.cx, &el.cy);
    HelmertPt(a, b, tx, ty, &mx, &my);
    el.majVx = mx - el.cx;
    el.majVy = my - el.cy;
  }

  // Polylines
  if (!selective) {
    for (size_t vi = 0; vi < st.drawing.vertexCount(); ++vi) {
      CadPolyVertex pv = st.drawing.vertex(vi);
      HelmertPt(a, b, tx, ty, &pv.x, &pv.y);
      st.drawing.setVertex(vi, pv);
    }
  } else {
    for (size_t pi = 0; pi + 1 < st.drawing.userPolylineOffsets.size(); ++pi) {
      if (!sPolylines.count(static_cast<int>(pi))) continue;
      const int vStart = st.drawing.userPolylineOffsets[pi];
      const int vEnd   = st.drawing.userPolylineOffsets[pi + 1];
      for (int vi = vStart; vi < vEnd; ++vi) {
        size_t base = static_cast<size_t>(vi);
        if (base < st.drawing.vertexCount())
          HelmertPt(a, b, tx, ty, &st.drawing.vertexComponent(base, CadVertexComponent::X), &st.drawing.vertexComponent(base, CadVertexComponent::Y));
      }
    }
  }

  // Annotations — skip survey-linked MTEXT; repositioned after survey pts below.
  for (size_t ani = 0; ani < st.drawing.cadAnnotations.size(); ++ani) {
    auto& ann = st.drawing.cadAnnotations[ani];
    if (ann.surveyPointLabelForId >= 0)
      continue;
    if (selective && !sAnns.count(static_cast<int>(ani))) continue;
    if (CadAnnotationTilted(ann)) {
      // Plane coordinates (issue #1700): the fit is a plan similarity, applied through the text's plane.
      // Its scale is uniform, so it would move the plane's elevation too; the fit is in plan, as for
      // everything else, so the insertion keeps its world Z.
      const double z0 = CadAnnotationPlaneToLocal(ann, ann.insX, ann.insY).z;
      (void)GoSurvey::Document::TransformAnnotation(
          st.drawing, ani, GoSurvey::Document::entityops_detail::PlanarSimilarity(a, -b, b, a, tx, ty));
      CadAnnotation& moved = st.drawing.cadAnnotations[ani];
      const double dz = z0 - CadAnnotationPlaneToLocal(moved, moved.insX, moved.insY).z;
      double px = 0.0, py = 0.0, pz = 0.0;
      CadAnnotationPlaneDelta(moved, 0.0, 0.0, dz, &px, &py, &pz);
      CadAnnotationShiftInPlane(moved, px, py, pz);  // a dimension's points move with its label
      continue;
    }
    HelmertPt(a, b, tx, ty, &ann.insX, &ann.insY);
    switch (ann.kind) {
    case CadAnnotation::Kind::Text:
      ann.rotationRad += rad;
      break;
    case CadAnnotation::Kind::Mtext:
      // Issue #1667: the frame turns and scales with the fit; the insertion is re-read from the box.
      CadMtextTransform(ann, [&](double* x, double* y) { HelmertPt(a, b, tx, ty, x, y); }, rad, sc);
      ann.plottedHeightInches = std::max(ann.plottedHeightInches * sc, 1e-6);
      break;
    case CadAnnotation::Kind::Table:
      HelmertPt(a, b, tx, ty, &ann.boxMinX, &ann.boxMinY);
      HelmertPt(a, b, tx, ty, &ann.boxMaxX, &ann.boxMaxY);
      if (ann.boxMinX > ann.boxMaxX) std::swap(ann.boxMinX, ann.boxMaxX);
      if (ann.boxMinY > ann.boxMaxY) std::swap(ann.boxMinY, ann.boxMaxY);
      ann.insX = ann.boxMinX;
      ann.insY = ann.boxMaxY;
      ann.plottedHeightInches = std::max(ann.plottedHeightInches * sc, 1e-6);
      break;
    case CadAnnotation::Kind::DimAligned:
    case CadAnnotation::Kind::DimLinear: {
      HelmertPt(a, b, tx, ty, &ann.dimExt1X, &ann.dimExt1Y);
      HelmertPt(a, b, tx, ty, &ann.dimExt2X, &ann.dimExt2Y);
      ann.dimSignedOffset *= sc;
      if (ann.kind == CadAnnotation::Kind::DimLinear)  // its dimension line turns with the drawing
        ann.dimLinearRotationRad = CadDimLinearNormalizedAngle(ann.dimLinearRotationRad + std::atan2(b, a));
      double sx1 = 0.0, sy1 = 0.0, sx2 = 0.0, sy2 = 0.0, ttx = 0.0, tty = 0.0, nx = 0.0, ny = 0.0, ml = 0.0;
      if (CadDimAnyGeometry(ann, &sx1, &sy1, &sx2, &sy2, &ttx, &tty, &nx, &ny, &ml))
        ann.rotationRad = CadDimReadableTextRotation(std::atan2(tty, ttx));
      ann.plottedHeightInches = std::max(ann.plottedHeightInches * sc, 1e-6);
      CadDimRefreshMeasurementText(&ann, CadDimensionStyleForAnnotation(st, ann), CadAngleDisplaySettings(st));
      break;
    }
    case CadAnnotation::Kind::DimAngular:
      HelmertPt(a, b, tx, ty, &ann.dimAngVertexX, &ann.dimAngVertexY);
      HelmertPt(a, b, tx, ty, &ann.dimExt1X, &ann.dimExt1Y);
      HelmertPt(a, b, tx, ty, &ann.dimExt2X, &ann.dimExt2Y);
      ann.dimSignedOffset *= sc;
      ann.plottedHeightInches = std::max(ann.plottedHeightInches * sc, 1e-6);
      CadDimAngularSyncTextPlacement(&ann, st.drawing.modelUnitsPerPlottedInch);
      CadDimRefreshMeasurementText(&ann, CadDimensionStyleForAnnotation(st, ann), CadAngleDisplaySettings(st));
      break;
    }
  }

  for (size_t ti = 0; ti < st.drawing.cadTables.size(); ++ti) {
    if (selective && !sTables.count(static_cast<int>(ti)))
      continue;
    CadTable& t = st.drawing.cadTables[ti];
    if (CadTableTilted(t)) {
      // Plane coordinates (issue #1700): the fit is a plan similarity, applied through its plane, and
      // its insertion keeps its world Z (the fit is in plan; its uniform scale would move the plane).
      const double z0 = CadTablePlaneToLocal(t, t.insX, t.insY).z;
      (void)GoSurvey::Document::TransformTable(
          st.drawing, ti, GoSurvey::Document::entityops_detail::PlanarSimilarity(a, -b, b, a, tx, ty));
      CadTable& moved = st.drawing.cadTables[ti];
      CadTableTranslate(&moved, 0.0, 0.0, z0 - CadTablePlaneToLocal(moved, moved.insX, moved.insY).z);
      continue;
    }
    HelmertPt(a, b, tx, ty, &t.insX, &t.insY);
    t.rotationRad += rad;
    t.width = std::max(t.width * sc, 1.0e-3);
    t.height = std::max(t.height * sc, 1.0e-3);
    t.plottedHeightInches = std::max(t.plottedHeightInches * sc, 1e-6);
  }

  // Survey points
  const bool hasSelSurvey = selSurvey != nullptr;
  std::unordered_set<int> surveySet;
  if (hasSelSurvey)
    for (int idx : *selSurvey) surveySet.insert(idx);
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    if (hasSelSurvey && !surveySet.count(static_cast<int>(i))) continue;
    HelmertPt(a, b, tx, ty, &st.drawing.surveyPoints[i].easting, &st.drawing.surveyPoints[i].northing);
  }
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    if (hasSelSurvey && !surveySet.count(static_cast<int>(i))) continue;
    RepositionSurveyLabelMtextForPoint(st, i);
  }

  BumpCadGpuCache(st);
}

/// The elevation \p e stands on, or 0 for a kind whose elevations are put back or that has none.
static double AlignBaseElevation(const AppCommandState& st, const SelectedEntity& e) {
  using T = SelectedEntity::Type;
  if (e.type == T::PointCloud) {
    const auto i = static_cast<size_t>(e.index);
    if (e.index < 0 || i >= st.drawing.cadPointClouds.size() || !st.drawing.cadPointClouds[i]) return 0.0;
    const std::vector<double>& points = st.drawing.cadPointClouds[i]->pointsXyz;
    double low = points.size() < 3 ? 0.0 : points[2];
    for (size_t p = 5; p < points.size(); p += 3) low = std::min(low, points[p]);
    return low;
  }
  const std::optional<EntityKind> kind = EntityKindForSelection(e.type);
  if (!kind || *kind == EntityKind::BlockRef) return 0.0;
  const auto bounds = GoSurvey::Document::EntityBounds(st.drawing, {*kind, e.index}, {});
  return bounds.valid ? bounds.min.z : 0.0;
}

// Everything the walk above does not know (blocks, hatches, feature lines, underlays, solids...) goes through the
// transform MOVE and ROTATE use. The fit is in plan, so elevations stay: every feature line vertex and block keeps its
// own, and a solid, scan or mesh, which can only be sized evenly, keeps the elevation it stands on.
static void ApplyHelmertToOtherObjects(AppCommandState& st, double a, double b, double tx, double ty,
                                       const std::vector<SelectedEntity>* selEnts, bool surveyMoved,
                                       std::vector<std::string>& log) {
  using T = SelectedEntity::Type;
  const auto walked = [](T t) {
    return t == T::LineSeg || t == T::Circle || t == T::Arc || t == T::Ellipse || t == T::Polyline ||
           t == T::Annotation || t == T::Table;
  };
  std::map<double, std::vector<SelectedEntity>> byBase;
  const double size = std::hypot(a, b);
  const auto add = [&](const SelectedEntity& e) {
    // Field to Finish draws its objects again from the points that moved.
    if (walked(e.type) || (surveyMoved && CadEntityFieldToFinishLocked(st, e))) return;
    byBase[size == 1.0 ? 0.0 : AlignBaseElevation(st, e)].push_back(e);
  };
  if (selEnts) {
    for (const SelectedEntity& e : *selEnts) add(e);
  } else {
    for (const EntityKind kind : GoSurvey::Document::kAllEntityKinds) {
      const int n = static_cast<int>(kind == EntityKind::PointCloud
                                         ? st.drawing.cadPointClouds.size()
                                         : GoSurvey::Document::EntityCountForKind(st.drawing, kind));
      for (int i = 0; i < n; ++i) add({SelectionTypeForEntityKind(kind), i});
    }
    for (int i = 0; i < static_cast<int>(st.drawing.pdfAttachments.size()); ++i) add({T::PdfUnderlay, i});
    for (int i = 0; i < static_cast<int>(st.drawing.alignments.size()); ++i) add({T::Alignment, i});
  }
  const std::vector<double> lineVerts = st.drawing.featureLineVerts;
  std::vector<double> blockZ;
  for (const CadBlockRef& ref : st.drawing.cadBlockRefs) blockZ.push_back(ref.xf.z);
  std::vector<int> survey;
  st.selectedSurveyPointIndices.swap(survey);
  for (auto& [base, group] : byBase) {
    using Xf = GoSurvey::Document::SimilarityTransform;
    st.selection.swap(group);
    TransformSelection(st,
                       Xf::Compose(Xf::Translation({0.0, 0.0, base * (1.0 - size)}),
                                   GoSurvey::Document::entityops_detail::PlanarSimilarity(a, -b, b, a, tx, ty)),
                       GoSurvey::Document::EntityOp::RotatePlan, "ALIGN", false, log);
    st.selection.swap(group);
  }
  st.selectedSurveyPointIndices.swap(survey);
  for (size_t i = 2; i < lineVerts.size(); i += 3) st.drawing.featureLineVerts[i] = lineVerts[i];
  for (size_t i = 0; i < blockZ.size(); ++i) st.drawing.cadBlockRefs[i].xf.z = blockZ[i];
}

// The shift between typed coordinates; \p tx, \p ty act on coordinates stored relative to the drawing's origin.
static void WorldTranslation(const AppCommandState& st, double a, double b, double tx, double ty, double* outX,
                             double* outY) {
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  *outX = tx + ox - (a * ox - b * oy);
  *outY = ty + oy - (b * ox + a * oy);
}

void StartAlignCommand(AppCommandState& st, std::vector<std::string>& log) {
  CancelActiveCommand(st, log);
  st.alignControlPts.clear();
  st.alignSelectionSnapshot.clear();
  st.alignSurveySnapshot.clear();

  const bool hasExisting = !st.selection.empty() || !st.selectedSurveyPointIndices.empty();
  if (hasExisting) {
    st.alignSelectionSnapshot = st.selection;
    st.alignSurveySnapshot    = st.selectedSurveyPointIndices;
    st.alignHasSelection      = true;
    stepengine::BeginSession(st, std::make_unique<stepengine::AlignSession>(stepengine::AlignPhase::PickSrc), false);
    log.push_back("ALIGN — " + std::to_string(st.alignSelectionSnapshot.size()) + " CAD, " +
                  std::to_string(st.alignSurveySnapshot.size()) +
                  " survey point(s) selected. Pick SOURCE survey point 1 in drawing, then its real-world destination. "
                  "≥ 2 pairs → Enter to solve. ESC cancels.");
  } else {
    st.alignHasSelection = false;
    stepengine::BeginSession(st, std::make_unique<stepengine::AlignSession>(stepengine::AlignPhase::PickSelection), false);
    log.push_back(kSelectObjectsPrompt);
  }
}

void RecalcAlignResult(AppCommandState& st) {
  auto& res = st.alignLastResult;
  res = AppCommandState::HelmertResult{};
  const size_t n = st.alignControlPts.size();
  if (n == 0)
    return;
  res.nPairs = static_cast<int>(n);
  if (n == 1) {
    res.a = 1.0; res.b = 0.0;
    res.tx = st.alignControlPts[0].dstX - st.alignControlPts[0].srcX;
    res.ty = st.alignControlPts[0].dstY - st.alignControlPts[0].srcY;
    res.valid = true;
    res.scale = 1.0;
    res.rotationCwNorthDeg = 0.0;
  } else {
    if (!SolveHelmert(st.alignControlPts, &res.a, &res.b, &res.tx, &res.ty))
      return;
    res.valid = true;
    res.scale = std::sqrt(res.a * res.a + res.b * res.b);
    res.rotationCwNorthDeg = ClockwiseTurnDeg(res.a, res.b);
  }
  WorldTranslation(st, res.a, res.b, res.tx, res.ty, &res.worldTx, &res.worldTy);
  double sumSqRes = 0.0;
  for (const auto& cp : st.alignControlPts) {
    const double predX = res.a * cp.srcX - res.b * cp.srcY + res.tx;
    const double predY = res.b * cp.srcX + res.a * cp.srcY + res.ty;
    const double rx = predX - cp.dstX;
    const double ry = predY - cp.dstY;
    const double r  = std::sqrt(rx * rx + ry * ry);
    res.pairResiduals.push_back(r);
    sumSqRes += r * r;
  }
  res.rms = std::sqrt(sumSqRes / static_cast<double>(n));
}

void ApplyAlignCommand(AppCommandState& st, std::vector<std::string>& log, bool applyScale) {
  const auto& res = st.alignLastResult;
  if (!res.valid) {
    log.push_back("ALIGN — no valid solution to apply.");
    return;
  }
  PushUndoSnapshot(st, "Align");

  // Compute actual transform parameters — optionally strip scale.
  double a = res.a, b = res.b, tx = res.tx, ty = res.ty;
  if (!applyScale) {
    const double theta = std::atan2(res.b, res.a);
    a = std::cos(theta);
    b = std::sin(theta);
    // Re-derive translation so centroid of sources maps to centroid of destinations.
    const int n = static_cast<int>(st.alignControlPts.size());
    double csx = 0.0, csy = 0.0, cdx = 0.0, cdy = 0.0;
    for (const auto& cp : st.alignControlPts) { csx += cp.srcX; csy += cp.srcY; cdx += cp.dstX; cdy += cp.dstY; }
    const double inv = 1.0 / static_cast<double>(n);
    csx *= inv; csy *= inv; cdx *= inv; cdy *= inv;
    tx = cdx - (a * csx - b * csy);
    ty = cdy - (b * csx + a * csy);
  }
  const double appliedRotDeg = ClockwiseTurnDeg(a, b);

  // Identify source and destination survey points BEFORE the transform.
  constexpr double kMatchTol = 0.01;
  const int nPairs = static_cast<int>(st.alignControlPts.size());
  std::vector<int> srcIdx(static_cast<size_t>(nPairs), -1);
  std::vector<int> dstIdx(static_cast<size_t>(nPairs), -1);
  for (int i = 0; i < nPairs; ++i) {
    const auto& cp = st.alignControlPts[static_cast<size_t>(i)];
    double bestSrc = kMatchTol * kMatchTol, bestDst = kMatchTol * kMatchTol;
    for (int j = 0; j < static_cast<int>(st.drawing.surveyPoints.size()); ++j) {
      const double ex = st.drawing.surveyPoints[static_cast<size_t>(j)].easting;
      const double ny = st.drawing.surveyPoints[static_cast<size_t>(j)].northing;
      const double dSrc = (ex - cp.srcX) * (ex - cp.srcX) + (ny - cp.srcY) * (ny - cp.srcY);
      const double dDst = (ex - cp.dstX) * (ex - cp.dstX) + (ny - cp.dstY) * (ny - cp.dstY);
      if (dSrc < bestSrc) { bestSrc = dSrc; srcIdx[static_cast<size_t>(i)] = j; }
      if (dDst < bestDst) { bestDst = dDst; dstIdx[static_cast<size_t>(i)] = j; }
    }
  }

  // Apply Helmert — only to selected entities when a selection snapshot exists.
  if (st.alignHasSelection)
    ApplyHelmertToAllGeometry(st, a, b, tx, ty, &st.alignSelectionSnapshot, &st.alignSurveySnapshot);
  else
    ApplyHelmertToAllGeometry(st, a, b, tx, ty);
  const bool surveyMoved = !st.alignHasSelection || !st.alignSurveySnapshot.empty();
  ApplyHelmertToOtherObjects(st, a, b, tx, ty, st.alignHasSelection ? &st.alignSelectionSnapshot : nullptr, surveyMoved, log);

  // Post-transform: restore destination survey points and tag ADJ/CON.
  // Restrict scan to the survey snapshot (only those actually moved).
  std::set<int> taggedCon, taggedAdj;
  for (int i = 0; i < nPairs; ++i) {
    const int idx = dstIdx[static_cast<size_t>(i)];
    if (idx < 0 || taggedCon.count(idx)) continue;
    taggedCon.insert(idx);
    auto& p = st.drawing.surveyPoints[static_cast<size_t>(idx)];
    p.easting  = st.alignControlPts[static_cast<size_t>(i)].dstX;
    p.northing = st.alignControlPts[static_cast<size_t>(i)].dstY;
    if (p.description.find("CON") == std::string::npos)
      p.description += (p.description.empty() ? "CON" : " CON");
    EnsureSurveyPointLabelMtext(st, static_cast<size_t>(idx), nullptr);
  }
  // Source (ADJ): already at correct transformed position, just append ADJ.
  for (int i = 0; i < nPairs; ++i) {
    const int idx = srcIdx[static_cast<size_t>(i)];
    if (idx < 0 || taggedCon.count(idx) || taggedAdj.count(idx)) continue;
    taggedAdj.insert(idx);
    auto& p = st.drawing.surveyPoints[static_cast<size_t>(idx)];
    if (p.description.find("ADJ") == std::string::npos)
      p.description += (p.description.empty() ? "ADJ" : " ADJ");
    EnsureSurveyPointLabelMtext(st, static_cast<size_t>(idx), nullptr);
  }
  if (surveyMoved) RebuildFieldToFinish(st, nullptr);
  BumpCadGpuCache(st);

  // Build report, in the coordinates the user types.
  double worldTx = 0.0, worldTy = 0.0;
  WorldTranslation(st, a, b, tx, ty, &worldTx, &worldTy);
  const double originX = st.drawing.worldDocumentOriginX, originY = st.drawing.worldDocumentOriginY;
  const int n = res.nPairs;
  char buf[256];
  std::string report;
  report += "HELMERT TRANSFORMATION REPORT\n";
  report += "==============================\n";
  std::snprintf(buf, sizeof(buf), "Control pairs:  %d\n", n);                                                        report += buf;
  PrintRounded(buf, sizeof(buf), "Scale (solved): %.8f%s\n", static_cast<double>(res.scale),
                applyScale ? "" : "  [not applied — rotation+translation only]");                                    report += buf;
  report += "Rotation:       " + CadFormatBearingCwNorthDegMinSec(appliedRotDeg) + "\n";
  PrintRounded(buf, sizeof(buf), "Translation X:  %.6f\n", worldTx);                               report += buf;
  PrintRounded(buf, sizeof(buf), "Translation Y:  %.6f\n", worldTy);                               report += buf;
  PrintRounded(buf, sizeof(buf), "Point error:    %.6f  (avg. distance each src maps from its dst)\n\n",
                static_cast<double>(res.rms));                                                                       report += buf;
  report += "  Pair   Src Easting      Src Northing     Dst Easting      Dst Northing     Point Error\n";
  report += "  ----   -----------      ------------     -----------      ------------     -----------\n";
  for (int i = 0; i < n && i < static_cast<int>(st.alignControlPts.size()); ++i) {
    const auto& cp    = st.alignControlPts[static_cast<size_t>(i)];
    const double resid = i < static_cast<int>(res.pairResiduals.size()) ? res.pairResiduals[static_cast<size_t>(i)] : 0.0;
    PrintRounded(buf, sizeof(buf), "  %4d   %14.4f   %14.4f   %14.4f   %14.4f   %.6f\n",
                  i + 1, cp.srcX + originX, cp.srcY + originY,
                         cp.dstX + originX, cp.dstY + originY,
                         static_cast<double>(resid));
    report += buf;
  }

  char tabName[64];
  std::snprintf(tabName, sizeof(tabName), "ALIGN (%d pair%s, %s)", n, n == 1 ? "" : "s",
                applyScale ? "full" : "rot+trans");
  st.surveyReportTabs.emplace_back(std::string(tabName), std::move(report));
  st.surveyReportSelectLatestPending = true;

  st.alignControlPts.clear();
  st.showAlignResultsWindow = false;
  log.push_back(std::string("ALIGN applied (") + (applyScale ? "scale+rot+trans" : "rot+trans only") +
                ") — report in the Reports tab.");
}

void ExecuteAlignCommand(AppCommandState& st, std::vector<std::string>& log) {
  if (st.alignControlPts.empty()) {
    log.push_back("ALIGN — need at least 1 control point pair.");
    return;
  }
  RecalcAlignResult(st);
  if (!st.alignLastResult.valid) {
    log.push_back("ALIGN — control points are degenerate (coincident or collinear); cannot solve.");
    return;
  }
  st.showAlignResultsWindow = true;
  stepengine::EndSession(st);
  log.push_back("ALIGN — solution ready. Review pairs in the results window, then click Apply.");
}
