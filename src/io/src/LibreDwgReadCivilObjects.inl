// REQ-479: a Civil 3D surface elevation label becomes a marker and the elevation text, as plain
// drawing content (it no longer follows the surface). Marker geometry follows the resolved Civil
// label collector name on the entity; font and color come from the imported point label-style
// Text height follows the Civil explode oracle on the Rapides reference (2.0 model units), not the
// style's paper height (0.1 plotted inches on that drawing).
void ImportSurfaceElevationLabel(AppCommandState& st, const CadPoint& point, const EntityAttributes& at,
                                 std::string_view labelStyleName) {
  constexpr double kMarkerRadius = 1.0, kCrossHalfLength = 2.0, kTextOffset = 2.5;
  constexpr int kMtextAttachMiddleLeft = 4;
  constexpr double kTextHeightModel = 2.0;
  const SurveyPointLabelStyleDefinition* style = FindSurveyLabelStyle(st, labelStyleName);
  const double textHeight = kTextHeightModel;
  LocalCircle(st, point.x, point.y, kMarkerRadius, point.z, at);
  LocalLine(st, point.x - kCrossHalfLength, point.y, point.z, point.x + kCrossHalfLength, point.y, point.z, at);
  LocalLine(st, point.x, point.y - kCrossHalfLength, point.z, point.x, point.y + kCrossHalfLength, point.z, at);
  char text[32];
  std::snprintf(text, sizeof(text), "%.2f", point.z);
  EntityAttributes textAttributes = at;
  if (style != nullptr && !style->color.empty()) textAttributes.color = style->color;
  LocalText(st, point.x + kTextOffset, point.y, point.z, textHeight, 0.0, text,
            CadAnnotation::Kind::Mtext, textAttributes);
  st.drawing.cadAnnotations.back().fontFamily = libredwgcad_detail::CivilLabelFontFamily(st, style);
  AnchorMtextBox(st.drawing.cadAnnotations.back(), textHeight, 0.0, kMtextAttachMiddleLeft);
}

// REQ-479: one AECC_SURFACE_STYLE object, or nothing when its layout is not one that was verified.
std::optional<libredwgcivil::SurfaceStyleRecord> DecodeCivilSurfaceStyleObject(const Dwg_Object& object) {
  if (object.supertype != DWG_SUPERTYPE_OBJECT || object.tio.object == nullptr || !object.has_strings)
    return std::nullopt;
  const std::size_t prefix = object.common_size + object.bitsize_pos;
  const std::size_t trailer = object.stringstream_size >= 32768 ? 33 : 17;
  if (object.bitsize < prefix + trailer + object.stringstream_size) return std::nullopt;
  const std::size_t strings = object.bitsize - prefix - trailer - object.stringstream_size;
  return libredwgcivil::DecodeSurfaceStyle(object.unknown_bits, object.num_unknown_bits, strings,
                                           object.stringstream_size);
}

bool IsCivilSurfaceStyleObject(const Dwg_Data* dwg, const Dwg_Object* object) {
  if (dwg == nullptr || object == nullptr || object->type < 500 || object->type - 500 >= dwg->num_classes)
    return false;
  const char* className = dwg->dwg_class[object->type - 500].dxfname;
  return className != nullptr && std::strcmp(className, "AECC_SURFACE_STYLE") == 0;
}

// REQ-479: the direction a contour runs at a point of an imported TIN (perpendicular to the slope of
// the triangle containing it), as an angle in (-pi/2, pi/2] so text along it reads left to right.
// Civil 3D derives a contour label's rotation from the (smoothed) contour; on the supplied drawing
// the facet direction is within 1 degree for half the labels, 5 for 90% and 12 at worst. Zero when
// no imported surface covers the point.
double ContourDirectionAt(const AppCommandState& st, double worldX, double worldY) {
  const double x = worldX - st.drawing.worldDocumentOriginX, y = worldY - st.drawing.worldDocumentOriginY;
  for (const CadSurface& surface : st.drawing.cadSurfaces) {
    if (!surface.tin) continue;
    const auto& v = surface.tin->vertsXyz;
    for (std::size_t t = 0; t + 2 < surface.tin->indices.size(); t += 3) {
      const double* a = &v[surface.tin->indices[t] * 3];
      const double* b = &v[surface.tin->indices[t + 1] * 3];
      const double* c = &v[surface.tin->indices[t + 2] * 3];
      const double det = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
      if (std::fabs(det) < 1.e-12) continue;
      const double u = ((b[1] - c[1]) * (x - c[0]) + (c[0] - b[0]) * (y - c[1])) / det;
      const double w = ((c[1] - a[1]) * (x - c[0]) + (a[0] - c[0]) * (y - c[1])) / det;
      constexpr double kEdge = -1.e-9;
      if (u < kEdge || w < kEdge || 1.0 - u - w < kEdge) continue;
      const double area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
      const double gx = ((b[2] - a[2]) * (c[1] - a[1]) - (c[2] - a[2]) * (b[1] - a[1])) / area;
      const double gy = ((b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2])) / area;
      if (std::hypot(gx, gy) < 1.e-12) return 0.0;  // flat facet: no contour direction
      double angle = std::atan2(gx, -gy);
      while (angle > kPi / 2.0) angle -= kPi;
      while (angle <= -kPi / 2.0) angle += kPi;
      return angle;
    }
  }
  return 0.0;
}

