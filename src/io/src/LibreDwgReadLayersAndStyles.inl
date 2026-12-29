/// The transparency AutoCAD keeps in a layer's extended data; 0 when the layer has none.
float LayerTransparency01(Dwg_Data* dwg, const Dwg_Object_Object* layer) {
  const BITCODE_H app = dwg_find_tablehandle(dwg, kDxfLayerTransparencyApp, "APPID");
  if (app == nullptr || layer == nullptr || layer->eed == nullptr)
    return 0.f;
  bool ours = false;
  for (BITCODE_BL i = 0; i < layer->num_eed; ++i) {
    const Dwg_Eed& item = layer->eed[i];
    if (item.size != 0)  // the first item of an application's data; the ones after it have no size
      ours = item.handle.value == app->absolute_ref;
    if (ours && item.data != nullptr && item.data->code == 71)
      return std::max(0.f, DxfTransparency01From440(static_cast<int>(item.data->u.eed_71.rl)));
  }
  return 0.f;
}

void ImportLayers(AppCommandState& st, Dwg_Data* dwg, std::vector<std::string>& log) {
  st.drawing.drawingLayerTable = DefaultDrawingLayerTable();
  int imported = 0;
  int undecoded = 0;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_LAYER || o->tio.object == nullptr || o->tio.object->tio.LAYER == nullptr)
      continue;
    const Dwg_Object_LAYER* ly = o->tio.object->tio.LAYER;
    const std::string name = LayoutNameFromT(dwg, ly->name);
    if (name.empty()) {
      ++undecoded;
      continue;
    }
    CadLayerRow row{};
    row.name = name;
    row.on = ly->off == 0;
    row.frozen = ly->frozen != 0;
    row.locked = ly->locked != 0;
    row.plottable = dwg->header.version < R_2000 || ly->plotflag != 0;  // older files have no such flag
    row.color = ColorStorage(ly->color);
    row.plotStyleName = PlotStyleNameFromRef(dwg, ly->plotstyle);
    row.linetype = LayerLinetypeName(dwg, ly);
    row.lineweightMm = LineweightMmFromDwgIndex(ly->linewt);
    row.transparency = LayerTransparency01(dwg, o->tio.object);
    auto existing = std::find_if(st.drawing.drawingLayerTable.begin(), st.drawing.drawingLayerTable.end(),
                                [&name](const CadLayerRow& layer) { return layer.name == name; });
    if (existing != st.drawing.drawingLayerTable.end())
      *existing = row;
    else
      st.drawing.drawingLayerTable.push_back(row);
    ++imported;
  }
  // The drawing's current layer (CLAYER). Left at 0, new objects could land on a frozen layer 0 (issue #1624):
  // drawn, but left out of every box selection.
  if (Dwg_Object* clayer = dwg->header_vars.CLAYER ? dwg_ref_object(dwg, dwg->header_vars.CLAYER) : nullptr;
      clayer != nullptr && clayer->fixedtype == DWG_TYPE_LAYER && clayer->tio.object != nullptr &&
      clayer->tio.object->tio.LAYER != nullptr) {
    const std::string name = LayoutNameFromT(dwg, clayer->tio.object->tio.LAYER->name);
    if (std::any_of(st.drawing.drawingLayerTable.begin(), st.drawing.drawingLayerTable.end(),
                    [&name](const CadLayerRow& layer) { return layer.name == name && !layer.frozen; }))
      st.drawing.currentLayer = name;
  }
  log.push_back("DWG import — " + std::to_string(imported) + " layer(s).");
  if (undecoded > 0)
    log.push_back("  skipped " + std::to_string(undecoded) + " layer(s) whose name could not be decoded");
}

// AutoCAD's native style enums and text values are translated at the IO boundary.
std::string StyleOption(std::initializer_list<const char*> options, int index) {
  if (index < 0 || index >= static_cast<int>(options.size())) index = 0;
  return *(options.begin() + index);
}
int StyleOptionIndex(std::initializer_list<const char*> options, const std::string& value) {
  int index = 0; for (const char* option : options) { if (value == option) return index; ++index; }
  return 0;
}
std::string StyleDecimalPrecision(int precision) { return precision <= 0 ? "0" : "0." + std::string(std::clamp(precision, 0, 8), '0'); }
std::string StyleAngularPrecision(int format, int precision) {
  if (format != 1 && format != 4) return StyleDecimalPrecision(precision);
  return precision <= 0 ? "0d" : precision <= 2 ? "0d00'" :
      precision <= 4 ? "0d00'00\"" : "0d00'00." + std::string(std::min(precision - 4, 4), '0') + "\"";
}
int StyleWeight(const std::string& text) {
  if (text == "ByLayer") return -1;
  if (text == "ByBlock") return -2;
  if (text == "Default") return -3;
  return static_cast<int>(std::lround(std::strtod(text.c_str(), nullptr) * 100));
}
std::string StyleWeightName(int weight) {
  if (weight == -1) return "ByLayer";
  if (weight == -2) return "ByBlock";
  if (weight == -3) return "Default";
  char text[32];
  std::snprintf(text, sizeof(text), "%s%d.%02d mm", weight < 0 ? "-" : "",
                std::abs(weight / 100), std::abs(weight % 100));
  return text;
}

