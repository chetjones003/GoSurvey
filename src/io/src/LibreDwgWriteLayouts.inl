// AutoCAD takes the first VIEWPORT of a layout's block as the sheet itself: its view of the paper. Without one it
// uses the first model viewport instead, and the sheet opens looking at empty space.
static void WriteSheetViewport(const PaperLayout& L, Dwg_Object_BLOCK_HEADER* ps, Dwg_Data* dwg,
                               DwgExportVisualStyleContext* vsCtx) {
  Dwg_Entity_VIEWPORT* vp = dwg_add_VIEWPORT(ps, "");
  if (vp == nullptr)
    return;
  vp->center.x = vp->VIEWCTR.x = L.sheetWidthIn() * 0.5;
  vp->center.y = vp->VIEWCTR.y = L.sheetHeightIn() * 0.5;
  vp->width = L.sheetWidthIn() * 1.05;  // a little desk around the sheet, as AutoCAD leaves
  vp->height = vp->VIEWSIZE = L.sheetHeightIn() * 1.05;
  vp->on_off = 1;
  vp->id = 1;
  vp->status_flag = 32 | 32768 | 262144 | 524288;  // the flags AutoCAD gives it
  vp->use_default_lights = 1;
  vp->default_lighting_type = 1;
  vp->ambient_color.index = 250;
  vp->ambient_color.method = DWG_COLOR_METHOD_ACI;
  vp->ambient_color.rgb = 0x00333333u;
  if (vsCtx != nullptr)
    DwgExportSetPaperViewportVisualStyle(dwg, vsCtx, vp, VisualStyle::Wireframe2D);
}

/// \p sheet with nothing annotative on it. A sheet always reads at 1:1, so its objects are written at the size they
/// have: AutoCAD hides an annotative object that lacks the sheet's scale and resizes one that has only model scales.
static PaperLayout SheetAtPlottedSize(PaperLayout sheet) {
  for (CadAnnotation& text : sheet.paperTexts) text.annotative = false;
  for (CadMultileader& leader : sheet.paperMultileaders) leader.annotative = leader.label.annotative = false;
  for (CadFilledRegion& fill : sheet.paperFilledRegions) fill.annotative = false;
  for (CadBlockRef& block : sheet.paperBlockRefs) block.annotative = false;
  return sheet;
}

