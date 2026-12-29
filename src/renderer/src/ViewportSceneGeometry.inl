void AppendCircleLineApprox(std::vector<float>& out, float cx, float cy, float r, int segments, float z,
                            double viewAnchorX, double viewAnchorY) {
  if (r <= 1e-6f || segments < 1)
    return;
  const double dcx = static_cast<double>(cx);
  const double dcy = static_cast<double>(cy);
  const double dr = static_cast<double>(r);
  constexpr double kTwoPi = 6.283185307179586;
  for (int i = 0; i < segments; ++i) {
    const double t0 = kTwoPi * static_cast<double>(i) / static_cast<double>(segments);
    const double t1 = kTwoPi * static_cast<double>(i + 1) / static_cast<double>(segments);
    double rx = 0.0;
    double ry = 0.0;
    CirclePointViewRel(dcx, dcy, viewAnchorX, viewAnchorY, dr, t0, &rx, &ry);
    out.push_back(static_cast<float>(rx));
    out.push_back(static_cast<float>(ry));
    out.push_back(z);
    CirclePointViewRel(dcx, dcy, viewAnchorX, viewAnchorY, dr, t1, &rx, &ry);
    out.push_back(static_cast<float>(rx));
    out.push_back(static_cast<float>(ry));
    out.push_back(z);
  }
}

// issue #383: AutoCAD's default (0.18mm/ByLayer) linework reads as a near-hairline in the
// viewport, not the noticeably-bold stroke the old 0.65+mm*5.25 mapping produced (1.6px at
// 0.18mm). Rescaled so the common 0.18mm case lands just above the 1px floor while heavier
// explicit lineweights still scale up visibly.
float LineweightMmToDevicePx(float mm) {
  return std::clamp(0.5f + mm * 4.f, 1.f, 16.f);
}

