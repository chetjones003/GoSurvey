namespace dwg_solid_export {
void WorldPoint(const AppCommandState& st, const ray3d::Vec3& local, dwg_point_3d* out);
}

// Issue #611 / D-2026-10-01-e — triangle meshes and built TINs as POLYLINE_PFACE (ADR-026 amended).
namespace dwg_mesh_export {

namespace {
constexpr unsigned kMaxPfaceVerts = 5000000u;
constexpr unsigned kMaxPfaceFaces = 5000000u;
}  // namespace

bool WriteIndexedTriangles(int vertexCount, const std::function<void(int, dwg_point_3d*)>& fillVertex,
                           const std::vector<std::uint32_t>& indices, Dwg_Object_BLOCK_HEADER* hdr,
                           TableWriter* tw, const EntityAttributes* attr, Dwg_Data* dwg,
                           DwgExportMaterialContext* matCtx, const AppCommandState* st, float defR,
                           float defG, float defB, bool asPolylinePface) {
  if (hdr == nullptr || vertexCount < 3)
    return false;
  const size_t nTri = indices.size() / 3;
  if (nTri < 1 || nTri > kMaxPfaceFaces || static_cast<unsigned>(vertexCount) > kMaxPfaceVerts)
    return false;

  const auto applyEntity = [&](Dwg_Object_Entity* entParent) {
    if (entParent == nullptr)
      return;
    if (tw != nullptr && attr != nullptr)
      tw->Apply(entParent, *attr);
    if (dwg != nullptr && matCtx != nullptr && st != nullptr && attr != nullptr)
      DwgExportApplyEntityMaterial(dwg, matCtx, *st, entParent, attr, defR, defG, defB);
  };

  if (!asPolylinePface) {
    // LibreDWG can SIGSEGV on a second POLYLINE_PFACE in the same block (issue #663). Additional
    // TIN/mesh exports fall back to one 3DFACE per triangle; the GoSurvey JSON trailer is unchanged.
    bool wrote = false;
    for (size_t t = 0; t < nTri; ++t) {
      const std::uint32_t a = indices[t * 3 + 0];
      const std::uint32_t b = indices[t * 3 + 1];
      const std::uint32_t c = indices[t * 3 + 2];
      if (a >= static_cast<std::uint32_t>(vertexCount) || b >= static_cast<std::uint32_t>(vertexCount) ||
          c >= static_cast<std::uint32_t>(vertexCount))
        return false;
      dwg_point_3d p1{}, p2{}, p3{};
      fillVertex(static_cast<int>(a), &p1);
      fillVertex(static_cast<int>(b), &p2);
      fillVertex(static_cast<int>(c), &p3);
      Dwg_Entity__3DFACE* face = dwg_add_3DFACE(hdr, &p1, &p2, &p3, nullptr);
      if (face == nullptr || face->parent == nullptr)
        return false;
      applyEntity(face->parent);
      wrote = true;
    }
    return wrote;
  }

  std::vector<dwg_point_3d> verts(static_cast<size_t>(vertexCount));
  for (int vi = 0; vi < vertexCount; ++vi)
    fillVertex(vi, &verts[static_cast<size_t>(vi)]);
  std::vector<dwg_face> faces(nTri);
  for (size_t t = 0; t < nTri; ++t) {
    const std::uint32_t a = indices[t * 3 + 0];
    const std::uint32_t b = indices[t * 3 + 1];
    const std::uint32_t c = indices[t * 3 + 2];
    if (a >= static_cast<std::uint32_t>(vertexCount) || b >= static_cast<std::uint32_t>(vertexCount) ||
        c >= static_cast<std::uint32_t>(vertexCount))
      return false;
    faces[t][0] = static_cast<BITCODE_BSd>(static_cast<int>(a) + 1);
    faces[t][1] = static_cast<BITCODE_BSd>(static_cast<int>(b) + 1);
    faces[t][2] = static_cast<BITCODE_BSd>(static_cast<int>(c) + 1);
    faces[t][3] = 0;
  }
  Dwg_Entity_POLYLINE_PFACE* pf =
      dwg_add_POLYLINE_PFACE(hdr, static_cast<unsigned>(vertexCount), static_cast<unsigned>(nTri),
                             verts.data(), faces.data());
  if (pf == nullptr || pf->parent == nullptr)
    return false;
  applyEntity(pf->parent);
  return true;
}

bool WriteCadMesh(const AppCommandState& st, const CadMesh& mesh, Dwg_Object_BLOCK_HEADER* hdr,
                  TableWriter* tw, const EntityAttributes* attr, Dwg_Data* dwg,
                  DwgExportMaterialContext* matCtx, bool asPolylinePface) {
  const int nv = mesh.vertexCount();
  if (nv < 3 || mesh.indices.size() < 3)
    return false;
  float defR = 0.78f;
  float defG = 0.78f;
  float defB = 0.78f;
  if (!mesh.parts.empty()) {
    defR = mesh.parts[0].r;
    defG = mesh.parts[0].g;
    defB = mesh.parts[0].b;
  }
  return WriteIndexedTriangles(
      nv,
      [&](int vi, dwg_point_3d* out) {
        const size_t o = static_cast<size_t>(vi) * 3;
        dwg_solid_export::WorldPoint(st, ray3d::Vec3{mesh.vertsXyz[o], mesh.vertsXyz[o + 1],
                                                     mesh.vertsXyz[o + 2]},
                                     out);
      },
      mesh.indices, hdr, tw, attr, dwg, matCtx, &st, defR, defG, defB, asPolylinePface);
}

bool WriteCadSurfaceTin(const AppCommandState& st, const CadSurface& surface, Dwg_Object_BLOCK_HEADER* hdr,
                        TableWriter* tw, const EntityAttributes* attr, Dwg_Data* dwg,
                        DwgExportMaterialContext* matCtx, bool asPolylinePface) {
  if (surface.tin == nullptr)
    return false;
  const CadTin& tin = *surface.tin;
  const int nv = tin.vertexCount();
  if (nv < 3 || tin.indices.size() < 3)
    return false;
  return WriteIndexedTriangles(
      nv,
      [&](int vi, dwg_point_3d* out) {
        const size_t o = static_cast<size_t>(vi) * 3;
        dwg_solid_export::WorldPoint(st, ray3d::Vec3{tin.vertsXyz[o], tin.vertsXyz[o + 1],
                                                     tin.vertsXyz[o + 2]},
                                     out);
      },
      tin.indices, hdr, tw, attr, dwg, matCtx, &st, 0.42f, 0.62f, 0.78f, asPolylinePface);
}

size_t CountSkippedMeshes(const AppCommandState& st) {
  size_t n = 0;
  for (const std::shared_ptr<const CadMesh>& mp : st.drawing.cadMeshes) {
    if (mp == nullptr || mp->triangleCount() < 1)
      ++n;
  }
  return n;
}

size_t CountSkippedSurfaces(const AppCommandState& st) {
  size_t n = 0;
  for (const CadSurface& s : st.drawing.cadSurfaces) {
    if (s.tin == nullptr || s.triangleCount() < 1)
      ++n;
  }
  return n;
}

}  // namespace dwg_mesh_export

