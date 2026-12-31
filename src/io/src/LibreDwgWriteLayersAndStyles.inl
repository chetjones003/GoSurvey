void ApplyLayerTableColor(Dwg_Object_LAYER* ly, const std::string& colorStr, bool on, bool useTrueColor) {
  if (ly == nullptr)
    return;
  uint32_t rgb = 0;
  const bool hasRgb = DxfColorStringToRgbPacked(colorStr, &rgb);
  const int aci = hasRgb ? DxfNearestAciFromRgbPacked(rgb) : 7;
  const bool exactPalette = hasRgb && ((DxfRgbPackedFromAci(aci) & 0xFFFFFFu) == (rgb & 0xFFFFFFu));
  const bool needsTrueColor = useTrueColor && hasRgb && !exactPalette;
  if (needsTrueColor) {
    ly->color.method = kNativeCmcByColor;
    ly->color.rgb = 0xC2000000u | (rgb & 0xFFFFFFu);
    ly->color.index = static_cast<BITCODE_BSd>(aci);
  } else {
    ly->color.index = static_cast<BITCODE_BSd>(on ? aci : -aci);
    ly->color.method = kNativeCmcByAci;
    // R2004+ CMC writes an index override of zero. Native ByACI carries the palette
    // index in the low bytes, rather than the palette's expanded RGB value.
    ly->color.rgb = useTrueColor ? (0xC3000000u | static_cast<unsigned>(aci)) : 0;
  }
}

/// The APPID table entry extended data named \p name belongs to, added when the drawing has none. Null on failure.
BITCODE_H EnsureAppid(Dwg_Data* dwg, const char* name) {
  BITCODE_H app = dwg_find_tablehandle(dwg, name, "APPID");
  if (app == nullptr && dwg_add_APPID(dwg, name) != nullptr)
    app = dwg_find_tablehandle(dwg, name, "APPID");
  return app;
}

/// Keeps a layer's transparency where AutoCAD does: extended data on the layer, not its color.
void WriteLayerTransparencyEed(Dwg_Data* dwg, Dwg_Object_Object* layer, float transparency01) {
  if (dwg == nullptr || layer == nullptr || !std::isfinite(transparency01))
    return;
  int packed = 0;
  const bool writeValue = transparency01 > 0.f && DxfTransparency440(transparency01, &packed);
  const BITCODE_H app = writeValue ? EnsureAppid(dwg, kDxfLayerTransparencyApp)
                                 : dwg_find_tablehandle(dwg, kDxfLayerTransparencyApp, "APPID");
  if (app == nullptr)
    return;
  Dwg_Eed_Data* data = nullptr;
  if (writeValue) {
    data = static_cast<Dwg_Eed_Data*>(calloc(1, sizeof(Dwg_Eed_Data)));
    if (data == nullptr)
      return;
    auto* eed = static_cast<Dwg_Eed*>(realloc(layer->eed, (layer->num_eed + 1) * sizeof(Dwg_Eed)));
    if (eed == nullptr) {
      free(data);
      return;
    }
    layer->eed = eed;
  }
  // An application section starts with a size and may have zero-size continuation records.
  // Replace the entire transparency section, including its cached raw bytes, and keep other apps' data.
  BITCODE_BL kept = 0;
  bool isTransparency = false;
  for (BITCODE_BL i = 0; i < layer->num_eed; ++i) {
    const Dwg_Eed& item = layer->eed[i];
    if (item.size != 0)
      isTransparency = item.handle.value == app->absolute_ref;
    if (isTransparency) {
      free(item.raw);
      free(item.data);
    } else {
      layer->eed[kept++] = item;
    }
  }
  layer->num_eed = kept;
  if (data == nullptr)
    return;
  data->code = 71;
  data->u.eed_71.rl = static_cast<BITCODE_RL>(packed);
  Dwg_Eed& item = layer->eed[layer->num_eed++];
  item = {};
  item.size = 1 + 4;  // the code byte and the value
  item.data = data;
  dwg_add_handle(&item.handle, 5, app->absolute_ref, nullptr);
}

// Builds the DWG LAYER and LTYPE tables from the GoSurvey layer table and wires each exported
// entity to its layer / colour / linetype (issue #140 / DEBT-151-b — the DWG writer previously
// emitted geometry only, so a saved drawing lost every layer).
const char* DimArrowBlockName(DimArrowType t);
Dwg_Object_DIMSTYLE* EnsureDimStyleNamed(Dwg_Data* dwg, const std::string& wantedName);
void DimStyleSetCmc(BITCODE_CMC* out, const std::string& storage, bool useTrueColor);

void WriteAnnotativeStyleEed(Dwg_Data* dwg, Dwg_Object_Object* object);

struct TableWriter {
  Dwg_Data* dwg = nullptr;
  bool useTrueColor = false;  // R2004+ entity ENC features (#615, #620)
  const AppCommandState* layerState = nullptr;
  DwgExportAnnotContext* annotContext = nullptr;
  // Store LibreDWG object indices, not Dwg_Object* — dwg_add_* can reallocate dwg->object and
  // invalidate raw pointers cached from an earlier BuildLayerTable / EnsureLtype call.
  std::unordered_map<std::string, BITCODE_BL> layers;  // lower(name) -> parent objid
  std::unordered_map<std::string, BITCODE_BL> ltypes;  // lower(name) -> parent objid
  std::unordered_map<std::string, BITCODE_BL> styles;  // lower(name) -> parent objid
  std::unordered_map<std::string, BITCODE_BL> plotStyles; // lower(name) -> placeholder objid
  std::unordered_map<std::string, BITCODE_BL> mleaderStyles;  // lower(name) -> parent objid

  static bool IsPlainLinetype(const std::string& n) {
    const std::string l = LowerAscii(n);
    return l.empty() || l == "continuous" || l == "bylayer" || l == "byblock";
  }

  Dwg_Object* ObjectAt(BITCODE_BL objid) const {
    if (dwg == nullptr || objid < 0 || static_cast<BITCODE_BL>(objid) >= dwg->num_objects)
      return nullptr;
    return &dwg->object[objid];
  }

  Dwg_Object* EnsureLtype(const std::string& name) {
    if (IsPlainLinetype(name))
      return nullptr;
    const std::string key = LowerAscii(name);
    auto it = ltypes.find(key);
    if (it != ltypes.end())
      return ObjectAt(it->second);
    if (BITCODE_H existing = dwg_find_tablehandle(dwg, name.c_str(), "LTYPE")) {
      Dwg_Object* obj = dwg_resolve_handle_silent(dwg, existing->absolute_ref);
      if (obj != nullptr && obj->fixedtype == DWG_TYPE_LTYPE && obj->tio.object != nullptr) {
        ltypes[key] = obj->index;
        return obj;
      }
    }
    Dwg_Object_LTYPE* lt = dwg_add_LTYPE(dwg, name.c_str());
    if (lt == nullptr || lt->parent == nullptr)
      return nullptr;
    ltypes[key] = lt->parent->objid;
    if (layerState != nullptr)
      for (const CadLinetypeDef& def : layerState->drawing.linetypes)
        if (LowerAscii(def.name) == key) DwgWriteLinetypePattern(dwg, lt, def);
    return ObjectAt(lt->parent->objid);
  }

