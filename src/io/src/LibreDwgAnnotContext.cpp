#include "LibreDwgAnnotContext.hpp"

#include "CadCommands.hpp"
#include "CadEntities.hpp"
#include "DwgIo.hpp"
#include "LibreDwgCad.hpp"

#include <cstring>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <string_view>
#include <vector>

#if defined(__cplusplus) && !defined(restrict)
#define restrict
#endif
extern "C" {
#include <dwg.h>
#include <dwg_api.h>
}

extern "C" void dwg_set_next_objhandle(Dwg_Object* obj);
extern "C" void dwg_resolve_objectrefs_silent(Dwg_Data* dwg);

namespace {

struct ImportStats {
  int contextObjects = 0;
  int defaultContextMerged = 0;
};

ImportStats gStats{};

bool ContextTextIsWide(const Dwg_Data& dwg) {
  return dwg.header.from_version >= R_2007 &&
      (!(dwg.opts & DWG_OPTS_IN) || (dwg.opts & DWG_OPTS_TU));
}

const Dwg_Object* ContextDictionaryItem(const Dwg_Data& dwg, const Dwg_Object_DICTIONARY& dictionary,
                                       const char* name) {
  if (!dictionary.texts || !dictionary.itemhandles) return nullptr;
  for (BITCODE_BL i = 0; i < dictionary.numitems; ++i) {
    if (libredwgcad_detail::DecodeDwgString(dictionary.texts[i], ContextTextIsWide(dwg)) == name &&
        dictionary.itemhandles[i])
      return dwg_resolve_handle_silent(const_cast<Dwg_Data*>(&dwg), dictionary.itemhandles[i]->absolute_ref);
  }
  return nullptr;
}

[[nodiscard]] bool IsAnnotationContextType(Dwg_Object_Type ty) {
  switch (ty) {
  case DWG_TYPE_CONTEXTDATAMANAGER:
  case DWG_TYPE_MTEXTOBJECTCONTEXTDATA:
  case DWG_TYPE_TEXTOBJECTCONTEXTDATA:
  case DWG_TYPE_BLKREFOBJECTCONTEXTDATA:
  case DWG_TYPE_LEADEROBJECTCONTEXTDATA:
  case DWG_TYPE_MLEADEROBJECTCONTEXTDATA:
  case DWG_TYPE_ALDIMOBJECTCONTEXTDATA:
  case DWG_TYPE_ANGDIMOBJECTCONTEXTDATA:
  case DWG_TYPE_DMDIMOBJECTCONTEXTDATA:
  case DWG_TYPE_ORDDIMOBJECTCONTEXTDATA:
  case DWG_TYPE_RADIMOBJECTCONTEXTDATA:
  case DWG_TYPE_RADIMLGOBJECTCONTEXTDATA:
  case DWG_TYPE_FCFOBJECTCONTEXTDATA:
  case DWG_TYPE_MTEXTATTRIBUTEOBJECTCONTEXTDATA:
  case DWG_TYPE_ANNOTSCALEOBJECTCONTEXTDATA:
  case DWG_TYPE_ACDB_HATCHSCALECONTEXTDATA_CLASS:
  case DWG_TYPE_ACDB_HATCHVIEWCONTEXTDATA_CLASS:
    return true;
  default:
    return false;
  }
}

[[nodiscard]] bool ContextObjectIsDefault(const Dwg_Object* ctxObj) {
  assert(ctxObj != nullptr && ctxObj->tio.object != nullptr);
  switch (ctxObj->fixedtype) {
  case DWG_TYPE_MTEXTOBJECTCONTEXTDATA:
    return ctxObj->tio.object->tio.MTEXTOBJECTCONTEXTDATA != nullptr &&
           ctxObj->tio.object->tio.MTEXTOBJECTCONTEXTDATA->is_default != 0;
  case DWG_TYPE_TEXTOBJECTCONTEXTDATA:
    return ctxObj->tio.object->tio.TEXTOBJECTCONTEXTDATA != nullptr &&
           ctxObj->tio.object->tio.TEXTOBJECTCONTEXTDATA->is_default != 0;
  case DWG_TYPE_MLEADEROBJECTCONTEXTDATA:
    return ctxObj->tio.object->tio.MLEADEROBJECTCONTEXTDATA != nullptr &&
           ctxObj->tio.object->tio.MLEADEROBJECTCONTEXTDATA->is_default != 0;
  case DWG_TYPE_ACDB_HATCHSCALECONTEXTDATA_CLASS:
  case DWG_TYPE_ANNOTSCALEOBJECTCONTEXTDATA:
    return ctxObj->tio.object->tio.ANNOTSCALEOBJECTCONTEXTDATA != nullptr &&
           ctxObj->tio.object->tio.ANNOTSCALEOBJECTCONTEXTDATA->is_default != 0;
  default:
    return false;
  }
}

[[nodiscard]] const Dwg_Object* ContextManagerFromDictionary(const Dwg_Data* dwg,
                                                           const Dwg_Object_DICTIONARY* dict) {
  assert(dwg != nullptr);
  if (dict == nullptr || dict->texts == nullptr || dict->itemhandles == nullptr)
    return nullptr;
  for (BITCODE_BL i = 0; i < dict->numitems; ++i) {
    const auto key = libredwgcad_detail::DecodeDwgString(dict->texts[i], ContextTextIsWide(*dwg));
    if (key != "AcDbContextDataManager")
      continue;
    if (dict->itemhandles[i] == nullptr || dict->itemhandles[i]->absolute_ref == 0)
      return nullptr;
    return dwg_resolve_handle_silent(const_cast<Dwg_Data*>(dwg), dict->itemhandles[i]->absolute_ref);
  }
  return nullptr;
}

[[nodiscard]] const Dwg_Object* ResolveContextManagerObject(const Dwg_Data* dwg,
                                                            const Dwg_Object_Entity* ent) {
  assert(dwg != nullptr && ent != nullptr);
  if (ent->xdicobjhandle != nullptr && ent->xdicobjhandle->absolute_ref != 0) {
    Dwg_Object* xdictObj =
        dwg_resolve_handle_silent(const_cast<Dwg_Data*>(dwg), ent->xdicobjhandle->absolute_ref);
    if (xdictObj != nullptr && xdictObj->fixedtype == DWG_TYPE_DICTIONARY &&
        xdictObj->tio.object != nullptr) {
      const Dwg_Object* mgr = ContextManagerFromDictionary(dwg, xdictObj->tio.object->tio.DICTIONARY);
      if (mgr != nullptr)
        return mgr;
    }
  }
  const Dwg_Object* entObj = &dwg->object[ent->objid];
  const BITCODE_HV entHandle = entObj->handle.value;
  if (entHandle == 0)
    return nullptr;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_DICTIONARY || o->tio.object == nullptr)
      continue;
    const Dwg_Object_Object* obj = o->tio.object;
    if (obj->ownerhandle == nullptr || obj->ownerhandle->absolute_ref != entHandle)
      continue;
    const Dwg_Object* mgr = ContextManagerFromDictionary(dwg, obj->tio.DICTIONARY);
    if (mgr != nullptr)
      return mgr;
  }
  return nullptr;
}