// Issue #616: LibreDWG has no dwg_add_TABLE — export grid + cell MTEXT (AutoCAD-visible fallback).
namespace dwg_table_export {

bool WriteCadTable(const AppCommandState& st, const CadTable& table, Dwg_Object_BLOCK_HEADER* hdr,
                   TableWriter& tw, const EntityAttributes* attr, DwgExportFieldContext* fldCtx,
                   std::uint64_t blockOwnerHandle, double ox, double oy, float modelUnitsPerPlottedInch) {
  if (hdr == nullptr || table.cols <= 0)
    return false;
  const int rows = CadTableRowCount(table);
  const double w = std::max<double>(table.width, 1.0e-3);
  const double h = std::max<double>(table.height, 1.0e-3);
  const auto* tableStyle = CadTableFindStyle(st.drawing.tableStyles, table.styleName);
  const std::map<std::string, std::string> emptyProperties;
  const auto& properties = tableStyle ? tableStyle->props : emptyProperties;
  const auto rowKind = [&](std::size_t row) -> std::string {
    return row == 0 && table.mergeTitleRow ? "Title" : row == static_cast<std::size_t>(table.mergeTitleRow ? 1 : 0) ? "Header" : "Data";
  };
  // Where a table-local point stands: in the table's own plane when it is tilted (issue #1700).
  const bool tiltedTable = CadTableTilted(table);
  const ucs::Ucs tablePlane = CadTablePlaneAxes(table);
  auto worldLocal = [&](double lx, double ly, dwg_point_3d* p) {
    const ray3d::Vec3 q = CadTableLocalToPoint3(table, lx, ly);
    p->x = q.x + ox;
    p->y = q.y + oy;
    p->z = q.z;
  };
  auto seg = [&](double lx0, double ly0, double lx1, double ly1) {
    dwg_point_3d a{}, b{};
    worldLocal(lx0, ly0, &a);
    worldLocal(lx1, ly1, &b);
    if (Dwg_Entity_LINE* e = dwg_add_LINE(hdr, &a, &b))
      if (attr != nullptr)
        tw.Apply(e->parent, *attr);
  };
  for (int r = 0; r <= rows; ++r) {
    const double ly = CadTableBandBoundary(table.rowWeights, rows, r, h);
    seg(0.0, ly, w, ly);
  }
  for (int c = 0; c <= table.cols; ++c) {
    const double lx = CadTableBandBoundary(table.columnWeights, table.cols, c, w);
    const double top = table.mergeTitleRow && c > 0 && c < table.cols ?
        CadTableBandBoundary(table.rowWeights, rows, 1, h) : 0.0;
    seg(lx, top, lx, h);
  }
  std::vector<CadTableCellRect> cells;
  CadTableLayoutWorldCells(table, &cells);
  const double rotRad = static_cast<double>(table.rotationRad);
  for (size_t ci = 0; ci < cells.size() && ci < table.cells.size(); ++ci) {
    const auto local = CadTableLocalCellRect(table, static_cast<int>(ci));
    if (local.x1 <= local.x0 || local.y1 <= local.y0) continue;
    const auto row = ci / static_cast<std::size_t>(table.cols);
    const auto kind = rowKind(row);
    const double styleHeight = StyleNumber(properties, kind + ".textHeight", table.plottedHeightInches);
    const double textH = std::max(1.e-3, CadTableCellTextHeight(table, ci, styleHeight) * modelUnitsPerPlottedInch);
    const std::string alignment = CadTableCellAlignment(
        table, ci, StyleProperty(properties, kind + ".alignment", table.mergeTitleRow && row == 0 ? "Middle Center" : "Top Left"));
    const int horizontal = alignment.find("Center") != std::string::npos ? 1 : alignment.find("Right") != std::string::npos ? 2 : 0;
    const int vertical = alignment.find("Middle") != std::string::npos ? 1 : alignment.find("Bottom") != std::string::npos ? 2 : 0;
    const double marginX = static_cast<double>(StyleNumber(properties, kind + ".horizontalMargin", 0) * table.styleMarginScale * modelUnitsPerPlottedInch);
    const double marginY = static_cast<double>(StyleNumber(properties, kind + ".verticalMargin", 0) * table.styleMarginScale * modelUnitsPerPlottedInch);
    // Down the page, whichever way the rows run (issue #1700).
    const double marginDown = table.localYFlipped ? -marginY : marginY;
    dwg_point_3d p{};
    worldLocal(horizontal == 1 ? (local.x0 + local.x1) * .5 : horizontal == 2 ? local.x1 - marginX : local.x0 + marginX,
               vertical == 1 ? (local.y0 + local.y1) * .5
               : vertical == 2 ? CadTableCellTextBottom(table, local) - marginDown
                               : CadTableCellTextTop(table, local) + marginDown, &p);
    const CadFieldContext fctx = CadFieldContextFromState(st);
    std::string wire = SanitizeDwgTextSymbols(table.cells[ci]);
    if (wire.empty())
      continue;
    std::string flat;
    for (char ch : MtextRichFlattenToPlain(wire)) {
      if (ch == '\n')
        flat += "\\P";
      else if (ch != '\r')
        flat += ch;
    }
    if (Dwg_Entity_MTEXT* mt = dwg_add_MTEXT(hdr, &p, std::max<double>(local.x1 - local.x0 - 2.0 * marginX, 1.e-3), flat.c_str())) {
      mt->text_height = textH;
      mt->attachment = static_cast<BITCODE_BS>(vertical * 3 + horizontal + 1);
      if (const auto* style = CadTableFindStyle(st.drawing.tableStyles, table.styleName)) {
        const auto& name = row == 0 && table.mergeTitleRow ? style->titleTextStyleName :
            row == static_cast<std::size_t>(table.mergeTitleRow ? 1 : 0) ? style->headerTextStyleName : style->textStyleName;
        if (const auto reference = dwg_find_tablehandle(tw.dwg, name.c_str(), "STYLE"))
          mt->style = dwg_add_handleref(tw.dwg, 5, reference->absolute_ref, nullptr);
      }
      const double textAngle = rotRad + StyleNumber(properties, kind + ".textAngle", 0) * kPi / 180.0;
      const ray3d::Vec3 textDir = ray3d::Add(ray3d::Scale(tablePlane.xAxis, std::cos(textAngle)),
                                             ray3d::Scale(tablePlane.yAxis, std::sin(textAngle)));
      mt->x_axis_dir.x = textDir.x;
      mt->x_axis_dir.y = textDir.y;
      mt->x_axis_dir.z = textDir.z;
      if (tiltedTable)  // the cell text lies in the table's plane
        mt->extrusion = {tablePlane.zAxis.x, tablePlane.zAxis.y, tablePlane.zAxis.z};
      EntityAttributes textAttributes = attr ? *attr : EntityAttributes{};
      const std::string color = StyleProperty(properties, kind + ".textColor");
      if (!color.empty()) textAttributes.color = color;
      else if (tableStyle) textAttributes.color = kind == "Title" ? tableStyle->titleTextColor : kind == "Header" ? tableStyle->headerTextColor : tableStyle->dataTextColor;
      tw.Apply(mt->parent, textAttributes);
      if (fldCtx != nullptr && fldCtx->enabled && mt->parent != nullptr &&
          CadTextContainsFieldCodes(table.cells[ci])) {
        const std::string nativeWire = DwgExportPrepareAnnotationFieldText(
            fldCtx, tw.dwg, st, table.cells[ci], fctx, mt->parent, blockOwnerHandle);
        std::string nativeFlat;
        for (char ch : MtextRichFlattenToPlain(nativeWire)) {
          if (ch == '\n')
            nativeFlat += "\\P";
          else if (ch != '\r')
            nativeFlat += ch;
        }
        if (!nativeFlat.empty())
          mt->text = dwg_add_u8_input(tw.dwg, nativeFlat.c_str());
      }
    }
  }
  return true;
}

bool CanWriteNativeTable(const CadTable& table) {
  return table.nativeDwgTable && !CadTableTilted(table) && !table.localYFlipped && table.cols > 0 &&
         static_cast<std::size_t>(table.cols) * CadTableRowCount(table) <= 1'000'000;
}

static void FreeNativeTable(Dwg_Entity_TABLE* native) {
  if (native->tdata.rows != nullptr) {
    for (BITCODE_BL r = 0; r < native->tdata.num_rows; ++r) {
      auto& row = native->tdata.rows[r];
      if (row.cells == nullptr)
        continue;
      for (BITCODE_BL c = 0; c < row.num_cells; ++c) {
        if (auto* content = row.cells[c].cell_contents) {
          std::free(content->value.data_date);
          std::free(content->value.value_string);
          std::free(content);
        }
      }
      std::free(row.cells);
    }
  }
  std::free(native->tdata.rows);
  std::free(native->tdata.cols);
  std::free(native->break_rows);
  std::free(native->fdata.merged_cells);
  std::free(native);
}

static bool WriteNativeTable(const AppCommandState& st, const CadTable& table, Dwg_Object_BLOCK_HEADER* owner,
                             TableWriter& tw, const EntityAttributes* attr, double ox, double oy,
                             float modelUnitsPerPlottedInch) {
  if (owner == nullptr || !CanWriteNativeTable(table))
    return false;

  Dwg_Data* dwg = tw.dwg;
  const auto styleName = table.styleName.empty() ? "Standard" : table.styleName.c_str();
  const BITCODE_H dictionary = dwg_find_dictionary(dwg, "ACAD_TABLESTYLE");
  BITCODE_H styleRef = dictionary != nullptr ? dwg_find_dicthandle(dwg, dictionary, styleName) : nullptr;
  if (styleRef == nullptr && dictionary != nullptr)
    styleRef = dwg_find_dicthandle(dwg, dictionary, "Standard");
  BITCODE_HV styleHandle = styleRef != nullptr ? styleRef->absolute_ref : 0;
  if (styleHandle == 0) {
    const auto* style = dwg_add_TABLESTYLE(dwg, "Standard");
    if (style == nullptr)
      return false;
    styleHandle = dwg->object[style->parent->objid].handle.value;
  }
  int tableClass = -1;
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    if (std::strcmp(dwg->dwg_class[i].dxfname, "ACAD_TABLE") == 0) {
      tableClass = dwg->dwg_class[i].number;
      break;
    }
  }
  if (tableClass < 0)
    tableClass = dwg_add_class(dwg, "ACAD_TABLE", "AcDbTable", "ObjectDBX Classes", true);
  if (tableClass < 0)
    return false;

