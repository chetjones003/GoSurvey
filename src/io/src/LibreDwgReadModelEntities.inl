template <typename Polyline>
static std::vector<Dwg_Object*> ReadDwgPolylineVertices(Dwg_Data* dwg, const Polyline* poly) {
  std::vector<Dwg_Object*> vertices;
  if (poly == nullptr)
    return vertices;
  // R2004+ stores the vertex handles. Earlier versions delimit the sequence with first and last.
  if (dwg->header.version >= R_2004) {
    for (BITCODE_BL i = 0; poly->vertex != nullptr && i < poly->num_owned; ++i)
      if (Dwg_Object* v = poly->vertex[i] != nullptr ? dwg_ref_object(dwg, poly->vertex[i]) : nullptr)
        vertices.push_back(v);
  } else if (poly->first_vertex != nullptr && poly->last_vertex != nullptr) {
    const Dwg_Object* last = dwg_ref_object(dwg, poly->last_vertex);
    if (last != nullptr) {
      for (Dwg_Object* v = dwg_ref_object(dwg, poly->first_vertex);
           v != nullptr && v->index <= last->index && v->fixedtype != DWG_TYPE_SEQEND;
           v = dwg_next_object(v)) {
        vertices.push_back(v);
      }
    }
  }
  return vertices;
}

static std::string DwgModernTableCellText(const Dwg_Data* dwg, const Dwg_TABLE_value& value) {
  std::string display = FromT(dwg, value.value_string);
  if (!display.empty() || (value.format_flags & 1) != 0)
    return display;
  if (value.data_type == 4 && value.data_date != nullptr && value.data_size % 2 == 0) {
    std::vector<std::uint16_t> utf16(value.data_size / 2 + 1, 0);
    std::memcpy(utf16.data(), value.data_date, value.data_size);
    return libredwgcad_detail::DecodeDwgString(utf16.data(), true);
  }
  if (value.data_type == 1)
    return std::to_string(static_cast<std::int32_t>(value.data_long));
  if (value.data_type == 2) {
    char number[64];
    std::snprintf(number, sizeof(number), "%.15g", value.data_double);
    return number;
  }
  return {};
}

/// AutoCAD's flag for a table cell that has its own text height.
constexpr BITCODE_BL kDwgCellTextHeightOverride = 0x80;
/// And for one that has its own alignment.
constexpr BITCODE_BL kDwgCellAlignmentOverride = 0x10;

static bool DwgTableHasUnmodeledContents(const Dwg_Entity_TABLE& table) {
  if (table.num_break_rows == 0 || table.tdata.rows == nullptr || table.tdata.cols == nullptr)
    return false;  // The caller reports the undecoded table itself.
  if (table.has_break_data || table.tdata.num_field_refs > 0 || table.fdata.cellstyle.data_flags != 0)
    return true;
  if (table.fdata.num_merged_cells > 0) {
    const auto* merge = table.fdata.merged_cells;
    if (table.fdata.num_merged_cells != 1 || merge == nullptr || merge->top_row != 0 ||
        merge->bottom_row != 0 || merge->left_col != 0 || merge->right_col + 1 != table.tdata.num_cols)
      return true;
  }
  for (BITCODE_BL c = 0; c < table.tdata.num_cols; ++c) {
    const auto& col = table.tdata.cols[c];
    if (col.cellstyle.data_flags != 0 || col.num_customdata_items != 0)
      return true;
  }
  for (BITCODE_BL r = 0; r < table.tdata.num_rows; ++r) {
    const auto& row = table.tdata.rows[r];
    if (row.cellstyle.data_flags != 0 || row.num_customdata_items != 0)
      return true;
    for (BITCODE_BL c = 0; row.cells != nullptr && c < row.num_cells; ++c) {
      const auto& cell = row.cells[c];
      const auto& own = cell.cellstyle;
      const bool alignmentOnly = ((own.property_override_flags | own.content_format.property_override_flags) &
                                  ~kDwgCellAlignmentOverride) == 0 &&
                                 own.margin_override_flags == 0 && own.num_borders == 0 && own.merge_flags == 0;
      if ((own.data_flags != 0 && !alignmentOnly) || cell.has_linked_data != 0 || cell.num_customdata_items != 0 ||
          cell.num_cell_contents > 1)
        return true;
      if (cell.num_cell_contents == 1 && cell.cell_contents != nullptr) {
        const auto& content = cell.cell_contents[0];
        if (content.type != 1 || content.value.data_type != 4 ||
            (content.has_content_format_overrides != 0 &&
             (content.content_format.property_override_flags &
              ~(kDwgCellTextHeightOverride | kDwgCellAlignmentOverride)) != 0))
          return true;
      }
    }
  }
  return false;
}

static bool ReadDwgModernTableCells(Dwg_Data* dwg, const Dwg_Entity_TABLE& native, CadTable& table,
                                    float modelUnitsPerPlottedInch) {
  const auto& data = native.tdata;
  if (data.num_cols == 0 || data.num_rows == 0 || data.cols == nullptr || data.rows == nullptr ||
      native.num_break_rows == 0 ||
      static_cast<std::uint64_t>(data.num_cols) * data.num_rows > 1'000'000)
    return false;
  table.cols = static_cast<int>(data.num_cols);
  table.width = 0.0;
  table.height = 0.0;
  for (BITCODE_BL col = 0; col < data.num_cols; ++col) {
    const auto width = static_cast<double>(data.cols[col].width);
    if (!std::isfinite(width) || width <= 0)
      return false;
    table.columnWeights.push_back(width);
    table.width += width;
  }
  for (BITCODE_BL r = 0; r < data.num_rows; ++r) {
    const auto& row = data.rows[r];
    const auto height = static_cast<double>(row.height);
    if (!std::isfinite(height) || height <= 0 || row.num_cells != data.num_cols || row.cells == nullptr)
      return false;
    table.rowWeights.push_back(height);
    table.height += height;
    for (BITCODE_BL col = 0; col < row.num_cells; ++col) {
      const auto& cell = row.cells[col];
      std::string text;
      const Dwg_ContentFormat* textFormat = nullptr;
      for (BITCODE_BL n = 0; cell.cell_contents != nullptr && n < cell.num_cell_contents; ++n) {
        const auto& content = cell.cell_contents[n];
        if (content.type != 1)
          continue;
        if (!textFormat && content.has_content_format_overrides != 0)
          textFormat = &content.content_format;
        if (!text.empty())
          text += '\n';
        text += DwgModernTableCellText(dwg, content.value);
      }
      table.cells.push_back(std::move(text));
      const double textHeight = textFormat && textFormat->text_height > 0.0 ? textFormat->text_height
          : cell.cellstyle.content_format.text_height > 0.0 ? cell.cellstyle.content_format.text_height
          : row.cellstyle.content_format.text_height;
      table.cellTextHeightsInches.push_back(std::isfinite(textHeight) && textHeight > 0.0
          ? textHeight / std::max<double>(modelUnitsPerPlottedInch, 1.e-6) : 0.0);
      // The alignment set on this cell alone, over its row's style.
      BITCODE_BL alignment = 0;
      if (((cell.cellstyle.property_override_flags | cell.cellstyle.content_format.property_override_flags) &
           kDwgCellAlignmentOverride) != 0)
        alignment = cell.cellstyle.content_format.cell_alignment;
      if (textFormat && (textFormat->property_override_flags & kDwgCellAlignmentOverride) != 0)
        alignment = textFormat->cell_alignment;
      table.cellAlignments.push_back(alignment >= 1 && alignment <= 9 ? static_cast<int>(alignment) : 0);
    }
  }
  if (native.fdata.num_merged_cells == 1 && native.fdata.merged_cells != nullptr) {
    const auto& merged = native.fdata.merged_cells[0];
    table.mergeTitleRow = merged.top_row == 0 && merged.bottom_row == 0 && merged.left_col == 0 &&
                          merged.right_col + 1 == data.num_cols;
  }
  return std::isfinite(table.width) && std::isfinite(table.height);
}

