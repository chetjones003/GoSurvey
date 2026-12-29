#include "LibreDwgVisualStyle.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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

constexpr BITCODE_BL kStyle2DWireframe = 4;
constexpr BITCODE_BL kStyleHidden = 6;

/// A CMC colour exactly as AutoCAD stores it: index, method, and rgb with the method in its high byte.
struct StockColor {
  BITCODE_BS index;
  BITCODE_RC method;
  BITCODE_BL rgb;
};
constexpr StockColor kWhite{7, 0xc2, 0xc2ffffffu};
constexpr StockColor kNone{0, 0xc8, 0xc8000000u};
constexpr StockColor kEdge{256, 0xc3, 0xc3000007u};
constexpr StockColor kGray120{256, 0xc2, 0xc2787878u};
constexpr StockColor kGray128{9, 0xc2, 0xc2808080u};

/// One of AutoCAD's stock visual styles: the fields in which it differs from the others. Every
/// other property is the same in all 26 records (see FillStockVisualStyle).
struct StockVisualStyle {
  const char* name;  ///< Dictionary key and description; AutoCAD matches these names.
  BITCODE_BL type;
  bool internalOnly;
  BITCODE_BL faceLightingModel, faceLightingQuality, faceColorMode, faceModifier;
  double faceOpacity;
  StockColor faceMonoColor;
  BITCODE_BL edgeModel, edgeStyle;
  StockColor edgeObscuredColor;
  BITCODE_BL edgeObscuredLtype, edgeIntersectionLtype;
  double edgeCreaseAngle;
  BITCODE_BL edgeModifier;
  StockColor edgeColor, edgeSilhouetteColor;
  BITCODE_BL edgeSilhouetteWidth, displaySettings;
  double displayBrightness;
  bool overrideOnly;  ///< JitterOff and friends only switch one edge modifier on top of a style.
};

