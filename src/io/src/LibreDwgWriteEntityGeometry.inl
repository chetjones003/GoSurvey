static void WriteBlockRefInsertToHeader(Dwg_Object_BLOCK_HEADER* hdr, TableWriter& tw, const AppCommandState& st,
                                        const CadBlockRef& ref, const EntityAttributes* at, double insOriginAddX,
                                        double insOriginAddY, DwgExportFieldContext* fldCtx) {
  if (hdr == nullptr || tw.dwg == nullptr || ref.defName.empty())
    return;
  const std::uint64_t blockOwnerHandle = BlockHeaderObjectHandle(hdr);
  if (dwg_find_tablehandle(tw.dwg, ref.defName.c_str(), "BLOCK") == nullptr)
    return;
  const int defIdx = CadBlockFindDef(st.drawing.blockDefs, ref.defName);
  const CadBlockDefinition* def =
      defIdx >= 0 ? &st.drawing.blockDefs[static_cast<size_t>(defIdx)] : nullptr;

  Dwg_Entity_INSERT* e0 = AddDwgInsert(hdr, ref.defName, ref.xf, insOriginAddX, insOriginAddY);
  if (e0 == nullptr)
    return;
  auto apply = [&](Dwg_Object_Entity* ent, const EntityAttributes* a) {
    if (a != nullptr)
      tw.Apply(ent, *a);
  };
  if (ref.annotative && e0->parent != nullptr)
    WriteAnnotativeEntityEed(tw.dwg, e0->parent, &ref.annotativeVisibleScaleNames);
  if (ref.annotative && e0->parent != nullptr && tw.annotContext != nullptr)
    DwgExportAttachBlkrefAnnotationContext(tw.annotContext, e0->parent, e0, ref, st);
  if (ref.attributes.empty()) {
    apply(e0->parent, at);
    return;
  }
  const BITCODE_H defRef = dwg_find_tablehandle(tw.dwg, ref.defName.c_str(), "BLOCK");
  for (const CadBlockAttrValue& av : ref.attributes) {
    if (av.tag.empty())
      continue;
    const CadBlockAttrDef* ad = nullptr;
    if (def != nullptr) {
      for (const CadBlockAttrDef& d : def->attrDefs)
        if (CadBlockEqCi(d.tag, av.tag)) {
          ad = &d;
          break;
        }
    }
    // Where the insert shows it (issue #1732), in the OCS of the plane it stands in there.
    dwg_point_3d ap{e0->ins_pt.x, e0->ins_pt.y, e0->ins_pt.z};
    const double mup = std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1e-6);
    double h = ad != nullptr ? std::max(static_cast<double>(ad->height) * mup, 1e-3) : 0.125;
    CadAnnotation placed;
    const bool isPlaced = def != nullptr && CadBlockAttrWorldText(*def, ref, av, &placed);
    ucs::Ucs placedOcs;
    if (isPlaced) {
      placedOcs = CadAnnotationPlaneAxes(placed);
      const ray3d::Vec3 q = CadAnnotationPlaneToLocal(placed, placed.insX, placed.insY);
      const ray3d::Vec3 o = ucs::WorldToUcs(placedOcs, {q.x + insOriginAddX, q.y + insOriginAddY, q.z});
      ap = {o.x, o.y, o.z};
      h = std::max(static_cast<double>(placed.plottedHeightInches) * mup, 1e-3);
    }
    const CadFieldContext fctx = CadFieldContextFromState(st);
    const std::string attrText =
        fldCtx != nullptr && fldCtx->enabled
            ? CadFieldTextForDwgExport(st, av.value, fctx, true)
            : SanitizeDwgTextSymbols(av.value);
    Dwg_Entity_ATTRIB* atEnt =
        dwg_add_ATTRIB(e0, h, (av.ownLook ? av.invisible : ad != nullptr && ad->invisible) ? 1 : 0, &ap, av.tag.c_str(), attrText.c_str());
    if (atEnt != nullptr && isPlaced) {
      atEnt->rotation = static_cast<double>(placed.rotationRad);
      atEnt->elevation = ap.z;
      atEnt->extrusion = {placedOcs.zAxis.x, placedOcs.zAxis.y, placedOcs.zAxis.z};
      if (atEnt->parent != nullptr)
        tw.Apply(atEnt->parent, av.ownLook ? av.attrs : ad != nullptr ? ad->attrs : EntityAttributes{});
    }
    if (atEnt != nullptr && fldCtx != nullptr && fldCtx->enabled && atEnt->parent != nullptr &&
        CadTextContainsFieldCodes(av.value)) {
      const std::string nativeText = DwgExportPrepareAnnotationFieldText(
          fldCtx, tw.dwg, st, av.value, fctx, atEnt->parent, blockOwnerHandle);
      if (!nativeText.empty())
        atEnt->text_value = dwg_add_u8_input(tw.dwg, SanitizeDwgTextSymbols(nativeText).c_str());
    }
  }
  if (defRef != nullptr)
    e0->block_header = dwg_add_handleref(tw.dwg, 5, defRef->absolute_ref, nullptr);
  apply(e0->parent, at);
}