/// The annotation context objects of an entity's context manager, in stored order: AutoCAD's
/// dictionary form (ACDB_ANNOTATIONSCALES) or LibreDWG's CONTEXTDATAMANAGER form.
[[nodiscard]] std::vector<const Dwg_Object*> ContextObjectsFromManager(const Dwg_Data* dwg,
                                                                       const Dwg_Object* mgrShell) {
  assert(dwg != nullptr && mgrShell != nullptr);
  std::vector<const Dwg_Object*> out;
  const auto add = [&](const BITCODE_H ref) {
    if (ref == nullptr || ref->absolute_ref == 0) return;
    const Dwg_Object* context = dwg_resolve_handle_silent(const_cast<Dwg_Data*>(dwg), ref->absolute_ref);
    if (context != nullptr && IsAnnotationContextType(context->fixedtype)) out.push_back(context);
  };
  if (mgrShell->fixedtype == DWG_TYPE_DICTIONARY && mgrShell->tio.object) {
    const auto* scales = ContextDictionaryItem(*dwg, *mgrShell->tio.object->tio.DICTIONARY,
                                              "ACDB_ANNOTATIONSCALES");
    if (!scales || scales->fixedtype != DWG_TYPE_DICTIONARY || !scales->tio.object) return out;
    const auto* dictionary = scales->tio.object->tio.DICTIONARY;
    if (dictionary->itemhandles != nullptr)
      for (BITCODE_BL i = 0; i < dictionary->numitems; ++i) add(dictionary->itemhandles[i]);
    return out;
  }
  if (mgrShell->fixedtype != DWG_TYPE_CONTEXTDATAMANAGER || mgrShell->tio.object == nullptr)
    return out;
  const Dwg_Object_CONTEXTDATAMANAGER* mgr = mgrShell->tio.object->tio.CONTEXTDATAMANAGER;
  if (mgr == nullptr || mgr->num_submgrs < 1 || mgr->submgrs == nullptr)
    return out;
  const Dwg_CONTEXTDATA_submgr& sub = mgr->submgrs[0];
  if (sub.entries != nullptr)
    for (BITCODE_BL i = 0; i < sub.num_entries; ++i) add(sub.entries[i].itemhandle);
  return out;
}

[[nodiscard]] const Dwg_Object* ResolveDefaultContextFromManager(const Dwg_Data* dwg,
                                                                 const Dwg_Object* mgrShell) {
  const std::vector<const Dwg_Object*> contexts = ContextObjectsFromManager(dwg, mgrShell);
  for (const Dwg_Object* context : contexts)
    if (ContextObjectIsDefault(context)) return context;
  return contexts.empty() ? nullptr : contexts.front();
}

/// The SCALE an annotation context names, or null.
[[nodiscard]] const Dwg_Object_SCALE* ContextScale(const Dwg_Data* dwg, const Dwg_Object* context,
                                                  std::uint64_t* scaleHandle) {
  assert(dwg != nullptr && context != nullptr && context->tio.object != nullptr);
  BITCODE_H ref = nullptr;
  if (context->fixedtype == DWG_TYPE_MTEXTOBJECTCONTEXTDATA && context->tio.object->tio.MTEXTOBJECTCONTEXTDATA)
    ref = context->tio.object->tio.MTEXTOBJECTCONTEXTDATA->scale;
  else if (context->fixedtype == DWG_TYPE_TEXTOBJECTCONTEXTDATA && context->tio.object->tio.TEXTOBJECTCONTEXTDATA)
    ref = context->tio.object->tio.TEXTOBJECTCONTEXTDATA->scale;
  else if (context->fixedtype == DWG_TYPE_ALDIMOBJECTCONTEXTDATA && context->tio.object->tio.ALDIMOBJECTCONTEXTDATA)
    ref = context->tio.object->tio.ALDIMOBJECTCONTEXTDATA->scale;
  else if (context->fixedtype == DWG_TYPE_ANGDIMOBJECTCONTEXTDATA && context->tio.object->tio.ANGDIMOBJECTCONTEXTDATA)
    ref = context->tio.object->tio.ANGDIMOBJECTCONTEXTDATA->scale;
  if (ref == nullptr || ref->absolute_ref == 0)
    return nullptr;
  const Dwg_Object* scale = dwg_resolve_handle_silent(const_cast<Dwg_Data*>(dwg), ref->absolute_ref);
  if (scale == nullptr || scale->fixedtype != DWG_TYPE_SCALE || scale->tio.object == nullptr)
    return nullptr;
  if (scaleHandle != nullptr)
    *scaleHandle = scale->handle.value;
  return scale->tio.object->tio.SCALE;
}

[[nodiscard]] int CountContextObjectsImpl(const Dwg_Data* dwg) {
  assert(dwg != nullptr);
  int n = 0;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    if (IsAnnotationContextType(dwg->object[i].fixedtype))
      ++n;
    else if (dwg->object[i].fixedtype == DWG_TYPE_DICTIONARY && dwg->object[i].tio.object &&
             ContextDictionaryItem(*dwg, *dwg->object[i].tio.object->tio.DICTIONARY, "ACDB_ANNOTATIONSCALES"))
      ++n;
  }
  return n;
}

void LinkOwnedObject(Dwg_Data* dwg, Dwg_Object_Object* child, BITCODE_HV ownerHandle) {
  assert(dwg != nullptr && child != nullptr);
  child->ownerhandle = dwg_add_handleref(dwg, 4, ownerHandle, nullptr);
  child->num_reactors = 1;
  child->reactors = static_cast<BITCODE_H*>(std::calloc(1, sizeof(BITCODE_H)));
  if (child->reactors != nullptr)
    child->reactors[0] = dwg_add_handleref(dwg, 4, ownerHandle, nullptr);
  else
    child->num_reactors = 0;
}

[[nodiscard]] int EnsureContextManagerClass(Dwg_Data* dwg) {
  assert(dwg != nullptr && dwg->dwg_class != nullptr);
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    const char* dxfname = dwg->dwg_class[i].dxfname;
    if (dxfname != nullptr && std::strcmp(dxfname, "CONTEXTDATAMANAGER") == 0)
      return static_cast<int>(dwg->dwg_class[i].number);
  }
  return dwg_add_class(dwg, "CONTEXTDATAMANAGER", "AcDbContextDataManager", "ObjectDBX Classes", false);
}

[[nodiscard]] int EnsureClassByDxfNames(Dwg_Data* dwg, const char* const* dxfCandidates, size_t nCandidates,
                                        const char* addDxf, const char* cppName) {
  assert(dwg != nullptr && dwg->dwg_class != nullptr);
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    const char* dxfname = dwg->dwg_class[i].dxfname;
    if (dxfname == nullptr)
      continue;
    for (size_t j = 0; j < nCandidates; ++j) {
      if (dxfCandidates[j] != nullptr && std::strcmp(dxfname, dxfCandidates[j]) == 0)
        return static_cast<int>(dwg->dwg_class[i].number);
    }
  }
  return dwg_add_class(dwg, addDxf, cppName, "ObjectDBX Classes", false);
}