// Issue #1788: the 26 VISUALSTYLE records of an AutoCAD 2026 / Civil 3D drawing, read with LibreDWG.
// AutoCAD repairs a drawing that lacks most of them, but not 3dWireframe or 3D Hidden, and it
// keeps a wrongly built 2dWireframe as is. A model view pointing at such a record left the
// AutoCAD window's viewport unusable, so the full set is written exactly as AutoCAD writes it.
constexpr StockVisualStyle kStockStyles[] = {
    {"Flat", 0, true, 2, 1, 1, 2, 0.6, kWhite, 0, 4, kNone, 1, 1, 1.0, 8, kEdge, kEdge, 5, 13, 0.0, false},
    {"FlatWithEdges", 1, true, 2, 1, 1, 2, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 0, kNone, kEdge, 5, 13, 0.0, false},
    {"Gouraud", 2, true, 2, 2, 1, 2, 0.6, kWhite, 0, 4, kNone, 1, 1, 1.0, 0, kEdge, kEdge, 5, 13, 0.0, false},
    {"GouraudWithEdges", 3, true, 2, 2, 1, 2, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 0, kNone, kEdge, 5, 13, 0.0, false},
    {"Basic", 7, true, 1, 0, 1, 0, 0.6, kWhite, 0, 4, kNone, 1, 1, 1.0, 8, kEdge, kEdge, 5, 1, 0.0, false},
    {"2dWireframe", 4, false, 0, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 0, kNone, kEdge, 5, 1, 0.0, false},
    {"3dWireframe", 5, false, 0, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 0, kNone, kEdge, 5, 1, 0.0, false},
    {"3D Hidden", 6, false, 1, 2, 2, 0, 0.6, kWhite, 2, 2, kNone, 2, 1, 40.0, 0, kNone, kEdge, 3, 1, 0.0, false},
    {"Conceptual", 9, false, 3, 2, 0, 0, 0.6, kWhite, 2, 2, kNone, 1, 1, 40.0, 8, kEdge, kEdge, 3, 1, 0.0, false},
    {"Realistic", 8, false, 2, 2, 0, 0, 0.6, kWhite, 1, 0, kNone, 1, 1, 1.0, 8, kGray120, kEdge, 5, 13, 0.0, false},
    {"Dim", 11, true, 2, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 8, kEdge, kEdge, 5, 1, -50.0, false},
    {"Brighten", 12, true, 2, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 8, kEdge, kEdge, 5, 1, 50.0, false},
    {"Thicken", 13, true, 2, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 12, kEdge, kEdge, 5, 1, 0.0, false},
    {"Linepattern", 14, true, 2, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 7, 7, 1.0, 8, kEdge, kEdge, 5, 1, 0.0, false},
    {"Facepattern", 15, true, 2, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 8, kEdge, kEdge, 5, 1, 0.0, false},
    {"ColorChange", 16, true, 2, 2, 3, 0, 0.6, kGray128, 1, 4, kNone, 1, 1, 1.0, 8, kGray128, kEdge, 5, 1, 0.0, false},
    {"JitterOff", 20, true, 2, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 10, kEdge, kEdge, 5, 1, 0.0, true},
    {"OverhangOff", 21, true, 2, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 9, kEdge, kEdge, 5, 1, 0.0, true},
    {"EdgeColorOff", 22, true, 2, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 8, kEdge, kEdge, 5, 1, 0.0, true},
    {"Wireframe", 5, false, 0, 2, 0, 0, 0.6, kWhite, 1, 4, kNone, 1, 1, 1.0, 0, kNone, kEdge, 3, 1, 0.0, false},
    {"Hidden", 6, false, 1, 2, 2, 0, 0.6, kWhite, 2, 2, kNone, 2, 1, 40.0, 0, kNone, kEdge, 3, 1, 0.0, false},
    {"Shades of Gray", 23, false, 2, 2, 3, 0, 0.6, kWhite, 2, 2, kEdge, 1, 1, 40.0, 8, kEdge, kEdge, 3, 1, 0.0, false},
    {"Sketchy", 24, false, 1, 2, 2, 0, 0.6, kWhite, 2, 2, kEdge, 1, 1, 40.0, 11, kEdge, kEdge, 6, 1, 0.0, false},
    {"X-Ray", 25, false, 2, 2, 1, 1, 0.5, kWhite, 1, 0, kNone, 1, 1, 1.0, 8, kEdge, kEdge, 3, 13, 0.0, false},
    {"Shaded with edges", 26, false, 2, 2, 1, 2, 0.6, kWhite, 1, 2, kNone, 2, 1, 1.0, 8, kNone, kEdge, 3, 5, 0.0, false},
    {"Shaded", 27, false, 2, 2, 1, 2, 0.6, kWhite, 0, 4, kNone, 1, 1, 1.0, 8, kNone, kGray120, 3, 5, 0.0, false},
};

/// The stock record GoSurvey's own visual styles use.
const char* StockNameFor(VisualStyle style) {
  switch (style) {
  case VisualStyle::Wireframe2D:
    return "2dWireframe";
  case VisualStyle::Hidden:
    return "Hidden";
  case VisualStyle::Shaded:
    return "Shaded";
  }
  return "2dWireframe";
}

void SetColor(Dwg_Color* color, const StockColor& stock) {
  color->index = stock.index;
  color->method = static_cast<Dwg_Color_Method>(stock.method);
  color->rgb = stock.rgb;
}

