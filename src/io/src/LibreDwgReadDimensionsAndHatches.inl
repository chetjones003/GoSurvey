// A 2-line angular DIMENSION as the vertex, extension points and arc point of a 3-point one: the angle its arc
// point lies in. An extension point sits on the arc where the arc meets its line. False when the lines are parallel.
bool TwoLineAngularAsThreePoint(const Dwg_Entity_DIMENSION_ANG2LN& dim, BITCODE_3BD* vertex, BITCODE_3BD* ext1,
                                BITCODE_3BD* ext2) {
  // Group 13-14 is the first line, 15-10 the second (LibreDWG's xline2end), 16 the arc point (its def_pt).
  const BITCODE_3BD &a0 = dim.xline1start_pt, &a1 = dim.xline1end_pt, &b0 = dim.xline2start_pt, &b1 = dim.xline2end_pt;
  const double ux = a1.x - a0.x, uy = a1.y - a0.y, vx = b1.x - b0.x, vy = b1.y - b0.y;
  const double lu = std::hypot(ux, uy), lv = std::hypot(vx, vy), cross = ux * vy - uy * vx;
  if (!(lu > 1e-9) || !(lv > 1e-9) || !(std::fabs(cross) > 1e-9 * lu * lv)) return false;
  const double t = ((b0.x - a0.x) * vy - (b0.y - a0.y) * vx) / cross;
  *vertex = {a0.x + t * ux, a0.y + t * uy, a0.z};
  const double px = dim.def_pt.x - vertex->x, py = dim.def_pt.y - vertex->y, radius = std::hypot(px, py);
  if (!(radius > 1e-9)) return false;
  const auto extension = [&](const BITCODE_3BD& p0, const BITCODE_3BD& p1, double dx, double dy) {
    const double s0 = (p0.x - vertex->x) * dx + (p0.y - vertex->y) * dy, s1 = (p1.x - vertex->x) * dx + (p1.y - vertex->y) * dy;
    double along = std::clamp(radius, std::min(s0, s1), std::max(s0, s1));
    if (!(along > 1e-9)) along = radius;  // the line lies wholly on the vertex's other side
    return BITCODE_3BD{vertex->x + along * dx, vertex->y + along * dy, a0.z};
  };
  const double su = (px * vy - py * vx) * cross < 0.0 ? -1.0 : 1.0, sv = (ux * py - uy * px) * cross < 0.0 ? -1.0 : 1.0;
  *ext1 = extension(a0, a1, su * ux / lu, su * uy / lu);
  *ext2 = extension(b0, b1, sv * vx / lv, sv * vy / lv);
  return true;
}

// The dimension variables GoSurvey keeps per dimension, by the number AutoCAD's "DSTYLE" list gives them.
constexpr int kDimClrD = 176, kDimClrE = 177, kDimClrT = 178, kDimADec = 179, kDimAUnit = 275;

// A DIMENSION's own settings over its style: the "DSTYLE" list of (variable, value) pairs in its ACAD XDATA.
CadDimOverrides ReadDimensionOverrides(Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  CadDimOverrides own;
  const BITCODE_H acad = ent != nullptr && ent->eed != nullptr ? dwg_find_tablehandle(dwg, "ACAD", "APPID") : nullptr;
  if (acad == nullptr)
    return own;
  bool inAcad = false;
  BITCODE_BL i = 0;
  for (; i < ent->num_eed; ++i) {
    if (ent->eed[i].size != 0)  // the first value of each application's data
      inAcad = ent->eed[i].handle.value == acad->absolute_ref;
    std::string s;
    if (inAcad && GosurveyEedCode0String(ent->eed[i].data, &s) && s == "DSTYLE")
      break;
  }
  const auto isShort = [&](BITCODE_BL at) { return ent->eed[at].data != nullptr && ent->eed[at].data->code == 70; };
  const auto color = [](int aci) { return libredwgcad_detail::ColorToStorage(aci, 0, 0); };
  for (i += 2; i + 1 < ent->num_eed && isShort(i) && ent->eed[i].size == 0; i += 2) {  // past "DSTYLE" and "{"
    if (!isShort(i + 1))
      continue;  // a size, name or handle: not one GoSurvey keeps per dimension
    const int value = static_cast<std::int16_t>(ent->eed[i + 1].data->u.eed_70.rs);
    switch (ent->eed[i].data->u.eed_70.rs) {
      case kDimClrD: own.dimLineColor = color(value); break;
      case kDimClrE: own.extLineColor = color(value); break;
      case kDimClrT: own.textColor = color(value); break;
      case kDimADec: own.angularPrecision = std::clamp(value, -1, 8); break;
      case kDimAUnit: own.angularUnit = value >= 0 && value <= 4 ? value : -1; break;
      default: break;
    }
  }
  return own;
}

