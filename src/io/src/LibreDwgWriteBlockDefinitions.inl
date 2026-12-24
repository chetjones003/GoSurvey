// REQ-107, issue #606: a block definition's own geometry, written into its BLOCK_HEADER. Content
// coordinates are block-LOCAL (no worldDocumentOrigin offset — that only applies to model space),
// which is the one difference from FillFromState's top-level entity loops below; the field
// layouts are otherwise identical (CadBlockContent mirrors AppCommandState field-for-field — see
// HarvestDrawingPrimitivesIntoContent/LoadBlockPrimitivesIntoDrawing in CadBlocks.cpp, the same
// mapping run in reverse for BEDIT). Deliberately simpler than the model-space writer: no tilted-
// polyline split (REQ-325), no MTEXT attachment/style resolution (issue #604) — a block
// definition's own content is written flat, matching what AutoCAD needs to show the block
// correctly without pulling in every model-space refinement. Meshes and solids inside a block are
// not written (same degradations FillFromState already discloses for model space, via the #614
// loss summary). Named nested INSERTs in `content.nested` are written as real INSERT records.
bool AppendGosurveyStringEed(Dwg_Data* dwg, Dwg_Object_Entity* ent, const std::vector<std::string>& strs);
void WriteAnnotativeEntityEed(Dwg_Data* dwg, Dwg_Object_Entity* ent,
                              const std::vector<std::string>* visibleScaleNames = nullptr);
