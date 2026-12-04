static void AppendLocalPathPoint(CadMultileader& m, const AppCommandState& st, double wx, double wy,
                                 double z) {
  m.pathXyz.push_back(static_cast<float>(wx - st.drawing.worldDocumentOriginX));
  m.pathXyz.push_back(static_cast<float>(wy - st.drawing.worldDocumentOriginY));
  m.pathXyz.push_back(static_cast<float>(z));
}

[[nodiscard]] bool ImportEedMarksAnnotative(const Dwg_Data* dwg, const Dwg_Object_Entity* ent);

// The label's MTEXT frame: its insertion is the attachment point, its box the frame turned by its
// angle (the MTEXT convention every transform reads, CadMtextPlaceFrame), not a plan box around it.
static void SetMultileaderLabelBounds(CadMultileader& m) {
  CadMtextPlaceFrame(m.label, m.labelWidthWorld, m.labelHeightWorld);
}

[[maybe_unused]] static void SetMultileaderLabelPlanBox(CadMultileader& m) {
  const CadAnnotation& label = m.label;
  const double width = m.labelWidthWorld;
  const double height = m.labelHeightWorld;
  const int attachment = std::clamp(label.mtextAttach, 1, 9) - 1;
  const int column = attachment % 3;
  const int row = attachment / 3;
  const double left = column == 0 ? 0.0 : column == 1 ? -width * 0.5 : -width;
  const double right = left + width;
  const double bottom = row == 0 ? -height : row == 1 ? -height * 0.5 : 0.0;
  const double top = bottom + height;
  const double c = std::cos(label.rotationRad);
  const double s = std::sin(label.rotationRad);
  const double xs[] = {left, right, right, left};
  const double ys[] = {bottom, bottom, top, top};
  double minX = std::numeric_limits<double>::infinity();
  double minY = std::numeric_limits<double>::infinity();
  double maxX = -std::numeric_limits<double>::infinity();
  double maxY = -std::numeric_limits<double>::infinity();
  for (int i = 0; i < 4; ++i) {
    const double x = label.insX + c * xs[i] - s * ys[i];
    const double y = label.insY + s * xs[i] + c * ys[i];
    minX = std::min(minX, x);
    minY = std::min(minY, y);
    maxX = std::max(maxX, x);
    maxY = std::max(maxY, y);
  }
  m.label.boxMinX = static_cast<float>(minX);
  m.label.boxMinY = static_cast<float>(minY);
  m.label.boxMaxX = static_cast<float>(maxX);
  m.label.boxMaxY = static_cast<float>(maxY);
}

static std::string ImportTextStyleFontFamily(Dwg_Data* dwg, BITCODE_H styleRef) {
  if (dwg == nullptr || styleRef == nullptr || styleRef->absolute_ref == 0)
    return {};
  Dwg_Object* styleObj = dwg_resolve_handle_silent(dwg, styleRef->absolute_ref);
  if (styleObj == nullptr || styleObj->fixedtype != DWG_TYPE_STYLE || styleObj->tio.object == nullptr ||
      styleObj->tio.object->tio.STYLE == nullptr)
    return {};
  return FromT(dwg, styleObj->tio.object->tio.STYLE->font_file);
}