  std::unique_ptr<Dwg_Entity_TABLE, decltype(&FreeNativeTable)> native(
      static_cast<Dwg_Entity_TABLE*>(std::calloc(1, sizeof(Dwg_Entity_TABLE))), FreeNativeTable);
  std::unique_ptr<Dwg_Object_Entity, decltype(&std::free)> entity(
      static_cast<Dwg_Object_Entity*>(std::calloc(1, sizeof(Dwg_Object_Entity))), std::free);
  if (!native || !entity)
    return false;

  const int rows = CadTableRowCount(table);
  const int cols = table.cols;
  auto& data = native->tdata;
  data.num_cols = static_cast<BITCODE_BL>(cols);
  data.num_rows = static_cast<BITCODE_BL>(rows);
  data.cols = static_cast<Dwg_TableDataColumn*>(std::calloc(cols, sizeof(Dwg_TableDataColumn)));
  data.rows = static_cast<Dwg_TableRow*>(std::calloc(rows, sizeof(Dwg_TableRow)));
  native->break_rows = static_cast<Dwg_TABLE_BreakRow*>(std::calloc(1, sizeof(Dwg_TABLE_BreakRow)));
  if (data.cols == nullptr || data.rows == nullptr || native->break_rows == nullptr)
    return false;
  native->num_break_rows = 1;
  native->break_rows[0].end = static_cast<BITCODE_BL>(rows - 1);
  native->break_rows[0].parent = native.get();
  native->fdata.cellstyle.type = 4;