[[nodiscard]] int EnsureMtextContextClass(Dwg_Data* dwg) {
  static const char* kNames[] = {"MTEXTOBJECTCONTEXTDATA", "ACDB_MTEXTOBJECTCONTEXTDATA_CLASS"};
  return EnsureClassByDxfNames(dwg, kNames, 2, "ACDB_MTEXTOBJECTCONTEXTDATA_CLASS", "AcDbMTextObjectContextData");
}

[[nodiscard]] int EnsureTextContextClass(Dwg_Data* dwg) {
  static const char* kNames[] = {"TEXTOBJECTCONTEXTDATA", "ACDB_TEXTOBJECTCONTEXTDATA_CLASS"};
  return EnsureClassByDxfNames(dwg, kNames, 2, "ACDB_TEXTOBJECTCONTEXTDATA_CLASS", "AcDbTextObjectContextData");
}

[[nodiscard]] int EnsureBlkrefContextClass(Dwg_Data* dwg) {
  static const char* kNames[] = {"BLKREFOBJECTCONTEXTDATA", "ACDB_BLKREFOBJECTCONTEXTDATA_CLASS"};
  return EnsureClassByDxfNames(dwg, kNames, 2, "ACDB_BLKREFOBJECTCONTEXTDATA_CLASS", "AcDbBlkrefObjectContextData");
}

[[nodiscard]] int EnsureAldimContextClass(Dwg_Data* dwg) {
  static const char* kNames[] = {"ALDIMOBJECTCONTEXTDATA", "ACDB_ALDIMOBJECTCONTEXTDATA_CLASS"};
  return EnsureClassByDxfNames(dwg, kNames, 2, "ACDB_ALDIMOBJECTCONTEXTDATA_CLASS",
                               "AcDbAlignedDimensionObjectContextData");
}

[[nodiscard]] int EnsureAngdimContextClass(Dwg_Data* dwg) {
  static const char* kNames[] = {"ANGDIMOBJECTCONTEXTDATA", "ACDB_ANGDIMOBJECTCONTEXTDATA_CLASS"};
  return EnsureClassByDxfNames(dwg, kNames, 2, "ACDB_ANGDIMOBJECTCONTEXTDATA_CLASS",
                               "AcDbAngularDimensionObjectContextData");
}

[[nodiscard]] int EnsureMleaderContextClass(Dwg_Data* dwg) {
  static const char* kNames[] = {"MLEADEROBJECTCONTEXTDATA", "ACDB_MLEADEROBJECTCONTEXTDATA_CLASS"};
  return EnsureClassByDxfNames(dwg, kNames, 2, "ACDB_MLEADEROBJECTCONTEXTDATA_CLASS",
                               "AcDbMLeaderObjectContextData");
}

[[nodiscard]] int EnsureAnnotScaleOnlyContextClass(Dwg_Data* dwg) {
  static const char* kNames[] = {"ANNOTSCALEOBJECTCONTEXTDATA", "ACDB_ANNOTSCALEOBJECTCONTEXTDATA_CLASS"};
  return EnsureClassByDxfNames(dwg, kNames, 2, "ACDB_ANNOTSCALEOBJECTCONTEXTDATA_CLASS",
                               "AcDbAnnotScaleObjectContextData");
}

[[nodiscard]] Dwg_Object* AppendObjectShell(Dwg_Data* dwg, Dwg_Object_Type fixedtype, int classNumber,
                                            const char* dxfName, const char* objName) {
  assert(dwg != nullptr && dxfName != nullptr && objName != nullptr);
  const BITCODE_BL idx = dwg->num_objects;
  const int added = dwg_add_object(dwg);
  if (added > 0)
    return nullptr;
  if (added < 0)
    dwg_resolve_objectrefs_silent(dwg);
  Dwg_Object* obj = &dwg->object[idx];
  obj->supertype = DWG_SUPERTYPE_OBJECT;
  obj->fixedtype = fixedtype;
  obj->type = static_cast<BITCODE_BS>(classNumber);
  obj->dxfname = (dwg->opts & DWG_OPTS_IN) ? _strdup(dxfName) : const_cast<char*>(dxfName);
  obj->name = (dwg->opts & DWG_OPTS_IN) ? _strdup(objName) : const_cast<char*>(objName);
  obj->tio.object = static_cast<Dwg_Object_Object*>(std::calloc(1, sizeof(Dwg_Object_Object)));
  if (obj->tio.object == nullptr)
    return nullptr;
  obj->tio.object->objid = obj->index;
  obj->tio.object->dwg = dwg;
  dwg_set_next_objhandle(obj);
  return obj;
}

void InitAnnotScaleBase(Dwg_Data* dwg, Dwg_Object* ctxObj, BITCODE_HV scaleAbsRef, bool isDefault) {
  assert(dwg != nullptr && ctxObj != nullptr && ctxObj->tio.object != nullptr);
  const BITCODE_BS ver = dwg->header.version >= R_2010 ? static_cast<BITCODE_BS>(4) : static_cast<BITCODE_BS>(3);
  switch (ctxObj->fixedtype) {
  case DWG_TYPE_MTEXTOBJECTCONTEXTDATA: {
    auto* ctx = ctxObj->tio.object->tio.MTEXTOBJECTCONTEXTDATA;
    if (ctx != nullptr) {
      ctx->class_version = ver;
      ctx->is_default = isDefault ? 1 : 0;
      ctx->scale = dwg_add_handleref(dwg, 5, scaleAbsRef, ctxObj);
    }
    break;
  }
  case DWG_TYPE_TEXTOBJECTCONTEXTDATA: {
    auto* ctx = ctxObj->tio.object->tio.TEXTOBJECTCONTEXTDATA;
    if (ctx != nullptr) {
      ctx->class_version = ver;
      ctx->is_default = isDefault ? 1 : 0;
      ctx->scale = dwg_add_handleref(dwg, 5, scaleAbsRef, ctxObj);
    }
    break;
  }
  case DWG_TYPE_BLKREFOBJECTCONTEXTDATA: {
    auto* ctx = ctxObj->tio.object->tio.BLKREFOBJECTCONTEXTDATA;
    if (ctx != nullptr) {
      ctx->class_version = ver;
      ctx->is_default = isDefault ? 1 : 0;
      ctx->scale = dwg_add_handleref(dwg, 5, scaleAbsRef, ctxObj);
    }
    break;
  }
  case DWG_TYPE_ALDIMOBJECTCONTEXTDATA: {
    auto* ctx = ctxObj->tio.object->tio.ALDIMOBJECTCONTEXTDATA;
    if (ctx != nullptr) {
      ctx->class_version = ver;
      ctx->is_default = isDefault ? 1 : 0;
      ctx->scale = dwg_add_handleref(dwg, 5, scaleAbsRef, ctxObj);
    }
    break;
  }
  case DWG_TYPE_ANGDIMOBJECTCONTEXTDATA: {
    auto* ctx = ctxObj->tio.object->tio.ANGDIMOBJECTCONTEXTDATA;
    if (ctx != nullptr) {
      ctx->class_version = ver;
      ctx->is_default = isDefault ? 1 : 0;
      ctx->scale = dwg_add_handleref(dwg, 5, scaleAbsRef, ctxObj);
    }
    break;
  }
  case DWG_TYPE_MLEADEROBJECTCONTEXTDATA: {
    auto* ctx = ctxObj->tio.object->tio.MLEADEROBJECTCONTEXTDATA;
    if (ctx != nullptr) {
      ctx->class_version = ver;
      ctx->is_default = isDefault ? 1 : 0;
      ctx->scale = dwg_add_handleref(dwg, 5, scaleAbsRef, ctxObj);
    }
    break;
  }
  case DWG_TYPE_ACDB_HATCHSCALECONTEXTDATA_CLASS:
  case DWG_TYPE_ANNOTSCALEOBJECTCONTEXTDATA: {
    auto* ctx = ctxObj->tio.object->tio.ANNOTSCALEOBJECTCONTEXTDATA;
    if (ctx != nullptr) {
      ctx->class_version = ver;
      ctx->is_default = isDefault ? 1 : 0;
      ctx->scale = dwg_add_handleref(dwg, 5, scaleAbsRef, ctxObj);
    }
    break;
  }
  default:
    break;
  }
}