/// A polyline is the one committed type whose vertices each carry their own elevation (REQ-057), so
/// it is tessellated against a per-vertex Z array rather than one flat chain elevation. Passing a
/// single z here drew a polyline up a slope — or one imported from DXF with per-vertex group-38
/// elevations — as if it were level, in every view (REQ-058).
/// Takes the four arrays explicitly rather than reading `eg.polyline*`, so the identical code draws
/// FEATURE LINES too (REQ-087): their store has the same CSR shape, and a feature line is drawn like
/// any other 3D chain. The elevation-point flag is deliberately not consulted — an elevation point
/// lies on the line, so including it changes nothing about the plan shape (ADR-035 (a)).
/// Takes `double` geometry (`V`) and writes `float` GPU vertices (`out`) — the `double`->`float`
/// narrowing itself happens in `WorldToViewRelativeFloat` (util/geom2d.cpp), the single authorized
/// narrowing point for geometry coordinates (ADR-054 (b), TASK-228 Phase D). Nothing upstream of
/// this call should carry a `float` coordinate.
void AppendChainEdgesVc(std::vector<float>& out, const CadExtendedGeometryInput& eg,
                        const std::vector<CadLayerRow>* drawingLayers,
                        const std::vector<double>* V, const std::vector<int>* O,
                        const std::vector<uint8_t>* Cl, const std::vector<EntityAttributes>* At,
                        float defR, float defG, float defB, float dashPatScale, double viewAnchorX,
                        double viewAnchorY, float clipHalfExtent = 0.f) {
  if (!V || !O || O->size() < 2)
    return;
  const int np = static_cast<int>(O->size()) - 1;
  for (int pi = 0; pi < np; ++pi) {
    EntityAttributes attr{};
    if (At && static_cast<size_t>(pi) < At->size())
      attr = (*At)[static_cast<size_t>(pi)];
    // REQ-084 (d): a polyline isolated out is not drawn. Read from `eg` rather than a parameter —
    // the hidden set travels with the extended geometry it describes.
    if (CadEntityIdHidden(eg.hiddenEntityIds, attr.id))
      continue;
    const CadLayerRow* lr = LookupLayerRowCi(drawingLayers, attr.layer.empty() ? std::string("0") : attr.layer);
    if (lr && (!lr->on || lr->frozen))  // an off or frozen layer is not drawn (issue #1624)
      continue;
    float rgba[4];
    ResolveEntityRgbaForViewport(attr, lr, defR, defG, defB, rgba);
    const std::string lt = EffectiveEntityLinetypeNameForViewport(attr, lr);
    const int v0 = (*O)[static_cast<size_t>(pi)];
    const int v1 = (*O)[static_cast<size_t>(pi + 1)];
    if (v0 >= v1)
      continue;
    const bool closed =
        Cl && static_cast<size_t>(pi) < Cl->size() && (*Cl)[static_cast<size_t>(pi)] != 0;
    const int nv = v1 - v0;
    if (nv < 2)
      continue;
    // REQ-316 / ADR-047: a segment whose leaving vertex carries a non-zero bulge is a circular arc,
    // expanded here into a fan of chord points so the existing linetype-chain path draws it as a
    // curve. Feature-line arcs are horizontal in plan with endpoint elevations.
    const std::vector<double>* B =
        (V == eg.polylineVerts && eg.polylineBulge && !eg.polylineBulge->empty()) ? eg.polylineBulge : nullptr;
    const CadFeatureLineInfo* featureLine = V == eg.featureLineVerts && eg.featureLineInfo &&
        static_cast<size_t>(pi) < eg.featureLineInfo->size() ? &(*eg.featureLineInfo)[pi] : nullptr;
    // REQ-325 / ADR-053: a polyline arc may be in an inclined plane.
    const std::vector<double>* N =
        (V == eg.polylineVerts && eg.polylineNormal && !eg.polylineNormal->empty()) ? eg.polylineNormal : nullptr;
    std::vector<float> xy;
    std::vector<float> zs;
    xy.reserve(static_cast<size_t>(nv * 2));
    zs.reserve(static_cast<size_t>(nv));
    auto pushViewRel = [&](double wx, double wy, float z) {
      float rx = 0.f, ry = 0.f;
      WorldToViewRelativeFloat(wx, wy, viewAnchorX, viewAnchorY, &rx, &ry);
      xy.push_back(rx);
      xy.push_back(ry);
      zs.push_back(z);
    };
    const int lastK = closed ? nv : nv - 1;  // closed adds the wrap segment nv-1 -> 0
    for (int k = 0; k < nv; ++k) {
      const int vi = v0 + k;
      const double wx0 = static_cast<double>((*V)[static_cast<size_t>(vi * 3 + 0)]);
      const double wy0 = static_cast<double>((*V)[static_cast<size_t>(vi * 3 + 1)]);
      const float z0 = static_cast<float>((*V)[static_cast<size_t>(vi * 3 + 2)]);  // absolute, not view-relative (ADR-025 D2)
      pushViewRel(wx0, wy0, z0);
      if (k >= lastK)
        continue;
      const double bulge = featureLine ? featureLine->bulgeAt(static_cast<size_t>(k))
          : (B && static_cast<size_t>(vi) < B->size() ? (*B)[static_cast<size_t>(vi)] : 0.0);
      if (bulge == 0.0)
        continue;
      const int nk = (k + 1) % nv;
      const double wx1 = static_cast<double>((*V)[static_cast<size_t>((v0 + nk) * 3 + 0)]);
      const double wy1 = static_cast<double>((*V)[static_cast<size_t>((v0 + nk) * 3 + 1)]);
      const float z1 = static_cast<float>((*V)[static_cast<size_t>((v0 + nk) * 3 + 2)]);
      float nx = 0.f, ny = 0.f, nz = 1.f;
      if (N && static_cast<size_t>(vi) * 3 + 2 < N->size()) {
        nx = static_cast<float>((*N)[static_cast<size_t>(vi) * 3]);
        ny = static_cast<float>((*N)[static_cast<size_t>(vi) * 3 + 1]);
        nz = static_cast<float>((*N)[static_cast<size_t>(vi) * 3 + 2]);
      }
      constexpr double kPi = 3.14159265358979323846;
      if (IsFlatNormal(nx, ny, nz)) {
        const BulgeArcSpan arc = BulgeArc(wx0, wy0, wx1, wy1, static_cast<double>(bulge));
        if (!arc.valid || !std::isfinite(arc.sweep) || !std::isfinite(arc.radius) ||
            !std::isfinite(arc.cx) || !std::isfinite(arc.cy))
          continue;
        const int nseg = featureLine
            ? PlanBulgeArcSegmentCount(arc)
            : std::clamp(static_cast<int>(std::ceil(std::fabs(arc.sweep) / (kPi / 24.0))), 2, 96);
        for (int s = 1; s < nseg; ++s) {  // interior points only; endpoints are the polyline vertices
          const double fraction = static_cast<double>(s) / nseg;
          const double u = arc.startAngle + arc.sweep * fraction;
          const float z = featureLine ? static_cast<float>(z0 + (z1 - z0) * fraction) : z0;
          pushViewRel(arc.cx + arc.radius * std::cos(u), arc.cy + arc.radius * std::sin(u), z);
        }
        continue;
      }
      // REQ-325 / ADR-053: a tilted segment leaves the XY plane, so its own bulge (a purely
      // geometric, frame-agnostic quantity) is solved in ITS OWN plane's 2D coordinates — built
      // from the leaving vertex as origin — the same technique the 3D FILLET solve (issue #373)
      // and AppendArcVcDashed's own tilted-ARC branch below both use, not a fourth invention.
      ucs::Ucs plane{};
      if (!ucs::FromNormal(ray3d::Vec3{wx0, wy0, z0}, ray3d::Vec3{static_cast<double>(nx), static_cast<double>(ny),
                                                                  static_cast<double>(nz)},
                           &plane))
        continue;
      const ucs::Point2D p1Local =
          ucs::WorldToPlane(plane, ray3d::Vec3{wx1, wy1, static_cast<double>(z1)});
      const BulgeArcSpan arc = BulgeArc(0.0, 0.0, p1Local.x, p1Local.y, static_cast<double>(bulge));
      if (!arc.valid)
        continue;
      const int nseg = std::clamp(static_cast<int>(std::ceil(std::fabs(arc.sweep) / (kPi / 24.0))), 2, 96);
      for (int s = 1; s < nseg; ++s) {
        const double u = arc.startAngle + arc.sweep * (static_cast<double>(s) / nseg);
        const ray3d::Vec3 wp = ucs::PlaneToWorld(
            plane, ucs::Point2D{arc.cx + arc.radius * std::cos(u), arc.cy + arc.radius * std::sin(u)});
        pushViewRel(wp.x, wp.y, static_cast<float>(wp.z));
      }
    }
    const int chainN = static_cast<int>(zs.size());
    CadTessellateLinetypeChainVc(xy.data(), chainN, 0.f, closed, lt, dashPatScale, rgba, &out, zs.data(), clipHalfExtent);
  }
}