// REQ-170 / issue #608: one filled region -> HATCH (solid or predefined pattern) in \p hdr. Shared by
// model space (FillFromState) and paper space (issue #768); \p ox / \p oy shift local -> world (0 on a
// sheet). False when the region is degenerate or LibreDWG refuses it.
static bool WriteFilledRegionHatch(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr, TableWriter& tw,
                                   const AppCommandState& st, const CadFilledRegion& fr,
                                   const EntityAttributes* at, double ox, double oy, bool r2018Write,
                                   DwgExportAnnotContext& annotCtx) {
  auto world = [&](double lx, double ly, double z, dwg_point_3d* p) {
    p->x = static_cast<double>(lx) + ox;
    p->y = static_cast<double>(ly) + oy;
    p->z = z;
  };
  auto apply = [&](Dwg_Object_Entity* ent, const EntityAttributes* a) {
    if (a != nullptr)
      tw.Apply(ent, *a);
  };
  if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)
    return false;
  // A tilted hatch (issue #1700) is written in its OCS: the Arbitrary Axis Algorithm frame of its
  // normal through the world origin, its elevation along that normal.
  ucs::Ucs hatchOcs;
  const bool hatchTilted =
      !hatchgeom::IsFlat(fr) &&
      ucs::FromNormal({0.0, 0.0, 0.0}, {static_cast<double>(fr.nx), static_cast<double>(fr.ny), static_cast<double>(fr.nz)},
                      &hatchOcs);
  double hatchElev = 0.0;
  if (hatchTilted) {
    dwg_point_3d w0{};
    world(fr.vertsXyz[0], fr.vertsXyz[1], fr.vertsXyz[2], &w0);
    hatchElev = ray3d::Dot({w0.x, w0.y, w0.z}, hatchOcs.zAxis);
  }
  std::vector<BITCODE_BL> pathObjIds;
  pathObjIds.reserve(fr.loopStart.size());
  bool pathsOk = true;
  for (size_t li = 0; li < fr.loopStart.size(); ++li) {
    const int begin = fr.loopStart[li];
    const int cnt = fr.loopCount(li);
    if (cnt < 3) {
      pathsOk = false;
      break;
    }
    std::vector<dwg_point_2d> pts(static_cast<size_t>(cnt));
    for (int v = 0; v < cnt; ++v) {
      const size_t k = static_cast<size_t>(begin + v) * 3;
      dwg_point_3d wp{};
      world(fr.vertsXyz[k], fr.vertsXyz[k + 1],
            fr.vertsXyz[k + 2], &wp);
      if (hatchTilted) {  // the boundary in the hatch's OCS (issue #1700)
        const ucs::Point2D q = ucs::WorldToPlane(hatchOcs, {wp.x, wp.y, wp.z});
        wp.x = q.x;
        wp.y = q.y;
      }
      pts[static_cast<size_t>(v)].x = wp.x;
      pts[static_cast<size_t>(v)].y = wp.y;
    }
    Dwg_Entity_LWPOLYLINE* lw = dwg_add_LWPOLYLINE(hdr, cnt, pts.data());
    if (lw == nullptr) {
      pathsOk = false;
      break;
    }
    lw->flag = static_cast<BITCODE_BS>(lw->flag | 512);  // closed
    // LibreDWG encodes an LWPOLYLINE's elevation only with flag 8 and its extrusion only with
    // flag 1 (dwg.spec); without them both are dropped and the boundary lands flat at Z 0.
    lw->elevation = hatchTilted ? hatchElev : fr.vertsXyz[static_cast<size_t>(begin) * 3 + 2];
    if (lw->elevation != 0.0)
      lw->flag = static_cast<BITCODE_BS>(lw->flag | 8);
    if (hatchTilted) {
      lw->extrusion.x = hatchOcs.zAxis.x;
      lw->extrusion.y = hatchOcs.zAxis.y;
      lw->extrusion.z = hatchOcs.zAxis.z;
      lw->flag = static_cast<BITCODE_BS>(lw->flag | 1);
    }
    lw->parent->invisible = 1;
    pathObjIds.push_back(lw->parent->objid);
  }
  if (!pathsOk || pathObjIds.size() != fr.loopStart.size())
    return false;
  // Snapshot each Dwg_Object header before dwg_add_HATCH: API_ADD_ENTITY(HATCH) can
  // reallocate dwg->object[] before dwg_add_HATCH inspects pathobjs[i].
  std::vector<Dwg_Object> pathSnapshots;
  pathSnapshots.reserve(pathObjIds.size());
  std::vector<const Dwg_Object*> pathObjs;
  pathObjs.reserve(pathObjIds.size());
  for (BITCODE_BL objId : pathObjIds) {
    if (objId >= dwg->num_objects) return false;
    pathSnapshots.push_back(dwg->object[objId]);
  }
  for (const Dwg_Object& snap : pathSnapshots)
    pathObjs.push_back(&snap);

  const bool solid = fr.isSolid();
  const char* patName = solid ? "SOLID" : fr.patternName.c_str();
  if (!solid && (patName == nullptr || patName[0] == '\0'))
    patName = "ANSI31";
  Dwg_Entity_HATCH* hatch = dwg_add_HATCH(
      hdr, 1, patName, false, static_cast<unsigned>(pathObjs.size()),
      pathObjs.data());
  if (hatch == nullptr)
    return false;
  hatch->elevation = hatchTilted ? hatchElev : (fr.vertsXyz.size() >= 3 ? fr.vertsXyz[2] : 0.0);
  if (hatchTilted) {  // AutoCAD group 210: the hatch's plane (issue #1700)
    hatch->extrusion.x = hatchOcs.zAxis.x;
    hatch->extrusion.y = hatchOcs.zAxis.y;
    hatch->extrusion.z = hatchOcs.zAxis.z;
  }
  hatch->is_solid_fill = solid ? 1 : 0;  // without it AutoCAD draws a solid fill as an empty outline
  if (!solid) {
    hatch->angle = static_cast<double>(fr.patternAngleDeg) * (kPi / 180.0);
    hatch->scale_spacing = fr.patternScale > 0.0 ? static_cast<double>(fr.patternScale) : 1.0;
  }
  if (r2018Write && fr.annotative && hatch->paths != nullptr) {
    for (BITCODE_BL pi = 0; pi < hatch->num_paths; ++pi)
      hatch->paths[pi].flag = static_cast<BITCODE_BL>(hatch->paths[pi].flag | 0x200);
    if (hatch->parent != nullptr)
      WriteAnnotativeEntityEed(dwg, hatch->parent, &fr.annotativeVisibleScaleNames);
  }
  if (annotCtx.enabled && fr.annotative && hatch->parent != nullptr)
    DwgExportAttachHatchAnnotationContext(&annotCtx, hatch->parent, hatch, fr, st);
  apply(hatch->parent, at);
  return true;
}

