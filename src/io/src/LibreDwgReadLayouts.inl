static void ImportPaperEntity(PaperLayout& L, AppCommandState& st, Dwg_Data* dwg, Dwg_Object* obj,
                              std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
                              const LegacyLeaderScaleContext& scaleContext) {
  if (obj == nullptr || obj->supertype != DWG_SUPERTYPE_ENTITY || obj->tio.entity == nullptr)
    return;
  Dwg_Object_Entity* ent = obj->tio.entity;
  const EntityAttributes at = AttrFromEnt(dwg, ent);
  const Dwg_Object_Type ty = obj->fixedtype;
  if (ty == DWG_TYPE_VIEWPORT && ent->tio.VIEWPORT != nullptr) {
    const Dwg_Entity_VIEWPORT* e = ent->tio.VIEWPORT;
    // The overall paper-space camera can use viewport number zero or one.
    const bool paperView = e->id <= 1 && e->VIEWTWIST == 0.0 && e->view_target.x == 0.0 &&
        e->view_target.y == 0.0 && std::abs(e->VIEWCTR.x - e->center.x) < 1.e-6 &&
        std::abs(e->VIEWCTR.y - e->center.y) < 1.e-6 && std::abs(e->VIEWSIZE - e->height) < 1.e-6;
    if (paperView) return;
    Viewport vp;
    vp.paperWIn = e->width;
    vp.paperHIn = e->height;
    vp.paperXIn = e->center.x - e->width * 0.5;
    vp.paperYIn = e->center.y - e->height * 0.5;
    if (e->clip_boundary != nullptr) {
      Dwg_Object* clipObj = dwg_resolve_handle_silent(dwg, e->clip_boundary->absolute_ref);
      if (clipObj != nullptr && clipObj->fixedtype == DWG_TYPE_LWPOLYLINE && clipObj->tio.entity != nullptr &&
          clipObj->tio.entity->tio.LWPOLYLINE != nullptr) {
        const Dwg_Entity_LWPOLYLINE* clip = clipObj->tio.entity->tio.LWPOLYLINE;
        if ((clip->flag & 512) != 0 && clip->num_points >= 2 && clip->points != nullptr) {
          vp.clipBoundary.reserve(static_cast<size_t>(clip->num_points));
          bool valid = true;
          for (BITCODE_BL i = 0; i < clip->num_points; ++i) {
            const double bulge = clip->bulges != nullptr && i < clip->num_bulges ? clip->bulges[i] : 0.0;
            const double x = clip->points[i].x, y = clip->points[i].y;
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(bulge)) { valid = false; break; }
            vp.clipBoundary.push_back({x, y, bulge});
          }
          if (!valid) vp.clipBoundary.clear();
        }
      }
    }
    if (e->height > 1.e-6)
      vp.scaleModelPerPaperIn = e->VIEWSIZE / e->height;
    vp.modelCenterX = e->view_target.x;
    vp.modelCenterY = e->view_target.y;
    if (!at.layer.empty() && at.layer != "0")
      vp.layer = at.layer;
    vp.visualStyle = DwgImportVisualStyleFromViewport(dwg, e);
    // Issue #768: view direction, twist, on/off, lock and per-viewport frozen layers.
    vp.on = (e->status_flag & 32768) != 0 && (e->id == 0 || e->on_off != 0);
    vp.locked = (e->status_flag & 16384) != 0;
    vp.hidePlot = (e->status_flag & 2048) != 0;
    vp.camPerspective = (e->status_flag & 1) != 0;
    if (vp.camPerspective && e->LENSLENGTH > 1.e-6)
      vp.camFovDeg = static_cast<float>(2.0 * std::atan(35.0 / (2.0 * e->LENSLENGTH)) * (180.0 / kPi));
    if (e->UCSVP) {
      vp.activeUcs.origin = {e->ucsorg.x - st.drawing.worldDocumentOriginX, e->ucsorg.y - st.drawing.worldDocumentOriginY,
                             e->ucsorg.z};
      vp.activeUcs.xAxis = {e->ucsxdir.x, e->ucsxdir.y, e->ucsxdir.z};
      vp.activeUcs.yAxis = {e->ucsydir.x, e->ucsydir.y, e->ucsydir.z};
      vp.activeUcs.zAxis = ray3d::Normalize(ray3d::Cross(vp.activeUcs.xAxis, vp.activeUcs.yAxis));
    }
    if (e->parent != nullptr && e->parent->xdicobjhandle != nullptr) {
      Dwg_Object* xdict = dwg_resolve_handle_silent(dwg, e->parent->xdicobjhandle->absolute_ref);
      if (xdict != nullptr && xdict->tio.object != nullptr && xdict->tio.object->tio.DICTIONARY != nullptr) {
        Dwg_Object_DICTIONARY* dict = xdict->tio.object->tio.DICTIONARY;
        for (BITCODE_BL di = 0; di < dict->numitems; ++di) {
          if (dict->texts[di] == nullptr || FromT(dwg, dict->texts[di]) != "ASDK_XREC_ANNOTATION_SCALE_INFO")
            continue;
          Dwg_Object* xrObj = dict->itemhandles[di] != nullptr
                                  ? dwg_resolve_handle_silent(dwg, dict->itemhandles[di]->absolute_ref) : nullptr;
          if (xrObj == nullptr || xrObj->tio.object == nullptr || xrObj->tio.object->tio.XRECORD == nullptr)
            continue;
          for (Dwg_Resbuf* rb = xrObj->tio.object->tio.XRECORD->xdata; rb != nullptr; rb = rb->nextrb) {
            if (rb->type != 340) continue;
            Dwg_Object* scaleObj = dwg_resolve_handle_silent(dwg, rb->value.absref);
            if (scaleObj != nullptr && scaleObj->fixedtype == DWG_TYPE_SCALE && scaleObj->tio.object != nullptr &&
                scaleObj->tio.object->tio.SCALE != nullptr)
              vp.annotationScaleName = LayoutNameFromT(dwg, scaleObj->tio.object->tio.SCALE->name);
          }
        }
      }
    }
    // AutoCAD stores viewport color overrides on each LAYER extension dictionary, keyed by the
    // viewport handle. This is independent of an entity's own color and survives outside GoSurvey.
    for (BITCODE_BL oi = 0; oi < dwg->num_objects; ++oi) {
      Dwg_Object* layerObj = &dwg->object[oi];
      if (layerObj->fixedtype != DWG_TYPE_LAYER || layerObj->tio.object == nullptr ||
          layerObj->tio.object->tio.LAYER == nullptr || layerObj->tio.object->xdicobjhandle == nullptr)
        continue;
      Dwg_Object* layerDictObj = dwg_resolve_handle_silent(dwg, layerObj->tio.object->xdicobjhandle->absolute_ref);
      if (layerDictObj == nullptr || layerDictObj->tio.object == nullptr ||
          layerDictObj->tio.object->tio.DICTIONARY == nullptr)
        continue;
      Dwg_Object_DICTIONARY* layerDict = layerDictObj->tio.object->tio.DICTIONARY;
      for (BITCODE_BL di = 0; di < layerDict->numitems; ++di) {
        if (layerDict->texts[di] == nullptr || FromT(dwg, layerDict->texts[di]) != "ADSK_XREC_LAYER_COLOR_OVR")
          continue;
        Dwg_Object* xrObj = layerDict->itemhandles[di] != nullptr
                                ? dwg_resolve_handle_silent(dwg, layerDict->itemhandles[di]->absolute_ref) : nullptr;
        if (xrObj == nullptr || xrObj->tio.object == nullptr || xrObj->tio.object->tio.XRECORD == nullptr)
          continue;
        bool inOverride = false;
        BITCODE_HV overrideViewport = 0;
        for (Dwg_Resbuf* rb = xrObj->tio.object->tio.XRECORD->xdata; rb != nullptr; rb = rb->nextrb) {
          if (rb->type == 102 && rb->value.str.u.data != nullptr) {
            const std::string tag = libredwgcad_detail::DecodeDwgString(rb->value.str.u.data, rb->value.str.is_tu != 0);
            if (tag.find("ADSK_LYR_COLOR_OVERRIDE") != std::string::npos)
              inOverride = true;
            else if (tag.find("}") != std::string::npos)
              inOverride = false;
          } else if (inOverride && rb->type == 335) {
            overrideViewport = rb->value.absref;
          } else if (inOverride && rb->type == 420 && overrideViewport == obj->handle.value) {
            char color[16];
            const unsigned rgb = static_cast<unsigned>(rb->value.i32) & 0xFFFFFFu;
            std::snprintf(color, sizeof(color), "#%06X", rgb);
            vp.vpColorLayers.push_back(LayoutNameFromT(dwg, layerObj->tio.object->tio.LAYER->name));
            vp.vpColorValues.emplace_back(color);
          }
        }
      }
    }
    {
      const double len = std::sqrt(e->VIEWDIR.x * e->VIEWDIR.x + e->VIEWDIR.y * e->VIEWDIR.y +
                                   e->VIEWDIR.z * e->VIEWDIR.z);
      if (len > 1e-9) {
        const double vx = e->VIEWDIR.x / len, vy = e->VIEWDIR.y / len, vz = e->VIEWDIR.z / len;
        vp.camElevationDeg = static_cast<float>(std::asin(std::clamp(vz, -1.0, 1.0)) * (180.0 / kPi));
        vp.camAzimuthDeg = (std::fabs(vx) + std::fabs(vy) < 1e-9)
                               ? 0.f
                               : static_cast<float>(std::atan2(-vx, -vy) * (180.0 / kPi));
      }
      const double roll = std::remainder(-e->VIEWTWIST, 2 * kPi);
      // Older GoSurvey exports duplicated the world center in both fields. The trailer proves the file
      // is ours: an AutoCAD viewport can legitimately hold equal values.
      const bool legacyCenter = scaleContext.goSurveyWritten && (e->VIEWCTR.x != 0.0 || e->VIEWCTR.y != 0.0) &&
                                e->VIEWCTR.x == e->view_target.x && e->VIEWCTR.y == e->view_target.y;
      if (legacyCenter) {
        vp.camRollDeg = static_cast<float>(-roll * (180.0 / kPi));
      } else {
        vp.camRollDeg = static_cast<float>(roll * (180.0 / kPi));
        if (std::fabs(e->VIEWDIR.x) + std::fabs(e->VIEWDIR.y) < 1.e-9 && e->VIEWDIR.z > 0.0) {
          vp.modelCenterX += std::cos(roll) * e->VIEWCTR.x - std::sin(roll) * e->VIEWCTR.y;
          vp.modelCenterY += std::sin(roll) * e->VIEWCTR.x + std::cos(roll) * e->VIEWCTR.y;
        } else {
          Camera camera;
          camera.azimuthDeg = vp.camAzimuthDeg;
          camera.elevationDeg = vp.camElevationDeg;
          camera.rollDeg = vp.camRollDeg;
          const auto right = camera.RightWorld(), up = camera.UpWorld();
          vp.modelCenterX += right.x * e->VIEWCTR.x + up.x * e->VIEWCTR.y;
          vp.modelCenterY += right.y * e->VIEWCTR.x + up.y * e->VIEWCTR.y;
        }
      }
    }
    for (BITCODE_BL fi = 0; fi < e->num_frozen_layers && e->frozen_layers != nullptr; ++fi) {
      const Dwg_Object* lo = e->frozen_layers[fi] != nullptr ? e->frozen_layers[fi]->obj : nullptr;
      if (lo == nullptr && e->frozen_layers[fi] != nullptr)
        lo = dwg_resolve_handle_silent(dwg, e->frozen_layers[fi]->absolute_ref);
      if (lo != nullptr && lo->fixedtype == DWG_TYPE_LAYER && lo->tio.object != nullptr &&
          lo->tio.object->tio.LAYER != nullptr)
        vp.frozenLayers.push_back(LayoutNameFromT(dwg, lo->tio.object->tio.LAYER->name));
    }
    L.viewports.push_back(vp);
    return;
  }
  if (ty == DWG_TYPE_LINE && ent->tio.LINE != nullptr) {
    const Dwg_Entity_LINE* e = ent->tio.LINE;
    L.paperLines.push_back(e->start.x);
    L.paperLines.push_back(e->start.y);
    L.paperLines.push_back(e->start.z);
    L.paperLines.push_back(e->end.x);
    L.paperLines.push_back(e->end.y);
    L.paperLines.push_back(e->end.z);
    L.paperLineAttrs.push_back(at);
    return;
  }
  if (ty == DWG_TYPE_INSERT && ent->tio.INSERT != nullptr) {
    if (ImportNamedInsertAsBlockRef(st, dwg, ent, at, skipHist, degenerateExtrusions, 0.0, 0.0, L.paperBlockRefs,
                                    L.paperBlockRefAttrs, nullptr, scaleContext))
      return;
  }
  // REQ-457 / issue #1010: an IMAGE on a sheet, placed from its IMAGEDEF path and pixel size. A file that is no
  // longer there is unloaded and logged, and the rest of the sheet still loads (REQ-173).
  if (ty == DWG_TYPE_IMAGE && ent->tio.IMAGE != nullptr) {
    const Dwg_Entity_IMAGE* e = ent->tio.IMAGE;
    const Dwg_Object* d = e->imagedef != nullptr ? dwg_resolve_handle_silent(dwg, e->imagedef->absolute_ref) : nullptr;
    if (d == nullptr || d->tio.object == nullptr || d->tio.object->tio.IMAGEDEF == nullptr) {
      NoteSkip(skipHist, "sheet IMAGE without an image definition (REQ-457)");
      return;
    }
    const Dwg_Object_IMAGEDEF* def = d->tio.object->tio.IMAGEDEF;
    CadRasterImage im;
    im.path = FromT(dwg, def->file_path);
    im.pixelW = static_cast<int>(std::lround(def->image_size.x > 0.0 ? def->image_size.x : e->image_size.x));
    im.pixelH = static_cast<int>(std::lround(def->image_size.y > 0.0 ? def->image_size.y : e->image_size.y));
    im.insX = e->pt0.x;
    im.insY = e->pt0.y;
    const double pw = static_cast<double>(std::max(im.pixelW, 1));
    const double ph = static_cast<double>(std::max(im.pixelH, 1));
    im.width = std::hypot(e->uvec.x, e->uvec.y) * pw;
    im.height = std::hypot(e->vvec.x, e->vvec.y) * ph;
    im.rotationRad = std::atan2(e->uvec.y, e->uvec.x);
    if (!std::filesystem::exists(std::filesystem::u8path(im.path))) {
      NoteSkip(skipHist, "sheet IMAGE unloaded: its file is missing (REQ-457)");
      return;
    }
    L.paperImages.push_back(im);
    L.paperImageAttrs.push_back(at);
    return;
  }
  if (ty == DWG_TYPE_BLOCK || ty == DWG_TYPE_ENDBLK)
    return;
  // REQ-113 / issue #765: TEXT, MTEXT, CIRCLE, ARC, ELLIPSE and polylines reuse the model-space reader.
  // They land in a scratch state with origin 0 and 1 model unit per plotted inch, so every number is
  // already in paper inches, then move into the layout's own stores.
  if (ty == DWG_TYPE_TEXT || ty == DWG_TYPE_MTEXT || ty == DWG_TYPE_CIRCLE || ty == DWG_TYPE_ARC ||
      ty == DWG_TYPE_ELLIPSE || ty == DWG_TYPE_LWPOLYLINE || ty == DWG_TYPE_POLYLINE_2D ||
      ty == DWG_TYPE_DIMENSION_ALIGNED || ty == DWG_TYPE_DIMENSION_LINEAR || ty == DWG_TYPE_DIMENSION_ANG3PT ||
      ty == DWG_TYPE_DIMENSION_ANG2LN || ty == DWG_TYPE_DIMENSION_RADIUS || ty == DWG_TYPE_DIMENSION_DIAMETER ||
      ty == DWG_TYPE_DIMENSION_ORDINATE || ty == DWG_TYPE_HATCH || ty == DWG_TYPE_MULTILEADER || ty == DWG_TYPE_LEADER ||
      ty == DWG_TYPE_TABLE || ty == DWG_TYPE_POINT || ty == DWG_TYPE_SPLINE) {
    AppCommandState scratch;
    scratch.drawing.worldDocumentOriginX = 0.0;
    scratch.drawing.worldDocumentOriginY = 0.0;
    scratch.drawing.modelUnitsPerPlottedInch = 1.f;
    // The model-space reader drops paper-space entities (entmode 1); this IS the sheet, so read it as model.
    const auto savedEntMode = ent->entmode;
    ent->entmode = 2;
    LegacyLeaderScaleContext sheetContext = scaleContext;
    sheetContext.modelSpace = false;  // issue #1685: annotative objects on a sheet are 1:1
    ImportObject(scratch, dwg, obj, Xf2{}, 0, skipHist, degenerateExtrusions, nullptr, sheetContext);
    ent->entmode = savedEntMode;
    // A sheet TEXT keeps its top-left; the file has its baseline (paper inches: 1 unit per inch).
    for (CadAnnotation& an : scratch.drawing.cadAnnotations)
      CadPaperTextBaselineShift(an, CadAnnotationHeightWorld(an, 1.0), true);
    AppendScratchToPaperLayout(L, scratch);
    return;
  }
  const std::string skipName = std::string("paper-space entity (unsupported type ") +
                               (obj->dxfname != nullptr ? obj->dxfname : "?") + ")";
  NoteSkip(skipHist, skipName.c_str());
}