/// Fills every property of a stock VISUALSTYLE the way AutoCAD stores it. A zero-filled record is
/// not a valid native VisualStyle, even though LibreDWG can read it back as one.
void FillStockVisualStyle(Dwg_Data* dwg, Dwg_Object_VISUALSTYLE* vs, const StockVisualStyle& s) {
  vs->description = dwg_add_u8_input(dwg, s.name);  // a TU field in R2007+ DWG objects
  vs->style_type = s.type;
  vs->ext_lighting_model = 2;
  vs->internal_only = s.internalOnly ? 1 : 0;
  vs->face_lighting_model = s.faceLightingModel;
  vs->face_lighting_quality = s.faceLightingQuality;
  vs->face_color_mode = s.faceColorMode;
  vs->face_modifier = s.faceModifier;
  vs->face_opacity = s.faceOpacity;
  vs->face_specular = 30.0;
  SetColor(&vs->face_mono_color, s.faceMonoColor);
  vs->edge_model = static_cast<BITCODE_BS>(s.edgeModel);
  vs->edge_style = s.edgeStyle;
  SetColor(&vs->edge_intersection_color, kEdge);
  SetColor(&vs->edge_obscured_color, s.edgeObscuredColor);
  vs->edge_obscured_ltype = s.edgeObscuredLtype;
  vs->edge_intersection_ltype = s.edgeIntersectionLtype;
  vs->edge_crease_angle = s.edgeCreaseAngle;
  vs->edge_modifier = s.edgeModifier;
  SetColor(&vs->edge_color, s.edgeColor);
  vs->edge_opacity = 1.0;
  vs->edge_width = 1;
  vs->edge_overhang = 6;
  vs->edge_jitter = 2;
  SetColor(&vs->edge_silhouette_color, s.edgeSilhouetteColor);
  vs->edge_silhouette_width = s.edgeSilhouetteWidth;
  vs->display_settings = s.displaySettings;
  vs->display_brightness = s.displayBrightness;
  vs->display_brightness_bl = static_cast<BITCODE_BLd>(s.displayBrightness);

  // Each property carries an operation code: 1 = this style sets it. The override-only styles
  // set nothing but the edge modifier, which they merge into the base style (2).
  const BITCODE_BS op = s.overrideOnly ? 0 : 1;
  BITCODE_BS* const baseOps[] = {
      &vs->face_lighting_model_int, &vs->face_lighting_quality_int, &vs->face_color_mode_int,
      &vs->face_modifier_int, &vs->face_opacity_int, &vs->face_specular_int, &vs->face_mono_color_int,
      &vs->edge_model_int, &vs->edge_style_int, &vs->edge_intersection_color_int,
      &vs->edge_obscured_color_int, &vs->edge_obscured_ltype_int, &vs->edge_intersection_ltype_int,
      &vs->edge_crease_angle_int, &vs->edge_color_int, &vs->edge_opacity_int, &vs->edge_width_int,
      &vs->edge_overhang_int, &vs->edge_jitter_int, &vs->edge_silhouette_color_int,
      &vs->edge_silhouette_width_int, &vs->edge_halo_gap_int, &vs->edge_isolines_int,
      &vs->edge_do_hide_precision_int, &vs->display_settings_int, &vs->display_brightness_int,
      &vs->display_shadow_type_int};
  for (BITCODE_BS* field : baseOps)
    *field = op;
  vs->edge_modifier_int = s.overrideOnly ? 2 : 1;

  // R2013+ extension: 30 more properties, the same in every stock style but two flags.
  vs->num_props = 58;
  vs->b_prop1c = s.type == kStyle2DWireframe ? 1 : 0;
  vs->b_prop1d = 1;
  vs->b_prop1e = s.type == kStyle2DWireframe ? 0 : 1;
  vs->bl_prop25 = 50;
  vs->bd_prop27 = 1.0;
  SetColor(&vs->c_prop29, {0, 0xc2, 0xc2000000u});
  vs->bl_prop2a = 50;
  vs->bl_prop2b = 3;
  SetColor(&vs->c_prop2c, {5, 0xc2, 0xc20000ffu});
  vs->bl_prop2e = 50;
  vs->bl_prop2f = 50;
  vs->bl_prop30 = 50;
  vs->bl_prop32 = 50;
  SetColor(&vs->c_prop33, {0, 0xc0, 0xc0000000u});
  vs->bd_prop34 = 1.0;
  vs->edge_wiggle = 2;
  vs->strokes = dwg_add_u8_input(dwg, "strokes_ogs.tif");
  vs->bd_prop38 = 1.0;
  vs->bd_prop39 = 1.0;
  BITCODE_BS* const extensionOps[] = {
      &vs->b_prop1c_int, &vs->b_prop1d_int, &vs->b_prop1e_int, &vs->b_prop1f_int, &vs->b_prop20_int,
      &vs->b_prop21_int, &vs->b_prop22_int, &vs->b_prop23_int, &vs->b_prop24_int, &vs->bl_prop25_int,
      &vs->bd_prop26_int, &vs->bd_prop27_int, &vs->bl_prop28_int, &vs->c_prop29_int, &vs->bl_prop2a_int,
      &vs->bl_prop2b_int, &vs->c_prop2c_int, &vs->b_prop2d_int, &vs->bl_prop2e_int, &vs->bl_prop2f_int,
      &vs->bl_prop30_int, &vs->b_prop31_int, &vs->bl_prop32_int, &vs->edge_wiggle_int, &vs->strokes_int,
      &vs->b_prop37_int, &vs->bd_prop38_int, &vs->bd_prop39_int};
  for (BITCODE_BS* field : extensionOps)
    *field = 1;
  vs->c_prop33_int = 0;
  vs->bd_prop34_int = 0;
}