/// Gives \p leader the landing AutoCAD draws it by. The last point of each branch is where the landing starts, and the
/// landing runs from there to the text (\p textWidth wide). Without it AutoCAD draws no arrowhead and no landing.
static void SetMultileaderLanding(Dwg_Entity_MULTILEADER& leader, double textWidth) {
  Dwg_MLEADER_AnnotContext& ctx = leader.ctx;
  const BITCODE_3BD at = ctx.content.txt.location, dir = ctx.base_dir;
  ctx.landing_gap = ctx.text_height * 0.5;
  ctx.text_top = ctx.text_bottom = 9;  // AutoCAD's own values for a new leader
  for (BITCODE_BL i = 0; ctx.leaders != nullptr && i < ctx.num_leaders; ++i) {
    Dwg_LEADER_Node& node = ctx.leaders[i];
    if (node.num_lines == 0 || node.lines == nullptr || node.lines[0].points == nullptr || node.lines[0].num_points < 2)
      continue;
    Dwg_LEADER_Line& line = node.lines[0];
    const auto last = line.points[--line.num_points];
    const double along = (at.x - last.x) * dir.x + (at.y - last.y) * dir.y + (at.z - last.z) * dir.z;
    const double side = along < 0.0 ? -1.0 : 1.0;  // the text may stand on either side of the leader
    const double reach = side > 0.0 ? along : -along - textWidth;
    node.has_lastleaderlinepoint = 1;
    node.lastleaderlinepoint = {last.x, last.y, last.z};
    node.has_dogleg = 1;
    node.dogleg_vector = {side * dir.x, side * dir.y, side * dir.z};
    node.dogleg_length = std::max(0.0, reach - ctx.landing_gap);
    line.linewt = -2;  // ByBlock, as the leader's own
    if (i == 0) {
      ctx.content_base = {last.x + node.dogleg_vector.x * node.dogleg_length,
                          last.y + node.dogleg_vector.y * node.dogleg_length,
                          last.z + node.dogleg_vector.z * node.dogleg_length};
      leader.has_dogleg = 1;
      leader.landing_dist = node.dogleg_length;
    }
  }
}