static double LeaderArrowSizeWorld(Dwg_Data* dwg, const Dwg_Entity_LEADER* leader,
                                   const LegacyLeaderScaleContext& scaleContext) {
  if (dwg == nullptr || leader == nullptr)
    return 0.18;
  const Dwg_Object_DIMSTYLE* dimStyle = nullptr;
  if (leader->dimstyle != nullptr && leader->dimstyle->absolute_ref != 0) {
    Dwg_Object* styleObject = dwg_resolve_handle_silent(dwg, leader->dimstyle->absolute_ref);
    if (styleObject != nullptr && styleObject->fixedtype == DWG_TYPE_DIMSTYLE &&
        styleObject->tio.object != nullptr && styleObject->tio.object->tio.DIMSTYLE != nullptr)
      dimStyle = styleObject->tio.object->tio.DIMSTYLE;
  }
  const double dimScale = libredwgcad_detail::LegacyLeaderEffectiveDimScale(
      dimStyle != nullptr ? dimStyle->DIMSCALE : 0.0, dwg->header_vars.DIMSCALE,
      scaleContext.paperUnits, scaleContext.drawingUnits);
  auto scaleArrow = [dimScale, &scaleContext](double arrow) {
    if (!(dimScale > 0.0))
      return arrow;
    const double factor = libredwgcad_detail::LegacyLeaderScaleFactor(
        dimScale, scaleContext.paperUnits, scaleContext.drawingUnits);
    return arrow * factor;
  };
  if (leader->dimasz > 1e-9)
    return scaleArrow(leader->dimasz);
  if (dimStyle != nullptr && dimStyle->DIMASZ > 1e-9)
    return scaleArrow(dimStyle->DIMASZ);
  return scaleArrow(dwg->header_vars.DIMASZ > 1e-9 ? dwg->header_vars.DIMASZ : 0.18);
}

struct SavedModelViewport {
  double centerX = 0.0;
  double centerY = 0.0;
  double height = 0.0;
  double twistRadians = 0.0;
  double targetX = 0.0;
  double targetY = 0.0;
  double targetZ = 0.0;
  double directionX = 0.0;
  double directionY = 0.0;
  double directionZ = 1.0;
};

static bool ReadSavedModelViewport(Dwg_Data* dwg, SavedModelViewport* out) {
  if (dwg == nullptr || out == nullptr)
    return false;
  const BITCODE_H ref = dwg_find_tablehandle(dwg, "*Active", "VPORT");
  if (ref == nullptr || ref->absolute_ref == 0)
    return false;
  Dwg_Object* obj = dwg_resolve_handle_silent(dwg, ref->absolute_ref);
  if (obj == nullptr || obj->fixedtype != DWG_TYPE_VPORT || obj->tio.object == nullptr ||
      obj->tio.object->tio.VPORT == nullptr)
    return false;
  const Dwg_Object_VPORT& viewport = *obj->tio.object->tio.VPORT;
  if (!(viewport.VIEWSIZE > 0.0) || !std::isfinite(viewport.VIEWSIZE) ||
      !std::isfinite(viewport.VIEWCTR.x) || !std::isfinite(viewport.VIEWCTR.y) ||
      !std::isfinite(viewport.VIEWTWIST) || !std::isfinite(viewport.view_target.x) ||
      !std::isfinite(viewport.view_target.y) || !std::isfinite(viewport.view_target.z) ||
      !std::isfinite(viewport.VIEWDIR.x) || !std::isfinite(viewport.VIEWDIR.y) ||
      !std::isfinite(viewport.VIEWDIR.z))
    return false;
  out->centerX = viewport.VIEWCTR.x;
  out->centerY = viewport.VIEWCTR.y;
  out->height = viewport.VIEWSIZE;
  out->twistRadians = viewport.VIEWTWIST;
  out->targetX = viewport.view_target.x;
  out->targetY = viewport.view_target.y;
  out->targetZ = viewport.view_target.z;
  out->directionX = viewport.VIEWDIR.x;
  out->directionY = viewport.VIEWDIR.y;
  out->directionZ = viewport.VIEWDIR.z;
  return true;
}