void ImportAnnotativeVisibilityFromEntityEed(const Dwg_Object_Entity* ent, std::vector<std::string>* out);
void WriteBlockDefinitionGeometry(Dwg_Object_BLOCK_HEADER* blkhdr,
                                  const CadBlockContent& content, TableWriter& tw, float modelUnitsPerPlottedInch) {
  auto apply = [&](Dwg_Object_Entity* ent, const EntityAttributes* a) {
    if (a != nullptr)
      tw.Apply(ent, *a);
  };
  const size_t nSeg = content.lineCount();
  for (size_t i = 0; i < nSeg; ++i) {
    const CadLineRecord ln = content.line(i);
    dwg_point_3d a{ln.x0, ln.y0, ln.z0};
    dwg_point_3d b{ln.x1, ln.y1, ln.z1};
    if (Dwg_Entity_LINE* e = dwg_add_LINE(blkhdr, &a, &b))
      apply(e->parent, AttrAt(content.userLineAttrs, i));
  }
  const size_t nC = content.circleCount();
  for (size_t i = 0; i < nC; ++i) {
    const CadCircleRecord rec = content.circle(i);
    dwg_point_3d c{rec.cx, rec.cy, rec.cz};
    double nx = kFlatNormalX, ny = kFlatNormalY, nz = kFlatNormalZ;
    CircleNormalAt(content.userCircleNormals, i, &nx, &ny, &nz);
    dwg_point_3d ext{0.0, 0.0, 1.0};
    if (!IsFlatNormal(nx, ny, nz)) {
      ucs::Ucs frame;
      if (ucs::FromNormal({0.0, 0.0, 0.0}, {static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(nz)},
                          &frame)) {
        const ray3d::Vec3 ocs = ucs::WorldToUcs(frame, {c.x, c.y, c.z});
        c = {ocs.x, ocs.y, ocs.z};
        ext = {frame.zAxis.x, frame.zAxis.y, frame.zAxis.z};
      }
    }
    if (Dwg_Entity_CIRCLE* e = dwg_add_CIRCLE(blkhdr, &c, rec.r)) {
      e->extrusion.x = ext.x;
      e->extrusion.y = ext.y;
      e->extrusion.z = ext.z;
      apply(e->parent, AttrAt(content.userCircleAttrs, i));
    }
  }
  for (size_t i = 0; i < content.userArcs.size(); ++i) {
    const CadArc arc = ArcForExchange(content.userArcs[i]);
    dwg_point_3d c{arc.cx, arc.cy, arc.z};
    const double a0 = static_cast<double>(arc.startRad);
    const double a1 = a0 + static_cast<double>(arc.sweepRad);
    dwg_point_3d ext{0.0, 0.0, 1.0};
    if (!IsFlatNormal(arc.nx, arc.ny, arc.nz)) {
      ucs::Ucs frame;
      if (ucs::FromNormal({0.0, 0.0, 0.0},
                          {static_cast<double>(arc.nx), static_cast<double>(arc.ny), static_cast<double>(arc.nz)},
                          &frame)) {
        const ray3d::Vec3 ocs = ucs::WorldToUcs(frame, {c.x, c.y, c.z});
        c = {ocs.x, ocs.y, ocs.z};
        ext = {frame.zAxis.x, frame.zAxis.y, frame.zAxis.z};
      }
    }
    if (Dwg_Entity_ARC* e = dwg_add_ARC(blkhdr, &c, arc.r, DwgAngle(a0), DwgAngle(a1))) {
      e->extrusion.x = ext.x;
      e->extrusion.y = ext.y;
      e->extrusion.z = ext.z;
      apply(e->parent, AttrAt(content.userArcAttrs, i));
    }
  }
  for (size_t i = 0; i < content.userEllipses.size(); ++i) {
    const CadEllipse el = EllipseForExchange(content.userEllipses[i]);
    dwg_point_3d c{el.cx, el.cy, el.z};
    const double majLen = std::hypot(static_cast<double>(el.majVx), static_cast<double>(el.majVy));
    if (majLen < 1e-12)
      continue;
    if (Dwg_Entity_ELLIPSE* e = dwg_add_ELLIPSE(blkhdr, &c, majLen, el.ratio)) {
      apply(e->parent, AttrAt(content.userEllAttrs, i));
      SetDwgEllipse(e, el);
    }
  }
  for (size_t i = 0; i + 1 < content.userPolylineOffsets.size(); ++i) {
    const int a = content.userPolylineOffsets[i];
    const int b = content.userPolylineOffsets[i + 1];
    const int nv = b - a;
    if (nv < 2)
      continue;
    if (PolylineIsStraight3d(content.userPolylineVerts, content.userPolylineVertsBulge, a, b)) {
      std::vector<dwg_point_3d> pts;
      for (int v = a; v < b; ++v)
        pts.push_back({content.vertex(v).x, content.vertex(v).y, content.vertex(v).z});
      if (Dwg_Entity_POLYLINE_3D* pl = dwg_add_POLYLINE_3D(blkhdr, nv, pts.data())) {
        if (i < content.userPolylineClosed.size() && content.userPolylineClosed[i] != 0)
          pl->flag = static_cast<BITCODE_RC>(pl->flag | 1);
        apply(pl->parent, AttrAt(content.userPolylineAttrs, i));
      }
      continue;
    }
    std::vector<dwg_point_2d> pts(static_cast<size_t>(nv));
    for (int v = 0; v < nv; ++v) {
      const size_t k = static_cast<size_t>(a + v);
      pts[static_cast<size_t>(v)].x = content.vertex(k).x;
      pts[static_cast<size_t>(v)].y = content.vertex(k).y;
    }
    Dwg_Entity_LWPOLYLINE* lw = dwg_add_LWPOLYLINE(blkhdr, nv, pts.data());
    if (lw == nullptr)
      continue;
    const double z0 = content.vertex(a).z;
    if (z0 != 0.0) {
      lw->elevation = z0;
      lw->flag = static_cast<BITCODE_BS>(lw->flag | 8);
    }
    if (i < content.userPolylineClosed.size() && content.userPolylineClosed[i] != 0)
      lw->flag = static_cast<BITCODE_BS>(lw->flag | 512);
    bool anyBulge = false;
    std::vector<double> bulges(static_cast<size_t>(nv), 0.0);
    for (int v = 0; v < nv; ++v) {
      const size_t vi = static_cast<size_t>(a + v);
      const double bg = vi < content.userPolylineVertsBulge.size() ? content.userPolylineVertsBulge[vi] : 0.0;
      if (bg == 0.0)
        continue;
      bulges[static_cast<size_t>(v)] = static_cast<double>(bg);
      anyBulge = true;
    }
    if (anyBulge) {
      lw->num_bulges = static_cast<BITCODE_BL>(nv);
      lw->bulges = static_cast<BITCODE_BD*>(calloc(static_cast<size_t>(nv), sizeof(BITCODE_BD)));
      if (lw->bulges != nullptr) {
        for (int v = 0; v < nv; ++v)
          lw->bulges[v] = bulges[static_cast<size_t>(v)];
        lw->flag = static_cast<BITCODE_BS>(lw->flag | 16);
      } else {
        lw->num_bulges = 0;
      }
    }
    apply(lw->parent, AttrAt(content.userPolylineAttrs, i));
  }
  for (size_t i = 0; i < content.cadAnnotations.size(); ++i) {
    const CadAnnotation& an = content.cadAnnotations[i];
    const double textHeight = std::max(static_cast<double>(CadAnnotationHeightWorld(an, modelUnitsPerPlottedInch)), 1e-3);
    dwg_point_3d p{an.insX, an.insY, an.insZ};
    const EntityAttributes* at = AttrAt(content.cadAnnotationAttrs, i);
    if (an.kind == CadAnnotation::Kind::Mtext) {
      const std::string wire = DwgMtextWire(an.text, an.fontFamily);
      const double bw = std::max(1.0, static_cast<double>(std::fabs(an.boxMaxX - an.boxMinX)));
      double insX = an.insX, insY = an.insY;  // issue #1667: the attachment point of the rotated frame
      CadMtextInsertionFromBox(an, &insX, &insY); p.x = insX; p.y = insY;
      if (Dwg_Entity_MTEXT* e = dwg_add_MTEXT(blkhdr, &p, bw, wire.c_str())) {
        e->linespace_factor = std::clamp(an.mtextBaselineSpacing * 0.6, 0.25, 4.0);  // always: see the model writer
        e->linespace_style = an.mtextExactSpacing ? 2 : 1;
        e->text_height = textHeight;
        e->attachment = static_cast<BITCODE_BS>(std::clamp(an.mtextAttach, 1, 9));
        e->x_axis_dir = {std::cos(static_cast<double>(an.rotationRad)), std::sin(static_cast<double>(an.rotationRad)), 0.0};
        if (CadAnnotationTilted(an)) {  // its point and X direction in the block's axes, and its plane (issue #1700)
          const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
          const double rot = static_cast<double>(an.rotationRad);
          const ray3d::Vec3 q = CadAnnotationPlaneToLocal(an, insX, insY);
          const ray3d::Vec3 d = ray3d::Add(ray3d::Scale(ocs.xAxis, std::cos(rot)), ray3d::Scale(ocs.yAxis, std::sin(rot)));
          e->ins_pt = {q.x, q.y, q.z};
          e->x_axis_dir = {d.x, d.y, d.z};
          e->extrusion = {ocs.zAxis.x, ocs.zAxis.y, ocs.zAxis.z};
        }
        if (tw.dwg != nullptr && tw.dwg->header.version >= R_2018) {
          if (an.annotative)
            e->is_not_annotative = 0;
          else
            e->is_not_annotative = 1;
          if (an.annotative && e->parent != nullptr)
            WriteAnnotativeEntityEed(tw.dwg, e->parent, &an.annotativeVisibleScaleNames);
          if (an.annotative && e->parent != nullptr && tw.annotContext != nullptr &&
              tw.layerState != nullptr)
            DwgExportAttachMtextAnnotationContext(tw.annotContext, e->parent, e, an, *tw.layerState);
        }
        apply(e->parent, at);
      }
    } else if (an.kind == CadAnnotation::Kind::Text) {
      if (Dwg_Entity_TEXT* e = dwg_add_TEXT(blkhdr, SanitizeDwgTextSymbols(an.text).c_str(), &p, textHeight)) {
        e->rotation = static_cast<double>(an.rotationRad);
        if (CadAnnotationTilted(an)) {  // its plane coordinates are its OCS (issue #1700)
          const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
          e->ins_pt.x = an.insX;
          e->ins_pt.y = an.insY;
          e->elevation = an.insZ;
          e->extrusion = {ocs.zAxis.x, ocs.zAxis.y, ocs.zAxis.z};
        }
        if (tw.dwg != nullptr && tw.dwg->header.version >= R_2018 && an.annotative && e->parent != nullptr)
          WriteAnnotativeEntityEed(tw.dwg, e->parent, &an.annotativeVisibleScaleNames);
        if (an.annotative && e->parent != nullptr && tw.annotContext != nullptr && tw.layerState != nullptr)
          DwgExportAttachTextAnnotationContext(tw.annotContext, e->parent, e, an, *tw.layerState);
        apply(e->parent, at);
      }
    }
  }
}

