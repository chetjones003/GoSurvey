#include "CadCoordinateFrame.hpp"

#include "CadCommands.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include <GoSurvey/Document/EntityKindOps.hpp>

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <cstdio>

std::shared_ptr<const std::vector<double>> ShiftedInPlan(const std::shared_ptr<const std::vector<double>>& xyz, double dx,
                                                         double dy) {
  if (!xyz)
    return nullptr;
  auto moved = std::make_shared<std::vector<double>>(*xyz);
  for (size_t i = 0; i + 2 < moved->size(); i += 3) {
    (*moved)[i] += dx;
    (*moved)[i + 1] += dy;
  }
  return moved;
}

namespace CadCoord {

void LocalFromWorld(const AppCommandState& st, double wx, double wy, double* lx, double* ly) {
  if (!lx || !ly)
    return;
  *lx = wx - st.drawing.worldDocumentOriginX;
  *ly = wy - st.drawing.worldDocumentOriginY;
}

void WorldFromLocal(const AppCommandState& st, double lx, double ly, double* wx, double* wy) {
  if (!wx || !wy)
    return;
  *wx = lx + st.drawing.worldDocumentOriginX;
  *wy = ly + st.drawing.worldDocumentOriginY;
}

void ShiftAllStorageBy(AppCommandState& st, double dx, double dy) {
  // A surface made from a scan knows the scan by where it is, among other things. Both move, so one that was up to date
  // still is: it is told so at the end.
  std::vector<CadSurfaceScan*> upToDate;
  const auto note = [&](CadSurfaceScan& scan) {
    if (scan.linked() && SurfaceScanFingerprint(st, scan) == scan.readFrom)
      upToDate.push_back(&scan);
  };
  for (CadSurface& surface : st.drawing.cadSurfaces)
    note(surface.scan);
  if (st.pointCloudSurfaceAsync)  // the worker does not look at what is changed here
    for (auto& target : st.pointCloudSurfaceAsync->targets)
      note(target.scan);
  auto add2 = [&](auto* x, auto* y) {
    *x = static_cast<decltype(+*x)>(static_cast<double>(*x) + dx);
    *y = static_cast<decltype(+*y)>(static_cast<double>(*y) + dy);
  };

  for (size_t i = 0; i < st.drawing.lineCount(); ++i) {
    CadLineRecord ln = st.drawing.line(i);
    add2(&ln.x0, &ln.y0);
    add2(&ln.x1, &ln.y1);
    st.drawing.setLine(i, ln);
  }
  // Only the centre's X and Y rebase. Z is absolute (ADR-025 D2) and the radius is a length, not
  // a position — neither may take a document-origin offset.
  for (size_t i = 0; i < st.drawing.circleCount(); ++i) {
    CadCircleRecord cr = st.drawing.circle(i);
    add2(&cr.cx, &cr.cy);
    st.drawing.setCircle(i, cr);
  }
  for (CadArc& a : st.drawing.userArcs)
    add2(&a.cx, &a.cy);
  for (CadEllipse& el : st.drawing.userEllipses)
    add2(&el.cx, &el.cy);
  for (size_t vi = 0; vi < st.drawing.vertexCount(); ++vi) {
    CadPolyVertex pv = st.drawing.vertex(vi);
    add2(&pv.x, &pv.y);
    st.drawing.setVertex(vi, pv);
  }
  // Plane coordinates (issue #1700): the plan shift read in a tilted plane's axes, in double precision
  // and added to each stored value before it is rounded once, as add2 does in plan.
  const auto addPlaneShift = [&](const ucs::Ucs& u, auto* x, auto* y, double* z) {
    const auto add = [](auto* v, double d) { *v = static_cast<std::remove_reference_t<decltype(*v)>>(static_cast<double>(*v) + d); };
    add(x, dx * u.xAxis.x + dy * u.xAxis.y);
    add(y, dx * u.yAxis.x + dy * u.yAxis.y);
    if (z != nullptr)
      add(z, dx * u.zAxis.x + dy * u.zAxis.y);
  };
  for (CadAnnotation& an : st.drawing.cadAnnotations) {
    if (CadAnnotationTilted(an)) {
      const ucs::Ucs u = CadAnnotationPlaneAxes(an);
      addPlaneShift(u, &an.insX, &an.insY, &an.insZ);
      addPlaneShift(u, &an.boxMinX, &an.boxMinY, nullptr);
      addPlaneShift(u, &an.boxMaxX, &an.boxMaxY, nullptr);
      if (an.kind == CadAnnotation::Kind::DimAligned || an.kind == CadAnnotation::Kind::DimLinear ||
          an.kind == CadAnnotation::Kind::DimAngular) {
        addPlaneShift(u, &an.dimExt1X, &an.dimExt1Y, nullptr);
        addPlaneShift(u, &an.dimExt2X, &an.dimExt2Y, nullptr);
      }
      if (an.kind == CadAnnotation::Kind::DimAngular)
        addPlaneShift(u, &an.dimAngVertexX, &an.dimAngVertexY, nullptr);
      continue;
    }
    add2(&an.insX, &an.insY);
    add2(&an.boxMinX, &an.boxMinY);
    add2(&an.boxMaxX, &an.boxMaxY);
    if (an.kind == CadAnnotation::Kind::DimAligned || an.kind == CadAnnotation::Kind::DimLinear ||
        an.kind == CadAnnotation::Kind::DimAngular) {
      add2(&an.dimExt1X, &an.dimExt1Y);
      add2(&an.dimExt2X, &an.dimExt2Y);
    }
    if (an.kind == CadAnnotation::Kind::DimAngular)  // its vertex moves with its rays
      add2(&an.dimAngVertexX, &an.dimAngVertexY);
  }
  for (CadTable& t : st.drawing.cadTables) {
    if (CadTableTilted(t))
      addPlaneShift(CadTablePlaneAxes(t), &t.insX, &t.insY, &t.insZ);
    else
      add2(&t.insX, &t.insY);
  }
  // Stride 3, but only X and Y are rebased — Z is absolute and never carries a document origin
  // (ADR-025 D2). The +2 slot is deliberately skipped.
  for (CadFilledRegion& fr : st.drawing.cadFilledRegions)
    for (size_t i = 0; i + 2 < fr.vertsXyz.size(); i += 3)
      add2(&fr.vertsXyz[i], &fr.vertsXyz[i + 1]);
  for (SurveyPoint& p : st.drawing.surveyPoints)
    add2(&p.easting, &p.northing);
  // B-rep solids (REQ-313). A solid is an immutable shared payload, so it is REPLACED with a moved
  // copy rather than written through — the same rule that makes an undo snapshot a refcount bump.
  // The copy is cheap because a solid's B-rep is a handful of vertices and frames, not a mesh.
  //
  // `brep::Translate` and not a loop over the vertices here: a solid also carries a centre on every
  // arc edge, an origin on every face's surface, and a placement frame on its recipe. Shifting only
  // the vertices would leave a box correct and a cylinder inside out, which is exactly the sort of
  // half-move that looks fine until someone orbits. Z is absolute and never rebases (ADR-025 D2).
  for (CadSolidPtr& sp : st.drawing.cadSolids) {
    if (sp)
      sp = std::make_shared<const brep::Solid>(brep::Translate(*sp, ray3d::Vec3{dx, dy, 0.0}));
  }
  // A built TIN is likewise shared and immutable, so it is replaced by a shifted copy. A surface
  // imported as a fixed triangulation (DWG Civil 3D TIN) has no sources to rebuild it from.
  for (CadSurface& surface : st.drawing.cadSurfaces) {
    if (!surface.tin) continue;
    auto moved = std::make_shared<CadTin>(*surface.tin);
    for (size_t i = 0; i + 2 < moved->vertsXyz.size(); i += 3)
      add2(&moved->vertsXyz[i], &moved->vertsXyz[i + 1]);
    surface.tin = std::move(moved);
  }
  // Alignments and the plan points of their fixed/dragged station labels are drawing-local too (REQ-496.1).
  for (alignment::Alignment& al : st.drawing.alignments) {
    al.Translate(dx, dy);
    for (alignment::StationOffsetLabel& label : al.stationLabels) {
      if (label.fixed) add2(&label.fixedPoint.x, &label.fixedPoint.y);
      if (label.dragged) add2(&label.draggedPoint.x, &label.draggedPoint.y);
    }
  }
  // Feature-line vertices are stored local as XYZ triples: X and Y rebase, Z is absolute.
  for (size_t i = 0; i + 2 < st.drawing.featureLineVerts.size(); i += 3)
    add2(&st.drawing.featureLineVerts[i], &st.drawing.featureLineVerts[i + 1]);
  // Point and edge edits are stored in the same local frame; a later rebuild would otherwise apply them
  // at their old positions. Z values are absolute and stay as they are.
  const auto shiftXyz = [&](std::vector<double>& xyz) {
    for (size_t i = 0; i + 2 < xyz.size(); i += 3) add2(&xyz[i], &xyz[i + 1]);
  };
  for (CadSurface& surface : st.drawing.cadSurfaces) {
    surface.scan.points = ShiftedInPlan(surface.scan.points, dx, dy);
    for (size_t i = 0; i + 2 < surface.addedPointXyz.size(); i += 3)
      add2(&surface.addedPointXyz[i], &surface.addedPointXyz[i + 1]);
    for (auto& pick : surface.deletedPointPicks) add2(&pick.first, &pick.second);
    for (auto& pick : surface.swappedEdgePicks) add2(&pick.first, &pick.second);
    for (auto& pick : surface.deletedEdgePicks) add2(&pick.first, &pick.second);
    for (auto& moved : surface.movedPoints) {
      add2(&moved.fromX, &moved.fromY);
      add2(&moved.toX, &moved.toY);
    }
    for (auto& member : surface.gradingMembers) {
      if (member.strips) {
        auto shifted = std::make_shared<std::vector<std::vector<double>>>(*member.strips);
        for (auto& strip : *shifted) shiftXyz(strip);
        member.strips = std::move(shifted);
      }
      if (member.breaklines) {
        auto shifted = std::make_shared<std::vector<std::vector<double>>>(*member.breaklines);
        for (auto& line : *shifted) shiftXyz(line);
        member.breaklines = std::move(shifted);
      }
      if (member.spots) {
        auto shifted = std::make_shared<std::vector<double>>(*member.spots);
        shiftXyz(*shifted);
        member.spots = std::move(shifted);
      }
      for (auto& outlet : member.outlets) {
        add2(&outlet[0], &outlet[1]);
        add2(&outlet[2], &outlet[3]);
      }
    }
    for (auto& lock : surface.gradingLocks) add2(&lock.x, &lock.y);
    for (auto& rule : surface.gradingRules) {
      using Kind = CadGradingRule::Kind;
      const bool two = rule.kind == Kind::Same || (rule.kind == Kind::Below && rule.points);
      if (two) add2(&rule.x2, &rule.y2);
      if (two || rule.kind == Kind::Elevation || rule.kind == Kind::Range ||
          (rule.kind == Kind::Fall && rule.drain.empty())) add2(&rule.x1, &rule.y1);
    }
  }
  // The kinds whose plan move is their own operation: every point they store goes with it.
  namespace doc = GoSurvey::Document;
  const auto shift = doc::SimilarityTransform::Translation({dx, dy, 0.0});
  for (doc::EntityKind kind : {doc::EntityKind::Multileader, doc::EntityKind::Spline, doc::EntityKind::Point,
                               doc::EntityKind::BlockRef, doc::EntityKind::Mesh, doc::EntityKind::PipeRun,
                               doc::EntityKind::PositionMarker}) {
    const size_t count = doc::EntityCountForKind(st.drawing, kind);
    for (size_t i = 0; i < count; ++i)
      (void)doc::TransformEntity(st.drawing, {kind, static_cast<int>(i)}, shift);
  }
  for (PdfAttachment& att : st.drawing.pdfAttachments)
    add2(&att.insertX, &att.insertY);
  // A point cloud's placement and preview sample, in a shifted copy: the cloud itself is shared.
  for (auto& cloud : st.drawing.cadPointClouds) {
    if (!cloud)
      continue;
    auto moved = std::make_shared<CadPointCloud>(*cloud);
    add2(&moved->placement.origin[0], &moved->placement.origin[1]);
    for (std::vector<double>* pts : {&moved->pointsXyz, &moved->hiddenPreview.xyz})
      for (size_t i = 0; i + 2 < pts->size(); i += 3)
        add2(&(*pts)[i], &(*pts)[i + 1]);
    cloud = std::move(moved);
  }
  for (alignment::ViewFrameGroup& group : st.drawing.viewFrameGroups)
    for (alignment::ViewFrame& frame : group.frames) {
      add2(&frame.centre.x, &frame.centre.y);
      for (auto& corner : frame.corner)
        add2(&corner.x, &corner.y);
    }
  for (alignment::SampleLine& line : st.drawing.sampleLines)
    add2(&line.origin.x, &line.origin.y);
  for (CadDrain& drain : st.drawing.drains)
    add2(&drain.x, &drain.y);
  for (CadSurfaceScan* scan : upToDate)
    scan->readFrom = SurfaceScanFingerprint(st, *scan);
}

void ApplyDocumentOriginRebase(AppCommandState& st, double newOriginX, double newOriginY,
                               std::vector<std::string>* log) {
  const double dx = st.drawing.worldDocumentOriginX - newOriginX;
  const double dy = st.drawing.worldDocumentOriginY - newOriginY;
  if (std::fabs(dx) < 1e-9 && std::fabs(dy) < 1e-9)
    return;
  ShiftAllStorageBy(st, dx, dy);
  st.viewportPanX += dx;
  st.viewportPanY += dy;
  st.pointCloudDisplay.slice.frame.origin.x += dx;
  st.pointCloudDisplay.slice.frame.origin.y += dy;
  st.drawing.worldDocumentOriginX = newOriginX;
  st.drawing.worldDocumentOriginY = newOriginY;
  // The origin moved, so {north}/{east} label text is now stale — rebuild it against the new origin.
  RegenerateAllSurveyPointLabels(st);
  if (log) {
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "Drawing origin shifted for precision (world 0,0 at local offset %.6g, %.6g). Coordinates "
                  "shown in UCS World are unchanged.",
                  newOriginX, newOriginY);
    log->push_back(buf);
  }
  BumpCadGpuCache(st);
}

