/// A color as DXF states it: group 62, and group 420 where it is not one of the 255 index colors.
struct DxfColorGroups {
  std::string aci62;
  std::string rgb420;  ///< empty when the color has none
};

DxfColorGroups DxfColorToWrite(const std::string& storage) {
  if (storage.empty() || CadColorIsByLayer(storage))
    return {"256", {}};
  if (CadColorIsByBlock(storage))
    return {"0", {}};
  int aci = 7;
  (void)CadColorTryGetAci(storage, &aci);
  uint32_t rgb = 0;
  const bool trueColor = storage[0] == '#' && DxfColorStringToRgbPacked(storage, &rgb);
  return {std::to_string(aci), trueColor ? std::to_string(rgb) : std::string()};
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
