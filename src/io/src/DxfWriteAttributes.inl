uint32_t AttrResolvedRgbPacked(const EntityAttributes& e,
                               const std::unordered_map<std::string, uint32_t>& layerRgbHint) {
  const std::string& c = e.color;
  uint32_t rgb = 0;
  if (c.empty() || c == "ByLayer") {
    auto it = layerRgbHint.find(e.layer);
    if (it != layerRgbHint.end())
      return it->second & 0xFFFFFFu;
    return DxfRgbPackedFromAci(7);
  }
  if (!c.empty() && c[0] == '#' && Hex7ToRgbPacked(c, &rgb))
    return rgb & 0xFFFFFFu;
  if (NamedColorToRgbPacked(c, &rgb))
    return rgb & 0xFFFFFFu;
  return DxfRgbPackedFromAci(7);
}

/// DXF group 62 for an entity: 256 when it takes its layer's color, so the link survives the file;
/// otherwise the closest palette color.
int DxfEntityAci(const EntityAttributes& e, uint32_t resolvedRgb) {
  if (e.color.empty() || e.color == "ByLayer")
    return 256;
  return DxfNearestAciFromRgbPacked(resolvedRgb);
}

void BuildExportLayerRgbHint(const AppCommandState& st, std::unordered_map<std::string, uint32_t>* hint) {
  hint->clear();
  std::unordered_set<std::string> layers;
  const size_t nSeg = st.drawing.lineCount();
  for (size_t i = 0; i < nSeg && i < st.drawing.userLineAttrs.size(); ++i)
    layers.insert(st.drawing.userLineAttrs[i].layer.empty() ? std::string("0") : st.drawing.userLineAttrs[i].layer);
  const size_t nCirc = st.drawing.circleCount();
  for (size_t i = 0; i < nCirc && i < st.drawing.userCircleAttrs.size(); ++i)
    layers.insert(st.drawing.userCircleAttrs[i].layer.empty() ? std::string("0") : st.drawing.userCircleAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.cadAnnotationAttrs.size(); ++i) {
    const EntityAttributes& at = st.drawing.cadAnnotationAttrs[i];
    layers.insert(at.layer.empty() ? std::string("0") : at.layer);
  }
  for (const CadBlockDefinition& def : st.drawing.blockDefs)
    for (const CadBlockNested& nested : def.content.nested)
      layers.insert(nested.attrs.layer.empty() ? std::string("0") : nested.attrs.layer);
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    layers.insert(p.layer.empty() ? std::string("0") : p.layer);
  layers.insert("0");
  const uint32_t defw = DxfRgbPackedFromAci(7);
  for (const auto& lyr : layers)
    (*hint)[lyr] = defw;

  auto seedFromAttrs = [&](const EntityAttributes& at) {
    if (at.color.empty() || at.color == "ByLayer")
      return;
    uint32_t rgb = 0;
    if (!at.color.empty() && at.color[0] == '#' && Hex7ToRgbPacked(at.color, &rgb))
      (*hint)[at.layer.empty() ? std::string("0") : at.layer] = rgb & 0xFFFFFFu;
    else if (NamedColorToRgbPacked(at.color, &rgb))
      (*hint)[at.layer.empty() ? std::string("0") : at.layer] = rgb & 0xFFFFFFu;
  };

  for (size_t i = 0; i < nSeg && i < st.drawing.userLineAttrs.size(); ++i)
    seedFromAttrs(st.drawing.userLineAttrs[i]);
  for (size_t i = 0; i < nCirc && i < st.drawing.userCircleAttrs.size(); ++i)
    seedFromAttrs(st.drawing.userCircleAttrs[i]);
  for (size_t i = 0; i < st.drawing.cadAnnotationAttrs.size(); ++i)
    seedFromAttrs(st.drawing.cadAnnotationAttrs[i]);
  for (const CadBlockDefinition& def : st.drawing.blockDefs)
    for (const CadBlockNested& nested : def.content.nested)
      seedFromAttrs(nested.attrs);

  for (const CadLayerRow& row : st.drawing.drawingLayerTable) {
    if (row.name.empty())
      continue;
    uint32_t rgb = 0;
    if (!row.color.empty() && row.color[0] == '#' && Hex7ToRgbPacked(row.color, &rgb))
      (*hint)[row.name] = rgb & 0xFFFFFFu;
    else if (NamedColorToRgbPacked(row.color, &rgb))
      (*hint)[row.name] = rgb & 0xFFFFFFu;
  }
}

const CadLayerRow* FindLayerRowDxfExport(const AppCommandState& st, const std::string& name) {
  for (const auto& r : st.drawing.drawingLayerTable) {
    if (EqCiStr(r.name, name))
      return &r;
  }
  return nullptr;
}

std::string DxfExportEntityLtype6(const EntityAttributes& at) {
  const std::string c = CadCanonicalLinetypeNameForDxf(at.linetype);
  if (c.empty() || c == "ByLayer")
    return "BYLAYER";
  if (c == "ByBlock")
    return "BYBLOCK";
  return CadCanonicalLinetypeNameForDxf(at.linetype);
}