void ImportStyles(AppCommandState& st, Dwg_Data* dwg) {
  st.drawing.textStyles.clear();
  TextStyles::EnsureStandard(st.drawing.textStyles);
  st.drawing.activeTextStyleName = TextStyles::kStandardName;
  st.drawing.tableStyles = CadTableBuiltinStyles();
  st.drawing.surveyPointStyles = DefaultSurveyPointStyles();
  st.drawing.surveyPointLabelStyles = DefaultSurveyPointLabelStyles();
  st.drawing.pointGroups.clear();
  st.drawing.surfaceStyles = SurfaceStyles::DefaultSurfaceStyles();
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_STYLE || o->tio.object == nullptr || o->tio.object->tio.STYLE == nullptr)
      continue;
    const Dwg_Object_STYLE* s = o->tio.object->tio.STYLE;
    const std::string name = FromT(dwg, s->name);
    if (name.empty())
      continue;
    TextStyle* existing = TextStyles::Find(st.drawing.textStyles, name);
    if (existing == nullptr) {
      st.drawing.textStyles.push_back(TextStyle{});
      existing = &st.drawing.textStyles.back();
    }
    TextStyle& ts = *existing;
    const bool annotative = ObjectStyleIsAnnotative(dwg, o->tio.object);
    ts.props["annotative"] = annotative ? "1" : "0";
    const double sizeScale = annotative ? 1.0 : std::max<double>(st.drawing.modelUnitsPerPlottedInch, 1.e-6);
    ts.name = name;
    ts.fontFamily = FromT(dwg, s->font_file);
    ts.heightInches = std::max(0.0, s->text_size / sizeScale);
    ts.widthFactor = std::clamp(s->width_factor, 0.01, 100.0);
    ts.obliqueDeg = s->oblique_angle * 180.0 / kPi;
    ts.props["backwards"] = (s->generation & 2) ? "1" : "0";
    ts.props["upsideDown"] = (s->generation & 4) ? "1" : "0";
    ts.props["vertical"] = s->is_vertical ? "1" : "0";
    ts.props["bigFont"] = FromT(dwg, s->bigfont_file);
    ts.props["useBigFont"] = ts.props["bigFont"].empty() ? "0" : "1";
    ts.bold = false;  // STYLE has no portable bold/italic flags; TrueType face details are font-owned.
    ts.italic = false;
  }
  if (dwg->header_vars.TEXTSTYLE != nullptr) {
    Dwg_Object* activeObject = dwg_resolve_handle_silent(dwg, dwg->header_vars.TEXTSTYLE->absolute_ref);
    if (activeObject != nullptr && activeObject->fixedtype == DWG_TYPE_STYLE &&
        activeObject->tio.object != nullptr && activeObject->tio.object->tio.STYLE != nullptr) {
      const std::string activeName = FromT(dwg, activeObject->tio.object->tio.STYLE->name);
      if (TextStyles::Find(st.drawing.textStyles, activeName) != nullptr)
        st.drawing.activeTextStyleName = activeName;
    }
  }
  st.drawing.dimensionStyles.clear();
  const double mup = std::max<double>(st.drawing.modelUnitsPerPlottedInch, 1.e-6);
  auto linetypeName = [dwg](BITCODE_H ref) {
    if (ref == nullptr) return std::string("Continuous");
    Dwg_Object* object = dwg_resolve_handle_silent(dwg, ref->absolute_ref);
    if (object == nullptr || object->fixedtype != DWG_TYPE_LTYPE || object->tio.object == nullptr ||
        object->tio.object->tio.LTYPE == nullptr)
      return std::string("Continuous");
    const std::string name = FromT(dwg, object->tio.object->tio.LTYPE->name);
    return name.empty() ? std::string("Continuous") : name;
  };
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_DIMSTYLE || o->tio.object == nullptr || o->tio.object->tio.DIMSTYLE == nullptr)
      continue;
    const Dwg_Object_DIMSTYLE* ds = o->tio.object->tio.DIMSTYLE;
    DimensionStyle style = DimensionStyles::Default();
    const bool annotative = ObjectStyleIsAnnotative(dwg, o->tio.object);
    const double sizeScale = annotative ? 1.0 : mup;
    style.props["annotative"] = annotative ? "1" : "0";
    style.name = FromT(dwg, ds->name);
    if (style.name.empty()) continue;
    style.textSizeInches = std::max(0.001, ds->DIMTXT / sizeScale);
    style.arrowSizeInches = std::max(0.001, ds->DIMASZ / sizeScale);
    style.unitPrecision = std::clamp<int>(ds->DIMDEC, 0, 8);
    style.unitScale = ds->DIMLFAC == 0.0 ? 1.0 : ds->DIMLFAC;
    style.unitSuffix = FromT(dwg, ds->DIMPOST);
    if (const auto at = style.unitSuffix.find("<>"); at != std::string::npos) {
      style.props["prefix"] = style.unitSuffix.substr(0, at);
      style.unitSuffix.erase(0, at + 2);
    }
    style.props["extendBeyondTicks"] = std::to_string(ds->DIMDLE / sizeScale);
    style.props["baselineSpacing"] = std::to_string(ds->DIMDLI / sizeScale);
    style.props["extendBeyondDimLines"] = std::to_string(ds->DIMEXE / sizeScale);
    style.props["offsetFromOrigin"] = std::to_string(ds->DIMEXO / sizeScale);
    style.props["fixedLengthExtValue"] = std::to_string(ds->DIMFXL / sizeScale);
    style.props["textOffset"] = std::to_string(std::abs(ds->DIMGAP) / sizeScale);
    style.props["drawFrame"] = ds->DIMGAP < 0 ? "1" : "0";
    style.props["textFill"] = ds->DIMTFILL == 0 ? "None" : libredwgcad_detail::ColorToStorage(ds->DIMTFILLCLR.index, ds->DIMTFILLCLR.method, ds->DIMTFILLCLR.rgb);
    style.props["roundOff"] = std::to_string(ds->DIMRND);
    style.props["fractionHeightScale"] = std::to_string(ds->DIMTFAC);
    style.props["overallScale"] = std::to_string(ds->DIMSCALE);
    style.props["altMultiplier"] = std::to_string(ds->DIMALTF);
    style.props["altRound"] = std::to_string(ds->DIMALTRND);
    style.props["tolUpper"] = std::to_string(ds->DIMTP);
    style.props["tolLower"] = std::to_string(ds->DIMTM);
    style.props["tolScaling"] = std::to_string(ds->DIMTFAC);
    style.props["subUnitsFactor"] = std::to_string(ds->DIMMZF);
    style.props["altSubUnitsFactor"] = std::to_string(ds->DIMALTMZF);
    style.props["suppressExt1"] = ds->DIMSE1 ? "1" : "0";
    style.props["suppressExt2"] = ds->DIMSE2 ? "1" : "0";
    style.props["suppressDim1"] = ds->DIMSD1 ? "1" : "0";
    style.props["suppressDim2"] = ds->DIMSD2 ? "1" : "0";
    style.props["fixedLengthExt"] = ds->DIMFXLON ? "1" : "0";
    style.props["suppressArrowsNoFit"] = ds->DIMSOXD ? "1" : "0";
    style.props["placeTextManually"] = ds->DIMUPT ? "1" : "0";
    style.props["drawDimLineBetween"] = ds->DIMTOFL ? "1" : "0";
    style.props["altEnabled"] = ds->DIMALT ? "1" : "0";
    style.props["textHorizontal"] = StyleOption({"Centered", "At Ext Line 1", "At Ext Line 2", "Over Ext Line 1", "Over Ext Line 2"}, ds->DIMJUST);
    style.props["fractionFormat"] = StyleOption({"Horizontal", "Diagonal", "Not stacked"}, ds->DIMFRAC);
    style.props["arcSymbol"] = StyleOption({"Preceding dimension text", "Above dimension text", "None"}, ds->DIMARCSYM);
    style.props["angularFormat"] = StyleOption({"Decimal Degrees", "Degrees Minutes Seconds", "Gradians", "Radians", "Surveyor's Units"}, ds->DIMAUNIT);
    style.props["angularPrecision"] = StyleAngularPrecision(ds->DIMAUNIT, ds->DIMADEC < 0 ? ds->DIMDEC : ds->DIMADEC);
    style.props["angZeroLeading"] = (ds->DIMAZIN & 1) ? "1" : "0";
    style.props["angZeroTrailing"] = (ds->DIMAZIN & 2) ? "1" : "0";
    style.props["textPlacementFit"] = StyleOption({"Beside the dimension line", "Over dimension line, with leader", "Over dimension line, without leader"}, ds->DIMTMOVE);
    style.props["tolVertical"] = StyleOption({"Bottom", "Middle", "Top"}, ds->DIMTOLJ);
    style.props["viewDirection"] = ds->DIMTXTDIRECTION ? "Right-to-Left" : "Left-to-Right";
    style.props["textAlignment"] = ds->DIMTIH ? "Horizontal" : ds->DIMTOH ? "ISO standard" : "Aligned with dimension line";
    style.props["fitOption"] = ds->DIMTIX ? "Always keep text between ext lines" : StyleOption({"Both text and arrows", "Arrows", "Text", "Either text or arrows (best fit)"}, ds->DIMATFIT);
    style.props["tolMethod"] = ds->DIMLIM ? "Limits" : !ds->DIMTOL ? "None" : ds->DIMTP == ds->DIMTM ? "Symmetrical" : "Deviation";
    style.props["tolPrecision"] = StyleDecimalPrecision(ds->DIMTDEC);
    style.props["altPrecision"] = StyleDecimalPrecision(ds->DIMALTD);
    style.props["altTolPrecision"] = StyleDecimalPrecision(ds->DIMALTTD);
    style.props["altFormat"] = ds->DIMALTU == 3 ? "Engineering" : ds->DIMALTU == 4 || ds->DIMALTU == 6 ? "Architectural" :
        ds->DIMALTU == 5 || ds->DIMALTU == 7 ? "Fractional" : "Decimal";
    const std::string alternatePost = FromT(dwg, ds->DIMAPOST);
    if (const auto at = alternatePost.find("[]"); at != std::string::npos) {
      style.props["altPrefix"] = alternatePost.substr(0, at); style.props["altSuffix"] = alternatePost.substr(at + 2);
    } else style.props["altSuffix"] = alternatePost;
    style.props["subUnitSuffix"] = FromT(dwg, ds->DIMMZS);
    style.props["altSubUnitSuffix"] = FromT(dwg, ds->DIMALTMZS);
    const auto importFeetZeros = [&](const char* key, int value) {
      style.props[std::string(key) + "Feet"] = (value & 3) == 0 || (value & 3) == 3 ? "1" : "0";
      style.props[std::string(key) + "Inches"] = (value & 3) == 0 || (value & 3) == 2 ? "1" : "0";
    };
    importFeetZeros("zero", ds->DIMZIN); importFeetZeros("altZero", ds->DIMALTZ);
    importFeetZeros("tolZero", ds->DIMTZIN); importFeetZeros("altTolZero", ds->DIMALTTZ);
    style.props["dimLineWeight"] = StyleWeightName(ds->DIMLWD);
    style.props["extLineWeight"] = StyleWeightName(ds->DIMLWE);
    style.props["extLineType2"] = linetypeName(ds->DIMLTEX2);
    style.props["centerMark"] = ds->DIMCEN == 0 ? "None" : ds->DIMCEN < 0 ? "Line" : "Mark";
    style.props["centerMarkSize"] = std::to_string(std::abs(ds->DIMCEN) / sizeScale);
    style.props["decimalSeparator"] = ds->DIMDSEP == ',' ? "',' (Comma)" : ds->DIMDSEP == ' ' ? "' ' (Space)" : "'.' (Period)";
    style.props["zeroLeading"] = (ds->DIMZIN & 4) ? "1" : "0";
    style.props["zeroTrailing"] = (ds->DIMZIN & 8) ? "1" : "0";
    style.props["altZeroLeading"] = (ds->DIMALTZ & 4) ? "1" : "0";
    style.props["altZeroTrailing"] = (ds->DIMALTZ & 8) ? "1" : "0";
    style.props["tolZeroLeading"] = (ds->DIMTZIN & 4) ? "1" : "0";
    style.props["tolZeroTrailing"] = (ds->DIMTZIN & 8) ? "1" : "0";
    style.props["altTolZeroLeading"] = (ds->DIMALTTZ & 4) ? "1" : "0";
    style.props["altTolZeroTrailing"] = (ds->DIMALTTZ & 8) ? "1" : "0";

    style.textColor = libredwgcad_detail::ColorToStorage(ds->DIMCLRT.index, ds->DIMCLRT.method, ds->DIMCLRT.rgb);
    style.dimLineColor = libredwgcad_detail::ColorToStorage(ds->DIMCLRD.index, ds->DIMCLRD.method, ds->DIMCLRD.rgb);
    style.extLineColor = libredwgcad_detail::ColorToStorage(ds->DIMCLRE.index, ds->DIMCLRE.method, ds->DIMCLRE.rgb);
    style.dimLineType = linetypeName(ds->DIMLTYPE);
    style.extLineType = linetypeName(ds->DIMLTEX1);
    if (ds->DIMTAD == 1) style.textAlign = DimTextAlign::Above;
    else if (ds->DIMTAD == 2) style.textAlign = DimTextAlign::Beside;
    if (ds->DIMTXSTY != nullptr) {
      Dwg_Object* textStyleObject = dwg_resolve_handle_silent(dwg, ds->DIMTXSTY->absolute_ref);
      if (textStyleObject != nullptr && textStyleObject->fixedtype == DWG_TYPE_STYLE &&
          textStyleObject->tio.object != nullptr && textStyleObject->tio.object->tio.STYLE != nullptr)
        style.textFont = FromT(dwg, textStyleObject->tio.object->tio.STYLE->name);
    }
    switch (ds->DIMLUNIT) {
      case 3: style.unitFormat = DimUnitFormat::Engineering; break;
      case 4: style.unitFormat = DimUnitFormat::Architectural; break;
      case 5: style.unitFormat = DimUnitFormat::Fractional; break;
      default: style.unitFormat = DimUnitFormat::Decimal; break;
    }
    const std::string arrow = FromT(dwg, ds->DIMBLK_T);
    if (arrow.find("CLOSEDBLANK") != std::string::npos) style.arrowType = DimArrowType::ClosedBlank;
    else if (arrow.find("ARCHTICK") != std::string::npos) style.arrowType = DimArrowType::Tick;
    else if (arrow.find("DOT") != std::string::npos) style.arrowType = DimArrowType::Dot;
    else if (arrow.find("OPEN") != std::string::npos) style.arrowType = DimArrowType::Open;
    else if (arrow.find("NONE") != std::string::npos) style.arrowType = DimArrowType::None;
    if (DimensionStyle* existing = const_cast<DimensionStyle*>(DimensionStyles::Find(st.drawing.dimensionStyles, style.name)))
      *existing = std::move(style);
    else
      st.drawing.dimensionStyles.push_back(std::move(style));
  }
  if (st.drawing.dimensionStyles.empty()) st.drawing.dimensionStyles = DimensionStyles::DefaultStyles();
  std::string activeName;
  if (dwg->header_vars.DIMSTYLE != nullptr) {
    Dwg_Object* activeObject = dwg_resolve_handle_silent(dwg, dwg->header_vars.DIMSTYLE->absolute_ref);
    if (activeObject && activeObject->fixedtype == DWG_TYPE_DIMSTYLE && activeObject->tio.object &&
        activeObject->tio.object->tio.DIMSTYLE)
      activeName = FromT(dwg, activeObject->tio.object->tio.DIMSTYLE->name);
  }
  if (const DimensionStyle* current = DimensionStyles::Find(st.drawing.dimensionStyles, activeName))
    st.drawing.activeDimensionStyle = *current;
  else if (const DimensionStyle* standard = DimensionStyles::Find(st.drawing.dimensionStyles, "Standard"))
    st.drawing.activeDimensionStyle = *standard;
  else st.drawing.activeDimensionStyle = st.drawing.dimensionStyles.front();

  st.drawing.multileaderStyles.clear();
  std::map<std::uint64_t, std::string> mleaderStyleNamesByHandle;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_MLEADERSTYLE || o->tio.object == nullptr || o->tio.object->tio.MLEADERSTYLE == nullptr)
      continue;
    const Dwg_Object_MLEADERSTYLE* record = o->tio.object->tio.MLEADERSTYLE;
    MultileaderStyle style = MultileaderStyles::Default();
    const bool annotative = record->is_annotative != 0 || ObjectStyleIsAnnotative(dwg, o->tio.object);
    const double sizeScale = annotative ? 1.0 : mup;
    style.name = MleaderStyleNameFromRecord(dwg, o, record);
    if (style.name.empty()) continue;
    mleaderStyleNamesByHandle[o->handle.value] = style.name;
    if (MultileaderStyles::Find(st.drawing.multileaderStyles, style.name) != nullptr) continue;
    style.textSizeInches = std::max(0.001, record->text_height / sizeScale);
    style.arrowSizeInches = std::max(0.001, record->arrow_head_size / sizeScale);
    style.landingGapInches = std::max(0.0, record->landing_gap / sizeScale);
    style.annotativeDefault = annotative;
    style.props["landingLength"] = std::to_string(record->landing_dist / sizeScale);
    style.props["breakSize"] = std::to_string(record->break_size / sizeScale);
    style.props["maxPoints"] = std::to_string(record->max_points);
    style.props["maxPointsEnabled"] = record->max_points ? "1" : "0";
    style.props["firstAngle"] = record->first_seg_angle == 12 ? "Horizontal" : record->first_seg_angle == 0 ? "Any angle" : std::to_string(static_cast<int>(record->first_seg_angle * 15));
    style.props["secondAngle"] = record->second_seg_angle == 12 ? "Horizontal" : record->second_seg_angle == 0 ? "Any angle" : std::to_string(static_cast<int>(record->second_seg_angle * 15));
    style.props["overallScale"] = std::to_string(record->scale);
    style.props["blockScale"] = std::to_string(record->block_scale.x);
    style.props["landingEnabled"] = record->has_landing ? "1" : "0";
    style.props["doglegEnabled"] = record->has_dogleg ? "1" : "0";
    style.props["alwaysLeft"] = record->text_always_left ? "1" : "0";
    style.props["textFrame"] = record->has_text_frame ? "1" : "0";
    style.props["extendToText"] = record->text_extended ? "1" : "0";
    style.props["leaderType"] = StyleOption({"None", "Straight", "Spline"}, record->type);
    style.props["contentType"] = StyleOption({"None", "Block", "Mtext"}, record->content_type);
    style.props["textAngle"] = StyleOption({"As inserted", "Keep horizontal", "Always right reading"}, record->text_angle_type);
    style.props["attachmentDirection"] = StyleOption({"Horizontal", "Vertical"}, record->attach_dir);
    style.props["blockAttachment"] = StyleOption({"Center extents", "Insertion point"}, record->block_connection);
    style.props["leftAttachment"] = StyleOption({"Top of top line", "Middle of top line", "Middle of text", "Middle of bottom line", "Bottom of bottom line", "Underline bottom line", "Underline top line", "Bottom of top line", "Underline all lines", "Center", "Lined center"}, record->attach_left);
    style.props["rightAttachment"] = StyleOption({"Top of top line", "Middle of top line", "Middle of text", "Middle of bottom line", "Bottom of bottom line", "Underline bottom line", "Underline top line", "Bottom of top line", "Underline all lines", "Center", "Lined center"}, record->attach_right);
    style.props["leaderColor"] = libredwgcad_detail::ColorToStorage(record->line_color.index, record->line_color.method, record->line_color.rgb);
    style.props["textColor"] = libredwgcad_detail::ColorToStorage(record->text_color.index, record->text_color.method, record->text_color.rgb);
    style.props["blockColor"] = libredwgcad_detail::ColorToStorage(record->block_color.index, record->block_color.method, record->block_color.rgb);
    style.props["defaultText"] = FromT(dwg, record->text_default);
    style.props["leaderLineweight"] = StyleWeightName(record->linewt);
    style.props["leaderLinetype"] = linetypeName(record->line_type);

    style.textFont.clear();
    if (record->text_style != nullptr) {
      Dwg_Object* textStyleObject = dwg_resolve_handle_silent(dwg, record->text_style->absolute_ref);
      if (textStyleObject != nullptr && textStyleObject->fixedtype == DWG_TYPE_STYLE &&
          textStyleObject->tio.object != nullptr && textStyleObject->tio.object->tio.STYLE != nullptr)
        style.textFont = FromT(dwg, textStyleObject->tio.object->tio.STYLE->name);
    }
    st.drawing.multileaderStyles.push_back(std::move(style));
  }
  if (st.drawing.multileaderStyles.empty()) st.drawing.multileaderStyles = MultileaderStyles::DefaultStyles();
  const std::string activeMleaderName = ActiveMleaderStyleName(dwg, mleaderStyleNamesByHandle);
  if (const MultileaderStyle* current = MultileaderStyles::Find(st.drawing.multileaderStyles, activeMleaderName))
    st.drawing.activeMultileaderStyle = *current;
  else if (const MultileaderStyle* standard = MultileaderStyles::Find(st.drawing.multileaderStyles, "Standard"))
    st.drawing.activeMultileaderStyle = *standard;
  else
    st.drawing.activeMultileaderStyle = st.drawing.multileaderStyles.front();

  // Native TABLESTYLE owns separate title/header/data records. The owner dictionary's
  // key is authoritative: imported records can carry an empty or stale internal name.
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object* object = &dwg->object[i];
    if (object->fixedtype != DWG_TYPE_TABLESTYLE || !object->tio.object || !object->tio.object->tio.TABLESTYLE) continue;
    const auto* source = object->tio.object->tio.TABLESTYLE;
    CadTableStyle style;
    style.name = FromT(dwg, source->name);
    if (object->tio.object->ownerhandle) {
      const auto* owner = dwg_resolve_handle_silent(dwg, object->tio.object->ownerhandle->absolute_ref);
      if (owner && owner->fixedtype == DWG_TYPE_DICTIONARY && owner->tio.object) {
        const auto* dictionary = owner->tio.object->tio.DICTIONARY;
        if (dictionary) for (BITCODE_BL n = 0; n < dictionary->numitems; ++n)
          if (dictionary->itemhandles[n] && dictionary->itemhandles[n]->absolute_ref == object->handle.value)
            style.name = FromT(dwg, dictionary->texts[n]);
      }
    }
    if (style.name.empty()) continue;
    style.headerRow = !source->is_header_suppressed;
    style.props["direction"] = source->flow_direction ? "Up" : "Down";
    const auto color = [](const Dwg_Color& value) {
      return libredwgcad_detail::ColorToStorage(value.index, value.method, value.rgb);
    };
    if (source->overrides && source->numoverrides) {
      for (BITCODE_BL n = 0; n < source->numoverrides; ++n) {
        const auto& record = source->overrides[n];
        const std::string kind = record.id == 1 ? "Title" : record.id == 2 ? "Header" : record.id == 3 ? "Data" : FromT(dwg, record.name);
        const auto& cell = record.cellstyle;
        const auto& format = cell.content_format;
        const double height = format.text_height / mup;
        if (kind == "Title") style.titleTextHeightInches = height;
        else if (kind == "Header") style.headerTextHeightInches = height;
        else if (kind == "Data") style.textHeightInches = height;
        std::string textStyleName;
        if (format.text_style) {
          const auto* font = dwg_resolve_handle_silent(dwg, format.text_style->absolute_ref);
          if (font && font->fixedtype == DWG_TYPE_STYLE && font->tio.object)
            textStyleName = FromT(dwg, font->tio.object->tio.STYLE->name);
        }
        const std::string textColor = color(format.content_color);
        if (kind == "Title") { style.titleTextStyleName = textStyleName; style.titleTextColor = textColor; }
        else if (kind == "Header") { style.headerTextStyleName = textStyleName; style.headerTextColor = textColor; }
        else if (kind == "Data") { style.textStyleName = textStyleName; style.dataTextColor = textColor; }
        style.props[kind + ".textStyle"] = textStyleName;
        style.props[kind + ".textHeight"] = std::to_string(height);
        style.props[kind + ".textColor"] = textColor;
        style.props[kind + ".textAngle"] = std::to_string(format.rotation * 180 / kPi);
        style.props[kind + ".alignment"] = StyleOption({"Top Left", "Top Center", "Top Right", "Middle Left", "Middle Center", "Middle Right", "Bottom Left", "Bottom Center", "Bottom Right"}, static_cast<int>(format.cell_alignment) - 1);
        const auto& margins = cell.margin_override_flags ? cell : source->sty.cellstyle;
        style.props[kind + ".horizontalMargin"] = std::to_string(margins.horiz_margin / mup);
        style.props[kind + ".verticalMargin"] = std::to_string(margins.vert_margin / mup);
        style.props[kind + ".fillColor"] = cell.bg_color.method == 0xc8 || (cell.bg_color.rgb >> 24) == 0xc8 ? "None" : color(cell.bg_color);
        style.props[kind + ".merge"] = cell.merge_flags & 0x8000 ? "1" : "0";
        style.props[kind + ".nativeDataType"] = std::to_string(format.value_data_type);
        style.props[kind + ".nativeUnitType"] = std::to_string(format.value_unit_type);
        style.props[kind + ".nativeFormat"] = FromT(dwg, format.value_format_string);
        if (cell.num_borders && cell.borders) {
          const auto& border = cell.borders[0];
          style.props[kind + ".borderColor"] = color(border.color);
          style.props[kind + ".borderWeight"] = StyleWeightName(border.linewt);
          style.props[kind + ".borderType"] = linetypeName(border.ltype);
          style.props[kind + ".bordersVisible"] = border.visible ? "0" : "1";
          style.props[kind + ".doubleLine"] = border.border_type == 2 ? "1" : "0";
          style.props[kind + ".doubleSpacing"] = std::to_string(border.double_line_spacing / mup);
          if (kind == "Data") style.gridLineColor = color(border.color);
          if (kind == "Title") style.borderColor = color(border.color);
        }
      }
    } else if (source->rowstyles && source->num_rowstyles) {
      // Classic flat AcDbTableStyle layout (DXF and R2007 DWG): 0 = Data, 1 = Title, 2 = Header.
      const auto formatDouble = [](double value) -> std::string {
        char buf[64];
        const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value);
        return ec == std::errc{} ? std::string(buf, ptr) : std::string("0");
      };
      const BITCODE_BL count = std::min<BITCODE_BL>(source->num_rowstyles, 3);
      for (BITCODE_BL n = 0; n < count; ++n) {
        const auto& row = source->rowstyles[n];
        const std::string kind = n == 0 ? "Data" : n == 1 ? "Title" : "Header";
        const double heightD = row.text_height / mup;
        const double height = heightD;
        if (kind == "Title") {
          style.titleTextHeightInches = height;
        } else if (kind == "Header") {
          style.headerTextHeightInches = height;
        } else {
          style.textHeightInches = height;
          style.rowHeightInches = std::max<double>(style.textHeightInches * 1.6,
              static_cast<double>((source->vert_cell_margin * 2.0 + row.text_height) / mup));
        }
        std::string textStyleName;
        if (row.text_style) {
          const auto* font = dwg_resolve_handle_silent(dwg, row.text_style->absolute_ref);
          if (font && font->fixedtype == DWG_TYPE_STYLE && font->tio.object && font->tio.object->tio.STYLE) {
            const bool utf16le = IS_FROM_TU_DWG(dwg) ||
                                 ((dwg->opts & DWG_OPTS_INDXF) != 0 && dwg->header.version >= R_2007);
            textStyleName = libredwgcad_detail::DecodeDwgString(font->tio.object->tio.STYLE->name, utf16le);
          }
        }
        const std::string textColor = color(row.text_color);
        if (kind == "Title") { style.titleTextStyleName = textStyleName; style.titleTextColor = textColor; }
        else if (kind == "Header") { style.headerTextStyleName = textStyleName; style.headerTextColor = textColor; }
        else { style.textStyleName = textStyleName; style.dataTextColor = textColor; }
        style.props[kind + ".textStyle"] = textStyleName;
        style.props[kind + ".textHeight"] = formatDouble(heightD);
        style.props[kind + ".textColor"] = textColor;
        style.props[kind + ".alignment"] = StyleOption(
            {"Top Left", "Top Center", "Top Right", "Middle Left", "Middle Center", "Middle Right", "Bottom Left", "Bottom Center", "Bottom Right"},
            static_cast<int>(row.text_alignment) - 1);
        style.props[kind + ".horizontalMargin"] = formatDouble(source->horiz_cell_margin / mup);
        style.props[kind + ".verticalMargin"] = formatDouble(source->vert_cell_margin / mup);
        style.props[kind + ".fillColor"] = !row.has_bgcolor || row.fill_color.method == 0xc8 || (row.fill_color.rgb >> 24) == 0xc8
            ? "None" : color(row.fill_color);
        style.props[kind + ".nativeDataType"] = std::to_string(row.data_type);
        style.props[kind + ".nativeUnitType"] = std::to_string(row.unit_type);
        style.props[kind + ".nativeFormat"] = row.format_string
            ? libredwgcad_detail::DecodeDwgString(reinterpret_cast<BITCODE_T>(row.format_string), /*utf16le=*/true)
            : std::string{};
        if (row.num_borders && row.borders) {
          const auto& border = row.borders[0];
          const std::string borderColor = color(border.color);
          style.props[kind + ".borderColor"] = borderColor;
          style.props[kind + ".borderWeight"] = StyleWeightName(border.linewt);
          style.props[kind + ".bordersVisible"] = border.visible ? "1" : "0";
          if (kind == "Data") style.gridLineColor = borderColor;
          if (kind == "Title") style.borderColor = borderColor;
        }
      }
    }
    auto existing = std::find_if(st.drawing.tableStyles.begin(), st.drawing.tableStyles.end(), [&](const auto& old) { return CadTableNameEquals(old.name, style.name); });
    if (existing == st.drawing.tableStyles.end()) st.drawing.tableStyles.push_back(std::move(style));
    else *existing = std::move(style);
  }
}

