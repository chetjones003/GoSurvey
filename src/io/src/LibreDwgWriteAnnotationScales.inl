// Issue #622: AutoCAD-native annotative marker (AcadAnnotative APPID + AnnotativeData XDATA).
// Appends five EED records; mirrors encode.c downconvert_DIMSTYLE AnnotativeData layout.
bool AppendAcadAnnotativeEntityEed(Dwg_Data* dwg, Dwg_Object_Entity* ent) {
  if (dwg == nullptr || ent == nullptr)
    return false;
  BITCODE_H appid = dwg_find_tablehandle(dwg, "AcadAnnotative", "APPID");
  if (appid == nullptr) {
    if (dwg_add_APPID(dwg, "AcadAnnotative") == nullptr)
      return false;
    appid = dwg_find_tablehandle(dwg, "AcadAnnotative", "APPID");
  }
  if (appid == nullptr)
    return false;
  const BITCODE_RLL eedAppRef = appid->absolute_ref;
  if (EntityEedHasAppidHandle(ent, eedAppRef))
    return true;

  const BITCODE_BL idx = ent->num_eed;
  ent->num_eed += 5;
  Dwg_Eed* eed = static_cast<Dwg_Eed*>(realloc(ent->eed, (ent->num_eed + 1) * sizeof(Dwg_Eed)));
  if (eed == nullptr) {
    ent->num_eed = idx;
    return false;
  }
  ent->eed = eed;
  for (BITCODE_BL z = idx; z <= ent->num_eed; ++z) {
    ent->eed[z].size = 0;
    ent->eed[z].raw = nullptr;
    ent->eed[z].data = nullptr;
    ent->eed[z].handle.value = 0;
  }

  BITCODE_BL i = idx;
  const size_t annoLen = std::strlen(kAcadAnnotativeDataEed);
  const BITCODE_BS headSize = static_cast<BITCODE_BS>(1 + 3 + (annoLen & 0xFF) + 1);
  dwg_add_handle(&ent->eed[i].handle, 5, eedAppRef, nullptr);
  ent->eed[i].size = headSize;
  ent->eed[i].data = static_cast<Dwg_Eed_Data*>(calloc(static_cast<size_t>(headSize) + 3, 1));
  if (ent->eed[i].data == nullptr)
    return false;
  ent->eed[i].data->code = 0;
  ent->eed[i].data->u.eed_0.is_tu = 0;
  ent->eed[i].data->u.eed_0.length = static_cast<unsigned short>(annoLen & 0xFF);
  ent->eed[i].data->u.eed_0.codepage = 30;
  std::memcpy(ent->eed[i].data->u.eed_0.string, kAcadAnnotativeDataEed, annoLen);
  ++i;
  ent->eed[i].data = static_cast<Dwg_Eed_Data*>(calloc(8, 1));
  if (ent->eed[i].data == nullptr)
    return false;
  ent->eed[i].data->code = 2;
  ++i;
  ent->eed[i].data = static_cast<Dwg_Eed_Data*>(calloc(8, 1));
  if (ent->eed[i].data == nullptr)
    return false;
  ent->eed[i].data->code = 70;
  ent->eed[i].data->u.eed_70.rs = 1;
  ++i;
  ent->eed[i].data = static_cast<Dwg_Eed_Data*>(calloc(8, 1));
  if (ent->eed[i].data == nullptr)
    return false;
  ent->eed[i].data->code = 70;
  ent->eed[i].data->u.eed_70.rs = 1;
  ++i;
  ent->eed[i].data = static_cast<Dwg_Eed_Data*>(calloc(8, 1));
  if (ent->eed[i].data == nullptr)
    return false;
  ent->eed[i].data->code = 2;
  ent->eed[i].data->u.eed_2.close = 1;
  return true;
}