[[nodiscard]] Dwg_Object* AppendMtextContextObject(Dwg_Data* dwg, const Dwg_Entity_MTEXT* src,
                                                   BITCODE_HV scaleAbsRef, bool isDefault, double sizeFactor) {
  assert(dwg != nullptr && src != nullptr);
  const int classNumber = EnsureMtextContextClass(dwg);
  if (classNumber < 0)
    return nullptr;
  Dwg_Object* obj =
      AppendObjectShell(dwg, DWG_TYPE_MTEXTOBJECTCONTEXTDATA, classNumber, "ACDB_MTEXTOBJECTCONTEXTDATA_CLASS",
                        "MTEXTOBJECTCONTEXTDATA");
  if (obj == nullptr || dwg_setup_MTEXTOBJECTCONTEXTDATA(obj) != 0)
    return nullptr;
  Dwg_Object_MTEXTOBJECTCONTEXTDATA* ctx = obj->tio.object->tio.MTEXTOBJECTCONTEXTDATA;
  if (ctx == nullptr)
    return nullptr;
  InitAnnotScaleBase(dwg, obj, scaleAbsRef, isDefault);
  ctx->attachment = src->attachment;
  ctx->ins_pt = src->ins_pt;
  ctx->x_axis_dir = src->x_axis_dir;
  // Issue #1685: a context holds the frame as it is at its own scale.
  ctx->rect_width = src->rect_width * sizeFactor;
  ctx->rect_height = src->rect_height * sizeFactor;
  ctx->extents_width = (src->extents_width > 0.0 ? src->extents_width : src->rect_width) * sizeFactor;
  ctx->extents_height = (src->extents_height > 0.0 ? src->extents_height : src->rect_height) * sizeFactor;
  ctx->column_type = src->column_type;
  return obj;
}

[[nodiscard]] Dwg_Object* AppendTextContextObject(Dwg_Data* dwg, const Dwg_Entity_TEXT* src, BITCODE_HV scaleAbsRef,
                                                  bool isDefault) {
  assert(dwg != nullptr && src != nullptr);
  const int classNumber = EnsureTextContextClass(dwg);
  if (classNumber < 0)
    return nullptr;
  Dwg_Object* obj = AppendObjectShell(dwg, DWG_TYPE_TEXTOBJECTCONTEXTDATA, classNumber,
                                      "ACDB_TEXTOBJECTCONTEXTDATA_CLASS", "TEXTOBJECTCONTEXTDATA");
  if (obj == nullptr || dwg_setup_TEXTOBJECTCONTEXTDATA(obj) != 0)
    return nullptr;
  Dwg_Object_TEXTOBJECTCONTEXTDATA* ctx = obj->tio.object->tio.TEXTOBJECTCONTEXTDATA;
  if (ctx == nullptr)
    return nullptr;
  InitAnnotScaleBase(dwg, obj, scaleAbsRef, isDefault);
  ctx->horizontal_mode = src->horiz_alignment;
  ctx->rotation = src->rotation;
  ctx->ins_pt.x = src->ins_pt.x;
  ctx->ins_pt.y = src->ins_pt.y;
  ctx->alignment_pt.x = src->alignment_pt.x;
  ctx->alignment_pt.y = src->alignment_pt.y;
  return obj;
}

[[nodiscard]] Dwg_Object* AppendBlkrefContextObject(Dwg_Data* dwg, const Dwg_Entity_INSERT* src,
                                                    BITCODE_HV scaleAbsRef, bool isDefault) {
  assert(dwg != nullptr && src != nullptr);
  const int classNumber = EnsureBlkrefContextClass(dwg);
  if (classNumber < 0)
    return nullptr;
  Dwg_Object* obj = AppendObjectShell(dwg, DWG_TYPE_BLKREFOBJECTCONTEXTDATA, classNumber,
                                      "ACDB_BLKREFOBJECTCONTEXTDATA_CLASS", "BLKREFOBJECTCONTEXTDATA");
  if (obj == nullptr || dwg_setup_BLKREFOBJECTCONTEXTDATA(obj) != 0)
    return nullptr;
  Dwg_Object_BLKREFOBJECTCONTEXTDATA* ctx = obj->tio.object->tio.BLKREFOBJECTCONTEXTDATA;
  if (ctx == nullptr)
    return nullptr;
  InitAnnotScaleBase(dwg, obj, scaleAbsRef, isDefault);
  ctx->rotation = src->rotation;
  ctx->ins_pt = src->ins_pt;
  ctx->scale_factor.x = src->scale.x;
  ctx->scale_factor.y = src->scale.y;
  ctx->scale_factor.z = src->scale.z;
  return obj;
}

void FillOcdDimension(Dwg_OCD_Dimension* dim, const Dwg_DIMENSION_common* common) {
  assert(dim != nullptr && common != nullptr);
  dim->def_pt.x = common->text_midpt.x;
  dim->def_pt.y = common->text_midpt.y;
  dim->text_rotation = common->text_rotation;
  dim->is_def_textloc = 1;
  dim->block = common->block;
}

[[nodiscard]] Dwg_Object* AppendAldimContextObject(Dwg_Data* dwg, const Dwg_DIMENSION_common* common,
                                                   BITCODE_HV scaleAbsRef, bool isDefault) {
  assert(dwg != nullptr && common != nullptr);
  const int classNumber = EnsureAldimContextClass(dwg);
  if (classNumber < 0)
    return nullptr;
  Dwg_Object* obj = AppendObjectShell(dwg, DWG_TYPE_ALDIMOBJECTCONTEXTDATA, classNumber,
                                      "ACDB_ALDIMOBJECTCONTEXTDATA_CLASS", "ALDIMOBJECTCONTEXTDATA");
  if (obj == nullptr || dwg_setup_ALDIMOBJECTCONTEXTDATA(obj) != 0)
    return nullptr;
  Dwg_Object_ALDIMOBJECTCONTEXTDATA* ctx = obj->tio.object->tio.ALDIMOBJECTCONTEXTDATA;
  if (ctx == nullptr)
    return nullptr;
  InitAnnotScaleBase(dwg, obj, scaleAbsRef, isDefault);
  FillOcdDimension(&ctx->dimension, common);
  ctx->dimline_pt = common->def_pt;
  return obj;
}