  BITCODE_H Ref(Dwg_Object* o) {
    return o != nullptr ? dwg_add_handleref(dwg, 5, o->handle.value, o) : nullptr;
  }

  BITCODE_H RefObjId(BITCODE_BL objid) {
    return Ref(ObjectAt(objid));
  }

  Dwg_Object* EnsurePlotStyle(const std::string& name) {
    if (name.empty() || LowerAscii(name) == "bylayer" || LowerAscii(name) == "byblock") return nullptr;
    const std::string key = LowerAscii(name);
    if (auto it = plotStyles.find(key); it != plotStyles.end()) return ObjectAt(it->second);
    BITCODE_H dictRef = dwg->header_vars.DICTIONARY_PLOTSTYLENAME;
    Dwg_Object* dictObj = dictRef ? dwg_resolve_handle_silent(dwg, dictRef->absolute_ref) : nullptr;
    if (dictObj == nullptr || dictObj->tio.object == nullptr || dictObj->tio.object->tio.DICTIONARYWDFLT == nullptr)
      return nullptr;
    auto* dictDefault = dictObj->tio.object->tio.DICTIONARYWDFLT;
    auto* dict = reinterpret_cast<Dwg_Object_DICTIONARY*>(dictDefault);
    if (key == "normal" && dictDefault->defaultid != nullptr) {
      Dwg_Object* object = dwg_resolve_handle_silent(dwg, dictDefault->defaultid->absolute_ref);
      if (object != nullptr) plotStyles[key] = object->index;
      return object;
    }
    for (BITCODE_BL i = 0; i < dict->numitems; ++i) {
      if (dict->texts != nullptr && dict->texts[i] != nullptr && FromT(dwg, dict->texts[i]) == name &&
          dict->itemhandles != nullptr && dict->itemhandles[i] != nullptr) {
        Dwg_Object* object = dwg_resolve_handle_silent(dwg, dict->itemhandles[i]->absolute_ref);
        if (object != nullptr) plotStyles[key] = object->index;
        return object;
      }
    }
    Dwg_Object_PLACEHOLDER* placeholder = dwg_add_PLACEHOLDER(dwg);
    if (placeholder == nullptr || placeholder->parent == nullptr) return nullptr;
    int error = 0;
    Dwg_Object* object = dwg_obj_generic_to_object(placeholder, &error);
    if (object == nullptr || error != 0) return nullptr;
    object->tio.object->ownerhandle = dwg_add_handleref(dwg, 4, dictObj->handle.value, dictObj);
    dwg_add_DICTIONARY_item(dict, name.c_str(), object->handle.value);
    plotStyles[key] = object->index;
    return object;
  }

  void BuildLayerTable(const AppCommandState& st) {
    // `dwg_new_Document` supplies layer 0. Give it a valid default before applying
    // the drawing-owned layer settings below.
    // Normalize the built-in record explicitly: LibreDWG's default CMC can
    // serialize as ACI 0 (BYBLOCK), which AutoCAD rejects for a layer record.
    if (BITCODE_H layer0Ref = dwg_find_tablehandle(dwg, "0", "LAYER")) {
      Dwg_Object* layer0Obj = dwg_resolve_handle_silent(dwg, layer0Ref->absolute_ref);
      if (layer0Obj != nullptr && layer0Obj->fixedtype == DWG_TYPE_LAYER &&
          layer0Obj->tio.object != nullptr && layer0Obj->tio.object->tio.LAYER != nullptr) {
        Dwg_Object_LAYER* layer0 = layer0Obj->tio.object->tio.LAYER;
        ApplyLayerTableColor(layer0, "#FFFFFF", true, useTrueColor);
        layers["0"] = layer0Obj->index;
      }
    }
    for (const CadLayerRow& row : st.drawing.drawingLayerTable) {
      if (row.name.empty())
        continue;
      Dwg_Object_LAYER* ly = nullptr;
      const auto existing = layers.find(LowerAscii(row.name));
      if (existing != layers.end()) {
        Dwg_Object* object = ObjectAt(existing->second);
        if (object != nullptr && object->tio.object != nullptr)
          ly = object->tio.object->tio.LAYER;
      } else if (BITCODE_H existingRef = dwg_find_tablehandle(dwg, row.name.c_str(), "LAYER")) {
        Dwg_Object* object = dwg_resolve_handle_silent(dwg, existingRef->absolute_ref);
        if (object != nullptr && object->fixedtype == DWG_TYPE_LAYER && object->tio.object != nullptr)
          ly = object->tio.object->tio.LAYER;
      }
      if (ly == nullptr) {
        ly = dwg_add_LAYER(dwg, row.name.c_str());
      }
      if (ly == nullptr || ly->parent == nullptr)
        continue;
      ApplyLayerTableColor(ly, row.color, row.on, useTrueColor);
      WriteLayerTransparencyEed(dwg, ly->parent, row.transparency);
      ly->off = row.on ? 0 : 1;
      ly->frozen = row.frozen ? 1 : 0;
      ly->locked = row.locked ? 1 : 0;
      ly->plotflag = row.plottable ? 1 : 0;
      ly->linewt = LineweightDwgIndexFromMm(row.lineweightMm, /*layerRow=*/true);
      ly->flag0 = static_cast<BITCODE_BS>((row.frozen ? 1 : 0) | (row.on ? 0 : 2) |
                                         (row.locked ? 8 : 0) | (row.plottable ? 16 : 0) |
                                         static_cast<BITCODE_BS>((ly->linewt & 0x1F) << 5));
      if (Dwg_Object* lt = EnsureLtype(row.linetype))
        ly->ltype = Ref(lt);
      if (Dwg_Object* plotStyle = EnsurePlotStyle(row.plotStyleName))
        ly->plotstyle = Ref(plotStyle);
      layers[LowerAscii(row.name)] = ly->parent->objid;
    }
  }

  // REQ-044 / REQ-170, issue #604: the STYLE table (TEXT/MTEXT's font, height, oblique angle),
  // same shape as BuildLayerTable above. "Standard" is skipped: dwg_new_Document already creates
  // it (TEXTSTYLE header var points at it, and dwg_add_TEXT/MTEXT/ATTDEF/ATTRIB default `style`
  // to it), so adding it again would be a second, conflicting STYLE named "Standard".
  void BuildStyleTable(const AppCommandState& st, float modelUnitsPerPlottedInch) {
    for (const TextStyle& ts : st.drawing.textStyles) {
      if (ts.name.empty()) continue;
      Dwg_Object_STYLE* sy = nullptr;
      if (BITCODE_H existing = dwg_find_tablehandle(dwg, ts.name.c_str(), "STYLE")) {
        Dwg_Object* object = dwg_resolve_handle_silent(dwg, existing->absolute_ref);
        if (object != nullptr && object->fixedtype == DWG_TYPE_STYLE && object->tio.object != nullptr)
          sy = object->tio.object->tio.STYLE;
      }
      if (sy == nullptr) sy = dwg_add_STYLE(dwg, ts.name.c_str());
      if (sy == nullptr || sy->parent == nullptr) continue;
      const bool annotative = StyleFlag(ts.props, "annotative");
      sy->text_size = static_cast<double>(ts.heightInches) * (annotative ? 1.0 : std::max(modelUnitsPerPlottedInch, 1.e-6f));
      if (annotative) WriteAnnotativeStyleEed(dwg, sy->parent);
      sy->generation = static_cast<BITCODE_RC>((StyleFlag(ts.props, "backwards") ? 2 : 0) | (StyleFlag(ts.props, "upsideDown") ? 4 : 0));
      sy->is_vertical = StyleFlag(ts.props, "vertical");
      if (StyleFlag(ts.props, "useBigFont")) sy->bigfont_file = dwg_add_u8_input(dwg, StyleProperty(ts.props, "bigFont").c_str());
      sy->width_factor = std::clamp(static_cast<double>(ts.widthFactor), 0.01, 100.0);
      sy->oblique_angle = static_cast<double>(ts.obliqueDeg) * (kPi / 180.0);
      // fontFamily empty = app default (romans.shx), same convention TextStyle.hpp documents.
      sy->font_file = dwg_add_u8_input(dwg, ts.fontFamily.empty() ? "romans.shx" : ts.fontFamily.c_str());
      styles[LowerAscii(ts.name)] = sy->parent->objid;
      if (ts.name == st.drawing.activeTextStyleName)
        dwg->header_vars.TEXTSTYLE = dwg_add_handleref(dwg, 5, dwg_obj_generic_handlevalue(sy), nullptr);
    }
  }