/// Adds an INSERT of \p name standing at \p xf, moved by \p addX and \p addY, in the plane it is tilted to.
static Dwg_Entity_INSERT* AddDwgInsert(Dwg_Object_BLOCK_HEADER* hdr, const std::string& name, const CadBlockXform& xf,
                                       double addX, double addY) {
  dwg_point_3d ins{xf.x + addX, xf.y + addY, xf.z};
  double rotation = DwgAngle(xf.rotZ);
  BITCODE_BE normal{0.0, 0.0, 1.0};
  ray3d::Vec3 ocs;
  if ((xf.rotX != 0.0 || xf.rotY != 0.0) &&
      InsertToOcs(xf, ins.x, ins.y, ins.z, &ocs, &normal.x, &normal.y, &normal.z, &rotation))
    ins = {ocs.x, ocs.y, ocs.z};
  Dwg_Entity_INSERT* e = dwg_add_INSERT(hdr, &ins, name.c_str(), xf.sx, xf.sy, xf.sz, rotation);
  if (e != nullptr)
    e->extrusion = normal;
  return e;
}

static void WriteBlockDefinitionNestedInserts(Dwg_Object_BLOCK_HEADER* blkhdr, const CadBlockContent& content,
                                               TableWriter& tw) {
  if (blkhdr == nullptr)
    return;
  for (const CadBlockNested& n : content.nested) {
    if (n.defName.empty())
      continue;
    if (Dwg_Entity_INSERT* e0 = AddDwgInsert(blkhdr, n.defName, n.xf, 0.0, 0.0))
      tw.Apply(e0->parent, n.attrs);
  }
}