/// Records where \p entity went, if it added one dimension to \p annotations (which had \p countBefore).
static void NoteImportedDimension(const Dwg_Object& entity, int layout, const std::vector<CadAnnotation>& annotations,
                                  size_t countBefore, ImportedDimensions* dimensionsByHandle) {
  if (dimensionsByHandle && annotations.size() == countBefore + 1 && CadAnnotationIsDimension(annotations.back()) &&
      (entity.fixedtype == DWG_TYPE_DIMENSION_LINEAR || entity.fixedtype == DWG_TYPE_DIMENSION_ALIGNED ||
       entity.fixedtype == DWG_TYPE_DIMENSION_ANG3PT))
    dimensionsByHandle->emplace(entity.handle.value, ImportedDimension{layout, countBefore});
}

static void ImportPaperLayoutsFromDwg(AppCommandState& st, Dwg_Data* dwg,
                                      std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
                                      const LegacyLeaderScaleContext& scaleContext,
                                      ImportedDimensions* dimensionsByHandle) {
  st.drawing.paperLayouts.clear();
  struct LayoutRow {
    int tab = 0;
    Dwg_Object* layObj = nullptr;
    std::string name;
  };
  std::vector<LayoutRow> rows;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_LAYOUT || o->tio.object == nullptr ||
        o->tio.object->tio.LAYOUT == nullptr)
      continue;
    Dwg_Object_LAYOUT* lo = o->tio.object->tio.LAYOUT;
    const std::string name = LayoutNameFromT(dwg, lo->layout_name);
    if (name == "Model")
      continue;
    rows.push_back({static_cast<int>(lo->tab_order), o, name});
  }
  std::sort(rows.begin(), rows.end(), [](const LayoutRow& a, const LayoutRow& b) {
    if (a.tab != b.tab)
      return a.tab < b.tab;
    return a.name < b.name;
  });
  for (const LayoutRow& row : rows) {
    Dwg_Object_LAYOUT* lo = row.layObj->tio.object->tio.LAYOUT;
    PaperLayout pl;
    pl.name = row.name.empty() ? "Layout" : row.name;
    {
      // Issue #768 / REQ-113: the sheet's own size and orientation (finding I5; it used to be ANSI B).
      const Dwg_Object_PLOTSETTINGS& ps = lo->plotsettings;
      // PLOTSETTINGS always stores the physical media dimensions in millimeters.
      const double rw = ps.paper_width / 25.4, rh = ps.paper_height / 25.4;
      if (std::isfinite(rw) && std::isfinite(rh) && rw > 1.0 && rh > 1.0) {
        const bool rotated = (ps.plot_rotation_mode & 1) != 0;
        const double sheetW = rotated ? rh : rw, sheetH = rotated ? rw : rh;
        pl.portraitWidthIn = std::min(sheetW, sheetH);
        pl.portraitHeightIn = std::max(sheetW, sheetH);
        pl.landscape = sheetW > sheetH;
        pl.presetIdx = -1;
        for (int pi = 0; pi < kPaperSizePresetCount; ++pi)
          if (std::fabs(kPaperSizePresets[pi].widthIn - pl.portraitWidthIn) < 0.02 &&
              std::fabs(kPaperSizePresets[pi].heightIn - pl.portraitHeightIn) < 0.02)
            pl.presetIdx = pi;
      }
    }
    Dwg_Object* blk = LayoutPaperBlockObject(dwg, lo);
    if (blk != nullptr) {
      std::unordered_set<BITCODE_HV> clipBoundaryHandles;
      for (Dwg_Object* e = get_first_owned_entity(blk); e != nullptr; e = get_next_owned_entity(blk, e)) {
        if (e->fixedtype == DWG_TYPE_VIEWPORT && e->tio.entity != nullptr &&
            e->tio.entity->tio.VIEWPORT != nullptr && e->tio.entity->tio.VIEWPORT->clip_boundary != nullptr)
          clipBoundaryHandles.insert(e->tio.entity->tio.VIEWPORT->clip_boundary->absolute_ref);
      }
      for (Dwg_Object* e = get_first_owned_entity(blk); e != nullptr; e = get_next_owned_entity(blk, e)) {
        if (e->supertype == DWG_SUPERTYPE_ENTITY && e->tio.entity != nullptr) {
          const BITCODE_BL entityIndex = e->tio.entity->objid;
          if (entityIndex >= 0 && static_cast<BITCODE_BL>(entityIndex) < dwg->num_objects &&
              clipBoundaryHandles.count(dwg->object[entityIndex].handle.value) != 0)
            continue;
        }
        const size_t textsBefore = pl.paperTexts.size();
        ImportPaperEntity(pl, st, dwg, e, skipHist, degenerateExtrusions, scaleContext);
        NoteImportedDimension(*e, static_cast<int>(st.drawing.paperLayouts.size()), pl.paperTexts, textsBefore,
                              dimensionsByHandle);
      }
    }
    for (CadTable& table : pl.paperTables)  // a style's margins are the same number of units on the sheet as in the model
      table.styleMarginScale = std::max<double>(st.drawing.modelUnitsPerPlottedInch, 1.e-6);
    st.drawing.paperLayouts.push_back(std::move(pl));
  }
}

extern "C" void dwg_set_next_objhandle(Dwg_Object* obj);
extern "C" void dwg_resolve_objectrefs_silent(Dwg_Data* dwg);

// LibreDWG has no dwg_add_SCALE (HAVE_NO_DWG_ADD_SCALE). Hand-build AcDbScale objects the same way
// WriteDwgGeoData hand-builds GEODATA — enough for ImportAnnotationScales' object scan on reopen.
static int EnsureDwgScaleClassNumber(Dwg_Data* dwg) {
  if (dwg == nullptr || dwg->dwg_class == nullptr)
    return -1;
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    const char* dxfname = dwg->dwg_class[i].dxfname;
    if (dxfname != nullptr && std::strcmp(dxfname, "SCALE") == 0)
      return static_cast<int>(dwg->dwg_class[i].number);
  }
  return dwg_add_class(dwg, "SCALE", "AcDbScale", "ObjectDBX Classes", false);
}