[[nodiscard]] Dwg_Object* AppendAngdimContextObject(Dwg_Data* dwg, const Dwg_DIMENSION_common* common,
                                                    BITCODE_HV scaleAbsRef, bool isDefault) {
  assert(dwg != nullptr && common != nullptr);
  const int classNumber = EnsureAngdimContextClass(dwg);
  if (classNumber < 0)
    return nullptr;
  Dwg_Object* obj = AppendObjectShell(dwg, DWG_TYPE_ANGDIMOBJECTCONTEXTDATA, classNumber,
                                      "ACDB_ANGDIMOBJECTCONTEXTDATA_CLASS", "ANGDIMOBJECTCONTEXTDATA");
  if (obj == nullptr)
    return nullptr;
  auto* ctx = static_cast<Dwg_Object_ANGDIMOBJECTCONTEXTDATA*>(std::calloc(1, sizeof(Dwg_Object_ANGDIMOBJECTCONTEXTDATA)));
  if (ctx == nullptr)
    return nullptr;
  obj->tio.object->tio.ANGDIMOBJECTCONTEXTDATA = ctx;
  ctx->parent = obj->tio.object;
  InitAnnotScaleBase(dwg, obj, scaleAbsRef, isDefault);
  FillOcdDimension(&ctx->dimension, common);
  ctx->arc_pt = common->def_pt;
  return obj;
}

template <typename T>
T* CopyContextArray(const T* source, std::size_t count) {
  if (count == 0 || source == nullptr) return nullptr;
  auto* copy = static_cast<T*>(std::calloc(count, sizeof(T)));
  if (copy) std::memcpy(copy, source, count * sizeof(T));
  return copy;
}

BITCODE_T CopyContextText(const Dwg_Data& dwg, BITCODE_T source) {
  if (!source) return nullptr;
  const bool wide = ContextTextIsWide(dwg);
  std::size_t bytes = 0;
  if (wide) {
    const auto* text = reinterpret_cast<const std::uint16_t*>(source);
    while (text[bytes / 2] != 0) bytes += 2;
    bytes += 2;
  } else bytes = std::strlen(source) + 1;
  return CopyContextArray(source, bytes);
}

// Scale contexts own independent geometry/text buffers. Handle references are drawing-global,
// while vector and string fields are freed by each record's codec.
bool CopyMleaderContext(Dwg_Data& dwg, const Dwg_MLEADER_AnnotContext& source,
                        Dwg_MLEADER_AnnotContext* target) {
  *target = source;
  target->leaders = nullptr;
  if (source.has_content_txt) {
    target->content.txt.default_text = nullptr;
    target->content.txt.col_sizes = nullptr;
    target->content.txt.default_text = CopyContextText(dwg, source.content.txt.default_text);
    target->content.txt.col_sizes = CopyContextArray(source.content.txt.col_sizes, source.content.txt.num_col_sizes);
    if ((source.content.txt.default_text && !target->content.txt.default_text) ||
        (source.content.txt.num_col_sizes && !target->content.txt.col_sizes)) return false;
  } else if (source.has_content_blk) {
    target->content.blk.transform = CopyContextArray(source.content.blk.transform, 16);
    if (source.content.blk.transform && !target->content.blk.transform) return false;
  }
  target->leaders = CopyContextArray(source.leaders, source.num_leaders);
  if (source.num_leaders && !target->leaders) return false;
  for (BITCODE_BL i = 0; i < source.num_leaders; ++i) {
    target->leaders[i].parent = nullptr;
    target->leaders[i].lines = nullptr;
    target->leaders[i].breaks = nullptr;
  }
  for (BITCODE_BL i = 0; i < source.num_leaders; ++i) {
    const auto& from = source.leaders[i];
    auto& to = target->leaders[i];
    to.breaks = CopyContextArray(from.breaks, from.num_breaks);
    to.lines = CopyContextArray(from.lines, from.num_lines);
    if ((from.num_breaks && !to.breaks) || (from.num_lines && !to.lines)) return false;
    for (BITCODE_BL j = 0; j < from.num_lines; ++j) {
      to.lines[j].parent = &to;
      to.lines[j].points = nullptr;
      to.lines[j].breaks = nullptr;
    }
    for (BITCODE_BL j = 0; j < from.num_lines; ++j) {
      to.lines[j].points = CopyContextArray(from.lines[j].points, from.lines[j].num_points);
      to.lines[j].breaks = CopyContextArray(from.lines[j].breaks, from.lines[j].num_breaks);
      if ((from.lines[j].num_points && !to.lines[j].points) ||
          (from.lines[j].num_breaks && !to.lines[j].breaks)) return false;
    }
  }
  return true;
}

[[nodiscard]] Dwg_Object* AppendMleaderContextObject(Dwg_Data* dwg, const Dwg_Entity_MULTILEADER* source,
                                                    BITCODE_HV scaleAbsRef, bool isDefault) {
  assert(dwg != nullptr);
  const int classNumber = EnsureMleaderContextClass(dwg);
  if (classNumber < 0)
    return nullptr;
  Dwg_Object* obj = AppendObjectShell(dwg, DWG_TYPE_MLEADEROBJECTCONTEXTDATA, classNumber,
                                      "ACDB_MLEADEROBJECTCONTEXTDATA_CLASS", "MLEADEROBJECTCONTEXTDATA");
  if (obj == nullptr)
    return nullptr;
  auto* ctx = static_cast<Dwg_Object_MLEADEROBJECTCONTEXTDATA*>(
      std::calloc(1, sizeof(Dwg_Object_MLEADEROBJECTCONTEXTDATA)));
  if (ctx == nullptr)
    return nullptr;
  obj->tio.object->tio.MLEADEROBJECTCONTEXTDATA = ctx;
  ctx->parent = obj->tio.object;
  InitAnnotScaleBase(dwg, obj, scaleAbsRef, isDefault);
  if (source == nullptr || !CopyMleaderContext(*dwg, source->ctx, &ctx->ctx)) return nullptr;
  return obj;
}

[[nodiscard]] Dwg_Object* AppendHatchScaleContextObject(Dwg_Data* dwg, BITCODE_HV scaleAbsRef, bool isDefault) {
  assert(dwg != nullptr);
  const int classNumber = EnsureAnnotScaleOnlyContextClass(dwg);
  if (classNumber < 0)
    return nullptr;
  Dwg_Object* obj = AppendObjectShell(dwg, DWG_TYPE_ANNOTSCALEOBJECTCONTEXTDATA, classNumber,
                                      "ACDB_ANNOTSCALEOBJECTCONTEXTDATA_CLASS", "ANNOTSCALEOBJECTCONTEXTDATA");
  if (obj == nullptr)
    return nullptr;
  auto* ctx = static_cast<Dwg_Object_ANNOTSCALEOBJECTCONTEXTDATA*>(
      std::calloc(1, sizeof(Dwg_Object_ANNOTSCALEOBJECTCONTEXTDATA)));
  if (ctx == nullptr)
    return nullptr;
  obj->tio.object->tio.ANNOTSCALEOBJECTCONTEXTDATA = ctx;
  ctx->parent = obj->tio.object;
  InitAnnotScaleBase(dwg, obj, scaleAbsRef, isDefault);
  return obj;
}