// Creates the GOSURVEY_POINT block definition (marker + attribute tags) once per export. Returns
// nullptr if the block header could not be created, in which case the caller skips every point
// rather than writing a broken INSERT.
Dwg_Object_BLOCK_HEADER* EnsureSurveyPointBlockDef(Dwg_Data* dwg, double markerRadius) {
  Dwg_Object_BLOCK_HEADER* blkhdr = dwg_add_BLOCK_HEADER(dwg, kSurveyPointBlockName);
  if (blkhdr == nullptr)
    return nullptr;
  blkhdr->explodable = 1;
  dwg_add_BLOCK(blkhdr, kSurveyPointBlockName);
  dwg_point_3d c{0.0, 0.0, 0.0};
  dwg_add_CIRCLE(blkhdr, &c, markerRadius);
  const double th = markerRadius * 0.8;
  // Match the two populated attributes. Elevation is the INSERT's own Z coordinate.
  dwg_point_3d pNum{markerRadius * 1.5, markerRadius * 0.5, 0.0};
  dwg_add_ATTDEF(blkhdr, th, 0, "Point Number", &pNum, "NUMBER", "");
  dwg_point_3d pDesc{markerRadius * 1.5, -markerRadius * 0.5, 0.0};
  dwg_add_ATTDEF(blkhdr, th, 0, "Description", &pDesc, "DESCRIPTION", "");
  dwg_add_ENDBLK(blkhdr);
  return blkhdr;
}