  void BuildDimensionStyleTable(const AppCommandState& st, float modelUnitsPerPlottedInch) {
    const auto& named = st.drawing.dimensionStyles.empty() ? DimensionStyles::DefaultStyles() : st.drawing.dimensionStyles;
    for (const DimensionStyle& style : named) {
      if (style.name.empty()) continue;
      Dwg_Object_DIMSTYLE* ds = EnsureDimStyleNamed(dwg, style.name);
      if (!ds) continue;
      const bool annotative = StyleFlag(style.props, "annotative");
      const double mup = annotative ? 1.0 : std::max(modelUnitsPerPlottedInch, 1.e-6f);
      if (annotative) WriteAnnotativeStyleEed(dwg, ds->parent);
      ds->DIMTXT = static_cast<double>(style.textSizeInches) * mup;
      ds->DIMASZ = static_cast<double>(style.arrowSizeInches) * mup;
      ds->DIMDEC = static_cast<BITCODE_BS>(std::clamp(style.unitPrecision, 0, 8));
      ds->DIMSCALE = 1.0;
      ds->DIMLUNIT = static_cast<BITCODE_BS>(style.unitFormat == DimUnitFormat::Architectural ? 4 :
                                             style.unitFormat == DimUnitFormat::Engineering ? 3 :
                                             style.unitFormat == DimUnitFormat::Fractional ? 5 : 2);
      ds->DIMLFAC = style.unitScale;
      ds->DIMBLK_T = dwg_add_u8_input(dwg, DimArrowBlockName(style.arrowType));
      DimStyleSetCmc(&ds->DIMCLRD, style.dimLineColor, useTrueColor);
      DimStyleSetCmc(&ds->DIMCLRE, style.extLineColor, useTrueColor);
      DimStyleSetCmc(&ds->DIMCLRT, style.textColor, useTrueColor);
      if (!style.textFont.empty()) {
        if (BITCODE_H textStyle = dwg_find_tablehandle(dwg, style.textFont.c_str(), "STYLE"))
          ds->DIMTXSTY = dwg_add_handleref(dwg, 5, textStyle->absolute_ref, nullptr);
      }
      if (Dwg_Object* lt = EnsureLtype(style.dimLineType))
        ds->DIMLTYPE = dwg_add_handleref(dwg, 5, dwg_obj_generic_handlevalue(lt), nullptr);
      if (Dwg_Object* lt = EnsureLtype(style.extLineType)) {
        ds->DIMLTEX1 = dwg_add_handleref(dwg, 5, dwg_obj_generic_handlevalue(lt), nullptr);
        ds->DIMLTEX2 = dwg_add_handleref(dwg, 5, dwg_obj_generic_handlevalue(lt), nullptr);
      }
      if (style.props.count("extendBeyondTicks")) ds->DIMDLE = StyleNumber(style.props, "extendBeyondTicks", ds->DIMDLE / mup) * mup;
      if (style.props.count("baselineSpacing")) ds->DIMDLI = StyleNumber(style.props, "baselineSpacing", ds->DIMDLI / mup) * mup;
      if (style.props.count("extendBeyondDimLines")) ds->DIMEXE = StyleNumber(style.props, "extendBeyondDimLines", ds->DIMEXE / mup) * mup;
      if (style.props.count("offsetFromOrigin")) ds->DIMEXO = StyleNumber(style.props, "offsetFromOrigin", ds->DIMEXO / mup) * mup;
      if (style.props.count("fixedLengthExtValue")) ds->DIMFXL = StyleNumber(style.props, "fixedLengthExtValue", ds->DIMFXL / mup) * mup;
      if (style.props.count("textOffset")) ds->DIMGAP = StyleNumber(style.props, "textOffset", ds->DIMGAP / mup) * mup;
      if (style.props.count("roundOff")) ds->DIMRND = StyleNumber(style.props, "roundOff", ds->DIMRND);
      if (style.props.count("fractionHeightScale")) ds->DIMTFAC = StyleNumber(style.props, "fractionHeightScale", ds->DIMTFAC);
      if (style.props.count("overallScale")) ds->DIMSCALE = StyleNumber(style.props, "overallScale", ds->DIMSCALE);
      if (style.props.count("altMultiplier")) ds->DIMALTF = StyleNumber(style.props, "altMultiplier", ds->DIMALTF);
      if (style.props.count("altRound")) ds->DIMALTRND = StyleNumber(style.props, "altRound", ds->DIMALTRND);
      if (style.props.count("tolUpper")) ds->DIMTP = StyleNumber(style.props, "tolUpper", ds->DIMTP);
      if (style.props.count("tolLower")) ds->DIMTM = StyleNumber(style.props, "tolLower", ds->DIMTM);
      if (style.props.count("tolScaling")) ds->DIMTFAC = StyleNumber(style.props, "tolScaling", ds->DIMTFAC);
      if (style.props.count("subUnitsFactor")) ds->DIMMZF = StyleNumber(style.props, "subUnitsFactor", ds->DIMMZF);
      if (style.props.count("altSubUnitsFactor")) ds->DIMALTMZF = StyleNumber(style.props, "altSubUnitsFactor", ds->DIMALTMZF);
      if (style.props.count("suppressExt1")) ds->DIMSE1 = StyleFlag(style.props, "suppressExt1");
      if (style.props.count("suppressExt2")) ds->DIMSE2 = StyleFlag(style.props, "suppressExt2");
      if (style.props.count("suppressDim1")) ds->DIMSD1 = StyleFlag(style.props, "suppressDim1");
      if (style.props.count("suppressDim2")) ds->DIMSD2 = StyleFlag(style.props, "suppressDim2");
      if (style.props.count("fixedLengthExt")) ds->DIMFXLON = StyleFlag(style.props, "fixedLengthExt");
      if (style.props.count("suppressArrowsNoFit")) ds->DIMSOXD = StyleFlag(style.props, "suppressArrowsNoFit");
      if (style.props.count("placeTextManually")) ds->DIMUPT = StyleFlag(style.props, "placeTextManually");
      if (style.props.count("drawDimLineBetween")) ds->DIMTOFL = StyleFlag(style.props, "drawDimLineBetween");
      if (style.props.count("altEnabled")) ds->DIMALT = StyleFlag(style.props, "altEnabled");
      if (style.props.count("textHorizontal")) ds->DIMJUST = static_cast<BITCODE_BS>(StyleOptionIndex({"Centered", "At Ext Line 1", "At Ext Line 2", "Over Ext Line 1", "Over Ext Line 2"}, StyleProperty(style.props, "textHorizontal")));
      if (style.props.count("fractionFormat")) ds->DIMFRAC = static_cast<BITCODE_BS>(StyleOptionIndex({"Horizontal", "Diagonal", "Not stacked"}, StyleProperty(style.props, "fractionFormat")));
      if (style.props.count("arcSymbol")) ds->DIMARCSYM = static_cast<BITCODE_BS>(StyleOptionIndex({"Preceding dimension text", "Above dimension text", "None"}, StyleProperty(style.props, "arcSymbol")));
      if (style.props.count("angularFormat")) ds->DIMAUNIT = static_cast<BITCODE_BS>(StyleOptionIndex({"Decimal Degrees", "Degrees Minutes Seconds", "Gradians", "Radians", "Surveyor's Units"}, StyleProperty(style.props, "angularFormat")));
      if (style.props.count("angularPrecision")) ds->DIMADEC = static_cast<BITCODE_BS>(StyleAngularPrecisionValue(StyleProperty(style.props, "angularPrecision")));
      if (style.props.count("angZeroLeading")) ds->DIMAZIN = static_cast<BITCODE_BS>((ds->DIMAZIN & ~1) | (StyleFlag(style.props, "angZeroLeading") ? 1 : 0));
      if (style.props.count("angZeroTrailing")) ds->DIMAZIN = static_cast<BITCODE_BS>((ds->DIMAZIN & ~2) | (StyleFlag(style.props, "angZeroTrailing") ? 2 : 0));
      if (style.props.count("textPlacementFit")) ds->DIMTMOVE = static_cast<BITCODE_BS>(StyleOptionIndex({"Beside the dimension line", "Over dimension line, with leader", "Over dimension line, without leader"}, StyleProperty(style.props, "textPlacementFit")));
      if (style.props.count("tolVertical")) ds->DIMTOLJ = static_cast<BITCODE_BS>(StyleOptionIndex({"Bottom", "Middle", "Top"}, StyleProperty(style.props, "tolVertical")));
      if (StyleFlag(style.props, "drawFrame")) ds->DIMGAP = -std::abs(ds->DIMGAP);
      if (style.props.count("textFill")) {
        const auto fill = StyleProperty(style.props, "textFill");
        ds->DIMTFILL = fill == "None" ? 0 : 2;
        if (ds->DIMTFILL) DimStyleSetCmc(&ds->DIMTFILLCLR, fill, useTrueColor);
      }
      ds->DIMTAD = style.textAlign == DimTextAlign::Above ? 1 : style.textAlign == DimTextAlign::Beside ? 2 : 0;
      if (style.props.count("viewDirection")) ds->DIMTXTDIRECTION = StyleProperty(style.props, "viewDirection") == "Right-to-Left";
      if (style.props.count("textAlignment")) {
        ds->DIMTIH = StyleProperty(style.props, "textAlignment") == "Horizontal";
        ds->DIMTOH = StyleProperty(style.props, "textAlignment") != "Aligned with dimension line";
      }
      if (style.props.count("fitOption")) {
        const auto option = StyleProperty(style.props, "fitOption");
        ds->DIMTIX = option == "Always keep text between ext lines";
        ds->DIMATFIT = static_cast<BITCODE_BS>(StyleOptionIndex({"Both text and arrows", "Arrows", "Text", "Either text or arrows (best fit)"}, option));
      }
      if (style.props.count("tolMethod")) {
        const auto method = StyleProperty(style.props, "tolMethod");
        ds->DIMTOL = method == "Symmetrical" || method == "Deviation";
        ds->DIMLIM = method == "Limits";
        if (method == "Symmetrical") ds->DIMTM = ds->DIMTP;
      }
      if (style.props.count("tolPrecision")) ds->DIMTDEC = static_cast<BITCODE_BS>(StylePrecision(StyleProperty(style.props, "tolPrecision")));
      if (style.props.count("altPrecision")) ds->DIMALTD = static_cast<BITCODE_BS>(StylePrecision(StyleProperty(style.props, "altPrecision")));
      if (style.props.count("altTolPrecision")) ds->DIMALTTD = static_cast<BITCODE_BS>(StylePrecision(StyleProperty(style.props, "altTolPrecision")));
      if (style.props.count("altFormat")) {
        const auto format = StyleProperty(style.props, "altFormat");
        ds->DIMALTU = format == "Engineering" ? 3 : format == "Architectural" ? 4 : format == "Fractional" ? 5 : 2;
      }
      if (style.props.count("altPrefix") || style.props.count("altSuffix")) {
        const auto post = StyleProperty(style.props, "altPrefix") + "[]" + StyleProperty(style.props, "altSuffix");
        ds->DIMAPOST = dwg_add_u8_input(dwg, post.c_str());
      }
      if (style.props.count("subUnitSuffix")) ds->DIMMZS = dwg_add_u8_input(dwg, StyleProperty(style.props, "subUnitSuffix").c_str());
      if (style.props.count("altSubUnitSuffix")) ds->DIMALTMZS = dwg_add_u8_input(dwg, StyleProperty(style.props, "altSubUnitSuffix").c_str());
      if (style.props.count("dimLineWeight")) ds->DIMLWD = static_cast<BITCODE_BSd>(StyleWeight(StyleProperty(style.props, "dimLineWeight")));
      if (style.props.count("extLineWeight")) ds->DIMLWE = static_cast<BITCODE_BSd>(StyleWeight(StyleProperty(style.props, "extLineWeight")));
      if (style.props.count("centerMark")) ds->DIMCEN = StyleProperty(style.props, "centerMark") == "None" ? 0 :
          StyleNumber(style.props, "centerMarkSize", .09) * mup * (StyleProperty(style.props, "centerMark") == "Line" ? -1 : 1);
      if (style.props.count("decimalSeparator")) ds->DIMDSEP = StyleProperty(style.props, "decimalSeparator").find("Comma") != std::string::npos ? ',' :
          StyleProperty(style.props, "decimalSeparator").find("Space") != std::string::npos ? ' ' : '.';
      const std::string prefix = StyleProperty(style.props, "prefix");
      if (!prefix.empty() || !style.unitSuffix.empty()) {
        const std::string post = style.unitSuffix.find("<>") != std::string::npos ? style.unitSuffix : prefix + "<>" + style.unitSuffix;
        ds->DIMPOST = dwg_add_u8_input(dwg, post.c_str());
      }
      if (style.props.count("extLineType2")) if (Dwg_Object* lt = EnsureLtype(StyleProperty(style.props, "extLineType2")))
        ds->DIMLTEX2 = dwg_add_handleref(dwg, 5, dwg_obj_generic_handlevalue(lt), nullptr);
      if (style.props.count("zeroLeading")) ds->DIMZIN = static_cast<BITCODE_BS>((ds->DIMZIN & ~4) | (StyleFlag(style.props, "zeroLeading") ? 4 : 0));
      if (style.props.count("zeroTrailing")) ds->DIMZIN = static_cast<BITCODE_BS>((ds->DIMZIN & ~8) | (StyleFlag(style.props, "zeroTrailing") ? 8 : 0));
      if (style.props.count("altZeroLeading")) ds->DIMALTZ = static_cast<BITCODE_BS>((ds->DIMALTZ & ~4) | (StyleFlag(style.props, "altZeroLeading") ? 4 : 0));
      if (style.props.count("altZeroTrailing")) ds->DIMALTZ = static_cast<BITCODE_BS>((ds->DIMALTZ & ~8) | (StyleFlag(style.props, "altZeroTrailing") ? 8 : 0));
      if (style.props.count("tolZeroLeading")) ds->DIMTZIN = static_cast<BITCODE_BS>((ds->DIMTZIN & ~4) | (StyleFlag(style.props, "tolZeroLeading") ? 4 : 0));
      if (style.props.count("tolZeroTrailing")) ds->DIMTZIN = static_cast<BITCODE_BS>((ds->DIMTZIN & ~8) | (StyleFlag(style.props, "tolZeroTrailing") ? 8 : 0));
      if (style.props.count("altTolZeroLeading")) ds->DIMALTTZ = static_cast<BITCODE_BS>((ds->DIMALTTZ & ~4) | (StyleFlag(style.props, "altTolZeroLeading") ? 4 : 0));
      if (style.props.count("altTolZeroTrailing")) ds->DIMALTTZ = static_cast<BITCODE_BS>((ds->DIMALTTZ & ~8) | (StyleFlag(style.props, "altTolZeroTrailing") ? 8 : 0));
      const auto exportFeetZeros = [&](const char* key, BITCODE_BS& value) {
        if (!style.props.count(std::string(key) + "Feet") && !style.props.count(std::string(key) + "Inches")) return;
        const bool feet = StyleFlag(style.props, std::string(key) + "Feet"), inches = StyleFlag(style.props, std::string(key) + "Inches");
        value = static_cast<BITCODE_BS>((value & ~3) | (feet ? (inches ? 0 : 3) : (inches ? 2 : 1)));
      };
      exportFeetZeros("zero", ds->DIMZIN); exportFeetZeros("altZero", ds->DIMALTZ);
      exportFeetZeros("tolZero", ds->DIMTZIN); exportFeetZeros("altTolZero", ds->DIMALTTZ);
      if (style.name == st.drawing.activeDimensionStyle.name && ds->parent != nullptr)
        dwg->header_vars.DIMSTYLE = dwg_add_handleref(dwg, 5, dwg_obj_generic_handlevalue(ds), nullptr);
    }
  }