// Appends a dimension's own settings to its XDATA as AutoCAD keeps them: ACAD, "DSTYLE", {, (variable, value)
// pairs, }. Call after WriteAnnotativeEntityEed, which starts the entity's list.
void AppendDimensionOverrideEed(Dwg_Data* dwg, Dwg_Object_Entity* ent, const CadDimOverrides& own) {
  std::vector<int> pairs;
  const auto add = [&](int variable, int value) { pairs.insert(pairs.end(), {variable, value}); };
  const auto addColor = [&](int variable, const std::string& storage) {
    if (storage.empty())
      return;
    BITCODE_CMC cmc{};
    SetCmcFromStorage(&cmc, storage, false);
    add(variable, cmc.index);
  };
  if (own.angularPrecision >= 0) add(kDimADec, own.angularPrecision);
  if (own.angularUnit >= 0) add(kDimAUnit, own.angularUnit);
  addColor(kDimClrT, own.textColor);
  addColor(kDimClrE, own.extLineColor);
  addColor(kDimClrD, own.dimLineColor);
  if (dwg == nullptr || ent == nullptr || pairs.empty())
    return;
  BITCODE_H appid = dwg_find_tablehandle(dwg, "ACAD", "APPID");
  if (appid == nullptr && dwg_add_APPID(dwg, "ACAD") != nullptr)
    appid = dwg_find_tablehandle(dwg, "ACAD", "APPID");
  if (appid == nullptr)
    return;
  constexpr std::string_view kTag = "DSTYLE";
  const BITCODE_BL first = ent->num_eed, count = static_cast<BITCODE_BL>(pairs.size()) + 3;
  auto* eed = static_cast<Dwg_Eed*>(realloc(ent->eed, (first + count) * sizeof(Dwg_Eed)));
  if (eed == nullptr)
    return;
  ent->eed = eed;
  std::memset(eed + first, 0, count * sizeof(Dwg_Eed));
  for (BITCODE_BL i = 0; i < count; ++i) {
    auto* data = static_cast<Dwg_Eed_Data*>(calloc(16 + kTag.size(), 1));
    if (data == nullptr) {
      while (i-- > 0) free(eed[first + i].data);
      return;  // num_eed still ends before these
    }
    if (i == 0) {
      data->u.eed_0.length = static_cast<BITCODE_RS>(kTag.size());
      data->u.eed_0.codepage = 30;
      std::memcpy(data->u.eed_0.string, kTag.data(), kTag.size());
    } else if (i == 1 || i + 1 == count) {
      data->code = 2;
      data->u.eed_2.close = i == 1 ? 0 : 1;
    } else {
      data->code = 70;
      data->u.eed_70.rs = static_cast<BITCODE_RS>(pairs[i - 2]);
    }
    eed[first + i].data = data;
  }
  eed[first].size = static_cast<BITCODE_BS>(1 + 3 + kTag.size() + 1);  // the encoder works out the whole size
  dwg_add_handle(&eed[first].handle, 5, appid->absolute_ref, nullptr);
  ent->num_eed = first + count;
}

void WriteAnnotativeStyleEed(Dwg_Data* dwg, Dwg_Object_Object* object) {
  if (!object) return;
  Dwg_Object_Entity view{};
  view.num_eed = object->num_eed;
  view.eed = object->eed;
  AppendAcadAnnotativeEntityEed(dwg, &view);
  object->num_eed = view.num_eed;
  object->eed = view.eed;
}

void WriteAnnotativeEntityEed(Dwg_Data* dwg, Dwg_Object_Entity* ent,
                              const std::vector<std::string>* visibleScaleNames) {
  if (dwg == nullptr || ent == nullptr)
    return;
  std::vector<std::string> gos;
  gos.push_back(kGosurveyAnnotativeBlockEed);
  if (visibleScaleNames != nullptr && !visibleScaleNames->empty()) {
    const std::string csv = JoinAnnotativeVisibleScaleNames(*visibleScaleNames);
    if (!csv.empty()) {
      gos.push_back(kGosurveyAnnoVisScalesEed);
      gos.push_back(csv);
    }
  }
  AppendGosurveyStringEed(dwg, ent, gos);
  AppendAcadAnnotativeEntityEed(dwg, ent);
}

