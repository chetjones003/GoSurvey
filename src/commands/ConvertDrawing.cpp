#include "ConvertDrawing.hpp"

#include "CadCoordinateFrame.hpp"
#include "GoSurvey/Document/HatchGeom.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr double kFlatTol = 1e-6;

/// The plane of an arc / ellipse / bulge segment is "flat" when its normal is +Z, so a turn about the
/// vertical axis turns its angles by exactly the turn.
bool NormalIsPlusZ(double nx, double ny, double nz) { return std::fabs(nx) < kFlatTol && std::fabs(ny) < kFlatTol && nz > 0.0; }

bool NormalIsVertical(double nx, double ny) { return std::fabs(nx) < kFlatTol && std::fabs(ny) < kFlatTol; }

struct Xf {
  double s, c, sn, sz;
  double rot;
  double dx = 0.0, dy = 0.0;  ///< added to every POINT (not to a direction or a length): see ApplyClipboardConversion
  bool   Turns() const { return std::fabs(rot) > 1e-12; }
  void P(double x, double y, double* ox, double* oy) const {
    *ox = s * (c * x - sn * y);
    *oy = s * (sn * x + c * y);
  }
  template <class T> void Pt(T* x, T* y) const {
    double a, b;
    P(static_cast<double>(*x), static_cast<double>(*y), &a, &b);
    *x = static_cast<T>(a + dx);
    *y = static_cast<T>(b + dy);
  }
  template <class T> void Z(T* z) const { *z = static_cast<T>(sz * static_cast<double>(*z)); }
  template <class T> void Dir(T* x, T* y) const {  // a direction: turned, not scaled
    double a = c * static_cast<double>(*x) - sn * static_cast<double>(*y);
    double b = sn * static_cast<double>(*x) + c * static_cast<double>(*y);
    *x = static_cast<T>(a);
    *y = static_cast<T>(b);
  }
};