void AppendArcVcDashed(std::vector<float>& out, const CadArc& a, int n, float z, float dashPatScale,
                       const EntityAttributes& attr, const CadLayerRow* lr, float defR, float defG, float defB,
                       double viewAnchorX, double viewAnchorY, float clipHalfExtent = 0.f) {
  if (a.r <= 1e-6f || n < 2)
    return;
  float rgba[4];
  ResolveEntityRgbaForViewport(attr, lr, defR, defG, defB, rgba);
  const std::string lt = EffectiveEntityLinetypeNameForViewport(attr, lr);
  const double dcx = static_cast<double>(a.cx);
  const double dcy = static_cast<double>(a.cy);
  const double dr = static_cast<double>(a.r);
  const double rcx = dcx - viewAnchorX;
  const double rcy = dcy - viewAnchorY;
  std::vector<float> xy(static_cast<size_t>((static_cast<size_t>(n) + 1u) * 2u));
  // A tilted arc (REQ-312) leaves the XY plane, so no single elevation describes it: each sample
  // carries its own Z and the chain is dashed against the per-vertex array a sloped POLYLINE
  // already uses. Sampled through CurvePointAt, so the drawn curve is the curve the snap picks
  // and the DXF writer emits, not a fourth opinion about where it goes.
  if (!IsFlatNormal(a.nx, a.ny, a.nz)) {
    const ucs::Ucs plane = CurvePlane(a);
    std::vector<float> zs(static_cast<size_t>(n) + 1u);
    for (int i = 0; i <= n; ++i) {
      const ray3d::Vec3 p = CurvePointAt(
          plane, dr, CurveSampleAngle(static_cast<double>(a.startRad), static_cast<double>(a.sweepRad), i, n));
      xy[static_cast<size_t>(i * 2)] = static_cast<float>(p.x - viewAnchorX);
      xy[static_cast<size_t>(i * 2 + 1)] = static_cast<float>(p.y - viewAnchorY);
      zs[static_cast<size_t>(i)] = static_cast<float>(p.z);
    }
    CadTessellateLinetypeChainVc(xy.data(), n + 1, z, false, lt, dashPatScale, rgba, &out, zs.data(), clipHalfExtent);
    return;
  }
  for (int i = 0; i <= n; ++i) {
    const float u = static_cast<float>(i) / static_cast<float>(n);
    const double ang = static_cast<double>(a.startRad + a.sweepRad * u);
    const double c = std::cos(ang);
    const double s = std::sin(ang);
    xy[static_cast<size_t>(i * 2)] = static_cast<float>(rcx + dr * c);
    xy[static_cast<size_t>(i * 2 + 1)] = static_cast<float>(rcy + dr * s);
  }
  CadTessellateLinetypeChainVc(xy.data(), n + 1, z, false, lt, dashPatScale, rgba, &out, nullptr, clipHalfExtent);
}