  void BuildMleaderStyleTable(const AppCommandState& st, float modelUnitsPerPlottedInch) {
    const auto& named = st.drawing.multileaderStyles.empty() ? MultileaderStyles::DefaultStyles() : st.drawing.multileaderStyles;
    for (const MultileaderStyle& style : named) {
      if (style.name.empty()) continue;
      const double mup = style.annotativeDefault ? 1.0 : std::max<double>(modelUnitsPerPlottedInch, 1.e-6);
      Dwg_Object_MLEADERSTYLE* record = nullptr;
      BITCODE_H existing = dwg_find_tablehandle(dwg, style.name.c_str(), "MLEADERSTYLE");
      if (existing != nullptr) {
        Dwg_Object* object = dwg_resolve_handle_silent(dwg, existing->absolute_ref);
        if (object != nullptr && object->fixedtype == DWG_TYPE_MLEADERSTYLE && object->tio.object != nullptr)
          record = object->tio.object->tio.MLEADERSTYLE;
      }
      if (record == nullptr) record = dwg_add_MLEADERSTYLE(dwg, style.name.c_str());
      if (record == nullptr || record->parent == nullptr) continue;
      record->arrow_head_size = static_cast<double>(style.arrowSizeInches) * mup;
      record->landing_gap = static_cast<double>(style.landingGapInches) * mup;
      record->text_height = static_cast<double>(style.textSizeInches) * mup;
      record->is_annotative = style.annotativeDefault ? 1 : 0;
      if (style.props.count("landingLength")) record->landing_dist = StyleNumber(style.props, "landingLength", record->landing_dist / mup) * mup;
      if (style.props.count("breakSize")) record->break_size = StyleNumber(style.props, "breakSize", record->break_size / mup) * mup;
      const auto angleConstraint = [&](const char* key) {
        const std::string value = StyleProperty(style.props, key);
        return value == "Horizontal" ? 12.0 : value == "Any angle" ? 0.0 : std::strtod(value.c_str(), nullptr) / 15.0;
      };
      if (style.props.count("firstAngle")) record->first_seg_angle = angleConstraint("firstAngle");
      if (style.props.count("secondAngle")) record->second_seg_angle = angleConstraint("secondAngle");
      if (style.props.count("maxPoints")) record->max_points = static_cast<BITCODE_BL>(StyleNumber(style.props, "maxPoints", record->max_points));
      if (style.props.count("overallScale")) record->scale = (StyleNumber(style.props, "overallScale", record->scale));
      if (style.props.count("blockScale")) record->block_scale.x = (StyleNumber(style.props, "blockScale", record->block_scale.x));
      if (style.props.count("landingEnabled")) record->has_landing = StyleFlag(style.props, "landingEnabled");
      if (style.props.count("doglegEnabled")) record->has_dogleg = StyleFlag(style.props, "doglegEnabled");
      if (style.props.count("alwaysLeft")) record->text_always_left = StyleFlag(style.props, "alwaysLeft");
      if (style.props.count("textFrame")) record->has_text_frame = StyleFlag(style.props, "textFrame");
      if (style.props.count("extendToText")) record->text_extended = StyleFlag(style.props, "extendToText");
      if (style.props.count("leaderType")) record->type = static_cast<BITCODE_BS>(StyleOptionIndex({"None", "Straight", "Spline"}, StyleProperty(style.props, "leaderType")));
      if (style.props.count("contentType")) record->content_type = static_cast<BITCODE_BS>(StyleOptionIndex({"None", "Block", "Mtext"}, StyleProperty(style.props, "contentType")));
      if (style.props.count("textAngle")) record->text_angle_type = static_cast<BITCODE_BS>(StyleOptionIndex({"As inserted", "Keep horizontal", "Always right reading"}, StyleProperty(style.props, "textAngle")));
      if (style.props.count("attachmentDirection")) record->attach_dir = static_cast<BITCODE_BS>(StyleOptionIndex({"Horizontal", "Vertical"}, StyleProperty(style.props, "attachmentDirection")));
      if (style.props.count("blockAttachment")) record->block_connection = static_cast<BITCODE_BS>(StyleOptionIndex({"Center extents", "Insertion point"}, StyleProperty(style.props, "blockAttachment")));
      if (style.props.count("leftAttachment")) record->attach_left = static_cast<BITCODE_BS>(StyleOptionIndex({"Top of top line", "Middle of top line", "Middle of text", "Middle of bottom line", "Bottom of bottom line", "Underline bottom line", "Underline top line", "Bottom of top line", "Underline all lines", "Center", "Lined center"}, StyleProperty(style.props, "leftAttachment")));
      if (style.props.count("rightAttachment")) record->attach_right = static_cast<BITCODE_BS>(StyleOptionIndex({"Top of top line", "Middle of top line", "Middle of text", "Middle of bottom line", "Bottom of bottom line", "Underline bottom line", "Underline top line", "Bottom of top line", "Underline all lines", "Center", "Lined center"}, StyleProperty(style.props, "rightAttachment")));
      if (style.props.count("leaderColor")) DimStyleSetCmc(&record->line_color, StyleProperty(style.props, "leaderColor"), useTrueColor);
      if (style.props.count("textColor")) DimStyleSetCmc(&record->text_color, StyleProperty(style.props, "textColor"), useTrueColor);
      if (style.props.count("blockColor")) DimStyleSetCmc(&record->block_color, StyleProperty(style.props, "blockColor"), useTrueColor);
      if (style.props.count("blockScale")) { record->block_scale.y = record->block_scale.z = record->block_scale.x; record->use_block_scale = 1; }
      if (style.props.count("defaultText")) record->text_default = dwg_add_u8_input(dwg, StyleProperty(style.props, "defaultText").c_str());
      if (style.props.count("leaderLineweight")) record->linewt = StyleWeight(StyleProperty(style.props, "leaderLineweight"));
      if (style.props.count("leaderLinetype")) if (Dwg_Object* lt = EnsureLtype(StyleProperty(style.props, "leaderLinetype")))
        record->line_type = dwg_add_handleref(dwg, 5, dwg_obj_generic_handlevalue(lt), nullptr);
      if (style.props.count("blockName")) if (BITCODE_H block = dwg_find_tablehandle(dwg, StyleProperty(style.props, "blockName").c_str(), "BLOCK"))
        record->block = dwg_add_handleref(dwg, 5, block->absolute_ref, nullptr);

      if (!style.textFont.empty()) {
        if (BITCODE_H textStyle = dwg_find_tablehandle(dwg, style.textFont.c_str(), "STYLE"))
          record->text_style = dwg_add_handleref(dwg, 5, textStyle->absolute_ref, nullptr);
      }
      mleaderStyles[LowerAscii(style.name)] = record->parent->objid;
    }
  }