// REQ-366 statement 3: Aligned / Linear (rotated or orthogonal) / 3-point Angular read back into
// the matching CadAnnotation::Kind, points and measured value from the DIMENSION's OWN fields (not
// the *D block). Returns false if the geometry is degenerate (e.g. coincident extension points),
// in which case the caller falls back to importing the block's drawn geometry like any unsupported
// subtype, rather than dropping the dimension silently.
bool ImportSupportedDimension(AppCommandState& st, Dwg_Data* dwg, const Xf2& xf, Dwg_Object_Type ty,
                              const Dwg_DIMENSION_common* common, const BITCODE_3BD* xline1,
                              const BITCODE_3BD* xline2, const BITCODE_3BD* centerOrDefPt,
                              double dimRotation, const EntityAttributes& at,
                              const Dwg_Object_Entity* ownerEnt, bool topLevelModel) {
  if (common == nullptr)
    return false;
  CadAnnotation a{};
  a.insZ = common->elevation;
  a.rotationRad = common->text_rotation;
  // A linear or aligned DIMENSION in a tilted plane (issue #1700), read at the top level of model
  // space: its points (groups 13, 14, 10) are world points and its text point (11) is in the OCS of
  // group 210. They are read in that plane's coordinates, written back here as if in plan (plus the
  // document origin, which the plan reading below takes off), so the plan reading applies unchanged.
  BITCODE_3BD tiltX1{}, tiltX2{}, tiltDef{}, tiltArc{};
  BITCODE_2RD tiltText{};
  const BITCODE_3BD* arcPtIn = &common->def_pt;  // an angular dimension's arc point (group 10)
  const BITCODE_2RD* textMidIn = &common->text_midpt;
  const ray3d::Vec3 dn{common->extrusion.x, common->extrusion.y, common->extrusion.z};
  ucs::Ucs docs;
  if (topLevelModel && xf.isIdentity() &&
      (ty == DWG_TYPE_DIMENSION_ALIGNED || ty == DWG_TYPE_DIMENSION_LINEAR || ty == DWG_TYPE_DIMENSION_ANG3PT) &&
      xline1 != nullptr && xline2 != nullptr && centerOrDefPt != nullptr && std::isfinite(dn.x) &&
      std::isfinite(dn.y) && std::isfinite(dn.z) &&
      !IsFlatNormal(dn.x, dn.y, dn.z) &&
      ucs::FromNormal({0.0, 0.0, 0.0}, dn, &docs)) {
    const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
    const auto toPlane = [&](const BITCODE_3BD& w, BITCODE_3BD* out) {
      const ray3d::Vec3 q = ucs::WorldToUcs(docs, {w.x - ox, w.y - oy, w.z});
      *out = {q.x + ox, q.y + oy, q.z};
    };
    toPlane(*xline1, &tiltX1);
    toPlane(*xline2, &tiltX2);
    toPlane(*centerOrDefPt, &tiltDef);
    toPlane(common->def_pt, &tiltArc);
    arcPtIn = &tiltArc;
    const ray3d::Vec3 tw = ucs::UcsToWorld(docs, {common->text_midpt.x, common->text_midpt.y, common->elevation});
    BITCODE_3BD tp{};
    toPlane({tw.x, tw.y, tw.z}, &tp);
    tiltText = {tp.x, tp.y};
    textMidIn = &tiltText;
    xline1 = &tiltX1;
    xline2 = &tiltX2;
    centerOrDefPt = &tiltDef;
    a.nx = docs.zAxis.x;
    a.ny = docs.zAxis.y;
    a.nz = docs.zAxis.z;
    a.insZ = tiltDef.z;
  }
  if (common->dimstyle != nullptr) {
    Dwg_Object* styleObject = dwg_resolve_handle_silent(dwg, common->dimstyle->absolute_ref);
    if (styleObject != nullptr && styleObject->fixedtype == DWG_TYPE_DIMSTYLE && styleObject->tio.object &&
        styleObject->tio.object->tio.DIMSTYLE)
      a.dimensionStyleName = FromT(dwg, styleObject->tio.object->tio.DIMSTYLE->name);
  }
  // Text along its line reads upright in the UCS the dimension was drawn in, whose X axis group 51 gives (negated).
  const double ucsX = std::isfinite(common->horiz_dir) && a.nz == 1.0 && xf.isIdentity() ? -common->horiz_dir : 0.0;
  const auto alongLine = [&](double angle) { return ucsX + CadDimReadableTextRotation(angle - ucsX); };
  double tmx = 0.0, tmy = 0.0;
  xf.apply(textMidIn->x, textMidIn->y, &tmx, &tmy);
  a.insX = tmx - st.drawing.worldDocumentOriginX;
  a.insY = tmy - st.drawing.worldDocumentOriginY;
  a.dimTextUserPlaced = true;  // issue #1676: keep the file's text position as drawn
  // Text somebody moved with "add leader" stands on its landing: only the drawn block says where.
  if ((common->flag1 & 1) == 0 && xf.isIdentity() && common->block != nullptr && a.nz == 1.0) {
    Dwg_Object* block = dwg_resolve_handle_silent(dwg, common->block->absolute_ref);
    for (Dwg_Object* e = block ? get_first_owned_entity(block) : nullptr; e != nullptr; e = get_next_owned_entity(block, e))
      if (e->fixedtype == DWG_TYPE_MTEXT && e->tio.entity->tio.MTEXT->attachment == 5) {
        a.insX = e->tio.entity->tio.MTEXT->ins_pt.x - st.drawing.worldDocumentOriginX;
        a.insY = e->tio.entity->tio.MTEXT->ins_pt.y - st.drawing.worldDocumentOriginY;
        break;
      }
  }
  if (ty == DWG_TYPE_DIMENSION_ALIGNED || ty == DWG_TYPE_DIMENSION_LINEAR) {
    if (xline1 == nullptr || xline2 == nullptr)
      return false;
    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    xf.apply(xline1->x, xline1->y, &x1, &y1);
    xf.apply(xline2->x, xline2->y, &x2, &y2);
    a.dimExt1X = x1 - st.drawing.worldDocumentOriginX;
    a.dimExt1Y = y1 - st.drawing.worldDocumentOriginY;
    a.dimExt2X = x2 - st.drawing.worldDocumentOriginX;
    a.dimExt2Y = y2 - st.drawing.worldDocumentOriginY;
    if (ty == DWG_TYPE_DIMENSION_ALIGNED) {
      a.kind = CadAnnotation::Kind::DimAligned;
      const double vx = a.dimExt2X - a.dimExt1X, vy = a.dimExt2Y - a.dimExt1Y;
      const double len = std::hypot(vx, vy);
      if (len < 1e-8)
        return false;
      const double n0x = -vy / len, n0y = vx / len;
      double dpx = 0, dpy = 0;
      if (centerOrDefPt != nullptr)
        xf.apply(centerOrDefPt->x, centerOrDefPt->y, &dpx, &dpy);
      dpx -= st.drawing.worldDocumentOriginX;
      dpy -= st.drawing.worldDocumentOriginY;
      const double cmx = 0.5 * (a.dimExt1X + a.dimExt2X), cmy = 0.5 * (a.dimExt1Y + a.dimExt2Y);
      a.dimSignedOffset = (dpx - cmx) * n0x + (dpy - cmy) * n0y;
      // The label follows the dimension line, as the DIM commands set it (DIMTIH may still turn it level).
      double gx1 = 0, gy1 = 0, gx2 = 0, gy2 = 0, gtx = 0, gty = 0, gnx = 0, gny = 0, gmeas = 0;
      if (CadDimAlignedGeometry(a, &gx1, &gy1, &gx2, &gy2, &gtx, &gty, &gnx, &gny, &gmeas))
        a.rotationRad = alongLine(std::atan2(gty, gtx));
    } else {
      a.kind = CadAnnotation::Kind::DimLinear;
      // AutoCAD's rotated linear dimension: the dimension line's angle (group 50), turned through
      // the insert it sits in (rotation and mirror), as its points are.
      if (!std::isfinite(dimRotation))
        return false;  // a corrupt angle: the *D block is exploded instead
      double ox = 0, oy = 0, ux = 0, uy = 0;
      xf.apply(0.0, 0.0, &ox, &oy);
      xf.apply(std::cos(dimRotation), std::sin(dimRotation), &ux, &uy);
      a.dimLinearRotationRad = CadDimLinearNormalizedAngle(std::atan2(uy - oy, ux - ox));
      double dpx = 0, dpy = 0;
      if (centerOrDefPt != nullptr)
        xf.apply(centerOrDefPt->x, centerOrDefPt->y, &dpx, &dpy);
      dpx -= st.drawing.worldDocumentOriginX;
      dpy -= st.drawing.worldDocumentOriginY;
      const double cmx = 0.5 * (a.dimExt1X + a.dimExt2X), cmy = 0.5 * (a.dimExt1Y + a.dimExt2Y);
      double lux = 1.0, luy = 0.0;
      CadDimLinearAxis(a.dimLinearRotationRad, &lux, &luy);
      a.dimSignedOffset = (dpx - cmx) * -luy + (dpy - cmy) * lux;
      double gx1 = 0, gy1 = 0, gx2 = 0, gy2 = 0, gtx = 0, gty = 0, gnx = 0, gny = 0;
      double gmeas = 0.0;
      if (!CadDimLinearGeometry(a, &gx1, &gy1, &gx2, &gy2, &gtx, &gty, &gnx, &gny, &gmeas))
        return false;  // no measurable span along the stored angle
      a.rotationRad = alongLine(std::atan2(gty, gtx));
    }
  } else if (ty == DWG_TYPE_DIMENSION_ANG3PT) {
    if (centerOrDefPt == nullptr || xline1 == nullptr || xline2 == nullptr)
      return false;
    a.kind = CadAnnotation::Kind::DimAngular;
    double vx = 0, vy = 0;
    xf.apply(centerOrDefPt->x, centerOrDefPt->y, &vx, &vy);
    a.dimAngVertexX = vx - st.drawing.worldDocumentOriginX;
    a.dimAngVertexY = vy - st.drawing.worldDocumentOriginY;
    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    xf.apply(xline1->x, xline1->y, &x1, &y1);
    xf.apply(xline2->x, xline2->y, &x2, &y2);
    a.dimExt1X = x1 - st.drawing.worldDocumentOriginX;
    a.dimExt1Y = y1 - st.drawing.worldDocumentOriginY;
    a.dimExt2X = x2 - st.drawing.worldDocumentOriginX;
    a.dimExt2Y = y2 - st.drawing.worldDocumentOriginY;
    double dpx = 0, dpy = 0;
    xf.apply(arcPtIn->x, arcPtIn->y, &dpx, &dpy);
    dpx -= st.drawing.worldDocumentOriginX;
    dpy -= st.drawing.worldDocumentOriginY;
    a.dimSignedOffset = std::hypot(dpx - a.dimAngVertexX, dpy - a.dimAngVertexY);
    if (a.dimSignedOffset < 1e-6)
      return false;
    CadDimAngularMeasureSideOf(&a, dpx, dpy);
  } else {
    return false;
  }
  a.dimOverrides = ReadDimensionOverrides(dwg, ownerEnt);
  const AngleDisplaySettings angle = CadAngleDisplaySettings(st);
  CadDimRefreshMeasurementText(&a, CadDimensionStyleForAnnotation(st, a), angle);
  // A user-overridden DIMENSION text (DXF 1) takes priority over the geometry-derived label
  // above, matching what AutoCAD itself shows for the entity.
  if (common->user_text != nullptr) {
    // MTEXT contents, like any AutoCAD dimension text: "\A1;90\U+00B001'33"" shows as 90°01'33".
    const std::string userText = AcadMtextToRichWire(FromT(dwg, common->user_text));
    if (!userText.empty() && userText != "<>") a.dimensionTextOverride = userText;
    if (!userText.empty() && userText != "<>")  // AutoCAD's "use the measured value" placeholder
      a.text = userText;
  }
  if (ownerEnt != nullptr) {
    a.annotative = ImportEedMarksAnnotative(dwg, ownerEnt);
    ImportAnnotativeVisibilityFromEntityEed(ownerEnt, &a.annotativeVisibleScaleNames);
    DwgImportAnnotativeScaleNames(dwg, ownerEnt, &a.annotativeVisibleScaleNames);
    a.annotative = a.annotative || !a.annotativeVisibleScaleNames.empty();
  }
  st.drawing.cadAnnotations.push_back(a);
  st.drawing.cadAnnotationAttrs.push_back(at);
  return true;
}

