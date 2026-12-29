// REQ-037 / REQ-155 / REQ-170, issue #610: paper-space layouts, sheet geometry, and viewports.
static const char* kDwgDefaultCanonicalMedia = "ANSI_B(11.00 x 17.00 Inches)";

static void SetDwgLayoutTabName(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* bh, const std::string& tabName) {
  if (dwg == nullptr || bh == nullptr || bh->layout == nullptr || tabName.empty())
    return;
  Dwg_Object* layObj = bh->layout->obj;
  if (layObj == nullptr)
    layObj = dwg_resolve_handle_silent(dwg, bh->layout->absolute_ref);
  if (layObj == nullptr || layObj->tio.object == nullptr || layObj->tio.object->tio.LAYOUT == nullptr)
    return;
  auto* layout = layObj->tio.object->tio.LAYOUT;
  // Issue #1788: AutoCAD finds a layout by its ACAD_LAYOUT key, so the template's "Layout1" key
  // must follow the new name (otherwise -LAYOUT and CTAB cannot reach the renamed tab).
  BITCODE_H dictRef = dwg->header_vars.DICTIONARY_LAYOUT;
  if (dictRef == nullptr || dictRef->absolute_ref == 0)
    dictRef = dwg_find_dictionary(dwg, "ACAD_LAYOUT");
  Dwg_Object* dictObj = dictRef != nullptr ? dwg_resolve_handle_silent(dwg, dictRef->absolute_ref) : nullptr;
  if (dictObj == nullptr || dictObj->fixedtype != DWG_TYPE_DICTIONARY || dictObj->tio.object == nullptr)
    return;
  Dwg_Object_DICTIONARY* dict = dictObj->tio.object->tio.DICTIONARY;
  if (dict == nullptr || dict->texts == nullptr || dict->itemhandles == nullptr)
    return;
  for (BITCODE_BL i = 0; i < dict->numitems; ++i) {
    if (dict->itemhandles[i] != nullptr && dict->itemhandles[i]->absolute_ref == layObj->handle.value) {
      auto* name = dwg_add_u8_input(dwg, tabName.c_str());
      auto* key = dwg_add_u8_input(dwg, tabName.c_str());
      if (name == nullptr || key == nullptr) {
        std::free(name);
        std::free(key);
        return;
      }
      std::free(layout->layout_name);
      layout->layout_name = name;
      std::free(dict->texts[i]);
      dict->texts[i] = key;
      return;
    }
  }
}

// Issue #768 / REQ-113: the sheet's own size and orientation, in the layout's plot settings (paper
// width/height in mm as the unrotated media, plus the 90-degree rotation flag for landscape).
static void SetDwgLayoutPaperSetup(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* bh, const PaperLayout& L, int tabOrder) {
  if (dwg == nullptr || bh == nullptr || bh->layout == nullptr)
    return;
  Dwg_Object* layObj = bh->layout->obj;
  if (layObj == nullptr)
    layObj = dwg_resolve_handle_silent(dwg, bh->layout->absolute_ref);
  if (layObj == nullptr || layObj->tio.object == nullptr || layObj->tio.object->tio.LAYOUT == nullptr)
    return;
  Dwg_Object_LAYOUT& layout = *layObj->tio.object->tio.LAYOUT;
  layout.tab_order = static_cast<BITCODE_BS>(tabOrder);  // the tabs in their order, after Model
  layout.LIMMIN = {0.0, 0.0};
  layout.LIMMAX = {static_cast<double>(L.sheetWidthIn()), static_cast<double>(L.sheetHeightIn())};
  layout.EXTMIN = {0.0, 0.0, 0.0};
  layout.EXTMAX = {layout.LIMMAX.x, layout.LIMMAX.y, 0.0};
  Dwg_Object_PLOTSETTINGS& ps = layout.plotsettings;
  // Plots the sheet at full size. AutoCAD can only fit a sheet to its paper by its extents.
  ps.plot_type = L.fitToPaper ? 1 : 5;
  ps.std_scale_type = L.fitToPaper ? 0 : 16;
  ps.std_scale_factor = ps.paper_units = ps.drawing_units = 1.0;
  ps.plot_flags = static_cast<BITCODE_BS>((L.centerPlot ? 4 : 0) | 16 | 128 | 512);
  const double wIn = static_cast<double>(L.portraitWidthIn);
  const double hIn = static_cast<double>(L.portraitHeightIn);
  ps.paper_width = wIn * 25.4;
  ps.paper_height = hIn * 25.4;
  ps.plot_paper_unit = 0;  // Paper-space coordinates are in inches. Media dimensions are always mm.
  ps.plot_rotation_mode = L.landscape ? 1 : 0;
  char media[96];
  std::snprintf(media, sizeof(media), "UserDefinedMetric (%.2f x %.2fMM)", ps.paper_width, ps.paper_height);
  ps.canonical_media_name = dwg_add_u8_input(dwg, media);
}

static Dwg_Object_BLOCK_HEADER* EnsurePaperSpaceBlockHeader(Dwg_Data* dwg, size_t layoutIndex,
                                                              const char* layoutTabName) {
  if (dwg == nullptr || layoutTabName == nullptr || layoutTabName[0] == '\0')
    return nullptr;
  if (layoutIndex == 0) {
    Dwg_Object* ps = dwg_paper_space_object(dwg);
    if (ps == nullptr || ps->tio.object == nullptr)
      return nullptr;
    return ps->tio.object->tio.BLOCK_HEADER;
  }
  char blockName[32];
  const unsigned suffix = static_cast<unsigned>(layoutIndex - 1);
  std::snprintf(blockName, sizeof(blockName), "*Paper_Space%u", suffix);
  Dwg_Object_BLOCK_HEADER* bh = dwg_add_BLOCK_HEADER(dwg, blockName);
  if (bh == nullptr)
    return nullptr;
  dwg_add_BLOCK(bh, blockName);
  dwg_add_ENDBLK(bh);
  int err = 0;
  Dwg_Object* bobj = dwg_obj_generic_to_object(bh, &err);
  if (bobj == nullptr)
    return bh;
  Dwg_Object_LAYOUT* lay = dwg_add_LAYOUT(bobj, layoutTabName, kDwgDefaultCanonicalMedia);
  Dwg_Object* layObj = dwg_obj_generic_to_object(lay, &err);
  if (layObj != nullptr)
    bh->layout = dwg_add_handleref(dwg, 5, layObj->handle.value, nullptr);
  return bh;
}

static std::uint64_t BlockHeaderObjectHandle(Dwg_Object_BLOCK_HEADER* hdr) {
  if (hdr == nullptr)
    return 0;
  int err = 0;
  const Dwg_Object* o = dwg_obj_generic_to_object(hdr, &err);
  return (o != nullptr && err == 0) ? o->handle.value : 0;
}