  const double w = std::max<double>(1.0e-3, table.width);
  const double h = std::max<double>(1.0e-3, table.height);
  for (int c = 0; c < cols; ++c) {
    auto& col = data.cols[c];
    col.parent = &data;
    col.cellstyle.type = 3;
    col.width = CadTableBandBoundary(table.columnWeights, cols, c + 1, w) -
                CadTableBandBoundary(table.columnWeights, cols, c, w);
  }
  if (table.mergeTitleRow && cols > 1) {
    native->fdata.merged_cells =
        static_cast<Dwg_FormattedTableMerged*>(std::calloc(1, sizeof(Dwg_FormattedTableMerged)));
    if (native->fdata.merged_cells == nullptr)
      return false;
    native->fdata.num_merged_cells = 1;
    native->fdata.merged_cells[0].right_col = static_cast<BITCODE_BL>(cols - 1);
    native->fdata.merged_cells[0].parent = &native->fdata;
  }
  for (int r = 0; r < rows; ++r) {
    auto& row = data.rows[r];
    row.parent = &data;
    row.cellstyle.type = 2;
    row.style_id = r == 0 && table.mergeTitleRow ? 1 : r == (table.mergeTitleRow ? 1 : 0) ? 2 : 3;
    row.height = CadTableBandBoundary(table.rowWeights, rows, r + 1, h) -
                 CadTableBandBoundary(table.rowWeights, rows, r, h);
    row.num_cells = data.num_cols;
    row.cells = static_cast<Dwg_TableCell*>(std::calloc(cols, sizeof(Dwg_TableCell)));
    if (row.cells == nullptr)
      return false;
    for (int c = 0; c < cols; ++c) {
      auto& cell = row.cells[c];
      cell.row_parent = &row;
      cell.cellstyle.type = 1;
      const std::size_t index = static_cast<std::size_t>(r) * cols + c;
      if (index < table.cellAlignments.size() && table.cellAlignments[index] > 0) {
        auto& style = cell.cellstyle;
        style.data_flags = 1;
        style.property_override_flags = style.content_format.property_override_flags = kDwgCellAlignmentOverride;
        style.content_format.cell_alignment = static_cast<BITCODE_BL>(table.cellAlignments[index]);
      }
      if (index >= table.cells.size() || table.cells[index].empty())
        continue;
      cell.cell_contents = static_cast<Dwg_TableCellContent*>(std::calloc(1, sizeof(Dwg_TableCellContent)));
      if (cell.cell_contents == nullptr)
        return false;
      cell.num_cell_contents = 1;
      auto& content = cell.cell_contents[0];
      content.parent = &cell;
      content.type = 1;  // literal cell value
      if (index < table.cellTextHeightsInches.size() && table.cellTextHeightsInches[index] > 0.0) {
        content.has_content_format_overrides = 1;
        content.content_format.property_override_flags = kDwgCellTextHeightOverride;
        content.content_format.text_height = table.cellTextHeightsInches[index] * modelUnitsPerPlottedInch;
      }
      auto& value = content.value;
      value.format_flags = 6;  // AutoCAD's text value flags
      value.data_type = 4;     // UTF-16 string
      const auto& text = table.cells[index];
      auto* utf16 = bit_utf8_to_TU(const_cast<char*>(text.c_str()), 0);
      value.value_string = dwg_add_u8_input(dwg, text.c_str());
      value.data_date = reinterpret_cast<BITCODE_TF>(utf16);
      if (utf16 == nullptr || value.value_string == nullptr)
        return false;
      std::size_t units = 0;
      while (utf16[units] != 0)
        ++units;
      value.data_size = static_cast<BITCODE_BL>((units + 1) * sizeof(*utf16));
    }
  }