static void WritePaperLayoutContent(const PaperLayout& L, Dwg_Object_BLOCK_HEADER* ps, TableWriter& tw,
                                    const AppCommandState& st, DwgExportFieldContext* fldCtx,
                                    DwgExportVisualStyleContext* vsCtx, DwgSaveVersion outputVersion,
                                    bool flattenPaperMultileaders) {
  if (ps == nullptr)
    return;
  auto apply = [&](Dwg_Object_Entity* ent, const EntityAttributes* a) {
    if (a != nullptr)
      tw.Apply(ent, *a);
  };
  WriteSheetViewport(L, ps, tw.dwg, vsCtx);
  for (size_t i = 0; i + 5 < L.paperLines.size(); i += 6) {
    dwg_point_3d a{};
    dwg_point_3d b{};
    a.x = static_cast<double>(L.paperLines[i]);
    a.y = static_cast<double>(L.paperLines[i + 1]);
    a.z = static_cast<double>(L.paperLines[i + 2]);
    b.x = static_cast<double>(L.paperLines[i + 3]);
    b.y = static_cast<double>(L.paperLines[i + 4]);
    b.z = static_cast<double>(L.paperLines[i + 5]);
    Dwg_Entity_LINE* e = dwg_add_LINE(ps, &a, &b);
    if (e != nullptr) {
      const size_t seg = i / 6;
      apply(e->parent, seg < L.paperLineAttrs.size() ? &L.paperLineAttrs[seg] : nullptr);
    }
  }
  int nextVpId = 2;
  for (const Viewport& gv : L.viewports) {
    Dwg_Entity_VIEWPORT* vp = dwg_add_VIEWPORT(ps, "");
    if (vp == nullptr)
      continue;
    if (gv.clipBoundary.size() >= 3) {
      std::vector<dwg_point_2d> boundaryPoints;
      boundaryPoints.reserve(gv.clipBoundary.size());
      for (const Viewport::ClipVertex& point : gv.clipBoundary)
        boundaryPoints.push_back({static_cast<double>(point.xIn), static_cast<double>(point.yIn)});
      if (Dwg_Entity_LWPOLYLINE* clip = dwg_add_LWPOLYLINE(ps, static_cast<unsigned>(boundaryPoints.size()),
                                                            boundaryPoints.data())) {
        clip->flag = static_cast<BITCODE_BS>(clip->flag | 512 | 16); // closed with per-vertex bulges
        clip->num_bulges = static_cast<BITCODE_BL>(gv.clipBoundary.size());
        clip->bulges = static_cast<BITCODE_BD*>(std::calloc(gv.clipBoundary.size(), sizeof(BITCODE_BD)));
        if (clip->bulges != nullptr) {
          for (size_t i = 0; i < gv.clipBoundary.size(); ++i)
            clip->bulges[i] = static_cast<double>(gv.clipBoundary[i].bulge);
          clip->parent->invisible = 1; // the native VIEWPORT frame presents this boundary to the user
          const BITCODE_BL clipIndex = clip->parent->objid;
          if (clipIndex >= 0 && static_cast<BITCODE_BL>(clipIndex) < tw.dwg->num_objects)
            vp->clip_boundary = dwg_add_handleref(tw.dwg, 5, tw.dwg->object[clipIndex].handle.value, nullptr);
        } else {
          clip->flag = static_cast<BITCODE_BS>(clip->flag & ~16);
          clip->num_bulges = 0;
        }
      }
    }
    const double cx = gv.paperXIn + gv.paperWIn * 0.5;
    const double cy = gv.paperYIn + gv.paperHIn * 0.5;
    vp->center.x = static_cast<double>(cx);
    vp->center.y = static_cast<double>(cy);
    vp->center.z = 0.0;
    vp->width = static_cast<double>(gv.paperWIn);
    vp->height = static_cast<double>(gv.paperHIn);
    vp->on_off = gv.on ? 1 : 0;
    vp->id = static_cast<BITCODE_RS>(nextVpId++);
    vp->render_mode = gv.visualStyle == VisualStyle::Shaded
                          ? 4
                          : (gv.visualStyle == VisualStyle::Hidden ? 2 : 0);
    // AutoCAD-authored paper viewports carry default 3D lighting even when
    // their visual style is 2D Wireframe. Leaving these fields zero makes
    // AutoCAD reject the visual-style link on the active paper viewport.
    vp->use_default_lights = 1;
    vp->default_lighting_type = 1;
    vp->ambient_color.index = 250;
    vp->ambient_color.method = DWG_COLOR_METHOD_ACI;
    vp->ambient_color.rgb = 0x00333333u;
    vp->view_target.x = gv.modelCenterX;
    vp->view_target.y = gv.modelCenterY;
    vp->view_target.z = 0.0;
    {
      // Issue #768: the camera as DWG's VIEWDIR (target -> camera) and twist. Plan view is (0,0,1).
      const double az = static_cast<double>(gv.camAzimuthDeg) * (kPi / 180.0);
      const double el = static_cast<double>(gv.camElevationDeg) * (kPi / 180.0);
      vp->VIEWDIR.x = -std::sin(az) * std::cos(el);
      vp->VIEWDIR.y = -std::cos(az) * std::cos(el);
      vp->VIEWDIR.z = std::sin(el);
      vp->VIEWTWIST = -static_cast<double>(gv.camRollDeg) * (kPi / 180.0);
    }
    vp->VIEWCTR.x = 0.0;
    vp->VIEWCTR.y = 0.0;
    const double sc = gv.safeScale();
    vp->VIEWSIZE = static_cast<double>(gv.paperHIn) * static_cast<double>(sc);
    vp->LENSLENGTH = gv.camPerspective
                          ? 35.0 / (2.0 * std::tan(std::clamp(static_cast<double>(gv.camFovDeg), 1.0, 179.0) *
                                                  (kPi / 360.0)))
                          : 50.0;
    vp->status_flag = (gv.camPerspective ? 1 : 0) | 32 | (gv.hidePlot ? 2048 : 0) |
                      (gv.locked ? 16384 : 0) | (gv.on ? 32768 : 0) | (vp->clip_boundary != nullptr ? 65536 : 0);
    {
      std::vector<BITCODE_H> frozen;
      for (const std::string& name : gv.frozenLayers)
        if (BITCODE_H h = dwg_find_tablehandle(tw.dwg, name.c_str(), "LAYER"))
          frozen.push_back(dwg_add_handleref(tw.dwg, 4, h->absolute_ref, nullptr));
      if (!frozen.empty()) {
        vp->frozen_layers = static_cast<BITCODE_H*>(std::calloc(frozen.size(), sizeof(BITCODE_H)));
        if (vp->frozen_layers != nullptr) {
          std::copy(frozen.begin(), frozen.end(), vp->frozen_layers);
          vp->num_frozen_layers = static_cast<BITCODE_BL>(frozen.size());
        }
      }
    }
    vp->UCSVP = 1;
    vp->ucsorg.x = gv.activeUcs.origin.x + st.drawing.worldDocumentOriginX;
    vp->ucsorg.y = gv.activeUcs.origin.y + st.drawing.worldDocumentOriginY;
    vp->ucsorg.z = gv.activeUcs.origin.z;
    vp->ucsxdir.x = gv.activeUcs.xAxis.x;
    vp->ucsxdir.y = gv.activeUcs.xAxis.y;
    vp->ucsxdir.z = gv.activeUcs.xAxis.z;
    vp->ucsydir.x = gv.activeUcs.yAxis.x;
    vp->ucsydir.y = gv.activeUcs.yAxis.y;
    vp->ucsydir.z = gv.activeUcs.yAxis.z;
    // Annotation scale is an AutoCAD viewport extension-dictionary XRECORD referencing
    // the drawing's native SCALE object (ASDK_XREC_ANNOTATION_SCALE_INFO).
    if (tw.annotContext != nullptr && !gv.annotationScaleName.empty()) {
      const auto scale = tw.annotContext->scaleNameToHandle.find(gv.annotationScaleName);
      if (scale != tw.annotContext->scaleNameToHandle.end() && vp->parent != nullptr) {
        const BITCODE_BL ownerIndex = vp->parent->objid;
        Dwg_Object* owner = ownerIndex >= 0 && static_cast<BITCODE_BL>(ownerIndex) < tw.dwg->num_objects
                                ? &tw.dwg->object[ownerIndex] : nullptr;
        if (owner != nullptr && owner->tio.entity->xdicobjhandle == nullptr) {
          Dwg_Object_DICTIONARY* dict = dwg_add_DICTIONARY(tw.dwg, nullptr, nullptr, 0);
          int err = 0;
          Dwg_Object* dictObj = dict != nullptr ? dwg_obj_generic_to_object(dict, &err) : nullptr;
          owner = &tw.dwg->object[ownerIndex];
          if (dictObj != nullptr && err == 0) {
            dictObj->tio.object->ownerhandle = dwg_add_handleref(tw.dwg, 4, owner->handle.value, nullptr);
            dictObj->tio.object->num_reactors = 1;
            dictObj->tio.object->reactors = static_cast<BITCODE_H*>(std::calloc(1, sizeof(BITCODE_H)));
            if (dictObj->tio.object->reactors != nullptr)
              dictObj->tio.object->reactors[0] = dwg_add_handleref(tw.dwg, 4, owner->handle.value, nullptr);
            owner->tio.entity->xdicobjhandle = dwg_add_handleref(tw.dwg, 3, dictObj->handle.value, nullptr);
            owner->tio.entity->is_xdic_missing = 0;
            dict->is_hardowner = 1;
          }
        }
        owner = &tw.dwg->object[ownerIndex];
        Dwg_Object* dictObj = owner->tio.entity->xdicobjhandle != nullptr
                                  ? dwg_resolve_handle_silent(tw.dwg, owner->tio.entity->xdicobjhandle->absolute_ref)
                                  : nullptr;
        if (dictObj != nullptr && dictObj->tio.object != nullptr && dictObj->tio.object->tio.DICTIONARY != nullptr) {
          const BITCODE_HV dictHandle = dictObj->handle.value;
          Dwg_Object_XRECORD* xr = dwg_add_XRECORD(dictObj->tio.object->tio.DICTIONARY,
                                                   "ASDK_XREC_ANNOTATION_SCALE_INFO");
          if (xr != nullptr) {
            const BITCODE_BL xrIndex = xr->parent->objid;
            dwg_add_XRECORD_int32(xr, 90, 1);
            Dwg_Handle h{};
            h.code = 4;
            h.value = scale->second;
            dwg_add_XRECORD_handle(tw.dwg->object[xrIndex].tio.object->tio.XRECORD, 340, h);
            tw.dwg->object[xrIndex].tio.object->ownerhandle = dwg_add_handleref(tw.dwg, 4, dictHandle, nullptr);
            tw.dwg->object[xrIndex].tio.object->xdicobjhandle = dwg_add_handleref(tw.dwg, 3, 0, nullptr);
            tw.dwg->object[xrIndex].tio.object->num_reactors = 1;
            tw.dwg->object[xrIndex].tio.object->reactors = static_cast<BITCODE_H*>(std::calloc(1, sizeof(BITCODE_H)));
            if (tw.dwg->object[xrIndex].tio.object->reactors != nullptr)
              tw.dwg->object[xrIndex].tio.object->reactors[0] = dwg_add_handleref(tw.dwg, 4, dictHandle, nullptr);
          }
        }
      }
    }
    if (vp->parent != nullptr) {
      const BITCODE_BL viewportIndex = vp->parent->objid;
      const BITCODE_HV viewportHandle = viewportIndex >= 0 && static_cast<BITCODE_BL>(viewportIndex) < tw.dwg->num_objects
                                            ? tw.dwg->object[viewportIndex].handle.value : 0;
      for (size_t ci = 0; ci < gv.vpColorLayers.size() && ci < gv.vpColorValues.size(); ++ci)
        AddNativeLayerViewportColor(tw, gv.vpColorLayers[ci], viewportHandle, gv.vpColorValues[ci]);
    }
    if (!gv.layer.empty() && gv.layer != "0") {
      EntityAttributes layerOnly;
      layerOnly.layer = gv.layer;
      apply(vp->parent, &layerOnly);
    }
    if (vsCtx != nullptr)
      DwgExportSetPaperViewportVisualStyle(tw.dwg, vsCtx, vp, gv.visualStyle);
  }
  // REQ-113 / issue #765: the rest of the paper-space set (circles, arcs, ellipses, polylines, TEXT,
  // MTEXT) goes through the block-definition writer: sheet coordinates are paper inches with no
  // document-origin shift, exactly like block-local content. Lines are written above.
  CadBlockContent rest;
  for (size_t i = 0; i + 2 < L.paperCircles.size(); i += 3) {
    rest.userCirclesCxCyZR.insert(rest.userCirclesCxCyZR.end(), {static_cast<double>(L.paperCircles[i]),
                                             static_cast<double>(L.paperCircles[i + 1]), 0.0,
                                             static_cast<double>(L.paperCircles[i + 2])});
  }
  rest.userCircleAttrs = L.paperCircleAttrs;
  rest.userArcs = L.paperArcs;
  rest.userArcAttrs = L.paperArcAttrs;
  rest.userEllipses = L.paperEllipses;
  rest.userEllAttrs = L.paperEllAttrs;
  rest.userPolylineOffsets = L.paperPolyOffsets;
  rest.userPolylineVerts.assign(L.paperPolyVerts.begin(), L.paperPolyVerts.end());
  rest.userPolylineVertsBulge = L.paperPolyVertsBulge;
  rest.userPolylineClosed = L.paperPolyClosed;
  rest.userPolylineAttrs = L.paperPolyAttrs;
  rest.cadAnnotations = L.paperTexts;
  rest.cadAnnotationAttrs = L.paperTextAttrs;
  // A sheet TEXT keeps its top-left; the block writer writes the baseline a TEXT insertion is.
  for (CadAnnotation& an : rest.cadAnnotations)
    CadPaperTextBaselineShift(an, std::max<double>(an.plottedHeightInches, 1e-3), false);
  WriteBlockDefinitionGeometry(ps, rest, tw, 1.0);
  for (size_t i = 0; i < L.paperPoints.size(); ++i) {
    const CadPoint& p = L.paperPoints[i];
    dwg_point_3d pt{p.x, p.y, 0.0};
    if (Dwg_Entity_POINT* e = dwg_add_POINT(ps, &pt))
      apply(e->parent, AttrAt(L.paperPointAttrs, i));
  }
  // REQ-113 / REQ-443: sheet splines keep their control vertices, knots and weights (paper inches, no origin shift).
  WriteSplineEntities(tw, ps, L.paperSplines, L.paperSplineAttrs,
                      [](double x, double y, double z, dwg_point_3d* p) {
                        p->x = static_cast<double>(x);
                        p->y = static_cast<double>(y);
                        p->z = z;
                      });
  for (size_t i = 0; i < L.paperBlockRefs.size(); ++i)
    WriteBlockRefInsertToHeader(ps, tw, st, L.paperBlockRefs[i], AttrAt(L.paperBlockRefAttrs, i), 0.0, 0.0,
                                fldCtx);
  // REQ-457 / issue #1010: sheet raster IMAGE underlays. dwg_add_IMAGE makes the IMAGE and its IMAGEDEF and
  // reactor; the per-pixel vectors, pixel size and image size are set here from the sheet placement.
  for (size_t i = 0; i < L.paperImages.size(); ++i) {
    const CadRasterImage& im = L.paperImages[i];
    dwg_point_3d pt{};
    pt.x = static_cast<double>(im.insX);
    pt.y = static_cast<double>(im.insY);
    Dwg_Entity_IMAGE* e = dwg_add_IMAGE(ps, im.path.c_str(), &pt, 1.0, 0.0);
    if (e == nullptr)
      continue;
    const double pw = static_cast<double>(std::max(im.pixelW, 1));
    const double ph = static_cast<double>(std::max(im.pixelH, 1));
    const double c = std::cos(static_cast<double>(im.rotationRad));
    const double sn = std::sin(static_cast<double>(im.rotationRad));
    e->uvec.x = c * static_cast<double>(im.width) / pw;
    e->uvec.y = sn * static_cast<double>(im.width) / pw;
    e->uvec.z = 0.0;
    e->vvec.x = -sn * static_cast<double>(im.height) / ph;
    e->vvec.y = c * static_cast<double>(im.height) / ph;
    e->vvec.z = 0.0;
    e->image_size.x = pw;
    e->image_size.y = ph;
    // The values AutoCAD writes for a plain attached image: shown and clipped to a rectangle that covers the
    // whole pixel grid (corners at pixel centres -0.5 .. size-0.5).
    e->display_props = 7;
    e->clipping = 0;
    e->clip_mode = 0;
    e->clip_boundary_type = 1;
    e->num_clip_verts = 2;
    e->clip_verts = static_cast<BITCODE_2RD*>(std::calloc(2, sizeof(BITCODE_2RD)));
    if (e->clip_verts != nullptr) {
      e->clip_verts[0].x = -0.5;
      e->clip_verts[0].y = -0.5;
      e->clip_verts[1].x = pw - 0.5;
      e->clip_verts[1].y = ph - 0.5;
    }
    e->fade = 0;
    if (e->imagedef != nullptr) {
      if (Dwg_Object* io = dwg_resolve_handle_silent(tw.dwg, e->imagedef->absolute_ref)) {
        if (io->tio.object != nullptr && io->tio.object->tio.IMAGEDEF != nullptr) {
          Dwg_Object_IMAGEDEF* def = io->tio.object->tio.IMAGEDEF;
          def->image_size = e->image_size;
          def->is_loaded = 1;
          def->resunits = 0;  // AutoCAD writes no resolution units; pixel_size is in drawing units per pixel
          def->pixel_size.x = static_cast<double>(im.width) / pw;
          def->pixel_size.y = static_cast<double>(im.height) / ph;
          // AutoCAD keeps every IMAGEDEF in the named ACAD_IMAGE_DICT dictionary and refuses the file without it.
          const std::string itemName = "GS_IMG_" + std::to_string(static_cast<unsigned long long>(io->handle.value));
          if (BITCODE_H dictRef = dwg_find_dictionary(tw.dwg, "ACAD_IMAGE_DICT")) {
            if (Dwg_Object* dictObj = dwg_ref_object(tw.dwg, dictRef)) {
              if (dictObj->tio.object != nullptr && dictObj->tio.object->tio.DICTIONARY != nullptr) {
                dwg_add_DICTIONARY_item(dictObj->tio.object->tio.DICTIONARY, itemName.c_str(), io->handle.value);
                io->tio.object->ownerhandle = dwg_add_handleref(tw.dwg, 4, dictObj->handle.value, io);
              }
            }
          } else if (Dwg_Object_DICTIONARY* created = dwg_add_DICTIONARY(tw.dwg, "ACAD_IMAGE_DICT", itemName.c_str(),
                                                                         io->handle.value)) {
            if (created->parent != nullptr)
              io->tio.object->ownerhandle = dwg_add_handleref(tw.dwg, 4, dwg_obj_generic_handlevalue(created), io);
          }
        }
      }
    }
    apply(e->parent, AttrAt(L.paperImageAttrs, i));
  }
  // REQ-113 / issue #1010: sheet dimensions are Dim-kind annotations kept in paperTexts (the sheet's text
  // store, which Qt draws). Each is written as a native DIMENSION on this sheet, in paper inches.
  {
    DimWriteState dimState;
    DwgExportAnnotContext dimAnnot;
    DwgExportAnnotContextInit(&dimAnnot, tw.dwg, false);
    const bool r2018Write = LibreDwgVersionFromExport(outputVersion) >= R_2018;
    for (size_t i = 0; i < L.paperTexts.size(); ++i) {
      const CadAnnotation& an = L.paperTexts[i];
      if (CadAnnotationIsDimension(an))
        WriteDimensionAnnotation(tw.dwg, ps, tw, st, an, AttrAt(L.paperTextAttrs, i), 0.0, 0.0, /*onSheet=*/true, r2018Write,
                                 dimAnnot, dimState);
    }
  }
  // Issue #768 / REQ-113: fills -> HATCH and multileaders -> MULTILEADER (R2010+) or LEADER + MTEXT,
  // through the same writers model space uses. Paper inches, so no origin shift and 1 unit per plotted inch.
  DwgExportAnnotContext noAnnot;
  DwgExportAnnotContextInit(&noAnnot, tw.dwg, false);
  for (size_t i = 0; i < L.paperFilledRegions.size(); ++i)
    WriteFilledRegionHatch(tw.dwg, ps, tw, st, L.paperFilledRegions[i], AttrAt(L.paperFilledRegionAttrs, i), 0.0,
                           0.0, false, noAnnot);
  const bool nativeLeaders = LibreDwgVersionFromExport(outputVersion) >= R_2010 && !flattenPaperMultileaders;
  for (size_t i = 0; i < L.paperMultileaders.size(); ++i)
    WriteMultileaderEntity(tw.dwg, ps, tw, st, L.paperMultileaders[i], AttrAt(L.paperMultileaderAttrs, i), 0.0, 0.0,
                           false, nativeLeaders, 1.0, noAnnot);
  const std::uint64_t psHandle = BlockHeaderObjectHandle(ps);
  for (size_t i = 0; i < L.paperTables.size(); ++i) {
    const auto* attrs = AttrAt(L.paperTableAttrs, i);
    if (!flattenPaperMultileaders && outputVersion == DwgSaveVersion::R2018 &&
        dwg_table_export::WriteNativeTable(st, L.paperTables[i], ps, tw, attrs, 0.0, 0.0, 1.0))
      continue;
    dwg_table_export::WriteCadTable(st, L.paperTables[i], ps, tw, attrs, fldCtx, psHandle, 0.0, 0.0, 1.0);
  }
}