bool ComputeWorldSpaceExtents(const AppCommandState& st, double* outMnX, double* outMxX, double* outMnY,
                              double* outMxY) {
  double smnX = 0.;
  double smxX = 0.;
  double smnY = 0.;
  double smxY = 0.;
  if (!ComputeWorldExtents(st, &smnX, &smxX, &smnY, &smxY))
    return false;
  *outMnX = smnX + st.drawing.worldDocumentOriginX;
  *outMxX = smxX + st.drawing.worldDocumentOriginX;
  *outMnY = smnY + st.drawing.worldDocumentOriginY;
  *outMxY = smxY + st.drawing.worldDocumentOriginY;
  return true;
}

bool RebaseDrawingToLocalOrigin(AppCommandState& st, std::vector<std::string>* log) {
  double mnX = 0.;
  double mxX = 0.;
  double mnY = 0.;
  double mxY = 0.;
  int skipped = 0;
  if (!ComputeRobustWorldExtents(st, &mnX, &mxX, &mnY, &mxY, &skipped))
    return false;
  // Add current world origin to convert local-extent output to world for the rebase pivot.
  const double cx = 0.5 * (mnX + mxX) + st.drawing.worldDocumentOriginX;
  const double cy = 0.5 * (mnY + mxY) + st.drawing.worldDocumentOriginY;
  ApplyDocumentOriginRebase(st, cx, cy, log);
  return true;
}