// REQ-367 / issue #619: one multileader -> native MULTILEADER (R2010+) or LEADER + MTEXT fallback.
// Shared by model space (FillFromState) and paper space (issue #768); \p ox / \p oy shift local -> world.
static void WriteMultileaderEntity(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr, TableWriter& tw,
                                   const AppCommandState& st, const CadMultileader& ml,
                                   const EntityAttributes* at, double ox, double oy, bool r2018Write,
                                   bool nativeMultileaderExport, float modelUnitsPerPlottedInch,
                                   DwgExportAnnotContext& annotCtx) {
  auto world = [&](double lx, double ly, double z, dwg_point_3d* p) {
    p->x = static_cast<double>(lx) + ox;
    p->y = static_cast<double>(ly) + oy;
    p->z = z;
  };
  auto apply = [&](Dwg_Object_Entity* ent, const EntityAttributes* a) {
    if (a != nullptr)
      tw.Apply(ent, *a);
  };
  const CadAnnotation& an = ml.label;
  // Where the label stands and the way it reads: in its own plane when tilted (issue #1700).
  const bool tiltedLabel = CadAnnotationTilted(an);
  const ray3d::Vec3 labelAt = CadAnnotationPlaneToLocal(an, an.insX, an.insY);
  const ucs::Ucs labelPlane = CadAnnotationPlaneAxes(an);
  const ray3d::Vec3 labelDir = ray3d::Add(ray3d::Scale(labelPlane.xAxis, std::cos(static_cast<double>(an.rotationRad))),
                                          ray3d::Scale(labelPlane.yAxis, std::sin(static_cast<double>(an.rotationRad))));
  dwg_point_3d tp{};
  world(labelAt.x, labelAt.y, labelAt.z, &tp);
  const std::string wire = DwgMtextWire(an.text, an.fontFamily);
  const double width = std::max(1.0, static_cast<double>(ml.labelWidthWorld > 0.0
                                                              ? ml.labelWidthWorld
                                                              : std::fabs(an.boxMaxX - an.boxMinX)));
  // Multileader geometry is already stored in drawing units. Its world height must remain the
  // source of truth here; the nested label's plotted-height default is for ordinary annotations
  // and would rescale a native MLEADER (for example, 2 units became 6.25 at a 50-unit plot scale).
  const double textH = static_cast<double>(ml.labelHeightWorld > 0.0
                                               ? ml.labelHeightWorld
                                               : CadAnnotationHeightWorld(an, modelUnitsPerPlottedInch));
  const size_t nPt = ml.pathXyz.size() / 3;
  if (nativeMultileaderExport && nPt >= 2) {
    std::vector<std::vector<dwg_point_3d>> branchPtsStorage;
    std::vector<dwg_mleader_branch> branches;
    auto appendBranch = [&](const std::vector<double>& path) {
      const size_t n = path.size() / 3;
      if (n < 2)
        return;
      branchPtsStorage.emplace_back(n);
      std::vector<dwg_point_3d>& pts = branchPtsStorage.back();
      for (size_t j = 0; j < n; ++j)
        world(path[j * 3], path[j * 3 + 1], path[j * 3 + 2], &pts[j]);
      dwg_mleader_branch b{};
      b.num_points = static_cast<unsigned>(n);
      b.points = pts.data();
      branches.push_back(b);
    };
    appendBranch(ml.pathXyz);
    for (const std::vector<double>& extra : ml.extraLeaderPaths)
      appendBranch(extra);
    if (!branches.empty()) {
      dwg_point_3d dir{labelDir.x, labelDir.y, labelDir.z};
      if (Dwg_Entity_MULTILEADER* mld = dwg_add_MULTILEADER_branches(
              hdr, static_cast<unsigned>(branches.size()), branches.data(),
              wire.empty() ? " " : wire.c_str(), &tp, &dir, textH, width)) {
        if (tiltedLabel) {
          // The content's plane (AutoCAD's MLEADER groups 11 and 42): its normal, and the reading
          // angle in that plane's own frame; the context plane runs along the text.
          const ray3d::Vec3 up = ray3d::Cross(labelPlane.zAxis, labelDir);
          mld->ctx.content.txt.normal = {labelPlane.zAxis.x, labelPlane.zAxis.y, labelPlane.zAxis.z};
          mld->ctx.content.txt.rotation = static_cast<double>(an.rotationRad);
          mld->ctx.base_dir = {labelDir.x, labelDir.y, labelDir.z};
          mld->ctx.base_vert = {up.x, up.y, up.z};
        } else {
          mld->ctx.base_vert = {-labelDir.y, labelDir.x, 0.0};  // up the page
        }
        SetMultileaderLanding(*mld, width);
        // A sheet label that needs no wrapping says so with a zero width, or AutoCAD may still break its line.
        if (mld->ctx.has_content_txt && BlockHeaderObjectHandle(hdr) != dwg_model_space_object(dwg)->handle.value) {
          auto* font = Shx::Resolve(an.fontFamily);
          bool wraps = false;
          std::istringstream lines(MtextRichFlattenToPlain(an.text));
          for (std::string line; std::getline(lines, line);)
            wraps = wraps || width < (font != nullptr && font->valid()
                                          ? static_cast<double>(Shx::MeasureWidthPx(*font, line, static_cast<float>(textH)))
                                          : CadTableEstimatedTextWidth(line, textH));
          if (!wraps) mld->ctx.content.txt.width = 0.0;
        }
        const BITCODE_BL styleId = tw.MleaderStyleObjId(ml.styleName);
        if (styleId >= 0) mld->mleaderstyle = tw.RefObjId(styleId);
        mld->is_annotative = ml.annotative ? 1 : 0;
        if (ml.arrowSizeWorld > 0.0) {
          mld->arrow_size = ml.arrowSizeWorld;
          mld->ctx.arrow_size = ml.arrowSizeWorld;
        }
        if (mld->ctx.has_content_txt)
          mld->ctx.content.txt.alignment = static_cast<BITCODE_BS>(std::clamp(an.mtextAttach, 1, 9));
        // DXF group 176, which LibreDWG names an angle: how the text lines up (0 left, 1 centre, 2 right). AutoCAD
        // extends the landing to where the first line starts, so centre here ran it through left-aligned text.
        mld->ctx.text_angletype = static_cast<BITCODE_BS>((std::clamp(an.mtextAttach, 1, 9) - 1) % 3);
        if (r2018Write && ml.annotative && mld->parent != nullptr)
          WriteAnnotativeEntityEed(dwg, mld->parent, &ml.annotativeVisibleScaleNames);
        if (annotCtx.enabled && ml.annotative && mld->parent != nullptr)
          DwgExportAttachMleaderAnnotationContext(&annotCtx, mld->parent, mld, ml, st);
        apply(mld->parent, at);
        return;
      }
    }
  }
  Dwg_Entity_MTEXT* mt =
      dwg_add_MTEXT(hdr, &tp, width, wire.empty() ? " " : wire.c_str());
  if (mt != nullptr) {
    mt->text_height = textH;
    mt->attachment = static_cast<BITCODE_BS>(std::clamp(an.mtextAttach, 1, 9));
    mt->x_axis_dir.x = labelDir.x;
    mt->x_axis_dir.y = labelDir.y;
    mt->x_axis_dir.z = labelDir.z;
    if (tiltedLabel)  // a tilted label's plane (issue #1700)
      mt->extrusion = {labelPlane.zAxis.x, labelPlane.zAxis.y, labelPlane.zAxis.z};
    apply(mt->parent, at);
  }
  if (nPt >= 2) {
    std::vector<dwg_point_3d> pts(nPt);
    for (size_t j = 0; j < nPt; ++j) {
      world(ml.pathXyz[j * 3], ml.pathXyz[j * 3 + 1], ml.pathXyz[j * 3 + 2], &pts[j]);
    }
    BITCODE_H arrowDimStyleRef = nullptr;
    if (ml.arrowSizeWorld > 0.0) {
      // R2000+ LEADER records do not encode per-entity DIMASZ. Give this fallback leader a
      // dedicated referenced DIMSTYLE so its explicit world-size override survives old-format DWG.
      std::string name = "GoSurvey_LeaderArrow_" + std::to_string(dwg->num_objects);
      while (dwg_find_tablehandle(dwg, name.c_str(), "DIMSTYLE") != nullptr)
        name += "_";
      if (Dwg_Object_DIMSTYLE* style = dwg_add_DIMSTYLE(dwg, name.c_str())) {
        style->DIMASZ = ml.arrowSizeWorld;
        style->DIMSCALE = 1.0;
        if (style->parent != nullptr)
          arrowDimStyleRef = dwg_add_handleref(
              dwg, 5, dwg_obj_generic_handlevalue(style), nullptr);
      }
    }
    Dwg_Entity_LEADER* ld =
        dwg_add_LEADER(hdr, static_cast<unsigned>(nPt), pts.data(), mt, 0);
    if (ld != nullptr) {
      ld->arrowhead_on = 1;
      if (ml.arrowSizeWorld > 0.0) ld->dimasz = ml.arrowSizeWorld;
      if (arrowDimStyleRef != nullptr) ld->dimstyle = arrowDimStyleRef;
      apply(ld->parent, at);
    } else {
      for (size_t j = 0; j + 1 < nPt; ++j) {
        if (Dwg_Entity_LINE* e = dwg_add_LINE(hdr, &pts[j], &pts[j + 1]))
          apply(e->parent, at);
      }
    }
  }
}