static bool ApplySavedModelViewport(AppCommandState& st, const SavedModelViewport& saved) {
  const double directionLength = std::sqrt(saved.directionX * saved.directionX +
                                           saved.directionY * saved.directionY +
                                           saved.directionZ * saved.directionZ);
  if (!(directionLength > 1e-12) || !std::isfinite(directionLength))
    return false;
  const double nx = saved.directionX / directionLength;
  const double ny = saved.directionY / directionLength;
  const double nz = saved.directionZ / directionLength;
  const double elevation = std::asin(std::clamp(nz, -1.0, 1.0));
  const double horizontal = std::hypot(nx, ny);
  const double azimuth = horizontal > 1e-12 ? std::atan2(-nx, -ny) : 0.0;
  const double degrees = 180.0 / kPi;
  Camera camera = Camera::Plan(saved.targetX, saved.targetY,
                               static_cast<float>(saved.height * 0.5));
  camera.targetZ = saved.targetZ;
  camera.azimuthDeg = static_cast<float>(azimuth * degrees);
  camera.elevationDeg = static_cast<float>(elevation * degrees);
  // AutoCAD's VIEWTWIST rotates the view coordinate system; the camera roll rotates the
  // camera basis. Their signs are opposite (the VPORT *Active MESSER record is 270 degrees).
  camera.rollDeg = static_cast<float>(std::remainder(-saved.twistRadians * degrees, 360.0));
  const ray3d::Vec3 right = camera.RightWorld();
  const ray3d::Vec3 up = camera.UpWorld();
  st.viewportPanX = saved.targetX + right.x * saved.centerX + up.x * saved.centerY -
                    st.drawing.worldDocumentOriginX;
  st.viewportPanY = saved.targetY + right.y * saved.centerX + up.y * saved.centerY -
                    st.drawing.worldDocumentOriginY;
  st.viewportPanZ = saved.targetZ + right.z * saved.centerX + up.z * saved.centerY;
  st.viewportZoom = static_cast<float>(100.0 / saved.height);
  st.viewportAzimuthDeg = camera.azimuthDeg;
  st.viewportElevationDeg = camera.elevationDeg;
  st.viewportRollDeg = camera.rollDeg;
  return std::isfinite(st.viewportPanX) && std::isfinite(st.viewportPanY) &&
         std::isfinite(st.viewportPanZ) && std::isfinite(st.viewportZoom) && st.viewportZoom > 0.0f;
}