  void BuildTableStyleTable(const AppCommandState& state, double unitsPerInch) {
    if (dwg->header.version < R_2004) return;
    const double mup = std::max<double>(unitsPerInch, 1.e-6);
    const std::initializer_list<const char*> alignments = {"Top Left", "Top Center", "Top Right", "Middle Left", "Middle Center", "Middle Right", "Bottom Left", "Bottom Center", "Bottom Right"};
    for (const auto& style : state.drawing.tableStyles) {
      if (style.name.empty()) continue;
      Dwg_Object_TABLESTYLE* record = nullptr;
      if (BITCODE_H dictRef = dwg_find_dictionary(dwg, "ACAD_TABLESTYLE")) {
        if (BITCODE_H existingRef = dwg_find_dicthandle(dwg, dictRef, style.name.c_str())) {
          Dwg_Object* obj = dwg_resolve_handle_silent(dwg, existingRef->absolute_ref);
          if (obj != nullptr && obj->fixedtype == DWG_TYPE_TABLESTYLE && obj->tio.object != nullptr)
            record = obj->tio.object->tio.TABLESTYLE;
        }
      }
      if (record == nullptr) record = dwg_add_TABLESTYLE(dwg, style.name.c_str());
      if (!record) continue;
      record->flow_direction = StyleProperty(style.props, "direction", "Down") == "Up" ? 1 : 0;
      record->horiz_cell_margin = StyleNumber(style.props, "Data.horizontalMargin", .06) * mup;
      record->vert_cell_margin = StyleNumber(style.props, "Data.verticalMargin", .06) * mup;
      record->is_header_suppressed = !style.headerRow;
      if (dwg->header.version >= R_2010) {
        auto& base = record->sty.cellstyle;
        base.property_override_flags = record->flow_direction ? 0x10000 : 0;
        base.horiz_margin = base.right_margin = record->horiz_cell_margin;
        base.vert_margin = base.bottom_margin = record->vert_cell_margin;
        for (unsigned i = 0; i < record->numoverrides; ++i) {
          auto& cell = record->overrides[i].cellstyle;
          const std::string kind = i == 0 ? "Title" : i == 1 ? "Header" : "Data";
          const double height = i == 0 ? style.titleTextHeightInches : i == 1 ? style.headerTextHeightInches : style.textHeightInches;
          const auto& font = i == 0 ? style.titleTextStyleName : i == 1 ? style.headerTextStyleName : style.textStyleName;
          const auto& color = i == 0 ? style.titleTextColor : i == 1 ? style.headerTextColor : style.dataTextColor;
          auto& format = cell.content_format;
          format.text_height = StyleNumber(style.props, kind + ".textHeight", height) * mup;
          format.cell_alignment = StyleOptionIndex(alignments, StyleProperty(style.props, kind + ".alignment", "Middle Center")) + 1;
          format.rotation = StyleNumber(style.props, kind + ".textAngle", 0) * kPi / 180.0;
          if (auto reference = dwg_find_tablehandle(dwg, font.empty() ? "Standard" : font.c_str(), "STYLE"))
            format.text_style = dwg_add_handleref(dwg, 3, reference->absolute_ref, nullptr);
          DimStyleSetCmc(&format.content_color, StyleProperty(style.props, kind + ".textColor", color.empty() ? "ByLayer" : color), useTrueColor);
          cell.margin_override_flags = 1;
          cell.horiz_margin = cell.right_margin = StyleNumber(style.props, kind + ".horizontalMargin", .06) * mup;
          cell.vert_margin = cell.bottom_margin = StyleNumber(style.props, kind + ".verticalMargin", .06) * mup;
          cell.merge_flags = StyleFlag(style.props, kind + ".merge", i == 0) ? 0x8000 : 0;
          const auto fill = StyleProperty(style.props, kind + ".fillColor", "None");
          if (fill == "None") { cell.bg_color.method = DWG_COLOR_METHOD_NONE; cell.bg_color.rgb = 0xc8000000; }
          else DimStyleSetCmc(&cell.bg_color, fill, useTrueColor);
          for (unsigned b = 0; b < cell.num_borders; ++b) {
            auto& border = cell.borders[b];
            border.linewt = StyleWeight(StyleProperty(style.props, kind + ".borderWeight", "ByLayer"));
            border.visible = StyleFlag(style.props, kind + ".bordersVisible", true) ? 0 : 1;
            border.border_type = StyleFlag(style.props, kind + ".doubleLine") ? 2 : 1;
            border.double_line_spacing = StyleNumber(style.props, kind + ".doubleSpacing", .06) * mup;
            DimStyleSetCmc(&border.color, StyleProperty(style.props, kind + ".borderColor", style.gridLineColor.empty() ? "ByLayer" : style.gridLineColor), useTrueColor);
            if (auto* linetype = EnsureLtype(StyleProperty(style.props, kind + ".borderType", "ByLayer")))
              border.ltype = dwg_add_handleref(dwg, 3, dwg_obj_generic_handlevalue(linetype), nullptr);
          }
        }
      } else if (record->rowstyles) {
        for (unsigned i = 0; i < 3; ++i) {
          auto& row = record->rowstyles[i];
          const std::string kind = i == 0 ? "Data" : i == 1 ? "Title" : "Header";
          row.text_height = StyleNumber(style.props, kind + ".textHeight", i == 0 ? style.textHeightInches : i == 1 ? style.titleTextHeightInches : style.headerTextHeightInches) * mup;
          row.text_alignment = static_cast<BITCODE_BS>(StyleOptionIndex(alignments, StyleProperty(style.props, kind + ".alignment", "Middle Center")) + 1);
          DimStyleSetCmc(&row.text_color, StyleProperty(style.props, kind + ".textColor", "ByLayer"), useTrueColor);
          const auto fill = StyleProperty(style.props, kind + ".fillColor", "None");
          row.has_bgcolor = fill != "None";
          if (row.has_bgcolor) DimStyleSetCmc(&row.fill_color, fill, useTrueColor);
          for (unsigned b = 0; b < row.num_borders; ++b) {
            row.borders[b].linewt = static_cast<BITCODE_BSd>(StyleWeight(StyleProperty(style.props, kind + ".borderWeight", "ByLayer")));
            row.borders[b].visible = StyleFlag(style.props, kind + ".bordersVisible", true);
            DimStyleSetCmc(&row.borders[b].color, StyleProperty(style.props, kind + ".borderColor", "ByLayer"), useTrueColor);
          }
        }
      }
    }
  }