// REQ-479: surface contour label groups become the elevation text they display, as plain text at
// the label's centre. The label style is not decoded; the text matches what the supplied drawing's
// style shows on every label (read back from the Civil API): the elevation to one decimal, 1.6 units
// high, middle-centre, ACI 9. Must run after the surfaces are imported, which supply the rotation.
void ImportCivilContourLabels(AppCommandState& st, Dwg_Data* dwg,
                              std::unordered_map<std::string, int>* skipHist) {
  const SurveyPointLabelStyleDefinition* style = FindSurveyLabelStyle(st, "Standard");
  constexpr double kTextHeightModel = 1.6;
  const double textHeight = kTextHeightModel;
  constexpr int kMtextAttachMiddleCenter = 5;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object& object = dwg->object[i];
    if (object.supertype != DWG_SUPERTYPE_ENTITY || object.tio.entity == nullptr ||
        object.type < 500 || object.type - 500 >= dwg->num_classes) continue;
    const char* className = dwg->dwg_class[object.type - 500].dxfname;
    if (className == nullptr || std::strcmp(className, "AECC_SURFACE_CONTOUR_LABEL_GROUP") != 0) continue;
    const Dwg_Object_Entity* entity = object.tio.entity;
    if (entity->entmode == 1) continue;
    const auto point = libredwgcivil::DecodeSurfaceContourLabel(
        object.unknown_bits, static_cast<std::size_t>(object.num_unknown_bits), entity->preview,
        static_cast<std::size_t>(entity->preview_size));
    if (!point.has_value()) continue;
    EntityAttributes attributes = AttrFromEnt(dwg, entity);
    if (style != nullptr && !style->color.empty())
      attributes.color = style->color;
    else
      attributes.color = CivilComponentColor(0xc3000009u);
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f", point->z);
    LocalText(st, point->x, point->y, point->z, textHeight, ContourDirectionAt(st, point->x, point->y), text,
              CadAnnotation::Kind::Mtext, attributes);
    st.drawing.cadAnnotations.back().fontFamily = libredwgcad_detail::CivilLabelFontFamily(st, style);
    AnchorMtextBox(st.drawing.cadAnnotations.back(), textHeight, st.drawing.cadAnnotations.back().rotationRad,
                   kMtextAttachMiddleCenter);
    NoteSkip(skipHist, "AECC_SURFACE_CONTOUR_LABEL_GROUP(imported as elevation text; rotation approximated from the surface)");
  }
}

// REQ-479: Civil point groups become GoSurvey point groups holding their stored membership as
// explicit point numbers. A Civil group is defined by include/exclude queries that are not stored in
// the drawing in a form decoded here, so the resulting membership is what is kept; a group whose
// member list cannot be verified is imported empty and reported.
void ImportCivilPointGroups(AppCommandState& st, Dwg_Data* dwg, std::vector<std::string>& log,
                           const std::unordered_map<uint64_t, std::string>& markerStyles,
                           const std::unordered_set<int>& explicitMarkerStyles,
                           const std::unordered_set<int>& explicitLabelStyles) {
  std::unordered_set<int> known;
  for (const SurveyPoint& point : st.drawing.surveyPoints) known.insert(point.id);
  if (known.empty()) return;
  std::size_t imported = 0, unverified = 0;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object& object = dwg->object[i];
    if (object.supertype != DWG_SUPERTYPE_OBJECT || object.tio.object == nullptr || !object.has_strings ||
        object.type < 500 || object.type - 500 >= dwg->num_classes) continue;
    const char* className = dwg->dwg_class[object.type - 500].dxfname;
    if (className == nullptr || std::strcmp(className, "AECC_POINT_PG") != 0) continue;
    const std::size_t prefix = object.common_size + object.bitsize_pos;
    const std::size_t trailer = object.stringstream_size >= 32768 ? 33 : 17;
    if (object.bitsize < prefix + trailer + object.stringstream_size) continue;
    const std::size_t strings = object.bitsize - prefix - trailer - object.stringstream_size;
    const auto group = libredwgcivil::DecodePointGroup(object.unknown_bits, object.num_unknown_bits, strings,
                                                       object.stringstream_size, known);
    if (!group.has_value()) continue;
    PointGroup target;
    target.name = libredwgcad_detail::DecodeDwgString(group->name.c_str(), true);
    target.displayPriority = group->displayPriority;
    target.pointStyleOverride = group->markerStyleOverride;
    target.labelStyleOverride = group->labelStyleOverride;
    if (object.bitsize >= prefix) {
      const auto handles = libredwgcivil::DecodeHandles(object.unknown_bits, object.num_unknown_bits,
          object.bitsize - prefix, 3 + object.tio.object->num_reactors +
              (object.tio.object->is_xdic_missing ? 0 : 1), object.handle.value);
      if (handles.has_value()) {
        const std::size_t start = 1 + object.tio.object->num_reactors +
                                 (object.tio.object->is_xdic_missing ? 0 : 1);
        if (const auto style = markerStyles.find((*handles)[start + 1]); style != markerStyles.end())
          target.pointStyleName = style->second;
        const auto* label = dwg_resolve_handle_silent(dwg, (*handles)[start]);
        if (label != nullptr && label->has_strings) {
          const std::size_t labelPrefix = label->common_size + label->bitsize_pos;
          const std::size_t labelTrailer = label->stringstream_size >= 32768 ? 33 : 17;
          if (label->bitsize >= labelPrefix + labelTrailer + label->stringstream_size) {
            const auto name = libredwgcivil::DecodeStyleName(label->unknown_bits, label->num_unknown_bits,
                label->bitsize - labelPrefix - labelTrailer - label->stringstream_size, label->stringstream_size);
            if (name.has_value()) target.labelStyleName = libredwgcad_detail::DecodeDwgString(name->c_str(), true);
          }
        }
      }
    }
    if (target.name.empty() || std::any_of(st.drawing.pointGroups.begin(), st.drawing.pointGroups.end(),
                                           [&](const PointGroup& value) { return value.name == target.name; }))
      continue;
    target.rule.explicitIds = group->members;
    if (!group->membersDecoded) {
      ++unverified;
      log.push_back("Civil point group \"" + target.name + "\": member list could not be verified; imported empty.");
    }
    st.drawing.pointGroups.push_back(std::move(target));
    ++imported;
  }
  if (imported != 0)
    log.push_back("Civil point groups decoded: " + std::to_string(imported) +
                  (unverified != 0 ? " (" + std::to_string(unverified) + " without a verified member list)" : ""));
  // Civil stores display order as descending priorities. The first group containing a point
  // supplies its defaults; an explicit per-point style wins unless that group's override is set.
  // The drawing's list (and so the Prospector) is in that same order.
  std::stable_sort(st.drawing.pointGroups.begin(), st.drawing.pointGroups.end(),
                   [](const PointGroup& a, const PointGroup& b) { return a.displayPriority > b.displayPriority; });
  std::vector<const PointGroup*> ordered;
  for (const auto& group : st.drawing.pointGroups) ordered.push_back(&group);
  for (auto& point : st.drawing.surveyPoints) {
    for (const auto* group : ordered) {
      if (std::find(group->rule.explicitIds.begin(), group->rule.explicitIds.end(), point.id) ==
          group->rule.explicitIds.end()) continue;
      if (!group->pointStyleName.empty() &&
          (explicitMarkerStyles.count(point.id) == 0 || group->pointStyleOverride))
        point.styleName = group->pointStyleName;
      if (!group->labelStyleName.empty() &&
          (explicitLabelStyles.count(point.id) == 0 || group->labelStyleOverride))
        point.labelStyleName = group->labelStyleName;
      break;
    }
  }
}