// Issue #622: persist the status-bar CANNOSCALE choice on *Model_Space (object EED shares entity
// layout per LibreDWG encode.c). AutoCAD ignores this; GoSurvey native reopen uses it before plot sync.
[[nodiscard]] bool ApplyGosurveyCannoscaleFromEed(const Dwg_Object_Entity* ent, AppCommandState& st) {
  if (ent == nullptr || ent->eed == nullptr || ent->num_eed == 0 || st.drawing.annotationScales.empty())
    return false;
  std::vector<std::string> strings;
  strings.reserve(static_cast<size_t>(ent->num_eed));
  for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
    std::string s;
    if (GosurveyEedCode0String(ent->eed[i].data, &s))
      strings.push_back(std::move(s));
  }
  for (size_t i = 0; i + 1 < strings.size(); ++i) {
    if (strings[i] != kGosurveyCannoscaleEedTag)
      continue;
    const std::string& scaleName = strings[i + 1];
    for (int j = 0; j < static_cast<int>(st.drawing.annotationScales.size()); ++j) {
      if (st.drawing.annotationScales[static_cast<size_t>(j)].name == scaleName) {
        st.currentAnnotationScaleIndex = j;
        return true;
      }
    }
    return false;
  }
  return false;
}

static void WriteGosurveyCannoscaleOnModelSpace(const AppCommandState& st, Dwg_Data* dwg) {
  if (dwg == nullptr || st.drawing.annotationScales.empty())
    return;
  const int ix = st.currentAnnotationScaleIndex;
  if (ix < 0 || ix >= static_cast<int>(st.drawing.annotationScales.size()))
    return;
  const std::string& scaleName = st.drawing.annotationScales[static_cast<size_t>(ix)].name;
  if (scaleName.empty())
    return;
  Dwg_Object* ms = dwg_model_space_object(dwg);
  if (ms == nullptr || ms->tio.object == nullptr)
    return;
  auto* eedHost = reinterpret_cast<Dwg_Object_Entity*>(ms->tio.object);
  AppendGosurveyStringEed(dwg, eedHost, {kGosurveyCannoscaleEedTag, scaleName});
}