void AppendEllipseVcDashed(std::vector<float>& out, const CadEllipse& el, int n, float z, float dashPatScale,
                           const EntityAttributes& attr, const CadLayerRow* lr, float defR, float defG, float defB,
                           double viewAnchorX, double viewAnchorY, float clipHalfExtent = 0.f) {
  const float ma = static_cast<float>(std::hypot(el.majVx, el.majVy));
  if (ma < 1e-8f || n < 3)
    return;
  float rgba[4];
  ResolveEntityRgbaForViewport(attr, lr, defR, defG, defB, rgba);
  const std::string lt = EffectiveEntityLinetypeNameForViewport(attr, lr);
  const double dcx = static_cast<double>(el.cx);
  const double dcy = static_cast<double>(el.cy);
  const double rcx = dcx - viewAnchorX;
  const double rcy = dcy - viewAnchorY;
  const double ux = static_cast<double>(el.majVx / ma);
  const double uy = static_cast<double>(el.majVy / ma);
  const double px = -uy;
  const double py = ux;
  const double dma = static_cast<double>(ma);
  const double dmb = dma * static_cast<double>(el.ratio);
  std::vector<float> xy(static_cast<size_t>((static_cast<size_t>(n) + 1u) * 2u));
  // A tilted ellipse (GitHub #531) leaves the XY plane, so no single elevation describes it: each
  // sample carries its own Z, exactly as the tilted-arc branch above does, and is taken through
  // `EllipseWorldPointAt` so the drawn curve is the curve the snap picks and the DXF writer emits.
  // An elliptical ARC walks only the span it was cut to, and is not closed; a full ellipse walks the
  // whole turn and is (GitHub #520 follow-up).
  const bool closedTurn = EllipseIsFullTurn(el);
  if (!EllipseIsFlat(el)) {
    std::vector<float> zs(static_cast<size_t>(n) + 1u);
    for (int i = 0; i <= n; ++i) {
      const ray3d::Vec3 p = EllipseWorldPointAt(el, EllipseSpanAngleAt(el, static_cast<double>(i) / n));
      xy[static_cast<size_t>(i * 2)] = static_cast<float>(p.x - viewAnchorX);
      xy[static_cast<size_t>(i * 2 + 1)] = static_cast<float>(p.y - viewAnchorY);
      zs[static_cast<size_t>(i)] = static_cast<float>(p.z);
    }
    CadTessellateLinetypeChainVc(xy.data(), n + 1, z, closedTurn, lt, dashPatScale, rgba, &out, zs.data(), clipHalfExtent);
    return;
  }
  for (int i = 0; i <= n; ++i) {
    const double u = EllipseSpanAngleAt(el, static_cast<double>(i) / n);
    const double c0 = std::cos(u);
    const double s0 = std::sin(u);
    xy[static_cast<size_t>(i * 2)] = static_cast<float>(rcx + ux * (dma * c0) + px * (dmb * s0));
    xy[static_cast<size_t>(i * 2 + 1)] = static_cast<float>(rcy + uy * (dma * c0) + py * (dmb * s0));
  }
  CadTessellateLinetypeChainVc(xy.data(), n + 1, z, closedTurn, lt, dashPatScale, rgba, &out, nullptr, clipHalfExtent);
}