std::string Plural(size_t n, const char* one, const char* many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

// The per-kind moves below serve both a whole drawing (ApplyDrawingConversion) and a clipboard
// (ApplyClipboardConversion): the same objects, the same exact transform.
template <class S> void MoveLines(S& store, const Xf& f) {
  for (size_t i = 0; i < store.lineCount(); ++i) {
    CadLineRecord ln = store.line(i);
    f.Pt(&ln.x0, &ln.y0);
    f.Z(&ln.z0);
    f.Pt(&ln.x1, &ln.y1);
    f.Z(&ln.z1);
    store.setLine(i, ln);
  }
}

template <class S, class N> void MoveCircles(S& store, N& normals, const Xf& f) {
  for (size_t i = 0; i < store.circleCount(); ++i) {
    CadCircleRecord cr = store.circle(i);
    f.Pt(&cr.cx, &cr.cy);
    f.Z(&cr.cz);
    cr.r *= f.s;
    store.setCircle(i, cr);
  }
  for (size_t i = 0; i + 2 < normals.size(); i += 3)
    f.Dir(&normals[i], &normals[i + 1]);
}

void MoveArcs(std::vector<CadArc>& arcs, const Xf& f, double rotationRad) {
  for (CadArc& a : arcs) {
    f.Pt(&a.cx, &a.cy);
    f.Z(&a.z);
    a.r *= f.s;
    if (f.Turns() && NormalIsVertical(a.nx, a.ny))  // seen from the normal, a turn about +Z is a turn about N·sign(nz)
      a.startRad += a.nz >= 0.0 ? rotationRad : -rotationRad;
  }
}

void MoveEllipses(std::vector<CadEllipse>& ellipses, const Xf& f) {
  for (CadEllipse& e : ellipses) {
    f.Pt(&e.cx, &e.cy);
    f.Z(&e.z);
    double mx = 0.0, my = 0.0;  // the major axis is a vector: scaled and turned, not shifted
    f.P(e.majVx, e.majVy, &mx, &my);
    e.majVx = mx;
    e.majVy = my;
  }
}

template <class V> void MovePolylineVerts(V& verts, const Xf& f) {
  for (size_t i = 0; i + 2 < verts.size(); i += 3) {
    f.Pt(&verts[i], &verts[i + 1]);
    f.Z(&verts[i + 2]);
  }
}

// A B-spline follows its control and fit points exactly under any move, turn or scale.
void MoveSplines(std::vector<CadSpline>& splines, const Xf& f) {
  for (CadSpline& s : splines)
    spline::MapPoints(&s, [&](spline::Vec3 p) {
      f.Pt(&p.x, &p.y);
      f.Z(&p.z);
      return p;
    });
}

void MovePoints(std::vector<CadPoint>& points, const Xf& f) {
  for (CadPoint& p : points) {
    f.Pt(&p.x, &p.y);
    f.Z(&p.z);
  }
}

// A hatch in plan turns its pattern by the turn. A tilted one (issue #1700) turns its normal too, and
// its pattern angle is measured afresh in its new OCS, as AutoCAD's ROTATE does.
void MoveFilledRegions(std::vector<CadFilledRegion>& regions, const Xf& f, double rotationRad) {
  constexpr double kPi = 3.14159265358979323846;
  for (CadFilledRegion& r : regions) {
    const bool tilted = !hatchgeom::IsFlat(r);
    ray3d::Vec3 dir = hatchgeom::PatternDirection(r);  // before the boundary moves
    MovePolylineVerts(r.vertsXyz, f);
    r.patternScale *= f.s;
    if (!tilted) {
      r.patternAngleDeg = hatchgeom::StoredPatternAngleDeg(static_cast<double>(r.patternAngleDeg) + rotationRad * 180.0 / kPi);
      continue;
    }
    f.Dir(&dir.x, &dir.y);
    dir.z *= f.sz / f.s;  // a direction in the plane: the vertical stretch tilts it as it tilts the plane
    ray3d::Vec3 n{r.nx, r.ny, r.nz};
    f.Dir(&n.x, &n.y);
    n.z *= f.s / f.sz;  // a normal takes the inverse stretch, so it stays square to the stretched plane
    const double len = ray3d::Length(n);
    if (!(len > 1e-12) || !std::isfinite(len))
      continue;
    r.nx = n.x / len;
    r.ny = n.y / len;
    r.nz = n.z / len;
    ucs::Ucs after;
    if (!f.Turns() && f.sz == f.s)
      continue;  // nothing turned: the angle keeps its value
    if (hatchgeom::Ocs(r, &after))
      r.patternAngleDeg = hatchgeom::StoredPatternAngleDeg(std::atan2(ray3d::Dot(dir, after.yAxis), ray3d::Dot(dir, after.xAxis)) * 180.0 / kPi);
  }
}

void MoveAnnotations(std::vector<CadAnnotation>& annotations, const Xf& f, double rotationRad) {
  for (CadAnnotation& a : annotations) {
    if (a.surveyPointLabelForId >= 0)
      continue;  // a point's label is rebuilt from the point
    f.Z(&a.insZ);
    if (a.kind == CadAnnotation::Kind::Mtext) {  // issue #1667: the frame turns and scales about its insertion
      CadMtextTransform(a, [&](double* x, double* y) { f.Pt(x, y); }, rotationRad,
                        static_cast<double>(f.s));
      continue;
    }
    f.Pt(&a.insX, &a.insY);
    a.rotationRad += rotationRad;
    double xs[4] = {a.boxMinX, a.boxMaxX, a.boxMaxX, a.boxMinX};
    double ys[4] = {a.boxMinY, a.boxMinY, a.boxMaxY, a.boxMaxY};
    for (int k = 0; k < 4; ++k)
      f.Pt(&xs[k], &ys[k]);
    a.boxMinX = *std::min_element(xs, xs + 4);
    a.boxMaxX = *std::max_element(xs, xs + 4);
    a.boxMinY = *std::min_element(ys, ys + 4);
    a.boxMaxY = *std::max_element(ys, ys + 4);
    if (a.kind == CadAnnotation::Kind::DimAligned || a.kind == CadAnnotation::Kind::DimLinear) {
      f.Pt(&a.dimExt1X, &a.dimExt1Y);
      f.Pt(&a.dimExt2X, &a.dimExt2Y);
      a.dimSignedOffset *= f.s;
      if (a.kind == CadAnnotation::Kind::DimLinear)  // its dimension line turns with the drawing
        a.dimLinearRotationRad = CadDimLinearNormalizedAngle(a.dimLinearRotationRad + rotationRad);
    }
    if (a.kind == CadAnnotation::Kind::DimAngular) {  // its vertex, rays and radius move together
      f.Pt(&a.dimAngVertexX, &a.dimAngVertexY);
      f.Pt(&a.dimExt1X, &a.dimExt1Y);
      f.Pt(&a.dimExt2X, &a.dimExt2Y);
      a.dimSignedOffset *= f.s;
    }
  }
}

void MoveTables(std::vector<CadTable>& tables, const Xf& f, double rotationRad) {
  for (CadTable& tb : tables) {
    f.Pt(&tb.insX, &tb.insY);
    f.Z(&tb.insZ);
    tb.rotationRad += rotationRad;
    tb.width *= f.s;
    tb.height *= f.s;
  }
}

void MoveBlockRefs(std::vector<CadBlockRef>& refs, const Xf& f, double rotationRad) {
  for (CadBlockRef& b : refs) {
    f.Pt(&b.xf.x, &b.xf.y);
    f.Z(&b.xf.z);
    b.xf.sx *= f.s;
    b.xf.sy *= f.s;
    b.xf.sz *= f.sz;
    b.xf.rotZ += rotationRad;
  }
}

}  // namespace