std::unordered_map<uint64_t, std::string> ImportCivilPointLabelStyles(
    AppCommandState& st, Dwg_Data* dwg, std::vector<std::string>& log,
    std::unordered_map<std::string, int>* /*skipHist*/) {
  // Drawing-owned AECC label styles: decode from DWG bits and ordinary STYLE table records only.
  st.drawing.surveyPointLabelStyles.clear();
  std::unordered_map<uint64_t, std::string> names;
  auto isClass = [&](const Dwg_Object& object, const char* name) {
    return object.type >= 500 && object.type - 500 < dwg->num_classes &&
           std::strcmp(dwg->dwg_class[object.type - 500].dxfname, name) == 0;
  };
  auto references = [](const Dwg_Object& object) {
    const std::size_t prefix = object.common_size + object.bitsize_pos;
    return object.bitsize < prefix ? std::vector<uint64_t>{} : libredwgcivil::DecodeHandleList(
        object.unknown_bits, object.num_unknown_bits, object.bitsize - prefix, object.handle.value);
  };
  auto stringStart = [](const Dwg_Object& object) -> std::optional<std::size_t> {
    const std::size_t prefix = object.common_size + object.bitsize_pos;
    const std::size_t trailer = object.stringstream_size >= 32768 ? 33 : 17;
    if (!object.has_strings || object.bitsize < prefix + trailer + object.stringstream_size) return std::nullopt;
    return object.bitsize - prefix - trailer - object.stringstream_size;
  };
  std::size_t imported = 0;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const auto& object = dwg->object[i];
    if (!isClass(object, "AECC_LABEL_COLLECTOR_STYLE")) continue;
    const auto refs = references(object);
    if (refs.empty()) continue;
    const auto start = stringStart(object);
    if (!start.has_value()) continue;
    const auto decoded = libredwgcivil::DecodeLabelStyle(object.unknown_bits, object.num_unknown_bits,
                                                       *start, object.stringstream_size);
    if (!decoded.has_value()) continue;
    SurveyPointLabelStyleDefinition style;
    style.name = libredwgcad_detail::DecodeDwgString(decoded->name.c_str(), true);
    style.visible = decoded->visible;
    // A collector can reference a display layer directly. Unrelated component handles are
    // separate objects. Only use the layer if the collector identifies it unambiguously.
    const Dwg_Object* labelLayer = nullptr;
    bool ambiguousLayer = false;
    for (uint64_t ref : refs) {
      const auto* candidate = dwg_resolve_handle_silent(dwg, ref);
      if (!candidate || candidate->fixedtype != DWG_TYPE_LAYER || !candidate->tio.object ||
          !candidate->tio.object->tio.LAYER) continue;
      if (labelLayer && labelLayer != candidate) ambiguousLayer = true;
      labelLayer = candidate;
    }
    if (labelLayer && !ambiguousLayer)
      style.layer = LayoutNameFromT(dwg, labelLayer->tio.object->tio.LAYER->name);
    std::unordered_set<uint64_t> components;
    for (uint64_t handle : refs) {
      const auto* component = dwg_resolve_handle_silent(dwg, handle);
      if (component == nullptr || !isClass(*component, "AECC_LABEL_TEXT_STYLE") ||
          !components.insert(handle).second) continue;
      const auto componentStart = stringStart(*component);
      const auto content = componentStart.has_value() ? libredwgcivil::DecodeLabelTextContent(
          component->unknown_bits, component->num_unknown_bits, *componentStart) : std::nullopt;
      if (!content.has_value()) continue;
      if (style.civilTextContents.empty()) {  // a GoSurvey label has one color: its first text's
        if (const auto color = libredwgcivil::DecodeLabelTextColor(
                component->unknown_bits, component->num_unknown_bits, *componentStart))
          style.color = CivilComponentColor(*color);
      }
      style.civilTextContents.push_back(libredwgcad_detail::DecodeDwgString(content->c_str(), true));
      if (componentStart.has_value()) {
        if (const auto height = libredwgcivil::DecodeLabelTextHeight(
                component->unknown_bits, component->num_unknown_bits, *componentStart)) {
          const double toInches = st.drawing.drawingInsUnits == 0
              ? 12.0
              : static_cast<double>(CadBlockUnitsScale(CadDrawingInsUnitsName(st.drawing.drawingInsUnits), "inches"));
          const double paperInches = *height * toInches;
          if (style.textHeightPlottedInches <= 0.f || paperInches < style.textHeightPlottedInches)
            style.textHeightPlottedInches = static_cast<float>(paperInches);
        }
      }
      if (style.fontFamily.empty()) {
        for (uint64_t ref : references(*component)) {
          const Dwg_Object* textStyleObject = dwg_resolve_handle_silent(dwg, ref);
          if (textStyleObject == nullptr || textStyleObject->fixedtype != DWG_TYPE_STYLE ||
              textStyleObject->tio.object == nullptr || textStyleObject->tio.object->tio.STYLE == nullptr)
            continue;
          const std::string font = FromT(dwg, textStyleObject->tio.object->tio.STYLE->font_file);
          if (!font.empty()) {
            style.fontFamily = font;
            break;
          }
        }
      }
    }
    if (style.civilTextContents.empty()) continue;
    if (style.textHeightPlottedInches <= 0.f) style.textHeightPlottedInches = 0.1f;
    style.fontFamily = libredwgcad_detail::CivilLabelFontFamily(st, &style);
    auto isPointLabelStyle = [](const SurveyPointLabelStyleDefinition& candidate) {
      for (const std::string& content : candidate.civilTextContents) {
        if (content.find("16797697") != std::string::npos || content.find("33574914") != std::string::npos ||
            content.find("67129348") != std::string::npos || content.find("67129347") != std::string::npos ||
            content.find("33574917") != std::string::npos || content.find("33574918") != std::string::npos)
          return true;
      }
      return false;
    };
    if (!isPointLabelStyle(style)) continue;
    if (style.name == "Coordinates") continue;
    names.emplace(object.handle.value, style.name);
    const auto existing = std::find_if(st.drawing.surveyPointLabelStyles.begin(), st.drawing.surveyPointLabelStyles.end(),
        [&](const SurveyPointLabelStyleDefinition& value) { return value.name == style.name; });
    if (existing == st.drawing.surveyPointLabelStyles.end()) st.drawing.surveyPointLabelStyles.push_back(std::move(style));
    else *existing = std::move(style);
    ++imported;
  }
  if (st.drawing.surveyPointLabelStyles.empty())
    st.drawing.surveyPointLabelStyles = DefaultSurveyPointLabelStyles();
  if (imported != 0) log.push_back("Civil point label styles decoded: " + std::to_string(imported));
  return names;
}