/// REQ-443: a spline as a chain of chords no further than \p chordTolerance from the curve, dashed to its
/// linetype exactly as an ellipse is. A spline has an elevation per point, so every sample carries its own Z
/// (the same per-vertex-Z chain a tilted arc uses) and the chain is never closed here: a periodic spline's
/// tessellation already returns to its first point.
void AppendSplineVcDashed(std::vector<float>& out, const CadSpline& sp, double chordTolerance, float dashPatScale,
                          const EntityAttributes& attr, const CadLayerRow* lr, float defR, float defG,
                          float defB, double viewAnchorX, double viewAnchorY, float clipHalfExtent = 0.f) {
  std::vector<ray3d::Vec3> pts;
  spline::Tessellate(sp, chordTolerance, &pts);
  if (pts.size() < 2)
    return;
  float rgba[4];
  ResolveEntityRgbaForViewport(attr, lr, defR, defG, defB, rgba);
  const std::string lt = EffectiveEntityLinetypeNameForViewport(attr, lr);
  std::vector<float> xy(pts.size() * 2), zs(pts.size());
  for (size_t i = 0; i < pts.size(); ++i) {
    xy[i * 2] = static_cast<float>(pts[i].x - viewAnchorX);
    xy[i * 2 + 1] = static_cast<float>(pts[i].y - viewAnchorY);
    zs[i] = static_cast<float>(pts[i].z);
  }
  CadTessellateLinetypeChainVc(xy.data(), static_cast<int>(pts.size()), 0.f, false, lt, dashPatScale, rgba, &out,
                               zs.data(), clipHalfExtent);
}

void AppendCircleVcDashed(std::vector<float>& out, double cx, double cy, double r, int segments, double z,
                          float dashPatScale, const EntityAttributes& attr, const CadLayerRow* lr, float defR,
                          float defG, float defB, double viewAnchorX, double viewAnchorY, double nx = kFlatNormalX,
                          double ny = kFlatNormalY, double nz = kFlatNormalZ, float clipHalfExtent = 0.f) {
  if (r <= 1e-6 || segments < 1)
    return;
  float rgba[4];
  ResolveEntityRgbaForViewport(attr, lr, defR, defG, defB, rgba);
  const std::string lt = EffectiveEntityLinetypeNameForViewport(attr, lr);
  const double dcx = static_cast<double>(cx);
  const double dcy = static_cast<double>(cy);
  const double dr = static_cast<double>(r);
  constexpr double kTwoPi = 6.283185307179586;
  std::vector<float> xy(static_cast<size_t>((static_cast<size_t>(segments) + 1u) * 2u));
  // Tilted (REQ-312): same per-vertex-Z chain as a tilted arc, sampled through the same
  // parametrisation. The circle's plane is built from its centre and normal, so the ring closes
  // where the frame says it does rather than where a flat projection would put it.
  if (!IsFlatNormal(nx, ny, nz)) {
    const ucs::Ucs plane =
        CurvePlane(dcx, dcy, static_cast<double>(z), static_cast<double>(nx), static_cast<double>(ny),
                   static_cast<double>(nz));
    std::vector<float> zs(static_cast<size_t>(segments) + 1u);
    for (int i = 0; i <= segments; ++i) {
      const ray3d::Vec3 p = CurvePointAt(plane, dr, CurveSampleAngle(0.0, kTwoPi, i, segments));
      xy[static_cast<size_t>(i * 2)] = static_cast<float>(p.x - viewAnchorX);
      xy[static_cast<size_t>(i * 2 + 1)] = static_cast<float>(p.y - viewAnchorY);
      zs[static_cast<size_t>(i)] = static_cast<float>(p.z);
    }
    CadTessellateLinetypeChainVc(xy.data(), segments + 1, static_cast<float>(z), true, lt, dashPatScale, rgba, &out, zs.data(), clipHalfExtent);
    return;
  }
  for (int i = 0; i <= segments; ++i) {
    const double t = kTwoPi * static_cast<double>(i) / static_cast<double>(segments);
    double rx = 0.0;
    double ry = 0.0;
    CirclePointViewRel(dcx, dcy, viewAnchorX, viewAnchorY, dr, t, &rx, &ry);
    xy[static_cast<size_t>(i * 2)] = static_cast<float>(rx);
    xy[static_cast<size_t>(i * 2 + 1)] = static_cast<float>(ry);
  }
  CadTessellateLinetypeChainVc(xy.data(), segments + 1, static_cast<float>(z), true, lt, dashPatScale, rgba, &out, nullptr, clipHalfExtent);
}