static void FillPaperLayoutsFromState(const AppCommandState& st, Dwg_Data* dwg, TableWriter& tw,
                                      std::vector<std::string>& log, DwgExportFieldContext* fldCtx,
                                      DwgExportVisualStyleContext* vsCtx, DwgSaveVersion outputVersion,
                                      bool flattenPaperMultileaders) {
  if (st.drawing.paperLayouts.empty())
    return;
  for (const PaperLayout& L : st.drawing.paperLayouts) {
    for (const EntityAttributes& a : L.paperLineAttrs)
      tw.EnsureLtype(a.linetype);
    for (const std::vector<EntityAttributes>* v :
         {&L.paperFilledRegionAttrs, &L.paperMultileaderAttrs, &L.paperTableAttrs})
      for (const EntityAttributes& a : *v)
        tw.EnsureLtype(a.linetype);
    for (const EntityAttributes& a : L.paperBlockRefAttrs)
      tw.EnsureLtype(a.linetype);
    for (const std::vector<EntityAttributes>* v : {&L.paperCircleAttrs, &L.paperArcAttrs, &L.paperEllAttrs, &L.paperSplineAttrs, &L.paperPointAttrs, &L.paperImageAttrs,
                                                   &L.paperPolyAttrs, &L.paperTextAttrs})
      for (const EntityAttributes& a : *v)
        tw.EnsureLtype(a.linetype);
    (void)L;
  }
  size_t nWritten = 0;
  for (size_t li = 0; li < st.drawing.paperLayouts.size(); ++li) {
    const PaperLayout& L = st.drawing.paperLayouts[li];
    Dwg_Object_BLOCK_HEADER* ps =
        EnsurePaperSpaceBlockHeader(dwg, li, L.name.empty() ? "Layout" : L.name.c_str());
    if (ps == nullptr)
      continue;
    SetDwgLayoutTabName(dwg, ps, L.name.empty() ? "Layout" : L.name);
    SetDwgLayoutPaperSetup(dwg, ps, L, static_cast<int>(li) + 1);
    WritePaperLayoutContent(SheetAtPlottedSize(L), ps, tw, st, fldCtx, vsCtx, outputVersion, flattenPaperMultileaders);
    ++nWritten;
  }
  if (nWritten > 0) {
    log.push_back("CAD export — wrote " + std::to_string(nWritten) +
                  " paper layout(s) with viewports (REQ-170, issue #610).");
  }
}