VisualStyle GoSurveyStyleFromType(BITCODE_BL styleType) {
  if (styleType == kStyle2DWireframe || styleType == 5)
    return VisualStyle::Wireframe2D;
  if (styleType == kStyleHidden)
    return VisualStyle::Hidden;
  return VisualStyle::Shaded;
}

VisualStyle GoSurveyStyleFromDescription(const char* desc) {
  assert(desc != nullptr);
  VisualStyle parsed = VisualStyle::Wireframe2D;
  if (VisualStyleFromName(desc, &parsed))
    return parsed;
  if (std::strstr(desc, "Wire") != nullptr || std::strstr(desc, "wire") != nullptr)
    return VisualStyle::Wireframe2D;
  if (std::strstr(desc, "Hidden") != nullptr || std::strstr(desc, "hidden") != nullptr)
    return VisualStyle::Hidden;
  return VisualStyle::Shaded;
}

VisualStyle StyleFromVisualStyleObject(const Dwg_Object_VISUALSTYLE* vs) {
  assert(vs != nullptr);
  if (vs->description != nullptr && vs->description[0] != '\0')
    return GoSurveyStyleFromDescription(vs->description);
  return GoSurveyStyleFromType(vs->style_type);
}

Dwg_Object* VisualStyleObjectFromHandle(Dwg_Data* dwg, const BITCODE_H handle) {
  assert(dwg != nullptr);
  if (handle == nullptr || handle->absolute_ref == 0)
    return nullptr;
  Dwg_Object* obj = dwg_resolve_handle_silent(dwg, handle->absolute_ref);
  if (obj == nullptr || obj->fixedtype != DWG_TYPE_VISUALSTYLE || obj->tio.object == nullptr ||
      obj->tio.object->tio.VISUALSTYLE == nullptr)
    return nullptr;
  return obj;
}

void NormalizeVisualStyleClasses(Dwg_Data* dwg) {
  if (dwg->dwg_class == nullptr || dwg->num_classes == 0)
    return;

  BITCODE_BS canonicalNumber = 0;
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    const char* name = dwg->dwg_class[i].dxfname;
    if (name != nullptr && std::strcmp(name, "VISUALSTYLE") == 0) {
      canonicalNumber = dwg->dwg_class[i].number;
      break;
    }
  }
  if (canonicalNumber == 0)
    return;

  for (BITCODE_BS i = 0; i < dwg->num_classes;) {
    const char* name = dwg->dwg_class[i].dxfname;
    if (dwg->dwg_class[i].number == canonicalNumber || name == nullptr ||
        std::strcmp(name, "VISUALSTYLE") != 0) {
      ++i;
      continue;
    }

    const BITCODE_BS removedNumber = dwg->dwg_class[i].number;
    Dwg_Class& removed = dwg->dwg_class[i];
    std::free(removed.appname);
    std::free(removed.cppname);
    std::free(removed.dxfname);
    if (dwg->header.from_version >= R_2007)
      std::free(removed.dxfname_u);

    for (BITCODE_BL objectIndex = 0; objectIndex < dwg->num_objects; ++objectIndex) {
      Dwg_Object& object = dwg->object[objectIndex];
      if (object.type == removedNumber)
        object.type = canonicalNumber;
      else if (object.type > removedNumber)
        --object.type;
    }
    for (BITCODE_BS classIndex = i + 1; classIndex < dwg->num_classes; ++classIndex)
      --dwg->dwg_class[classIndex].number;

    std::memmove(&dwg->dwg_class[i], &dwg->dwg_class[i + 1],
                 (dwg->num_classes - i - 1) * sizeof(Dwg_Class));
    --dwg->num_classes;
  }

  BITCODE_BL visualStyleInstances = 0;
  for (BITCODE_BL objectIndex = 0; objectIndex < dwg->num_objects; ++objectIndex) {
    Dwg_Object& object = dwg->object[objectIndex];
    if (object.fixedtype == DWG_TYPE_VISUALSTYLE)
      ++visualStyleInstances;
    if (object.type >= 500 && object.type - 500 < dwg->num_classes)
      object.klass = &dwg->dwg_class[object.type - 500];
  }
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    if (dwg->dwg_class[i].number == canonicalNumber) {
      dwg->dwg_class[i].num_instances = visualStyleInstances;
      break;
    }
  }
}