bool FitViewportToDrawing(AppCommandState& st, float viewportAspect, int fbW, int fbH) {
  if (fbW <= 0 || fbH <= 0)
    return false;
  double mnX = 0.;
  double mxX = 0.;
  double mnY = 0.;
  double mxY = 0.;
  int skipped = 0;
  if (!ComputeRobustWorldExtents(st, &mnX, &mxX, &mnY, &mxY, &skipped))
    return false;
  // REQ-122: a rect that is not finite frames nothing and leaves the camera alone, so a bad import
  // cannot hand the viewport a NaN centre.
  if (!zoomframing::FrameWorldRect(mnX, mxX, mnY, mxY, viewportAspect, &st.viewportPanX, &st.viewportPanY,
                                   &st.viewportZoom))
    return false;
  BumpCadGpuCache(st);
  return true;
}

bool MaybeRebaseLargeCoordinates(AppCommandState& st, std::vector<std::string>* log) {
  if (st.drawing.worldDocumentOriginX != 0.0 || st.drawing.worldDocumentOriginY != 0.0)
    return false;
  double mnX = 0.;
  double mxX = 0.;
  double mnY = 0.;
  double mxY = 0.;
  if (!ComputeWorldExtents(st, &mnX, &mxX, &mnY, &mxY))
    return false;
  // `mxY`, not `mnY` twice. The fourth slot read `mnY` again, so the maximum-Y extent was never
  // considered and a drawing whose only large coordinate was a large POSITIVE Y was silently never
  // rebased — the precision repair simply did not fire, with no symptom to notice. Demonstrated
  // rather than deduced: a line from (0,0) to (0,1e+12) was not rebased while the identical case in
  // X was. Found while diagnosing issue #61.
  const double mag = std::max({std::fabs(mnX), std::fabs(mxX), std::fabs(mnY), std::fabs(mxY)});
  if (mag < kLargeCoordinateRebaseThreshold)
    return false;
  return RebaseDrawingToLocalOrigin(st, log);
}

} // namespace CadCoord