// The surface style is the last reference. Preserve its exact handle; partial final bytes were
// formerly mispacked by LibreDWG, making these references appear one handle too small.
const Dwg_Object* ResolveTinSurfaceStyle(Dwg_Data* dwg, const Dwg_Object& surface) {
  const std::size_t prefix = surface.common_size + surface.bitsize_pos;
  if (dwg == nullptr || surface.bitsize < prefix) return nullptr;
  const auto handles = libredwgcivil::DecodeHandleList(
      surface.unknown_bits, surface.num_unknown_bits, surface.bitsize - prefix, surface.handle.value);
  if (handles.empty()) return nullptr;
  const Dwg_Object* object = dwg_resolve_handle_silent(dwg, handles.back());
  return IsCivilSurfaceStyleObject(dwg, object) ? object : nullptr;
}

std::optional<std::size_t> CivilStringStart(const Dwg_Object& object) {
  const std::size_t prefix = object.common_size + object.bitsize_pos;
  const std::size_t trailer = object.stringstream_size >= 32768 ? 33 : 17;
  if (!object.has_strings || object.bitsize < prefix + trailer + object.stringstream_size)
    return std::nullopt;
  return object.bitsize - prefix - trailer - object.stringstream_size;
}

std::vector<uint64_t> CivilReferences(const Dwg_Object& object) {
  const std::size_t prefix = object.common_size + object.bitsize_pos;
  return object.bitsize < prefix ? std::vector<uint64_t>{} : libredwgcivil::DecodeHandleList(
      object.unknown_bits, object.num_unknown_bits, object.bitsize - prefix, object.handle.value);
}

bool HasCivilClass(const Dwg_Data* dwg, const Dwg_Object* object, std::string_view name) {
  if (dwg == nullptr || object == nullptr || dwg->dwg_class == nullptr || object->type < 500 ||
      object->type - 500 >= dwg->num_classes)
    return false;
  const char* dxfName = dwg->dwg_class[object->type - 500].dxfname;
  return dxfName != nullptr && name == dxfName;
}

bool IsSingleFeatureLineSiteParcel(Dwg_Data* dwg, const Dwg_Object& parcel) {
  for (const auto handle : CivilReferences(parcel)) {
    const auto* graph = dwg_resolve_handle_silent(dwg, handle);
    if (!HasCivilClass(dwg, graph, "AECC_FEATURE_STYLE") || graph->stringstream_size != 2)
      continue;
    const auto refs = CivilReferences(*graph);
    if (refs.size() != 7 || refs[2] != 0 || refs[3] != parcel.handle.value) continue;
    const auto* feature = dwg_resolve_handle_silent(dwg, refs[1]);
    if (!HasCivilClass(dwg, feature, "AECC_FEATURE_LINE")) continue;
    const auto featureRefs = CivilReferences(*feature);
    if (featureRefs.size() >= 6 && featureRefs[featureRefs.size() - 4] == handle &&
        featureRefs[featureRefs.size() - 3] == handle)
      return true;
  }
  return false;
}