  BITCODE_BL MleaderStyleObjId(const std::string& name) const {
    const auto it = mleaderStyles.find(LowerAscii(name.empty() ? "Standard" : name));
    return it == mleaderStyles.end() ? static_cast<BITCODE_BL>(-1) : it->second;
  }

  // Returns the STYLE table objid for `name`, or -1 (meaning "leave the entity's default alone" —
  // dwg_add_TEXT/MTEXT already points it at Standard) when the name is empty, "Standard", or not
  // in the table (e.g. an annotation referencing a style that was since deleted).
  BITCODE_BL StyleObjId(const std::string& name) const {
    if (name.empty() || LowerAscii(name) == "standard")
      return static_cast<BITCODE_BL>(-1);
    auto it = styles.find(LowerAscii(name));
    return it != styles.end() ? it->second : static_cast<BITCODE_BL>(-1);
  }

  void Apply(Dwg_Object_Entity* ent, const EntityAttributes& a) {
    if (ent == nullptr)
      return;
    if (!a.layer.empty() && LowerAscii(a.layer) != "0") {
      auto it = layers.find(LowerAscii(a.layer));
      if (it != layers.end())
        ent->layer = RefObjId(it->second);
    }
    SetEntityColorFromStorage(&ent->color, a.color, useTrueColor);
    if (useTrueColor)
      ApplyEntityTransparency(&ent->color, a.transparency);
    if (Dwg_Object* lt = EnsureLtype(a.linetype)) {
      ent->ltype = Ref(lt);
      ent->ltype_flags = 3;  // has explicit handle
    }
    ent->linewt = LineweightDwgIndexFromMm(a.lineweightMm, /*layerRow=*/false);
    if (a.plotStyleName.empty() || LowerAscii(a.plotStyleName) == "bylayer") {
      ent->plotstyle_flags = 0;
      ent->plotstyle = nullptr;
    } else if (a.plotStyleName == "ByBlock") {
      ent->plotstyle_flags = 1;
      ent->plotstyle = nullptr;
    } else if (Dwg_Object* plotStyle = EnsurePlotStyle(a.plotStyleName)) {
      ent->plotstyle_flags = 3;
      ent->plotstyle = Ref(plotStyle);
    }
  }
};