int EnsureVisualStyleClass(Dwg_Data* dwg) {
  assert(dwg != nullptr);
  NormalizeVisualStyleClasses(dwg);
  if (dwg->dwg_class == nullptr)
    return -1;
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    const char* name = dwg->dwg_class[i].dxfname;
    if (name != nullptr && std::strcmp(name, "VISUALSTYLE") == 0) {
      // The default drawing can carry a legacy VISUALSTYLE class record with
      // zero schema versions. Reuse its class number and give it the R2018
      // class version; a second class with the same DXF name makes AutoCAD
      // treat viewport visual-style handles as the wrong type.
      dwg->dwg_class[i].proxyflag = 0x0fff;
      dwg->dwg_class[i].dwg_version = 26;
      dwg->dwg_class[i].maint_version = 0;
      return static_cast<int>(dwg->dwg_class[i].number);
    }
  }
  // The encoder can infer the stable class from an existing VISUALSTYLE
  // object before it materializes that class in dwg_class. Reuse that class
  // number so newly appended styles do not create a duplicate DXF class.
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object& object = dwg->object[i];
    if (object.fixedtype == DWG_TYPE_VISUALSTYLE && object.type >= 500)
      return static_cast<int>(object.type);
  }
  const int number =
      dwg_add_class(dwg, "VISUALSTYLE", "AcDbVisualStyle", "ObjectDBX Classes", false);
  if (number >= 500) {
    const BITCODE_BL index = static_cast<BITCODE_BL>(number - 500);
    if (index < dwg->num_classes) {
      dwg->dwg_class[index].proxyflag = 0x0fff;
      dwg->dwg_class[index].dwg_version = 26;
      dwg->dwg_class[index].maint_version = 0;
    }
  }
  return number;
}

/// Appends one stock VISUALSTYLE record and returns its object index, or -1.
long AppendVisualStyleObject(Dwg_Data* dwg, const StockVisualStyle& stock) {
  assert(dwg != nullptr);
  const int classNumber = EnsureVisualStyleClass(dwg);
  if (classNumber < 0)
    return -1;
  const BITCODE_BL idx = dwg->num_objects;
  const int added = dwg_add_object(dwg);
  if (added > 0)
    return -1;
  if (added < 0)
    dwg_resolve_objectrefs_silent(dwg);
  Dwg_Object* obj = &dwg->object[idx];
  obj->supertype = DWG_SUPERTYPE_OBJECT;
  obj->fixedtype = DWG_TYPE_VISUALSTYLE;
  obj->type = static_cast<BITCODE_BS>(classNumber);
  obj->dxfname = (dwg->opts & DWG_OPTS_IN) ? _strdup("VISUALSTYLE") : const_cast<char*>("VISUALSTYLE");
  obj->name = (dwg->opts & DWG_OPTS_IN) ? _strdup("VISUALSTYLE") : const_cast<char*>("VISUALSTYLE");
  obj->tio.object = static_cast<Dwg_Object_Object*>(std::calloc(1, sizeof(Dwg_Object_Object)));
  if (obj->tio.object == nullptr)
    return -1;
  obj->tio.object->objid = obj->index;
  obj->tio.object->dwg = dwg;
  obj->tio.object->is_xdic_missing = 1;
  auto* vs = static_cast<Dwg_Object_VISUALSTYLE*>(std::calloc(1, sizeof(Dwg_Object_VISUALSTYLE)));
  if (vs == nullptr)
    return -1;
  obj->tio.object->tio.VISUALSTYLE = vs;
  vs->parent = obj->tio.object;
  dwg_set_next_objhandle(obj);
  FillStockVisualStyle(dwg, vs, stock);
  return static_cast<long>(idx);
}