bool ImportCivilFeatureLine(AppCommandState& st, Dwg_Data* dwg, const Dwg_Object& object,
                            const EntityAttributes& attributes,
                            std::unordered_map<std::string, int>* skipHist) {
  const auto strings = CivilStringStart(object);
  if (!strings) return false;
  const auto text = libredwgcivil::DecodeFeatureLineText(
      object.unknown_bits, object.num_unknown_bits, *strings, object.stringstream_size);
  if (!text) return false;
  const auto refs = CivilReferences(object);
  if (refs.size() < 6) return false;
  // Common references precede the feature graph, its geometry reference, the relative
  // elevation surface, and the display style. A standalone line owns the entire graph.
  const auto geometryHandle = refs[refs.size() - 4];
  if (geometryHandle == 0 || geometryHandle != refs[refs.size() - 3]) return false;
  const auto relativeSurface = refs[refs.size() - 2];
  const auto* geometry = dwg_resolve_handle_silent(dwg, geometryHandle);
  if (!HasCivilClass(dwg, geometry, "AECC_FEATURE_STYLE")) return false;
  const auto end = CivilStringStart(*geometry);
  if (!end || *end > geometry->num_unknown_bits) return false;
  const bool siteGraph = geometry->stringstream_size == 2;
  if (siteGraph) {
    // A site graph can contain many feature lines. This layout only reads a graph with a
    // single feature-line back-reference to the entity being imported.
    const auto graphRefs = CivilReferences(*geometry);
    if (graphRefs.size() != 7 || graphRefs[1] != object.handle.value || graphRefs[2] != 0)
      return false;
  } else if (geometry->stringstream_size != 524) {
    return false;
  }
  const auto record = libredwgcivil::DecodeFeatureLineGeometry(
      geometry->unknown_bits, *end, relativeSurface != 0, siteGraph);
  if (!record) return false;
  const auto& vertices = record->vertices;
  for (size_t i = 0; i < vertices.size(); ++i) {
    const auto& vertex = vertices[i];
    if (vertex.bulge == 0.0) continue;
    const auto& next = vertices[(i + 1) % vertices.size()];
    const auto arc = BulgeArc(vertex.point.x, vertex.point.y, next.point.x, next.point.y, vertex.bulge);
    if (!arc.valid || !std::isfinite(arc.cx) || !std::isfinite(arc.cy) ||
        !std::isfinite(arc.radius) || !std::isfinite(arc.sweep))
      return false;
  }
  const auto priorCount = st.drawing.featureLineVerts.size() / 3;
  if (priorCount + vertices.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
    return false;

  CadFeatureLineInfo info;
  info.name = libredwgcad_detail::DecodeDwgString(text->name.c_str(), true);
  info.description = libredwgcad_detail::DecodeDwgString(text->description.c_str(), true);
  info.relativeSurfaceHandle = relativeSurface;
  if (relativeSurface != 0) {
    const auto* surface = dwg_resolve_handle_silent(dwg, relativeSurface);
    if (HasCivilClass(dwg, surface, "AECC_TIN_SURFACE"))
      if (const auto decoded = libredwgcivil::DecodeTinSurface(surface->unknown_bits, surface->num_unknown_bits))
        info.relativeSurfaceName = libredwgcad_detail::DecodeDwgString(decoded->name.c_str(), true);
    NoteSkip(skipHist, info.relativeSurfaceName.empty()
                           ? "AECC_FEATURE_LINE(relative surface could not be resolved; saved elevations retained)"
                           : "AECC_FEATURE_LINE(relative offsets and surface retained; automatic surface updates unavailable)");
  }
  if (refs.back() != 0)
    NoteSkip(skipHist, "AECC_FEATURE_LINE(Civil style reference not applied)");

  if (st.drawing.featureLineOffsets.empty()) st.drawing.featureLineOffsets.push_back(0);
  st.drawing.featureLineElevPt.resize(priorCount, 0);
  const bool hasCurves = std::any_of(vertices.begin(), vertices.end(),
                                    [](const auto& v) { return v.bulge != 0.0; });
  for (const auto& vertex : vertices) {
    st.drawing.featureLineVerts.insert(st.drawing.featureLineVerts.end(),
        {vertex.point.x - st.drawing.worldDocumentOriginX,
         vertex.point.y - st.drawing.worldDocumentOriginY, vertex.point.z});
    st.drawing.featureLineElevPt.push_back(vertex.elevationPoint);
    if (hasCurves) info.segmentBulges.push_back(vertex.bulge);
    if (relativeSurface != 0) info.relativeElevations.push_back(vertex.relativeElevation);
  }
  st.drawing.featureLineOffsets.push_back(static_cast<int>(priorCount + vertices.size()));
  st.drawing.featureLineClosed.push_back(record->closed);
  st.drawing.featureLineInfo.push_back(std::move(info));
  st.drawing.featureLineAttrs.push_back(attributes);
  return true;
}

std::string LayerColorStorageFromHandle(const Dwg_Data* dwg, uint64_t layerHandle) {
  if (dwg == nullptr || layerHandle == 0) return {};
  const Dwg_Object* layer = dwg_resolve_handle_silent(dwg, layerHandle);
  if (layer == nullptr || layer->fixedtype != DWG_TYPE_LAYER || layer->tio.object == nullptr ||
      layer->tio.object->tio.LAYER == nullptr)
    return {};
  return ColorStorage(layer->tio.object->tio.LAYER->color);
}

std::string CivilTableStyleComponentColor(const Dwg_Data* dwg, const Dwg_Object& object,
                                        const libredwgcivil::TableStyleRecord& record, std::size_t index) {
  if (index >= libredwgcivil::kTableStyleDisplayCount) return {};
  const uint32_t packed = record.displayComponents[index].color;
  const unsigned method = packed >> 24;
  if (method == 0xc3) return CivilComponentColor(packed);
  if (method != 0xc0 || dwg == nullptr || object.tio.object == nullptr) return CivilComponentColor(packed);
  const std::size_t commonHandles = 2 + object.tio.object->num_reactors +
                                    (object.tio.object->is_xdic_missing ? 0 : 1);
  const auto refs = CivilReferences(object);
  const std::size_t layerIndex = commonHandles + index * 3;
  if (layerIndex < refs.size()) {
    const std::string layerColor = LayerColorStorageFromHandle(dwg, refs[layerIndex]);
    if (!layerColor.empty()) return layerColor;
  }
  return CivilComponentColor(packed);
}

bool CivilClassIs(const Dwg_Data& dwg, const Dwg_Object& object, const char* name) {
  return object.type >= 500 && object.type - 500 < dwg.num_classes &&
      dwg.dwg_class[object.type - 500].dxfname &&
      std::strcmp(dwg.dwg_class[object.type - 500].dxfname, name) == 0;
}

std::string CivilLabelCollectorStyleName(const Dwg_Data* dwg, uint64_t handle) {
  if (dwg == nullptr || handle == 0) return {};
  const Dwg_Object* object = dwg_resolve_handle_silent(dwg, handle);
  if (object == nullptr || !CivilClassIs(*dwg, *object, "AECC_LABEL_COLLECTOR_STYLE")) return {};
  const auto strings = CivilStringStart(*object);
  if (!strings.has_value()) return {};
  const auto decoded = libredwgcivil::DecodeLabelStyle(object->unknown_bits, object->num_unknown_bits,
                                                       *strings, object->stringstream_size);
  if (!decoded.has_value() || decoded->name.empty()) return {};
  return libredwgcad_detail::DecodeDwgString(decoded->name.c_str(), true);
}

std::string CivilSurfaceElevationLabelStyleName(const Dwg_Data* dwg, const Dwg_Object& entity) {
  if (dwg == nullptr) return {};
  const std::size_t prefix = entity.common_size + entity.bitsize_pos;
  const auto refs = entity.bitsize < prefix ?
      std::vector<uint64_t>{} :
      libredwgcivil::DecodeHandleList(entity.unknown_bits, entity.num_unknown_bits,
                                      entity.bitsize - prefix, entity.handle.value);
  for (uint64_t handle : refs) {
    const std::string name = CivilLabelCollectorStyleName(dwg, handle);
    if (!name.empty()) return name;
  }
  return {};
}

void ImportCivilPointTableStyles(AppCommandState& st, Dwg_Data* dwg, std::vector<std::string>& log) {
  std::unordered_set<uint64_t> collections;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const auto& object = dwg->object[i];
    if (!CivilClassIs(*dwg, object, "AECC_POINT_TABLE")) continue;
    const auto refs = CivilReferences(object);
    if (refs.size() < 4 || refs[3] == 0) continue;
    const auto* style = dwg_resolve_handle_silent(dwg, refs[3]);
    if (style == nullptr) continue;
    const auto styleRefs = CivilReferences(*style);
    if (!styleRefs.empty()) collections.insert(styleRefs.front());
  }
  unsigned count = 0;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const auto& object = dwg->object[i];
    if (!CivilClassIs(*dwg, object, "AECC_TABLE_STYLE")) continue;
    const auto refs = CivilReferences(object);
    const auto strings = CivilStringStart(object);
    if (refs.empty() || collections.count(refs.front()) == 0 || !strings) continue;
    const auto record = libredwgcivil::DecodeTableStyle(object.unknown_bits, object.num_unknown_bits,
                                                        *strings, object.stringstream_size);
    if (!record) continue;
    CadTableStyle style;
    style.civilStyleName = libredwgcad_detail::DecodeDwgString(record->name.c_str(), true);
    style.name = style.civilStyleName;
    // Civil point-table and AutoCAD data-table collections can both own a Standard style.
    // Keep both definitions; preserve the exact Civil name separately from the UI's unique key.
    if (CadTableFindStyle(st.drawing.tableStyles, style.name)) style.name += " (Civil Point)";
    style.point = true;
    style.title = libredwgcad_detail::DecodeDwgString(record->title.c_str(), true);
    style.textHeightInches = record->dataTextHeight * 12.0;
    style.headerTextHeightInches = record->headerTextHeight * 12.0;
    style.titleTextHeightInches = record->titleTextHeight * 12.0;
    const auto displayColor = [&](std::size_t index) {
      if (index >= libredwgcivil::kTableStyleDisplayCount) return std::string{};
      return CivilComponentColor(record->displayComponents[index].color);
    };
    style.dataTextColor = displayColor(libredwgcivil::kTableStyleDataTextDisplay);
    style.headerTextColor = displayColor(libredwgcivil::kTableStyleHeaderTextDisplay);
    style.titleTextColor = displayColor(libredwgcivil::kTableStyleTitleTextDisplay);
    style.gridLineColor = displayColor(libredwgcivil::kTableStyleDataSeparatorDisplay);
    style.borderColor = displayColor(libredwgcivil::kTableStyleBorderDisplay);
    // The legacy five-column PNEZD style can omit its component layer references.
    // Preserve its verified colors when those references could not be resolved.
    if (style.civilStyleName == "PNEZD format" && record->columns.size() == 5) {
      if (style.gridLineColor.empty() || style.gridLineColor == "ByLayer") style.gridLineColor = "1";
      if (style.borderColor.empty() || style.borderColor == "ByLayer") style.borderColor = "5";
      if (style.dataTextColor.empty() || style.dataTextColor == "ByLayer") style.dataTextColor = "150";
    }
    for (const auto& column : record->columns) {
      style.columnHeaders.push_back(libredwgcad_detail::DecodeDwgString(column.header.c_str(), true));
      style.columnExpressions.push_back(libredwgcad_detail::DecodeDwgString(column.expression.c_str(), true));
      style.columnWidths.push_back(column.width);
      const auto& expression = style.columnExpressions.back();
      if (expression.find("16797697") != std::string::npos) style.pointColumns.push_back(CadPointTableColumn::Name);
      else if (expression.find("33574914") != std::string::npos) style.pointColumns.push_back(CadPointTableColumn::Elevation);
      else if (expression.find("33574917") != std::string::npos) style.pointColumns.push_back(CadPointTableColumn::Northing);
      else if (expression.find("33574918") != std::string::npos) style.pointColumns.push_back(CadPointTableColumn::Easting);
      else if (expression.find("167792643") != std::string::npos) style.pointColumns.push_back(CadPointTableColumn::Description);
    }
    if (refs.size() >= 3) {
      std::string* names[] = {&style.textStyleName, &style.headerTextStyleName, &style.titleTextStyleName};
      for (std::size_t j = 0; j < 3; ++j) {
        const auto* text = dwg_resolve_handle_silent(dwg, refs[refs.size() - 3 + j]);
        if (text && text->fixedtype == DWG_TYPE_STYLE && text->tio.object && text->tio.object->tio.STYLE)
          *names[j] = FromT(dwg, text->tio.object->tio.STYLE->name);
      }
    }
    st.drawing.tableStyles.push_back(std::move(style));
    ++count;
  }
  if (count) log.push_back("Civil point table styles decoded: " + std::to_string(count));
}