// REQ-443 / #803 and REQ-113 (issue #1010): writes each spline into \p hdr. dwg_add_SPLINE only creates
// fit-point curves, so use it to attach a correctly owned entity and then populate the standard SPLINE
// arrays used by LibreDWG's encoder. \p world maps the caller's coordinates to DWG world coordinates.
template <class World>
static void WriteSplineEntities(TableWriter& tw, Dwg_Object_BLOCK_HEADER* hdr, const std::vector<CadSpline>& splines,
                                const std::vector<EntityAttributes>& attrs, World world) {
  for (size_t i = 0; i < splines.size(); ++i) {
    const CadSpline& s = splines[i];
    if (!spline::Validate(s).empty() || s.ctrl.empty()) continue;
    std::vector<dwg_point_3d> seed;
    const auto& source = s.fit.empty() ? s.ctrl : s.fit;
    seed.reserve(source.size());
    for (const auto& p : source) {
      dwg_point_3d wp{};
      world(p.x, p.y, p.z, &wp);
      seed.push_back(wp);
    }
    auto* knots = static_cast<BITCODE_BD*>(std::calloc(s.knots.size(), sizeof(BITCODE_BD)));
    auto* ctrl = static_cast<Dwg_SPLINE_control_point*>(std::calloc(s.ctrl.size(), sizeof(Dwg_SPLINE_control_point)));
    auto* fit = s.fit.empty() ? nullptr : static_cast<BITCODE_3DPOINT*>(std::calloc(s.fit.size(), sizeof(BITCODE_3DPOINT)));
    if (knots == nullptr || ctrl == nullptr || (!s.fit.empty() && fit == nullptr)) {
      std::free(knots);
      std::free(ctrl);
      std::free(fit);
      continue;
    }
    std::copy(s.knots.begin(), s.knots.end(), knots);
    for (size_t k = 0; k < s.fit.size(); ++k) {
      dwg_point_3d wp{};
      world(s.fit[k].x, s.fit[k].y, s.fit[k].z, &wp);
      fit[k].x = wp.x;
      fit[k].y = wp.y;
      fit[k].z = wp.z;
    }
    dwg_point_3d tangent{};
    Dwg_Entity_SPLINE* e = dwg_add_SPLINE(hdr, static_cast<int>(seed.size()), seed.data(), &tangent, &tangent);
    if (e == nullptr) {
      std::free(knots);
      std::free(ctrl);
      std::free(fit);
      continue;
    }
    std::free(e->fit_pts);
    e->fit_pts = fit;
    e->num_fit_pts = static_cast<BITCODE_BS>(s.fit.size());
    e->scenario = SPLINE_SCENARIO_SPLINE;
    e->degree = static_cast<BITCODE_BS>(s.degree);
    e->periodic = s.periodic ? 1 : 0;
    e->closed_b = s.periodic ? 1 : 0;
    e->rational = s.weights.empty() ? 0 : 1;
    e->weighted = s.weights.empty() ? 0 : 1;
    e->splineflags = s.periodic ? SPLINE_SPLINEFLAGS_CLOSED : 0;
    e->knotparam = SPLINE_KNOTPARAM_CUSTOM;
    e->num_knots = static_cast<BITCODE_BL>(s.knots.size());
    e->knots = knots;
    e->num_ctrl_pts = static_cast<BITCODE_BL>(s.ctrl.size());
    e->ctrl_pts = ctrl;
    for (size_t k = 0; k < s.ctrl.size(); ++k) {
      dwg_point_3d wp{};
      world(s.ctrl[k].x, s.ctrl[k].y, s.ctrl[k].z, &wp);
      e->ctrl_pts[k].parent = e;
      e->ctrl_pts[k].x = wp.x;
      e->ctrl_pts[k].y = wp.y;
      e->ctrl_pts[k].z = wp.z;
      e->ctrl_pts[k].w = s.weights.empty() ? 1.0 : s.weights[k];
    }
    if (const EntityAttributes* a = AttrAt(attrs, i))
      tw.Apply(e->parent, *a);
  }
}

