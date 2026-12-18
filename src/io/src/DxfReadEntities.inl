void ParseEntityRegion(const std::vector<DxfPair>& t, size_t entBegin, size_t entEnd, AppCommandState& st,
                       const std::unordered_map<std::string, uint32_t>& layerRgb,
                       const std::unordered_map<std::string, std::string>& plotStyleNamesByHandle,
                       const std::unordered_map<std::string, std::pair<size_t, size_t>>* blockDefs, const Affine2D& xf,
                       int insertDepth, double* coordMagMax, int* skippedPaper, int* skippedViewport,
                       int* skippedUnknown, std::unordered_map<std::string, int>* skipCounts,
                       std::vector<SurveyPoint>* embeddedPointsLocal,
                       const std::unordered_map<std::string, DxfTextStyle>* textStyles,
                       int* degenerateExtrusionsOut, bool preserveInsertRefs = false,
                       const NativeDxfDimensions* nativeDimensions = nullptr,
                       bool restoreExportedDimensions = false) {
  // Counted here, reported once by the caller, in the shape the other four counters already use.
  const auto refuseDegenerateExtrusion = [&]() {
    if (degenerateExtrusionsOut)
      ++*degenerateExtrusionsOut;
  };

  constexpr int kMaxInsertDepth = 64;

  // Resolve a TEXT/MTEXT style name (DXF group 7; empty → "Standard") to its registered style name (for the
  // annotation's live style reference, REQ-044) + font + italic flag. The returned name matches a drawing
  // TextStyle registered by RegisterDxfTextStylesIntoDrawing, so a style edit ripples to this annotation.
  auto resolveStyle = [&](const std::string& styleName, std::string* outStyleName, std::string* outFont,
                          bool* outItalic) {
    *outStyleName = styleName.empty() ? std::string("Standard") : styleName;
    *outFont = std::string();
    *outItalic = false;
    if (!textStyles)
      return;
    auto it = textStyles->find(*outStyleName);
    if (it == textStyles->end()) {
      // case-insensitive fallback
      for (const auto& kv : *textStyles)
        if (EqCiStr(kv.first, *outStyleName)) { it = textStyles->find(kv.first); break; }
    }
    if (it != textStyles->end()) {
      *outStyleName = it->first;  // canonical registered name (matches the drawing's TextStyle)
      *outFont = it->second.font;
      *outItalic = it->second.italic;
    }
  };

  auto collectEntityRange = [&](size_t startIdx, size_t* endIdxOut) {
    size_t jj = startIdx + 1;
    while (jj < entEnd && !(t[jj].code == 0))
      ++jj;
    *endIdxOut = jj;
  };

  // \p z0 / \p z1 are DXF group 30 / 31 elevations (REQ-057). They default to 0 so the many
  // callers that build inherently flat geometry (expanded POINT cross-lines, tessellated curves,
  // dimension leaders) stay unchanged. Z is carried through **unrebased**: the document origin is
  // X/Y-only (ADR-025 D2), and \c xf is a 2D transform, so a block INSERT's Z scale/translation is
  // not applied — a known limitation, recorded rather than silently approximated.
  auto appendSegXF = [&](double x0, double y0, double x1, double y1, const EntityAttributes& at,
                         double z0 = 0.0, double z1 = 0.0) {
    double ox0 = 0, oy0 = 0, ox1 = 0, oy1 = 0;
    xf.apply(x0, y0, &ox0, &oy0);
    xf.apply(x1, y1, &ox1, &oy1);
    UpdateCoordMag(coordMagMax, ox0, oy0);
    UpdateCoordMag(coordMagMax, ox1, oy1);
    st.drawing.pushLine(CadLineRecord{ox0 - st.drawing.worldDocumentOriginX, oy0 - st.drawing.worldDocumentOriginY, z0,
                              ox1 - st.drawing.worldDocumentOriginX, oy1 - st.drawing.worldDocumentOriginY, z1});
    st.drawing.userLineAttrs.push_back(at);
  };

  // A DXF POLYLINE/LWPOLYLINE vertex on its way into the polyline store: model-space X/Y (still to
  // be transformed and rebased) and the absolute Z the entity gave it.
  struct ImportPolyVert {
    double x = 0, y = 0, z = 0;
    double bulge = 0;  // REQ-316 / ADR-047: DXF group 42 on the vertex; 0 = straight
  };

  // Store a vertex run AS a polyline (REQ-053's four parallel arrays) rather than as loose segments.
  // Until this existed the importer had no polyline sink at all — every POLYLINE and LWPOLYLINE was
  // decomposed into `userLinesFlat`, so a DXF round trip shattered every polyline into unrelated
  // lines (issue #64), and so did an ordinary import of any file Civil 3D wrote. Same transform and
  // same `local = world - worldDocumentOrigin` rebase as appendSegXF; Z is carried unrebased, the
  // document origin being X/Y-only (ADR-025 D2).
  /// \p planeNormal is the plane a curved segment of this polyline turns in (REQ-325 / ADR-053), in
  /// WORLD axes — group 210 for an LWPOLYLINE that is not level (GitHub #521). World +Z, the
  /// default, is every flat polyline and stores nothing new.
  auto appendPolylineXF = [&](const std::vector<ImportPolyVert>& pts, bool closed,
                              const EntityAttributes& at,
                              const ray3d::Vec3& planeNormal = ray3d::Vec3{0.0, 0.0, 1.0}) {
    if (pts.size() < 2)
      return;
    const int baseVert = st.drawing.userPolylineOffsets.empty() ? 0 : st.drawing.userPolylineOffsets.back();
    if (st.drawing.userPolylineOffsets.empty())
      st.drawing.userPolylineOffsets.push_back(baseVert);
    bool anyBulge = false;
    for (const ImportPolyVert& p : pts)
      if (std::fabs(p.bulge) > 1e-12) { anyBulge = true; break; }
    // REQ-316 / ADR-047: keep the polyline store's bulge array in step. Bulge is preserved verbatim
    // (the import transform here is rigid + uniform, which maps circular arcs to circular arcs).
    if (anyBulge && st.drawing.userPolylineVertsBulge.size() < st.drawing.vertexCount())
      st.drawing.userPolylineVertsBulge.resize(st.drawing.vertexCount(), 0.0f);
    for (const ImportPolyVert& p : pts) {
      double ox = 0, oy = 0;
      xf.apply(p.x, p.y, &ox, &oy);
      UpdateCoordMag(coordMagMax, ox, oy);
      st.drawing.pushVertex(CadPolyVertex{ox - st.drawing.worldDocumentOriginX, oy - st.drawing.worldDocumentOriginY, p.z});
      if (anyBulge || !st.drawing.userPolylineVertsBulge.empty())
        st.drawing.userPolylineVertsBulge.push_back(static_cast<float>(p.bulge));
    }
    // The plane of the curved segments, per vertex. The array is per VERTEX and must stay that way
    // (`docinvariants`): once anything in the drawing is tilted it is kept full length, with +Z for
    // every flat vertex. A drawing with nothing tilted keeps it empty, exactly as before.
    const bool tiltedPlane = !IsFlatNormal(static_cast<float>(planeNormal.x),
                                           static_cast<float>(planeNormal.y),
                                           static_cast<float>(planeNormal.z));
    if (tiltedPlane || !st.drawing.userPolylineVertsNormal.empty())
      SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
    if (tiltedPlane) {
      double ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
      xf.apply(0.0, 0.0, &ax, &ay);
      xf.apply(planeNormal.x, planeNormal.y, &bx, &by);
      ray3d::Vec3 n{bx - ax, by - ay, planeNormal.z};
      if (ray3d::Length(n) > 1e-12)
        n = ray3d::Normalize(n);
      else
        n = ray3d::Vec3{0.0, 0.0, 1.0};
      const size_t first = static_cast<size_t>(baseVert) * 3;  // the run just appended
      for (size_t i = 0; i < pts.size(); ++i) {
        const size_t k = first + i * 3;
        if (k + 2 >= st.drawing.userPolylineVertsNormal.size())
          break;
        st.drawing.userPolylineVertsNormal[k] = static_cast<float>(n.x);
        st.drawing.userPolylineVertsNormal[k + 1] = static_cast<float>(n.y);
        st.drawing.userPolylineVertsNormal[k + 2] = static_cast<float>(n.z);
      }
    }
    st.drawing.userPolylineOffsets.push_back(baseVert + static_cast<int>(pts.size()));
    st.drawing.userPolylineClosed.push_back(closed ? uint8_t{1} : uint8_t{0});
    st.drawing.userPolylineAttrs.push_back(at);
  };

  // Map a model-space (insertion, height, rotation) triple through the active INSERT transform into the
  // document's local frame, producing the annotation fields. plottedHeightInches is set so that
  // CadAnnotationHeightWorld(...) reproduces the model height (round-trips DXF group 40 exactly).
  struct AnnXf { double insX, insY; float plottedH; float rotWorld; double scaleX, scaleY; };
  // A TEXT or MTEXT in a tilted plane (issue #1700), read at the top level: \p ocsX, \p ocsY and
  // \p elev are its group 10/20/30 in its OCS (TEXT) and \p normal its group 210. Sets \p an's plane,
  // its plane coordinates (of the drawing's local storage) and its elevation. False when the
  // normal is in plan or degenerate, or the text sits inside an exploded insert, which keeps the plan
  // reading.
  auto placeTiltedText = [&](CadAnnotation& an, double ocsX, double ocsY, double elev, const ray3d::Vec3& normal,
                             double* planeX, double* planeY) -> bool {
    if (!xf.isIdentity() || DxfExtrusionIsFlat(normal.x, normal.y, normal.z))
      return false;
    ucs::Ucs ocs;
    if (!ucs::FromNormal({0.0, 0.0, 0.0}, normal, &ocs))
      return false;
    const ray3d::Vec3 world = ucs::UcsToWorld(ocs, {ocsX, ocsY, elev});
    const ray3d::Vec3 local{world.x - st.drawing.worldDocumentOriginX, world.y - st.drawing.worldDocumentOriginY, world.z};
    an.nx = static_cast<float>(ocs.zAxis.x);
    an.ny = static_cast<float>(ocs.zAxis.y);
    an.nz = static_cast<float>(ocs.zAxis.z);
    an.insZ = static_cast<float>(ray3d::Dot(local, ocs.zAxis));
    const ucs::Point2D q = CadAnnotationLocalToPlane(an, local);
    *planeX = q.x;
    *planeY = q.y;
    UpdateCoordMag(coordMagMax, world.x, world.y);
    return true;
  };
  auto xfAnnotation = [&](double x, double y, double hModel, double rotModel) -> AnnXf {
    double ox = 0, oy = 0;
    xf.apply(x, y, &ox, &oy);
    UpdateCoordMag(coordMagMax, ox, oy);
    const double cdx = xf.m00 * std::cos(rotModel) + xf.m01 * std::sin(rotModel);
    const double cdy = xf.m10 * std::cos(rotModel) + xf.m11 * std::sin(rotModel);
    const double scaleX = std::hypot(xf.m00, xf.m10);
    const double scaleY = std::hypot(xf.m01, xf.m11);
    const double mup = std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1e-6);
    AnnXf r;
    r.insX = ox - st.drawing.worldDocumentOriginX;
    r.insY = oy - st.drawing.worldDocumentOriginY;
    r.plottedH = static_cast<float>((hModel * scaleY) / mup);
    r.rotWorld = static_cast<float>(std::atan2(cdy, cdx));
    r.scaleX = scaleX;
    r.scaleY = scaleY;
    return r;
  };

  // REQ-316 / ADR-047: the old `appendBulgeXF` lambda that tessellated a bulge arc into loose
  // segments is gone — POLYLINE/LWPOLYLINE bulges are now stored on the polyline (group 42 ->
  // per-vertex bulge, see appendPolylineXF), so the arc and the entity both survive the round trip.

  /// A FULL ellipse standing in its own plane (GitHub #531): group 210 names the plane, and groups
  /// 11/21/31 give the major axis in WORLD axes, which `CadEllipse` stores in that plane's own axes.
  ///
  /// Only the untransformed case takes the store, exactly as the flat sink below does: an INSERT
  /// transform can shear a circle into an ellipse and an ellipse into one this entity cannot state,
  /// so a transformed one tessellates there rather than being stored wrongly here.
  auto appendTiltedEllipseXF = [&](double cx, double cy, double cz, double majx, double majy, double majz,
                                   double nx, double ny, double nz, double ratio,
                                   const EntityAttributes& at) {
    const double a = std::sqrt(majx * majx + majy * majy + majz * majz);
    if (a < 1e-12 || !xf.isIdentity())
      return;  // a transformed tilted ellipse is out of this sink's remit
    double ocx = 0, ocy = 0;
    xf.apply(cx, cy, &ocx, &ocy);
    UpdateCoordMag(coordMagMax, ocx, ocy);
    CadEllipse el{};
    el.cx = ocx - st.drawing.worldDocumentOriginX;
    el.cy = ocy - st.drawing.worldDocumentOriginY;
    el.z = cz;
    el.nx = static_cast<float>(nx);
    el.ny = static_cast<float>(ny);
    el.nz = static_cast<float>(nz);
    // The major axis, turned from world into the ellipse's own plane — the inverse of what the
    // writer does, through the same `CurvePlane` frame, so the round trip closes.
    const ucs::Ucs plane = CurvePlane(el);
    const ucs::Point2D centre2d = ucs::WorldToPlane(plane, ray3d::Vec3{ocx, ocy, cz});
    const ucs::Point2D major2d =
        ucs::WorldToPlane(plane, ray3d::Vec3{ocx + majx, ocy + majy, cz + majz});
    el.majVx = static_cast<float>(major2d.x - centre2d.x);
    el.majVy = static_cast<float>(major2d.y - centre2d.y);
    el.ratio = static_cast<float>(ratio);
    st.drawing.userEllipses.push_back(el);
    st.drawing.userEllAttrs.push_back(at);
  };

  auto appendEllipseXF = [&](double cx, double cy, double majx, double majy, double ratio, double t0, double t1,
                             const EntityAttributes& at, double cz = 0.0) {
    const double a = std::hypot(majx, majy);
    if (a < 1e-12)
      return;
    const double b = ratio * a;
    // #63: this function READ like a sink and was not one — it tessellated every ellipse, so
    // ellipses lost identity on import as well as being dropped on export. A FULL ellipse now takes
    // the real store, on the same identity-vs-tessellate split `appendCircleXF` established.
    //
    // A TRIMMED ellipse used to tessellate, because `CadEllipse` had no start/end parameter to store
    // the range in (TASK-114 DEBT-1). It has one now (GitHub #520 follow-up — a tilted cut off the end
    // of a pipe IS a trimmed ellipse), so the range is kept and the entity survives the round trip.
    // A zero-length span still reads as "no range given" = a full turn, as it always did.
    double spanFull = t1 - t0;
    while (spanFull < 0.0)
      spanFull += 2.0 * kPi;
    const bool isFullTurn = (spanFull < 1e-9) || (std::fabs(spanFull - 2.0 * kPi) < 1e-6);
    if (!isFullTurn && xf.isIdentity()) {
      double ocx = 0, ocy = 0;
      xf.apply(cx, cy, &ocx, &ocy);
      UpdateCoordMag(coordMagMax, ocx, ocy);
      UpdateCoordMag(coordMagMax, ocx + a, ocy + a);
      CadEllipse el{};
      el.cx = ocx - st.drawing.worldDocumentOriginX;
      el.cy = ocy - st.drawing.worldDocumentOriginY;
      el.majVx = static_cast<float>(majx);
      el.majVy = static_cast<float>(majy);
      el.ratio = static_cast<float>(ratio);
      el.z = static_cast<float>(cz);
      el.startRad = static_cast<float>(t0);
      el.sweepRad = static_cast<float>(spanFull);
      st.drawing.userEllipses.push_back(el);
      st.drawing.userEllAttrs.push_back(at);
      return;
    }
    if (isFullTurn && xf.isIdentity()) {
      double ocx = 0, ocy = 0;
      xf.apply(cx, cy, &ocx, &ocy);
      UpdateCoordMag(coordMagMax, ocx, ocy);
      UpdateCoordMag(coordMagMax, ocx + a, ocy + a);
      CadEllipse el{};
      el.cx = ocx - st.drawing.worldDocumentOriginX;
      el.cy = ocy - st.drawing.worldDocumentOriginY;
      // Groups 11/21 are a VECTOR from the centre, not a point, so they take no origin shift.
      el.majVx = static_cast<float>(majx);
      el.majVy = static_cast<float>(majy);
      el.ratio = static_cast<float>(ratio);
      el.z = static_cast<float>(cz);  // group 30 (REQ-057), unrebased
      st.drawing.userEllipses.push_back(el);
      st.drawing.userEllAttrs.push_back(at);
      return;
    }
    const double ux = majx / a;
    const double uy = majy / a;
    const double vx = -uy;
    const double vy = ux;
    auto eval = [&](double t, double* ox, double* oy) {
      *ox = cx + a * std::cos(t) * ux + b * std::sin(t) * vx;
      *oy = cy + a * std::cos(t) * uy + b * std::sin(t) * vy;
    };
    double tt0 = t0;
    double tt1 = t1;
    while (tt1 < tt0)
      tt1 += 2.0 * kPi;
    double span = tt1 - tt0;
    if (span < 1e-9)
      span = 2.0 * kPi;
    const int nseg = std::clamp(static_cast<int>(std::ceil(span / (kPi / 32))), 8, 256);
    double ox0 = 0, oy0 = 0;
    eval(tt0, &ox0, &oy0);
    for (int s = 1; s <= nseg; ++s) {
      const double u = tt0 + span * (static_cast<double>(s) / static_cast<double>(nseg));
      double ox1 = 0, oy1 = 0;
      eval(u, &ox1, &oy1);
      appendSegXF(ox0, oy0, ox1, oy1, at);
      ox0 = ox1;
      oy0 = oy1;
    }
  };

  // \p cx,\p cy,\p cz are WORLD, already resolved out of the OCS by the caller (REQ-312); \p nx..nz
  // is the plane the circle lies in, world +Z for every flat one.
  auto appendCircleXF = [&](double cx, double cy, double rad, const EntityAttributes& at, double cz = 0.0,
                            double nx = 0.0, double ny = 0.0, double nz = 1.0) {
    if (rad <= 1e-9)
      return;
    const bool flat = DxfExtrusionIsFlat(nx, ny, nz);
    if (xf.isIdentity()) {
      double ocx = 0, ocy = 0;
      xf.apply(cx, cy, &ocx, &ocy);
      UpdateCoordMag(coordMagMax, ocx, ocy);
      UpdateCoordMag(coordMagMax, ocx + rad, ocy);
      // Group 30 (REQ-057) is unrebased; the centre X/Y rebase onto the drawing origin.
      st.drawing.pushCircle(CadCircleRecord{ocx - st.drawing.worldDocumentOriginX, ocy - st.drawing.worldDocumentOriginY, cz, rad});
      st.drawing.userCircleAttrs.push_back(at);
      PushCircleNormal(st.drawing.userCircleNormals, static_cast<float>(nx), static_cast<float>(ny),
                       static_cast<float>(nz));  // REQ-312: group 210
      return;
    }
    // Under a non-identity INSERT transform the circle loses its identity and becomes segments (see
    // appendArcXF's note). A tilted one is walked in its own plane first, so what degrades to
    // segments is the ring the file states rather than its XY shadow.
    constexpr int nseg = 64;
    const ucs::Ucs plane =
        flat ? ucs::Ucs{} : CurvePlane(cx, cy, cz, nx, ny, nz);
    for (int s = 0; s < nseg; ++s) {
      const double u0 = (kPi * 2.0) * (static_cast<double>(s) / static_cast<double>(nseg));
      const double u1 = (kPi * 2.0) * (static_cast<double>(s + 1) / static_cast<double>(nseg));
      if (flat) {
        appendSegXF(cx + rad * std::cos(u0), cy + rad * std::sin(u0), cx + rad * std::cos(u1),
                    cy + rad * std::sin(u1), at, cz, cz);  // the tessellated ring stays on its own plane
        continue;
      }
      const ray3d::Vec3 p0 = CurvePointAt(plane, rad, u0);
      const ray3d::Vec3 p1 = CurvePointAt(plane, rad, u1);
      appendSegXF(p0.x, p0.y, p1.x, p1.y, at, p0.z, p1.z);
    }
  };

  // Arcs (#63). Before TASK-114 there was no sink at all: the ARC branch parsed groups 50/51
  // correctly and then threw the identity away into 48 line segments, so an arc from Civil 3D
  // arrived as loose segments that could not be selected, trimmed or offset as the object it is.
  //
  // The identity-vs-tessellate split is `appendCircleXF`'s, deliberately reused rather than
  // reinvented: `CadArc` stores ONE radius, so a non-uniform or skewed INSERT scale produces a
  // curve it cannot represent, and degrading to segments is the honest outcome there.
  //
  // `a0` / `sweep` arrive already normalized by the caller to a CCW span in (0, 360], which is what
  // DXF guarantees. That canonicalizes direction: a clockwise arc drawn here, exported and
  // re-imported comes back as the same geometry described CCW. The shape is identical and the
  // re-export is byte-identical — only the internal sign convention settles to one form.
  // \p cx,\p cy,\p cz are WORLD, already resolved out of the OCS by the caller (REQ-312); \p a0 and
  // \p sweep are measured in the arc's own frame, which is the frame group 210 defines - so they
  // need no adjustment, only the centre does.
  auto appendArcXF = [&](double cx, double cy, double rad, double a0, double sweep,
                         const EntityAttributes& at, double cz = 0.0, double nx = 0.0, double ny = 0.0,
                         double nz = 1.0) {
    if (rad <= 1e-9)
      return;
    const bool flat = DxfExtrusionIsFlat(nx, ny, nz);
    if (xf.isIdentity()) {
      double ocx = 0, ocy = 0;
      xf.apply(cx, cy, &ocx, &ocy);
      UpdateCoordMag(coordMagMax, ocx, ocy);
      UpdateCoordMag(coordMagMax, ocx + rad, ocy);
      CadArc arc{};
      arc.cx = ocx - st.drawing.worldDocumentOriginX;
      arc.cy = ocy - st.drawing.worldDocumentOriginY;
      arc.r = rad;
      arc.startRad = static_cast<float>(a0);
      arc.sweepRad = static_cast<float>(sweep);
      arc.z = cz;  // group 30 (REQ-057), unrebased
      arc.nx = static_cast<float>(nx);  // REQ-312: group 210
      arc.ny = static_cast<float>(ny);
      arc.nz = static_cast<float>(nz);
      st.drawing.userArcs.push_back(arc);
      st.drawing.userArcAttrs.push_back(at);
      return;
    }
    constexpr int nseg = 48;
    const ucs::Ucs plane = flat ? ucs::Ucs{} : CurvePlane(cx, cy, cz, nx, ny, nz);
    for (int s = 0; s < nseg; ++s) {
      const double u0 = a0 + sweep * (static_cast<double>(s) / static_cast<double>(nseg));
      const double u1 = a0 + sweep * (static_cast<double>(s + 1) / static_cast<double>(nseg));
      if (flat) {
        appendSegXF(cx + rad * std::cos(u0), cy + rad * std::sin(u0), cx + rad * std::cos(u1),
                    cy + rad * std::sin(u1), at, cz, cz);  // the arc stays on its group-30 plane
        continue;
      }
      const ray3d::Vec3 p0 = CurvePointAt(plane, rad, u0);
      const ray3d::Vec3 p1 = CurvePointAt(plane, rad, u1);
      appendSegXF(p0.x, p0.y, p1.x, p1.y, at, p0.z, p1.z);
    }
  };

  auto hatchEmit = [&](size_t lo, size_t hi, const EntityAttributes& at) -> bool {
    bool any = false;
    size_t k = lo;
    while (k < hi) {
      if (t[k].code != 72) {
        ++k;
        continue;
      }
      const std::string edgeKind = Trim(t[k].value);
      if (edgeKind == "1") {
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        size_t kk = k + 1;
        for (; kk < hi && t[kk].code != 72 && t[kk].code != 91 && !(t[kk].code == 0); ++kk) {
          if (t[kk].code == 10)
            ParseDouble(t[kk].value, &x0);
          else if (t[kk].code == 20)
            ParseDouble(t[kk].value, &y0);
          else if (t[kk].code == 11)
            ParseDouble(t[kk].value, &x1);
          else if (t[kk].code == 21)
            ParseDouble(t[kk].value, &y1);
        }
        appendSegXF(x0, y0, x1, y1, at);
        any = true;
        k = kk;
        continue;
      }
      if (edgeKind == "2") {
        double cx = 0, cy = 0, r = 0, a0deg = 0, a1deg = 0;
        size_t kk = k + 1;
        for (; kk < hi && t[kk].code != 72 && t[kk].code != 91 && !(t[kk].code == 0); ++kk) {
          if (t[kk].code == 10)
            ParseDouble(t[kk].value, &cx);
          else if (t[kk].code == 20)
            ParseDouble(t[kk].value, &cy);
          else if (t[kk].code == 40)
            ParseDouble(t[kk].value, &r);
          else if (t[kk].code == 50)
            ParseDouble(t[kk].value, &a0deg);
          else if (t[kk].code == 51)
            ParseDouble(t[kk].value, &a1deg);
        }
        if (r > 1e-9) {
          double sweep = a1deg - a0deg;
          while (sweep < 0)
            sweep += 360.0;
          while (sweep > 360.0)
            sweep -= 360.0;
          if (sweep < 1e-6)
            sweep = 360.0;
          const double a0 = a0deg * kDegToRad;
          const double sw = sweep * kDegToRad;
          constexpr int nseg = 24;
          for (int s = 0; s < nseg; ++s) {
            const double u0 = a0 + sw * (static_cast<double>(s) / static_cast<double>(nseg));
            const double u1 = a0 + sw * (static_cast<double>(s + 1) / static_cast<double>(nseg));
            appendSegXF(cx + r * std::cos(u0), cy + r * std::sin(u0), cx + r * std::cos(u1), cy + r * std::sin(u1),
                        at);
          }
          any = true;
        }
        k = kk;
        continue;
      }
      ++k;
    }
    return any;
  };

  // Collect SOLID-fill HATCH boundary loops as filled regions (ADR-011). Each boundary path (group 92)
  // becomes one CadFilledRegion: line edges contribute their start vertex, arc edges are tessellated,
  // polyline boundaries contribute their listed vertices. Coordinates pass through the active INSERT
  // transform and are rebased to local storage, exactly like appendSegXF.
  // The boundary's 10/20 are in the hatch's OCS (group 210) at its elevation (group 30 of the header
  // point). A hatch in plan keeps its boundary as written, at that elevation; a tilted one (issue
  // #1700) is mapped to world through the Arbitrary Axis frame, and its normal turns with an INSERT.
  auto appendHatchSolidFills = [&](size_t lo, size_t hi, const EntityAttributes& at, double elev,
                                   const ray3d::Vec3& normal) {
    // Accumulate ALL boundary paths of one hatch into a single region: loop 0 outer, the rest holes.
    CadFilledRegion region;
    ucs::Ucs ocs;
    const bool tilted = !DxfExtrusionIsFlat(normal.x, normal.y, normal.z) &&
                        ucs::FromNormal({0.0, 0.0, 0.0}, normal, &ocs);
    if (tilted) {
      // A normal takes the inverse-transpose of the INSERT's plan transform, so it stays square
      // to the boundary under an unequal X/Y scale.
      const double det = xf.m00 * xf.m11 - xf.m01 * xf.m10;
      const ray3d::Vec3 n = std::fabs(det) > 1e-24
                                ? ray3d::Vec3{(xf.m11 * ocs.zAxis.x - xf.m10 * ocs.zAxis.y) / det,
                                              (-xf.m01 * ocs.zAxis.x + xf.m00 * ocs.zAxis.y) / det, ocs.zAxis.z}
                                : ocs.zAxis;
      const double len = ray3d::Length(n);
      if (len > 1e-12 && std::isfinite(len)) {
        region.nx = static_cast<float>(n.x / len);
        region.ny = static_cast<float>(n.y / len);
        region.nz = static_cast<float>(n.z / len);
      }
    }
    auto pushVertWorld = [&](double mx, double my) {
      double mz = elev;  // a hatch in plan sits at its elevation (group 30)
      if (tilted) {
        const ray3d::Vec3 w = ucs::UcsToWorld(ocs, {mx, my, elev});
        mx = w.x;
        my = w.y;
        mz = w.z;
      }
      double ox = 0, oy = 0;
      xf.apply(mx, my, &ox, &oy);
      UpdateCoordMag(coordMagMax, ox, oy);
      region.vertsXyz.push_back(ox - st.drawing.worldDocumentOriginX);
      region.vertsXyz.push_back(oy - st.drawing.worldDocumentOriginY);
      region.vertsXyz.push_back(mz);
    };
    auto endLoop = [&]() {
      // Drop a just-finished loop that has fewer than 3 vertices (degenerate).
      if (!region.loopStart.empty()) {
        const int start = region.loopStart.back();
        if (static_cast<int>(region.vertsXyz.size() / 3) - start < 3) {
          region.vertsXyz.resize(static_cast<size_t>(start) * 3);
          region.loopStart.pop_back();
        }
      }
    };
    auto beginLoop = [&]() { region.loopStart.push_back(static_cast<int>(region.vertsXyz.size() / 3)); };
    size_t k = lo;
    bool inBoundary = false;
    bool polylineBoundary = false;
    while (k < hi) {
      const int c = t[k].code;
      if (c == 0) break;  // end of entity
      if (c == 91) { ++k; continue; }  // number of boundary paths
      if (c == 92) {                   // new boundary path → new loop
        endLoop();
        beginLoop();
        inBoundary = true;
        int flags = 0;
        ParseIntFlexible(t[k].value, &flags);
        polylineBoundary = (flags & 2) != 0;
        ++k;
        continue;
      }
      // Pattern/seed/gradient data follows the boundary paths — stop collecting vertices there.
      if (c == 75 || c == 76 || c == 98 || c == 450 || c == 470) { inBoundary = false; ++k; continue; }
      if (!inBoundary) { ++k; continue; }
      if (polylineBoundary) {
        if (c == 10) {
          double x = 0, y = 0;
          ParseDouble(t[k].value, &x);
          if (k + 1 < hi && t[k + 1].code == 20)
            ParseDouble(t[k + 1].value, &y);
          pushVertWorld(x, y);
          k += 2;
          continue;
        }
        ++k;
        continue;
      }
      if (c == 72) {  // edge type within an edge-based boundary
        int et = 1;
        ParseIntFlexible(t[k].value, &et);
        size_t kk = k + 1;
        if (et == 2) {  // arc edge — tessellate (angles in degrees, group 73 = CCW flag)
          double cx = 0, cy = 0, r = 0, a0 = 0, a1 = 0;
          int ccw = 1;
          for (; kk < hi && t[kk].code != 72 && t[kk].code != 92 && t[kk].code != 97 &&
                 t[kk].code != 98 && t[kk].code != 0; ++kk) {
            const int cc = t[kk].code;
            if (cc == 10) ParseDouble(t[kk].value, &cx);
            else if (cc == 20) ParseDouble(t[kk].value, &cy);
            else if (cc == 40) ParseDouble(t[kk].value, &r);
            else if (cc == 50) ParseDouble(t[kk].value, &a0);
            else if (cc == 51) ParseDouble(t[kk].value, &a1);
            else if (cc == 73) ParseIntFlexible(t[kk].value, &ccw);
          }
          if (r > 1e-9) {
            double sweep = a1 - a0;
            if (ccw) { while (sweep < 0) sweep += 360.0; }
            else     { while (sweep > 0) sweep -= 360.0; }
            if (std::fabs(sweep) < 1e-6) sweep = ccw ? 360.0 : -360.0;
            constexpr int nseg = 24;
            for (int s = 0; s < nseg; ++s) {  // skip the final point — next edge supplies it
              const double u = (a0 + sweep * (static_cast<double>(s) / nseg)) * kDegToRad;
              pushVertWorld(cx + r * std::cos(u), cy + r * std::sin(u));
            }
          }
          k = kk;
          continue;
        }
        // Line (et == 1) and other edge types: take the edge start point (10,20).
        double x = 0, y = 0;
        for (; kk < hi && t[kk].code != 72 && t[kk].code != 92 && t[kk].code != 97 &&
               t[kk].code != 98 && t[kk].code != 0; ++kk) {
          const int cc = t[kk].code;
          if (cc == 10) ParseDouble(t[kk].value, &x);
          else if (cc == 20) ParseDouble(t[kk].value, &y);
        }
        pushVertWorld(x, y);
        k = kk;
        continue;
      }
      ++k;
    }
    endLoop();
    if (!region.loopStart.empty() && region.vertsXyz.size() >= 9) {  // >= 3 vertices × 3 floats
      st.drawing.cadFilledRegions.push_back(std::move(region));
      st.drawing.cadFilledRegionAttrs.push_back(at);
    }
  };

  // Common entity base fields — layer, linetype, ACI color index, and true-color override.
  // parse() handles group codes 8/6/62/420; makeAttr() builds EntityAttributes.
  struct EntityBase {
    std::string layer{"0"};
    std::string ltype;  // DXF group 6; empty → EntityAttributes default ByLayer
    int c62{256};
    bool has420{false};
    int rgb420{0};
    std::string plotStyleHandle;
    void parse(int code, const std::string& v) {
      if      (code ==   8) layer = v;
      else if (code ==   6) ltype = Trim(v);
      else if (code ==  62) ParseIntFlexible(v, &c62);
      else if (code == 420) has420 = ParseIntFlexible(v, &rgb420);
      else if (code == 390) plotStyleHandle = Trim(v);
    }
    EntityAttributes makeAttr(const std::unordered_map<std::string, uint32_t>& lrgb,
                              const std::unordered_map<std::string, std::string>& styles) const {
      EntityAttributes at{};
      at.layer = layer;
      at.color = EntityColorStorage(c62, has420, rgb420, layer, lrgb);
      if (!ltype.empty())
        at.linetype = CadCanonicalLinetypeNameForDxf(ltype);
      if (!plotStyleHandle.empty()) {
        const auto it = styles.find(NormalizeDxfHandle(plotStyleHandle));
        if (it != styles.end()) at.plotStyleName = it->second;
      }
      return at;
    }
  };

  struct PendingLw {
    std::string layer = "0";
    std::string ltype;
    int c62 = 256;
    bool has420 = false;
    int rgb420 = 0;
    int flags = 0;
    std::vector<double> vx;
    std::vector<double> vy;
    std::vector<double> vb;  // group 42 bulge, one per vertex (0 = the edge leaving it is straight)
  };

  // Only the exported model-space LINE/TEXT group has a definition in this coordinate frame.
  std::unordered_map<std::string, dxf_dimension::Definition> dimensionDefinitions;
  if (restoreExportedDimensions)
    dimensionDefinitions = dxf_dimension::ReadDefinitions(t, entBegin, entEnd, EntityRangeIsPaperSpace);
  size_t i = entBegin;
  while (i < entEnd) {
    if (t[i].code != 0) {
      ++i;
      continue;
    }
    const std::string& typ = t[i].value;
    size_t j = entEnd;
    collectEntityRange(i, &j);

    if (EqCiNorm(typ, "VIEWPORT")) {
      (*skippedViewport)++;
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "POLYLINE")) {
      EntityBase base;
      int flags70 = 0;
      size_t k = i + 1;
      for (; k < entEnd && t[k].code != 0; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if (c == 70) ParseIntFlexible(v, &flags70);
      }

      struct PolyVtx {
        double x = 0, y = 0, z = 0, bulge = 0;
      };
      std::vector<PolyVtx> verts;

      while (k < entEnd && t[k].code == 0 && EqCiNorm(t[k].value, "VERTEX")) {
        size_t vEnd = entEnd;
        collectEntityRange(k, &vEnd);
        PolyVtx pv{};
        for (size_t kk = k + 1; kk < vEnd; ++kk) {
          const int c = t[kk].code;
          const std::string& v = t[kk].value;
          if (c == 10)
            ParseDouble(v, &pv.x);
          else if (c == 20)
            ParseDouble(v, &pv.y);
          else if (c == 30)
            ParseDouble(v, &pv.z);  // a 3D POLYLINE gives every vertex its own elevation (REQ-057)
          else if (c == 42)
            ParseDouble(v, &pv.bulge);
        }
        verts.push_back(pv);
        k = vEnd;
      }

      size_t seqEnd = k;
      if (k < entEnd && t[k].code == 0 && EqCiNorm(t[k].value, "SEQEND"))
        collectEntityRange(k, &seqEnd);

      if (EntityRangeIsPaperSpace(t, i + 1, seqEnd)) {
        (*skippedPaper)++;
        i = seqEnd;
        continue;
      }

      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      const int nv = static_cast<int>(verts.size());
      if (nv >= 2) {
        // REQ-316 / ADR-047: bulges are stored on the polyline now (group 42 -> per-vertex bulge),
        // not tessellated into loose segments — the entity keeps its identity (REQ-053 / REQ-204).
        std::vector<ImportPolyVert> pts;
        pts.reserve(verts.size());
        for (const PolyVtx& pv : verts)
          pts.push_back(ImportPolyVert{pv.x, pv.y, pv.z, pv.bulge});
        appendPolylineXF(pts, (flags70 & 1) != 0, at);
      }

      i = seqEnd;
      continue;
    }

    if (EntityRangeIsPaperSpace(t, i + 1, j)) {
      (*skippedPaper)++;
      i = j;
      continue;
    }

    if (!dimensionDefinitions.empty() && typ == "LINE" &&
        dimensionDefinitions.count(dxf_dimension::ReadData(t, i + 1, j))) {
      i = j;
      continue;
    }
    if (!dimensionDefinitions.empty() && typ == "TEXT") {
      EntityBase base;
      std::string handle;
      for (size_t k = i + 1; k < j; ++k) {
        base.parse(t[k].code, t[k].value);
        if (t[k].code == 5)
          handle = t[k].value;
      }
      if (const auto definition = dimensionDefinitions.find(handle); definition != dimensionDefinitions.end()) {
        st.drawing.cadAnnotations.push_back(dxf_dimension::InDrawingFrame(
            definition->second.annotation, definition->second.originX - st.drawing.worldDocumentOriginX,
            definition->second.originY - st.drawing.worldDocumentOriginY));
        st.drawing.cadAnnotationAttrs.push_back(base.makeAttr(layerRgb, plotStyleNamesByHandle));
        i = j;
        continue;
      }
    }

    if (typ == "LINE") {
      EntityBase base;
      double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &x0);
        else if (c == 20) ParseDouble(v, &y0);
        else if (c == 30) ParseDouble(v, &z0);
        else if (c == 11) ParseDouble(v, &x1);
        else if (c == 21) ParseDouble(v, &y1);
        else if (c == 31) ParseDouble(v, &z1);
      }
      appendSegXF(x0, y0, x1, y1, base.makeAttr(layerRgb, plotStyleNamesByHandle), z0, z1);  // groups 30/31 (REQ-057)
      i = j;
      continue;
    }

    if (typ == "LWPOLYLINE") {
      PendingLw lw;
      double pendX = NAN;
      double lwElev = 0.0;  // DXF group 38 — the polyline's constant Z (absent → 0)
      // Group 210: the plane an LWPOLYLINE lies in. Absent means world +Z, which is every flat file.
      // Reading it is what lets a vertical or tilted polyline — every SECTION outline that is not
      // level — come back where it was written instead of projected onto XY (GitHub #521).
      double lwNx = 0.0, lwNy = 0.0, lwNz = 1.0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        if (c == 8)
          lw.layer = v;
        else if (c == 6)
          lw.ltype = Trim(v);
        else if (c == 62)
          ParseIntFlexible(v, &lw.c62);
        else if (c == 420)
          lw.has420 = ParseIntFlexible(v, &lw.rgb420);
        else if (c == 70)
          ParseIntFlexible(v, &lw.flags);
        else if (c == 38)
          ParseDouble(v, &lwElev);  // LWPOLYLINE carries ONE elevation for all vertices (REQ-057)
        else if (c == 210)
          ParseDouble(v, &lwNx);
        else if (c == 220)
          ParseDouble(v, &lwNy);
        else if (c == 230)
          ParseDouble(v, &lwNz);
        else if (c == 10) {
          ParseDouble(v, &pendX);
        } else if (c == 20) {
          double yv = 0;
          if (ParseDouble(v, &yv) && std::isfinite(pendX)) {
            lw.vx.push_back(pendX);
            lw.vy.push_back(yv);
            lw.vb.push_back(0.0);
            pendX = NAN;
          }
        } else if (c == 42 && !lw.vb.empty()) {
          ParseDouble(v, &lw.vb.back());  // group 42 trails the 10/20 pair of the vertex it bulges
        }
      }
      EntityAttributes at{};
      at.layer = lw.layer;
      at.color = EntityColorStorage(lw.c62, lw.has420, lw.rgb420, lw.layer, layerRgb);
      if (!lw.ltype.empty())
        at.linetype = CadCanonicalLinetypeNameForDxf(lw.ltype);
      const int nv = static_cast<int>(lw.vx.size());
      if (nv >= 2) {
        // REQ-316 / ADR-047: group 42 bulges are stored on the polyline (per-vertex), not
        // tessellated — the LWPOLYLINE keeps its identity and its arcs (REQ-053 / REQ-204).
        std::vector<ImportPolyVert> pts;
        pts.reserve(lw.vx.size());
        const bool lwFlat = IsFlatNormal(static_cast<float>(lwNx), static_cast<float>(lwNy),
                                         static_cast<float>(lwNz));
        bool ocsOk = true;
        for (int a = 0; a < nv; ++a) {
          const double vx = lw.vx[static_cast<size_t>(a)];
          const double vy = lw.vy[static_cast<size_t>(a)];
          if (lwFlat) {
            pts.push_back(ImportPolyVert{vx, vy, lwElev, lw.vb[static_cast<size_t>(a)]});
            continue;
          }
          // The vertices and the elevation are in the polyline's OWN plane (its OCS); the document
          // holds world coordinates, so they are mapped through the same Arbitrary Axis frame every
          // tilted ARC and CIRCLE already uses (REQ-312).
          ray3d::Vec3 w{};
          if (!DxfOcsToWorld(vx, vy, lwElev, lwNx, lwNy, lwNz, &w)) {
            ocsOk = false;  // a degenerate 210 is a malformed file: reported, not guessed at
            break;
          }
          pts.push_back(ImportPolyVert{w.x, w.y, w.z, lw.vb[static_cast<size_t>(a)]});
        }
        if (ocsOk)
          appendPolylineXF(pts, (lw.flags & 1) != 0, at,
                           lwFlat ? ray3d::Vec3{0.0, 0.0, 1.0} : ray3d::Vec3{lwNx, lwNy, lwNz});
      }
      i = j;
      continue;
    }

    if (typ == "CIRCLE") {
      EntityBase base;
      double cx = 0, cy = 0, cz = 0, rad = 0;
      // Group 210 defaults to world +Z when absent, which is what every flat DXF omits.
      double nx = 0, ny = 0, nz = 1;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &cx);
        else if (c == 20) ParseDouble(v, &cy);
        else if (c == 30) ParseDouble(v, &cz);
        else if (c == 40) ParseDouble(v, &rad);
        else if (c == 210) ParseDouble(v, &nx);   // REQ-312
        else if (c == 220) ParseDouble(v, &ny);
        else if (c == 230) ParseDouble(v, &nz);
      }
      ray3d::Vec3 w{cx, cy, cz};
      if (!DxfExtrusionIsFlat(nx, ny, nz) && !DxfOcsToWorld(cx, cy, cz, nx, ny, nz, &w)) {
        refuseDegenerateExtrusion();  // a zero-length 210: refused, not silently taken as flat (REQ-201)
        i = j;
        continue;
      }
      appendCircleXF(w.x, w.y, rad, base.makeAttr(layerRgb, plotStyleNamesByHandle), w.z, nx, ny, nz);  // group 30 (REQ-057)
      i = j;
      continue;
    }

    if (typ == "ARC") {
      EntityBase base;
      double cx = 0, cy = 0, cz = 0, rad = 0, a0deg = 0, a1deg = 0;
      double nx = 0, ny = 0, nz = 1;   // group 210 default (REQ-312)
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &cx);
        else if (c == 20) ParseDouble(v, &cy);
        else if (c == 30) ParseDouble(v, &cz);
        else if (c == 40) ParseDouble(v, &rad);
        else if (c == 50) ParseDouble(v, &a0deg);
        else if (c == 51) ParseDouble(v, &a1deg);
        else if (c == 210) ParseDouble(v, &nx);
        else if (c == 220) ParseDouble(v, &ny);
        else if (c == 230) ParseDouble(v, &nz);
      }
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      ray3d::Vec3 w{cx, cy, cz};
      if (!DxfExtrusionIsFlat(nx, ny, nz) && !DxfOcsToWorld(cx, cy, cz, nx, ny, nz, &w)) {
        refuseDegenerateExtrusion();
        i = j;
        continue;
      }
      if (rad > 1e-9) {
        float startRadF = 0.f, sweepRadF = 0.f;
        DxfArcAnglesFromDegrees(a0deg, a1deg, &startRadF, &sweepRadF);
        appendArcXF(w.x, w.y, rad, static_cast<double>(startRadF), static_cast<double>(sweepRadF), at,
                    w.z, nx, ny, nz);  // group 30 (REQ-057)
      }
      i = j;
      continue;
    }

    if (typ == "SPLINE") {
      EntityBase base;
      int flags = 0, degree = 0;
      int declaredKnots = -1, declaredCtrl = -1, declaredFit = -1;
      std::vector<double> knots, cx, cy, cz, weights, fx, fy, fz;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        double d = 0.0;
        if (c == 70) { ParseIntFlexible(v, &flags); }
        else if (c == 71) { ParseIntFlexible(v, &degree); }
        else if (c == 72) { ParseIntFlexible(v, &declaredKnots); }
        else if (c == 73) { ParseIntFlexible(v, &declaredCtrl); }
        else if (c == 74) { ParseIntFlexible(v, &declaredFit); }
        else if (c == 40 && ParseDouble(v, &d)) knots.push_back(d);
        else if (c == 10 && ParseDouble(v, &d)) cx.push_back(d);
        else if (c == 20 && ParseDouble(v, &d)) cy.push_back(d);
        else if (c == 30 && ParseDouble(v, &d)) cz.push_back(d);
        else if (c == 41 && ParseDouble(v, &d)) weights.push_back(d);
        else if (c == 11 && ParseDouble(v, &d)) fx.push_back(d);
        else if (c == 21 && ParseDouble(v, &d)) fy.push_back(d);
        else if (c == 31 && ParseDouble(v, &d)) fz.push_back(d);
      }
      bool accepted = false;
      if (degree > 0 && static_cast<size_t>(degree) < cx.size() && cy.size() == cx.size() &&
          (cz.empty() || cz.size() == cx.size()) && knots.size() == cx.size() + static_cast<size_t>(degree) + 1 &&
          (((flags & 4) == 0 && weights.empty()) || weights.size() == cx.size()) &&
          (declaredKnots < 0 || static_cast<size_t>(declaredKnots) == knots.size()) &&
          (declaredCtrl < 0 || static_cast<size_t>(declaredCtrl) == cx.size()) &&
          (declaredFit < 0 || static_cast<size_t>(declaredFit) == fx.size()) &&
          fx.size() == fy.size() && (fz.empty() || fz.size() == fx.size())) {
        CadSpline s;
        s.degree = degree;
        s.periodic = (flags & 3) != 0;
        s.knots = std::move(knots);
        for (size_t n = 0; n < cx.size(); ++n) {
          double wx = 0.0, wy = 0.0;
          xf.apply(cx[n], cy[n], &wx, &wy);
          s.ctrl.push_back({wx - st.drawing.worldDocumentOriginX, wy - st.drawing.worldDocumentOriginY,
                            cz.empty() ? 0.0 : cz[n]});
        }
        if (weights.size() == s.ctrl.size()) s.weights = std::move(weights);
        for (size_t n = 0; n < fx.size(); ++n) {
          double wx = 0.0, wy = 0.0;
          xf.apply(fx[n], fy[n], &wx, &wy);
          s.fit.push_back({wx - st.drawing.worldDocumentOriginX, wy - st.drawing.worldDocumentOriginY,
                           fz.empty() ? 0.0 : fz[n]});
        }
        if (spline::Validate(s).empty()) {
          st.drawing.cadSplines.push_back(std::move(s));
          st.drawing.cadSplineAttrs.push_back(base.makeAttr(layerRgb, plotStyleNamesByHandle));
          accepted = true;
        }
      }
      if (!accepted) {
        ++*skippedUnknown;
        if (skipCounts)
          ++(*skipCounts)["SPLINE (malformed or unsupported)"];
      }
      i = j;
      continue;
    }

    if (typ == "ELLIPSE") {
      EntityBase base;
      double cx = 0, cy = 0, cz = 0, mx = 1, my = 0, mz = 0, ratio = 0.5, t0 = 0, t1 = 2.0 * kPi;
      double enx = 0, eny = 0, enz = 1;  // group 210: the ellipse's plane (GitHub #531)
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 210) ParseDouble(v, &enx);
        else if (c == 220) ParseDouble(v, &eny);
        else if (c == 230) ParseDouble(v, &enz);
        else if (c == 10) ParseDouble(v, &cx);
        else if (c == 20) ParseDouble(v, &cy);
        else if (c == 30) ParseDouble(v, &cz);
        else if (c == 11) ParseDouble(v, &mx);
        else if (c == 21) ParseDouble(v, &my);
        else if (c == 31) ParseDouble(v, &mz);
        else if (c == 40) ParseDouble(v, &ratio);
        else if (c == 41) ParseDouble(v, &t0);
        else if (c == 42) ParseDouble(v, &t1);
      }
      if (ratio <= 1e-12) ratio = 1e-12;
      // Group 210 names the ellipse's plane and 31 gives the major axis its own Z (GitHub #531).
      // Absent or +Z is the flat case every file wrote before, byte-identical through this path.
      if (IsFlatNormal(static_cast<float>(enx), static_cast<float>(eny), static_cast<float>(enz)) &&
          std::fabs(mz) <= 1e-12) {
        appendEllipseXF(cx, cy, mx, my, ratio, t0, t1, base.makeAttr(layerRgb, plotStyleNamesByHandle), cz);  // group 30 (REQ-057)
      } else {
        appendTiltedEllipseXF(cx, cy, cz, mx, my, mz, enx, eny, enz, ratio, base.makeAttr(layerRgb, plotStyleNamesByHandle));
      }
      i = j;
      continue;
    }

    if (typ == "POINT") {
      EntityBase base;
      double px = 0, py = 0, pz = 0;
      bool isGoSurvey = false, inGoSurveyXdata = false;
      int sid = 0, slabel = 0;
      std::string sdesc, sraw;
      int nGoSurveyStrings = 0;  // how many XDATA 1000s seen; position identifies which field
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &px);
        else if (c == 20) ParseDouble(v, &py);
        else if (c == 30) ParseDouble(v, &pz);
        else if (c == 1001) { inGoSurveyXdata = (v == "GOSURVEY"); if (inGoSurveyXdata) isGoSurvey = true; }
        else if (inGoSurveyXdata && c == 1071) ParseIntFlexible(v, &sid);
        else if (inGoSurveyXdata && c == 1070) ParseIntFlexible(v, &slabel);
        else if (inGoSurveyXdata && c == 1000) {
          // Order is the discriminator (REQ-066): first 1000 = description, second = raw
          // description. A pre-REQ-066 POINT carries only the first, so sraw stays empty.
          if (nGoSurveyStrings == 0) sdesc = v;
          else if (nGoSurveyStrings == 1) sraw = v;
          ++nGoSurveyStrings;
        }
      }
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      if (isGoSurvey) {
        // REQ-023: reconstruct the survey point, applying the same INSERT transform + world-origin offset
        // used for geometry (so it lands 1:1, in precise local coords). Collected in a side buffer and
        // merged with the session's existing points after parsing rather than pushed directly.
        double wx = 0, wy = 0;
        xf.apply(px, py, &wx, &wy);
        SurveyPoint sp;
        sp.id        = sid;
        sp.easting   = wx - st.drawing.worldDocumentOriginX;
        sp.northing  = wy - st.drawing.worldDocumentOriginY;
        sp.elevation = pz;
        sp.description = sdesc;
        sp.rawDescription = sraw;  // empty for a pre-REQ-066 DXF — the documented fallback case
        sp.layer = at.layer.empty() ? std::string("0") : at.layer;
        sp.labelStyle = static_cast<SurveyPointLabelStyle>(
            std::clamp(slabel, 0, static_cast<int>(SurveyPointLabelStyle::ElevDesc)));
        if (embeddedPointsLocal)
          embeddedPointsLocal->push_back(sp);
        i = j;
        continue;
      }
      double wx = 0, wy = 0;
      xf.apply(px, py, &wx, &wy);
      CadPoint cp;
      cp.x = wx - st.drawing.worldDocumentOriginX;
      cp.y = wy - st.drawing.worldDocumentOriginY;
      cp.z = pz;
      st.drawing.cadPoints.push_back(cp);
      st.drawing.cadPointAttrs.push_back(at);
      i = j;
      continue;
    }

    if (typ == "TEXT" || typ == "ATTDEF") {
      EntityBase base;
      double x = 0, y = 0, z = 0, ax = 0, ay = 0, h = 2.5, rot = 0;
      ray3d::Vec3 textNormal{0.0, 0.0, 1.0};  // group 210 (issue #1700)
      int halign = 0, valign = 0, attrFlags = 0;
      bool haveAlign = false;
      std::string txt, styleName, attrTag, attrPrompt;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &x);
        else if (c == 20) ParseDouble(v, &y);
        else if (c == 30) ParseDouble(v, &z);
        else if (c == 210) ParseDouble(v, &textNormal.x);
        else if (c == 220) ParseDouble(v, &textNormal.y);
        else if (c == 230) ParseDouble(v, &textNormal.z);
        else if (c == 11) { ParseDouble(v, &ax); haveAlign = true; }
        else if (c == 21) { ParseDouble(v, &ay); haveAlign = true; }
        else if (c == 40) ParseDouble(v, &h);
        else if (c == 50) ParseDouble(v, &rot); // ObjectARX: AcDbText group 50 is rotation in DEGREES
        else if (c ==  7) styleName = Trim(v);
        else if (c == 72) ParseIntFlexible(v, &halign);
        else if (c == 73) ParseIntFlexible(v, &valign);
        else if (c == 74) ParseIntFlexible(v, &valign);  // ATTDEF vertical alignment
        else if (c ==  1) txt = v;
        else if (c ==  2 && typ == "ATTDEF") attrTag = Trim(v);
        else if (c == 70 && typ == "ATTDEF") ParseIntFlexible(v, &attrFlags);
        else if (c == 101 && typ == "ATTDEF") break;  // the embedded MTEXT of a multiline one
        else if (c ==  3) attrPrompt = v;
      }
      if (typ == "ATTDEF") {
        const bool useAlignPt = haveAlign && (halign != 0 || valign != 0);
        const double px = useAlignPt ? ax : x;
        const double py = useAlignPt ? ay : y;
        const AnnXf a = xfAnnotation(px, py, h, rot * kDegToRad);
        CadBlockAttrDef ad;
        ad.tag = attrTag.empty() ? std::string("TAG") : attrTag;
        ad.prompt = attrPrompt;
        ad.defaultValue = AcadTextPercentCodesToPlain(txt);
        std::string attrStyle;
        bool attrItalic = false;
        resolveStyle(styleName, &attrStyle, &ad.fontFamily, &attrItalic);
        ad.attrs = base.makeAttr(layerRgb, plotStyleNamesByHandle);
        ad.localX = static_cast<float>(a.insX);
        ad.localY = static_cast<float>(a.insY);
        ad.height = (a.plottedH > 1.e-6f) ? a.plottedH : 0.125f;
        ad.rotationRad = a.rotWorld;
        ad.invisible = (attrFlags & 1) != 0;
        ad.constant = (attrFlags & 2) != 0;
        st.importedDxfAttrDefs.push_back(std::move(ad));
        i = j;
        continue;
      }
      // %%u toggles underline; the title-block convention is a leading %%u (underline the whole string).
      auto hasUnderlineCode = [](const std::string& s) {
        for (size_t p = 0; p + 2 < s.size(); ++p)
          if (s[p] == '%' && s[p + 1] == '%' && (s[p + 2] == 'u' || s[p + 2] == 'U'))
            return true;
        return false;
      };
      const bool underline = hasUnderlineCode(txt);
      txt = AcadTextPercentCodesToPlain(txt);
      if (txt.empty()) { i = j; continue; }
      std::string styleRef, styleFont;
      bool styleItalic = false;
      resolveStyle(styleName, &styleRef, &styleFont, &styleItalic);
      // When the text is non-left/baseline aligned, group 11/21 carries the true placement point
      // (group 10/20 is then the unused first-fit point), so prefer it.
      const bool useAlignPt = haveAlign && (halign != 0 || valign != 0);
      const double px = useAlignPt ? ax : x;
      const double py = useAlignPt ? ay : y;
      const AnnXf a = xfAnnotation(px, py, h, rot * kDegToRad);
      // A model TEXT's insertion is its baseline, where DXF group 10/20 puts it (the model renderer
      // draws the glyphs up from it). A middle or top alignment point is moved down to the baseline;
      // a sheet moves its TEXT to the top-left after reading (CadPaperTextBaselineShift).
      const double worldH = h * a.scaleY;
      double baseY = a.insY;                               // valign 0 (baseline) / 1 (bottom)
      if (valign == 2)      baseY = a.insY - 0.5 * worldH;  // middle
      else if (valign == 3) baseY = a.insY - worldH;        // top
      CadAnnotation an;
      an.kind = CadAnnotation::Kind::Text;
      an.insX = static_cast<float>(a.insX);
      an.insY = static_cast<float>(baseY);
      an.plottedHeightInches = a.plottedH;
      an.rotationRad = a.rotWorld;
      an.text = txt;
      an.fontFamily = styleFont;
      an.italic = styleItalic;
      an.underline = underline;
      // REQ-044: link to the imported STYLE so editing that style ripples to this text. The DXF group-40
      // height is per-text, so it is an override (ovHeight) — a style edit changes font/italic, not height.
      an.styleName = styleRef;
      an.ovHeight = true;
      // A tilted TEXT (issue #1700): groups 10/20/30 and 50 are in its OCS, which is the text's own
      // plane frame here, so they become its plane coordinates as they are, with the same alignment
      // shift as in plan.
      double planeX = 0.0, planeY = 0.0;
      if (std::isfinite(textNormal.x) && std::isfinite(textNormal.y) && std::isfinite(textNormal.z) &&
          placeTiltedText(an, px, py, z, textNormal, &planeX, &planeY)) {
        double planeBase = planeY;
        if (valign == 2)      planeBase = planeY - 0.5 * worldH;
        else if (valign == 3) planeBase = planeY - worldH;
        an.insX = static_cast<float>(planeX);
        an.insY = static_cast<float>(planeBase);
        an.rotationRad = static_cast<float>(rot * kDegToRad);
      }
      st.drawing.cadAnnotations.push_back(an);
      st.drawing.cadAnnotationAttrs.push_back(base.makeAttr(layerRgb, plotStyleNamesByHandle));
      i = j;
      continue;
    }

    if (typ == "MTEXT") {
      EntityBase base;
      double ix = 0, iy = 0, iz = 0, h = 3, refW = 0, rot = 0, dirX = 0, dirY = 0, dirZ = 0;
      ray3d::Vec3 mtextNormal{0.0, 0.0, 1.0};  // group 210 (issue #1700)
      int attach = 1;  // 1 = top-left (DXF default)
      bool haveDir = false, haveRot = false;
      std::string txt, styleName;
      bool isSurveyLabel = false;
      // AutoCAD 2018+ (AC1032) appends an "Embedded Object" (group 101) to MTEXT — a second serialization
      // of the same text that REUSES the entity's group codes with different meanings: 10/20/30 is the
      // X-axis direction, 11/21/31 the insertion point, 40 the reference-rectangle width, 41/42/43 the
      // rectangle/extent sizes, 71/72 fixed flags. Feeding those to the entity fields overwrote the
      // insertion point with the direction vector (~1,0), read the insertion point as a direction (a
      // garbage rotation), and replaced the text height with the box width — so every label landed far
      // off the drawing at a wildly wrong size. The embedded object is a separate object per the DXF
      // spec, so skip its codes; XDATA (>= 1000) still trails it and is still read.
      bool inEmbedded = false;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        if (c == 101) { inEmbedded = true; continue; }
        if (inEmbedded) {
          if (c < 1000) continue;
          inEmbedded = false;
        }
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &ix);
        else if (c == 20) ParseDouble(v, &iy);
        else if (c == 30) ParseDouble(v, &iz);
        else if (c == 11) { ParseDouble(v, &dirX); haveDir = true; }
        else if (c == 21) { ParseDouble(v, &dirY); haveDir = true; }
        else if (c == 31) ParseDouble(v, &dirZ);
        else if (c == 210) ParseDouble(v, &mtextNormal.x);
        else if (c == 220) ParseDouble(v, &mtextNormal.y);
        else if (c == 230) ParseDouble(v, &mtextNormal.z);
        else if (c == 40) ParseDouble(v, &h);
        else if (c == 41) ParseDouble(v, &refW);
        else if (c == 50) { ParseDouble(v, &rot); haveRot = true; } // group 50 is DEGREES
        else if (c == 71) ParseIntFlexible(v, &attach);
        else if (c ==  7) styleName = Trim(v);
        else if (c == 1 || c == 3) txt += v;
        else if (c == 1001 && v == "GOSURVEY") isSurveyLabel = true;
      }
      // REQ-023: a survey-point label is regenerated from the reconstructed point;
      // skip the exported MTEXT so we don't create a duplicate/orphan annotation.
      if (isSurveyLabel) { i = j; continue; }
      txt = AcadMtextToRichWire(txt, h);  // preserve \L underline, \f font, bold/italic as rich tags
      if (txt.empty()) { i = j; continue; }
      std::string styleRef, styleFont;
      bool styleItalic = false;
      resolveStyle(styleName, &styleRef, &styleFont, &styleItalic);
      // Rotation: prefer the X-axis direction vector (group 11/21); else group 50 degrees.
      double rotModel = 0;
      if (haveDir && (std::fabs(dirX) > 1e-12 || std::fabs(dirY) > 1e-12))
        rotModel = std::atan2(dirY, dirX);
      else if (haveRot)
        rotModel = rot * kDegToRad;
      const AnnXf a = xfAnnotation(ix, iy, h, rotModel);
      // Box: width = reference width (model→world via scaleX); height from line count. Positioned by the
      // attachment point (group 71): col 0/1/2 = left/center/right, row 0/1/2 = top/middle/bottom.
      int lineCount = 1;
      for (char ch : txt)
        if (ch == '\n') ++lineCount;
      const double hWorld = static_cast<double>(a.plottedH) *
                            std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1e-6);
      const double textW = static_cast<double>(txt.size()) * hWorld * 0.62;
      double boxW = (refW > 1e-9 ? refW * a.scaleX : textW);
      if (boxW < hWorld) boxW = std::max(textW, hWorld);
      const double boxH = std::max(hWorld * 1.3, lineCount * hWorld * 1.3);
      CadAnnotation an;
      an.kind = CadAnnotation::Kind::Mtext;
      an.mtextAttach = std::clamp(attach, 1, 9);
      an.plottedHeightInches = a.plottedH;
      an.rotationRad = a.rotWorld;
      an.text = txt;
      an.fontFamily = styleFont;  // base typeface; per-run [[font:…]] tags may override
      an.italic = styleItalic;
      // REQ-044: link to the imported STYLE (font/italic ripple on a style edit); DXF group-40 height is a
      // per-text override so the imported box height is preserved.
      an.styleName = styleRef;
      an.ovHeight = true;
      // Issue #1667: the insertion is the group-71 attachment point; the frame turns with the text.
      an.insX = static_cast<float>(a.insX);
      an.insY = static_cast<float>(a.insY);
      // A tilted MTEXT (issue #1700): group 10 and the X direction (11) are in world coordinates and
      // group 210 names its plane; the insertion and direction are read in that plane.
      if (std::isfinite(mtextNormal.x) && std::isfinite(mtextNormal.y) && std::isfinite(mtextNormal.z) &&
          xf.isIdentity() && !DxfExtrusionIsFlat(mtextNormal.x, mtextNormal.y, mtextNormal.z)) {
        ucs::Ucs ocs;
        if (ucs::FromNormal({0.0, 0.0, 0.0}, mtextNormal, &ocs)) {
          const ray3d::Vec3 local{ix - st.drawing.worldDocumentOriginX, iy - st.drawing.worldDocumentOriginY, iz};
          an.nx = static_cast<float>(ocs.zAxis.x);
          an.ny = static_cast<float>(ocs.zAxis.y);
          an.nz = static_cast<float>(ocs.zAxis.z);
          an.insZ = static_cast<float>(ray3d::Dot(local, ocs.zAxis));
          const ucs::Point2D q = CadAnnotationLocalToPlane(an, local);
          an.insX = static_cast<float>(q.x);
          an.insY = static_cast<float>(q.y);
          const ray3d::Vec3 d{dirX, dirY, dirZ};
          if (haveDir && ray3d::Length(d) > 1e-12)
            an.rotationRad = static_cast<float>(std::atan2(ray3d::Dot(d, ocs.yAxis), ray3d::Dot(d, ocs.xAxis)));
          else if (haveRot)
            an.rotationRad = static_cast<float>(rot * kDegToRad);
        }
      }
      CadMtextPlaceFrame(an, static_cast<float>(boxW), static_cast<float>(boxH));
      st.drawing.cadAnnotations.push_back(an);
      st.drawing.cadAnnotationAttrs.push_back(base.makeAttr(layerRgb, plotStyleNamesByHandle));
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "DIMENSION")) {
      EntityBase base;
      double px10 = NAN, py10 = NAN, px13 = NAN, py13 = NAN, px14 = NAN, py14 = NAN,
             px15 = NAN, py15 = NAN, px16 = NAN, py16 = NAN;
      uint64_t handle = 0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if (c == 5 && nativeDimensions)
          std::from_chars(v.data(), v.data() + v.size(), handle, 16);
        if      (c == 10) ParseDouble(v, &px10);
        else if (c == 20) ParseDouble(v, &py10);
        else if (c == 13) ParseDouble(v, &px13);
        else if (c == 23) ParseDouble(v, &py13);
        else if (c == 14) ParseDouble(v, &px14);
        else if (c == 24) ParseDouble(v, &py14);
        else if (c == 15) ParseDouble(v, &px15);
        else if (c == 25) ParseDouble(v, &py15);
        else if (c == 16) ParseDouble(v, &px16);
        else if (c == 26) ParseDouble(v, &py16);
      }
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      if (nativeDimensions) {
        const auto index = nativeDimensions->indexByHandle.find(handle);
        if (index != nativeDimensions->indexByHandle.end()) {
          const auto& drawing = nativeDimensions->source.drawing;
          st.drawing.cadAnnotations.push_back(dxf_dimension::InDrawingFrame(
              drawing.cadAnnotations[index->second], drawing.worldDocumentOriginX - st.drawing.worldDocumentOriginX,
              drawing.worldDocumentOriginY - st.drawing.worldDocumentOriginY));
          st.drawing.cadAnnotationAttrs.push_back(at);
          i = j;
          continue;
        }
      }
      auto finitePair = [](double x, double y) { return std::isfinite(x) && std::isfinite(y); };
      if (finitePair(px13, py13) && finitePair(px14, py14))
        appendSegXF(px13, py13, px14, py14, at);
      else if (finitePair(px10, py10) && finitePair(px15, py15))
        appendSegXF(px10, py10, px15, py15, at);
      else if (finitePair(px10, py10) && finitePair(px16, py16))
        appendSegXF(px10, py10, px16, py16, at);
      else if (finitePair(px10, py10) && finitePair(px13, py13))
        appendSegXF(px10, py10, px13, py13, at);
      else if (finitePair(px13, py13) && finitePair(px15, py15))
        appendSegXF(px13, py13, px15, py15, at);
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "ACAD_TABLE")) {
      EntityBase base;
      double minx = 1e300, maxx = -1e300, miny = 1e300, maxy = -1e300;
      bool anyPt = false, haveX = false;
      double pendX = 0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if (c == 10 || c == 11) {
          ParseDouble(v, &pendX);
          haveX = true;
        } else if ((c == 20 || c == 21) && haveX) {
          double yv = 0;
          if (ParseDouble(v, &yv)) {
            minx = std::min(minx, pendX); maxx = std::max(maxx, pendX);
            miny = std::min(miny, yv);   maxy = std::max(maxy, yv);
            anyPt = true;
          }
          haveX = false;
        }
      }
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      if (anyPt && maxx > minx && maxy > miny && maxx - minx < 1e200 && maxy - miny < 1e200) {
        appendSegXF(minx, miny, maxx, miny, at);
        appendSegXF(maxx, miny, maxx, maxy, at);
        appendSegXF(maxx, maxy, minx, maxy, at);
        appendSegXF(minx, maxy, minx, miny, at);
      }
      i = j;
      continue;
    }

    if (typ == "HATCH") {
      EntityBase base;
      bool solid = false;
      std::string patName;
      double elev = 0.0;                        // group 30 of the header point
      ray3d::Vec3 normal{0.0, 0.0, 1.0};        // group 210, +Z when absent
      bool inHeader = true;                     // the header ends at the boundary count (91)
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 70) { int f = 0; if (ParseIntFlexible(v, &f)) solid = (f != 0); } // 70 = solid-fill flag
        else if (c ==  2) patName = Trim(v);
        else if (c == 91) inHeader = false;
        else if (inHeader && c == 30) ParseDouble(v, &elev);
        else if (inHeader && c == 210) ParseDouble(v, &normal.x);
        else if (inHeader && c == 220) ParseDouble(v, &normal.y);
        else if (inHeader && c == 230) ParseDouble(v, &normal.z);
      }
      if (!std::isfinite(elev))
        elev = 0.0;
      if (!std::isfinite(normal.x) || !std::isfinite(normal.y) || !std::isfinite(normal.z))
        normal = {0.0, 0.0, 1.0};
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      // ADR-011: a SOLID-fill hatch becomes filled region(s); a pattern hatch keeps the boundary outline.
      if (solid || EqCiStr(patName, "SOLID"))
        appendHatchSolidFills(i + 1, j, at, elev, normal);
      else
        (void)hatchEmit(i + 1, j, at);
      i = j;
      continue;
    }

    if (typ == "INSERT") {
      EntityBase base;
      std::string blk;
      double ix = 0, iy = 0, iz = 0, sx = 1, sy = 1, sz = 1, rot = 0;
      double nx = 0, ny = 0, nz = 1;
      bool has41 = false, has42 = false, has43 = false;
      int hasAttribs = 0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c ==  2) blk = Trim(v);
        else if (c == 10) ParseDouble(v, &ix);
        else if (c == 20) ParseDouble(v, &iy);
        else if (c == 30) ParseDouble(v, &iz);
        else if (c == 41) { ParseDouble(v, &sx); has41 = true; }
        else if (c == 42) { ParseDouble(v, &sy); has42 = true; }
        else if (c == 43) { ParseDouble(v, &sz); has43 = true; }
        else if (c == 66) ParseIntFlexible(v, &hasAttribs);
        else if (c == 50) ParseDouble(v, &rot);
        else if (c == 210) ParseDouble(v, &nx);
        else if (c == 220) ParseDouble(v, &ny);
        else if (c == 230) ParseDouble(v, &nz);
      }
      if (!has41) sx = 1;
      if (!has42) sy = 1;
      if (!has43) sz = 1;
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);

      if (!blockDefs || blk.empty() || insertDepth >= kMaxInsertDepth) {
        (*skippedUnknown)++;
        if (skipCounts)
          (*skipCounts)[typ]++;
        i = j;
        continue;
      }
      if (IsPaperSpaceBlockName(blk)) {
        (*skippedPaper)++;
        i = j;
        continue;
      }
      if (IsModelSpaceBlockName(blk)) {
        (*skippedUnknown)++;
        if (skipCounts)
          (*skipCounts)["INSERT *MODEL_SPACE"]++;
        i = j;
        continue;
      }

      std::pair<size_t, size_t> br = {0, 0};
      const auto itEx = blockDefs->find(blk);
      if (itEx != blockDefs->end())
        br = itEx->second;
      else {
        for (const auto& kv : *blockDefs) {
          if (EqCiStr(Trim(kv.first), Trim(blk))) {
            br = kv.second;
            break;
          }
        }
      }
      if (br.first >= br.second) {
        (*skippedUnknown)++;
        if (skipCounts)
          (*skipCounts)["INSERT ?"]++;
        i = j;
        continue;
      }

      if (preserveInsertRefs) {
        CadBlockRef ref;
        ref.defName = blk;
        ray3d::Vec3 worldInsert;
        if (!DxfOcsToWorld(ix, iy, iz, nx, ny, nz, &worldInsert) ||
            !DxfInsertRotationFromOcs(nx, ny, nz, rot * kDegToRad, &ref.xf)) {
          (*skippedUnknown)++;
          if (skipCounts)
            (*skipCounts)["INSERT (invalid extrusion)"]++;
          i = j;
          continue;
        }
        ref.xf.x = worldInsert.x - st.drawing.worldDocumentOriginX;
        ref.xf.y = worldInsert.y - st.drawing.worldDocumentOriginY;
        ref.xf.z = worldInsert.z;
        ref.xf.sx = static_cast<float>(sx);
        ref.xf.sy = static_cast<float>(sy);
        ref.xf.sz = static_cast<float>(sz);
        // The ATTRIBs that follow it up to SEQEND are its attribute values (issue #1732).
        CadBlockXform fileXf = ref.xf;
        fileXf.x = worldInsert.x;
        fileXf.y = worldInsert.y;
        while (hasAttribs != 0 && j < entEnd && t[j].code == 0 && EqCiNorm(t[j].value, "ATTRIB")) {
          size_t next = j + 1;
          CadBlockAttrValue value;
          ray3d::Vec3 at10, normal{0.0, 0.0, 1.0};
          double height = 0.0, rotDeg = 0.0;
          int flags = 0;
          bool embedded = false;  // the embedded MTEXT of a multiline one repeats these groups
          EntityBase attribBase;
          std::string style;
          for (; next < entEnd && t[next].code != 0; ++next) {
            const std::string& v = t[next].value;
            if (embedded)
              continue;
            attribBase.parse(t[next].code, v);
            switch (t[next].code) {
            case 101: embedded = true; break;
            case 7: style = Trim(v); break;
            case 70: ParseIntFlexible(v, &flags); break;
            case 1: value.value = AcadTextPercentCodesToPlain(v); break;
            case 2: value.tag = Trim(v); break;
            case 10: ParseDouble(v, &at10.x); break;
            case 20: ParseDouble(v, &at10.y); break;
            case 30: ParseDouble(v, &at10.z); break;
            case 40: ParseDouble(v, &height); break;
            case 50: ParseDouble(v, &rotDeg); break;
            case 210: ParseDouble(v, &normal.x); break;
            case 220: ParseDouble(v, &normal.y); break;
            case 230: ParseDouble(v, &normal.z); break;
            default: break;
            }
          }
          if (!value.tag.empty()) {
            std::string styleOut;
            bool italic = false;
            resolveStyle(style, &styleOut, &value.fontFamily, &italic);
            value.ownLook = true;
            value.invisible = (flags & 1) != 0;
            value.attrs = attribBase.makeAttr(layerRgb, plotStyleNamesByHandle);
            CadBlockAttrPlace(&value, fileXf, at10, normal, rotDeg * kDegToRad, height,
                              static_cast<double>(st.drawing.modelUnitsPerPlottedInch));
            ref.attributes.push_back(std::move(value));
          }
          j = next;
        }
        if (hasAttribs != 0 && j < entEnd && t[j].code == 0 && EqCiNorm(t[j].value, "SEQEND")) {
          do
            ++j;
          while (j < entEnd && t[j].code != 0);
        }
        st.drawing.cadBlockRefs.push_back(std::move(ref));
        st.drawing.cadBlockRefAttrs.push_back(at);
        i = j;
        continue;
      }

      const Affine2D ins = Affine2D::FromInsert(ix, iy, sx, sy, rot);
      const Affine2D nest = xf.compose(ins);
      ParseEntityRegion(t, br.first, br.second, st, layerRgb, plotStyleNamesByHandle, blockDefs, nest, insertDepth + 1, coordMagMax, skippedPaper,
                        skippedViewport, skippedUnknown, skipCounts, embeddedPointsLocal, textStyles,
                        degenerateExtrusionsOut);
      // Store the INSERT insertion point as a zero-length segment so snap can hit the exact
      // world coordinate — Civil 3D COGO points use INSERT entities whose center must be snap-able.
      appendSegXF(ix, iy, ix, iy, base.makeAttr(layerRgb, plotStyleNamesByHandle));
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "ENDSEC") || EqCiNorm(typ, "SECTION") || EqCiNorm(typ, "ENDBLK"))
      break;

    if (EqCiNorm(typ, "VERTEX")) {
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "BLOCK") || EqCiNorm(typ, "SEQEND")) {
      collectEntityRange(i, &j);
      i = j;
      continue;
    }

    (*skippedUnknown)++;
    if (skipCounts)
      (*skipCounts)[typ]++;
    i = j;
  }
}