// AutoCAD reads its active annotation scale from AcDbVariableDictionary.CANNOSCALE. Keep the
// GoSurvey EED copy for older GoSurvey versions, but write the native variable for other CAD apps.
static bool WriteNativeCannoscale(const AppCommandState& st, Dwg_Data* dwg) {
  if (dwg == nullptr || st.drawing.annotationScales.empty())
    return false;
  const int ix = st.currentAnnotationScaleIndex;
  if (ix < 0 || ix >= static_cast<int>(st.drawing.annotationScales.size()))
    return false;
  const std::string& scaleName = st.drawing.annotationScales[static_cast<size_t>(ix)].name;
  if (scaleName.empty())
    return false;

  BITCODE_H dictRef = dwg_find_dictionary(dwg, "AcDbVariableDictionary");
  Dwg_Object* dictShell = dictRef != nullptr ? dwg_ref_object_silent(dwg, dictRef) : nullptr;
  Dwg_Object_DICTIONARY* dict = dictShell != nullptr && dictShell->fixedtype == DWG_TYPE_DICTIONARY &&
                                        dictShell->tio.object != nullptr
                                    ? dictShell->tio.object->tio.DICTIONARY
                                    : nullptr;
  if (dict == nullptr) {
    dict = dwg_add_DICTIONARY(dwg, "AcDbVariableDictionary", nullptr, 0);
    if (dict == nullptr)
      return false;
    int error = 0;
    dictShell = dwg_obj_generic_to_object(dict, &error);
    if (dictShell == nullptr || error != 0)
      return false;
  }
  const std::uint64_t dictHandleValue = dictShell->handle.value;

  // Replace the existing value in place when present.
  for (BITCODE_BL i = 0; i < dict->numitems; ++i) {
    if (dict->texts == nullptr || dict->itemhandles == nullptr || dict->texts[i] == nullptr ||
        FromT(dwg, dict->texts[i]) != "CANNOSCALE")
      continue;
    Dwg_Object* existing = dict->itemhandles[i] != nullptr
                               ? dwg_ref_object_silent(dwg, dict->itemhandles[i])
                               : nullptr;
    if (existing != nullptr && existing->fixedtype == DWG_TYPE_DICTIONARYVAR &&
        existing->tio.object != nullptr && existing->tio.object->tio.DICTIONARYVAR != nullptr) {
      existing->tio.object->tio.DICTIONARYVAR->strvalue = dwg_add_u8_input(dwg, scaleName.c_str());
      return existing->tio.object->tio.DICTIONARYVAR->strvalue != nullptr;
    }
    break;
  }

  const BITCODE_BL idxObj = dwg->num_objects;
  const int added = dwg_add_object(dwg);
  if (added > 0)
    return false;
  if (added < 0)
    dwg_resolve_objectrefs_silent(dwg);
  int classNumber = -1;
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    if (dwg->dwg_class[i].dxfname != nullptr && std::strcmp(dwg->dwg_class[i].dxfname, "DICTIONARYVAR") == 0) {
      classNumber = dwg->dwg_class[i].number;
      break;
    }
  }
  if (classNumber < 0)
    classNumber = dwg_add_class(dwg, "DICTIONARYVAR", "AcDbDictionaryVar", "ObjectDBX Classes", false);
  if (classNumber < 0)
    return false;
  // dwg_add_object (and handle resolution) may move dwg->object, invalidating the
  // dictionary shell and its embedded dictionary pointer. Re-resolve by value.
  dictShell = dwg_resolve_handle_silent(dwg, dictHandleValue);
  if (dictShell == nullptr || dictShell->fixedtype != DWG_TYPE_DICTIONARY || dictShell->tio.object == nullptr ||
      dictShell->tio.object->tio.DICTIONARY == nullptr)
    return false;
  dict = dictShell->tio.object->tio.DICTIONARY;
  Dwg_Object* obj = &dwg->object[idxObj];
  obj->supertype = DWG_SUPERTYPE_OBJECT;
  obj->fixedtype = DWG_TYPE_DICTIONARYVAR;
  obj->type = static_cast<BITCODE_BS>(classNumber);
  obj->dxfname = (dwg->opts & DWG_OPTS_IN) ? _strdup("DICTIONARYVAR") : const_cast<char*>("DICTIONARYVAR");
  obj->name = (dwg->opts & DWG_OPTS_IN) ? _strdup("DICTIONARYVAR") : const_cast<char*>("DICTIONARYVAR");
  if (dwg_setup_DICTIONARYVAR(obj) != 0 || obj->tio.object == nullptr ||
      obj->tio.object->tio.DICTIONARYVAR == nullptr)
    return false;
  auto* var = obj->tio.object->tio.DICTIONARYVAR;
  var->schema = 0;
  var->strvalue = dwg_add_u8_input(dwg, scaleName.c_str());
  dwg_set_next_objhandle(obj);
  obj->tio.object->ownerhandle = dwg_add_handleref(dwg, 4, dictHandleValue, nullptr);
  if (var->strvalue == nullptr || obj->handle.value == 0)
    return false;
  dictShell = dwg_resolve_handle_silent(dwg, dictHandleValue);
  if (dictShell == nullptr || dictShell->fixedtype != DWG_TYPE_DICTIONARY || dictShell->tio.object == nullptr ||
      dictShell->tio.object->tio.DICTIONARY == nullptr)
    return false;
  dict = dictShell->tio.object->tio.DICTIONARY;
  return dwg_add_DICTIONARY_item(dict, "CANNOSCALE", obj->handle.value) != nullptr;
}