// AutoCAD uses an extension dictionary owned by a LAYER for its native per-viewport
// color override XRECORD. Both the scale record on a VIEWPORT and this record use this
// ownership shape, so keep the DWG object/link setup in one place.
static Dwg_Object_DICTIONARY* EnsureExtensionDictionary(Dwg_Data* dwg, BITCODE_BL ownerIndex) {
  if (dwg == nullptr || ownerIndex < 0 || static_cast<BITCODE_BL>(ownerIndex) >= dwg->num_objects)
    return nullptr;
  Dwg_Object* owner = &dwg->object[ownerIndex];
  BITCODE_H xdic = owner->supertype == DWG_SUPERTYPE_ENTITY && owner->tio.entity != nullptr
                       ? owner->tio.entity->xdicobjhandle
                       : owner->tio.object != nullptr ? owner->tio.object->xdicobjhandle : nullptr;
  if (xdic != nullptr) {
    Dwg_Object* dictObj = dwg_resolve_handle_silent(dwg, xdic->absolute_ref);
    if (dictObj != nullptr && dictObj->fixedtype == DWG_TYPE_DICTIONARY && dictObj->tio.object != nullptr)
      return dictObj->tio.object->tio.DICTIONARY;
  }

  Dwg_Object_DICTIONARY* dict = dwg_add_DICTIONARY(dwg, nullptr, nullptr, 0);
  int error = 0;
  Dwg_Object* dictObj = dict != nullptr ? dwg_obj_generic_to_object(dict, &error) : nullptr;
  owner = &dwg->object[ownerIndex];  // adding the dictionary can move dwg->object[]
  if (dictObj == nullptr || error != 0 || owner->handle.value == 0)
    return nullptr;
  const BITCODE_HV ownerHandle = owner->handle.value;
  dictObj->tio.object->ownerhandle = dwg_add_handleref(dwg, 4, ownerHandle, nullptr);
  dictObj->tio.object->num_reactors = 1;
  dictObj->tio.object->reactors = static_cast<BITCODE_H*>(std::calloc(1, sizeof(BITCODE_H)));
  if (dictObj->tio.object->reactors != nullptr)
    dictObj->tio.object->reactors[0] = dwg_add_handleref(dwg, 4, ownerHandle, nullptr);
  const BITCODE_HV dictHandle = dictObj->handle.value;
  if (owner->supertype == DWG_SUPERTYPE_ENTITY && owner->tio.entity != nullptr) {
    owner->tio.entity->xdicobjhandle = dwg_add_handleref(dwg, 3, dictHandle, nullptr);
    owner->tio.entity->is_xdic_missing = 0;
  } else if (owner->tio.object != nullptr) {
    owner->tio.object->xdicobjhandle = dwg_add_handleref(dwg, 3, dictHandle, nullptr);
    owner->tio.object->is_xdic_missing = 0;
  }
  dict->is_hardowner = 1;
  return dict;
}

/// Adds `layerName` to the DWG's layer table when the drawing's own table does not have it (white, continuous), so
/// an entity on it keeps its layer instead of falling back to "0". False when the layer cannot be added.
static bool EnsureExportLayer(TableWriter& tw, const std::string& layerName) {
  assert(tw.dwg != nullptr);
  assert(!layerName.empty());
  if (tw.dwg == nullptr || layerName.empty()) return false;
  const std::string layerKey = LowerAscii(layerName);
  if (tw.layers.find(layerKey) != tw.layers.end()) return true;
  if (BITCODE_H existingRef = dwg_find_tablehandle(tw.dwg, layerName.c_str(), "LAYER")) {
    Dwg_Object* object = dwg_resolve_handle_silent(tw.dwg, existingRef->absolute_ref);
    if (object != nullptr && object->fixedtype == DWG_TYPE_LAYER && object->tio.object != nullptr) {
      tw.layers[layerKey] = object->index;
      return true;
    }
  }
  Dwg_Object_LAYER* addedLayer = dwg_add_LAYER(tw.dwg, layerName.c_str());
  if (addedLayer == nullptr || addedLayer->parent == nullptr) return false;
  // AutoCAD treats ACI 0 as an invalid layer color.
  addedLayer->color.index = 7;
  addedLayer->color.method = DWG_COLOR_METHOD_ACI;
  addedLayer->color.rgb = 0xC2FFFFFFu;
  tw.layers[layerKey] = addedLayer->parent->objid;
  return true;
}