// REQ-366 / REQ-113 (issue #1010): one dimension (aligned, linear or angular) as a native DWG DIMENSION with its
// anonymous block. Shared by model space and sheets; \p ox / \p oy shift local -> world (0 on a sheet, which is in
// plotted inches whatever the model's scale).
struct DimWriteState {
  Dwg_Object_DIMSTYLE* dimStyle = nullptr;  ///< DIMSTYLE created lazily on the first dimension
  int anonCounter = 0;                       ///< last "*D<n>" anonymous block number tried
};

static void WriteDimensionAnnotation(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr, TableWriter& tw,
                                     const AppCommandState& st, const CadAnnotation& an,
                                     const EntityAttributes* at, double ox, double oy, bool onSheet, bool r2018Write,
                                     DwgExportAnnotContext& annotCtx, DimWriteState& ds) {
  // A tilted dimension's points are in its plane's coordinates (issue #1700): AutoCAD keeps the
  // extension and dimension-line points (groups 13, 14, 10) in world coordinates, so they are placed
  // where they stand; the text point and angle stay in the OCS of group 210 (below).
  const bool tiltedDim = CadAnnotationTilted(an);
  auto world = [&](double lx, double ly, double z, dwg_point_3d* p) {  // double: dimension points (issue #1668)
    if (tiltedDim) {
      const ray3d::Vec3 q = CadAnnotationPlaneToLocal(an, lx, ly);
      p->x = q.x + ox;
      p->y = q.y + oy;
      p->z = q.z;
      return;
    }
    p->x = lx + ox;
    p->y = ly + oy;
    p->z = z;
  };
  auto apply = [&](Dwg_Object_Entity* ent, const EntityAttributes* a) {
    if (a != nullptr)
      tw.Apply(ent, *a);
  };
  const DimensionStyle& style = CadDimensionStyleForAnnotation(st, an);
  const CadDimStrokeParams sp = CadDimStrokeParamsFor(  // issue #1676
      an, style, onSheet ? 1.0 : st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
      st.currentAnnotationScaleIndex, nullptr, !onSheet, st.viewportDimArrowScale);
  CadDimWorldStrokes strokes;
  CadDimBuildWorldStrokes(an, sp, &strokes);
  const double labelH = std::max(static_cast<double>(CadDimTextHeightWorld(an, &style, sp.modelUnitsPerPlottedInch)), 1e-3);
  Dwg_Object_BLOCK_HEADER* anonBlk = WriteDimAnonymousBlock(
      dwg, &ds.anonCounter, strokes, static_cast<double>(an.insZ), ox, oy, CadAnnotationResolvedText(st, an), labelH, &an,
      style.textFont.empty() ? nullptr : dwg_find_tablehandle(dwg, style.textFont.c_str(), "STYLE"));
  dwg_point_3d textMid{};
  world(strokes.ok ? strokes.labelX : an.insX, strokes.ok ? strokes.labelY : an.insY, an.insZ, &textMid);
  Dwg_DIMENSION_common* common = nullptr;
  double lineTextRotation = NAN;  // an aligned or linear dimension's default label rotation, along its line
  if (an.kind == CadAnnotation::Kind::DimAligned) {
    double sx1 = 0, sy1 = 0, sx2 = 0, sy2 = 0, tx = 0, ty = 0, nx = 0, ny = 0;
    double meas = 0.0;
    if (CadDimAlignedGeometry(an, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas)) {
      lineTextRotation = CadDimReadableTextRotation(std::atan2(ty, tx));
      dwg_point_3d p1{}, p2{};
      world(an.dimExt1X, an.dimExt1Y, an.insZ, &p1);
      world(an.dimExt2X, an.dimExt2Y, an.insZ, &p2);
      auto* dimA = dwg_add_DIMENSION_ALIGNED(hdr, &p1, &p2, &textMid);
      if (dimA != nullptr) {
        common = reinterpret_cast<Dwg_DIMENSION_common*>(dimA);
        dwg_point_3d dp{};
        world(sx1, sy1, an.insZ, &dp);
        common->def_pt.x = dp.x;  // REQ-366: dim-line point the wrapper omits
        common->def_pt.y = dp.y;
        common->def_pt.z = dp.z;
        common->act_measurement = meas;
      }
    }
  } else if (an.kind == CadAnnotation::Kind::DimLinear) {
    double sx1 = 0, sy1 = 0, sx2 = 0, sy2 = 0, tx = 0, ty = 0, nx = 0, ny = 0;
    double meas = 0.0;
    if (CadDimLinearGeometry(an, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas)) {
      lineTextRotation = CadDimReadableTextRotation(std::atan2(ty, tx));
      dwg_point_3d p1{}, p2{}, pd{};
      world(an.dimExt1X, an.dimExt1Y, an.insZ, &p1);
      world(an.dimExt2X, an.dimExt2Y, an.insZ, &p2);
      world(sx1, sy1, an.insZ, &pd);
      // AutoCAD's rotated linear dimension: the dimension line's angle, so OPEN recovers it exactly.
      auto* dimL = dwg_add_DIMENSION_LINEAR(hdr, &p1, &p2, &pd, DwgAngle(an.dimLinearRotationRad));
      if (dimL != nullptr) {
        common = reinterpret_cast<Dwg_DIMENSION_common*>(dimL);
        common->text_midpt.x = textMid.x;
        common->text_midpt.y = textMid.y;
        common->act_measurement = meas;
      }
    }
  } else if (an.kind == CadAnnotation::Kind::DimAngular) {
    double a1 = 0, a2 = 0, sweep = 0, bisx = 0, bisy = 0;
    double theta = 0.0;
    if (CadDimAngularComputeFrame(an, &a1, &a2, &sweep, &bisx, &bisy, &theta)) {
      const double R = std::max(an.dimSignedOffset, 1e-6);
      dwg_point_3d center{}, x1{}, x2{};
      world(an.dimAngVertexX, an.dimAngVertexY, an.insZ, &center);
      world(an.dimExt1X, an.dimExt1Y, an.insZ, &x1);
      world(an.dimExt2X, an.dimExt2Y, an.insZ, &x2);
      auto* dimG = dwg_add_DIMENSION_ANG3PT(hdr, &center, &x1, &x2, &textMid);
      if (dimG != nullptr) {
        common = reinterpret_cast<Dwg_DIMENSION_common*>(dimG);
        // The wrapper leaves the arc point (DXF 10) unset: on the bisector at the arc's radius, in the
        // dimension's plane (placed where it stands when tilted, issue #1700).
        dwg_point_3d arcPt{};
        world(an.dimAngVertexX + bisx * R, an.dimAngVertexY + bisy * R,
              an.insZ, &arcPt);
        common->def_pt.x = arcPt.x;
        common->def_pt.y = arcPt.y;
        common->def_pt.z = arcPt.z;
        common->act_measurement = theta;
      }
    }
  }
  if (common != nullptr) {
    const std::string dimStyleName = an.dimensionStyleName.empty() ? st.drawing.activeDimensionStyle.name : an.dimensionStyleName;
    if (BITCODE_H styleRef = dwg_find_tablehandle(dwg, dimStyleName.c_str(), "DIMSTYLE"))
      common->dimstyle = dwg_add_handleref(dwg, 5, styleRef->absolute_ref, nullptr);
    // Kept as the rich wire, written back as MTEXT contents (the import reads it as such).
    common->user_text = dwg_add_u8_input(
        dwg, DwgMtextWire(an.dimensionTextOverride, an.fontFamily).c_str());
    // DXF 53 turns the text away from its default. A label along its line (as the DIM commands and the import
    // set it) is the default, written as 0, so an unturned dimension round-trips unchanged.
    constexpr double kSameRotationRad = 1e-4;  // float label rotation against the double geometry's
    const bool reversed = std::isfinite(lineTextRotation) && std::cos(an.rotationRad - lineTextRotation) < 0.0;
    const bool defaultRotation =
        std::isfinite(lineTextRotation) &&
        std::fabs(CadAngNormalizeMinusPiToPi(an.rotationRad - lineTextRotation - (reversed ? kPi : 0.0))) < kSameRotationRad;
    // Text reading the other way was set in a turned UCS: its direction (group 51, negated) keeps it that way.
    if (defaultRotation && reversed) common->horiz_dir = -an.rotationRad;
    common->text_rotation = defaultRotation ? 0.0 : static_cast<double>(an.rotationRad);
    common->elevation = static_cast<double>(an.insZ);
    if (tiltedDim) {
      // The text point (group 11) in the OCS of the dimension's plane, and that plane (group 210).
      const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
      const ray3d::Vec3 o = ucs::WorldToUcs(ocs, {textMid.x, textMid.y, textMid.z});
      common->text_midpt.x = o.x;
      common->text_midpt.y = o.y;
      common->elevation = o.z;
      common->extrusion = {ocs.zAxis.x, ocs.zAxis.y, ocs.zAxis.z};
    }
    if (anonBlk != nullptr) {
      BITCODE_H blkRef = dwg_find_tablehandle(dwg, (anonBlk->name != nullptr ? anonBlk->name : ""),
                                              "BLOCK");
      if (blkRef != nullptr)
        common->block = dwg_add_handleref(dwg, 5, blkRef->absolute_ref, nullptr);
    }
    apply(common->parent, at);
    if (r2018Write && an.annotative && common->parent != nullptr)
      WriteAnnotativeEntityEed(dwg, common->parent, &an.annotativeVisibleScaleNames);
    AppendDimensionOverrideEed(dwg, common->parent, an.dimOverrides);
    if (annotCtx.enabled && an.annotative && common->parent != nullptr) {
      DwgExportDimContextKind dimCtxKind = DwgExportDimContextKind::Aligned;
      if (an.kind == CadAnnotation::Kind::DimLinear)
        dimCtxKind = DwgExportDimContextKind::Linear;
      else if (an.kind == CadAnnotation::Kind::DimAngular)
        dimCtxKind = DwgExportDimContextKind::Angular;
      DwgExportAttachDimensionAnnotationContext(&annotCtx, common->parent, common, dimCtxKind, an, st);
    }
  }
}