static bool ImportLeaderEntity(AppCommandState& st, Dwg_Data* dwg, const Dwg_Entity_LEADER* ld, const Xf2& xf,
                               const EntityAttributes& at, const LegacyLeaderScaleContext& scaleContext) {
  if (ld == nullptr || ld->num_points < 2 || ld->points == nullptr)
    return false;
  Dwg_Object* ann = nullptr;
  if (ld->associated_annotation != nullptr) {
    ann = ld->associated_annotation->obj;
    if (ann == nullptr)
      ann = dwg_resolve_handle_silent(dwg, ld->associated_annotation->absolute_ref);
  }
  const Dwg_Entity_MTEXT* mt =
      (ann != nullptr && ann->fixedtype == DWG_TYPE_MTEXT && ann->tio.entity != nullptr)
          ? ann->tio.entity->tio.MTEXT
          : nullptr;
  if (mt != nullptr) {
    CadMultileader m{};
    for (BITCODE_BL i = 0; i < ld->num_points; ++i) {
      double wx = 0.0, wy = 0.0;
      xf.apply(ld->points[i].x, ld->points[i].y, &wx, &wy);
      AppendLocalPathPoint(m, st, wx, wy, ld->points[i].z);
    }
    double x = 0.0, y = 0.0;
    xf.apply(mt->ins_pt.x, mt->ins_pt.y, &x, &y);
    CadAnnotation& an = m.label;
    an.kind = CadAnnotation::Kind::Mtext;
    an.mtextAttach = mt->attachment >= 1 && mt->attachment <= 9 ? mt->attachment : 1;
    an.insX = static_cast<float>(x - st.drawing.worldDocumentOriginX);
    an.insY = static_cast<float>(y - st.drawing.worldDocumentOriginY);
    an.insZ = static_cast<float>(mt->ins_pt.z);
    an.plottedHeightInches =
        static_cast<float>(static_cast<double>(mt->text_height) /
                           std::max(1e-9, static_cast<double>(st.drawing.modelUnitsPerPlottedInch)));
    an.text = FromT(dwg, mt->text);
    an.fontFamily = ImportTextStyleFontFamily(dwg, mt->style);
    const double leaderDx = ld->points[1].x - ld->points[0].x;
    const double leaderDy = ld->points[1].y - ld->points[0].y;
    m.arrowSizeWorld = static_cast<float>(
        LeaderArrowSizeWorld(dwg, ld, scaleContext) * xf.scaleAlong(leaderDx, leaderDy));
    // The path is stored from arrow tip to the text-side landing. AutoCAD draws the hookline
    // outward from that landing, so its outer endpoint must precede the original landing in this
    // path order. See Autodesk's LEADER DXF groups 74/75/211 and DIMASZ behavior.
    if (ld->hookline_on != 0 && m.arrowSizeWorld > 0.0f && m.pathXyz.size() >= 3) {
      double originX = 0.0, originY = 0.0, directionX = 0.0, directionY = 0.0;
      xf.apply(0.0, 0.0, &originX, &originY);
      xf.apply(ld->x_direction.x, ld->x_direction.y, &directionX, &directionY);
      directionX -= originX;
      directionY -= originY;
      const double directionLength = std::hypot(directionX, directionY);
      if (directionLength > 1e-9) {
        const int attachmentColumn = (m.label.mtextAttach - 1) % 3;
        const double outsideTextDirection = attachmentColumn == 0 ? -1.0 : 1.0;
        const double direction = outsideTextDirection * (ld->hookline_dir != 0 ? 1.0 : -1.0);
        const size_t last = m.pathXyz.size() - 3;
        m.pathXyz.insert(
            m.pathXyz.begin() + static_cast<std::vector<float>::difference_type>(last),
            {static_cast<float>(m.pathXyz[last] +
                                direction * directionX / directionLength * m.arrowSizeWorld),
             static_cast<float>(m.pathXyz[last + 1] +
                                direction * directionY / directionLength * m.arrowSizeWorld),
             m.pathXyz[last + 2]});
      }
    }
    const double width = std::max({static_cast<double>(mt->rect_width), static_cast<double>(mt->extents_width),
                                   static_cast<double>(mt->text_height) * 4.0});
    // AutoCAD's MTEXT entity extents are a cache and can include the rotated viewport/context
    // bounds (MESSER LRP 31 reports 6.917 world units for a one-line, 1-unit-high label). The
    // glyph size is the entity text height; using extents here turns that label into one character
    // per line when Qt lays it out at the DWG width.
    const double height = static_cast<double>(mt->text_height);
    const double widthScale = std::hypot(xf.sx * mt->x_axis_dir.x, xf.sy * mt->x_axis_dir.y);
    const double heightScale = std::hypot(xf.sx * -mt->x_axis_dir.y, xf.sy * mt->x_axis_dir.x);
    m.labelWidthWorld = static_cast<float>(width * widthScale);
    m.labelHeightWorld = static_cast<float>(height * heightScale);
    double dirX0 = 0.0, dirY0 = 0.0, dirX1 = 0.0, dirY1 = 0.0;
    xf.apply(0.0, 0.0, &dirX0, &dirY0);
    xf.apply(mt->x_axis_dir.x, mt->x_axis_dir.y, &dirX1, &dirY1);
    an.rotationRad = static_cast<float>(std::atan2(dirY1 - dirY0, dirX1 - dirX0));
    m.annotative = ImportEedMarksAnnotative(dwg, ann->tio.entity) ||
                   (dwg->header.version >= R_2018 && mt->is_not_annotative == 0);
    ImportAnnotativeVisibilityFromEntityEed(ld->parent, &m.annotativeVisibleScaleNames);
    ImportAnnotativeVisibilityFromEntityEed(ann->tio.entity, &m.annotativeVisibleScaleNames);
    DwgImportAnnotativeScaleNames(dwg, ld->parent, &m.annotativeVisibleScaleNames);
    DwgImportAnnotativeScaleNames(dwg, ann->tio.entity, &m.annotativeVisibleScaleNames);
    SetMultileaderLabelBounds(m);
    st.drawing.cadMultileaders.push_back(std::move(m));
    st.drawing.cadMultileaderAttrs.push_back(at);
    return true;
  }
  std::vector<double> xyz;
  xyz.reserve(static_cast<size_t>(ld->num_points) * 3);
  for (BITCODE_BL i = 0; i < ld->num_points; ++i) {
    double wx = 0.0, wy = 0.0;
    xf.apply(ld->points[i].x, ld->points[i].y, &wx, &wy);
    xyz.push_back(wx);
    xyz.push_back(wy);
    xyz.push_back(ld->points[i].z);
  }
  LocalPolyline(st, xyz, false, at);
  return true;
}