  // The native TABLE references a block containing its display geometry. AutoCAD can regenerate it
  // from the editable cells. Use a named record so AutoCAD accepts it during AUDIT.
  unsigned cacheId = dwg->num_objects;
  std::string cacheName;
  do {
    cacheName = "GoSurvey_Table_Geometry_" + std::to_string(cacheId++);
  } while (dwg_find_tablehandle(dwg, cacheName.c_str(), "BLOCK") != nullptr);
  auto* cache = dwg_add_BLOCK_HEADER(dwg, cacheName.c_str());
  if (cache == nullptr || dwg_add_BLOCK(cache, cacheName.c_str()) == nullptr)
    return false;
  CadTable cacheTable = table;
  cacheTable.insX = cacheTable.insY = cacheTable.insZ = cacheTable.rotationRad = 0.0;
  const BITCODE_HV cacheHandle = BlockHeaderObjectHandle(cache);
  if (!WriteCadTable(st, cacheTable, cache, tw, nullptr, nullptr, cacheHandle, 0.0, 0.0, modelUnitsPerPlottedInch) ||
      dwg_add_ENDBLK(cache) == nullptr)
    return false;

  const auto objectIndex = dwg->num_objects;
  const int added = dwg_add_object(dwg);
  if (added > 0)
    return false;
  if (added < 0)
    dwg_resolve_objectrefs_silent(dwg);
  auto* object = &dwg->object[objectIndex];
  ++dwg->num_entities;
  object->supertype = DWG_SUPERTYPE_ENTITY;
  object->fixedtype = DWG_TYPE_TABLE;
  object->type = static_cast<BITCODE_BS>(tableClass);
  object->dxfname = (dwg->opts & DWG_OPTS_IN) ? _strdup("ACAD_TABLE") : const_cast<char*>("ACAD_TABLE");
  object->name = (dwg->opts & DWG_OPTS_INJSON) ? _strdup("TABLE") : const_cast<char*>("TABLE");
  auto* ent = object->tio.entity = entity.release();
  ent->dwg = dwg;
  ent->objid = objectIndex;
  native->parent = ent;
  ent->tio.TABLE = native.release();
  dwg_add_entity_defaults(dwg, ent);
  ent->ownerhandle = dwg_add_handleref(dwg, 4, BlockHeaderObjectHandle(owner), object);
  dwg_set_next_objhandle(object);
  dwg_insert_entity(owner, object);