Dwg_Object_BLOCK_HEADER* EnsureStyledSurveyPointBlockDef(
    Dwg_Data* dwg, const AppCommandState& state, const std::string& name,
    const SurveyPointStyleDefinition& style, double radius) {
  auto* header = dwg_add_BLOCK_HEADER(dwg, name.c_str());
  if (header == nullptr) return nullptr;
  header->explodable = 1;
  dwg_add_BLOCK(header, name.c_str());
  auto inherit = [](Dwg_Object_Entity* entity) {
    if (entity != nullptr) SetEntityColorFromStorage(&entity->color, "ByBlock", true);
  };
  auto line = [&](double x0, double y0, double x1, double y1) {
    dwg_point_3d a{x0, y0, 0}, b{x1, y1, 0};
    if (auto* entity = dwg_add_LINE(header, &a, &b)) inherit(entity->parent);
  };
  dwg_point_3d origin{0, 0, 0};
  if (style.markerVisible) {
    if (style.markerType == 2 && !style.markerBlockName.empty()) {
      CadBlockRef reference;
      reference.defName = style.markerBlockName;
      double minX = 0, minY = 0, maxX = 0, maxY = 0;
      CadBlockWorldAabb(state.drawing.blockDefs, reference, &minX, &minY, &maxX, &maxY);
      const double span = std::max(maxX - minX, maxY - minY);
      const double scale = style.markerSizeType == 3 ? 1.0 : span > 1.e-12 ? 2 * radius / span : 1.0;
      const auto& fixed = style.markerFixedScale;
      if (auto* entity = dwg_add_INSERT(header, &origin, style.markerBlockName.c_str(),
          scale * (style.markerSizeType == 3 ? fixed[0] : 1.0),
          scale * (style.markerSizeType == 3 ? fixed[1] : 1.0),
          scale * (style.markerSizeType == 3 ? fixed[2] : 1.0), 0)) inherit(entity->parent);
    } else if (style.markerType == 0 || style.customMarker == 0) {
      if (auto* entity = dwg_add_POINT(header, &origin)) inherit(entity->parent);
    } else if (style.customMarker == 2) {
      line(-radius, 0, radius, 0);
      line(0, -radius, 0, radius);
    } else if (style.customMarker == 3) {
      line(-radius, -radius, radius, radius);
      line(-radius, radius, radius, -radius);
    } else if (style.customMarker == 4) {
      line(0, -radius, 0, radius);
    }
    // Only a custom marker carries the circle and square; the viewport draws none for a POINT or a block.
    const unsigned overlay = style.markerType == 1 ? style.markerOverlay : 0u;
    if ((overlay & 1u) != 0)
      if (auto* entity = dwg_add_CIRCLE(header, &origin, radius)) inherit(entity->parent);
    if ((overlay & 2u) != 0) {
      line(-radius, -radius, radius, -radius);
      line(radius, -radius, radius, radius);
      line(radius, radius, -radius, radius);
      line(-radius, radius, -radius, -radius);
    }
  }
  dwg_point_3d number{radius * 1.5, radius * .5, 0}, description{radius * 1.5, -radius * .5, 0};
  dwg_add_ATTDEF(header, std::max(radius * .8, 1.e-6), 0, "Point Number", &number, "NUMBER", "");
  dwg_add_ATTDEF(header, std::max(radius * .8, 1.e-6), 0, "Description", &description, "DESCRIPTION", "");
  dwg_add_ENDBLK(header);
  return header;
}