[[nodiscard]] bool ImportEedMarksAnnotative(const Dwg_Data* dwg, const Dwg_Object_Entity* ent);

static std::string MleaderStyleNameFromObject(Dwg_Data* dwg, const Dwg_Object* styleObject) {
  if (dwg == nullptr || styleObject == nullptr || styleObject->fixedtype != DWG_TYPE_MLEADERSTYLE)
    return "Standard";
  BITCODE_H dictRef = dwg_find_dictionary(dwg, "ACAD_MLEADERSTYLE");
  Dwg_Object* dictObject = dictRef != nullptr ? dwg_resolve_handle_silent(dwg, dictRef->absolute_ref) : nullptr;
  if (dictObject == nullptr || dictObject->fixedtype != DWG_TYPE_DICTIONARY || dictObject->tio.object == nullptr ||
      dictObject->tio.object->tio.DICTIONARY == nullptr)
    return "Standard";
  const Dwg_Object_DICTIONARY* dict = dictObject->tio.object->tio.DICTIONARY;
  for (BITCODE_BL i = 0; i < dict->numitems; ++i) {
    if (dict->itemhandles != nullptr && dict->itemhandles[i] != nullptr &&
        dict->itemhandles[i]->absolute_ref == styleObject->handle.value && dict->texts != nullptr) {
      const std::string name = FromT(dwg, dict->texts[i]);
      return name.empty() ? "Standard" : name;
    }
  }
  return "Standard";
}

static std::string MleaderStyleNameFromRecord(Dwg_Data* dwg, const Dwg_Object* styleObject,
                                            const Dwg_Object_MLEADERSTYLE* record) {
  const std::string fromDict = MleaderStyleNameFromObject(dwg, styleObject);
  if (!fromDict.empty() && fromDict != "Standard")
    return fromDict;
  if (record != nullptr) {
    const std::string description = FromT(dwg, record->description);
    if (!description.empty())
      return description;
  }
  return fromDict;
}

static std::string ActiveMleaderStyleName(Dwg_Data* dwg,
                                          const std::map<std::uint64_t, std::string>& namesByHandle) {
  if (dwg == nullptr)
    return {};
  BITCODE_H dictRef = dwg_find_dictionary(dwg, "ACAD_MLEADERSTYLE");
  Dwg_Object* dictObject = dictRef != nullptr ? dwg_resolve_handle_silent(dwg, dictRef->absolute_ref) : nullptr;
  if (dictObject == nullptr || dictObject->tio.object == nullptr ||
      dictObject->fixedtype != DWG_TYPE_DICTIONARYWDFLT || dictObject->tio.object->tio.DICTIONARYWDFLT == nullptr)
    return {};
  const BITCODE_H defaultRef = dictObject->tio.object->tio.DICTIONARYWDFLT->defaultid;
  if (defaultRef == nullptr)
    return {};
  const std::uint64_t activeRef = defaultRef->absolute_ref;
  if (const auto it = namesByHandle.find(activeRef); it != namesByHandle.end())
    return it->second;
  Dwg_Object* styleObject = dwg_resolve_handle_silent(dwg, activeRef);
  if (styleObject == nullptr || styleObject->fixedtype != DWG_TYPE_MLEADERSTYLE || styleObject->tio.object == nullptr ||
      styleObject->tio.object->tio.MLEADERSTYLE == nullptr)
    return {};
  return MleaderStyleNameFromRecord(dwg, styleObject, styleObject->tio.object->tio.MLEADERSTYLE);
}