// REQ-170 / issue #608: map a decoded HATCH boundary into CadFilledRegion (solid or pattern).
bool ImportHatchEntity(AppCommandState& st, Dwg_Data* dwg, const Dwg_Entity_HATCH* h, const Xf2& xf,
                       const EntityAttributes& at, const Dwg_Object_Entity* ownerEnt) {
  if (h == nullptr || h->num_paths == 0 || h->paths == nullptr)
    return false;
  if (h->is_gradient_fill != 0)
    return false;

  CadFilledRegion region;
  const double elev = h->elevation;
  // The boundary is in the hatch's OCS (group 210, issue #1700). A hatch in plan maps straight
  // through; a tilted one goes through its Arbitrary Axis Algorithm frame into world coordinates
  // and keeps its normal, so its pattern is laid out in its own plane.
  ucs::Ucs ocs;
  const ray3d::Vec3 extr{h->extrusion.x, h->extrusion.y, h->extrusion.z};
  const bool tilted = std::isfinite(extr.x) && std::isfinite(extr.y) && std::isfinite(extr.z) &&
                      !IsFlatNormal(extr.x, extr.y, extr.z) &&
                      ucs::FromNormal({0.0, 0.0, 0.0}, extr, &ocs);
  if (tilted) {
    region.nx = ocs.zAxis.x;
    region.ny = ocs.zAxis.y;
    region.nz = ocs.zAxis.z;
  }
  auto pushWorld = [&](double wx, double wy) {
    double wz = elev;
    if (tilted) {
      const ray3d::Vec3 w = ray3d::Add(ray3d::Add(ray3d::Scale(ocs.xAxis, wx), ray3d::Scale(ocs.yAxis, wy)),
                                       ray3d::Scale(ocs.zAxis, elev));
      wx = w.x;
      wy = w.y;
      wz = w.z;
    }
    double ox = 0, oy = 0;
    xf.apply(wx, wy, &ox, &oy);
    region.vertsXyz.push_back(ox - st.drawing.worldDocumentOriginX);
    region.vertsXyz.push_back(oy - st.drawing.worldDocumentOriginY);
    region.vertsXyz.push_back(wz);
  };
  auto beginLoop = [&]() { region.loopStart.push_back(static_cast<int>(region.vertsXyz.size() / 3)); };
  auto endLoop = [&]() {
    if (region.loopStart.empty())
      return;
    const int start = region.loopStart.back();
    if (static_cast<int>(region.vertsXyz.size() / 3) - start < 3) {
      region.vertsXyz.resize(static_cast<size_t>(start) * 3);
      region.loopStart.pop_back();
    }
  };

  for (BITCODE_BL pi = 0; pi < h->num_paths; ++pi) {
    const Dwg_HATCH_Path& path = h->paths[pi];
    beginLoop();
    if ((path.flag & 2) != 0) {
      if (path.polyline_paths == nullptr || path.num_segs_or_paths < 3) {
        endLoop();
        continue;
      }
      for (BITCODE_BL vi = 0; vi < path.num_segs_or_paths; ++vi) {
        const Dwg_HATCH_PolylinePath& a = path.polyline_paths[vi];
        const Dwg_HATCH_PolylinePath& b = path.polyline_paths[(vi + 1) % path.num_segs_or_paths];
        if (path.bulges_present && std::isfinite(a.bulge) && std::fabs(a.bulge) > 1e-9)  // an arc edge: its chords' starts
          ForEachBulgeChord(a.point.x, a.point.y, b.point.x, b.point.y, a.bulge, 24,
                            [&](double x, double y, double, double) { pushWorld(x, y); });
        else
          pushWorld(a.point.x, a.point.y);
      }
    } else if (path.segs != nullptr) {
      for (BITCODE_BL si = 0; si < path.num_segs_or_paths; ++si) {
        const Dwg_HATCH_PathSeg& seg = path.segs[si];
        if (seg.curve_type == 1) {
          pushWorld(seg.first_endpoint.x, seg.first_endpoint.y);
        } else if (seg.curve_type == 2 && seg.radius > 1e-9) {
          double sweep = seg.end_angle - seg.start_angle;
          if (seg.is_ccw) {
            while (sweep < 0)
              sweep += 2.0 * kPi;
          } else {
            while (sweep > 0)
              sweep -= 2.0 * kPi;
          }
          if (std::fabs(sweep) < 1e-6)
            sweep = seg.is_ccw ? 2.0 * kPi : -2.0 * kPi;
          constexpr int nseg = 24;
          for (int s = 0; s < nseg; ++s) {
            const double u =
                seg.start_angle + sweep * (static_cast<double>(s) / static_cast<double>(nseg));
            pushWorld(seg.center.x + seg.radius * std::cos(u), seg.center.y + seg.radius * std::sin(u));
          }
        }
      }
    }
    endLoop();
  }

  if (region.loopStart.empty() || region.vertsXyz.size() < 9)
    return false;

  if (h->is_solid_fill != 0) {
    region.patternName.clear();
  } else {
    region.patternName = FromT(dwg, h->name);
    if (region.patternName.empty())
      region.patternName = "ANSI31";
    region.patternAngleDeg = h->angle * (180.0 / kPi);
    region.patternScale = h->scale_spacing > 0.0 ? static_cast<double>(h->scale_spacing) : 1.0;
  }
  if (!xf.isIdentity()) {
    // Inside a turned or scaled block insert (issue #1700) the hatch's plane and its pattern turn with
    // the block: the normal and the pattern direction go through the insert's plan transform, and the
    // angle is measured afresh in the new OCS (in plan that adds the insert's rotation).
    auto turn = [&](const ray3d::Vec3& d) {
      double ax = 0, ay = 0, bx = 0, by = 0;
      xf.apply(0.0, 0.0, &ax, &ay);
      xf.apply(d.x, d.y, &bx, &by);
      return ray3d::Vec3{bx - ax, by - ay, d.z};
    };
    const double a0 = static_cast<double>(region.patternAngleDeg) * kPi / 180.0;
    const ray3d::Vec3 dir0 = tilted ? ray3d::Add(ray3d::Scale(ocs.xAxis, std::cos(a0)), ray3d::Scale(ocs.yAxis, std::sin(a0)))
                                    : ray3d::Vec3{std::cos(a0), std::sin(a0), 0.0};
    const ray3d::Vec3 dir1 = turn(dir0);
    if (tilted) {
      // A normal takes the inverse-transpose of the insert's plan transform, so it stays square to
      // the boundary under an unequal X/Y scale.
      const double c0 = std::cos(xf.ang), s0 = std::sin(xf.ang);
      const double ux = std::fabs(xf.sx) > 1e-12 ? ocs.zAxis.x / xf.sx : 0.0;
      const double uy = std::fabs(xf.sy) > 1e-12 ? ocs.zAxis.y / xf.sy : 0.0;
      const ray3d::Vec3 n{c0 * ux - s0 * uy, s0 * ux + c0 * uy, ocs.zAxis.z};
      const double len = ray3d::Length(n);
      if (len > 1e-12 && std::isfinite(len)) {
        region.nx = n.x / len;
        region.ny = n.y / len;
        region.nz = n.z / len;
      }
    }
    if (!region.patternName.empty())  // the spacing scales with the insert, as SCALE scales it
      region.patternScale = static_cast<double>(region.patternScale) * std::sqrt(std::fabs(xf.sx * xf.sy));
    ucs::Ucs after;
    if (!region.patternName.empty() && ray3d::Length(dir1) > 1e-12 &&
        ucs::FromNormal({0.0, 0.0, 0.0}, {region.nx, region.ny, region.nz}, &after))
      region.patternAngleDeg =
          hatchgeom::StoredPatternAngleDeg(std::atan2(ray3d::Dot(dir1, after.yAxis), ray3d::Dot(dir1, after.xAxis)) * (180.0 / kPi));
  }
  if (dwg->header.version >= R_2018 && h->paths != nullptr) {
    for (BITCODE_BL pi = 0; pi < h->num_paths; ++pi) {
      if ((h->paths[pi].flag & 0x200) != 0) {
        region.annotative = true;
        break;
      }
    }
  }
  if (!region.annotative && ownerEnt != nullptr)
    region.annotative = ImportEedMarksAnnotative(dwg, ownerEnt);
  if (ownerEnt != nullptr)
    ImportAnnotativeVisibilityFromEntityEed(ownerEnt, &region.annotativeVisibleScaleNames);

  st.drawing.cadFilledRegions.push_back(std::move(region));
  st.drawing.cadFilledRegionAttrs.push_back(at);
  return true;
}