// REQ-366, issue #607: native DWG DIMENSION objects (save side).
//
// Writes a BITCODE_CMC from the same colour storage convention CadColor.hpp uses ("ByLayer" /
// "ACI:N" / "#RRGGBB" / legacy name). Mirrors TableWriter::Apply's entity-colour branch above —
// DIMSTYLE has no ByBlock concept, so that case collapses to ByLayer.
void DimStyleSetCmc(BITCODE_CMC* out, const std::string& storage, bool useTrueColor) {
  if (out == nullptr)
    return;
  std::string s = storage;
  if (s == "ByBlock")
    s = "ByLayer";
  SetCmcFromStorage(out, s, useTrueColor);
}

// REQ-366 DIMSTYLE field mapping table: only the arrow block NAME maps (DimArrowType -> AutoCAD's
// stock arrow block). "" (empty) means AutoCAD's own default closed-filled arrow.
const char* DimArrowBlockName(DimArrowType t) {
  switch (t) {
    case DimArrowType::ClosedFilled: return "";
    case DimArrowType::ClosedBlank:  return "_CLOSEDBLANK";
    case DimArrowType::Tick:         return "_ARCHTICK";
    case DimArrowType::Dot:          return "_DOT";
    case DimArrowType::Open:         return "_OPEN";
    case DimArrowType::None:         return "_NONE";
  }
  return "";
}

// Finds (or creates) the DWG DIMSTYLE table entry named `wantedName`, disambiguating a name
// collision with "_2", "_3", ... (REQ-366 statement 1). GoSurvey models one ACTIVE DimensionStyle
// per drawing today (AppCommandState::activeDimensionStyle; DimensionStyle.hpp), so in practice
// this writes exactly one entry — the disambiguation loop exists for forward-compat with a future
// per-dimension style snapshot, which DimensionStyle.hpp's own header comment names as a known
// follow-up.
Dwg_Object_DIMSTYLE* EnsureDimStyleNamed(Dwg_Data* dwg, const std::string& wantedName) {
  std::string base = wantedName.empty() ? "Standard" : wantedName;
  std::string name = base;
  for (int n = 2; n < 1000; ++n) {
    BITCODE_H existing = dwg_find_tablehandle(dwg, name.c_str(), "DIMSTYLE");
    if (existing == nullptr)
      break;
    Dwg_Object* o = dwg_resolve_handle_silent(dwg, existing->absolute_ref);
    if (o != nullptr && o->fixedtype == DWG_TYPE_DIMSTYLE && o->tio.object != nullptr &&
        o->tio.object->tio.DIMSTYLE != nullptr)
      return o->tio.object->tio.DIMSTYLE;  // reuse (e.g. "Standard" already exists)
    name = base + "_" + std::to_string(n);
  }
  Dwg_Object_DIMSTYLE* ds = dwg_add_DIMSTYLE(dwg, name.c_str());
  if (ds != nullptr && dwg->header_vars.DIMSTYLE == nullptr)
    dwg->header_vars.DIMSTYLE = dwg_add_handleref(dwg, 5, dwg_obj_generic_handlevalue(ds), nullptr);
  return ds;
}