std::string CivilComponentColor(uint32_t packed) {
  const unsigned method = packed >> 24;
  if (method == 0xc0) return "ByLayer";
  if (method == 0xc1) return "ByBlock";
  if (method == 0xc3)
    return libredwgcad_detail::ColorToStorage(static_cast<int>(packed & 0xffffffu), 0, 0);
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "#%06X", packed & 0xffffffu);
  return buffer;
}

// REQ-479: the drawing's Civil surface styles become GoSurvey surface styles (same name replaces the
// built-in of that name, as the drawing's own definition wins). Components map Points, Triangles,
// Border, Major and Minor contours; intervals map when they satisfy GoSurvey's major-multiple rule.
// Contour smoothing and every label/slope/analysis setting are not decoded.
void ImportCivilSurfaceStyles(AppCommandState& st, Dwg_Data* dwg, std::vector<std::string>& log) {
  const auto component = [](const libredwgcivil::SurfaceStyleComponent& source) {
    SurfaceComponentStyle result;
    result.visible = source.visible;
    result.color = CivilComponentColor(source.color);
    result.lineweightMm = source.lineweight >= 0 ? static_cast<float>(source.lineweight) / 100.f : -1.f;
    return result;
  };
  std::size_t imported = 0;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object& object = dwg->object[i];
    if (!IsCivilSurfaceStyleObject(dwg, &object)) continue;
    const auto decoded = DecodeCivilSurfaceStyleObject(object);
    if (!decoded.has_value()) continue;
    SurfaceStyle style;
    style.name = libredwgcad_detail::DecodeDwgString(decoded->name.c_str(), true);
    if (style.name.empty()) continue;
    style.points = component(decoded->components[0]);
    style.triangles = component(decoded->components[1]);
    style.border = component(decoded->components[2]);
    style.majorContour = component(decoded->components[3]);
    style.minorContour = component(decoded->components[4]);
    std::string why;
    if (SurfaceStyles::IntervalsCompatible(decoded->minorInterval, decoded->majorInterval, &why)) {
      style.minorIntervalFt = decoded->minorInterval;
      style.majorIntervalFt = decoded->majorInterval;
    } else {
      log.push_back("Civil surface style \"" + style.name + "\": contour intervals kept at defaults — " + why);
    }
    // Civil's "add vertices" smoothing inserts `factor` points per contour segment; one Chaikin pass
    // doubles the vertex count, so the pass count is the nearest log2(factor + 1), capped at 5.
    if (decoded->smoothContours.value_or(false) && decoded->smoothingFactor.has_value())
      style.contourSmoothPasses = std::clamp(
          static_cast<int>(std::lround(std::log2(static_cast<double>(*decoded->smoothingFactor) + 1.0))), 1, 5);
    if (SurfaceStyle* existing = SurfaceStyles::Find(st.drawing.surfaceStyles, style.name)) *existing = std::move(style);
    else st.drawing.surfaceStyles.push_back(std::move(style));
    ++imported;
  }
  if (imported != 0) log.push_back("Civil surface styles decoded: " + std::to_string(imported));
}

