static bool AppendDwgAnnotationScaleObject(Dwg_Data* dwg, const CadAnnotationScale& entry,
                                         BITCODE_HV* outHandle = nullptr) {
  if (dwg == nullptr || entry.name.empty() || entry.paperUnits <= 0.0 || entry.drawingUnits <= 0.0)
    return false;
  const int classNumber = EnsureDwgScaleClassNumber(dwg);
  if (classNumber < 0)
    return false;
  const BITCODE_BL idx = dwg->num_objects;
  const int added = dwg_add_object(dwg);
  if (added > 0)
    return false;
  if (added < 0)
    dwg_resolve_objectrefs_silent(dwg);
  Dwg_Object* obj = &dwg->object[idx];
  obj->supertype = DWG_SUPERTYPE_OBJECT;
  obj->fixedtype = DWG_TYPE_SCALE;
  obj->type = static_cast<BITCODE_BS>(classNumber);
  obj->dxfname = (dwg->opts & DWG_OPTS_IN) ? _strdup("SCALE") : const_cast<char*>("SCALE");
  obj->name = (dwg->opts & DWG_OPTS_IN) ? _strdup("SCALE") : const_cast<char*>("SCALE");
  obj->tio.object = static_cast<Dwg_Object_Object*>(std::calloc(1, sizeof(Dwg_Object_Object)));
  if (obj->tio.object == nullptr)
    return false;
  obj->tio.object->objid = obj->index;
  obj->tio.object->dwg = dwg;
  auto* sc = static_cast<Dwg_Object_SCALE*>(std::calloc(1, sizeof(Dwg_Object_SCALE)));
  if (sc == nullptr)
    return false;
  obj->tio.object->tio.SCALE = sc;
  sc->parent = obj->tio.object;
  dwg_set_next_objhandle(obj);
  sc->flag = 0;
  sc->name = dwg_add_u8_input(dwg, entry.name.c_str());
  sc->paper_units = static_cast<double>(entry.paperUnits);
  sc->drawing_units = static_cast<double>(entry.drawingUnits);
  sc->is_unit_scale = 0;
  if (outHandle != nullptr)
    *outHandle = obj->handle.value;
  return sc->name != nullptr;
}

static void WriteDwgScaleDictionary(Dwg_Data* dwg, const char* name, const std::vector<BITCODE_HV>& handles) {
  if (handles.empty())
    return;
  Dwg_Object_DICTIONARY* list = nullptr;
  const Dwg_Object* listObj = nullptr;
  if (BITCODE_H existing = dwg_find_dictionary(dwg, name)) {
    Dwg_Object* existingObj = dwg_resolve_handle_silent(dwg, existing->absolute_ref);
    if (existingObj != nullptr && existingObj->fixedtype == DWG_TYPE_DICTIONARY &&
        existingObj->tio.object != nullptr) {
      list = existingObj->tio.object->tio.DICTIONARY;
      listObj = existingObj;
    }
  }
  if (list == nullptr) {
    list = dwg_add_DICTIONARY(dwg, name, nullptr, 0);
    int error = 0;
    listObj = list != nullptr ? dwg_obj_generic_to_object(list, &error) : nullptr;
    if (listObj == nullptr || error != 0)
      return;
  }
  const BITCODE_RLL listHandle = listObj->handle.value;
  std::unordered_set<std::string> usedKeys;
  for (BITCODE_BL k = 0; k < list->numitems; ++k) {
    if (list->texts != nullptr && list->texts[k] != nullptr)
      usedKeys.insert(FromT(dwg, list->texts[k]));
  }
  size_t nextKey = 0;
  for (size_t i = 0; i < handles.size(); ++i) {
    std::string key;
    do {
      key = "A" + std::to_string(nextKey++);
    } while (usedKeys.count(key) != 0);
    usedKeys.insert(key);
    if (dwg_add_DICTIONARY_item(list, key.c_str(), handles[i]) == nullptr)
      continue;
    Dwg_Object* scaleObj = dwg_resolve_handle_silent(dwg, handles[i]);
    if (scaleObj == nullptr || scaleObj->tio.object == nullptr)
      continue;
    auto* scale = scaleObj->tio.object;
    scale->ownerhandle = dwg_add_handleref(dwg, 4, listHandle, scaleObj);
    scale->reactors = static_cast<BITCODE_H*>(std::calloc(1, sizeof(BITCODE_H)));
    if (scale->reactors != nullptr) {
      scale->num_reactors = 1;
      scale->reactors[0] = dwg_add_handleref(dwg, 4, listHandle, nullptr);
    }
  }
}

static void WriteAnnotationScalesFromState(const AppCommandState& st, Dwg_Data* dwg,
                                           std::vector<std::string>& log,
                                           DwgExportAnnotContext* annotCtx, DwgSaveVersion outputVersion) {
  if (dwg == nullptr || st.drawing.annotationScales.empty())
    return;
  if (LibreDwgVersionFromExport(outputVersion) < R_2007)
    return;
  std::unordered_map<std::string, BITCODE_HV> existingScales;
  bool unitScaleMarked = false;
  if (BITCODE_H existingList = dwg_find_dictionary(dwg, "ACAD_SCALELIST")) {
    Dwg_Object* listObj = dwg_resolve_handle_silent(dwg, existingList->absolute_ref);
    if (listObj != nullptr && listObj->fixedtype == DWG_TYPE_DICTIONARY && listObj->tio.object != nullptr &&
        listObj->tio.object->tio.DICTIONARY != nullptr) {
      const Dwg_Object_DICTIONARY* dict = listObj->tio.object->tio.DICTIONARY;
      for (BITCODE_BL k = 0; k < dict->numitems; ++k) {
        if (dict->itemhandles == nullptr || dict->itemhandles[k] == nullptr) continue;
        Dwg_Object* scObj = dwg_resolve_handle_silent(dwg, dict->itemhandles[k]->absolute_ref);
        if (scObj == nullptr || scObj->fixedtype != DWG_TYPE_SCALE || scObj->tio.object == nullptr ||
            scObj->tio.object->tio.SCALE == nullptr)
          continue;
        const Dwg_Object_SCALE* sc = scObj->tio.object->tio.SCALE;
        if (sc->name != nullptr) existingScales.emplace(FromT(dwg, sc->name), scObj->handle.value);
        if (sc->is_unit_scale) unitScaleMarked = true;
      }
    }
  }
  size_t nWritten = 0;
  std::vector<BITCODE_HV> listed;
  for (const CadAnnotationScale& s : st.drawing.annotationScales) {
    if (const auto it = existingScales.find(s.name); it != existingScales.end()) {
      if (Dwg_Object* scObj = dwg_resolve_handle_silent(dwg, it->second);
          scObj != nullptr && scObj->fixedtype == DWG_TYPE_SCALE &&
          scObj->tio.object != nullptr && scObj->tio.object->tio.SCALE != nullptr) {
        Dwg_Object_SCALE* sc = scObj->tio.object->tio.SCALE;
        const double targetPaper = static_cast<double>(s.paperUnits);
        const double targetDrawing = static_cast<double>(s.drawingUnits);
        if (std::fabs(sc->paper_units - targetPaper) > 1e-9 ||
            std::fabs(sc->drawing_units - targetDrawing) > 1e-9) {
          sc->paper_units = targetPaper;
          sc->drawing_units = targetDrawing;
          if (sc->is_unit_scale && targetPaper != targetDrawing) {
            sc->is_unit_scale = 0;
            unitScaleMarked = false;
          } else if (!unitScaleMarked && targetPaper == targetDrawing) {
            sc->is_unit_scale = 1;
            unitScaleMarked = true;
          }
        }
      }
      if (annotCtx != nullptr && it->second != 0)
        DwgExportAnnotContextRegisterScale(annotCtx, s.name, it->second);
      continue;
    }
    BITCODE_HV scaleHandle = 0;
    if (AppendDwgAnnotationScaleObject(dwg, s, &scaleHandle)) {
      ++nWritten;
      listed.push_back(scaleHandle);
      // AutoCAD marks one 1:1 scale as the unit scale.
      if (!unitScaleMarked && s.paperUnits == s.drawingUnits) {
        if (Dwg_Object* scaleObj = dwg_resolve_handle_silent(dwg, scaleHandle))
          scaleObj->tio.object->tio.SCALE->is_unit_scale = 1;
        unitScaleMarked = true;
      }
      if (annotCtx != nullptr && scaleHandle != 0)
        DwgExportAnnotContextRegisterScale(annotCtx, s.name, scaleHandle);
    }
  }
  // AutoCAD resolves CANNOSCALE through ACAD_SCALELIST.
  WriteDwgScaleDictionary(dwg, "ACAD_SCALELIST", listed);
  if (nWritten > 0) {
    log.push_back("CAD export — wrote " + std::to_string(nWritten) +
                  " annotation SCALE object(s) (issue #622).");
  }
}

static void WriteViewportZoomScalesFromState(const AppCommandState& st, Dwg_Data* dwg,
                                             std::vector<std::string>& log, DwgSaveVersion outputVersion) {
  if (dwg == nullptr || st.drawing.viewportZoomScales.empty())
    return;
  if (LibreDwgVersionFromExport(outputVersion) < R_2007)
    return;
  std::vector<BITCODE_HV> listed;
  for (const CadAnnotationScale& s : st.drawing.viewportZoomScales) {
    CadAnnotationScale tagged = s;
    tagged.name = std::string(kViewportZoomScaleDwgPrefix) + s.name;
    BITCODE_HV scaleHandle = 0;
    if (AppendDwgAnnotationScaleObject(dwg, tagged, &scaleHandle))
      listed.push_back(scaleHandle);
  }
  // GoSurvey preset names belong outside AutoCAD's annotation scale picker.
  WriteDwgScaleDictionary(dwg, "GOSURVEY_VIEWPORT_ZOOM_SCALES", listed);
  if (!listed.empty()) {
    log.push_back("CAD export — wrote " + std::to_string(listed.size()) +
                  " viewport zoom SCALE object(s) (REQ-458).");
  }
}