static Dwg_Object* LayoutPaperBlockObject(Dwg_Data* dwg, const Dwg_Object_LAYOUT* lo) {
  if (dwg == nullptr || lo == nullptr || lo->block_header == nullptr)
    return nullptr;
  Dwg_Object* o = lo->block_header->obj;
  if (o == nullptr)
    o = dwg_resolve_handle_silent(dwg, lo->block_header->absolute_ref);
  return o;
}

static bool IsPaperLayoutEntity(const Dwg_Data* dwg, const Dwg_Object* entityObj) {
  if (dwg == nullptr || entityObj == nullptr || entityObj->supertype != DWG_SUPERTYPE_ENTITY ||
      entityObj->tio.entity == nullptr || entityObj->tio.entity->ownerhandle == nullptr)
    return false;
  const BITCODE_HV ownerHandle = entityObj->tio.entity->ownerhandle->absolute_ref;
  if (ownerHandle == 0)
    return false;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object* layoutObj = &dwg->object[i];
    if (layoutObj->fixedtype != DWG_TYPE_LAYOUT || layoutObj->tio.object == nullptr ||
        layoutObj->tio.object->tio.LAYOUT == nullptr)
      continue;
    const Dwg_Object_LAYOUT* layout = layoutObj->tio.object->tio.LAYOUT;
    if (LayoutNameFromT(dwg, layout->layout_name) == "Model" || layout->block_header == nullptr)
      continue;
    if (layout->block_header->absolute_ref == ownerHandle)
      return true;
  }
  return false;
}