// The DWG writer leaves an invisible outline for each loop just ahead of the hatch, and never ties the two together. Any
// other invisible polyline is one somebody hid, and is still theirs.
bool IsHatchScaffold(const Dwg_Data& dwg, const Dwg_Object& obj) {
  for (BITCODE_BL i = obj.index; i < dwg.num_objects; ++i) {
    const Dwg_Object& o = dwg.object[i];
    if (o.fixedtype == DWG_TYPE_HATCH)
      return i > obj.index && o.tio.entity != nullptr && o.tio.entity->tio.HATCH != nullptr &&
             o.tio.entity->tio.HATCH->is_associative == 0 &&
             i - obj.index <= o.tio.entity->tio.HATCH->num_paths;
    if (o.fixedtype != DWG_TYPE_LWPOLYLINE || o.tio.entity == nullptr || o.tio.entity->invisible == 0)
      return false;
  }
  return false;
}

void ImportObject(AppCommandState& st, Dwg_Data* dwg, Dwg_Object* obj, const Xf2& xf, int depth,
                  std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
                  AppCommandState* blockDefCatalog, const LegacyLeaderScaleContext& scaleContext) {
  if (obj == nullptr || obj->supertype != DWG_SUPERTYPE_ENTITY || obj->tio.entity == nullptr)
    return;
  Dwg_Object_Entity* ent = obj->tio.entity;
  if (ent->entmode == 1)
    return;
  const EntityAttributes at = AttrFromEnt(dwg, ent);
  const Dwg_Object_Type ty = obj->fixedtype;

  if (ty == DWG_TYPE_LINE && ent->tio.LINE != nullptr) {
    const Dwg_Entity_LINE* e = ent->tio.LINE;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    xf.apply(e->start.x, e->start.y, &x0, &y0);
    xf.apply(e->end.x, e->end.y, &x1, &y1);
    LocalLine(st, x0, y0, e->start.z, x1, y1, e->end.z, at);
    return;
  }
  if (ty == DWG_TYPE_CIRCLE && ent->tio.CIRCLE != nullptr) {
    const Dwg_Entity_CIRCLE* e = ent->tio.CIRCLE;
    // REQ-312 / GitHub issue #435: read extrusion, convert OCS centre to world.
    const double ox = e->extrusion.x;
    const double oy = e->extrusion.y;
    const double oz = e->extrusion.z;
    double ex = ox, ey = oy, ez = oz;
    RotateExtrusionByXf(xf, &ex, &ey);
    if (DwgExtrusionIsFlat(ex, ey, ez)) {
      double cx = 0, cy = 0;
      xf.apply(e->center.x, e->center.y, &cx, &cy);
      const double sc = std::max(std::fabs(xf.sx), std::fabs(xf.sy));
      LocalCircle(st, cx, cy, e->radius * sc, e->center.z, at, ex, ey, ez);
      return;
    }
    ray3d::Vec3 w{};
    if (!DwgOcsToWorld(e->center.x, e->center.y, e->center.z, ox, oy, oz, &w)) {
      NoteSkip(skipHist, "CIRCLE(degenerate extrusion)");
      if (degenerateExtrusions)
        ++(*degenerateExtrusions);
      return;
    }
    // Validate rotated extrusion is still non-degenerate (rotation preserves length, but guard).
    ucs::Ucs tmp;
    if (!ucs::FromNormal({0, 0, 0}, {ex, ey, ez}, &tmp)) {
      NoteSkip(skipHist, "CIRCLE(degenerate extrusion)");
      if (degenerateExtrusions)
        ++(*degenerateExtrusions);
      return;
    }
    double cx = 0, cy = 0;
    xf.apply(w.x, w.y, &cx, &cy);
    const double sc = std::max(std::fabs(xf.sx), std::fabs(xf.sy));
    LocalCircle(st, cx, cy, e->radius * sc, w.z, at, ex, ey, ez);
    return;
  }
  if (ty == DWG_TYPE_ARC && ent->tio.ARC != nullptr) {
    const Dwg_Entity_ARC* e = ent->tio.ARC;
    const double ox = e->extrusion.x;
    const double oy = e->extrusion.y;
    const double oz = e->extrusion.z;
    double ex = ox, ey = oy, ez = oz;
    RotateExtrusionByXf(xf, &ex, &ey);
    if (DwgExtrusionIsFlat(ex, ey, ez)) {
      double cx = 0, cy = 0;
      xf.apply(e->center.x, e->center.y, &cx, &cy);
      const double sc = std::max(std::fabs(xf.sx), std::fabs(xf.sy));
      double from = e->start_angle, to = e->end_angle;
      if (xf.sx * xf.sy < 0.0) {  // mirrored: the ends change places
        from = -e->end_angle;
        to = -e->start_angle;
      }
      if (xf.sx < 0.0) from += kPi, to += kPi;
      LocalArc(st, cx, cy, e->radius * sc, from + xf.ang, to + xf.ang, e->center.z, at, ex, ey, ez);
      return;
    }
    ray3d::Vec3 w{};
    if (!DwgOcsToWorld(e->center.x, e->center.y, e->center.z, ox, oy, oz, &w)) {
      NoteSkip(skipHist, "ARC(degenerate extrusion)");
      if (degenerateExtrusions)
        ++(*degenerateExtrusions);
      return;
    }
    ucs::Ucs tmp;
    if (!ucs::FromNormal({0, 0, 0}, {ex, ey, ez}, &tmp)) {
      NoteSkip(skipHist, "ARC(degenerate extrusion)");
      if (degenerateExtrusions)
        ++(*degenerateExtrusions);
      return;
    }
    double cx = 0, cy = 0;
    xf.apply(w.x, w.y, &cx, &cy);
    const double sc = std::max(std::fabs(xf.sx), std::fabs(xf.sy));
    // Angles need no adjustment — OCS shares frame axes (issue #435 Expected).
    LocalArc(st, cx, cy, e->radius * sc, e->start_angle + xf.ang, e->end_angle + xf.ang, w.z, at, ex, ey, ez);
    return;
  }
  if (ty == DWG_TYPE_ELLIPSE && ent->tio.ELLIPSE != nullptr) {
    const Dwg_Entity_ELLIPSE* e = ent->tio.ELLIPSE;
    double cx = 0, cy = 0;
    xf.apply(e->center.x, e->center.y, &cx, &cy);
    // The axes are directions in the world, the minor one square to the major and the ellipse's own normal.
    const auto turned = [&](const ray3d::Vec3& v) {
      double x = 0, y = 0;
      xf.apply(v.x, v.y, &x, &y);
      return ray3d::Vec3{x - xf.ox, y - xf.oy, v.z};
    };
    const ray3d::Vec3 major{e->sm_axis.x, e->sm_axis.y, e->sm_axis.z};
    const ray3d::Vec3 minor = ray3d::Scale(ray3d::Cross({e->extrusion.x, e->extrusion.y, e->extrusion.z}, major), e->axis_ratio);
    CadEllipse el{};
    if (!EllipseFromAxes({cx - st.drawing.worldDocumentOriginX, cy - st.drawing.worldDocumentOriginY, e->center.z}, turned(major),
                         turned(minor), e->start_angle, e->end_angle, &el)) {
      NoteSkip(skipHist, "ELLIPSE(degenerate)");
      return;
    }
    st.drawing.userEllipses.push_back(el);
    st.drawing.userEllAttrs.push_back(at);
    return;
  }
  if (ty == DWG_TYPE_LWPOLYLINE && ent->tio.LWPOLYLINE != nullptr) {
    if (IsHatchScaffold(*dwg, *obj)) {
      NoteSkip(skipHist, "LWPOLYLINE(hidden hatch outline)");
      return;
    }
    const Dwg_Entity_LWPOLYLINE* e = ent->tio.LWPOLYLINE;
    ucs::Ucs ocs;
    if ((e->flag & 1) != 0 &&
        !ucs::FromNormal({0, 0, 0}, {e->extrusion.x, e->extrusion.y, e->extrusion.z}, &ocs)) {
      NoteSkip(skipHist, "LWPOLYLINE(degenerate extrusion)");
      if (degenerateExtrusions)
        ++(*degenerateExtrusions);
      return;
    }
    std::vector<double> xyz;
    xyz.reserve(static_cast<size_t>(e->num_points) * 3);
    for (BITCODE_BL i = 0; i < e->num_points; ++i) {
      const ray3d::Vec3 w = ucs::UcsToWorld(ocs, {e->points[i].x, e->points[i].y, e->elevation});
      double x = 0, y = 0;
      xf.apply(w.x, w.y, &x, &y);
      xyz.push_back(x);
      xyz.push_back(y);
      xyz.push_back(w.z);
    }
    const bool closed = (e->flag & 512) != 0;
    // REQ-316 / ADR-047 (DWG side, REQ-325 / ADR-053 increment 4): group-42-equivalent bulges, one
    // per vertex, present whenever `bulges` is non-null — LibreDWG's own `num_bulges` flag bit (16).
    std::vector<double> bulge;
    if (e->bulges != nullptr && e->num_bulges > 0) {
      bulge.reserve(e->num_bulges);
      for (BITCODE_BL i = 0; i < e->num_bulges; ++i)
        bulge.push_back(e->bulges[i]);
    }
    // The cofactor transform preserves the plane orientation even for a mirrored block insert.
    auto normal = ray3d::Vec3{ocs.zAxis.x * xf.sy, ocs.zAxis.y * xf.sx, ocs.zAxis.z * xf.sx * xf.sy};
    RotateExtrusionByXf(xf, &normal.x, &normal.y);
    normal = ray3d::Normalize(normal);
    LocalPolyline(st, xyz, closed, at, bulge.empty() ? nullptr : &bulge, normal);
    return;
  }
  if ((ty == DWG_TYPE_POLYLINE_2D || ty == DWG_TYPE_POLYLINE_3D)) {
    std::vector<double> xyz;
    bool closed = false;
    const auto* poly2d = ty == DWG_TYPE_POLYLINE_2D ? ent->tio.POLYLINE_2D : nullptr;
    const auto* poly3d = ty == DWG_TYPE_POLYLINE_3D ? ent->tio.POLYLINE_3D : nullptr;
    const auto vertices = poly2d != nullptr ? ReadDwgPolylineVertices(dwg, poly2d)
                                            : ReadDwgPolylineVertices(dwg, poly3d);
    for (Dwg_Object* v : vertices) {
      if (v->fixedtype == DWG_TYPE_VERTEX_2D && v->tio.entity != nullptr && v->tio.entity->tio.VERTEX_2D != nullptr) {
        const Dwg_Entity_VERTEX_2D* p = v->tio.entity->tio.VERTEX_2D;
        if ((p->flag & 16) != 0)
          continue;
        double x = 0, y = 0;
        xf.apply(p->point.x, p->point.y, &x, &y);
        xyz.push_back(x);
        xyz.push_back(y);
        xyz.push_back(p->point.z);
      } else if (v->fixedtype == DWG_TYPE_VERTEX_3D && v->tio.entity != nullptr &&
                 v->tio.entity->tio.VERTEX_3D != nullptr) {
        const Dwg_Entity_VERTEX_3D* p = v->tio.entity->tio.VERTEX_3D;
        double x = 0, y = 0;
        xf.apply(p->point.x, p->point.y, &x, &y);
        xyz.push_back(x);
        xyz.push_back(y);
        xyz.push_back(p->point.z);
      }
    }
    if (poly2d != nullptr)
      closed = (poly2d->flag & 1) != 0;
    else if (poly3d != nullptr)
      closed = (poly3d->flag & 1) != 0;
    LocalPolyline(st, xyz, closed, at);
    return;
  }
  // Text keeps a tilted plane (issue #1700) at the top level of model space and directly in a block
  // definition being read; an exploded insert's content and a sheet are drawn in plan.
  const bool keepsTiltedText = depth == 0 ? scaleContext.modelSpace : depth == 1 && blockDefCatalog != nullptr;
  if (ty == DWG_TYPE_TEXT && ent->tio.TEXT != nullptr) {
    const Dwg_Entity_TEXT* e = ent->tio.TEXT;
    double x = 0, y = 0;
    xf.apply(e->ins_pt.x, e->ins_pt.y, &x, &y);
    const bool annotative = ImportEedMarksAnnotative(dwg, ent) ||
        (ent->xdicobjhandle != nullptr && ent->xdicobjhandle->absolute_ref != 0 &&
         DwgImportDefaultContextUnitsPerPlottedInch(dwg, ent) > 0.0);
    bool fromCannoscale = false;
    const double sourceMup =
        annotative ? AnnotativeSourceUnitsPerPlottedInch(dwg, ent, scaleContext, depth, &fromCannoscale) : 0.0;
    const double textHeight = e->height * xf.scaleAlong(-std::sin(e->rotation), std::cos(e->rotation));
    const std::string text = FromT(dwg, e->text_value);
    LocalText(st, x, y, e->elevation, textHeight, e->rotation + xf.ang, AcadTextPercentCodesToPlain(text),
              CadAnnotation::Kind::Text, at, annotative, ent, dwg, &xf, {}, sourceMup);
    st.drawing.cadAnnotations.back().underline = text.rfind("%%u", 0) == 0 || text.rfind("%%U", 0) == 0;
    if (xf.isIdentity() && keepsTiltedText) {
      // A tilted TEXT (issue #1700): its insertion, elevation and angle are in the OCS of its extrusion.
      ucs::Ucs ocs;
      const ray3d::Vec3 n{e->extrusion.x, e->extrusion.y, e->extrusion.z};
      if (std::isfinite(n.x) && std::isfinite(n.y) && std::isfinite(n.z) &&
          !IsFlatNormal(n.x, n.y, n.z) &&
          ucs::FromNormal({0.0, 0.0, 0.0}, n, &ocs)) {
        const ray3d::Vec3 w = ucs::UcsToWorld(ocs, {e->ins_pt.x, e->ins_pt.y, e->elevation});
        const ray3d::Vec3 d = ray3d::Add(ray3d::Scale(ocs.xAxis, std::cos(e->rotation)), ray3d::Scale(ocs.yAxis, std::sin(e->rotation)));
        (void)PlaceTiltedImportedText(st, &st.drawing.cadAnnotations.back(), e->extrusion, w, d);
      }
    }
    // A linked style reapplies its fixed height. Keep the entity's height and take only its font.
    if (depth == 0 || keepsTiltedText)
      st.drawing.cadAnnotations.back().fontFamily = ImportTextStyleFontFamily(dwg, e->style);
    return;
  }
  if (ty == DWG_TYPE_MTEXT && ent->tio.MTEXT != nullptr) {
    const Dwg_Entity_MTEXT* e = ent->tio.MTEXT;
    double x = 0, y = 0;
    xf.apply(e->ins_pt.x, e->ins_pt.y, &x, &y);
    const double rot = std::atan2(e->x_axis_dir.y, e->x_axis_dir.x);
    const bool annotative =
        ImportEedMarksAnnotative(dwg, ent) ||
        (dwg->header.version >= R_2018 && e->is_not_annotative == 0) ||
        (ent->xdicobjhandle != nullptr && ent->xdicobjhandle->absolute_ref != 0 &&
         DwgImportDefaultContextUnitsPerPlottedInch(dwg, ent) > 0.0);
    // The frame scales with the block transform along the text's own axes (as the multileader label does).
    const auto axisScale = [](double s) { return std::isfinite(s) && s > 1e-12 ? s : 1.0; };
    // A tilted MTEXT's direction is foreshortened in plan, which is not a scale (issue #1700).
    const double planLength = axisScale(std::hypot(e->x_axis_dir.x, e->x_axis_dir.y));
    const double ws = axisScale(std::hypot(xf.sx * e->x_axis_dir.x, xf.sy * e->x_axis_dir.y) / planLength);
    const double hs = axisScale(std::hypot(xf.sx * -e->x_axis_dir.y, xf.sy * e->x_axis_dir.x) / planLength);
    const bool topLevelModelText = depth == 0 && scaleContext.modelSpace;
    ImportedMtextFrame frame{static_cast<int>(e->attachment), e->rect_width * ws, e->extents_width * ws,
                             e->extents_height * hs};
    if (annotative && topLevelModelText && std::isfinite(e->rect_height))
      frame.definedHeight = e->rect_height * hs;
    bool fromCannoscale = false;
    const double sourceMup =
        annotative ? AnnotativeSourceUnitsPerPlottedInch(dwg, ent, scaleContext, depth, &fromCannoscale) : 0.0;
    // Issue #1685: with no usable default context the entity's own wrap width may belong to another scale;
    // AutoCAD draws the context of the current scale, so its wrap width is the one to keep. Its cached
    // extents are not kept with it (AutoCAD recomputes them), so the frame height is estimated from the text.
    if (fromCannoscale) {
      if (const auto* context = DwgImportMtextContextForScale(dwg, ent, scaleContext.scaleHandle);
          context != nullptr && std::isfinite(context->rect_width) && context->rect_width > 0.0)
        frame = ImportedMtextFrame{frame.attachment, context->rect_width * ws, 0.0, 0.0};
    }
    // Every MTEXT, nested ones too: an exploded insert or dimension block (a 2-line angular dimension's
    // "\A1;90\U+00B001'33"") is drawn and written back from the rich wire like any other.
    const std::string text = AcadMtextToRichWire(FromT(dwg, e->text), e->text_height);
    LocalText(st, x, y, e->ins_pt.z, e->text_height * hs, rot + xf.ang, text,
              CadAnnotation::Kind::Mtext, at, annotative, ent, dwg, &xf, frame, sourceMup);
    const double factor = e->linespace_factor >= 0.25 && e->linespace_factor <= 4.0 ? e->linespace_factor : 1.0;
    st.drawing.cadAnnotations.back().mtextBaselineSpacing = factor * (5.0 / 3.0);
    st.drawing.cadAnnotations.back().mtextExactSpacing = e->linespace_style == 2;
    if (xf.isIdentity() && keepsTiltedText && !st.drawing.cadAnnotations.empty())  // a tilted MTEXT (#1700)
      (void)PlaceTiltedImportedText(st, &st.drawing.cadAnnotations.back(), e->extrusion,
                                    {e->ins_pt.x, e->ins_pt.y, e->ins_pt.z},
                                    {e->x_axis_dir.x, e->x_axis_dir.y, e->x_axis_dir.z});
    if (depth == 0 || keepsTiltedText)
      st.drawing.cadAnnotations.back().fontFamily = ImportTextStyleFontFamily(dwg, e->style);
    return;
  }
  if (ty == DWG_TYPE_SPLINE && ent->tio.SPLINE != nullptr) {
    if (ImportSpline(st, ent->tio.SPLINE, xf, at))
      return;
    NoteSkip(skipHist, "SPLINE(degenerate or unsupported)");
    return;
  }
  if (ty == DWG_TYPE_LEADER && ent->tio.LEADER != nullptr) {
    if (ImportLeaderEntity(st, dwg, ent->tio.LEADER, xf, at, scaleContext))
      return;
    NoteSkip(skipHist, "LEADER(degenerate or unsupported)");
    return;
  }
  if (ty == DWG_TYPE_MULTILEADER && ent->tio.MULTILEADER != nullptr) {
    const Dwg_Entity_MULTILEADER* ml = ent->tio.MULTILEADER;
    if (ml->ctx.has_content_blk && !ml->ctx.has_content_txt) {
      NoteSkip(skipHist, "MULTILEADER(block content, issue #619)");
      return;
    }
    // A label in a tilted plane is read at the top level of model space only (issue #1700).
    if (ImportMultileaderEntity(st, dwg, ml, xf, at, ent, xf.isIdentity() && depth == 0 && scaleContext.modelSpace,
                                !scaleContext.modelSpace))
      return;
    NoteSkip(skipHist, "MULTILEADER(unsupported layout, issue #619)");
    return;
  }
  if (ty == DWG_TYPE__3DFACE && ent->tio._3DFACE != nullptr) {
    if (Import3DFaceAsMesh(st, dwg, ent, ent->tio._3DFACE, xf, at))
      return;
    NoteSkip(skipHist, "3DFACE(degenerate)");
    return;
  }
  if (ty == DWG_TYPE_SOLID && ent->tio.SOLID != nullptr) {
    const Dwg_Entity_SOLID* e = ent->tio.SOLID;
    if (Import2DSolidOrTrace(st, e->corner1, e->corner2, e->corner3, e->corner4, e->elevation, xf, at))
      return;
    NoteSkip(skipHist, "SOLID(degenerate)");
    return;
  }
  if (ty == DWG_TYPE_TRACE && ent->tio.TRACE != nullptr) {
    const Dwg_Entity_TRACE* e = ent->tio.TRACE;
    if (Import2DSolidOrTrace(st, e->corner1, e->corner2, e->corner3, e->corner4, e->elevation, xf, at))
      return;
    NoteSkip(skipHist, "TRACE(degenerate)");
    return;
  }
  if (ty == DWG_TYPE_POLYLINE_MESH && ent->tio.POLYLINE_MESH != nullptr) {
    if (ImportPolylineMesh(st, dwg, obj, ent->tio.POLYLINE_MESH, xf, at))
      return;
    NoteSkip(skipHist, "POLYLINE_MESH(degenerate or unsupported)");
    return;
  }
  if (ty == DWG_TYPE_POLYLINE_PFACE && ent->tio.POLYLINE_PFACE != nullptr) {
    if (ImportPolylinePFace(st, dwg, obj, ent->tio.POLYLINE_PFACE, xf, at))
      return;
    NoteSkip(skipHist, "POLYLINE_PFACE(degenerate or unsupported)");
    return;
  }
  if (ty == DWG_TYPE_IMAGE || ty == DWG_TYPE_WIPEOUT || ty == DWG_TYPE_PDFUNDERLAY ||
      ty == DWG_TYPE_DWFUNDERLAY || ty == DWG_TYPE_DGNUNDERLAY) {
    NoteSkip(skipHist, "IMAGE/underlay(reference not imported)");
    return;
  }
  if (ty == DWG_TYPE_POINT && ent->tio.POINT != nullptr) {
    const Dwg_Entity_POINT* e = ent->tio.POINT;
    double px = 0.0, py = 0.0;
    xf.apply(e->x, e->y, &px, &py);
    CadPoint cp;
    cp.x = px - st.drawing.worldDocumentOriginX;
    cp.y = py - st.drawing.worldDocumentOriginY;
    cp.z = e->z;
    st.drawing.cadPoints.push_back(cp);
    st.drawing.cadPointAttrs.push_back(at);
    return;
  }
  if (ty == DWG_TYPE_HATCH && ent->tio.HATCH != nullptr) {
    const Dwg_Entity_HATCH* h = ent->tio.HATCH;
    if (h->is_gradient_fill != 0) {
      NoteSkip(skipHist, "HATCH(gradient fill not imported yet, issue #608)");
      return;
    }
    if (ImportHatchEntity(st, dwg, h, xf, at, ent))
      return;
    NoteSkip(skipHist, "HATCH(degenerate or unsupported boundary)");
    return;
  }
  if (ty == DWG_TYPE_TABLE && ent->tio.TABLE != nullptr) {
    const Dwg_Entity_TABLE* tab = ent->tio.TABLE;
    const bool modern = dwg->header.version >= R_2010b;
    CadTable table;
    if (modern ? ReadDwgModernTableCells(dwg, *tab, table, st.drawing.modelUnitsPerPlottedInch)
               : tab->num_cols >= 1 && tab->num_rows >= 1 && tab->cells != nullptr) {
      table.nativeDwgTable = modern;
      if (!modern)
        table.cols = static_cast<int>(tab->num_cols);
      if (tab->tablestyle != nullptr) {
        Dwg_Object* tableStyleObject =
            dwg_resolve_handle_silent(dwg, tab->tablestyle->absolute_ref);
        if (tableStyleObject != nullptr && tableStyleObject->fixedtype == DWG_TYPE_TABLESTYLE &&
            tableStyleObject->tio.object != nullptr &&
            tableStyleObject->tio.object->tio.TABLESTYLE != nullptr)
          table.styleName = FromT(dwg, tableStyleObject->tio.object->tio.TABLESTYLE->name);
      }
      double ix = tab->ins_pt.x, iy = tab->ins_pt.y;
      xf.apply(ix, iy, &ix, &iy);
      table.insX = ix - st.drawing.worldDocumentOriginX;
      table.insY = iy - st.drawing.worldDocumentOriginY;
      table.insZ = tab->ins_pt.z;
      const auto& horizontal = modern ? tab->hor_dir : tab->horiz_direction;
      table.rotationRad = static_cast<double>((modern && std::hypot(horizontal.x, horizontal.y) > 1e-12
                                                  ? std::atan2(horizontal.y, horizontal.x)
                                                  : tab->rotation) + xf.ang);
      const ray3d::Vec3 tn{tab->extrusion.x, tab->extrusion.y, tab->extrusion.z};
      ucs::Ucs tocs;
      if (xf.isIdentity() && depth == 0 && scaleContext.modelSpace && std::isfinite(tn.x) && std::isfinite(tn.y) &&
          std::isfinite(tn.z) &&
          !IsFlatNormal(tn.x, tn.y, tn.z) &&
          ucs::FromNormal({0.0, 0.0, 0.0}, tn, &tocs)) {
        // A tilted TABLE (issue #1700): its insertion (group 10) is in the OCS of group 210 and its
        // rows run along group 11, a world direction; read at the top level of model space only.
        const ray3d::Vec3 w = ucs::UcsToWorld(tocs, {tab->ins_pt.x, tab->ins_pt.y, tab->ins_pt.z});
        const ray3d::Vec3 local{w.x - st.drawing.worldDocumentOriginX, w.y - st.drawing.worldDocumentOriginY, w.z};
        const ray3d::Vec3 q = ucs::WorldToUcs(tocs, local);
        table.nx = tocs.zAxis.x;
        table.ny = tocs.zAxis.y;
        table.nz = tocs.zAxis.z;
        table.insX = q.x;
        table.insY = q.y;
        table.insZ = q.z;
        const ray3d::Vec3 d{horizontal.x, horizontal.y, horizontal.z};
        if (ray3d::Length(d) > 1e-12)
          table.rotationRad = std::atan2(ray3d::Dot(d, tocs.yAxis), ray3d::Dot(d, tocs.xAxis));
      }
      if (tab->col_widths != nullptr && tab->num_cols > 0) {
        double sum = 0.0;
        for (BITCODE_BL c = 0; c < tab->num_cols; ++c)
          sum += tab->col_widths[c];
        table.width = std::max(sum, 1.0);
      }
      if (tab->row_heights != nullptr && tab->num_rows > 0) {
        double sum = 0.0;
        for (BITCODE_BL r = 0; r < tab->num_rows; ++r)
          sum += tab->row_heights[r];
        table.height = std::max(sum, 1.0);
      }
      const unsigned long nCells = tab->num_cells;
      table.cells.reserve(static_cast<size_t>(nCells));
      for (unsigned long ci = 0; ci < nCells; ++ci)
        table.cells.push_back(FromT(dwg, tab->cells[ci].text_value));
      st.drawing.cadTables.push_back(std::move(table));
      st.drawing.cadTableAttrs.push_back(at);
      return;
    }
    NoteSkip(skipHist, "TABLE(degenerate)");
    return;
  }
  if (ty == DWG_TYPE_INSERT) {
    if (ent->tio.INSERT != nullptr && ent->tio.INSERT->block_header != nullptr) {
      Dwg_Object* insBlk = dwg_resolve_handle_silent(dwg, ent->tio.INSERT->block_header->absolute_ref);
      if (DwgInsertReferencesForeignDynamicDefinition(dwg, insBlk)) {
        AppCommandState& catalog = blockDefCatalog != nullptr ? *blockDefCatalog : st;
        bool canEval = false;
        if (insBlk != nullptr &&
            EnsureDwgBlockDefinitionImported(catalog, dwg, insBlk, skipHist, degenerateExtrusions,
                                             scaleContext)) {
          const std::string bname = BlockHeaderDwgName(dwg, insBlk);
          const int di = CadBlockFindDef(catalog.drawing.blockDefs, bname);
          canEval = di >= 0 && !catalog.drawing.blockDefs[static_cast<size_t>(di)].parameters.empty();
        }
        if (!canEval) {
          NoteSkip(skipHist, "INSERT(dynamic block definition; expected *U instance)");
          return;
        }
      }
    }
    if (depth == 0) {
      if (TryImportInsertAsBlockRef(st, dwg, ent, depth, at, skipHist, degenerateExtrusions,
                                    scaleContext))
        return;
    } else if (ImportNestedInsertAsBlockRef(st, dwg, ent, xf, skipHist, degenerateExtrusions,
                                            blockDefCatalog, scaleContext)) {
      return;
    }
    ExplodeInsert(st, dwg, ent, depth, skipHist, degenerateExtrusions, blockDefCatalog, scaleContext);
    return;
  }
  // REQ-366, issue #607: Aligned / Linear / 3-point Angular DIMENSION entities read back into
  // GoSurvey's own dimension kind (statement 3). Any other subtype falls through to the branch
  // below, which imports the anonymous *D block's drawn geometry instead.
  if ((ty == DWG_TYPE_DIMENSION_ALIGNED || ty == DWG_TYPE_DIMENSION_LINEAR ||
       ty == DWG_TYPE_DIMENSION_ANG3PT) &&
      ent->tio.DIMENSION_common != nullptr) {
    const Dwg_DIMENSION_common* common = ent->tio.DIMENSION_common;
    const BITCODE_3BD* xline1 = nullptr;
    const BITCODE_3BD* xline2 = nullptr;
    const BITCODE_3BD* centerOrDef = nullptr;
    double rot = 0.0;
    if (ty == DWG_TYPE_DIMENSION_ALIGNED && ent->tio.DIMENSION_ALIGNED != nullptr) {
      xline1 = &ent->tio.DIMENSION_ALIGNED->xline1_pt;
      xline2 = &ent->tio.DIMENSION_ALIGNED->xline2_pt;
      centerOrDef = &common->def_pt;
    } else if (ty == DWG_TYPE_DIMENSION_LINEAR && ent->tio.DIMENSION_LINEAR != nullptr) {
      xline1 = &ent->tio.DIMENSION_LINEAR->xline1_pt;
      xline2 = &ent->tio.DIMENSION_LINEAR->xline2_pt;
      centerOrDef = &common->def_pt;
      rot = ent->tio.DIMENSION_LINEAR->dim_rotation;
    } else if (ty == DWG_TYPE_DIMENSION_ANG3PT && ent->tio.DIMENSION_ANG3PT != nullptr) {
      xline1 = &ent->tio.DIMENSION_ANG3PT->xline1_pt;
      xline2 = &ent->tio.DIMENSION_ANG3PT->xline2_pt;
      centerOrDef = &ent->tio.DIMENSION_ANG3PT->center_pt;
    }
    if (!ImportSupportedDimension(st, dwg, xf, ty, common, xline1, xline2, centerOrDef, rot, at, ent,
                                  depth == 0 && scaleContext.modelSpace))
      ExplodeDimensionBlock(st, dwg, common, depth, skipHist, degenerateExtrusions, scaleContext);
    return;
  }
  // A 2-line angular dimension measures the same angle as a 3-point one. In plan only: its points are world points.
  if (ty == DWG_TYPE_DIMENSION_ANG2LN && ent->tio.DIMENSION_ANG2LN != nullptr) {
    const Dwg_Entity_DIMENSION_ANG2LN& dim = *ent->tio.DIMENSION_ANG2LN;
    BITCODE_3BD vertex{}, ext1{}, ext2{};
    if (IsFlatNormal(dim.extrusion.x, dim.extrusion.y, dim.extrusion.z) &&
        TwoLineAngularAsThreePoint(dim, &vertex, &ext1, &ext2) &&
        ImportSupportedDimension(st, dwg, xf, DWG_TYPE_DIMENSION_ANG3PT, ent->tio.DIMENSION_common, &ext1, &ext2, &vertex,
                                 0.0, at, ent, depth == 0 && scaleContext.modelSpace)) {
      CadAnnotation& a = st.drawing.cadAnnotations.back();
      const bool level = StyleProperty(CadDimensionStyleForAnnotation(st, a).props, "textAlignment") == "Horizontal";
      if (dim.text_rotation == 0.0 && !level) {  // along its arc, upright in the UCS it was drawn in
        const double ucsX = std::isfinite(dim.horiz_dir) && xf.isIdentity() ? -dim.horiz_dir : 0.0;
        a.rotationRad = ucsX + CadDimReadableTextRotation(
                                   std::atan2(a.insX - a.dimAngVertexX, a.dimAngVertexY - a.insY) - ucsX);
      }
      return;
    }
  }
  if ((ty == DWG_TYPE_DIMENSION_RADIUS || ty == DWG_TYPE_DIMENSION_DIAMETER ||
       ty == DWG_TYPE_DIMENSION_ORDINATE || ty == DWG_TYPE_DIMENSION_ANG2LN) &&
      ent->tio.DIMENSION_common != nullptr) {
    // REQ-366 statement 3: not mapped to a GoSurvey dimension kind — the *D block's drawn geometry
    // is kept as plain entities, and the subtype is named ONCE (aggregated via NoteSkip/skipHist,
    // same mechanism every other "skipped N of kind X" case in this file uses) rather than once per
    // instance.
    const char* subtype = ty == DWG_TYPE_DIMENSION_RADIUS     ? "DIMENSION(Radius, unsupported subtype)"
                          : ty == DWG_TYPE_DIMENSION_DIAMETER  ? "DIMENSION(Diameter, unsupported subtype)"
                          : ty == DWG_TYPE_DIMENSION_ORDINATE  ? "DIMENSION(Ordinate, unsupported subtype)"
                                                                : "DIMENSION(2-line Angular, unsupported subtype)";
    NoteSkip(skipHist, subtype);
    ExplodeDimensionBlock(st, dwg, ent->tio.DIMENSION_common, depth, skipHist, degenerateExtrusions,
                          scaleContext);
    return;
  }
  if (ty == DWG_TYPE__3DSOLID && ent->tio._3DSOLID != nullptr) {
    ImportAcisSolid(st, dwg, ent, ent->tio._3DSOLID, xf, at, skipHist);
    return;
  }
  if (ty == DWG_TYPE_SEQEND || ty == DWG_TYPE_VERTEX_2D || ty == DWG_TYPE_VERTEX_3D || ty == DWG_TYPE_ENDBLK)
    return;
  if (const std::string plant = libredwgplant::PlantClassName(dwg, obj); !plant.empty()) {
    // Model-space Plant 3D parts are placed by ImportPlantParts (D-2026-10-08-b).
    if (depth != 0)
      NoteSkip(skipHist, (plant + "(inside a block, not placed)").c_str());
    return;
  }
  // LibreDWG represents unmodeled Civil 3D classes as UNKNOWN_ENT. The variable type still
  // identifies the drawing's CLASS table entry (type - 500); use that name in the loss report so
  // a real baseline tells us which Civil 3D records need support instead of collapsing thousands
  // of different objects into the unhelpful "UNKNOWN_ENT" bucket.
  if (ty == DWG_TYPE_UNKNOWN_ENT && dwg != nullptr && obj->type >= 500 && dwg->dwg_class != nullptr) {
    const unsigned classIndex = static_cast<unsigned>(obj->type - 500u);
    if (classIndex < dwg->num_classes && dwg->dwg_class[classIndex].dxfname != nullptr) {
      const char* className = dwg->dwg_class[classIndex].dxfname;
      if (std::strcmp(className, "AECC_COGO_POINT") == 0) {
        const auto nodeNumber = libredwgcivil::DecodeCogoPointNumber(
            obj->unknown_bits, static_cast<std::size_t>(obj->num_unknown_bits));
        if (depth == 0 && nodeNumber.has_value()) {
          const auto point = std::find_if(st.drawing.surveyPoints.begin(), st.drawing.surveyPoints.end(),
              [&](const SurveyPoint& value) { return value.id == *nodeNumber; });
          if (point != st.drawing.surveyPoints.end()) {
            point->layer = LayerName(dwg, ent);
            point->color = ColorStorage(ent->color);
            return;
          }
        }
        const auto center = libredwgcivil::DecodeCogoPointProxyCenter(
            ent->preview, static_cast<std::size_t>(ent->preview_size));
        if (center.has_value()) {
          double x = 0.0, y = 0.0;
          xf.apply(center->x, center->y, &x, &y);
          if (nodeNumber.has_value()) {
            const bool exists = std::any_of(st.drawing.surveyPoints.begin(), st.drawing.surveyPoints.end(),
                [&](const SurveyPoint& value) { return value.id == *nodeNumber; });
            if (!exists) {
              SurveyPoint point{};
              point.id = *nodeNumber;
              point.easting = x - st.drawing.worldDocumentOriginX;
              point.northing = y - st.drawing.worldDocumentOriginY;
              point.elevation = libredwgcivil::NormalizeCivilElevation(center->z);
              point.layer = LayerName(dwg, ent);
              point.color = ColorStorage(ent->color);
              point.labelStyle = SurveyPointLabelStyle::None;
              st.drawing.surveyPoints.push_back(std::move(point));
              NoteSkip(skipHist, "AECC_COGO_POINT(description/point-group/label-style fields not decoded)");
            }
          }
          return;
        }
        NoteSkip(skipHist, "AECC_COGO_POINT(proxy graphics unsupported or malformed)");
        return;
      }
      if (depth == 0 && std::strcmp(className, "AECC_SURFACE_CONTOUR_LABEL_GROUP") == 0) {
        // Imported by ImportCivilContourLabels once the surfaces exist. A group with no label stores
        // a degenerate outline at the origin, which is not drawing content.
        if (libredwgcivil::DecodeSurfaceContourLabel(obj->unknown_bits,
                static_cast<std::size_t>(obj->num_unknown_bits), ent->preview,
                static_cast<std::size_t>(ent->preview_size)).has_value())
          return;
      }
      if (depth == 0 && std::strcmp(className, "AECC_POINT_TABLE") == 0 &&
          ImportCivilPointTable(st, dwg, *obj, skipHist)) return;
      if (depth == 0 && std::strcmp(className, "AECC_SURFACE_ELEVATION_LABEL") == 0) {
        if (const auto label = libredwgcivil::DecodeSurfaceElevationLabel(
                obj->unknown_bits, static_cast<std::size_t>(obj->num_unknown_bits))) {
          std::string styleName = CivilSurfaceElevationLabelStyleName(dwg, *obj);
          if (styleName.empty()) styleName = "Elevation Only";
          ImportSurfaceElevationLabel(st, label->location, AttrFromEnt(dwg, ent), styleName);
          NoteSkip(skipHist, "AECC_SURFACE_ELEVATION_LABEL(imported as marker and text; label style from collector reference)");
          return;
        }
      }
      if (depth == 0 && std::strcmp(className, "AECC_TIN_SURFACE") == 0) {
        libredwgcivil::TinSurfaceIdentity identity;
        auto record = libredwgcivil::DecodeTinSurface(obj->unknown_bits,
                                                      static_cast<std::size_t>(obj->num_unknown_bits), &identity);
        if (record.has_value()) {
          CadSurface surface;
          surface.name = libredwgcad_detail::DecodeDwgString(record->name.c_str(), true);
          if (surface.name.empty()) surface.name = "Surface";
          const std::string baseName = surface.name;
          for (int suffix = 2; std::any_of(st.drawing.cadSurfaces.begin(), st.drawing.cadSurfaces.end(),
                                           [&](const CadSurface& value) { return value.name == surface.name; });
               ++suffix)
            surface.name = baseName + " (" + std::to_string(suffix) + ")";
          auto tin = std::make_shared<CadTin>();
          tin->vertsXyz = std::move(record->vertsXyz);
          for (std::size_t i = 0; i + 2 < tin->vertsXyz.size(); i += 3) {
            tin->vertsXyz[i] -= st.drawing.worldDocumentOriginX;
            tin->vertsXyz[i + 1] -= st.drawing.worldDocumentOriginY;
          }
          tin->indices = std::move(record->indices);
          surface.tin = std::move(tin);
          surface.importedFixedTin = true;
          if (const Dwg_Object* styleObject = ResolveTinSurfaceStyle(dwg, *obj))
            if (const auto style = DecodeCivilSurfaceStyleObject(*styleObject))
              surface.styleName = libredwgcad_detail::DecodeDwgString(style->name.c_str(), true);
          st.drawing.cadSurfaces.push_back(std::move(surface));
          st.drawing.cadSurfaceAttrs.push_back(AttrFromEnt(dwg, ent));
          NoteSkip(skipHist, "AECC_TIN_SURFACE(triangulation and style imported; contour smoothing, boundaries and edit definition not decoded)");
          return;
        }
        const std::string name = libredwgcad_detail::DecodeDwgString(identity.name.c_str(), true);
        const std::string warning = "AECC_TIN_SURFACE(unreadable; name " +
            (name.empty() ? "unavailable, handle " + std::to_string(obj->handle.value) : "\"" + name + "\"") +
            "; revision " + (identity.revision ? std::to_string(*identity.revision) : "unavailable") + ")";
        NoteSkip(skipHist, warning.c_str());
        // The cached wireframe describes the TIN's bounding box, including its elevation range.
        return;
      }
      if (std::strcmp(className, "AECC_FEATURE_LINE") == 0) {
        if (depth != 0 || !ImportCivilFeatureLine(st, dwg, *obj, at, skipHist))
          NoteSkip(skipHist, "AECC_FEATURE_LINE(geometry unavailable; cached preview omitted)");
        // Civil 3D can save preview rectangles for feature lines it does not display.
        return;
      }
      if (std::strcmp(className, "AECC_PARCEL") == 0 && IsSingleFeatureLineSiteParcel(dwg, *obj)) {
        NoteSkip(skipHist, "AECC_PARCEL(feature-line site container; cached preview omitted)");
        return;
      }
      // Civil 3D alignment label groups only store bounding-box rectangles (or origin-anchored empty boxes)
      // in proxy graphics; never pollute model space with giant white proxy boxes.
      if (std::strcmp(className, "AECC_ALIGNMENT_STATION_LABEL_GROUP") == 0 ||
          std::strcmp(className, "AECC_ALIGNMENT_MINOR_STATION_LABEL_GROUP") == 0 ||
          std::strcmp(className, "AECC_ALIGNMENT_GEOMPOINT_LABEL_GROUP") == 0 ||
          std::strcmp(className, "AECC_ALIGNMENT_VAGEOMPOINT_LABELING") == 0 ||
          std::strcmp(className, "AECC_ALIGNMENT_SUPERELEVATION_LABEL_GROUP") == 0 ||
          std::strcmp(className, "AECC_ALIGNMENT_DESIGN_SPEED_LABEL_GROUP") == 0 ||
          std::strcmp(className, "AECC_ALIGNMENT_CANT_LABEL_GROUP") == 0 ||
          std::strcmp(className, "AECC_ALIGNMENT_STATION_EQUATION_LABEL_GROUP") == 0 ||
          std::strcmp(className, "AECC_STATION_OFFSET_LABEL") == 0) {
        NoteSkip(skipHist, (std::string(className) + "(bounding-box proxy omitted)").c_str());
        return;
      }
      const auto preview = libredwgcivil::DecodeProxyGraphicPolylines(
          ent->preview, static_cast<std::size_t>(ent->preview_size));
      const bool parcelLabelBox = std::strcmp(className, "AECC_PARCEL") == 0 &&
          preview && preview->size() == 1 && preview->front().size() == 5;
      const bool gradingBox = std::strcmp(className, "AECC_GRADING") == 0 &&
          preview && preview->size() == 1 && preview->front().size() == 5;
      if (parcelLabelBox || gradingBox) {
        const auto& chain = preview->front();
        const auto& first = chain.front();
        const auto& last = chain.back();
        int horizontal = 0, vertical = 0;
        for (std::size_t i = 1; i < chain.size(); ++i) {
          const auto& a = chain[i - 1];
          const auto& b = chain[i];
          if (a.z != b.z) break;
          horizontal += a.y == b.y && a.x != b.x;
          vertical += a.x == b.x && a.y != b.y;
        }
        const auto& opposite = chain[2];
        if (first.x == last.x && first.y == last.y &&
            first.x != opposite.x && first.y != opposite.y && horizontal == 2 && vertical == 2) {
          NoteSkip(skipHist, (std::string(className) + "(bounding-box proxy omitted)").c_str());
          return;
        }
      }
      // A Civil object that draws nothing (an unlabelled label group, a parcel with no label) stores
      // its default label box (1.5 x 0.12, 1.0 x 0.2, or 2.5 x 0.2) at the world origin. Importing it
      // puts stray outlines millions of feet from the site.
      if (preview.has_value() && preview->size() == 1 &&
          std::all_of(preview->front().begin(), preview->front().end(), [parcelLabelBox](const CadPoint& v) {
            return v.z == 0.0 && v.x >= 0.0 && v.y >= 0.0 &&
                   ((v.x <= 1.5 && v.y <= 0.25) ||
                    (parcelLabelBox && (v.x == 0.0 || v.x == 2.5) && (v.y == 0.0 || v.y == 0.2))); })) {
        NoteSkip(skipHist, (std::string(className) + "(empty graphics)").c_str());
        return;
      }
      if (preview.has_value() && !preview->empty()) {
        for (const auto& chain : *preview) {
          std::vector<double> xyz;
          xyz.reserve(chain.size() * 3);
          for (const CadPoint& vertex : chain) {
            double x = 0.0, y = 0.0;
            xf.apply(vertex.x, vertex.y, &x, &y);
            xyz.push_back(x);
            xyz.push_back(y);
            xyz.push_back(vertex.z);
          }
          LocalPolyline(st, xyz, /*closed=*/false, at);
        }
        NoteSkip(skipHist, (std::string(className) +
                            "(semantic data not decoded; proxy preview imported as display geometry)")
                               .c_str());
        return;
      }
      NoteSkip(skipHist, className);
      return;
    }
  }
  NoteSkip(skipHist, obj->dxfname != nullptr ? obj->dxfname : "UNKNOWN");
}

// Resolve a layer's linetype handle (DXF 6) to its LTYPE table name. CONTINUOUS / ByLayer / an
// unresolved handle all collapse to the canonical "Continuous".
std::string LayerLinetypeName(Dwg_Data* dwg, const Dwg_Object_LAYER* ly) {
  if (dwg == nullptr || ly == nullptr || ly->ltype == nullptr)
    return "Continuous";
  Dwg_Object* o = dwg_resolve_handle_silent(dwg, ly->ltype->absolute_ref);
  if (o == nullptr || o->fixedtype != DWG_TYPE_LTYPE || o->tio.object == nullptr ||
      o->tio.object->tio.LTYPE == nullptr)
    return "Continuous";
  std::string n = FromT(dwg, o->tio.object->tio.LTYPE->name);
  std::string lower = n;
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  if (n.empty() || lower == "continuous" || lower == "bylayer")
    return "Continuous";
  return n;
}