std::vector<std::string> UnconvertibleKinds(const AppCommandState& st, bool rotates) {
  std::vector<std::string> k;
  if (!st.drawing.cadSurfaces.empty())
    k.push_back(Plural(st.drawing.cadSurfaces.size(), "surface", "surfaces"));
  if (!st.drawing.cadMeshes.empty())
    k.push_back(Plural(st.drawing.cadMeshes.size(), "mesh", "meshes"));
  if (!st.drawing.cadPointClouds.empty())
    k.push_back(Plural(st.drawing.cadPointClouds.size(), "point cloud", "point clouds"));
  if (!st.drawing.cadSolids.empty())
    k.push_back(Plural(st.drawing.cadSolids.size(), "3D solid", "3D solids"));
  if (!st.drawing.cadPipeRuns.empty())
    k.push_back(Plural(st.drawing.cadPipeRuns.size(), "pipe run", "pipe runs"));
  if (!st.drawing.cadPositionMarkers.empty())
    k.push_back(Plural(st.drawing.cadPositionMarkers.size(), "position marker", "position markers"));
  if (!st.drawing.cadMultileaders.empty())
    k.push_back(Plural(st.drawing.cadMultileaders.size(), "multileader", "multileaders"));
  if (!st.drawing.pdfAttachments.empty())
    k.push_back(Plural(st.drawing.pdfAttachments.size(), "PDF underlay", "PDF underlays"));
  if (!st.drawing.alignments.empty())  // with its view frames, sample lines, profiles and stationing
    k.push_back(Plural(st.drawing.alignments.size(), "alignment", "alignments"));
  if (!st.drawing.surfaceProfiles.empty())
    k.push_back(Plural(st.drawing.surfaceProfiles.size(), "surface profile", "surface profiles"));
  if (!st.drawing.drains.empty())
    k.push_back(Plural(st.drawing.drains.size(), "drain", "drains"));
  if (!st.drawing.cadRasterImages.empty())
    k.push_back(Plural(st.drawing.cadRasterImages.size(), "image", "images"));
  if (rotates && st.drawing.drawingSettings.transform.apply)  // its coordinates are ground, not the zone's grid
    k.push_back("a ground-to-grid transformation");
  // A tilted text keeps plane coordinates (issue #1700); the conversion moves plan coordinates.
  const size_t tiltedText = static_cast<size_t>(std::count_if(st.drawing.cadAnnotations.begin(), st.drawing.cadAnnotations.end(),
                                                              [](const CadAnnotation& a) { return CadAnnotationTilted(a); }));
  if (tiltedText > 0)  // text and dimensions alike
    k.push_back(Plural(tiltedText, "annotation in a tilted plane", "annotations in tilted planes"));
  const size_t tiltedTables = static_cast<size_t>(std::count_if(st.drawing.cadTables.begin(), st.drawing.cadTables.end(),
                                                                [](const CadTable& t) { return CadTableTilted(t); }));
  if (tiltedTables > 0)  // plane coordinates as well (issue #1700)
    k.push_back(Plural(tiltedTables, "table in a tilted plane", "tables in tilted planes"));
  size_t viewports = 0;
  for (const PaperLayout& l : st.drawing.paperLayouts)
    viewports += l.viewports.size();
  if (viewports > 0)
    k.push_back(Plural(viewports, "paper-space viewport", "paper-space viewports"));

  if (rotates) {  // a turn about the vertical axis cannot be applied exactly to a tilted arc or ellipse
    size_t tiltedArcs = 0;
    for (const CadArc& a : st.drawing.userArcs)
      if (!NormalIsVertical(a.nx, a.ny))
        ++tiltedArcs;
    for (const CadEllipse& e : st.drawing.userEllipses)
      if (!NormalIsPlusZ(e.nx, e.ny, e.nz))
        ++tiltedArcs;
    for (size_t i = 0; i < st.drawing.userPolylineVertsBulge.size(); ++i) {
      if (st.drawing.userPolylineVertsBulge[i] == 0.0 || i * 3 + 2 >= st.drawing.userPolylineVertsNormal.size())
        continue;
      if (!NormalIsPlusZ(st.drawing.userPolylineVertsNormal[i * 3], st.drawing.userPolylineVertsNormal[i * 3 + 1],
                         st.drawing.userPolylineVertsNormal[i * 3 + 2]))
        ++tiltedArcs;
    }
    if (tiltedArcs > 0)
      k.push_back(Plural(tiltedArcs, "arc or ellipse in a tilted plane", "arcs or ellipses in tilted planes"));
  }
  return k;
}

