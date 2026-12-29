/// A color as DXF states it.
struct DxfColorGroups {
  int aci = 256;       ///< group 62: an index color, 256 ByLayer or 0 ByBlock
  std::string rgb420;  ///< group 420, empty when group 62 says it exactly
};

DxfColorGroups DxfColorToWrite(const std::string& storage) {
  if (storage.empty() || CadColorIsByLayer(storage))
    return {};
  if (CadColorIsByBlock(storage))
    return DxfColorGroups{0, {}};
  DxfColorGroups groups;
  groups.aci = 7;
  (void)CadColorTryGetAci(storage, &groups.aci);
  uint32_t rgb = 0;
  // A true color keeps its group 420 even where an index color matches it: it was not chosen as one.
  if (DxfColorStringToRgbPacked(storage, &rgb) &&
      (storage[0] == '#' || (rgb & 0xFFFFFFu) != (DxfRgbPackedFromAci(groups.aci) & 0xFFFFFFu)))
    groups.rgb420 = std::to_string(rgb & 0xFFFFFFu);
  return groups;
}

std::string DxfExportEntityLtype6(const EntityAttributes& at);

/// How an entity whose groups are written one by one looks.
struct DxfEntityLook {
  std::string linetype, colorAci, trueColor420, lineweight370, transparency440;
  bool hasTransparency = false;
};

/// Everything an entity record says about how \p at looks, but its layer.
template <class Record>
void DxfSetRecordLook(const EntityAttributes& at, Record* rec) {
  const DxfColorGroups color = DxfColorToWrite(at.color);
  rec->linetype = DxfExportEntityLtype6(at);
  rec->colorAci = std::to_string(color.aci);
  rec->trueColor420 = color.rgb420;
  rec->lineweight370 = std::to_string(CadDxfLineweightEnum370FromMm(at.lineweightMm));
  int packed = 0;
  rec->hasTransparency = DxfTransparency440(at.transparency, &packed);
  rec->transparency440 = rec->hasTransparency ? std::to_string(packed) : std::string();
}

/// DXF TEXT is one line.
std::string DxfOneLine(std::string text) {
  for (char& c : text)
    if (c == '\r' || c == '\n')
      c = ' ';
  return text;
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