// Writes the anonymous "*D<n>" block AutoCAD expects every DIMENSION to own (REQ-366 statement 1):
// the same lines/arrows/text CadDimBuildWorldStrokes already produces for viewport/PDF/DXF, so a
// reader that shows block content without regenerating dimensions still draws the right picture.
// Points are in WORLD (local-storage) coordinates, same convention CadDimWorldStrokes already
// uses — unlike WriteBlockDefinitionGeometry's named blocks, an AutoCAD anonymous dimension block
// is not re-transformed by an INSERT; its content is baked at the dimension's actual location.
Dwg_Object_BLOCK_HEADER* WriteDimAnonymousBlock(Dwg_Data* dwg, int* anonCounter,
                                                const CadDimWorldStrokes& strokes, double z,
                                                double originX, double originY,
                                                const std::string& labelText, double labelHeight,
                                                const CadAnnotation* plane = nullptr, BITCODE_H textStyle = nullptr) {
  // Skip names already used: model space and sheets share one block table, and each keeps its own counter.
  std::string name;
  do {
    name = "*D" + std::to_string(++(*anonCounter));
  } while (dwg_find_tablehandle(dwg, name.c_str(), "BLOCK") != nullptr);
  Dwg_Object_BLOCK_HEADER* bh = dwg_add_BLOCK_HEADER(dwg, name.c_str());
  if (bh == nullptr)
    return nullptr;
  bh->anonymous = 1;
  dwg_add_BLOCK(bh, name.c_str());
  // A tilted dimension's strokes are in its plane's coordinates (issue #1700): placed where they stand.
  const bool tilted = plane != nullptr && CadAnnotationTilted(*plane);
  auto w = [&](double lx, double ly, dwg_point_3d* p) {
    if (tilted) {
      const ray3d::Vec3 q = CadAnnotationPlaneToLocal(*plane, lx, ly);
      p->x = q.x + originX;
      p->y = q.y + originY;
      p->z = q.z;
      return;
    }
    p->x = static_cast<double>(lx) + originX;
    p->y = static_cast<double>(ly) + originY;
    p->z = z;
  };
  // The dimension's own colors: AutoCAD shows this block until it next regenerates the dimension.
  const CadDimOverrides own = plane != nullptr ? plane->dimOverrides : CadDimOverrides{};
  const auto paint = [](auto* e, const std::string& color) {
    if (e != nullptr && !color.empty())
      SetEntityColorFromStorage(&e->parent->color, color, false);
  };
  for (const CadDimWorldSeg& s : strokes.segs) {
    dwg_point_3d a{}, b{};
    w(s.x0, s.y0, &a);
    w(s.x1, s.y1, &b);
    paint(dwg_add_LINE(bh, &a, &b), s.kind == CadDimWorldSeg::Kind::Extension ? own.extLineColor : own.dimLineColor);
  }
  // Arrow triangles: three LINEs per triangle (same primitive set WriteBlockDefinitionGeometry
  // already uses elsewhere — no filled-triangle entity is needed for a correct picture).
  for (const CadDimWorldTri& t : strokes.arrows) {
    dwg_point_3d p0{}, p1{}, p2{};
    w(t.x0, t.y0, &p0);
    w(t.x1, t.y1, &p1);
    w(t.x2, t.y2, &p2);
    paint(dwg_add_LINE(bh, &p0, &p1), own.dimLineColor);
    paint(dwg_add_LINE(bh, &p1, &p2), own.dimLineColor);
    paint(dwg_add_LINE(bh, &p2, &p0), own.dimLineColor);
  }
  if (strokes.ok && !labelText.empty()) {
    dwg_point_3d lp{};
    w(strokes.labelX, strokes.labelY, &lp);
    // MTEXT centred on the label point, as AutoCAD writes it, so fractions stack and codes are read.
    if (Dwg_Entity_MTEXT* e = dwg_add_MTEXT(bh, &lp, 0.0, DwgMtextWire(labelText, plane ? plane->fontFamily : "").c_str())) {
      e->text_height = std::max(labelHeight, 1e-3);
      paint(e, own.textColor);
      e->attachment = 5;
      e->x_axis_dir = {std::cos(strokes.labelRotRad), std::sin(strokes.labelRotRad), 0.0};
      if (textStyle != nullptr)
        e->style = dwg_add_handleref(dwg, 5, textStyle->absolute_ref, nullptr);
      if (tilted) {  // its point and X direction where they stand, and its plane
        const ucs::Ucs ocs = CadAnnotationPlaneAxes(*plane);
        const ray3d::Vec3 d = ray3d::Add(ray3d::Scale(ocs.xAxis, std::cos(strokes.labelRotRad)),
                                         ray3d::Scale(ocs.yAxis, std::sin(strokes.labelRotRad)));
        e->x_axis_dir = {d.x, d.y, d.z};
        e->extrusion = {ocs.zAxis.x, ocs.zAxis.y, ocs.zAxis.z};
      }
    }
  }
  dwg_add_ENDBLK(bh);
  return bh;
}