bool DrawingWorldExtents(const AppCommandState& st, double* minX, double* maxX, double* minY, double* maxY) {
  if (CadCoord::ComputeWorldSpaceExtents(st, minX, maxX, minY, maxY))
    return true;
  *minX = *maxX = st.drawing.worldDocumentOriginX;
  *minY = *maxY = st.drawing.worldDocumentOriginY;
  return false;
}

void ApplyDrawingConversion(AppCommandState& st, const geo::Similarity& t, std::vector<std::string>& log) {
  Xf f{t.scale, std::cos(t.rotationRad), std::sin(t.rotationRad), t.scaleZ, t.rotationRad};

  // The new document origin: world' = A + sR·world, and the stored coordinates are sR·local.
  double ox = 0.0, oy = 0.0;
  t.Apply(st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY, &ox, &oy);
  st.drawing.worldDocumentOriginX = ox;
  st.drawing.worldDocumentOriginY = oy;

  MoveLines(st.drawing, f);
  MoveCircles(st.drawing, st.drawing.userCircleNormals, f);
  MoveArcs(st.drawing.userArcs, f, t.rotationRad);
  MoveEllipses(st.drawing.userEllipses, f);
  MovePolylineVerts(st.drawing.userPolylineVerts, f);
  for (size_t i = 0; i + 2 < st.drawing.userPolylineVertsNormal.size(); i += 3)
    f.Dir(&st.drawing.userPolylineVertsNormal[i], &st.drawing.userPolylineVertsNormal[i + 1]);
  MovePolylineVerts(st.drawing.featureLineVerts, f);
  MoveSplines(st.drawing.cadSplines, f);
  MovePoints(st.drawing.cadPoints, f);
  MoveFilledRegions(st.drawing.cadFilledRegions, f, t.rotationRad);
  MoveAnnotations(st.drawing.cadAnnotations, f, t.rotationRad);
  MoveTables(st.drawing.cadTables, f, t.rotationRad);
  MoveBlockRefs(st.drawing.cadBlockRefs, f, t.rotationRad);
  for (SurveyPoint& p : st.drawing.surveyPoints) {
    f.Pt(&p.easting, &p.northing);
    f.Z(&p.elevation);
  }

  // Field Review's own limits are lengths in the old unit; the defaults follow the unit by themselves.
  if (st.drawing.fieldToFinish.customReviewThresholds) {
    auto& limits = st.drawing.fieldToFinish.reviewThresholds;
    limits.rodHeightJump *= t.scaleZ;
    limits.crossingElevDelta *= t.scaleZ;
    limits.duplicateTolerance *= t.scale;
    limits.arcTolerance *= t.scale;
    limits.arcMinRadius *= t.scale;
    limits.arcMaxRadius *= t.scale;
    limits.buildingSquareMaxMove *= t.scale;
    for (auto& code : limits.codeOverrides) code.rodHeightJump *= t.scaleZ;
  }

  // Annotation heights are plotted inches times the scale; keeping the scale in step keeps the text
  // the same size on paper when the unit changes (it is an override of the project's scale, REQ-375).
  if (std::fabs(t.scaleZ - 1.0) > 1e-12)
    st.drawing.modelUnitsPerPlottedInch = static_cast<float>(st.drawing.modelUnitsPerPlottedInch * t.scaleZ);

  size_t views = st.drawing.namedViews.size(), ucss = st.drawing.ucsNamed.size();
  st.drawing.namedViews.clear();
  st.drawing.ucsNamed.clear();
  st.ucsPrevious.clear();
  st.viewPrevious.clear();
  ++st.viewHistoryMutationSerial;
  st.activeUcs = ucs::Ucs{};
  st.activeViewName.clear();
  if (views > 0)
    log.push_back("Convert - " + Plural(views, "saved view was", "saved views were") +
                  " removed: they pointed at the old coordinates.");
  if (ucss > 0)
    log.push_back("Convert - " + Plural(ucss, "saved UCS was", "saved UCSs were") +
                  " removed: they pointed at the old coordinates.");
  DrawingSettings& ds = st.drawing.drawingSettings;
  const bool hadLocation = ds.markerX != 0.0 || ds.markerY != 0.0 || !ds.capturedAreas.empty() || ds.transform.apply;
  ds.ResetGeographicMarker();
  ds.transform = DrawingSettings::Transform{};
  ds.capturedAreas.clear();
  if (hadLocation)
    log.push_back("Convert - the geographic marker, transformation and captured map areas belonged to the old "
                  "coordinate system and were reset.");

  RegenerateAllSurveyPointLabels(st);
  BumpCadGpuCache(st);
}