std::unordered_map<uint64_t, std::string> ImportCivilPointStyles(
    AppCommandState& st, Dwg_Data* dwg, std::vector<std::string>& log,
    std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
    const LegacyLeaderScaleContext& scaleContext) {
  std::unordered_map<uint64_t, std::string> names;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object& object = dwg->object[i];
    if (object.type < 500 || object.type - 500 >= dwg->num_classes ||
        object.supertype != DWG_SUPERTYPE_OBJECT || object.tio.object == nullptr || !object.has_strings)
      continue;
    const char* className = dwg->dwg_class[object.type - 500].dxfname;
    if (className == nullptr || std::strcmp(className, "AECC_POINT_STYLE") != 0) continue;
    const std::size_t prefix = object.common_size + object.bitsize_pos;
    const std::size_t trailer = object.stringstream_size >= 32768 ? 33 : 17;
    if (object.bitsize < prefix + trailer + object.stringstream_size) continue;
    const std::size_t strings = object.bitsize - prefix - trailer - object.stringstream_size;
    const auto decoded = libredwgcivil::DecodePointStyle(
        object.unknown_bits, object.num_unknown_bits, strings, object.stringstream_size);
    if (!decoded.has_value()) continue;
    // Civil style base contributes one reference slot after the ordinary object handles.
    const std::size_t commonHandles = 2 + object.tio.object->num_reactors +
                                     (object.tio.object->is_xdic_missing ? 0 : 1);
    const auto handles = libredwgcivil::DecodeHandles(object.unknown_bits, object.num_unknown_bits,
        object.bitsize - prefix, commonHandles + 19, object.handle.value);
    if (!handles.has_value()) {
      NoteSkip(skipHist, "AECC_POINT_STYLE(display references not decoded)");
      continue;
    }
    SurveyPointStyleDefinition style;
    style.name = libredwgcad_detail::DecodeDwgString(decoded->name.c_str(), true);
    style.markerVisible = decoded->components[0].visible;
    style.labelVisible = decoded->components[1].visible;
    style.color = CivilComponentColor(decoded->components[0].color);
    style.hasExplicitMarkerGeometry = true;
    style.markerType = decoded->markerType;
    style.customMarker = decoded->customMarker;
    style.markerOverlay = decoded->markerOverlay;
    style.markerSizeType = decoded->sizeType;
    style.markerOrientation = decoded->orientation;
    style.markerDisplay3dType = decoded->display3dType;
    style.markerSize = decoded->size;
    style.markerRotationRad = decoded->rotation;
    style.markerFixedScale = decoded->fixedScale;
    style.markerElevation = decoded->elevation;
    style.markerScaleFactor = decoded->scaleFactor;
    style.crossSpanPlottedInches = static_cast<float>(decoded->size *
        CadBlockUnitsScale(CadDrawingInsUnitsName(st.drawing.drawingInsUnits), "inches"));
    for (std::size_t component = 0; component < style.displayComponents.size(); ++component) {
      auto& target = style.displayComponents[component];
      target.visible = decoded->components[component].visible;
      target.color = CivilComponentColor(decoded->components[component].color);
      target.lineweight = decoded->components[component].lineweight;
      target.linetypeScale = decoded->components[component].linetypeScale;
      const auto layerHandle = (*handles)[commonHandles + component * 3];
      Dwg_Object* layer = dwg_resolve_handle_silent(dwg, layerHandle);
      if (layer != nullptr && layer->fixedtype == DWG_TYPE_LAYER && layer->tio.object != nullptr &&
          layer->tio.object->tio.LAYER != nullptr)
        target.layer = LayoutNameFromT(dwg, layer->tio.object->tio.LAYER->name);
      const auto linetypeHandle = (*handles)[commonHandles + component * 3 + 1];
      Dwg_Object* linetype = dwg_resolve_handle_silent(dwg, linetypeHandle);
      if (linetype != nullptr && linetype->fixedtype == DWG_TYPE_LTYPE && linetype->tio.object != nullptr &&
          linetype->tio.object->tio.LTYPE != nullptr)
        target.linetype = FromT(dwg, linetype->tio.object->tio.LTYPE->name);
    }
    Dwg_Object* symbol = dwg_resolve_handle_silent(dwg, (*handles)[commonHandles + 18]);
    if (symbol != nullptr && symbol->fixedtype == DWG_TYPE_BLOCK_HEADER) {
      style.markerBlockName = BlockHeaderDwgName(dwg, symbol);
      if (!EnsureDwgBlockDefinitionImported(st, dwg, symbol, skipHist, degenerateExtrusions, scaleContext))
        NoteSkip(skipHist, "AECC_POINT_STYLE(marker block geometry unsupported)");
    }
    names.emplace(object.handle.value, style.name);
    const auto existing = std::find_if(st.drawing.surveyPointStyles.begin(), st.drawing.surveyPointStyles.end(),
        [&](const SurveyPointStyleDefinition& value) { return value.name == style.name; });
    if (existing == st.drawing.surveyPointStyles.end()) st.drawing.surveyPointStyles.push_back(std::move(style));
    else *existing = std::move(style);
  }
  if (!names.empty()) log.push_back("Civil point styles decoded: " + std::to_string(names.size()));
  return names;
}