  auto* written = ent->tio.TABLE;
  written->block_header = dwg_add_handleref(dwg, 5, cacheHandle, object);
  written->tablestyle = dwg_add_handleref(dwg, 5, styleHandle, object);
  written->ins_pt = {table.insX + ox, table.insY + oy, table.insZ};
  written->scale_flag = 3;
  written->rotation = table.rotationRad;
  written->extrusion = {0.0, 0.0, 1.0};
  written->hor_dir = {std::cos(table.rotationRad), std::sin(table.rotationRad), 0.0};
  written->unknown_bs = 6;  // Native AutoCAD tables with a display block.
  if (attr != nullptr)
    tw.Apply(ent, *attr);
  return true;
}

size_t CountSkippedTables(const AppCommandState& st) {
  size_t n = 0;
  for (const CadTable& t : st.drawing.cadTables) {
    if (t.cols <= 0)
      ++n;
  }
  return n;
}

}  // namespace dwg_table_export

// Issue #621: POINTCLOUDEX is unavailable — write a scan-file link in XDATA plus a 3D extent box.
namespace dwg_pointcloud_export {

bool CloudBounds(const CadPointCloud& pc, double* mnX, double* mnY, double* mnZ, double* mxX, double* mxY,
                 double* mxZ) {
  if (pc.pointsXyz.size() < 6)
    return false;
  *mnX = *mxX = pc.pointsXyz[0];
  *mnY = *mxY = pc.pointsXyz[1];
  *mnZ = *mxZ = pc.pointsXyz[2];
  for (size_t i = 3; i + 2 < pc.pointsXyz.size(); i += 3) {
    *mnX = std::min(*mnX, pc.pointsXyz[i]);
    *mxX = std::max(*mxX, pc.pointsXyz[i]);
    *mnY = std::min(*mnY, pc.pointsXyz[i + 1]);
    *mxY = std::max(*mxY, pc.pointsXyz[i + 1]);
    *mnZ = std::min(*mnZ, pc.pointsXyz[i + 2]);
    *mxZ = std::max(*mxZ, pc.pointsXyz[i + 2]);
  }
  return *mxX > *mnX && *mxY > *mnY && *mxZ >= *mnZ;
}

bool WritePointCloudMarker(const AppCommandState& st, const CadPointCloud& pc, Dwg_Object_BLOCK_HEADER* hdr,
                           TableWriter& tw, const EntityAttributes* attr) {
  if (hdr == nullptr || pc.sourcePath.empty())
    return false;
  double mnX = 0, mnY = 0, mnZ = 0, mxX = 0, mxY = 0, mxZ = 0;
  if (!CloudBounds(pc, &mnX, &mnY, &mnZ, &mxX, &mxY, &mxZ))
    return false;
  const double ox = st.drawing.worldDocumentOriginX;
  const double oy = st.drawing.worldDocumentOriginY;
  const dwg_point_3d corners[8] = {
      {mnX + ox, mnY + oy, mnZ}, {mxX + ox, mnY + oy, mnZ}, {mxX + ox, mxY + oy, mnZ},
      {mnX + ox, mxY + oy, mnZ}, {mnX + ox, mnY + oy, mxZ}, {mxX + ox, mnY + oy, mxZ},
      {mxX + ox, mxY + oy, mxZ}, {mnX + ox, mxY + oy, mxZ},
  };
  static constexpr int kEdges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                                      {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  Dwg_Object_Entity* tagEnt = nullptr;
  for (int ei = 0; ei < 12; ++ei) {
    if (Dwg_Entity_LINE* e = dwg_add_LINE(hdr, &corners[kEdges[ei][0]], &corners[kEdges[ei][1]])) {
      if (attr != nullptr)
        tw.Apply(e->parent, *attr);
      if (tagEnt == nullptr)
        tagEnt = e->parent;
    }
  }
  if (tagEnt != nullptr)
    AppendGosurveyStringEed(tw.dwg, tagEnt, {"POINTCLOUD", pc.sourcePath});
  return tagEnt != nullptr;
}

size_t CountSkippedPointClouds(const AppCommandState& st) {
  size_t n = 0;
  for (const std::shared_ptr<const CadPointCloud>& pc : st.drawing.cadPointClouds) {
    if (pc == nullptr || pc->sourcePath.empty() || pc->pointsXyz.size() < 6)
      ++n;
  }
  return n;
}

}  // namespace dwg_pointcloud_export

// Issue #612 / D-2026-10-01-d — write B-rep solids and pipe runs as ACIS 3DSOLID (ADR-045 (i) amended).
namespace dwg_solid_export {

void WorldPoint(const AppCommandState& st, const ray3d::Vec3& local, dwg_point_3d* out) {
  out->x = local.x + st.drawing.worldDocumentOriginX;
  out->y = local.y + st.drawing.worldDocumentOriginY;
  out->z = local.z;
}

dwg_point_3d NormalFromUcs(const ucs::Ucs& fr) {
  return dwg_point_3d{fr.zAxis.x, fr.zAxis.y, fr.zAxis.z};
}

ray3d::Vec3 RecipePrimitiveCenterLocal(const brep::Recipe& rc) {
  if (rc.kind == brep::PrimitiveKind::Sphere || rc.kind == brep::PrimitiveKind::Torus)
    return rc.frame.origin;
  return ray3d::Add(rc.frame.origin, ray3d::Scale(rc.frame.zAxis, rc.height * 0.5));
}

bool ParamsFinitePositive(const brep::Recipe& rc) {
  if (!std::isfinite(rc.length) || !std::isfinite(rc.width) || !std::isfinite(rc.height) ||
      !std::isfinite(rc.radius) || !std::isfinite(rc.radius2))
    return false;
  switch (rc.kind) {
  case brep::PrimitiveKind::Box:
  case brep::PrimitiveKind::Wedge:
    return rc.length > 0.0 && rc.width > 0.0 && rc.height > 0.0;
  case brep::PrimitiveKind::Pyramid:
    return rc.height > 0.0 && rc.radius > 0.0 && rc.sides >= 3;
  case brep::PrimitiveKind::Cylinder:
    return rc.radius > 0.0 && rc.height > 0.0;
  case brep::PrimitiveKind::Cone:
    return rc.radius >= 0.0 && rc.radius2 >= 0.0 && rc.height > 0.0;
  case brep::PrimitiveKind::Sphere:
    return rc.radius > 0.0;
  case brep::PrimitiveKind::Torus:
    return rc.radius > 0.0 && rc.radius2 > 0.0;
  default:
    return false;
  }
}

bool CanWriteSolid(const brep::Solid& solid) {
  const brep::Recipe& rc = solid.recipe;
  if (rc.kind != brep::PrimitiveKind::None && rc.kind != brep::PrimitiveKind::Polysolid) {
    if (ParamsFinitePositive(rc))
      return true;
  }
  const acissat::ExportResult er = acissat::ExportSatSolid(solid, "3DSOLID");
  return er.ok;
}

Dwg_Entity__3DSOLID* WriteRecipeSolid(Dwg_Object_BLOCK_HEADER* hdr, const AppCommandState& st,
                                      const brep::Recipe& rc) {
  if (!ParamsFinitePositive(rc))
    return nullptr;
  dwg_point_3d origin{};
  WorldPoint(st, RecipePrimitiveCenterLocal(rc), &origin);
  dwg_point_3d normal = NormalFromUcs(rc.frame);
  switch (rc.kind) {
  case brep::PrimitiveKind::Box:
    return dwg_add_BOX(hdr, &origin, &normal, rc.length, rc.width, rc.height);
  case brep::PrimitiveKind::Wedge:
    return dwg_add_WEDGE(hdr, &origin, &normal, rc.length, rc.width, rc.height);
  case brep::PrimitiveKind::Pyramid:
    return dwg_add_PYRAMID(hdr, &origin, &normal, rc.height, rc.sides, rc.radius, rc.radius2);
  case brep::PrimitiveKind::Cylinder:
    return dwg_add_CYLINDER(hdr, &origin, &normal, rc.height, rc.radius, rc.radius, rc.radius);
  case brep::PrimitiveKind::Cone:
    return dwg_add_CONE(hdr, &origin, &normal, rc.height, rc.radius, rc.radius2, rc.radius);
  case brep::PrimitiveKind::Sphere:
    return dwg_add_SPHERE(hdr, &origin, &normal, rc.radius);
  case brep::PrimitiveKind::Torus:
    return dwg_add_TORUS(hdr, &origin, &normal, rc.radius, rc.radius2);
  default:
    return nullptr;
  }
}

bool WriteSolidEntity(const AppCommandState& st, const brep::Solid& solid, Dwg_Object_BLOCK_HEADER* hdr,
                      TableWriter* tw, const EntityAttributes* attr, Dwg_Data* dwg,
                      DwgExportMaterialContext* matCtx) {
  if (hdr == nullptr)
    return false;
  Dwg_Entity__3DSOLID* ent = WriteRecipeSolid(hdr, st, solid.recipe);
  if (ent == nullptr) {
    double mmPerUnit = 304.8;
    switch (st.drawing.drawingInsUnits) {
    case 1: mmPerUnit = 25.4; break;
    case 4: mmPerUnit = 1.0; break;
    case 5: mmPerUnit = 10.0; break;
    case 6: mmPerUnit = 1000.0; break;
    case 2: mmPerUnit = 304.8; break;
    default: break;
    }
    const acissat::ExportResult er = acissat::ExportSatSolid(solid, "3DSOLID", mmPerUnit);
    if (!er.ok)
      return false;
    ent = dwg_add_3DSOLID(hdr, er.sat.c_str());
  }
  if (ent == nullptr || ent->parent == nullptr)
    return false;
  if (tw != nullptr && attr != nullptr)
    tw->Apply(ent->parent, *attr);
  // REQ-372: entity-level MATERIAL on 3DSOLID currently corrupts LibreDWG R2018 encode; mesh
  // hosts (POLYLINE_PFACE) are wired below. Solid subentity materials (DXF 331) are a follow-up.
  (void)dwg;
  (void)matCtx;
  return true;
}

size_t CountSkippedSolids(const AppCommandState& st) {
  size_t n = 0;
  for (const CadSolidPtr& sp : st.drawing.cadSolids) {
    if (sp != nullptr && !CanWriteSolid(*sp))
      ++n;
  }
  return n;
}

bool WriteStraightPipeRunAsCylinder(const AppCommandState& st, const CadPipeRun& run,
                                    Dwg_Object_BLOCK_HEADER* hdr, TableWriter* tw,
                                    const EntityAttributes* attr, Dwg_Data* dwg,
                                    DwgExportMaterialContext* matCtx) {
  if (run.vertsXyz.size() != 6)
    return false;
  double odFeet = 0.0;
  if (!CadPipeNominalOdFeet(run.nominalSize, &odFeet))
    return false;
  const double r = odFeet * 0.5;
  if (!(r > 0.0))
    return false;
  ray3d::Vec3 a{run.vertsXyz[0], run.vertsXyz[1], run.vertsXyz[2]};
  ray3d::Vec3 b{run.vertsXyz[3], run.vertsXyz[4], run.vertsXyz[5]};
  ray3d::Vec3 d = ray3d::Sub(b, a);
  const double h = ray3d::Length(d);
  if (!(h > 1e-9))
    return false;
  const ray3d::Vec3 z = ray3d::Scale(d, 1.0 / h);
  ray3d::Vec3 mid = ray3d::Scale(ray3d::Add(a, b), 0.5);
  dwg_point_3d origin{};
  WorldPoint(st, mid, &origin);
  dwg_point_3d normal{z.x, z.y, z.z};
  Dwg_Entity__3DSOLID* ent = dwg_add_CYLINDER(hdr, &origin, &normal, h, r, r, r);
  if (ent == nullptr || ent->parent == nullptr)
    return false;
  if (tw != nullptr && attr != nullptr)
    tw->Apply(ent->parent, *attr);
  (void)dwg;
  (void)matCtx;
  return true;
}

bool WritePipeRunEntity(const AppCommandState& st, const CadPipeRun& run, Dwg_Object_BLOCK_HEADER* hdr,
                        TableWriter* tw, const EntityAttributes* attr, Dwg_Data* dwg,
                        DwgExportMaterialContext* matCtx) {
  std::vector<CadSolidPtr> built;
  if (CadBuildPipeRunSolids(run, &built)) {
    for (const CadSolidPtr& sp : built) {
      if (sp != nullptr && WriteSolidEntity(st, *sp, hdr, tw, attr, dwg, matCtx))
        return true;
    }
  }
  return WriteStraightPipeRunAsCylinder(st, run, hdr, tw, attr, dwg, matCtx);
}

size_t CountSkippedPipeRuns(const AppCommandState& st) {
  size_t n = 0;
  for (size_t ri = 0; ri < st.drawing.cadPipeRuns.size(); ++ri) {
    const CadPipeRun& run = st.drawing.cadPipeRuns[ri];
    bool canExport = false;
    std::vector<CadSolidPtr> built;
    if (CadBuildPipeRunSolids(run, &built)) {
      for (const CadSolidPtr& sp : built) {
        if (sp != nullptr && CanWriteSolid(*sp)) {
          canExport = true;
          break;
        }
      }
    }
    if (!canExport && run.vertsXyz.size() == 6) {
      double odFeet = 0.0;
      if (CadPipeNominalOdFeet(run.nominalSize, &odFeet) && odFeet > 0.0)
        canExport = true;
    }
    if (!canExport)
      ++n;
  }
  return n;
}

}  // namespace dwg_solid_export