static bool ImportMultileaderEntity(AppCommandState& st, Dwg_Data* dwg, const Dwg_Entity_MULTILEADER* ml,
                                    const Xf2& xf, const EntityAttributes& at,
                                    const Dwg_Object_Entity* ownerEnt, bool topLevelModel) {
  if (ml == nullptr || dwg == nullptr)
    return false;
  if (ml->ctx.has_content_blk && !ml->ctx.has_content_txt)
    return false;
  if (!ml->ctx.has_content_txt)
    return false;
  if (ml->ctx.num_leaders < 1 || ml->ctx.leaders == nullptr)
    return false;
  const Dwg_LEADER_Node& node = ml->ctx.leaders[0];
  if (node.num_lines < 1 || node.lines == nullptr || node.lines[0].num_points < 1 ||
      (node.lines[0].num_points < 2 && !node.has_lastleaderlinepoint) ||
      node.lines[0].points == nullptr)
    return false;

  auto importLeaderNodePath = [&](const Dwg_LEADER_Node& lnode, std::vector<float>* out) {
    if (lnode.num_lines < 1 || lnode.lines == nullptr || lnode.lines[0].num_points < 1 ||
        (lnode.lines[0].num_points < 2 && !lnode.has_lastleaderlinepoint) ||
        lnode.lines[0].points == nullptr)
      return;
    const Dwg_LEADER_Line& seg = lnode.lines[0];
    for (BITCODE_BL pi = 0; pi < seg.num_points; ++pi) {
      double wx = 0.0, wy = 0.0;
      xf.apply(seg.points[pi].x, seg.points[pi].y, &wx, &wy);
      out->push_back(static_cast<float>(wx - st.drawing.worldDocumentOriginX));
      out->push_back(static_cast<float>(wy - st.drawing.worldDocumentOriginY));
      out->push_back(static_cast<float>(seg.points[pi].z));
    }
    if (lnode.has_lastleaderlinepoint != 0) {
      double wx = 0.0, wy = 0.0;
      xf.apply(lnode.lastleaderlinepoint.x, lnode.lastleaderlinepoint.y, &wx, &wy);
      out->push_back(static_cast<float>(wx - st.drawing.worldDocumentOriginX));
      out->push_back(static_cast<float>(wy - st.drawing.worldDocumentOriginY));
      out->push_back(static_cast<float>(lnode.lastleaderlinepoint.z));
    }
  };

  CadMultileader m{};
  if (ml->mleaderstyle != nullptr) {
    Dwg_Object* styleObject = dwg_resolve_handle_silent(dwg, ml->mleaderstyle->absolute_ref);
    if (styleObject != nullptr && styleObject->fixedtype == DWG_TYPE_MLEADERSTYLE)
      m.styleName = MleaderStyleNameFromObject(dwg, styleObject);
  }
  importLeaderNodePath(node, &m.pathXyz);
  if (m.pathXyz.size() < 6)
    return false;
  for (BITCODE_BL li = 1; li < ml->ctx.num_leaders; ++li) {
    std::vector<float> branch;
    importLeaderNodePath(ml->ctx.leaders[li], &branch);
    if (branch.size() >= 6)
      m.extraLeaderPaths.push_back(std::move(branch));
  }

  const Dwg_MLEADER_Content_MText& txt = ml->ctx.content.txt;
  double lx = 0.0, ly = 0.0;
  xf.apply(txt.location.x, txt.location.y, &lx, &ly);
  CadAnnotation& an = m.label;
  an.kind = CadAnnotation::Kind::Mtext;
  an.mtextAttach = txt.alignment >= 1 && txt.alignment <= 9 ? txt.alignment : 1;
  an.insX = static_cast<float>(lx - st.drawing.worldDocumentOriginX);
  an.insY = static_cast<float>(ly - st.drawing.worldDocumentOriginY);
  an.insZ = static_cast<float>(txt.location.z);
  const double th = ml->ctx.text_height > 1e-9 ? ml->ctx.text_height : 0.18;
  an.plottedHeightInches =
      static_cast<float>(th / std::max(1e-9, static_cast<double>(st.drawing.modelUnitsPerPlottedInch)));
  an.text = FromT(dwg, txt.default_text);
  BITCODE_H textStyle = txt.style;
  if ((textStyle == nullptr || textStyle->absolute_ref == 0) && ml->mleaderstyle != nullptr &&
      ml->mleaderstyle->absolute_ref != 0) {
    Dwg_Object* mleaderStyleObj = dwg_resolve_handle_silent(dwg, ml->mleaderstyle->absolute_ref);
    if (mleaderStyleObj != nullptr && mleaderStyleObj->fixedtype == DWG_TYPE_MLEADERSTYLE &&
        mleaderStyleObj->tio.object != nullptr && mleaderStyleObj->tio.object->tio.MLEADERSTYLE != nullptr)
      textStyle = mleaderStyleObj->tio.object->tio.MLEADERSTYLE->text_style;
  }
  if ((textStyle == nullptr || textStyle->absolute_ref == 0) && ml->text_style != nullptr)
    textStyle = ml->text_style;
  an.fontFamily = ImportTextStyleFontFamily(dwg, textStyle);
  if (an.text.empty())
    an.text = " ";
  const Dwg_LEADER_Line& firstLine = node.lines[0];
  const BITCODE_3BD& nextPoint = firstLine.num_points > 1 ? firstLine.points[1] : node.lastleaderlinepoint;
  const double leaderDx = nextPoint.x - firstLine.points[0].x;
  const double leaderDy = nextPoint.y - firstLine.points[0].y;
  m.arrowSizeWorld = static_cast<float>((ml->ctx.arrow_size > 1e-9 ? ml->ctx.arrow_size : ml->arrow_size) *
                                        xf.scaleAlong(leaderDx, leaderDy));
  double dirX0 = 0.0, dirY0 = 0.0, dirX1 = 0.0, dirY1 = 0.0;
  xf.apply(0.0, 0.0, &dirX0, &dirY0);
  xf.apply(txt.direction.x, txt.direction.y, &dirX1, &dirY1);
  an.rotationRad = static_cast<float>(std::atan2(dirY1 - dirY0, dirX1 - dirX0));
  const double localWidth = std::max(static_cast<double>(txt.width), th * 4.0);
  const double widthScale = std::hypot(xf.sx * txt.direction.x, xf.sy * txt.direction.y);
  const double heightScale = std::hypot(xf.sx * -txt.direction.y, xf.sy * txt.direction.x);
  m.labelWidthWorld = static_cast<float>(localWidth * widthScale);
  m.labelHeightWorld = static_cast<float>(th * heightScale);
  const BITCODE_3BD& n = txt.normal;
  if (topLevelModel && std::isfinite(n.x) && std::isfinite(n.y) && std::isfinite(n.z) &&
      !IsFlatNormal(static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z))) {
    // A label in a tilted plane (issue #1700): its location and reading direction are world points
    // and its normal is the content's; it is read into its own plane, its frame in plane coordinates.
    // At the top level nothing scales it, so its size is the file's (the plan scales above measure
    // only the direction's plan part, which is zero for a label reading along Z).
    m.labelWidthWorld = static_cast<float>(localWidth);
    m.labelHeightWorld = static_cast<float>(th);
    CadMtextPlaceFrame(an, m.labelWidthWorld, m.labelHeightWorld);
    if (!PlaceTiltedImportedText(st, &an, n, {txt.location.x, txt.location.y, txt.location.z},
                                 {txt.direction.x, txt.direction.y, txt.direction.z}))
      SetMultileaderLabelBounds(m);
  } else {
    SetMultileaderLabelBounds(m);
  }

  m.annotative = ml->is_annotative != 0;
  if (!m.annotative && ownerEnt != nullptr)
    m.annotative = ImportEedMarksAnnotative(dwg, ownerEnt);
  if (ownerEnt != nullptr) {
    ImportAnnotativeVisibilityFromEntityEed(ownerEnt, &m.annotativeVisibleScaleNames);
    DwgImportAnnotativeScaleNames(dwg, ownerEnt, &m.annotativeVisibleScaleNames);
  }
  st.drawing.cadMultileaders.push_back(std::move(m));
  st.drawing.cadMultileaderAttrs.push_back(at);
  return true;
}