void FillFromState(const AppCommandState& st, Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
                   std::vector<std::string>& log, DwgSaveVersion outputVersion, bool asDxf) {
  auto world = [&](double lx, double ly, double z, dwg_point_3d* p) {
    p->x = lx + st.drawing.worldDocumentOriginX;
    p->y = ly + st.drawing.worldDocumentOriginY;
    p->z = z;
  };

  const bool r2018Write = LibreDwgVersionFromExport(outputVersion) >= R_2018;
  const bool nativeCivil = !asDxf && outputVersion == DwgSaveVersion::R2018 &&
                           libredwgcivil::HasNativeCivil3dSeed(dwg);

  DwgExportAnnotContext annotCtx;
  DwgExportAnnotContextInit(&annotCtx, dwg, LibreDwgVersionFromExport(outputVersion) >= R_2010);

  TableWriter tw;
  tw.dwg = dwg;
  tw.useTrueColor = DwgSaveVersionUsesR2004Features(outputVersion);
  tw.layerState = &st;
  tw.annotContext = &annotCtx;
  tw.BuildLayerTable(st);
  tw.BuildStyleTable(st, st.drawing.modelUnitsPerPlottedInch);
  tw.BuildDimensionStyleTable(st, st.drawing.modelUnitsPerPlottedInch);
  tw.BuildMleaderStyleTable(st, st.drawing.modelUnitsPerPlottedInch);
  tw.BuildTableStyleTable(st, st.drawing.modelUnitsPerPlottedInch);
  WriteAnnotationScalesFromState(st, dwg, log, &annotCtx, outputVersion);
  WriteViewportZoomScalesFromState(st, dwg, log, outputVersion);
  // Register every linetype the entities reference up front, so no LTYPE table object is created
  // after the entity records have started going into the object array.
  for (const std::vector<EntityAttributes>* v :
       {&st.drawing.userLineAttrs, &st.drawing.userCircleAttrs, &st.drawing.userArcAttrs, &st.drawing.userPolylineAttrs,
        &st.drawing.cadAnnotationAttrs, &st.drawing.userEllAttrs, &st.drawing.cadFilledRegionAttrs}) {
    for (const EntityAttributes& a : *v)
      tw.EnsureLtype(a.linetype);
  }
  auto apply = [&](Dwg_Object_Entity* ent, const EntityAttributes* a) {
    if (a != nullptr)
      tw.Apply(ent, *a);
  };

  DwgExportFieldContext fldCtx;
  DwgExportFieldContextInit(&fldCtx, DwgSaveVersionUsesR2004Features(outputVersion));
  DwgExportVisualStyleContext vsCtx;
  DwgExportVisualStyleContextInit(&vsCtx, LibreDwgVersionFromExport(outputVersion) >= R_2007);
  DwgExportMaterialContext matCtx;
  DwgExportMaterialContextInit(&matCtx, LibreDwgVersionFromExport(outputVersion) >= R_2007);
  std::uint64_t blockOwnerHandle = 0;
  {
    int hdrErr = 0;
    const Dwg_Object* hdrObj = dwg_obj_generic_to_object(hdr, &hdrErr);
    if (hdrObj != nullptr && hdrErr == 0)
      blockOwnerHandle = hdrObj->handle.value;
  }
  auto regEnt = [&](const void* ent, const EntityAttributes* a) {
    if (a != nullptr)
      DwgExportRegisterEntityHandle(&fldCtx, a->id, ent);
  };

  const size_t nSeg = st.drawing.lineCount();
  for (size_t i = 0; i < nSeg; ++i) {
    dwg_point_3d a{}, b{};
    const CadLineRecord ln = st.drawing.line(i);
    world(ln.x0, ln.y0, ln.z0, &a);
    world(ln.x1, ln.y1, ln.z1, &b);
    Dwg_Entity_LINE* e = dwg_add_LINE(hdr, &a, &b);
    if (e != nullptr) {
      const EntityAttributes* la = AttrAt(st.drawing.userLineAttrs, i);
      apply(e->parent, la);
      regEnt(e, la);
    }
  }
  const size_t nC = st.drawing.circleCount();
  for (size_t i = 0; i < nC; ++i) {
    dwg_point_3d c{};
    const CadCircleRecord rec = st.drawing.circle(i);
    world(rec.cx, rec.cy, rec.cz, &c);
    double nx = kFlatNormalX, ny = kFlatNormalY, nz = kFlatNormalZ;
    CircleNormalAt(st.drawing.userCircleNormals, i, &nx, &ny, &nz);
    const bool circFlat = IsFlatNormal(nx, ny, nz);
    dwg_point_3d ext{0.0, 0.0, 1.0};
    if (!circFlat) {
      ucs::Ucs frame;
      if (ucs::FromNormal({0.0, 0.0, 0.0}, {static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz)},
                          &frame)) {
        const ray3d::Vec3 ocs = ucs::WorldToUcs(frame, {c.x, c.y, c.z});
        c.x = ocs.x;
        c.y = ocs.y;
        c.z = ocs.z;
        ext.x = frame.zAxis.x;
        ext.y = frame.zAxis.y;
        ext.z = frame.zAxis.z;
      }
    }
    Dwg_Entity_CIRCLE* e = dwg_add_CIRCLE(hdr, &c, static_cast<double>(rec.r));
    if (e != nullptr) {
      e->extrusion.x = ext.x;
      e->extrusion.y = ext.y;
      e->extrusion.z = ext.z;
      const EntityAttributes* ca = AttrAt(st.drawing.userCircleAttrs, i);
      apply(e->parent, ca);
      regEnt(e, ca);
    }
  }
  for (size_t i = 0; i < st.drawing.userArcs.size(); ++i) {
    const CadArc arc = ArcForExchange(st.drawing.userArcs[i]);
    dwg_point_3d c{};
    world(arc.cx, arc.cy, arc.z, &c);
    const double a0 = static_cast<double>(arc.startRad);
    const double a1 = a0 + static_cast<double>(arc.sweepRad);
    // REQ-312 (GitHub issue #391): a tilted arc's normal is group 210's DWG equivalent — the ARC's
    // own `extrusion` field. Without it every arc exported flat, silently. When the normal is not
    // world +Z the centre (group 10) is an OCS coordinate in the Arbitrary Axis frame the normal
    // defines, exactly as `ocsPointOf` writes it in DxfIo.cpp; `ucs::FromNormal` IS that algorithm
    // and returns the world axes unchanged for +Z, so a flat arc's centre and extrusion are
    // byte-identical to before.
    const bool arcFlat = IsFlatNormal(arc.nx, arc.ny, arc.nz);
    dwg_point_3d ext{0.0, 0.0, 1.0};
    if (!arcFlat) {
      ucs::Ucs frame;
      if (ucs::FromNormal({0.0, 0.0, 0.0},
                          {static_cast<double>(arc.nx), static_cast<double>(arc.ny),
                           static_cast<double>(arc.nz)},
                          &frame)) {
        const ray3d::Vec3 ocs = ucs::WorldToUcs(frame, {c.x, c.y, c.z});
        c.x = ocs.x;
        c.y = ocs.y;
        c.z = ocs.z;
        ext.x = frame.zAxis.x;
        ext.y = frame.zAxis.y;
        ext.z = frame.zAxis.z;
      }
    }
    Dwg_Entity_ARC* e = dwg_add_ARC(hdr, &c, arc.r, DwgAngle(a0), DwgAngle(a1));
    if (e != nullptr) {
      e->extrusion.x = ext.x;
      e->extrusion.y = ext.y;
      e->extrusion.z = ext.z;
      const EntityAttributes* aa = AttrAt(st.drawing.userArcAttrs, i);
      apply(e->parent, aa);
      regEnt(e, aa);
    }
  }
  // REQ-325 / ADR-053 increment 4 — DWG mirror of DxfIo.cpp's split-on-export.
  // A polyline containing a tilted curved segment is split: flat runs stay
  // LWPOLYLINE, each tilted curved edge becomes its own ARC carrying the
  // segment's own plane (IsFlatNormal guard, BulgeArc + BuildTilted...).
  // Closure is not preserved through a split (ADR-053 (e)), same as DXF.
  for (size_t i = 0; i + 1 < st.drawing.userPolylineOffsets.size(); ++i) {
    const int a = st.drawing.userPolylineOffsets[i];
    const int b = st.drawing.userPolylineOffsets[i + 1];
    const int nv = b - a;
    if (nv < 2)
      continue;
    const EntityAttributes* atPtr = AttrAt(st.drawing.userPolylineAttrs, i);
    const bool closed = i < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[i] != 0;

    // Issue #1788: a run that carries a tilted plane (a Civil 3D plate opened from AutoCAD) and lies in
    // it goes back out as one LWPOLYLINE in that plane's OCS, the entity it came from, instead of a
    // POLYLINE_3D. Straight runs only: a tilted curved edge was already split off as its own ARC.
    auto emitTiltedLwPolyline = [&](int vStart, int vEndIncl, bool runClosed) {
      ray3d::Vec3 normal{};
      for (int vi = vStart; vi <= vEndIncl && !(ray3d::Length(normal) > 0.0); ++vi) {
        const size_t k = static_cast<size_t>(vi) * 3;
        if (k + 2 < st.drawing.userPolylineVertsNormal.size() &&
            !IsFlatNormal(st.drawing.userPolylineVertsNormal[k], st.drawing.userPolylineVertsNormal[k + 1],
                          st.drawing.userPolylineVertsNormal[k + 2]))
          normal = {st.drawing.userPolylineVertsNormal[k], st.drawing.userPolylineVertsNormal[k + 1],
                    st.drawing.userPolylineVertsNormal[k + 2]};
      }
      ucs::Ucs frame;
      if (!(ray3d::Length(normal) > 0.0) || !ucs::FromNormal({0.0, 0.0, 0.0}, normal, &frame))
        return false;
      for (int vi = vStart; vi <= vEndIncl; ++vi)
        if (static_cast<size_t>(vi) < st.drawing.userPolylineVertsBulge.size() &&
            st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] != 0.0 && (runClosed || vi != vEndIncl))
          return false;
      std::vector<ray3d::Vec3> ocs;
      double size = 0.0;
      for (int vi = vStart; vi <= vEndIncl; ++vi) {
        const CadPolyVertex v = st.drawing.vertex(static_cast<size_t>(vi));
        ocs.push_back(ucs::WorldToUcs(
            frame, {v.x + st.drawing.worldDocumentOriginX, v.y + st.drawing.worldDocumentOriginY, v.z}));
        size = std::max(size, std::hypot(ocs.back().x - ocs.front().x, ocs.back().y - ocs.front().y));
      }
      // The same plane tolerance as the DXF writer (GitHub #521).
      const double tol = std::max(1e-7 * std::max(size, 1.0), 1e-9);
      for (const ray3d::Vec3& o : ocs)
        if (std::fabs(o.z - ocs.front().z) > tol)
          return false;
      std::vector<dwg_point_2d> pts;
      for (const ray3d::Vec3& o : ocs)
        pts.push_back({o.x, o.y});
      Dwg_Entity_LWPOLYLINE* lw = dwg_add_LWPOLYLINE(hdr, static_cast<int>(pts.size()), pts.data());
      if (lw == nullptr)
        return false;
      lw->extrusion = {frame.zAxis.x, frame.zAxis.y, frame.zAxis.z};
      lw->flag = static_cast<BITCODE_BS>(lw->flag | 1);  // extrusion present (dwg.spec)
      if (ocs.front().z != 0.0) {
        lw->elevation = ocs.front().z;
        lw->flag = static_cast<BITCODE_BS>(lw->flag | 8);
      }
      if (runClosed)
        lw->flag = static_cast<BITCODE_BS>(lw->flag | 512);
      apply(lw->parent, atPtr);
      regEnt(lw, atPtr);
      return true;
    };

    auto emitPolylineRun = [&](int vStart, int vEndIncl, bool runClosed) {
      if (vEndIncl - vStart < 1)
        return;
      const int runNv = vEndIncl - vStart + 1;
      // REQ-057 / REQ-170, issue #603: a vertex whose Z differs from the run's first vertex makes
      // this a genuinely 3D polyline — LWPOLYLINE carries only ONE elevation for the whole run, so
      // writing it there would flatten every other vertex onto the first one's Z (TASK-034 debt).
      // POLYLINE_3D + VERTEX_3D carries a real Z per vertex instead; it does not carry a bulge, so
      // a curved 3D run's curve degrades to straight segments — same precedent as DxfIo's own
      // genuinely-3D-polyline path.
      const double z0 = static_cast<double>(st.drawing.vertex(vStart).z);
      bool is3d = false;
      for (int v = 1; v < runNv; ++v) {
        const size_t k = static_cast<size_t>(vStart + v);
        if (std::fabs(static_cast<double>(st.drawing.vertex(k).z) - z0) > 1e-4) {
          is3d = true;
          break;
        }
      }
      if (emitTiltedLwPolyline(vStart, vEndIncl, runClosed))
        return;
      if (is3d) {
        std::vector<dwg_point_3d> pts3(static_cast<size_t>(runNv));
        for (int v = 0; v < runNv; ++v) {
          const size_t k = static_cast<size_t>(vStart + v);
          pts3[static_cast<size_t>(v)].x =
              static_cast<double>(st.drawing.vertex(k).x) + st.drawing.worldDocumentOriginX;
          pts3[static_cast<size_t>(v)].y =
              static_cast<double>(st.drawing.vertex(k).y) + st.drawing.worldDocumentOriginY;
          pts3[static_cast<size_t>(v)].z = static_cast<double>(st.drawing.vertex(k).z);
        }
        Dwg_Entity_POLYLINE_3D* pl = dwg_add_POLYLINE_3D(hdr, runNv, pts3.data());
        if (pl != nullptr) {
          if (runClosed)
            pl->flag = static_cast<BITCODE_RC>(pl->flag | 1);  // FLAG_POLYLINE_CLOSED
          apply(pl->parent, atPtr);
        }
        return;
      }
      std::vector<dwg_point_2d> pts(static_cast<size_t>(runNv));
      for (int v = 0; v < runNv; ++v) {
        const size_t k = static_cast<size_t>(vStart + v);
        pts[static_cast<size_t>(v)].x =
            static_cast<double>(st.drawing.vertex(k).x) + st.drawing.worldDocumentOriginX;
        pts[static_cast<size_t>(v)].y =
            static_cast<double>(st.drawing.vertex(k).y) + st.drawing.worldDocumentOriginY;
      }
      Dwg_Entity_LWPOLYLINE* lw = dwg_add_LWPOLYLINE(hdr, runNv, pts.data());
      if (lw == nullptr)
        return;
      if (z0 != 0.0) {
        lw->elevation = z0;
        lw->flag = static_cast<BITCODE_BS>(lw->flag | 8);  // elevation present (dwg.spec)
      }
      if (runClosed)
        lw->flag = static_cast<BITCODE_BS>(lw->flag | 512);
      bool anyBulge = false;
      std::vector<double> bulges(static_cast<size_t>(runNv), 0.0);
      for (int v = 0; v < runNv; ++v) {
        const int vi = vStart + v;
        const double b2 = static_cast<size_t>(vi) < st.drawing.userPolylineVertsBulge.size()
                             ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)]
                             : 0.0;
        if (b2 == 0.0)
          continue;
        // A run's LAST vertex may be the split point that fed a tilted edge to
        // emitSyntheticArc above (its own stored normal is still tilted) — its bulge describes
        // the segment that got pulled out as that ARC, not a segment left inside this flat run.
        // Writing it would tell a reader this run curves onward to a point that does not exist.
        double nx = 0.0, ny = 0.0, nz = 1.0;
        const size_t nk = static_cast<size_t>(vi) * 3;
        if (nk + 2 < st.drawing.userPolylineVertsNormal.size()) {
          nx = st.drawing.userPolylineVertsNormal[nk];
          ny = st.drawing.userPolylineVertsNormal[nk + 1];
          nz = st.drawing.userPolylineVertsNormal[nk + 2];
        }
        if (v == runNv - 1 && !IsFlatNormal(nx, ny, nz))
          continue;
        bulges[static_cast<size_t>(v)] = static_cast<double>(b2);
        anyBulge = true;
      }
      if (anyBulge) {
        lw->num_bulges = static_cast<BITCODE_BL>(runNv);
        lw->bulges = static_cast<BITCODE_BD*>(calloc(static_cast<size_t>(runNv), sizeof(BITCODE_BD)));
        if (lw->bulges != nullptr) {
          for (int v = 0; v < runNv; ++v)
            lw->bulges[v] = bulges[static_cast<size_t>(v)];
          lw->flag = static_cast<BITCODE_BS>(lw->flag | 16);
        } else {
          lw->num_bulges = 0;
        }
      }
      apply(lw->parent, atPtr);
      regEnt(lw, atPtr);
    };

    auto emitSyntheticArc = [&](const CadArc& drawn) {
      const CadArc arc = ArcForExchange(drawn);
      dwg_point_3d c{};
      world(arc.cx, arc.cy, arc.z, &c);
      const double a0 = static_cast<double>(arc.startRad);
      const double a1 = a0 + static_cast<double>(arc.sweepRad);
      const bool arcFlat = IsFlatNormal(arc.nx, arc.ny, arc.nz);
      dwg_point_3d ext{0.0, 0.0, 1.0};
      if (!arcFlat) {
        ucs::Ucs frame;
        if (ucs::FromNormal({0.0, 0.0, 0.0},
                            {static_cast<double>(arc.nx), static_cast<double>(arc.ny),
                             static_cast<double>(arc.nz)},
                            &frame)) {
          const ray3d::Vec3 ocs = ucs::WorldToUcs(frame, {c.x, c.y, c.z});
          c.x = ocs.x;
          c.y = ocs.y;
          c.z = ocs.z;
          ext.x = frame.zAxis.x;
          ext.y = frame.zAxis.y;
          ext.z = frame.zAxis.z;
        }
      }
      Dwg_Entity_ARC* e = dwg_add_ARC(hdr, &c, arc.r, DwgAngle(a0), DwgAngle(a1));
      if (e != nullptr) {
        e->extrusion.x = ext.x;
        e->extrusion.y = ext.y;
        e->extrusion.z = ext.z;
        apply(e->parent, atPtr);
        regEnt(e, atPtr);
      }
    };

    auto normalAt = [&](int vi, double* nx, double* ny, double* nz) {
      const size_t k = static_cast<size_t>(vi) * 3;
      if (k + 2 < st.drawing.userPolylineVertsNormal.size()) {
        *nx = st.drawing.userPolylineVertsNormal[k];
        *ny = st.drawing.userPolylineVertsNormal[k + 1];
        *nz = st.drawing.userPolylineVertsNormal[k + 2];
      } else {
        *nx = 0.0;
        *ny = 0.0;
        *nz = 1.0;
      }
    };
    auto bulgeAt = [&](int vi) -> double {
      return static_cast<size_t>(vi) < st.drawing.userPolylineVertsBulge.size()
                 ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)]
                 : 0.0;
    };
    auto isTiltedEdge = [&](int vi) {
      double nx = 0.0, ny = 0.0, nz = 1.0;
      normalAt(vi, &nx, &ny, &nz);
      return bulgeAt(vi) != 0.0 && !IsFlatNormal(nx, ny, nz);
    };

    bool hasTilted = false;
    for (int vi = a; vi + 1 < b; ++vi)
      if (isTiltedEdge(vi)) {
        hasTilted = true;
        break;
      }
    if (closed && nv >= 2 && isTiltedEdge(b - 1))
      hasTilted = true;

    if (!hasTilted) {
      emitPolylineRun(a, b - 1, closed);
      continue;
    }

    int runStart = a;
    for (int vi = a; vi + 1 < b; ++vi) {
      if (!isTiltedEdge(vi))
        continue;
      emitPolylineRun(runStart, vi, false);
      double nx = 0.0, ny = 0.0, nz = 1.0;
      normalAt(vi, &nx, &ny, &nz);
      const ray3d::Vec3 pA{st.drawing.vertex(vi).x,
                           st.drawing.vertex(vi).y,
                           st.drawing.vertex(vi).z};
      const ray3d::Vec3 pB{st.drawing.vertex(static_cast<size_t>((vi + 1))).x,
                           st.drawing.vertex(static_cast<size_t>((vi + 1))).y,
                           st.drawing.vertex(static_cast<size_t>((vi + 1))).z};
      CadArc arc{};
      if (BuildTiltedPolylineSegmentArc(
              pA, pB, static_cast<double>(bulgeAt(vi)),
              ray3d::Vec3{static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz)}, &arc))
        emitSyntheticArc(arc);
      runStart = vi + 1;
    }
    if (closed && nv >= 2 && isTiltedEdge(b - 1)) {
      emitPolylineRun(runStart, b - 1, false);
      double nx = 0.0, ny = 0.0, nz = 1.0;
      normalAt(b - 1, &nx, &ny, &nz);
      const ray3d::Vec3 pA{st.drawing.vertex(static_cast<size_t>((b - 1))).x,
                           st.drawing.vertex(static_cast<size_t>((b - 1))).y,
                           st.drawing.vertex(static_cast<size_t>((b - 1))).z};
      const ray3d::Vec3 pB{st.drawing.vertex(a).x,
                           st.drawing.vertex(a).y,
                           st.drawing.vertex(a).z};
      CadArc arc{};
      if (BuildTiltedPolylineSegmentArc(
              pA, pB, static_cast<double>(bulgeAt(b - 1)),
              ray3d::Vec3{static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz)}, &arc))
        emitSyntheticArc(arc);
    } else {
      emitPolylineRun(runStart, b - 1, false);
    }
  }
  // REQ-366, issue #607: DIMSTYLE is created lazily on the first dimension written below, named
  // from the drawing's one active DimensionStyle (DimensionStyle.hpp: a single style today, not a
  // per-dimension table — see EnsureDimStyleNamed's comment).
  DimWriteState dimState;
  int dimsWritten = 0;
  for (size_t i = 0; i < st.drawing.cadAnnotations.size(); ++i) {
    const CadAnnotation& original = st.drawing.cadAnnotations[i];
    if (original.surveyPointLabelForId >= 0)
      continue;
    const EntityAttributes* at = AttrAt(st.drawing.cadAnnotationAttrs, i);
    if (CadAnnotationIsDimension(original)) {
      WriteDimensionAnnotation(dwg, hdr, tw, st, original, at, st.drawing.worldDocumentOriginX,
                               st.drawing.worldDocumentOriginY, /*onSheet=*/false, r2018Write, annotCtx, dimState);
      ++dimsWritten;
      continue;
    }
    // Issue #1685: AutoCAD reads an annotative object's height and frame at CANNOSCALE, which is written as
    // the active annotation scale, so annotative TEXT/MTEXT is written as it is drawn at that scale.
    const double writtenMup = AnnotativeModelUnitsPerPlottedInch(original, nullptr, st.drawing.modelUnitsPerPlottedInch,
                                                               &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
    const double h = CadAnnotationHeightWorld(original, writtenMup);
    const CadAnnotation an = CadAnnotationAsDrawn(original, nullptr, st.drawing.modelUnitsPerPlottedInch,
                                                  &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
    const BITCODE_BL styleId = tw.StyleObjId(an.styleName);
    if (an.kind == CadAnnotation::Kind::Mtext) {
      // REQ-044 / REQ-170, issue #604: insertion point is the box corner/edge the attachment
      // selects — same convention DxfIo.cpp's MTEXT writer uses (group 71: col = (attach-1)%3,
      // row = (attach-1)/3), so a GoSurvey DWG and its DXF sibling place the box identically.
      // Issue #1667: on the rotated frame, not its unrotated box.
      const int attach = std::clamp(an.mtextAttach, 1, 9);
      double insXl = 0.0, insYl = 0.0;
      CadMtextInsertionFromBox(an, &insXl, &insYl);
      dwg_point_3d p{};
      const bool tilted = CadAnnotationTilted(an);
      if (tilted) {  // the insertion where it stands in its tilted plane (issue #1700)
        const ray3d::Vec3 q = CadAnnotationPlaneToLocal(an, insXl, insYl);
        p.x = q.x + st.drawing.worldDocumentOriginX;
        p.y = q.y + st.drawing.worldDocumentOriginY;
        p.z = q.z;
      } else {
        world(insXl, insYl, an.insZ, &p);
      }
      const double frameWidth = CadMtextFrameWidth(an);
      const double bw = an.annotative && frameWidth > 1e-9 ? frameWidth : std::max(1.0, frameWidth);
      const CadFieldContext fctx = CadFieldContextFromState(st);
      const std::string fieldText = CadFieldTextForDwgExport(
          st, an.text, fctx, fldCtx.enabled);
      std::string wire = DwgMtextWire(fieldText, an.fontFamily);
      Dwg_Entity_MTEXT* e = dwg_add_MTEXT(hdr, &p, bw, wire.c_str());
      if (e != nullptr) {
        e->text_height = h;
        // Always written: AutoCAD's default factor 1 reads back as 5/3, not GoSurvey's 1.4.
        e->linespace_factor = std::clamp(an.mtextBaselineSpacing * 0.6, 0.25, 4.0);
        e->linespace_style = an.mtextExactSpacing ? 2 : 1;
        if (an.annotative)
          e->rect_height = CadMtextFrameHeight(an);
        e->attachment = static_cast<BITCODE_BS>(attach);
        const double rotRad = static_cast<double>(an.rotationRad);
        e->x_axis_dir.x = std::cos(rotRad);
        e->x_axis_dir.y = std::sin(rotRad);
        e->x_axis_dir.z = 0.0;
        if (tilted) {  // the X direction in world coordinates, and the plane (issue #1700)
          const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
          const ray3d::Vec3 d = ray3d::Add(ray3d::Scale(ocs.xAxis, std::cos(rotRad)), ray3d::Scale(ocs.yAxis, std::sin(rotRad)));
          e->x_axis_dir.x = d.x;
          e->x_axis_dir.y = d.y;
          e->x_axis_dir.z = d.z;
          e->extrusion.x = ocs.zAxis.x;
          e->extrusion.y = ocs.zAxis.y;
          e->extrusion.z = ocs.zAxis.z;
        }
        if (r2018Write) {
          if (an.annotative)
            e->is_not_annotative = 0;
          else
            e->is_not_annotative = 1;
          if (an.annotative && e->parent != nullptr)
            WriteAnnotativeEntityEed(dwg, e->parent, &an.annotativeVisibleScaleNames);
          if (an.annotative && e->parent != nullptr)
            DwgExportAttachMtextAnnotationContext(&annotCtx, e->parent, e, an, st, writtenMup);
        }
        if (styleId != static_cast<BITCODE_BL>(-1))
          e->style = tw.RefObjId(styleId);
        apply(e->parent, at);
        if (fldCtx.enabled && e->parent != nullptr && CadTextContainsFieldCodes(an.text)) {
          const std::string nativeWire = DwgExportPrepareAnnotationFieldText(
              &fldCtx, dwg, st, an.text, fctx, e->parent, blockOwnerHandle);
          std::string nativeFlat = DwgMtextWire(nativeWire, an.fontFamily);
          if (!nativeFlat.empty())
            e->text = dwg_add_u8_input(dwg, nativeFlat.c_str());
        }
      }
    } else if (an.kind == CadAnnotation::Kind::Text) {
      dwg_point_3d p{};
      world(an.insX, an.insY, an.insZ, &p);
      const CadFieldContext fctxText = CadFieldContextFromState(st);
      const std::string textOut =
          CadFieldTextForDwgExport(st, an.text, fctxText, fldCtx.enabled);
      Dwg_Entity_TEXT* e = dwg_add_TEXT(hdr, SanitizeDwgTextSymbols(textOut).c_str(), &p, h);
      if (e != nullptr) {
        e->rotation = static_cast<double>(an.rotationRad);
        if (CadAnnotationTilted(an)) {
          // A tilted TEXT (issue #1700): insertion, elevation and angle in the OCS of its extrusion.
          const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
          const ray3d::Vec3 q = CadAnnotationPlaneToLocal(an, an.insX, an.insY);
          const ray3d::Vec3 w{q.x + st.drawing.worldDocumentOriginX, q.y + st.drawing.worldDocumentOriginY, q.z};
          const ray3d::Vec3 o = ucs::WorldToUcs(ocs, w);
          e->ins_pt.x = o.x;
          e->ins_pt.y = o.y;
          e->elevation = o.z;
          e->extrusion.x = ocs.zAxis.x;
          e->extrusion.y = ocs.zAxis.y;
          e->extrusion.z = ocs.zAxis.z;
        }
        if (r2018Write && an.annotative && e->parent != nullptr)
          WriteAnnotativeEntityEed(dwg, e->parent, &an.annotativeVisibleScaleNames);
        if (annotCtx.enabled && an.annotative && e->parent != nullptr)
          DwgExportAttachTextAnnotationContext(&annotCtx, e->parent, e, an, st);
        if (styleId != static_cast<BITCODE_BL>(-1))
          e->style = tw.RefObjId(styleId);
        apply(e->parent, at);
        if (fldCtx.enabled && e->parent != nullptr && CadTextContainsFieldCodes(an.text)) {
          const std::string nativeText = DwgExportPrepareAnnotationFieldText(
              &fldCtx, dwg, st, an.text, fctxText, e->parent, blockOwnerHandle);
          if (!nativeText.empty())
            e->text_value = dwg_add_u8_input(dwg, SanitizeDwgTextSymbols(nativeText).c_str());
        }
      }
    }
  }
  if (dimsWritten > 0)
    log.push_back("DWG export — " + std::to_string(dimsWritten) + " dimension(s) (REQ-366).");
  // Position Markers (REQ-359 item 3, D-2026-09-29-e): other programs see a CIRCLE, a cross of two
  // LINEs and the label MTEXT. GoSurvey reopens its own DWG from the trailer, so these never come
  // back as duplicates.
  for (size_t i = 0; i < st.drawing.cadPositionMarkers.size(); ++i) {
    const CadPositionMarker& m = st.drawing.cadPositionMarkers[i];
    const EntityAttributes* at = AttrAt(st.drawing.cadPositionMarkerAttrs, i);
    const double r = static_cast<double>(PositionMarkerRadiusWorld(st));
    dwg_point_3d c{};
    c.x = m.x + st.drawing.worldDocumentOriginX;  // double all the way (REQ-101)
    c.y = m.y + st.drawing.worldDocumentOriginY;
    c.z = static_cast<double>(m.z);
    if (Dwg_Entity_CIRCLE* e = dwg_add_CIRCLE(hdr, &c, r))
      apply(e->parent, at);
    for (int arm = 0; arm < 2; ++arm) {
      dwg_point_3d a = c, b = c;
      (arm == 0 ? a.x : a.y) -= r;
      (arm == 0 ? b.x : b.y) += r;
      if (Dwg_Entity_LINE* e = dwg_add_LINE(hdr, &a, &b))
        apply(e->parent, at);
    }
    const CadAnnotation& an = m.label;
    dwg_point_3d p{};
    world(std::min(an.boxMinX, an.boxMaxX), std::max(an.boxMinY, an.boxMaxY), an.insZ, &p);  // top-left
    std::string wire;
    for (char ch : MtextRichFlattenToPlain(an.text)) {
      if (ch == '\n')
        wire += "\\P";
      else if (ch != '\r')
        wire += ch;
    }
    const double width = std::max(1.0, static_cast<double>(std::fabs(an.boxMaxX - an.boxMinX)));
    if (Dwg_Entity_MTEXT* e = dwg_add_MTEXT(hdr, &p, width, wire.c_str())) {
      e->text_height = static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch));
      e->attachment = 1;
      apply(e->parent, at);
    }
  }
  // REQ-367 / issue #619: R2010+ native MULTILEADER; older saves use LEADER + MTEXT fallback.
  const bool nativeMultileaderExport = LibreDwgVersionFromExport(outputVersion) >= R_2010;
  for (size_t i = 0; i < st.drawing.cadMultileaders.size(); ++i)
    WriteMultileaderEntity(dwg, hdr, tw, st, st.drawing.cadMultileaders[i], AttrAt(st.drawing.cadMultileaderAttrs, i),
                           st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY, r2018Write, nativeMultileaderExport,
                           st.drawing.modelUnitsPerPlottedInch, annotCtx);
  // REQ-107, issue #606: real BLOCK/INSERT/ATTRIB records, so a GoSurvey DWG shows blocks (incl.
  // pipe-fitting parts) as real, re-insertable blocks in AutoCAD/Civil 3D instead of nothing at
  // all. Definitions are written FIRST and in full before any INSERT, since dwg_add_INSERT looks
  // its target block up by name (must already be in the BLOCK table).
  std::unordered_map<std::string, const CadBlockDefinition*> blockDefByName;
  std::unordered_map<std::string, Dwg_Object_BLOCK_HEADER*> blockHdrByName;
  for (const CadBlockDefinition& def : st.drawing.blockDefs) {
    if (def.name.empty())
      continue;
    Dwg_Object_BLOCK_HEADER* bh = dwg_add_BLOCK_HEADER(dwg, def.name.c_str());
    if (bh == nullptr)
      continue;
    if (def.dynamicAnonymous)
      bh->anonymous = 1;
    bh->explodable = 1;  // AutoCAD's own default; without it EXPLODE refuses the block there
    dwg_add_BLOCK(bh, def.name.c_str());
    for (size_t i = 0; i < def.content.cadFilledRegions.size(); ++i)  // first, so they lie under the linework
      WriteFilledRegionHatch(dwg, bh, tw, st, def.content.cadFilledRegions[i],
                             AttrAt(def.content.cadFilledRegionAttrs, i), 0.0, 0.0, r2018Write, annotCtx);
    WriteBlockDefinitionGeometry(bh, def.content, tw, st.drawing.modelUnitsPerPlottedInch);
    for (const CadBlockAttrDef& ad : def.attrDefs) {
      if (ad.tag.empty())
        continue;
      dwg_point_3d ap{static_cast<double>(ad.localX), static_cast<double>(ad.localY),
                      static_cast<double>(ad.localZ)};
      const int mode = (ad.invisible ? 1 : 0) | (ad.constant ? 2 : 0);
      const double attdefHeight = static_cast<double>(ad.height) * std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1e-6);
      if (Dwg_Entity_ATTDEF* e = dwg_add_ATTDEF(bh, std::max(attdefHeight, 1e-3), mode,
                                                ad.prompt.empty() ? ad.tag.c_str() : ad.prompt.c_str(), &ap,
                                                ad.tag.c_str(), ad.defaultValue.c_str())) {
        e->rotation = static_cast<double>(ad.rotationRad);
        e->elevation = ap.z;
        e->flags = static_cast<BITCODE_RC>(mode);
        if (e->parent != nullptr)
          tw.Apply(e->parent, ad.attrs);
      }
    }
    blockDefByName[def.name] = &def;
    blockHdrByName[def.name] = bh;
  }
  // Nested INSERTs need every BLOCK table entry to exist first (LibreDWG dwg_add_INSERT resolves
  // by name via dwg_find_tablehandle), and must be created before ENDBLK so import walks owned
  // entities correctly.
  for (const CadBlockDefinition& def : st.drawing.blockDefs) {
    const auto hdrIt = blockHdrByName.find(def.name);
    if (hdrIt == blockHdrByName.end())
      continue;
    WriteBlockDefinitionNestedInserts(hdrIt->second, def.content, tw);
  }
  for (const auto& kv : blockHdrByName)
    dwg_add_ENDBLK(kv.second);
  if (DwgSaveVersionUsesR2004Features(outputVersion)) {
    for (const CadBlockDefinition& def : st.drawing.blockDefs) {
      const auto hdrIt = blockHdrByName.find(def.name);
      if (hdrIt != blockHdrByName.end())
        WriteGoSurveyDynamicBlockObjects(dwg, hdrIt->second, def, &st.drawing.cadBlockRefs, log);
    }
  }
  for (size_t i = 0; i < st.drawing.cadBlockRefs.size(); ++i) {
    const CadBlockRef& ref = st.drawing.cadBlockRefs[i];
    if (blockDefByName.find(ref.defName) == blockDefByName.end())
      continue;  // definition missing or failed to write; REQ-201 covered by the #614 loss summary
    WriteBlockRefInsertToHeader(hdr, tw, st, ref, AttrAt(st.drawing.cadBlockRefAttrs, i), st.drawing.worldDocumentOriginX,
                                st.drawing.worldDocumentOriginY, &fldCtx);
  }
  auto resolveCivilLayerHandle = [&](const std::string& layerName) -> uint64_t {
    const std::string name = layerName.empty() ? std::string("0") : layerName;
    if (LowerAscii(name) != "0")
      EnsureExportLayer(tw, name);
    if (BITCODE_H h = dwg_find_tablehandle(dwg, name.c_str(), "LAYER"); h != nullptr && h->absolute_ref != 0)
      return h->absolute_ref;
    if (BITCODE_H h0 = dwg_find_tablehandle(dwg, "0", "LAYER"); h0 != nullptr && h0->absolute_ref != 0)
      return h0->absolute_ref;
    return 0;
  };
  auto resolveCivilLtypeHandle = [&](const EntityAttributes* a) -> uint64_t {
    if (a == nullptr) return 0;
    if (Dwg_Object* lt = tw.EnsureLtype(a->linetype)) return lt->handle.value;
    return 0;
  };
  auto resolveCivilPlotStyleHandle = [&](const EntityAttributes* a) -> uint64_t {
    if (a == nullptr || a->plotStyleName.empty() || LowerAscii(a->plotStyleName) == "bylayer" ||
        a->plotStyleName == "ByBlock")
      return 0;
    if (Dwg_Object* ps = tw.EnsurePlotStyle(a->plotStyleName)) return ps->handle.value;
    return 0;
  };
  // Applies non-handle common entity attributes (color, transparency, lineweight, ByBlock plotstyle)
  // onto an opaque AECC_* entity whose layer/ltype/plotstyle handles are already in its handle stream.
  auto applyNativeCivilCommonAttrs = [&](uint64_t entHandle, const EntityAttributes* a) {
    if (entHandle == 0 || a == nullptr) return;
    Dwg_Object* entObj = dwg_resolve_handle_silent(dwg, entHandle);
    if (entObj == nullptr || entObj->tio.entity == nullptr) return;
    Dwg_Object_Entity* ent = entObj->tio.entity;
    SetEntityColorFromStorage(&ent->color, a->color, tw.useTrueColor);
    if (tw.useTrueColor)
      ApplyEntityTransparency(&ent->color, a->transparency);
    ent->linewt = LineweightDwgIndexFromMm(a->lineweightMm, /*layerRow=*/false);
    if (a->plotStyleName == "ByBlock") {
      ent->plotstyle_flags = 1;
      ent->plotstyle = nullptr;
    }
  };
  // R2018 DWG export writes native editable Civil 3D AECC_COGO_POINT entities registered in
  // AECC_POINT_NODE / _All Points. Older DWG versions and DXF fall back to GOSURVEY_POINT blocks.
  if (!st.drawing.surveyPoints.empty() && !ProjectOwnsActiveTabPoints(st)) {
    std::size_t nativeCogoOut = 0;
    if (nativeCivil) {
      std::vector<libredwgcivil::NativeCogoPointInput> cogoInputs;
      cogoInputs.reserve(st.drawing.surveyPoints.size());
      for (const SurveyPoint& sp : st.drawing.surveyPoints) {
        libredwgcivil::NativeCogoPointInput in;
        in.number = sp.id;
        in.worldX = sp.easting + st.drawing.worldDocumentOriginX;
        in.worldY = sp.northing + st.drawing.worldDocumentOriginY;
        in.worldZ = sp.elevation;
        in.rawDescription = !sp.rawDescription.empty() ? sp.rawDescription : sp.description;
        in.styleName = sp.styleName;
        in.labelStyleName = sp.labelStyleName;
        in.labelVisible = !sp.labelSuppressed && sp.labelStyle != SurveyPointLabelStyle::None &&
                          SurveyPointLabelVisible(sp, st.drawing.surveyPointStyles) &&
                          SurveyPointNamedLabelVisible(sp, st.drawing.surveyPointLabelStyles);
        in.layerHandle = resolveCivilLayerHandle(sp.layer);
        cogoInputs.push_back(std::move(in));
      }
      std::vector<std::pair<std::size_t, uint64_t>> cogoHandles;
      nativeCogoOut = libredwgcivil::WriteNativeCivil3dCogoPoints(
          dwg, ModelHeader(dwg), cogoInputs, log, &cogoHandles);
      for (const auto& [origIdx, entH] : cogoHandles) {
        if (origIdx >= st.drawing.surveyPoints.size()) continue;
        const SurveyPoint& sp = st.drawing.surveyPoints[origIdx];
        EntityAttributes ptAttrs;
        ptAttrs.layer = sp.layer;
        if (!sp.color.empty() && sp.color != "ByLayer") ptAttrs.color = sp.color;
        applyNativeCivilCommonAttrs(entH, &ptAttrs);
      }
    }
    if (nativeCogoOut == 0) {
    std::unordered_map<std::string, uint64_t> pointBlocks;
    for (const SurveyPoint& point : st.drawing.surveyPoints) {
      const auto* style = FindSurveyPointStyle(st.drawing.surveyPointStyles, point.styleName);
      const bool styled = style != nullptr && style->hasExplicitMarkerGeometry;
      const std::size_t index = styled ? static_cast<std::size_t>(style - st.drawing.surveyPointStyles.data()) : 0;
      const std::string blockName = styled ? std::string(kSurveyPointBlockName) + "$" + std::to_string(index)
                                           : kSurveyPointBlockName;
      const double radius = styled ? (style->markerSizeType == 2 ? style->markerSize * .5 :
          style->crossSpanPlottedInches * st.drawing.modelUnitsPerPlottedInch * .5) : PositionMarkerRadiusWorld(st);
      auto block = pointBlocks.find(blockName);
      if (block == pointBlocks.end()) {
        auto* header = styled ? EnsureStyledSurveyPointBlockDef(dwg, st, blockName, *style, radius)
                              : EnsureSurveyPointBlockDef(dwg, radius);
        if (header == nullptr) continue;
        const auto reference = dwg_find_tablehandle(dwg, blockName.c_str(), "BLOCK");
        if (reference == nullptr) continue;
        block = pointBlocks.emplace(blockName, reference->absolute_ref).first;
      }
      dwg_point_3d position{point.easting + st.drawing.worldDocumentOriginX,
                            point.northing + st.drawing.worldDocumentOriginY, point.elevation};
      if (styled && style->markerDisplay3dType == 1) position.z = style->markerElevation;
      if (styled && style->markerDisplay3dType == 2) position.z *= style->markerScaleFactor;
      auto* insert = dwg_add_INSERT(hdr, &position, blockName.c_str(), 1, 1, 1,
                                    styled ? style->markerRotationRad : 0);
      if (insert == nullptr) continue;
      const BITCODE_BL id = insert->parent->objid;
      // Entity additions can relocate dwg->object. Re-resolve by stable object index every time.
      auto resolve = [&]() { return dwg->object[id].tio.entity->tio.INSERT; };
      const bool labelsVisible = SurveyPointLabelVisible(point, st.drawing.surveyPointStyles) &&
                                SurveyPointNamedLabelVisible(point, st.drawing.surveyPointLabelStyles);
      // Other CAD programs show only what the point's label style shows.
      using Label = SurveyPointLabelStyle;
      const Label shows = point.labelSuppressed ? Label::None : point.labelStyle;
      const int hideNumber = labelsVisible && shows != Label::None && shows != Label::DescOnly &&
                             shows != Label::NorthEast && shows != Label::ElevOnly && shows != Label::ElevDesc ? 0 : 1;
      const int hideDescription = labelsVisible && (shows == Label::NumberDesc || shows == Label::DescOnly ||
                                  shows == Label::NumberElevDesc || shows == Label::ElevDesc) ? 0 : 1;
      const double textHeight = std::max(radius * .8, 1.e-6);
      if (auto* attr = dwg_add_ATTRIB(resolve(), textHeight, hideNumber,
                                     &position, "NUMBER", std::to_string(point.id).c_str()))
        attr->flags = static_cast<BITCODE_RC>(hideNumber);
      if (auto* attr = dwg_add_ATTRIB(resolve(), textHeight, hideDescription, &position, "DESCRIPTION",
          point.description.empty() ? point.rawDescription.c_str() : point.description.c_str()))
        attr->flags = static_cast<BITCODE_RC>(hideDescription);
      // LibreDWG's ATTRIB helper overwrites block_header with the owner space. Restore the marker.
      resolve()->block_header = dwg_add_handleref(dwg, 5, block->second, nullptr);
      EntityAttributes attrs;
      attrs.layer = point.layer;
      if (styled) {
        const auto& component = style->displayComponents[0];
        if (!component.layer.empty() && component.layer != "0") attrs.layer = component.layer;
        attrs.color = style->color;
        if (attrs.color == "ByBlock") {  // the point's own color; its marker can be on another layer
          const CadLayerRow* pointLayer = FindDrawingLayerRowCi(st, point.layer);
          attrs.color = !point.color.empty() && point.color != "ByLayer" ? point.color
                        : pointLayer != nullptr ? pointLayer->color : std::string("White");
        }
        attrs.linetype = component.linetype;
      }
      apply(resolve()->parent, &attrs);
      if (styled) resolve()->parent->ltype_scale = style->displayComponents[0].linetypeScale;
    }
    }
  }
  // R2018 DWG export writes native editable siteless Civil 3D AECC_FEATURE_LINE entities.
  // Older DWG versions and DXF fall back to 3D polylines + XDATA.
  std::vector<ray3d::Vec3> featurePath;
  std::size_t nativeFeatureLinesOut = 0;
  uint32_t nativeFeatureLineUnique = 0;
  for (size_t i = 0; i + 1 < st.drawing.featureLineOffsets.size(); ++i) {
    const int a = st.drawing.featureLineOffsets[i];
    const int b = st.drawing.featureLineOffsets[i + 1];
    if (a < 0 || b <= a || b - a < 2 ||
        static_cast<size_t>(b) > st.drawing.featureLineVerts.size() / 3)
      continue;
    if (nativeCivil) {
      const bool closedFl = i < st.drawing.featureLineClosed.size() && st.drawing.featureLineClosed[i] != 0;
      const auto* flInfo = i < st.drawing.featureLineInfo.size() ? &st.drawing.featureLineInfo[i] : nullptr;
      libredwgcivil::FeatureLineRecord rec;
      rec.closed = closedFl;
      const std::size_t count = static_cast<std::size_t>(b - a);
      rec.vertices.reserve(count);
      for (std::size_t k = 0; k < count; ++k) {
        const std::size_t vi = static_cast<std::size_t>(a) + k;
        libredwgcivil::FeatureLineVertex v;
        v.point.x = st.drawing.featureLineVerts[vi * 3 + 0] + st.drawing.worldDocumentOriginX;
        v.point.y = st.drawing.featureLineVerts[vi * 3 + 1] + st.drawing.worldDocumentOriginY;
        v.point.z = st.drawing.featureLineVerts[vi * 3 + 2];
        v.elevationPoint = vi < st.drawing.featureLineElevPt.size() && st.drawing.featureLineElevPt[vi] != 0;
        v.bulge = flInfo != nullptr ? flInfo->bulgeAt(k) : 0.0;
        if (!closedFl && k + 1 == count) {
          v.elevationPoint = false;
          v.bulge = 0.0;
        }
        if (k == 0) v.elevationPoint = false;
        rec.vertices.push_back(v);
      }
      const EntityAttributes* flAttrs = AttrAt(st.drawing.featureLineAttrs, i);
      const uint64_t layerH = resolveCivilLayerHandle(flAttrs ? flAttrs->layer : std::string());
      const uint64_t ltypeH = resolveCivilLtypeHandle(flAttrs);
      const uint64_t psH = resolveCivilPlotStyleHandle(flAttrs);
      uint64_t flEntH = 0;
      if (libredwgcivil::WriteNativeCivil3dFeatureLine(
              dwg, ModelHeader(dwg), rec,
              flInfo ? std::string_view(flInfo->name) : std::string_view{},
              flInfo ? std::string_view(flInfo->description) : std::string_view{},
              layerH, nativeFeatureLineUnique, &flEntH, ltypeH, psH)) {
        applyNativeCivilCommonAttrs(flEntH, flAttrs);
        ++nativeFeatureLineUnique;
        ++nativeFeatureLinesOut;
        continue;
      }
    }
    const bool closed = i < st.drawing.featureLineClosed.size() && st.drawing.featureLineClosed[i] != 0;
    const auto* info = i < st.drawing.featureLineInfo.size() ? &st.drawing.featureLineInfo[i] : nullptr;
    SamplePlanBulgeChain(st.drawing.featureLineVerts.data() + static_cast<size_t>(a) * 3,
        static_cast<size_t>(b - a), closed, info ? &info->segmentBulges : nullptr, featurePath);
    if (closed && !featurePath.empty()) featurePath.pop_back();
    if (featurePath.size() < 2) continue;
    std::vector<dwg_point_3d> pts3;
    pts3.reserve(featurePath.size());
    for (const auto& point : featurePath)
      pts3.push_back({point.x + st.drawing.worldDocumentOriginX,
                      point.y + st.drawing.worldDocumentOriginY, point.z});
    Dwg_Entity_POLYLINE_3D* pl = dwg_add_POLYLINE_3D(hdr, pts3.size(), pts3.data());
    if (pl == nullptr)
      continue;
    if (closed)
      pl->flag = static_cast<BITCODE_RC>(pl->flag | 1);  // FLAG_POLYLINE_CLOSED
    apply(pl->parent, AttrAt(st.drawing.featureLineAttrs, i));
    if (info && (!info->name.empty() || !info->description.empty()))
      AppendGosurveyStringEed(dwg, pl->parent, {info->name, info->description});
  }
  if (nativeFeatureLinesOut > 0)
    log.push_back("DWG export — wrote " + std::to_string(nativeFeatureLinesOut) +
                  " native Civil 3D feature line(s).");
  // R2018 DWG export writes native editable Civil 3D AECC_ALIGNMENT entities.
  // Older DWG versions and DXF fall back to ordinary AutoCAD LINE/ARC/LWPOLYLINE + GOSURVEY XDATA.
  std::size_t nativeAlignmentsOut = 0;
  uint32_t nativeAlignmentUnique = 0;
  for (const alignment::Alignment& al : st.drawing.alignments) {
    if (nativeCivil) {
      const uint64_t layerH = resolveCivilLayerHandle(al.layer);
      uint64_t alEntH = 0;
      if (libredwgcivil::WriteNativeCivil3dAlignment(dwg, ModelHeader(dwg), al,
                                                     st.drawing.worldDocumentOriginX,
                                                     st.drawing.worldDocumentOriginY,
                                                     layerH, nativeAlignmentUnique, &alEntH)) {
        ++nativeAlignmentUnique;
        ++nativeAlignmentsOut;
        continue;
      }
    }
    EntityAttributes alAttrs{};
    alAttrs.layer = al.layer;
    if (!al.layer.empty() && !EnsureExportLayer(tw, al.layer)) alAttrs.layer.clear();  // then on "0"
    for (size_t ei = 0; ei < al.Entities().size(); ++ei) {
      const alignment::Entity& ae = al.Entities()[ei];
      Dwg_Object_Entity* parent = nullptr;
      const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
      std::vector<std::string> tag{"ALIGNMENT", al.name};
      if (ei == 0) {
        tag.push_back("START");
        tag.push_back(AlignmentStartTag(ae.start.x + ox, ae.start.y + oy, al.startingStation));
      }
      if (ae.kind == alignment::EntityKind::Line) {
        const alignment::Point2 e = al.GetPointAtStation(al.EntityEndStation(static_cast<int>(ei)));
        dwg_point_3d a{ae.start.x + ox, ae.start.y + oy, 0.0};
        dwg_point_3d b{e.x + ox, e.y + oy, 0.0};
        if (Dwg_Entity_LINE* ln = dwg_add_LINE(hdr, &a, &b)) parent = ln->parent;
      } else if (ae.kind == alignment::EntityKind::Arc) {
        alignment::CurveData cd;
        if (!al.CurveDataFor(static_cast<int>(ei), &cd)) continue;
        const double aStart = std::atan2(ae.start.y - cd.center.y, ae.start.x - cd.center.x);
        const double aEnd = std::atan2(cd.pt.y - cd.center.y, cd.pt.x - cd.center.x);
        dwg_point_3d c{cd.center.x + ox, cd.center.y + oy, 0.0};
        // A DWG ARC always runs counter-clockwise; a right (clockwise) alignment curve runs end -> start.
        if (Dwg_Entity_ARC* ar = dwg_add_ARC(hdr, &c, ae.radius, ae.right ? aEnd : aStart, ae.right ? aStart : aEnd))
          parent = ar->parent;
      } else {
        const std::vector<dwg_point_2d> pts = SpiralPolylinePoints(al, static_cast<int>(ei), ox, oy);
        if (Dwg_Entity_LWPOLYLINE* lw = dwg_add_LWPOLYLINE(hdr, static_cast<int>(pts.size()), pts.data()))
          parent = lw->parent;
      }
      if (parent == nullptr) continue;
      apply(parent, &alAttrs);
      (void)AppendGosurveyStringEed(dwg, parent, tag);  // the entity stands without its tag; only a re-read loses it
    }
  }
  if (nativeAlignmentsOut > 0)
    log.push_back("DWG export — wrote " + std::to_string(nativeAlignmentsOut) +
                  " native Civil 3D alignment(s).");
  for (size_t i = 0; i < st.drawing.userEllipses.size(); ++i) {
    const CadEllipse el = EllipseForExchange(st.drawing.userEllipses[i]);
    dwg_point_3d c{};
    world(el.cx, el.cy, el.z, &c);
    const double majLen =
        std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy));
    if (majLen < 1e-12)
      continue;
    Dwg_Entity_ELLIPSE* e = dwg_add_ELLIPSE(hdr, &c, majLen, el.ratio);
    if (e == nullptr)
      continue;
    apply(e->parent, AttrAt(st.drawing.userEllAttrs, i));
    SetDwgEllipse(e, el);
  }
  // REQ-443 / #803: model-space splines in world coordinates (document origin shift).
  WriteSplineEntities(tw, hdr, st.drawing.cadSplines, st.drawing.cadSplineAttrs, world);
  // REQ-170 / issue #608: filled regions → HATCH (solid or predefined pattern). Boundary loops are
  // built from temporary invisible LWPOLYLINE scaffolds that LibreDWG's dwg_add_HATCH copies into
  // the hatch path (non-associative).
  size_t nHatchOut = 0;
  for (size_t fi = 0; fi < st.drawing.cadFilledRegions.size(); ++fi) {
    if (WriteFilledRegionHatch(dwg, hdr, tw, st, st.drawing.cadFilledRegions[fi],
                               fi < st.drawing.cadFilledRegionAttrs.size() ? &st.drawing.cadFilledRegionAttrs[fi] : nullptr,
                               st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY, r2018Write, annotCtx))
      ++nHatchOut;
  }
  if (nHatchOut > 0)
    log.push_back("CAD export — wrote " + std::to_string(nHatchOut) + " HATCH(es) (REQ-170, issue #608).");

  size_t nMeshOut = 0;
  unsigned pfaceExports = 0;  // LibreDWG: one POLYLINE_PFACE per block (issue #663)
  for (size_t mi = 0; mi < st.drawing.cadMeshes.size(); ++mi) {
    const std::shared_ptr<const CadMesh>& mp = st.drawing.cadMeshes[mi];
    if (mp == nullptr)
      continue;
    const EntityAttributes* at = mi < st.drawing.cadMeshAttrs.size() ? &st.drawing.cadMeshAttrs[mi] : nullptr;
    const bool asPface = pfaceExports == 0;
    if (dwg_mesh_export::WriteCadMesh(st, *mp, hdr, &tw, at, dwg, &matCtx, asPface)) {
      ++nMeshOut;
      if (asPface)
        ++pfaceExports;
    }
  }
  size_t nTinOut = 0;
  size_t nativeTinOut = 0;
  uint32_t nativeTinUnique = 0;
  for (size_t si = 0; si < st.drawing.cadSurfaces.size(); ++si) {
    const EntityAttributes* at = si < st.drawing.cadSurfaceAttrs.size() ? &st.drawing.cadSurfaceAttrs[si] : nullptr;
    if (nativeCivil && st.drawing.cadSurfaces[si].tin != nullptr) {
      const CadSurface& surf = st.drawing.cadSurfaces[si];
      libredwgcivil::NativeTinSurfaceInput tinInput;
      tinInput.name = surf.name;
      tinInput.vertsXyz = surf.tin->vertsXyz.data();
      tinInput.vertCount = static_cast<std::size_t>(surf.tin->vertexCount());
      tinInput.indices = surf.tin->indices.data();
      tinInput.indexCount = surf.tin->indices.size();
      tinInput.originX = st.drawing.worldDocumentOriginX;
      tinInput.originY = st.drawing.worldDocumentOriginY;
      tinInput.layerHandle = resolveCivilLayerHandle(at ? at->layer : std::string());
      tinInput.ltypeHandle = resolveCivilLtypeHandle(at);
      tinInput.plotStyleHandle = resolveCivilPlotStyleHandle(at);
      uint64_t tinEntH = 0;
      if (libredwgcivil::WriteNativeCivil3dTinSurface(dwg, ModelHeader(dwg), tinInput, nativeTinUnique, &tinEntH)) {
        applyNativeCivilCommonAttrs(tinEntH, at);
        ++nativeTinUnique;
        ++nativeTinOut;
        continue;
      }
    }
    const bool asPface = pfaceExports == 0;
    if (dwg_mesh_export::WriteCadSurfaceTin(st, st.drawing.cadSurfaces[si], hdr, &tw, at, dwg, &matCtx, asPface)) {
      ++nTinOut;
      if (asPface)
        ++pfaceExports;
    }
  }
  if (nativeTinOut > 0)
    log.push_back("DWG export — wrote " + std::to_string(nativeTinOut) +
                  " native Civil 3D TIN surface(s).");
  if (nMeshOut + nTinOut > 0)
    log.push_back("CAD export — wrote " + std::to_string(nMeshOut + nTinOut) +
                  " POLYLINE_PFACE mesh(es) (issue #611).");

  size_t nSolidOut = 0;
  for (size_t si = 0; si < st.drawing.cadSolids.size(); ++si) {
    const CadSolidPtr& sp = st.drawing.cadSolids[si];
    if (sp == nullptr)
      continue;
    const EntityAttributes* at =
        si < st.drawing.cadSolidAttrs.size() ? &st.drawing.cadSolidAttrs[si] : nullptr;
    if (dwg_solid_export::WriteSolidEntity(st, *sp, hdr, &tw, at, dwg, &matCtx))
      ++nSolidOut;
  }
  size_t nPipeSolidOut = 0;
  for (size_t ri = 0; ri < st.drawing.cadPipeRuns.size(); ++ri) {
    const EntityAttributes* at =
        ri < st.drawing.cadPipeRunAttrs.size() ? &st.drawing.cadPipeRunAttrs[ri] : nullptr;
    if (dwg_solid_export::WritePipeRunEntity(st, st.drawing.cadPipeRuns[ri], hdr, &tw, at, dwg, &matCtx))
      ++nPipeSolidOut;
  }
  if (nSolidOut + nPipeSolidOut > 0)
    log.push_back("CAD export — wrote " + std::to_string(nSolidOut + nPipeSolidOut) +
                  " 3DSOLID(s) (ACIS, issue #612).");

  size_t nTableOut = 0;
  size_t nativeTablesWritten = 0;
  for (size_t ti = 0; ti < st.drawing.cadTables.size(); ++ti) {
    const EntityAttributes* at = ti < st.drawing.cadTableAttrs.size() ? &st.drawing.cadTableAttrs[ti] : nullptr;
    if (!asDxf && outputVersion == DwgSaveVersion::R2018 &&
        dwg_table_export::WriteNativeTable(st, st.drawing.cadTables[ti], hdr, tw, at,
                                          st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY,
                                          st.drawing.modelUnitsPerPlottedInch)) {
      ++nativeTablesWritten;
      continue;
    }
    if (dwg_table_export::WriteCadTable(st, st.drawing.cadTables[ti], hdr, tw, at, &fldCtx, blockOwnerHandle,
                                       st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY,
                                       st.drawing.modelUnitsPerPlottedInch))
      ++nTableOut;
  }
  if (nativeTablesWritten > 0)
    log.push_back("DWG export — wrote " + std::to_string(nativeTablesWritten) + " editable model-space table(s).");
  if (nTableOut > 0)
    log.push_back("CAD export — wrote " + std::to_string(nTableOut) +
                  " table(s) as grid geometry (issue #616).");

  size_t nPcOut = 0;
  for (size_t pi = 0; pi < st.drawing.cadPointClouds.size(); ++pi) {
    const std::shared_ptr<const CadPointCloud>& pc = st.drawing.cadPointClouds[pi];
    if (pc == nullptr)
      continue;
    const EntityAttributes* at = pi < st.drawing.cadPointCloudAttrs.size() ? &st.drawing.cadPointCloudAttrs[pi] : nullptr;
    if (dwg_pointcloud_export::WritePointCloudMarker(st, *pc, hdr, tw, at))
      ++nPcOut;
  }
  if (nPcOut > 0)
    log.push_back("CAD export — wrote " + std::to_string(nPcOut) +
                  " point-cloud extent box(es) with scan path in XDATA (issue #621).");

  DwgExportImportedLightsAndSun(st, dwg, static_cast<void*>(hdr), log);

  FillPaperLayoutsFromState(st, dwg, tw, log, &fldCtx, &vsCtx, outputVersion, asDxf);
  DwgExportSetModelVisualStyle(dwg, &vsCtx, st.drawing.display.viewportVisualStyle);

  DwgExportFinalizeFieldObjects(&fldCtx, dwg, log);
  DwgExportMaterialAppendLog(matCtx, log);
  DwgExportAnnotContextAppendLog(annotCtx, log);

  // REQ-170 / REQ-201, issue #614: every drop and degradation, named and counted, from the ONE
  // scan the pre-export warning dialog also reads — so the log and the dialog cannot disagree, and
  // nothing is silently dropped.
  if (asDxf) {
    for (const DwgExportLoss& loss : ComputeDwgExportLossesImpl(st, outputVersion))
      log.push_back("CAD export — drops " + std::to_string(loss.count) + " " + loss.label + ".");
  }
  (void)dwg;
}