[[nodiscard]] CadAnnotation AnnotHostFromFilledRegion(const CadFilledRegion& fr) {
  CadAnnotation host;
  host.annotative = fr.annotative;
  host.annotativeVisibleScaleNames = fr.annotativeVisibleScaleNames;
  return host;
}

[[nodiscard]] CadAnnotation AnnotHostFromMultileader(const CadMultileader& ml) {
  CadAnnotation host;
  host.annotative = ml.annotative;
  host.annotativeVisibleScaleNames = ml.annotativeVisibleScaleNames;
  return host;
}

[[nodiscard]] std::vector<const CadAnnotationScale*> ScalesForExport(const CadAnnotation& an,
                                                                     const AppCommandState& st) {
  std::vector<const CadAnnotationScale*> out;
  if (!an.annotativeVisibleScaleNames.empty()) {
    for (const std::string& vn : an.annotativeVisibleScaleNames) {
      for (const CadAnnotationScale& s : st.drawing.annotationScales) {
        if (s.name == vn) {
          out.push_back(&s);
          break;
        }
      }
    }
  } else {
    for (const CadAnnotationScale& s : st.drawing.annotationScales)
      out.push_back(&s);
  }
  if (out.empty() && !st.drawing.annotationScales.empty())
    out.push_back(&st.drawing.annotationScales[static_cast<size_t>(std::max(st.currentAnnotationScaleIndex, 0))]);
  return out;
}

[[nodiscard]] std::string DefaultScaleName(const AppCommandState& st) {
  if (st.currentAnnotationScaleIndex >= 0 &&
      st.currentAnnotationScaleIndex < static_cast<int>(st.drawing.annotationScales.size()))
    return st.drawing.annotationScales[static_cast<size_t>(st.currentAnnotationScaleIndex)].name;
  return {};
}

enum class CtxObjectKind { Mtext, Text, Blkref, Aldim, Angdim, Mleader, HatchScale };

struct ContextSource {
  CtxObjectKind kind;
  const Dwg_Entity_MTEXT* mtext;
  const Dwg_Entity_TEXT* text;
  const Dwg_Entity_INSERT* insert;
  const Dwg_DIMENSION_common* dimension;
  const Dwg_Entity_MULTILEADER* mleader = nullptr;
  double writtenUnitsPerPlottedInch = 0.0;  ///< MTEXT: scale the entity was written at; 0 = same frame everywhere
};

struct ContextPair {
  const CadAnnotationScale* scale;
  BITCODE_BL objectIndex;
};

[[nodiscard]] Dwg_Object* MakeContextObject(Dwg_Data* dwg, const ContextSource& src, BITCODE_HV scaleAbsRef,
                                            bool isDefault, const CadAnnotationScale& scale) {
  assert(dwg != nullptr);
  switch (src.kind) {
  case CtxObjectKind::Mtext: {
    const double scaleMup = CadAnnotationScaleModelUnitsPerPlottedInch(scale);
    const double factor = src.writtenUnitsPerPlottedInch > 0.0 && scaleMup > 0.0
        ? scaleMup / src.writtenUnitsPerPlottedInch : 1.0;
    return AppendMtextContextObject(dwg, src.mtext, scaleAbsRef, isDefault, std::isfinite(factor) ? factor : 1.0);
  }
  case CtxObjectKind::Text:
    return AppendTextContextObject(dwg, src.text, scaleAbsRef, isDefault);
  case CtxObjectKind::Blkref:
    return AppendBlkrefContextObject(dwg, src.insert, scaleAbsRef, isDefault);
  case CtxObjectKind::Aldim:
    return AppendAldimContextObject(dwg, src.dimension, scaleAbsRef, isDefault);
  case CtxObjectKind::Angdim:
    return AppendAngdimContextObject(dwg, src.dimension, scaleAbsRef, isDefault);
  case CtxObjectKind::Mleader:
    return AppendMleaderContextObject(dwg, src.mleader, scaleAbsRef, isDefault);
  case CtxObjectKind::HatchScale:
    return AppendHatchScaleContextObject(dwg, scaleAbsRef, isDefault);
  default:
    return nullptr;
  }
}

[[nodiscard]] bool AttachContextObjects(DwgExportAnnotContext* ctx, Dwg_Object_Entity* ent, const AppCommandState& st,
                                        const CadAnnotation& an, const ContextSource& src, int* objectsWritten) {
  assert(ctx != nullptr && ent != nullptr && objectsWritten != nullptr);
  if (!ctx->enabled || ctx->dwg == nullptr || !an.annotative)
    return false;
  if (ent->xdicobjhandle != nullptr && ent->xdicobjhandle->absolute_ref != 0)
    return false;

  Dwg_Data* dwg = ctx->dwg;
  const std::vector<const CadAnnotationScale*> scales = ScalesForExport(an, st);
  if (scales.empty())
    return false;

  const std::string defaultScaleName = DefaultScaleName(st);
  std::vector<ContextPair> pairs;
  pairs.reserve(scales.size());
  for (const CadAnnotationScale* sc : scales) {
    if (sc == nullptr || sc->name.empty())
      continue;
    const auto it = ctx->scaleNameToHandle.find(sc->name);
    if (it == ctx->scaleNameToHandle.end() || it->second == 0)
      continue;
    const bool isDefault = !defaultScaleName.empty() && sc->name == defaultScaleName;
    Dwg_Object* ctxObj = MakeContextObject(dwg, src, it->second, isDefault, *sc);
    if (ctxObj == nullptr)
      return false;
    pairs.push_back(ContextPair{sc, ctxObj->index});
    ++(*objectsWritten);
  }
  if (pairs.empty())
    return false;

  // AutoCAD owns contexts through three ordinary dictionaries, not a placeholder custom manager:
  // entity -> AcDbContextDataManager -> ACDB_ANNOTATIONSCALES -> *A<n> -> scale context.
  auto* scalesDictionary = dwg_add_DICTIONARY(dwg, nullptr, nullptr, 0);
  if (!scalesDictionary) return false;
  const BITCODE_BL scalesIndex = scalesDictionary->parent->objid;
  const auto scalesHandle = dwg->object[scalesIndex].handle.value;
  for (std::size_t i = 0; i < pairs.size(); ++i) {
    const auto key = "*A" + std::to_string(i + 1);
    auto& object = dwg->object[pairs[i].objectIndex];
    dwg_add_DICTIONARY_item(scalesDictionary, key.c_str(), object.handle.value);
    LinkOwnedObject(dwg, object.tio.object, scalesHandle);
    object.tio.object->is_xdic_missing = 1;
  }
  auto* manager = dwg_add_DICTIONARY(dwg, nullptr, "ACDB_ANNOTATIONSCALES", scalesHandle);
  if (!manager) return false;
  const BITCODE_BL managerIndex = manager->parent->objid;
  const auto managerHandle = dwg->object[managerIndex].handle.value;
  auto* extension = dwg_add_DICTIONARY(dwg, nullptr, "AcDbContextDataManager", managerHandle);
  if (!extension) return false;
  const BITCODE_BL extensionIndex = extension->parent->objid;
  auto* extensionObject = &dwg->object[extensionIndex];
  const auto extensionHandle = extensionObject->handle.value;
  extension->is_hardowner = 1;
  extension->itemhandles[0] = dwg_add_handleref(dwg, 3, managerHandle, extensionObject);
  auto* entityObject = &dwg->object[ent->objid];
  extensionObject->tio.object->ownerhandle = dwg_add_handleref(dwg, 4, entityObject->handle.value, extensionObject);
  extensionObject->tio.object->is_xdic_missing = 1;
  LinkOwnedObject(dwg, dwg->object[managerIndex].tio.object, extensionHandle);
  LinkOwnedObject(dwg, dwg->object[scalesIndex].tio.object, managerHandle);
  dwg->object[managerIndex].tio.object->is_xdic_missing = 1;
  dwg->object[scalesIndex].tio.object->is_xdic_missing = 1;
  ent->xdicobjhandle = dwg_add_handleref(dwg, 3, extensionHandle, entityObject);
  ent->is_xdic_missing = 0;
  dwg_resolve_objectrefs_silent(dwg);
  return true;
}

}  // namespace

