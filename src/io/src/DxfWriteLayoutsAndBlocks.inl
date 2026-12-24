// REQ-113 / issue #765: paper-space entities. One block record + BLOCK per layout (the first reuses
// the fixed *Paper_Space pair); every entity is owned by its layout's block record (group 330) and tagged
// group 67 = 1 and group 410 = the layout name. AutoCAD needs 410 to put an entity on the right sheet
// (measured: without it every paper entity landed on the first layout). LibreDWG's DXF reader rejects
// 410 on entities, which does not matter here: the app reads DXF with DxfIo's own parser.
std::string DxfPaperBlockName(size_t layoutIdx) {
  return layoutIdx == 0 ? std::string("*Paper_Space") : "*Paper_Space" + std::to_string(layoutIdx - 1);
}

bool DxfBlockXformIsFinite(const CadBlockXform& xf) {
  return std::isfinite(xf.x) && std::isfinite(xf.y) && std::isfinite(xf.z) && std::isfinite(xf.sx) &&
         std::isfinite(xf.sy) && std::isfinite(xf.sz) && std::isfinite(xf.rotX) && std::isfinite(xf.rotY) &&
         std::isfinite(xf.rotZ);
}

// Entities a layout writes. Counted by the same rule the writer uses, so the HANDSEED and the writer
// cannot drift apart (a degenerate polyline is counted but not written: a gap in handles is legal).
uint64_t DxfPaperLayoutEntityCount(const PaperLayout& L) {
  const size_t nPoly = L.paperPolyOffsets.size() > 0 ? L.paperPolyOffsets.size() - 1 : 0;
  // Issue #768: a fill is a HATCH; a multileader is written as its leader LINE segments plus its label.
  uint64_t nLeaderParts = 0;
  for (const CadMultileader& ml : L.paperMultileaders) {
    nLeaderParts += ml.pathXyz.size() / 3 + 1;
    for (const std::vector<double>& branch : ml.extraLeaderPaths)
      nLeaderParts += branch.size() / 3;
  }
  // A table is written as its outline and dividers (LINEs) plus one text per cell.
  for (const CadTable& tb : L.paperTables)
    nLeaderParts += 4 + static_cast<uint64_t>(std::max(tb.cols - 1, 0) + std::max(CadTableRowCount(tb) - 1, 0)) +
                    tb.cells.size();
  return L.paperLines.size() / 6 + L.paperCircles.size() / 3 + L.paperArcs.size() + L.paperEllipses.size() +
         nPoly + L.paperTexts.size() + L.viewports.size() +
         static_cast<uint64_t>(std::count_if(L.viewports.begin(), L.viewports.end(),
             [](const Viewport& vp) { return vp.clipBoundary.size() >= 3; })) +
         L.paperFilledRegions.size() + nLeaderParts + L.paperBlockRefs.size() +
         L.paperPoints.size() + L.paperSplines.size();
}

std::string DxfHex(uint64_t v) {
  char b[24];
  std::snprintf(b, sizeof(b), "%llX", static_cast<unsigned long long>(v));
  return b;
}

// Inserts groups 67 and 410 right after the AcDbEntity subclass marker, where AutoCAD writes them.
void DxfTagPaperSpace(std::vector<DxfOutPair>* v, const std::string& layoutName) {
  for (size_t i = 0; i < v->size(); ++i) {
    if ((*v)[i].code == 100 && (*v)[i].value == "AcDbEntity") {
      v->insert(v->begin() + static_cast<std::ptrdiff_t>(i + 1),
                {DxfOutPair{67, "1"}, DxfOutPair{410, layoutName}});
      return;
    }
  }
}