/// A snap glyph's drawing frame: the point it marks, plus the camera's right/up axes in world
/// coordinates (REQ-058).
///
/// Snap glyphs are UI markers, not geometry. Built as flat world-XY shapes they lie in the work
/// plane, so an orbit foreshortens them and a near-horizontal view collapses them to an unreadable
/// edge — GAP-2. Building each one as `centre + right*u + up*v` makes it face the viewer at any
/// orientation while keeping the constant pixel size `glyphHalfPx` already gives it.
///
/// \c cx,\c cy are view-relative XY and \c cz is absolute world Z (the mixed convention the whole
/// overlay pipeline uses). Adding a world-space offset is valid in that frame because the
/// view-relative transform is a pure XY translation.
struct SnapGlyphFrame {
  float cx = 0.f, cy = 0.f, cz = 0.f;
  ray3d::Vec3 right{1.0, 0.0, 0.0};
  ray3d::Vec3 up{0.0, 1.0, 0.0};

  /// One segment between two points given in glyph-plane offsets (\p u across, \p v up).
  void seg(std::vector<float>& out, float u0, float v0, float u1, float v1) const {
    auto emit = [&](float u, float v) {
      out.push_back(cx + static_cast<float>(right.x) * u + static_cast<float>(up.x) * v);
      out.push_back(cy + static_cast<float>(right.y) * u + static_cast<float>(up.y) * v);
      out.push_back(cz + static_cast<float>(right.z) * u + static_cast<float>(up.z) * v);
    };
    emit(u0, v0);
    emit(u1, v1);
  }
};

void AppendSnapSquareOutline(std::vector<float>& out, const SnapGlyphFrame& f, float h) {
  f.seg(out, -h, -h, h, -h);
  f.seg(out, h, -h, h, h);
  f.seg(out, h, h, -h, h);
  f.seg(out, -h, h, -h, -h);
}

void AppendSnapTriangleOutline(std::vector<float>& out, const SnapGlyphFrame& f, float h) {
  f.seg(out, 0.f, h, -h, -h);
  f.seg(out, -h, -h, h, -h);
  f.seg(out, h, -h, 0.f, h);
}

/// AutoCAD's Perpendicular marker: a right-angle "foot" bracket (two perpendicular legs meeting at
/// a corner, like a carpenter's square) rather than a closed outline, so it reads as a distinct
/// shape from the Endpoint square at a glance instead of a square with a faint inner mark.
void AppendSnapRightAngleFoot(std::vector<float>& out, const SnapGlyphFrame& f, float h) {
  f.seg(out, -h, -h, h, -h);
  f.seg(out, -h, -h, -h, h);
}

/// Two diagonal segments (×); \p halfDiag is half the segment length along each diagonal from center.
void AppendSnapDiagonalCross(std::vector<float>& out, const SnapGlyphFrame& f, float halfDiag) {
  const float h = halfDiag;
  f.seg(out, -h, -h, h, h);
  f.seg(out, -h, h, h, -h);
}

/// Diamond outline — the apparent-intersection glyph's frame (REQ-062). Distinct at a glance from
/// the endpoint square and the geometric-centre square-plus-cross.
void AppendSnapDiamondOutline(std::vector<float>& out, const SnapGlyphFrame& f, float h) {
  f.seg(out, 0.f, h, h, 0.f);
  f.seg(out, h, 0.f, 0.f, -h);
  f.seg(out, 0.f, -h, -h, 0.f);
  f.seg(out, -h, 0.f, 0.f, h);
}

/// Closed circle approximation in the glyph's own plane, so it stays a circle rather than
/// flattening to an ellipse under orbit.
void AppendSnapCircle(std::vector<float>& out, const SnapGlyphFrame& f, float r, int segments) {
  if (r <= 0.f || segments < 3)
    return;
  constexpr double kTwoPi = 6.283185307179586;
  for (int i = 0; i < segments; ++i) {
    const double t0 = kTwoPi * static_cast<double>(i) / static_cast<double>(segments);
    const double t1 = kTwoPi * static_cast<double>(i + 1) / static_cast<double>(segments);
    f.seg(out, r * static_cast<float>(std::cos(t0)), r * static_cast<float>(std::sin(t0)),
          r * static_cast<float>(std::cos(t1)), r * static_cast<float>(std::sin(t1)));
  }
}