void AddVisualStyleToDictionary(Dwg_Data* dwg, BITCODE_BL vsIndex, const char* key) {
  assert(dwg != nullptr && key != nullptr);
  BITCODE_H ctrl = dwg->header_vars.DICTIONARY_VISUALSTYLE;
  if (ctrl == nullptr || ctrl->absolute_ref == 0)
    ctrl = dwg_find_dictionary(dwg, "ACAD_VISUALSTYLE");
  if (ctrl == nullptr || ctrl->absolute_ref == 0) {
    Dwg_Object_DICTIONARY* dictionary =
        dwg_add_DICTIONARY(dwg, "ACAD_VISUALSTYLE", nullptr, 0);
    if (dictionary != nullptr) {
      int error = 0;
      Dwg_Object* dictionaryObject = dwg_obj_generic_to_object(dictionary, &error);
      if (dictionaryObject != nullptr && error == 0) {
        ctrl = dwg_add_handleref(dwg, 5, dictionaryObject->handle.value, nullptr);
        dwg->header_vars.DICTIONARY_VISUALSTYLE = ctrl;
      }
    }
  }
  if (ctrl == nullptr || ctrl->absolute_ref == 0)
    return;
  Dwg_Object* dictObj = dwg_resolve_handle_silent(dwg, ctrl->absolute_ref);
  if (dictObj == nullptr || dictObj->fixedtype != DWG_TYPE_DICTIONARY ||
      dictObj->tio.object == nullptr || dictObj->tio.object->tio.DICTIONARY == nullptr)
    return;
  const BITCODE_RLL dictionaryHandle = dictObj->handle.value;
  // Creating the dictionary can grow the object array, so the style is looked up by index here.
  Dwg_Object* vsObj = &dwg->object[vsIndex];
  dwg_add_DICTIONARY_item(dictObj->tio.object->tio.DICTIONARY, key, vsObj->handle.value);
  // VISUALSTYLE records are owned by ACAD_VISUALSTYLE. Merely adding the
  // dictionary entry leaves a valid handle that AutoCAD still rejects as the
  // wrong object type when a VIEWPORT points at it.
  vsObj->tio.object->ownerhandle = dwg_add_handleref(dwg, 4, dictionaryHandle, vsObj);
  vsObj->tio.object->num_reactors = 1;
  vsObj->tio.object->reactors = static_cast<BITCODE_H*>(std::calloc(1, sizeof(BITCODE_H)));
  if (vsObj->tio.object->reactors != nullptr)
    vsObj->tio.object->reactors[0] = dwg_add_handleref(dwg, 4, dictionaryHandle, nullptr);
}

/// Writes AutoCAD's full stock set once and remembers the records GoSurvey's styles use.
void WriteStockVisualStyles(Dwg_Data* dwg, DwgExportVisualStyleContext* ctx) {
  NormalizeVisualStyleClasses(dwg);
  for (const StockVisualStyle& stock : kStockStyles) {
    const long index = AppendVisualStyleObject(dwg, stock);
    if (index < 0)
      continue;
    AddVisualStyleToDictionary(dwg, static_cast<BITCODE_BL>(index), stock.name);
    for (int style = 0; style < 3; ++style) {
      if (std::strcmp(stock.name, StockNameFor(static_cast<VisualStyle>(style))) == 0)
        ctx->styleHandles[style] = dwg->object[index].handle.value;
    }
  }
  NormalizeVisualStyleClasses(dwg);  // the class's instance count now includes the new records
}

BITCODE_H EnsureVisualStyleHandle(Dwg_Data* dwg, DwgExportVisualStyleContext* ctx, VisualStyle style) {
  assert(dwg != nullptr && ctx != nullptr);
  const auto slot = static_cast<std::size_t>(style);
  if (slot >= 3)
    return nullptr;
  if (!ctx->stockStylesWritten) {
    ctx->stockStylesWritten = true;
    WriteStockVisualStyles(dwg, ctx);
  }
  if (ctx->styleHandles[slot] == 0)
    return nullptr;
  return dwg_add_handleref(dwg, 5, ctx->styleHandles[slot], nullptr);
}


}  // namespace