// ---- a clipboard (REQ-383 clause 7 / D-2026-10-07-a) -------------------------------------------

std::vector<std::string> UnconvertibleKinds(const CadClipboard& cb, bool rotates) {
  std::vector<std::string> k;
  const size_t tiltedText = static_cast<size_t>(std::count_if(cb.content.cadAnnotations.begin(), cb.content.cadAnnotations.end(),
                                                              [](const CadAnnotation& a) { return CadAnnotationTilted(a); }));
  if (tiltedText > 0)  // plane coordinates (issue #1700), which the conversion does not move
    k.push_back(Plural(tiltedText, "annotation in a tilted plane", "annotations in tilted planes"));
  const size_t tiltedTables = static_cast<size_t>(std::count_if(cb.content.cadTables.begin(), cb.content.cadTables.end(),
                                                                [](const CadTable& t) { return CadTableTilted(t); }));
  if (tiltedTables > 0)
    k.push_back(Plural(tiltedTables, "table in a tilted plane", "tables in tilted planes"));
  if (rotates && cb.srcTransformApplied)  // its coordinates are ground, not the zone's grid
    k.push_back("a ground-to-grid transformation");
  if (rotates) {  // the same rule as for a drawing: a turn about the vertical axis cannot tilt an arc exactly
    size_t tilted = 0;
    for (const CadArc& a : cb.content.userArcs)
      if (!NormalIsVertical(a.nx, a.ny))
        ++tilted;
    for (const CadEllipse& e : cb.content.userEllipses)
      if (!NormalIsPlusZ(e.nx, e.ny, e.nz))
        ++tilted;
    if (tilted > 0)
      k.push_back(Plural(tilted, "arc or ellipse in a tilted plane", "arcs or ellipses in tilted planes"));
  }
  return k;
}