// Appends one layout's paper-space entities (REQ-113). Coordinates are paper inches and are written as
// they are: no document-origin shift, because a sheet is not in the drawing's coordinate system.
// Entity properties and paper-space ownership tags follow the same rules for primitives and INSERTs.
// \p solidCircles: a block definition's circles, which unlike a sheet's have an elevation and a plane.
void DxfAppendPaperLayoutEntities(const AppCommandState& st, const PaperLayout& L, const std::string& ownerHex,
                                  const std::unordered_map<std::string, uint32_t>& layerRgbHint,
                                  const std::unordered_map<std::string, std::string>& layerHandleHex,
                                  const std::unordered_set<std::string>& blockNames,
                                  uint64_t* nextHandle, std::vector<DxfOutPair>* out, size_t* nWritten,
                                  size_t* nBlockRefsSkipped, bool textFromTop = true,
                                  const CadBlockContent* solidCircles = nullptr) {
  constexpr double kPiD = 3.14159265358979323846;
  auto num = [](double v) { return DxfFormatDouble(v); };
  struct Common {
    std::string layer, ltype, aci, trueColor, lw, tr;
    bool hasTr = false;
  };
  auto commonOf = [&](const EntityAttributes& at) {
    Common c;
    c.layer = at.layer.empty() ? std::string("0") : at.layer;
    c.ltype = DxfExportEntityLtype6(at);
    c.aci = std::to_string(DxfNearestAciFromRgbPacked(AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu));
    uint32_t explicitRgb = 0;
    if (!at.color.empty() && at.color[0] == '#' && Hex7ToRgbPacked(at.color, &explicitRgb))
      c.trueColor = std::to_string(explicitRgb & 0xFFFFFFu);
    else if (NamedColorToRgbPacked(at.color, &explicitRgb))
      c.trueColor = std::to_string(explicitRgb & 0xFFFFFFu);
    c.lw = std::to_string(CadDxfLineweightEnum370FromMm(at.lineweightMm));
    int pack = 0;
    if (DxfTransparency440(EffectiveEntityTransparency01(at, FindLayerRowDxfExport(st, c.layer)), &pack)) {
      c.hasTr = true;
      c.tr = std::to_string(pack);
    }
    return c;
  };
  // Starts an entity: type, handle, owner, AcDbEntity, 67/410, layer, linetype, colour, lineweight.
  auto begin = [&](std::vector<DxfOutPair>& v, const char* type, const Common& c) {
    v.push_back({0, type});
    v.push_back({5, DxfHex((*nextHandle)++)});
    v.push_back({330, ownerHex});
    v.push_back({100, "AcDbEntity"});
    v.push_back({67, "1"});
    v.push_back({410, L.name});
    v.push_back({8, c.layer});
    v.push_back({6, c.ltype});
    v.push_back({62, c.aci});
    if (!c.trueColor.empty())
      v.push_back({420, c.trueColor});
    v.push_back({370, c.lw});
    if (c.hasTr)
      v.push_back({440, c.tr});
  };
  auto flat = [](std::vector<DxfOutPair>& v) {
    v.push_back({210, "0.0"});
    v.push_back({220, "0.0"});
    v.push_back({230, "1.0"});
  };
  // A CIRCLE or ARC centre and its plane. A tilted one's centre is in the OCS its normal gives (group 210).
  auto centreAndNormal = [&](std::vector<DxfOutPair>& v, const ray3d::Vec3& centre, double r, const ray3d::Vec3& normal) {
    ucs::Ucs ocs;
    const bool tilted = !IsFlatNormal(normal.x, normal.y, normal.z) && ucs::FromNormal({0.0, 0.0, 0.0}, normal, &ocs);
    const ray3d::Vec3 at = tilted ? ucs::WorldToUcs(ocs, centre) : centre;
    v.push_back({10, num(at.x)});
    v.push_back({20, num(at.y)});
    v.push_back({30, at.z == 0.0 ? std::string("0.0") : num(at.z)});
    v.push_back({40, num(r)});
    if (!tilted) {
      flat(v);
      return;
    }
    v.push_back({210, num(ocs.zAxis.x)});
    v.push_back({220, num(ocs.zAxis.y)});
    v.push_back({230, num(ocs.zAxis.z)});
  };
  auto attrAt = [](const std::vector<EntityAttributes>& a, size_t i) {
    return i < a.size() ? a[i] : EntityAttributes{};
  };
  auto flush = [&](const std::vector<DxfOutPair>& v) {
    out->insert(out->end(), v.begin(), v.end());
    ++*nWritten;
  };
  auto oneLine = [](std::string t) {
    for (char& ch : t)
      if (ch == '\r' || ch == '\n')
        ch = ' ';
    return t;
  };

  for (size_t i = 0; i + 5 < L.paperLines.size(); i += 6) {
    std::vector<DxfOutPair> v;
    begin(v, "LINE", commonOf(attrAt(L.paperLineAttrs, i / 6)));
    v.push_back({100, "AcDbLine"});
    for (int k = 0; k < 3; ++k)
      v.push_back({10 + 10 * k, num(L.paperLines[i + static_cast<size_t>(k)])});
    for (int k = 0; k < 3; ++k)
      v.push_back({11 + 10 * k, num(L.paperLines[i + 3 + static_cast<size_t>(k)])});
    flat(v);
    flush(v);
  }
  for (size_t i = 0; i + 2 < L.paperCircles.size(); i += 3) {
    std::vector<DxfOutPair> v;
    begin(v, "CIRCLE", commonOf(attrAt(L.paperCircleAttrs, i / 3)));
    v.push_back({100, "AcDbCircle"});
    centreAndNormal(v, {L.paperCircles[i], L.paperCircles[i + 1], 0.0}, L.paperCircles[i + 2], {0.0, 0.0, 1.0});
    flush(v);
  }
  for (size_t i = 0; solidCircles != nullptr && i < solidCircles->circleCount(); ++i) {
    const CadCircleRecord c = solidCircles->circle(i);
    ray3d::Vec3 normal{0.0, 0.0, 1.0};
    CircleNormalAt(solidCircles->userCircleNormals, i, &normal.x, &normal.y, &normal.z);
    std::vector<DxfOutPair> v;
    begin(v, "CIRCLE", commonOf(attrAt(solidCircles->userCircleAttrs, i)));
    v.push_back({100, "AcDbCircle"});
    centreAndNormal(v, {c.cx, c.cy, c.cz}, c.r, normal);
    flush(v);
  }
  for (size_t i = 0; i < L.paperArcs.size(); ++i) {
    const CadArc& a = L.paperArcs[i];
    const DxfArcAsWritten aw = DxfArcToWrite(a);
    std::vector<DxfOutPair> v;
    begin(v, "ARC", commonOf(attrAt(L.paperArcAttrs, i)));
    v.push_back({100, "AcDbCircle"});
    centreAndNormal(v, {a.cx, a.cy, a.z}, a.r, {a.nx, a.ny, a.nz});
    v.push_back({100, "AcDbArc"});
    v.push_back({50, aw.startDeg});
    v.push_back({51, aw.endDeg});
    flush(v);
  }
  for (size_t i = 0; i < L.paperEllipses.size(); ++i) {
    const CadEllipse& el = L.paperEllipses[i];
    const DxfEllipseAsWritten ew = DxfEllipseToWrite(el);
    std::vector<DxfOutPair> v;
    begin(v, "ELLIPSE", commonOf(attrAt(L.paperEllAttrs, i)));
    v.push_back({100, "AcDbEllipse"});
    v.push_back({10, num(el.cx)});
    v.push_back({20, num(el.cy)});
    v.push_back({30, el.z == 0.0 ? std::string("0.0") : num(el.z)});
    if (EllipseIsFlat(el)) {
      v.push_back({11, num(ew.majVx)});
      v.push_back({21, num(ew.majVy)});
      v.push_back({31, "0.0"});
      flat(v);
    } else {  // its long axis in the drawing's axes, as in model space
      const ray3d::Vec3 major = ucs::UcsVectorToWorld(CurvePlane(el), {ew.majVx, ew.majVy, 0.0});
      v.push_back({11, num(major.x)});
      v.push_back({21, num(major.y)});
      v.push_back({31, num(major.z)});
      v.push_back({210, num(el.nx)});
      v.push_back({220, num(el.ny)});
      v.push_back({230, num(el.nz)});
    }
    v.push_back({40, num(ew.ratio)});
    v.push_back({41, num(ew.from)});
    v.push_back({42, num(ew.to)});
    flush(v);
  }
  const size_t nPoly = L.paperPolyOffsets.size() > 0 ? L.paperPolyOffsets.size() - 1 : 0;
  for (size_t p = 0; p < nPoly; ++p) {
    const int a = L.paperPolyOffsets[p];
    const int b = L.paperPolyOffsets[p + 1];
    if (b - a < 2 || static_cast<size_t>(b) * 3 > L.paperPolyVerts.size())
      continue;  // degenerate: the model writer skips these too
    const Common c = commonOf(attrAt(L.paperPolyAttrs, p));
    if (PolylineIsStraight3d(L.paperPolyVerts, L.paperPolyVertsBulge, a, b)) {
      std::vector<DxfOutPair> v;
      begin(v, "POLYLINE", c);
      const std::string handle = v[1].value;
      const bool closed = p < L.paperPolyClosed.size() && L.paperPolyClosed[p] != 0;
      v.insert(v.end(), {{100, "AcDb3dPolyline"}, {66, "1"}, {10, "0.0"}, {20, "0.0"}, {30, "0.0"}, {70, closed ? "9" : "8"}});
      for (int vi = a; vi < b; ++vi) {
        const double* at = L.paperPolyVerts.data() + static_cast<size_t>(vi) * 3;
        begin(v, "VERTEX", c);
        v.insert(v.end(), {{100, "AcDbVertex"}, {100, "AcDb3dPolylineVertex"}, {10, num(at[0])}, {20, num(at[1])},
                           {30, num(at[2])}, {70, "32"}});
      }
      begin(v, "SEQEND", c);
      for (size_t k = 3; k < v.size(); ++k)  // the corners belong to the polyline
        if (v[k].code == 330) v[k].value = handle;
      flush(v);
      continue;
    }
    DxfLwPolylineRecord rec;
    rec.handleHex = DxfHex((*nextHandle)++);
    rec.ownerHandleHex = ownerHex;
    rec.layer = c.layer;
    rec.linetype = c.ltype;
    rec.colorAci = c.aci;
    rec.lineweight370 = c.lw;
    rec.hasTransparency = c.hasTr;
    rec.transparency440 = c.tr;
    rec.closed = p < L.paperPolyClosed.size() && L.paperPolyClosed[p] != 0;
    if (const double z = L.paperPolyVerts[static_cast<size_t>(a) * 3 + 2]; z != 0.0)
      rec.elevation38 = num(z);
    for (int vi = a; vi < b; ++vi) {
      rec.vertices.push_back({num(L.paperPolyVerts[static_cast<size_t>(vi) * 3]),
                              num(L.paperPolyVerts[static_cast<size_t>(vi) * 3 + 1])});
      const double bg = static_cast<size_t>(vi) < L.paperPolyVertsBulge.size() ? L.paperPolyVertsBulge[static_cast<size_t>(vi)]
                                                                             : 0.0;
      rec.bulges.push_back(bg == 0.0 ? std::string("0") : num(bg));
    }
    std::vector<DxfOutPair> v;
    DxfAppendLwPolylineRecord(rec, &v);
    DxfTagPaperSpace(&v, L.name);
    flush(v);
  }
  for (size_t si = 0; si < L.paperSplines.size(); ++si) {
    const CadSpline& s = L.paperSplines[si];
    if (!spline::Validate(s).empty())
      continue;
    const Common c = commonOf(attrAt(L.paperSplineAttrs, si));
    std::vector<DxfOutPair> v;
    begin(v, "SPLINE", c);
    v.push_back({100, "AcDbSpline"});
    v.push_back({70, std::to_string((s.periodic ? 3 : 0) | (!s.weights.empty() ? 4 : 0))});
    v.push_back({71, std::to_string(s.degree)});
    v.push_back({72, std::to_string(s.knots.size())});
    v.push_back({73, std::to_string(s.ctrl.size())});
    v.push_back({74, std::to_string(s.fit.size())});
    for (double knot : s.knots)
      v.push_back({40, num(knot)});
    for (const auto& p : s.ctrl) {
      v.push_back({10, num(p.x)});
      v.push_back({20, num(p.y)});
      v.push_back({30, num(p.z)});
    }
    if (!s.weights.empty()) {
      for (double weight : s.weights)
        v.push_back({41, num(weight)});
    }
    for (const auto& p : s.fit) {
      v.push_back({11, num(p.x)});
      v.push_back({21, num(p.y)});
      v.push_back({31, num(p.z)});
    }
    flush(v);
  }
  for (size_t pi = 0; pi < L.paperPoints.size(); ++pi) {
    const CadPoint& p = L.paperPoints[pi];
    const Common c = commonOf(attrAt(L.paperPointAttrs, pi));
    std::vector<DxfOutPair> v;
    begin(v, "POINT", c);
    v.push_back({100, "AcDbPoint"});
    v.push_back({10, num(p.x)});
    v.push_back({20, num(p.y)});
    v.push_back({30, num(p.z)});
    flat(v);
    flush(v);
  }
  const auto exactText = [](double v) {  // a normal is an angle: every digit counts (REQ-312)
    return DxfFormatDouble(static_cast<double>(v));
  };
  for (size_t i = 0; i < L.paperTexts.size(); ++i) {
    const CadAnnotation& an = L.paperTexts[i];
    const Common c = commonOf(attrAt(L.paperTextAttrs, i));
    // Paper text height is plotted inches, i.e. paper inches: no model-unit scale applies.
    const double h = static_cast<double>(an.plottedHeightInches);
    const double rotDeg = static_cast<double>(an.rotationRad) * (180.0 / kPiD);
    if (an.kind == CadAnnotation::Kind::Mtext) {
      std::vector<DxfOutPair> v;
      begin(v, "MTEXT", c);
      v.push_back({100, "AcDbMText"});
      // The insertion is the attachment point on the frame (group 71), as in model space.
      double insX = an.insX, insY = an.insY;
      if (an.boxMaxX > an.boxMinX && an.boxMaxY > an.boxMinY)
        CadMtextInsertionFromBox(an, &insX, &insY);
      const bool tilted = !textFromTop && CadAnnotationTilted(an);  // in a block definition (issue #1700)
      const ucs::Ucs plane = CadAnnotationPlaneAxes(an);
      const double rot = static_cast<double>(an.rotationRad);
      ray3d::Vec3 at{insX, insY, textFromTop ? 0.0 : static_cast<double>(an.insZ)};
      ray3d::Vec3 dir{std::cos(rot), std::sin(rot), 0.0};
      if (tilted) {
        at = CadAnnotationPlaneToLocal(an, insX, insY);
        dir = ray3d::Add(ray3d::Scale(plane.xAxis, std::cos(rot)), ray3d::Scale(plane.yAxis, std::sin(rot)));
      }
      v.push_back({10, num(at.x)});
      v.push_back({20, num(at.y)});
      v.push_back({30, num(at.z)});
      v.push_back({40, num(h)});
      v.push_back({41, num(std::max(1.0, std::fabs(static_cast<double>(an.boxMaxX - an.boxMinX))))});
      v.push_back({71, std::to_string(std::clamp(an.mtextAttach, 1, 9))});
      v.push_back({72, "0"});
      v.push_back({11, num(dir.x)});
      v.push_back({21, num(dir.y)});
      v.push_back({31, num(dir.z)});  // direction vector carries the rotation; LibreDWG rejects group 50 here
      if (tilted) {
        v.push_back({210, exactText(an.nx)});
        v.push_back({220, exactText(an.ny)});
        v.push_back({230, exactText(an.nz)});
      } else {
        flat(v);
      }
      v.push_back({1, oneLine(MtextRichFlattenToPlain(an.text))});
      flush(v);
    } else if (an.kind == CadAnnotation::Kind::Text) {
      DxfTextRecord rec;
      rec.handleHex = DxfHex((*nextHandle)++);
      rec.ownerHandleHex = ownerHex;
      rec.layer = c.layer;
      rec.linetype = c.ltype;
      rec.colorAci = c.aci;
      rec.lineweight370 = c.lw;
      rec.hasTransparency = c.hasTr;
      rec.transparency440 = c.tr;
      // DXF group 10/20 is the baseline. A sheet TEXT keeps its top-left, one height up its own Y
      // axis; a block's TEXT (textFromTop false) keeps the baseline already.
      CadAnnotation base = an;
      if (textFromTop)
        CadPaperTextBaselineShift(base, h, false);
      rec.x = num(base.insX);
      rec.y = num(base.insY);
      rec.z = textFromTop ? std::string("0.0") : num(base.insZ);
      if (!textFromTop && CadAnnotationTilted(an)) {  // its OCS is its plane's own coordinates (issue #1700)
        rec.extrusionX = exactText(an.nx);
        rec.extrusionY = exactText(an.ny);
        rec.extrusionZ = exactText(an.nz);
      }
      rec.height = num(h);
      rec.text = (an.underline ? std::string("%%u") : std::string()) + oneLine(an.text);
      rec.rotationDeg = num(rotDeg);
      std::vector<DxfOutPair> v;
      DxfAppendTextRecord(rec, &v);
      DxfTagPaperSpace(&v, L.name);
    flush(v);
  }
  }
  for (size_t ri = 0; ri < L.paperBlockRefs.size(); ++ri) {
    const CadBlockRef& ref = L.paperBlockRefs[ri];
    const bool hasDefinition = std::any_of(blockNames.begin(), blockNames.end(), [&](const std::string& name) {
      return EqCiStr(name, Trim(ref.defName));
    });
    if (!hasDefinition || !DxfBlockXformIsFinite(ref.xf)) {
      if (nBlockRefsSkipped)
        ++*nBlockRefsSkipped;
      continue;
    }
    ray3d::Vec3 insertOcs;
    double nx = 0.0, ny = 0.0, nz = 1.0, rotationRad = 0.0;
    if (!InsertToOcs(ref.xf, ref.xf.x, ref.xf.y, ref.xf.z, &insertOcs, &nx, &ny, &nz, &rotationRad)) {
      if (nBlockRefsSkipped)
        ++*nBlockRefsSkipped;
      continue;
    }
    std::vector<DxfOutPair> v;
    begin(v, "INSERT", commonOf(attrAt(L.paperBlockRefAttrs, ri)));
    v.push_back({100, "AcDbBlockReference"});
    v.push_back({2, ref.defName});
    v.push_back({10, num(insertOcs.x)});
    v.push_back({20, num(insertOcs.y)});
    v.push_back({30, num(insertOcs.z)});
    v.push_back({41, num(ref.xf.sx)});
    v.push_back({42, num(ref.xf.sy)});
    v.push_back({43, num(ref.xf.sz)});
    v.push_back({50, num(rotationRad * 180.0 / kPiD)});
    flat(v);
    v.erase(std::remove_if(v.begin(), v.end(), [](const DxfOutPair& pair) {
              return pair.code == 210 || pair.code == 220 || pair.code == 230;
            }), v.end());
    v.push_back({210, num(nx)});
    v.push_back({220, num(ny)});
    v.push_back({230, num(nz)});
    flush(v);
  }
  // Issue #768: fills as solid HATCH, one boundary path per loop (the same shape model space writes).
  for (size_t fi = 0; fi < L.paperFilledRegions.size(); ++fi) {
    const CadFilledRegion& fr = L.paperFilledRegions[fi];
    if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)
      continue;
    std::vector<DxfOutPair> v;
    begin(v, "HATCH", commonOf(attrAt(L.paperFilledRegionAttrs, fi)));
    v.push_back({100, "AcDbHatch"});
    v.push_back({10, "0.0"});
    v.push_back({20, "0.0"});
    v.push_back({30, "0.0"});
    flat(v);
    v.push_back({2, "SOLID"});
    v.push_back({70, "1"});
    v.push_back({71, "0"});
    v.push_back({91, std::to_string(fr.loopStart.size())});
    for (size_t li = 0; li < fr.loopStart.size(); ++li) {
      const int b0 = fr.loopStart[li];
      const int cnt = fr.loopCount(li);
      if (cnt < 3)
        continue;
      v.push_back({92, "3"});
      v.push_back({72, "0"});
      v.push_back({73, "1"});
      v.push_back({93, std::to_string(cnt)});
      for (int k = 0; k < cnt; ++k) {
        v.push_back({10, num(fr.vertsXyz[static_cast<size_t>(b0 + k) * 3])});
        v.push_back({20, num(fr.vertsXyz[static_cast<size_t>(b0 + k) * 3 + 1])});
      }
      v.push_back({97, "0"});
    }
    v.push_back({75, "0"});
    v.push_back({76, "1"});
    v.push_back({98, "1"});
    v.push_back({10, num(fr.vertsXyz[0])});
    v.push_back({20, num(fr.vertsXyz[1])});
    flush(v);
  }
  {
    // The sheet's own viewport: AutoCAD takes a layout's first VIEWPORT as its view of the paper, and with only
    // the model viewports there the sheet opens looking at empty space.
    EntityAttributes own;
    own.layer = "0";
    const double w = L.sheetWidthIn() * 1.05, h = L.sheetHeightIn() * 1.05;
    const double x = L.sheetWidthIn() * 0.5, y = L.sheetHeightIn() * 0.5;
    std::vector<DxfOutPair> v;
    begin(v, "VIEWPORT", commonOf(own));
    v.push_back({100, "AcDbViewport"});
    for (const auto& [code, value] : {std::pair<int, double>{10, x}, {20, y}, {30, 0.0}, {40, w}, {41, h}})
      v.push_back({code, num(value)});
    v.push_back({68, "1"});
    v.push_back({69, "1"});
    for (const auto& [code, value] : {std::pair<int, double>{12, x}, {22, y}, {16, 0.0}, {26, 0.0}, {36, 1.0},
                                      {17, 0.0}, {27, 0.0}, {37, 0.0}, {42, 50.0}, {45, h}, {51, 0.0}})
      v.push_back({code, num(value)});
    v.push_back({90, "819232"});
    flush(v);
  }
  int vpId = 2;  // id 1 is the sheet's own viewport, above
  for (const Viewport& gv : L.viewports) {
    std::string clipBoundaryHandle;
    if (gv.clipBoundary.size() >= 3) {
      clipBoundaryHandle = DxfHex(*nextHandle);
      Common hiddenBoundary;
      hiddenBoundary.layer = "0";
      hiddenBoundary.ltype = "BYLAYER";
      hiddenBoundary.aci = "256";
      hiddenBoundary.lw = "-1";
      std::vector<DxfOutPair> boundary;
      begin(boundary, "LWPOLYLINE", hiddenBoundary);
      boundary.push_back({60, "1"}); // clipping support geometry is invisible as a paper entity
      boundary.push_back({100, "AcDbPolyline"});
      boundary.push_back({90, std::to_string(gv.clipBoundary.size())});
      boundary.push_back({70, "1"});
      boundary.push_back({38, "0.0"});
      for (const Viewport::ClipVertex& point : gv.clipBoundary) {
        boundary.push_back({10, num(point.xIn)});
        boundary.push_back({20, num(point.yIn)});
        if (point.bulge != 0.0)
          boundary.push_back({42, num(point.bulge)});
      }
      flat(boundary);
      flush(boundary);
    }
    EntityAttributes la;
    la.layer = gv.layer;
    std::vector<DxfOutPair> v;
    begin(v, "VIEWPORT", commonOf(la));
    v.push_back({100, "AcDbViewport"});
    v.push_back({10, num(gv.paperXIn + gv.paperWIn * 0.5)});
    v.push_back({20, num(gv.paperYIn + gv.paperHIn * 0.5)});
    v.push_back({30, "0.0"});
    v.push_back({40, num(gv.paperWIn)});
    v.push_back({41, num(gv.paperHIn)});
    v.push_back({68, gv.on ? "1" : "0"});  // on / off
    v.push_back({69, std::to_string(vpId++)});
    if (!clipBoundaryHandle.empty())
      v.push_back({340, clipBoundaryHandle});
    const double cx = gv.modelCenterX;  // already world coordinates
    const double cy = gv.modelCenterY;
    v.push_back({12, num(cx)});
    v.push_back({22, num(cy)});
    {
      // Issue #768: the camera as VIEWDIR (target -> camera); plan view is (0, 0, 1).
      const double az = static_cast<double>(gv.camAzimuthDeg) * (kPiD / 180.0);
      const double el = static_cast<double>(gv.camElevationDeg) * (kPiD / 180.0);
      v.push_back({16, num(-std::sin(az) * std::cos(el))});
      v.push_back({26, num(-std::cos(az) * std::cos(el))});
      v.push_back({36, num(std::sin(el))});
    }
    v.push_back({17, num(cx)});
    v.push_back({27, num(cy)});
    v.push_back({37, "0.0"});
    v.push_back({42, "50.0"});
    v.push_back({45, num(static_cast<double>(gv.paperHIn) * static_cast<double>(gv.safeScale()))});
    v.push_back({51, num(static_cast<double>(gv.camRollDeg) * (kPiD / 180.0))});  // view twist
    // VIEWPORT status flags: 2048 = hide from plotting, 16384 = display locked, 32768 = on,
    // 65536 = nonrectangular clipping enabled.
    const bool hasNonrectangularClip = !clipBoundaryHandle.empty();
    v.push_back({90, std::to_string(32 | (gv.hidePlot ? 2048 : 0) | (gv.locked ? 16384 : 0) |
                                      (gv.on ? 32768 : 0) | (hasNonrectangularClip ? 65536 : 0))});
    for (const std::string& frozen : gv.frozenLayers) {
      const auto it = layerHandleHex.find(frozen);
      if (it != layerHandleHex.end())
        v.push_back({331, it->second});  // frozen layer in this viewport
    }
    flush(v);
  }
  // Issue #768: DXF has no multileader writer, so each one is written as its leader LINEs plus its label
  // text. The content and position survive; the multileader identity does not (reported by the caller).
  if (!L.paperMultileaders.empty() || !L.paperTables.empty()) {
    PaperLayout parts;
    parts.name = L.name;
    for (size_t ti = 0; ti < L.paperTables.size(); ++ti) {
      const CadTable& tb = L.paperTables[ti];
      const EntityAttributes at = attrAt(L.paperTableAttrs, ti);
      auto seg = [&](double ax, double ay, double bx, double by) {
        parts.paperLines.insert(parts.paperLines.end(), {ax, ay, 0.0, bx, by, 0.0});
        parts.paperLineAttrs.push_back(at);
      };
      double cx[4], cy[4];
      for (int c = 0; c < 4; ++c)
        CadTableWorldCorner(tb, c, &cx[c], &cy[c]);
      for (int c = 0; c < 4; ++c)
        seg(cx[c], cy[c], cx[(c + 1) % 4], cy[(c + 1) % 4]);
      const double tw = std::max<double>(tb.width, 1.0e-3), th = std::max<double>(tb.height, 1.0e-3);
      const int rows = CadTableRowCount(tb);
      for (int c = 1; c < tb.cols; ++c) {
        double ax, ay, bx, by;
        const double lx = tw * static_cast<double>(c) / static_cast<double>(tb.cols);
        CadTableLocalToWorld(tb, lx, 0.0, &ax, &ay);
        CadTableLocalToWorld(tb, lx, th, &bx, &by);
        seg(ax, ay, bx, by);
      }
      for (int r = 1; r < rows; ++r) {
        double ax, ay, bx, by;
        const double ly = th * static_cast<double>(r) / static_cast<double>(rows);
        CadTableLocalToWorld(tb, 0.0, ly, &ax, &ay);
        CadTableLocalToWorld(tb, tw, ly, &bx, &by);
        seg(ax, ay, bx, by);
      }
      std::vector<CadTableCellRect> cells;
      CadTableLayoutWorldCells(tb, &cells);
      for (size_t ci = 0; ci < cells.size() && ci < tb.cells.size(); ++ci) {
        if (tb.cells[ci].empty())
          continue;
        CadAnnotation cell;
        cell.kind = CadAnnotation::Kind::Text;
        cell.text = tb.cells[ci];
        cell.fontFamily = tb.fontFamily;
        cell.plottedHeightInches = tb.plottedHeightInches;
        const CadTableCellRect local = CadTableLocalCellRect(tb, static_cast<int>(ci));
        if (local.x1 <= local.x0 || local.y1 <= local.y0)
          continue;
        CadTableCellPlanTextTop(tb, local, 0.02, &cell.insX, &cell.insY, &cell.rotationRad);
        parts.paperTexts.push_back(std::move(cell));
        parts.paperTextAttrs.push_back(at);
      }
    }
    for (size_t mi = 0; mi < L.paperMultileaders.size(); ++mi) {
      const CadMultileader& ml = L.paperMultileaders[mi];
      const EntityAttributes at = attrAt(L.paperMultileaderAttrs, mi);
      auto addPath = [&](const std::vector<double>& pts) {
        for (size_t k = 0; k + 5 < pts.size(); k += 3) {
          parts.paperLines.insert(parts.paperLines.end(), {pts[k], pts[k + 1], 0.0, pts[k + 3], pts[k + 4], 0.0});
          parts.paperLineAttrs.push_back(at);
        }
      };
      addPath(ml.pathXyz);
      for (const std::vector<double>& branch : ml.extraLeaderPaths)
        addPath(branch);
      parts.paperTexts.push_back(ml.label);
      parts.paperTextAttrs.push_back(at);
    }
    static const std::unordered_set<std::string> noBlockNames;
    DxfAppendPaperLayoutEntities(st, parts, ownerHex, layerRgbHint, layerHandleHex, noBlockNames, nextHandle, out,
                                 nWritten, nullptr);
  }
}