/// Liang-Barsky clip of a world segment to the square |x - cx| <= r, |y - cy| <= r, in double.
/// Returns false when nothing of the segment lies inside; otherwise the endpoints are replaced by the
/// clipped ones. Done before any float narrowing, so the GPU never sees a far-off endpoint.
static bool ClipSegmentToSquare(double& x0, double& y0, double& x1, double& y1, double cx, double cy, double r) {
  const double dx = x1 - x0;
  const double dy = y1 - y0;
  const double p[4] = {-dx, dx, -dy, dy};
  const double q[4] = {x0 - (cx - r), (cx + r) - x0, y0 - (cy - r), (cy + r) - y0};
  double t0 = 0.0;
  double t1 = 1.0;
  for (int i = 0; i < 4; ++i) {
    if (p[i] == 0.0) {
      if (q[i] < 0.0)
        return false;
      continue;
    }
    const double t = q[i] / p[i];
    if (p[i] < 0.0) {
      if (t > t1)
        return false;
      t0 = std::max(t0, t);
    } else {
      if (t < t0)
        return false;
      t1 = std::min(t1, t);
    }
  }
  const double nx0 = x0 + dx * t0;
  const double ny0 = y0 + dy * t0;
  x1 = x0 + dx * t1;
  y1 = y0 + dy * t1;
  x0 = nx0;
  y0 = ny0;
  return true;
}

void ConvertLineVertsWorldToView(const std::vector<float>& world, double viewAnchorX, double viewAnchorY,
                                 std::vector<float>* rel) {
  rel->clear();
  rel->reserve(world.size());
  for (size_t i = 0; i + 2 < world.size(); i += 3) {
    float rx = 0.f;
    float ry = 0.f;
    WorldToViewRelativeFloat(static_cast<double>(world[i]), static_cast<double>(world[i + 1]), viewAnchorX, viewAnchorY,
                             &rx, &ry);
    rel->push_back(rx);
    rel->push_back(ry);
    rel->push_back(world[i + 2]);
  }
}

void ConvertLineVertsWorldToView(const std::vector<double>& world, double viewAnchorX, double viewAnchorY,
                                 std::vector<float>* rel) {
  rel->clear();
  rel->reserve(world.size());
  for (size_t i = 0; i + 2 < world.size(); i += 3) {
    float rx = 0.f;
    float ry = 0.f;
    WorldToViewRelativeFloat(world[i], world[i + 1], viewAnchorX, viewAnchorY, &rx, &ry);
    rel->push_back(rx);
    rel->push_back(ry);
    rel->push_back(static_cast<float>(world[i + 2]));
  }
}