static bool AddNativeLayerViewportColor(TableWriter& tw, const std::string& layerName,
                                        BITCODE_HV viewportHandle, const std::string& colorStorage) {
  if (tw.dwg == nullptr || layerName.empty() || viewportHandle == 0)
    return false;
  // New layers need a valid base ACI even when the viewport override is the only source of color.
  if (!EnsureExportLayer(tw, layerName))
    return false;
  const auto layer = tw.layers.find(LowerAscii(layerName));
  Dwg_Object* layerObj = tw.ObjectAt(layer->second);
  if (layerObj == nullptr || layerObj->fixedtype != DWG_TYPE_LAYER)
    return false;
  Dwg_Object_DICTIONARY* dict = EnsureExtensionDictionary(tw.dwg, layerObj->index);
  if (dict == nullptr)
    return false;

  Dwg_Object_XRECORD* xr = nullptr;
  const BITCODE_BL count = dict->numitems;
  for (BITCODE_BL i = 0; i < count; ++i) {
    if (dict->texts[i] == nullptr || FromT(tw.dwg, dict->texts[i]) != "ADSK_XREC_LAYER_COLOR_OVR" ||
        dict->itemhandles[i] == nullptr)
      continue;
    Dwg_Object* xrObj = dwg_resolve_handle_silent(tw.dwg, dict->itemhandles[i]->absolute_ref);
    if (xrObj != nullptr && xrObj->fixedtype == DWG_TYPE_XRECORD && xrObj->tio.object != nullptr)
      xr = xrObj->tio.object->tio.XRECORD;
    break;
  }
  if (xr == nullptr)
    xr = dwg_add_XRECORD(dict, "ADSK_XREC_LAYER_COLOR_OVR");
  if (xr == nullptr || xr->parent == nullptr)
    return false;

  BITCODE_BL xrIndex = xr->parent->objid;
  const BITCODE_BL dictIndex = dict->parent->objid;
  const BITCODE_HV dictHandle = dictIndex >= 0 && static_cast<BITCODE_BL>(dictIndex) < tw.dwg->num_objects
                                    ? tw.dwg->object[dictIndex].handle.value : 0;
  if (dictHandle == 0)
    return false;
  Dwg_Object* xrObj = &tw.dwg->object[xrIndex];
  xrObj->tio.object->ownerhandle = dwg_add_handleref(tw.dwg, 4, dictHandle, nullptr);
  xrObj->tio.object->xdicobjhandle = dwg_add_handleref(tw.dwg, 3, 0, nullptr);
  if (xrObj->tio.object->num_reactors == 0) {
    xrObj->tio.object->num_reactors = 1;
    xrObj->tio.object->reactors = static_cast<BITCODE_H*>(std::calloc(1, sizeof(BITCODE_H)));
    if (xrObj->tio.object->reactors != nullptr)
      xrObj->tio.object->reactors[0] = dwg_add_handleref(tw.dwg, 4, dictHandle, nullptr);
  }

  uint32_t rgb = 0;
  if (!DxfColorStringToRgbPacked(colorStorage, &rgb))
    return false;
  xr = tw.dwg->object[xrIndex].tio.object->tio.XRECORD;
  const char* const open = "{ADSK_LYR_COLOR_OVERRIDE";
  const char* const close = "}";
  if (dwg_add_XRECORD_string(xr, 102, static_cast<BITCODE_BS>(std::strlen(open)), open) == nullptr)
    return false;
  Dwg_Handle viewportRef{};
  viewportRef.code = 4;
  viewportRef.value = viewportHandle;
  if (dwg_add_XRECORD_handle(xr, 335, viewportRef) == nullptr ||
      dwg_add_XRECORD_int32(xr, 420, static_cast<BITCODE_BL>(0xC3000000u | (rgb & 0xFFFFFFu))) == nullptr ||
      dwg_add_XRECORD_string(xr, 102, 1, close) == nullptr)
    return false;
  return true;
}

// REQ-170, issue #604: LibreDWG 0.13.4's pre-R2007 string writer (dwg_add_u8_input) does not
// encode non-ASCII UTF-8 as the `\U+XXXX` escape AutoCAD expects for an ANSI-codepage DWG (R2000
// is pre-R2007) — its own TODO for that is `#if 0`'d out and calls an internal function with no
// other caller anywhere in the library, so wiring it in untested is exactly the kind of risk that
// produced the D-2026-09-30-f crash. Degree and plus/minus, the two symbols survey text actually
// uses (bearings, tolerances), have had dedicated, codepage-independent AutoCAD control codes
// since R12 — `%%d` / `%%p` — that need no Unicode handling at all, so those two are substituted
// directly. Other non-ASCII characters (accents, non-Latin letters) are passed through as raw
// UTF-8 bytes and will still show as garbage in AutoCAD, unchanged from before this fix; full
// Unicode support is the deferred, harder half of issue #604's character fix.
std::string SanitizeDwgTextSymbols(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    const unsigned char c0 = static_cast<unsigned char>(s[i]);
    if (c0 == 0xC2 && i + 1 < s.size()) {
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      if (c1 == 0xB0) {  // U+00B0 DEGREE SIGN
        out += "%%d";
        i += 2;
        continue;
      }
      if (c1 == 0xB1) {  // U+00B1 PLUS-MINUS SIGN
        out += "%%p";
        i += 2;
        continue;
      }
    }
    out += s[i];
    ++i;
  }
  return out;
}

/// \p text as a DWG's MTEXT holds it. A DWG keeps a list's tab as the character itself; only DXF spells it ^I.
std::string DwgMtextWire(const std::string& text, const std::string& baseFont) {
  std::string wire = AcadMtextWireFromRich(SanitizeDwgTextSymbols(text), baseFont, 0.0);
  for (size_t at = 0; (at = wire.find("^I", at)) != std::string::npos; ++at)
    wire.replace(at, 2, "\t");
  return wire;
}

const EntityAttributes* AttrAt(const std::vector<EntityAttributes>& v, size_t i) {
  return i < v.size() ? &v[i] : nullptr;
}

// REQ-365 / D-2026-09-30-f / issue #605: the block name other programs see for a GoSurvey survey
// point. One shared definition (a marker circle plus NUMBER/DESCRIPTION attribute
// tags, the Civil 3D/Carlson PNEZD convention), one INSERT per point. GoSurvey's own reopen does
// not read this — it prefers the lossless ADR-044 trailer (DwgIo.cpp) — so this exists purely for
// AutoCAD/Civil 3D, which is why there is no XDATA identity to preserve here.
inline constexpr const char* kSurveyPointBlockName = "GOSURVEY_POINT";