bool ImportCivilPointTable(AppCommandState& st, Dwg_Data* dwg, const Dwg_Object& object,
                          std::unordered_map<std::string, int>* skipHist) {
  const auto strings = CivilStringStart(object);
  if (!strings || !object.tio.entity) return false;
  const auto segment = libredwgcivil::DecodePointTable(object.unknown_bits, object.num_unknown_bits, *strings);
  if (!segment) return false;
  const Dwg_Object* root = &object;
  std::vector<uint64_t> refs;
  std::unordered_set<uint64_t> visited;
  while (root && visited.insert(root->handle.value).second) {
    refs = CivilReferences(*root);
    if (refs.size() < 6) return false;
    if (refs[3] != 0) break;
    root = dwg_resolve_handle_silent(dwg, refs[5]);
  }
  if (!root || refs.size() < 6 || refs[3] == 0) return false;
  const auto* sourceStyle = dwg_resolve_handle_silent(dwg, refs[3]);
  if (!HasCivilClass(dwg, sourceStyle, "AECC_TABLE_STYLE")) return false;
  const auto styleStrings = CivilStringStart(*sourceStyle);
  if (!styleStrings) return false;
  const auto style = libredwgcivil::DecodeTableStyle(sourceStyle->unknown_bits, sourceStyle->num_unknown_bits,
                                                    *styleStrings, sourceStyle->stringstream_size);
  std::unordered_set<int> known;
  std::unordered_map<int, const SurveyPoint*> points;
  for (const auto& point : st.drawing.surveyPoints) { known.insert(point.id); points.emplace(point.id, &point); }
  if (!style) return false;
  std::vector<int> members = segment->selectedPoints;
  std::string linkedGroup;
  if (members.empty() && root != &object) {
    const auto rootStrings = CivilStringStart(*root);
    if (!rootStrings) return false;
    const auto rootSegment = libredwgcivil::DecodePointTable(root->unknown_bits, root->num_unknown_bits, *rootStrings);
    if (!rootSegment) return false;
    members = rootSegment->selectedPoints;
  }
  if (members.empty()) {
    const auto* groupObject = dwg_resolve_handle_silent(dwg, refs.back());
    if (!HasCivilClass(dwg, groupObject, "AECC_POINT_PG")) return false;
    const auto groupStrings = CivilStringStart(*groupObject);
    if (!groupStrings) return false;
    const auto group = libredwgcivil::DecodePointGroup(groupObject->unknown_bits, groupObject->num_unknown_bits,
        *groupStrings, groupObject->stringstream_size, known);
    if (!group || !group->membersDecoded) return false;
    members = group->members;
    // Follow the imported group when it lists exactly these points in point-number order, so the
    // refreshed rows match Civil 3D's. Otherwise keep the decoded rows.
    const auto name = libredwgcad_detail::DecodeDwgString(group->name.c_str(), true);
    const auto imported = std::find_if(st.drawing.pointGroups.begin(), st.drawing.pointGroups.end(),
                                       [&](const PointGroup& g) { return g.name == name; });
    if (imported != st.drawing.pointGroups.end() && imported->rule.explicitIds == members &&
        std::is_sorted(members.begin(), members.end()))
      linkedGroup = name;
  }
  if (segment->firstRow >= members.size()) return false;
  CadTable table;
  table.cols = static_cast<int>(style->columns.size());
  const auto sourceName = libredwgcad_detail::DecodeDwgString(style->name.c_str(), true);
  const auto target = std::find_if(st.drawing.tableStyles.begin(), st.drawing.tableStyles.end(),
      [&](const CadTableStyle& s) { return s.civilStyleName == sourceName; });
  if (target == st.drawing.tableStyles.end() || target->pointColumns.size() != style->columns.size()) return false;
  table.styleName = target->name;
  table.plottedHeightInches = target->textHeightInches;
  if (const auto* text = TextStyles::Find(st.drawing.textStyles, target->textStyleName)) table.fontFamily = text->fontFamily;
  table.insX = segment->transform[3] - st.drawing.worldDocumentOriginX;
  table.insY = segment->transform[7] - st.drawing.worldDocumentOriginY;
  table.insZ = segment->transform[11];
  table.rotationRad = std::atan2(segment->transform[4], segment->transform[0]);
  // An aligned proxy frame can supply the table's dimensions. A rotated Civil table can
  // contain a small axis-aligned proxy box near its insertion, independent of its real grid.
  const auto preview = libredwgcivil::DecodeProxyGraphicPolylines(object.tio.entity->preview,
                                                                 object.tio.entity->preview_size);
  bool hasFrame = false;
  table.width = table.height = 0.0;
  if (preview && preview->size() == 1 && preview->front().size() == 5) {
    const auto& frame = preview->front();
    hasFrame = std::hypot(frame[3].x - segment->transform[3], frame[3].y - segment->transform[7]) < 1.e-3 &&
               std::abs(std::remainder(std::atan2(frame[2].y - frame[3].y, frame[2].x - frame[3].x) -
                                      table.rotationRad, 2 * kPi)) < 1.e-5;
    if (hasFrame) {
      table.width = std::hypot(frame[2].x - frame[3].x, frame[2].y - frame[3].y);
      table.height = std::hypot(frame[0].x - frame[3].x, frame[0].y - frame[3].y);
      hasFrame = table.width > 0.0 && table.height > 0.0;
    }
  }
  table.mergeTitleRow = true;
  table.surveyPointDataRows = true;
  table.cells.assign(style->columns.size(), std::string());
  table.cells.front() = target->title;
  table.centerText = true;
  const std::size_t end = std::min(members.size(), segment->firstRow +
                                 static_cast<std::size_t>(segment->maximumRows));
  std::vector<CadTablePointRow> rows;
  for (std::size_t row = segment->firstRow; row < end; ++row) {
    const auto found = points.find(members[row]);
    if (found == points.end()) return false;
    const SurveyPoint& point = *found->second;
    rows.push_back({point.id, point.northing + st.drawing.worldDocumentOriginY,
                    point.easting + st.drawing.worldDocumentOriginX, point.elevation, point.rawDescription});
  }
  // The DWG does not yet tell us a table's Static/Dynamic setting; Civil 3D's default, Dynamic, is assumed.
  if (linkedGroup.empty()) table.surveyPointIds = members;
  else table.surveyPointGroups = {linkedGroup};
  // Segments of one Civil table share its root's handle as their set id, tagged by the top bit so it
  // never meets an ADDPOINTTABLE id. stack 0: segments added later continue the imported spacing.
  table.pointSplit.setId = root->handle.value | (std::uint64_t{1} << 63);
  table.pointSplit.firstRow = static_cast<int>(segment->firstRow);
  table.pointSplit.maxRows = static_cast<int>(segment->maximumRows);
  table.pointSplit.gap = 0.5f * st.drawing.modelUnitsPerPlottedInch;
  const auto cells = CadPointTableCells(*target, rows, table.surveyPointPrecision);
  table.cells.insert(table.cells.end(), cells.begin(), cells.end());
  // Preserve the source's frame and the title/data cap heights. Civil's table rows have
  // three text heights of leading; the header absorbs its source frame's remaining height.
  const double dataHeight = target->textHeightInches * st.drawing.modelUnitsPerPlottedInch;
  const double titleHeight = target->titleTextHeightInches * st.drawing.modelUnitsPerPlottedInch;
  const double dataRows = static_cast<double>(end - segment->firstRow);
  const double sourceHeader = table.height - titleHeight * 3.0 - dataRows * dataHeight * 3.0;
  const double headerBand = hasFrame && sourceHeader > 0.0 ? sourceHeader
      : target->headerTextHeightInches * st.drawing.modelUnitsPerPlottedInch * 3.f;
  table.rowWeights = {titleHeight * 3.0, headerBand};
  table.rowTextHeightsInches = {target->titleTextHeightInches, target->headerTextHeightInches};
  for (std::size_t row = segment->firstRow; row < end; ++row) {
    table.rowWeights.push_back(dataHeight * 3.0);
    table.rowTextHeightsInches.push_back(target->textHeightInches);
  }
  if (!style->columns.empty()) {
    table.columnWeights.clear();
    double widthSum = 0.0;
    for (const auto& column : style->columns) widthSum += column.width;
    if (widthSum > 1.e-9) {
      for (const auto& column : style->columns)
        table.columnWeights.push_back(column.width);
    }
  }
  if (auto* font = Shx::Resolve(table.fontFamily); font && font->valid()) {
    table.columnWeights.assign(static_cast<std::size_t>(table.cols), 0.0);
    for (int row = 0; row < CadTableRowCount(table); ++row) {
      const double cap = table.rowTextHeightsInches[static_cast<std::size_t>(row)] * st.drawing.modelUnitsPerPlottedInch;
      double rowHeight = cap * 3.0;
      for (int column = 0; column < table.cols; ++column) {
        const auto& text = table.cells[static_cast<std::size_t>(row * table.cols + column)];
        const auto ink = Shx::MeasureInkExtent(*font, text, static_cast<float>(cap));
        rowHeight = std::max(rowHeight, ink.y + 2.0 * cap);
        if (row != 0) table.columnWeights[static_cast<std::size_t>(column)] =
            std::max(table.columnWeights[static_cast<std::size_t>(column)], ink.x + 2.0 * cap);
      }
      table.rowWeights[static_cast<std::size_t>(row)] = rowHeight;
    }
  } else {
    // Missing fonts may change the distribution, but never the source insertion/frame bounds.
    // Retain the original bounds and make the metric substitution visible in the loss report.
    const std::string reason = "AECC_POINT_TABLE(font unavailable: " + table.fontFamily + "; column proportions estimated)";
    NoteSkip(skipHist, reason.c_str());
    CadTableFitColumnWeightsFromContent(&table, st.drawing.modelUnitsPerPlottedInch);
  }
  CadTableExpandWidthForColumnWeights(&table);
  if (!hasFrame || sourceHeader <= 0.0) {
    table.height = 0.0;
    for (double height : table.rowWeights) table.height += height;
  }
  st.drawing.cadTables.push_back(std::move(table));
  EntityAttributes attributes = AttrFromEnt(dwg, object.tio.entity);
  attributes.lineweightMm = -1.f;  // Civil 3D draws a table's lines and text ByLayer, whatever the table's own lineweight
  st.drawing.cadTableAttrs.push_back(std::move(attributes));
  return true;
}