void BuildSnapOverlayLines(const CadSnap::Hit& snap, const Camera& cam, float halfWorld, int fbHeight,
                           float glyphHalfPx, double viewAnchorX, double viewAnchorY, std::vector<float>& out) {
  if (!snap.valid)
    return;
  SnapGlyphFrame f;
  WorldToViewRelativeFloat(static_cast<double>(snap.x), static_cast<double>(snap.y), viewAnchorX, viewAnchorY, &f.cx,
                           &f.cy);
  // The glyph sits EXACTLY at the snapped point's own elevation (REQ-057/058). No lift: the snap
  // overlay is drawn with the depth test off (`depthForOverlay` is in effect here), and after the
  // geometry passes, so draw order already puts it over coincident lines and circles. A world-Z
  // nudge bought nothing there — and under an orbited camera it projected to a visible on-screen
  // gap between the marker and both the geometry and the point a click commits (#372).
  f.cz = static_cast<float>(snap.z);
  // Screen-facing, not work-plane-aligned (REQ-058 / GAP-2). In plan view right/up are world +X/+Y,
  // so every glyph below is built from exactly the offsets it used before.
  f.right = cam.RightWorld();
  f.up = cam.UpWorld();
  const float mh = std::clamp(glyphHalfPx, 3.f, 48.f) * (2.f * halfWorld) / static_cast<float>(std::max(fbHeight, 1));
  // Segment count for the CENTER/SurveyCenter glyph's circle: this has to come from the glyph's
  // fixed ON-SCREEN pixel size, not from `mh` above. `mh` is that same size converted into WORLD
  // units so the glyph itself stays screen-stable — at extreme zoom-out `halfWorld` (and so `mh`)
  // can run into the billions, and using it directly here turned into an uncapped, effectively
  // unbounded segment count (even int-overflowing) that froze the app building one circle (issue
  // #381). The glyph never draws larger than `glyphHalfPx` screen pixels, so a small constant range
  // driven by THAT is all the smoothness a few dozen screen pixels can ever show.
  const int snapCircSegs = std::clamp(static_cast<int>(std::clamp(glyphHalfPx, 3.f, 48.f) * 1.5f), 16, 96);
  switch (snap.kind) {
  case CadSnap::Kind::Endpoint:
    AppendSnapSquareOutline(out, f, mh);
    break;
  case CadSnap::Kind::Midpoint:
    AppendSnapTriangleOutline(out, f, mh);
    break;
  case CadSnap::Kind::Center:
    AppendSnapCircle(out, f, mh * 0.85f, snapCircSegs);
    break;
  case CadSnap::Kind::Quadrant:
    // AutoCAD's quadrant marker: a plain diamond. 2D Object Snap green (snap.solid == false).
    AppendSnapDiamondOutline(out, f, mh);
    break;
  case CadSnap::Kind::Station:
    AppendSnapSquareOutline(out, f, mh);
    AppendSnapDiagonalCross(out, f, mh * 0.35f);
    break;
  case CadSnap::Kind::Node:  // AutoCAD's node marker: a circle with a diagonal cross
    AppendSnapCircle(out, f, mh * 0.85f, snapCircSegs);
    AppendSnapDiagonalCross(out, f, mh * 0.6f);
    break;
  case CadSnap::Kind::SurveyCenter: {
    const float R = mh * 0.62f;
    AppendSnapCircle(out, f, R, snapCircSegs);
    // × slightly larger than the circle (tips past radius R in diagonal directions).
    AppendSnapDiagonalCross(out, f, R * 0.78f);
    break;
  }
  case CadSnap::Kind::GeometricCenter:
    AppendSnapSquareOutline(out, f, mh);
    AppendSnapDiagonalCross(out, f, mh * 0.42f);
    break;
  case CadSnap::Kind::Perpendicular:
    AppendSnapRightAngleFoot(out, f, mh);
    break;
  case CadSnap::Kind::Intersection:
    // A plain X — the objects genuinely cross here (REQ-062).
    AppendSnapDiagonalCross(out, f, mh);
    break;
  case CadSnap::Kind::ApparentIntersection:
    AppendSnapDiagonalCross(out, f, mh * 0.62f);
    AppendSnapDiamondOutline(out, f, mh);
    break;
  case CadSnap::Kind::Surface:
    AppendSnapDiamondOutline(out, f, mh);
    break;
  // A solid's edge and face get glyphs of their own rather than borrowing the surface diamond: they
  // are the only two snaps that can land on the SAME pixel as each other, so a shared glyph would
  // leave the user unable to tell which one they are about to commit (REQ-313).
  case CadSnap::Kind::Edge:
    AppendSnapSquareOutline(out, f, mh * 0.55f);
    break;
  case CadSnap::Kind::Face:
    AppendSnapDiamondOutline(out, f, mh * 0.62f);
    AppendSnapSquareOutline(out, f, mh);
    break;
  case CadSnap::Kind::CenterOfFace:
    // A triangle with an inscribed circle — deliberately distinct from Face's diamond+square and
    // from Midpoint's plain triangle (REQ-325/#395).
    AppendSnapTriangleOutline(out, f, mh);
    AppendSnapCircle(out, f, mh * 0.4f, snapCircSegs);
    break;
  case CadSnap::Kind::Knot:
    // A diamond inside a square — not used by any other kind (REQ-325/#395).
    AppendSnapSquareOutline(out, f, mh);
    AppendSnapDiamondOutline(out, f, mh * 0.55f);
    break;
  case CadSnap::Kind::Connection:
    // A target: two rings (issue #1624).
    AppendSnapCircle(out, f, mh, snapCircSegs);
    AppendSnapCircle(out, f, mh * 0.5f, snapCircSegs);
    break;
  case CadSnap::Kind::Grip:
    break; // grip snap is silent — no glyph drawn
  case CadSnap::Kind::PointCloud:
    // A small filled-looking dot (REQ-348) — the snap answers with an actual scanned point, not a
    // computed feature, so the glyph reads as "a point" rather than borrowing another kind's shape.
    AppendSnapCircle(out, f, mh * 0.3f, snapCircSegs);
    break;
  case CadSnap::Kind::Nearest:
    AppendSnapCircle(out, f, mh * 0.42f, snapCircSegs);
    break;
  }
}