void DwgExportAnnotContextInit(DwgExportAnnotContext* ctx, Dwg_Data* dwg, bool r2010OrNewer) {
  assert(ctx != nullptr);
  *ctx = DwgExportAnnotContext{};
  ctx->enabled = r2010OrNewer && dwg != nullptr;
  ctx->dwg = dwg;
}

void DwgExportAnnotContextRegisterScale(DwgExportAnnotContext* ctx, std::string_view scaleName,
                                        std::uint64_t absoluteRef) {
  assert(ctx != nullptr);
  if (!ctx->enabled || absoluteRef == 0 || scaleName.empty())
    return;
  ctx->scaleNameToHandle[std::string(scaleName)] = absoluteRef;
}

bool DwgExportAttachMtextAnnotationContext(DwgExportAnnotContext* ctx, Dwg_Object_Entity* ent,
                                         const Dwg_Entity_MTEXT* mtext, const CadAnnotation& an,
                                         const AppCommandState& st, double writtenUnitsPerPlottedInch) {
  assert(mtext != nullptr);
  const ContextSource src{CtxObjectKind::Mtext, mtext, nullptr, nullptr, nullptr, nullptr, writtenUnitsPerPlottedInch};
  return AttachContextObjects(ctx, ent, st, an, src, &ctx->mtextContextObjectsWritten);
}

bool DwgExportAttachTextAnnotationContext(DwgExportAnnotContext* ctx, Dwg_Object_Entity* ent,
                                          const Dwg_Entity_TEXT* text, const CadAnnotation& an,
                                          const AppCommandState& st) {
  assert(text != nullptr);
  const ContextSource src{CtxObjectKind::Text, nullptr, text, nullptr, nullptr};
  return AttachContextObjects(ctx, ent, st, an, src, &ctx->textContextObjectsWritten);
}

bool DwgExportAttachBlkrefAnnotationContext(DwgExportAnnotContext* ctx, Dwg_Object_Entity* ent,
                                            const Dwg_Entity_INSERT* insert, const CadBlockRef& ref,
                                            const AppCommandState& st) {
  assert(insert != nullptr);
  if (!ref.annotative)
    return false;
  CadAnnotation host;
  host.annotative = true;
  host.annotativeVisibleScaleNames = ref.annotativeVisibleScaleNames;
  const ContextSource src{CtxObjectKind::Blkref, nullptr, nullptr, insert, nullptr};
  return AttachContextObjects(ctx, ent, st, host, src, &ctx->blkrefContextObjectsWritten);
}

bool DwgExportAttachDimensionAnnotationContext(DwgExportAnnotContext* ctx, Dwg_Object_Entity* ent,
                                               const Dwg_DIMENSION_common* common, DwgExportDimContextKind kind,
                                               const CadAnnotation& an, const AppCommandState& st) {
  assert(common != nullptr);
  const CtxObjectKind objKind =
      kind == DwgExportDimContextKind::Angular ? CtxObjectKind::Angdim : CtxObjectKind::Aldim;
  const ContextSource src{objKind, nullptr, nullptr, nullptr, common};
  return AttachContextObjects(ctx, ent, st, an, src, &ctx->dimContextObjectsWritten);
}

bool DwgExportAttachMleaderAnnotationContext(DwgExportAnnotContext* ctx, Dwg_Object_Entity* ent,
                                             const Dwg_Entity_MULTILEADER* mleader, const CadMultileader& ml,
                                             const AppCommandState& st) {
  assert(mleader != nullptr);
  if (!ml.annotative)
    return false;
  const CadAnnotation host = AnnotHostFromMultileader(ml);
  const ContextSource src{CtxObjectKind::Mleader, nullptr, nullptr, nullptr, nullptr, mleader};
  return AttachContextObjects(ctx, ent, st, host, src, &ctx->mleaderContextObjectsWritten);
}

bool DwgExportAttachHatchAnnotationContext(DwgExportAnnotContext* ctx, Dwg_Object_Entity* ent,
                                           const Dwg_Entity_HATCH* hatch, const CadFilledRegion& fr,
                                           const AppCommandState& st) {
  assert(hatch != nullptr);
  (void)hatch;
  if (!fr.annotative)
    return false;
  const CadAnnotation host = AnnotHostFromFilledRegion(fr);
  const ContextSource src{CtxObjectKind::HatchScale, nullptr, nullptr, nullptr, nullptr};
  return AttachContextObjects(ctx, ent, st, host, src, &ctx->hatchContextObjectsWritten);
}

void DwgExportAnnotContextAppendLog(const DwgExportAnnotContext& ctx, std::vector<std::string>& log) {
  if (ctx.mtextContextObjectsWritten > 0) {
    log.push_back("CAD export â€” wrote " + std::to_string(ctx.mtextContextObjectsWritten) +
                  " MTEXT annotation context object(s) (REQ-384, issue #688).");
  }
  if (ctx.textContextObjectsWritten > 0) {
    log.push_back("CAD export â€” wrote " + std::to_string(ctx.textContextObjectsWritten) +
                  " TEXT annotation context object(s) (REQ-384 inc 3, issue #688).");
  }
  if (ctx.blkrefContextObjectsWritten > 0) {
    log.push_back("CAD export â€” wrote " + std::to_string(ctx.blkrefContextObjectsWritten) +
                  " INSERT annotation context object(s) (REQ-384 inc 3, issue #688).");
  }
  if (ctx.dimContextObjectsWritten > 0) {
    log.push_back("CAD export â€” wrote " + std::to_string(ctx.dimContextObjectsWritten) +
                  " DIMENSION annotation context object(s) (REQ-384 inc 3, issue #688).");
  }
  if (ctx.mleaderContextObjectsWritten > 0) {
    log.push_back("CAD export â€” wrote " + std::to_string(ctx.mleaderContextObjectsWritten) +
                  " MULTILEADER annotation context object(s) (REQ-384 inc 4, issue #688).");
  }
  if (ctx.hatchContextObjectsWritten > 0) {
    log.push_back("CAD export â€” wrote " + std::to_string(ctx.hatchContextObjectsWritten) +
                  " HATCH scale context object(s) (REQ-384 inc 4, issue #688).");
  }
}