void DwgExportVisualStyleContextInit(DwgExportVisualStyleContext* ctx, bool r2007OrNewer) {
  assert(ctx != nullptr);
  ctx->enabled = r2007OrNewer;
}

VisualStyle DwgImportVisualStyleFromViewport(_dwg_struct* dwgIn, const void* viewportEntity) {
  assert(dwgIn != nullptr);
  auto* dwg = reinterpret_cast<Dwg_Data*>(dwgIn);
  const auto* ent = static_cast<const Dwg_Entity_VIEWPORT*>(viewportEntity);
  assert(ent != nullptr);
  BITCODE_H styleRef = ent->parent != nullptr && ent->parent->has_full_visualstyle
                           ? ent->parent->full_visualstyle
                           : ent->visualstyle;
  Dwg_Object* vsObj = VisualStyleObjectFromHandle(dwg, styleRef);
  if (vsObj == nullptr)
    return VisualStyle::Wireframe2D;
  return StyleFromVisualStyleObject(vsObj->tio.object->tio.VISUALSTYLE);
}

void DwgExportSetPaperViewportVisualStyle(_dwg_struct* dwgIn, DwgExportVisualStyleContext* ctx,
                                         void* viewportEntity, VisualStyle style) {
  assert(dwgIn != nullptr && ctx != nullptr);
  if (!ctx->enabled)
    return;
  auto* dwg = reinterpret_cast<Dwg_Data*>(dwgIn);
  auto* ent = static_cast<Dwg_Entity_VIEWPORT*>(viewportEntity);
  assert(ent != nullptr);
  BITCODE_H baseStyle = EnsureVisualStyleHandle(dwg, ctx, VisualStyle::Wireframe2D);
  BITCODE_H fullStyle = EnsureVisualStyleHandle(dwg, ctx, style);
  if (baseStyle != nullptr)
    ent->visualstyle = baseStyle;
  if (ent->parent != nullptr) {
    ent->parent->has_full_visualstyle = style != VisualStyle::Wireframe2D;
    ent->parent->full_visualstyle =
        style != VisualStyle::Wireframe2D ? fullStyle : nullptr;
  }
}

Dwg_Object_VPORT* ActiveModelVportRecord(Dwg_Data* dwg) {
  assert(dwg != nullptr);
  BITCODE_H vportRef = dwg_find_tablehandle(dwg, "*Active", "VPORT");
  if (vportRef == nullptr || vportRef->absolute_ref == 0)
    return nullptr;
  Dwg_Object* obj = dwg_resolve_handle_silent(dwg, vportRef->absolute_ref);
  if (obj == nullptr || obj->fixedtype != DWG_TYPE_VPORT || obj->tio.object == nullptr ||
      obj->tio.object->tio.VPORT == nullptr)
    return nullptr;
  return obj->tio.object->tio.VPORT;
}

VisualStyle DwgImportModelVisualStyle(_dwg_struct* dwgIn) {
  assert(dwgIn != nullptr);
  auto* dwg = reinterpret_cast<Dwg_Data*>(dwgIn);
  Dwg_Object_VPORT* vport = ActiveModelVportRecord(dwg);
  if (vport == nullptr)
    return VisualStyle::Wireframe2D;
  Dwg_Object* vsObj = VisualStyleObjectFromHandle(dwg, vport->visualstyle);
  if (vsObj == nullptr)
    return VisualStyle::Wireframe2D;
  return StyleFromVisualStyleObject(vsObj->tio.object->tio.VISUALSTYLE);
}

void DwgExportSetModelVisualStyle(_dwg_struct* dwgIn, DwgExportVisualStyleContext* ctx, VisualStyle style) {
  assert(dwgIn != nullptr && ctx != nullptr);
  if (!ctx->enabled)
    return;
  auto* dwg = reinterpret_cast<Dwg_Data*>(dwgIn);
  BITCODE_H h = EnsureVisualStyleHandle(dwg, ctx, style);
  if (h == nullptr)
    return;
  if (Dwg_Object_VPORT* vport = ActiveModelVportRecord(dwg))
    vport->visualstyle = h;
  dwg->header_vars.DRAGVS = dwg_add_handleref(dwg, 5, h->absolute_ref, nullptr);
}