bool LoadDwgData(const char* pathUtf8, bool asDxf, Dwg_Data* dwg, std::vector<std::string>& log) {
  std::memset(dwg, 0, sizeof(*dwg));
  const int err = asDxf ? dxf_read_file(pathUtf8, dwg) : dwg_read_file(pathUtf8, dwg);
  if (err >= DWG_ERR_CRITICAL) {
    log.push_back(std::string(asDxf ? "DXF" : "DWG") + " import — LibreDWG could not decode the file (0x" +
                  [&]() {
                    char b[16];
                    std::snprintf(b, sizeof(b), "%x", err);
                    return std::string(b);
                  }() +
                  ").");
    dwg_free(dwg);
    return false;
  }
  return true;
}

Dwg_Object_BLOCK_HEADER* ModelHeader(Dwg_Data* dwg) {
  Dwg_Object* m = dwg_model_space_object(dwg);
  if (m == nullptr || m->tio.object == nullptr)
    return nullptr;
  return m->tio.object->tio.BLOCK_HEADER;
}

Dwg_Version_Type LibreDwgVersionFromExport(DwgSaveVersion version) {
  switch (version) {
  case DwgSaveVersion::R2018:
    return R_2018;
  case DwgSaveVersion::R2013:
    return R_2013;
  case DwgSaveVersion::R2010:
    return R_2010;
  case DwgSaveVersion::R2004:
    return R_2004;
  case DwgSaveVersion::R2000:
  default:
    return R_2000;
  }
}