std::string TrimAscii(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r'))
    ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
    --b;
  return s.substr(a, b - a);
}

bool BumpExportedDxfHandseed(const char* pathUtf8) {
  std::ifstream in(std::filesystem::u8path(pathUtf8), std::ios::binary);
  if (!in)
    return false;
  std::vector<std::string> lines;
  std::string line;
  while (std::getline(in, line))
    lines.push_back(line);
  if (in.bad())
    return false;
  in.close();
  if (lines.size() < 2)
    return false;

  unsigned long long maxH = 0;
  size_t seedValueIdx = static_cast<size_t>(-1);
  std::string lastVar;
  for (size_t i = 0; i + 1 < lines.size(); i += 1) {
    const std::string code = TrimAscii(lines[i]);
    const std::string value = TrimAscii(lines[i + 1]);
    if (code == "9")
      lastVar = value;
    if (code == "40" &&
        (lastVar == "$TDCREATE" || lastVar == "$TDUPDATE" || lastVar == "$TDUCREATE" ||
         lastVar == "$TDUUPDATE" || lastVar == "$TDINDWG" || lastVar == "$TDUSRTIMER")) {
      const bool crlf = !lines[i + 1].empty() && lines[i + 1].back() == '\r';
      lines[i + 1] = std::string("0.000000000");
      if (crlf)
        lines[i + 1] += '\r';
    }
    if (code == "5") {
      if (lastVar == "$HANDSEED" && seedValueIdx == static_cast<size_t>(-1)) {
        seedValueIdx = i + 1;
        lastVar.clear();
      } else {
        const unsigned long long h = std::strtoull(value.c_str(), nullptr, 16);
        if (h > maxH)
          maxH = h;
      }
    }
  }
  if (seedValueIdx >= lines.size() || maxH == 0)
    return true;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%llX", static_cast<unsigned long long>(maxH + 1));
  std::string& seedLine = lines[seedValueIdx];
  const bool crlf = !seedLine.empty() && seedLine.back() == '\r';
  seedLine = std::string(buf);
  if (crlf)
    seedLine += '\r';

  std::ofstream out(std::filesystem::u8path(pathUtf8), std::ios::binary | std::ios::trunc);
  if (!out)
    return false;
  for (size_t i = 0; i < lines.size(); ++i) {
    out << lines[i];
    out.put('\n');
  }
  out.close();
  return static_cast<bool>(out);
}