// Reuse the paper primitive writer for the two-dimensional geometry that block definitions own.
// BLOCK entities have the same local coordinate tuples as a sheet but no group 67/410 tags.
std::vector<DxfOutPair> DxfBlockDefinitionEntityPairs(const AppCommandState& st,
                                                      const CadBlockDefinition& def,
                                                      const std::string& ownerHex,
                                                      const std::unordered_map<std::string, uint32_t>& layerRgbHint,
                                                      const std::unordered_map<std::string, std::string>& layerHandleHex,
                                                      const std::unordered_set<std::string>& nestedBlockNames,
                                                      uint64_t* nextHandle, size_t* unsupportedCount) {
  PaperLayout block;
  block.name = "";
  const CadBlockContent& src = def.content;
  block.paperLines = src.userLinesFlat;
  block.paperLineAttrs = src.userLineAttrs;
  block.paperArcs = src.userArcs;
  block.paperArcAttrs = src.userArcAttrs;
  block.paperEllipses = src.userEllipses;
  block.paperEllAttrs = src.userEllAttrs;
  block.paperPolyOffsets = src.userPolylineOffsets;
  block.paperPolyVerts = src.userPolylineVerts;
  block.paperPolyVertsBulge = src.userPolylineVertsBulge;
  block.paperPolyClosed = src.userPolylineClosed;
  block.paperPolyAttrs = src.userPolylineAttrs;
  block.paperTexts = src.cadAnnotations;
  for (CadAnnotation& an : block.paperTexts)  // the sheet writer writes plotted inches; a block is in drawing units
    an.plottedHeightInches = CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch);
  block.paperTextAttrs = src.cadAnnotationAttrs;
  for (size_t i = 0; i < src.cadFilledRegions.size(); ++i) {
    const CadFilledRegion& fill = src.cadFilledRegions[i];
    bool flat = hatchgeom::IsFlat(fill);
    for (size_t k = 2; k < fill.vertsXyz.size(); k += 3)
      flat = flat && std::fabs(fill.vertsXyz[k]) <= 1e-6;
    if (!flat || !fill.isSolid()) {
      ++*unsupportedCount;  // the sheet writer writes flat solid fills
      continue;
    }
    block.paperFilledRegions.push_back(fill);
    block.paperFilledRegionAttrs.push_back(i < src.cadFilledRegionAttrs.size() ? src.cadFilledRegionAttrs[i]
                                                                              : EntityAttributes{});
  }
  block.paperBlockRefs.reserve(src.nested.size());
  for (const CadBlockNested& nested : src.nested) {
    const bool isAllowed = std::any_of(nestedBlockNames.begin(), nestedBlockNames.end(),
                                       [&](const std::string& name) { return EqCiStr(name, Trim(nested.defName)); });
    if (!isAllowed || !DxfBlockXformIsFinite(nested.xf))
      continue;
    CadBlockRef ref;
    ref.defName = nested.defName;
    ref.xf = nested.xf;
    ref.visState = nested.visState;
    block.paperBlockRefs.push_back(std::move(ref));
    block.paperBlockRefAttrs.push_back(nested.attrs);
  }
  std::vector<DxfOutPair> pairs;
  size_t written = 0;
  size_t skippedNestedRefs = 0;
  DxfAppendPaperLayoutEntities(st, block, ownerHex, layerRgbHint, layerHandleHex, nestedBlockNames, nextHandle, &pairs,
                               &written, &skippedNestedRefs, /*textFromTop=*/false, &src);
  pairs.erase(std::remove_if(pairs.begin(), pairs.end(), [](const DxfOutPair& p) {
                return (p.code == 67 || p.code == 410) &&
                       (p.code != 410 || p.value.empty());
              }), pairs.end());
  if (!src.cadMeshes.empty() || !src.cadSolids.empty())
    *unsupportedCount += src.cadMeshes.size() + src.cadSolids.size();
  *unsupportedCount += skippedNestedRefs;
  return pairs;
}