// REQ-170, issue #615: R2004+ writes 24-bit true colour; R2000 keeps nearest ACI (no rgb field).
void SetCmcFromStorage(BITCODE_CMC* cmc, const std::string& storage, bool useTrueColor) {
  if (cmc == nullptr)
    return;
  if (storage == "ByBlock") {
    cmc->index = 0;
    cmc->method = DWG_COLOR_METHOD_BYBLOCK;
    cmc->rgb = 0;
    return;
  }
  if (storage.empty() || storage == "ByLayer") {
    cmc->index = 256;
    cmc->method = DWG_COLOR_METHOD_BYLAYER;
    cmc->rgb = 0;
    return;
  }
  uint32_t rgb = 0;
  if (!DxfColorStringToRgbPacked(storage, &rgb)) {
    cmc->index = 7;
    cmc->method = kNativeCmcByAci;
    cmc->rgb = 0xc3000007u;
    return;
  }
  const int aci = DxfNearestAciFromRgbPacked(rgb);
  const bool exactPalette = (DxfRgbPackedFromAci(aci) & 0xFFFFFFu) == (rgb & 0xFFFFFFu);
  if (useTrueColor && !exactPalette) {
    cmc->method = kNativeCmcByColor;
    cmc->rgb = 0xC2000000u | (rgb & 0xFFFFFFu);
    cmc->index = static_cast<BITCODE_BSd>(aci);
  } else {
    cmc->index = static_cast<BITCODE_BSd>(aci);
    cmc->method = kNativeCmcByAci;
    cmc->rgb = 0xC3000000u | static_cast<unsigned>(aci);
  }
}