bool ClipboardWorldExtents(const CadClipboard& cb, double* minX, double* maxX, double* minY, double* maxY) {
  double x0 = std::numeric_limits<double>::max(), x1 = std::numeric_limits<double>::lowest();
  double y0 = x0, y1 = x1;
  auto add = [&](double x, double y, double r = 0.0) {
    x0 = std::min(x0, x - r);
    x1 = std::max(x1, x + r);
    y0 = std::min(y0, y - r);
    y1 = std::max(y1, y + r);
  };
  for (size_t i = 0; i < cb.content.lineCount(); ++i) {
    const CadLineRecord ln = cb.content.line(i);
    add(ln.x0, ln.y0);
    add(ln.x1, ln.y1);
  }
  for (size_t i = 0; i < cb.content.circleCount(); ++i) {
    const CadCircleRecord cr = cb.content.circle(i);
    add(cr.cx, cr.cy, cr.r);
  }
  for (const CadArc& a : cb.content.userArcs)
    add(a.cx, a.cy, a.r);
  for (const CadEllipse& e : cb.content.userEllipses)
    add(e.cx, e.cy, std::hypot(static_cast<double>(e.majVx), static_cast<double>(e.majVy)));
  for (size_t vi = 0; vi < cb.content.vertexCount(); ++vi)
    add(cb.content.vertex(vi).x, cb.content.vertex(vi).y);
  for (const CadSpline& s : cb.content.cadSplines)
    for (const spline::Vec3& p : s.ctrl)  // the curve stays inside its control points
      add(p.x, p.y);
  for (const CadPoint& p : cb.content.cadPoints)
    add(p.x, p.y);
  for (const CadAnnotation& a : cb.content.cadAnnotations) {
    add(a.insX, a.insY);
    add(a.boxMinX, a.boxMinY);
    add(a.boxMaxX, a.boxMaxY);
  }
  for (const CadTable& tb : cb.content.cadTables)
    add(tb.insX, tb.insY, std::max(tb.width, tb.height));
  for (const CadBlockRef& b : cb.content.cadBlockRefs)
    add(b.xf.x, b.xf.y);
  for (const CadFilledRegion& r : cb.content.cadFilledRegions)
    for (size_t i = 0; i + 2 < r.vertsXyz.size(); i += 3)
      add(r.vertsXyz[i], r.vertsXyz[i + 1]);
  for (const SurveyPoint& point : cb.content.surveyPoints)
    add(point.easting, point.northing);
  if (x0 > x1) {  // nothing to measure
    *minX = *maxX = cb.srcOriginX;
    *minY = *maxY = cb.srcOriginY;
    return false;
  }
  *minX = x0 + cb.srcOriginX;
  *maxX = x1 + cb.srcOriginX;
  *minY = y0 + cb.srcOriginY;
  *maxY = y1 + cb.srcOriginY;
  return true;
}

void ApplyClipboardConversion(CadClipboard& cb, const geo::Similarity& t, double destOriginX, double destOriginY) {
  // world' = T(world) with world = srcOrigin + local, and the destination stores local = world' - destOrigin,
  // so local' = sR·local + (T(srcOrigin) - destOrigin): one shift on every point, none on a direction or length.
  double nx = 0.0, ny = 0.0;
  t.Apply(cb.srcOriginX, cb.srcOriginY, &nx, &ny);
  Xf f{t.scale, std::cos(t.rotationRad), std::sin(t.rotationRad), t.scaleZ, t.rotationRad, nx - destOriginX, ny - destOriginY};

  MoveLines(cb.content, f);
  MoveCircles(cb.content, cb.content.userCircleNormals, f);
  MoveArcs(cb.content.userArcs, f, t.rotationRad);
  MoveEllipses(cb.content.userEllipses, f);
  MovePolylineVerts(cb.content.userPolylineVerts, f);
  MoveSplines(cb.content.cadSplines, f);
  MovePoints(cb.content.cadPoints, f);
  MoveFilledRegions(cb.content.cadFilledRegions, f, t.rotationRad);
  MoveAnnotations(cb.content.cadAnnotations, f, t.rotationRad);
  MoveTables(cb.content.cadTables, f, t.rotationRad);
  MoveBlockRefs(cb.content.cadBlockRefs, f, t.rotationRad);
  for (SurveyPoint& point : cb.content.surveyPoints) {
    f.Pt(&point.easting, &point.northing);
    f.Z(&point.elevation);
  }
  f.Pt(&cb.basePtX, &cb.basePtY);
  cb.srcOriginX = destOriginX;
  cb.srcOriginY = destOriginY;
}