// LibreDWG does not write the HEADER's $CTAB (current layout tab). Insert it before $CLAYER, or replace
// an existing value, so a DXF round trip restores the active layout (REQ-113 acceptance 15).
bool SetExportedDxfCurrentTab(const char* pathUtf8, const std::string& tabName) {
  std::ifstream in(std::filesystem::u8path(pathUtf8), std::ios::binary);
  if (!in)
    return false;
  std::vector<std::string> lines;
  std::string line;
  while (std::getline(in, line))
    lines.push_back(line);
  if (in.bad())
    return false;
  in.close();
  const std::string eol = (!lines.empty() && !lines[0].empty() && lines[0].back() == '\r') ? "\r" : "";
  size_t clayerAt = static_cast<size_t>(-1);
  bool replaced = false;
  for (size_t i = 0; i + 1 < lines.size(); ++i) {
    if (TrimAscii(lines[i]) != "9")
      continue;
    const std::string var = TrimAscii(lines[i + 1]);
    if (var == "$CTAB") {
      for (size_t k = i + 2; k + 1 < lines.size() && TrimAscii(lines[k]) != "9"; k += 2)
        if (TrimAscii(lines[k]) == "1") {
          lines[k + 1] = tabName + eol;
          replaced = true;
          break;
        }
      break;
    }
    if (var == "$CLAYER" && clayerAt == static_cast<size_t>(-1))
      clayerAt = i;
  }
  if (!replaced) {
    if (clayerAt == static_cast<size_t>(-1))
      return true;
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(clayerAt),
                 {std::string("  9") + eol, std::string("$CTAB") + eol, std::string("  1") + eol, tabName + eol});
  }
  std::ofstream out(std::filesystem::u8path(pathUtf8), std::ios::binary | std::ios::trunc);
  if (!out)
    return false;
  for (const std::string& l : lines)
    out << l << '\n';
  out.close();
  return static_cast<bool>(out);
}