namespace {

[[nodiscard]] bool ExportVersionSupportsAnnotContext(DwgSaveVersion version) {
  switch (version) {
  case DwgSaveVersion::R2010:
  case DwgSaveVersion::R2013:
  case DwgSaveVersion::R2018:
    return true;
  default:
    return false;
  }
}

[[nodiscard]] size_t CountAnnotativeHosts(const AppCommandState& st) {
  size_t n = 0;
  for (const CadAnnotation& a : st.drawing.cadAnnotations)
    if (a.annotative)
      ++n;
  for (const CadBlockRef& r : st.drawing.cadBlockRefs)
    if (r.annotative)
      ++n;
  for (const CadMultileader& ml : st.drawing.cadMultileaders)
    if (ml.annotative)
      ++n;
  for (const CadFilledRegion& fr : st.drawing.cadFilledRegions)
    if (fr.annotative)
      ++n;
  return n;
}

}  // namespace

DwgAnnotContextExportLossCounts DwgExportAnnotContextLossCounts(const AppCommandState& st) {
  DwgAnnotContextExportLossCounts out;
  if (!ExportVersionSupportsAnnotContext(st.dwgExportVersion)) {
    out.annotativeWithoutContext = CountAnnotativeHosts(st);
    return out;
  }
  for (const CadFilledRegion& fr : st.drawing.cadFilledRegions) {
    if (fr.annotative)
      ++out.hatchSimplifiedContext;
  }
  return out;
}

void DwgAnnotContextImportBegin() {
  gStats = ImportStats{};
}

void DwgAnnotContextImportScan(const Dwg_Data* dwg) {
  assert(dwg != nullptr);
  gStats.contextObjects = CountContextObjectsImpl(dwg);
}

void DwgAnnotContextImportAppendLog(std::vector<std::string>& log) {
  assert(log.size() < 1000000);
  if (gStats.contextObjects <= 0)
    return;
  std::string line = "DWG import â€” found " + std::to_string(gStats.contextObjects) +
                     " AutoCAD annotation context object(s); GoSurvey uses entity geometry and "
                     "AcadAnnotative/GOSURVEY markers";
  if (gStats.defaultContextMerged > 0) {
    line += " (merged default-scale context geometry for " + std::to_string(gStats.defaultContextMerged) +
            " entit";
    line += gStats.defaultContextMerged == 1 ? "y" : "ies";
    line += ", REQ-384 inc 4)";
  } else {
    line += " (REQ-384 â€” per-scale context merge partial; default-scale MTEXT/TEXT only)";
  }
  line += ".";
  log.push_back(std::move(line));
}

const Dwg_Object* DwgImportResolveDefaultContextObject(const Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  assert(dwg != nullptr && ent != nullptr);
  const Dwg_Object* mgrShell = ResolveContextManagerObject(dwg, ent);
  if (mgrShell == nullptr)
    return nullptr;
  return ResolveDefaultContextFromManager(dwg, mgrShell);
}

double DwgImportDefaultContextUnitsPerPlottedInch(const Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  assert(dwg != nullptr && ent != nullptr);
  const Dwg_Object* mgrShell = ResolveContextManagerObject(dwg, ent);
  if (mgrShell == nullptr)
    return 0.0;
  for (const Dwg_Object* context : ContextObjectsFromManager(dwg, mgrShell)) {
    if (!ContextObjectIsDefault(context))
      continue;
    const Dwg_Object_SCALE* scale = ContextScale(dwg, context, nullptr);
    if (scale == nullptr || !(scale->paper_units > 0.0) || !(scale->drawing_units > 0.0))
      return 0.0;
    const double mup = scale->drawing_units / scale->paper_units;
    return std::isfinite(mup) ? mup : 0.0;
  }
  return 0.0;
}

const Dwg_Object_MTEXTOBJECTCONTEXTDATA* DwgImportMtextContextForScale(const Dwg_Data* dwg,
                                                                      const Dwg_Object_Entity* ent,
                                                                      std::uint64_t scaleHandle) {
  assert(dwg != nullptr && ent != nullptr);
  if (scaleHandle == 0)
    return nullptr;
  const Dwg_Object* mgrShell = ResolveContextManagerObject(dwg, ent);
  if (mgrShell == nullptr)
    return nullptr;
  for (const Dwg_Object* context : ContextObjectsFromManager(dwg, mgrShell)) {
    std::uint64_t handle = 0;
    if (context->fixedtype == DWG_TYPE_MTEXTOBJECTCONTEXTDATA && ContextScale(dwg, context, &handle) != nullptr &&
        handle == scaleHandle)
      return context->tio.object->tio.MTEXTOBJECTCONTEXTDATA;
  }
  return nullptr;
}

void DwgImportAnnotativeScaleNames(const Dwg_Data* dwg, const Dwg_Object_Entity* ent,
                                   std::vector<std::string>* names) {
  if (dwg == nullptr || ent == nullptr || names == nullptr)
    return;
  const Dwg_Object* shell = ResolveContextManagerObject(dwg, ent);
  if (shell == nullptr || shell->tio.object == nullptr)
    return;
  for (const auto* context : ContextObjectsFromManager(dwg, shell)) {
    if (const auto* scale = ContextScale(dwg, context, nullptr)) {
      auto name = libredwgcad_detail::DecodeDwgString(scale->name, ContextTextIsWide(*dwg));
      if (!name.empty() && std::find(names->begin(), names->end(), name) == names->end())
        names->push_back(std::move(name));
    }
  }
  if (shell->fixedtype != DWG_TYPE_CONTEXTDATAMANAGER) return;
  const Dwg_Object_CONTEXTDATAMANAGER* mgr = shell->tio.object->tio.CONTEXTDATAMANAGER;
  if (mgr == nullptr || mgr->submgrs == nullptr)
    return;
  for (BITCODE_BL si = 0; si < mgr->num_submgrs; ++si) {
    const Dwg_CONTEXTDATA_submgr& sub = mgr->submgrs[si];
    if (sub.entries == nullptr)
      continue;
    for (BITCODE_BL ei = 0; ei < sub.num_entries; ++ei) {
      BITCODE_T text = sub.entries[ei].text;
      if (text == nullptr)
        continue;
      // Annotation scale names are conventionally ASCII identifiers. LibreDWG stores the
      // context manager key in BITCODE_T; its narrow representation is already UTF-8.
      std::string name(reinterpret_cast<const char*>(text));
      if (!name.empty() && std::find(names->begin(), names->end(), name) == names->end())
        names->push_back(std::move(name));
    }
  }
}

int DwgImportDefaultContextMergeCount() {
  return gStats.defaultContextMerged;
}

void DwgImportNoteDefaultContextMerged() {
  ++gStats.defaultContextMerged;
}

int DwgAnnotContextCountObjects(const Dwg_Data* dwg) {
  return CountContextObjectsImpl(dwg);
}

bool DwgTestAddBareMtextContextObject(Dwg_Data* dwg) {
  assert(dwg != nullptr);
  const BITCODE_BL idx = dwg->num_objects;
  const int added = dwg_add_object(dwg);
  if (added != 0)
    return false;
  Dwg_Object* obj = &dwg->object[idx];
  obj->supertype = DWG_SUPERTYPE_OBJECT;
  obj->fixedtype = DWG_TYPE_MTEXTOBJECTCONTEXTDATA;
  return dwg_setup_MTEXTOBJECTCONTEXTDATA(obj) == 0;
}