// Entity colour on R2004+ uses ENC (flag 0x80 + 24-bit rgb), not table CMC packing.
void SetEntityColorFromStorage(Dwg_Color* color, const std::string& storage, bool useTrueColor) {
  if (color == nullptr)
    return;
  color->flag = 0;
  if (storage == "ByBlock") {
    color->index = 0;
    color->method = DWG_COLOR_METHOD_BYBLOCK;
    color->rgb = 0;
    return;
  }
  if (storage.empty() || storage == "ByLayer") {
    color->index = 256;
    color->method = DWG_COLOR_METHOD_BYLAYER;
    color->rgb = 0;
    return;
  }
  uint32_t rgb = 0;
  if (!DxfColorStringToRgbPacked(storage, &rgb)) {
    color->index = 7;
    color->method = DWG_COLOR_METHOD_ACI;
    color->rgb = 0;
    return;
  }
  const int aci = DxfNearestAciFromRgbPacked(rgb);
  const bool exactPalette = (DxfRgbPackedFromAci(aci) & 0xFFFFFFu) == (rgb & 0xFFFFFFu);
  if (useTrueColor && !exactPalette) {
    color->method = DWG_COLOR_METHOD_TRUECOLOR;
    color->rgb = static_cast<BITCODE_BL>(rgb & 0xFFFFFFu);
    color->index = static_cast<BITCODE_BSd>(aci);
    color->flag = 0x80;
  } else {
    color->index = static_cast<BITCODE_BSd>(aci);
    color->method = DWG_COLOR_METHOD_ACI;
    color->rgb = 0;
  }
}