std::string CivilComponentColor(uint32_t packed);

// Positions an imported label's MTEXT box so that `attach` (DXF group 71) lands on the label's point
// (`insX/insY`, local) in the text's own, rotated frame. The renderer draws MTEXT from the box's
// top-left, aligned inside it by the attachment.
void AnchorMtextBox(CadAnnotation& annotation, double textHeight, double rotationRad, int attach) {
  const double width = 0.62 * textHeight * static_cast<double>(annotation.text.size());
  const double height = textHeight;
  const int column = (attach - 1) % 3, row = (attach - 1) / 3;
  const double left = column == 0 ? 0.0 : column == 1 ? -width * 0.5 : -width;
  const double top = row == 0 ? 0.0 : row == 1 ? height * 0.5 : height;
  const double c = std::cos(rotationRad), s = std::sin(rotationRad);
  const double cornerX = annotation.insX + left * c - top * s;
  const double cornerY = annotation.insY + left * s + top * c;
  annotation.boxMinX = cornerX;
  annotation.boxMaxY = cornerY;
  annotation.boxMaxX = cornerX + width;
  annotation.boxMinY = cornerY - height;
  annotation.mtextAttach = attach;
}

const SurveyPointLabelStyleDefinition* FindSurveyLabelStyle(
    const AppCommandState& st, std::string_view name) {
  for (const auto& style : st.drawing.surveyPointLabelStyles) {
    if (style.name == name) return &style;
  }
  return nullptr;
}

double CivilLabelTextHeightWorld(const AppCommandState& st, const SurveyPointLabelStyleDefinition* style,
                                double fallbackPaperInches) {
  const double paperInches = style != nullptr && style->textHeightPlottedInches > 0.f ?
      style->textHeightPlottedInches : fallbackPaperInches;
  return paperInches * std::max(st.drawing.modelUnitsPerPlottedInch, 1.e-6f);
}
