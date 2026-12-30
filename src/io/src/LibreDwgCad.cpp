#include "LibreDwgCad.hpp"
#include "AcadMtextCodes.hpp"
#include "LibreDwgCivil.hpp"
#include "LibreDwgCivilWriter.hpp"
#include "ProjectPoints.hpp"

#include "AcisSatParser.hpp"
#include "CadCommands.hpp"
#include "CadField.hpp"
#include "LibreDwgField.hpp"
#include "LibreDwgDynamicBlock.hpp"
#include "LibreDwgAnnotContext.hpp"
#include "LibreDwgLights.hpp"
#include "LibreDwgMaterial.hpp"
#include "LibreDwgPlant.hpp"
#include "LibreDwgVisualStyle.hpp"
#include "LinetypeIo.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"
#include "GoSurvey/Document/cadtablestyle.hpp"
#include "GoSurvey/Document/styleproperty.hpp"
#include <GoSurvey/Core/ShxFont.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include "CadCoordinateFrame.hpp"
#include "ViewportZoomScale.hpp"
#include <GoSurvey/Document/CadDimGeom.hpp>
#include "CadDimStroke.hpp"
#include "PolylineTiltedArc.hpp"
#include "CurveExchange.hpp"
#include "DxfColors.hpp"
#include "DxfEntityEmit.hpp"
#include "GoSurvey/Document/MtextRichFormat.hpp"
#include "DwgIo.hpp"
#include "FileLockInfo.hpp"
#include "LibreDwg.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "TextStyle.hpp"
#include "GoSurvey/Document/cadtable.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(__cplusplus) && !defined(restrict)
#define restrict
#endif

extern "C" {
#include <dwg.h>
#include <dwg_api.h>
#include "bits.h"
#include "out_dxf.h"
}

extern "C" void dwg_set_next_objhandle(Dwg_Object* obj);
extern "C" void dwg_resolve_objectrefs_silent(Dwg_Data* dwg);

namespace libredwgcad_detail {

std::string DecodeDwgString(const void* raw, bool utf16le) {
  if (raw == nullptr)
    return {};
  if (utf16le) {
    char* u8 = bit_convert_TU(reinterpret_cast<BITCODE_TU>(const_cast<void*>(raw)));
    if (u8 == nullptr)
      return {};
    std::string s(u8);
    std::free(u8);
    return s;
  }
  return std::string(reinterpret_cast<const char*>(raw));
}

// GitHub issue #369 / D-2026-09-10-b. A Civil 3D "parts catalog" component — a pressure pipe,
// a fitting, a structure — carries no portable geometry: its shape is regenerated at open time
// by Civil 3D's proprietary Parts Catalog engine from a parametric catalog reference, the same
// way Plant 3D's AcPp* custom objects are unreachable by any third-party reader (ADR-026). Such
// a file's only 3DSOLID is an empty placeholder, and its class table is full of AECC_* custom
// classes. When that signature is present, a skipped empty 3DSOLID is named for its real cause
// rather than the ambiguous "(empty)". \p dwg may be null.
bool DwgHasCivil3dCatalogClasses(const Dwg_Data* dwg) {
  if (dwg == nullptr || dwg->dwg_class == nullptr)
    return false;
  for (BITCODE_BS i = 0; i < dwg->num_classes; ++i) {
    const char* name = dwg->dwg_class[i].dxfname;
    if (name != nullptr && std::strncmp(name, "AECC_", 5) == 0)
      return true;
  }
  return false;
}

std::string ColorToStorage(int index, unsigned method, unsigned rgb) {
  // A native AcCmColor ByColor record carries its exact RGB in a 0xc2 CMC. LibreDWG
  // also computes a nearest palette index while reading it; that index is not its color.
  if (method == 0xc2 && (rgb >> 24) == 0xc2) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "#%06X", rgb & 0xffffffu);
    return buffer;
  }
  if (method == 0xc0)
    return "ByLayer";
  if (method == 0xc1)
    return "ByBlock";
  if (method == 0xc3) {
    // 0xc3 is truecolor, except for the documented sentinels (dwg.h): rgb 0 = ByBlock,
    // 0x100 = ByLayer, 0x101 = none. Fall through to the index path for those.
    //
    // AutoCAD 2018 (AC1032) also writes an *indexed* layer/entity colour as a 0xc3 CMC whose
    // rgb payload is just the ACI in the low byte (e.g. 0xc3000007 == ACI 7). LibreDWG does not
    // resolve that to RGB the way it does for 0xc2. A real 24-bit truecolour always has a
    // non-zero red or green byte; when only the low byte is set, treat it as an ACI index so a
    // 0xc3-encoded "layer 0 white" does not import as near-black #000007.
    const unsigned c = rgb & 0xFFFFFFu;
    if (c != 0 && c != 0x100u && c != 0x101u && (c & 0xFFFF00u) != 0) {
      char buf[16];
      std::snprintf(buf, sizeof(buf), "#%06X", c);
      return std::string(buf);
    }
    if (c == 7)
      return "White";  // index 7 shows black on paper, which true color white does not
    if ((c & 0xFFFF00u) == 0 && c >= 1 && c <= 255) {
      char buf[16];
      std::snprintf(buf, sizeof(buf), "#%06X",
                    static_cast<unsigned>(DxfRgbPackedFromAci(static_cast<int>(c)) & 0xFFFFFFu));
      return std::string(buf);
    }
  }
  // A negative ACI encodes "layer turned off" (dwg.h); the on/off state is captured separately,
  // so recover the real ACI here rather than discarding the colour.
  if (index < 0)
    index = -index;
  if (index == 256)
    return "ByLayer";
  if (index == 0)
    return "ByBlock";
  if (index == 7)
    return "White";
  char buf[16];
  std::snprintf(buf, sizeof(buf), "#%06X", static_cast<unsigned>(DxfRgbPackedFromAci(index) & 0xFFFFFFu));
  return std::string(buf);
}

double LegacyLeaderEffectiveDimScale(double styleDimScale, double headerDimScale, double paperUnits,
                                     double drawingUnits) {
  if (!(styleDimScale > 0.0) || !std::isfinite(styleDimScale))
    return headerDimScale;
  // In some architectural DWGs (including MESSER), the style's default 1 is accompanied by a
  // header DIMSCALE equal to the active inch-fraction-to-foot scale ratio. AutoCAD exposes that
  // header value divided by twelve as the legacy LEADER scale factor. Otherwise the referenced
  // DIMSTYLE is authoritative, including when its scale is exactly 1.
  if (std::fabs(styleDimScale - 1.0) <= 1e-9 && headerDimScale > 0.0 && std::isfinite(headerDimScale) &&
      paperUnits > 0.0 && paperUnits < 1.0 && std::fabs(drawingUnits - 12.0) <= 1e-6) {
    const double scaleRatio = drawingUnits / paperUnits;
    const double tolerance = std::max(1.0, std::fabs(scaleRatio)) * 1e-6;
    if (std::fabs(headerDimScale - scaleRatio) <= tolerance)
      return headerDimScale;
  }
  return styleDimScale;
}

double LegacyLeaderScaleFactor(double dimScale, double paperUnits, double drawingUnits) {
  if (!(dimScale > 0.0) || !std::isfinite(dimScale))
    return 1.0;
  if (!(paperUnits > 0.0) || !(drawingUnits > 0.0) ||
      !std::isfinite(paperUnits) || !std::isfinite(drawingUnits))
    return dimScale;
  const double scaleRatio = drawingUnits / paperUnits;
  const double tolerance = std::max(1.0, std::fabs(scaleRatio)) * 1e-6;
  if (paperUnits < 1.0 && std::fabs(drawingUnits - 12.0) <= 1e-6 &&
      std::fabs(dimScale - scaleRatio) <= tolerance)
    return dimScale / drawingUnits;
  return dimScale;
}

/// REQ-320 increment 2 (TASK-734): convert LibreDWG-attached SAB/ASM binary to SAT text.
[[nodiscard]] std::string SatTextFrom3dSolidSab(Dwg_Entity__3DSOLID* sol) {
  if (sol == nullptr || sol->acis_data == nullptr || sol->sab_size == 0)
    return {};
  // Converting again would rebuild `encr_sat_data` over the first conversion's buffers (leaking
  // them); a solid reached twice reuses the SAT it already has.
  if (!sol->_dxf_sab_converted && dwg_convert_SAB_to_SAT1(sol) != 0)
    return {};
  std::string sat;
  if (sol->num_blocks > 0 && sol->block_size != nullptr && sol->encr_sat_data != nullptr) {
    for (BITCODE_BL i = 0; i < sol->num_blocks; ++i) {
      if (sol->block_size[i] == 0)
        break;
      if (sol->encr_sat_data[i] != nullptr)
        sat.append(sol->encr_sat_data[i], sol->block_size[i]);
    }
  }
  return sat;
}

std::string CivilLabelFontFamily(const AppCommandState& st, const SurveyPointLabelStyleDefinition* style) {
  if (style != nullptr && !style->fontFamily.empty())
    return TextStyles::EffectiveFontFamily(style->fontFamily);
  if (const auto* textStyle = TextStyles::Find(st.drawing.textStyles, "pnts"))
    return TextStyles::EffectiveFontFamily(textStyle->fontFamily);
  if (const auto* textStyle = TextStyles::Find(st.drawing.textStyles, "Standard"))
    return TextStyles::EffectiveFontFamily(textStyle->fontFamily);
  return TextStyles::kDefaultFontFamily;
}

}  // namespace libredwgcad_detail

namespace {

std::string FromT(const Dwg_Data* dwg, BITCODE_T t);

struct LegacyLeaderScaleContext {
  double paperUnits = 0.0;
  double drawingUnits = 0.0;
  std::uint64_t scaleHandle = 0;  ///< The CANNOSCALE SCALE object.
  bool modelSpace = true;  ///< False while reading a layout sheet, where annotative objects are always 1:1.
  bool goSurveyWritten = false;  ///< The file carries a GoSurvey trailer: older releases' quirks apply.
};

/// Issue #1685: the annotation scale a top-level model-space annotative TEXT/MTEXT's stored height and frame
/// belong to, as model units per paper inch. AutoCAD stores them at the entity's default context's scale;
/// without one that names a scale, the current annotation scale (CANNOSCALE) is the best evidence, and
/// \p fromCannoscale says so. 0 keeps the drawing plot scale.
[[nodiscard]] double AnnotativeSourceUnitsPerPlottedInch(const Dwg_Data* dwg, const Dwg_Object_Entity* ent,
                                                         const LegacyLeaderScaleContext& context, int depth,
                                                         bool* fromCannoscale) {
  *fromCannoscale = false;
  if (depth != 0 || !context.modelSpace)
    return 0.0;
  if (const double mup = DwgImportDefaultContextUnitsPerPlottedInch(dwg, ent); mup > 0.0)
    return mup;
  if (!(context.paperUnits > 0.0) || !(context.drawingUnits > 0.0))
    return 0.0;
  const double mup = context.drawingUnits / context.paperUnits;
  *fromCannoscale = std::isfinite(mup);
  return *fromCannoscale ? mup : 0.0;
}

LegacyLeaderScaleContext ReadLegacyLeaderScaleContext(Dwg_Data* dwg) {
  LegacyLeaderScaleContext context;
  if (dwg == nullptr)
    return context;
  const char* currentScale = dwg_variable_dict(dwg, "CANNOSCALE");
  if (currentScale == nullptr)
    return context;
  const std::string scaleName = FromT(dwg, reinterpret_cast<BITCODE_T>(const_cast<char*>(currentScale)));
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object* object = &dwg->object[i];
    if (object->fixedtype != DWG_TYPE_SCALE || object->tio.object == nullptr ||
        object->tio.object->tio.SCALE == nullptr)
      continue;
    const Dwg_Object_SCALE* scale = object->tio.object->tio.SCALE;
    if (FromT(dwg, scale->name) != scaleName)
      continue;
    context.paperUnits = scale->paper_units;
    context.drawingUnits = scale->drawing_units;
    context.scaleHandle = object->handle.value;
    return context;
  }
  return context;
}

constexpr double kPi = 3.14159265358979323846;
// Native AcCmColor CMC tags, verified against the source drawing's Civil API values.
// LibreDWG's enum names for these two byte values are reversed.
constexpr auto kNativeCmcByColor = static_cast<Dwg_Color_Method>(0xc2);
constexpr auto kNativeCmcByAci = static_cast<Dwg_Color_Method>(0xc3);

std::string LowerAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return s;
}

struct Xf2 {
  double ox = 0, oy = 0;
  double ang = 0;
  double sx = 1, sy = 1;
  void apply(double x, double y, double* oxOut, double* oyOut) const {
    const double c = std::cos(ang);
    const double s = std::sin(ang);
    const double xr = x * sx;
    const double yr = y * sy;
    *oxOut = ox + c * xr - s * yr;
    *oyOut = oy + s * xr + c * yr;
  }
  [[nodiscard]] double scaleAlong(double x, double y) const {
    const double length = std::hypot(x, y);
    if (!(length > 1e-12) || !std::isfinite(length))
      return 1.0;
    return std::hypot(sx * x, sy * y) / length;
  }
  [[nodiscard]] bool isIdentity() const {
    return std::fabs(ox) < 1e-9 && std::fabs(oy) < 1e-9 && std::fabs(ang) < 1e-9 &&
           std::fabs(sx - 1.0) < 1e-9 && std::fabs(sy - 1.0) < 1e-9;
  }
};

/// Gives \p e the shape, plane and span of \p el, which \ref EllipseForExchange has been through (issue #1908).
void SetDwgEllipse(Dwg_Entity_ELLIPSE* e, const CadEllipse& el) {
  const ucs::Ucs plane = CurvePlane(el);
  const ray3d::Vec3 major = ray3d::Add(ray3d::Scale(plane.xAxis, el.majVx), ray3d::Scale(plane.yAxis, el.majVy));
  e->sm_axis.x = major.x;
  e->sm_axis.y = major.y;
  e->sm_axis.z = major.z;
  e->extrusion.x = plane.zAxis.x;
  e->extrusion.y = plane.zAxis.y;
  e->extrusion.z = plane.zAxis.z;
  e->axis_ratio = el.ratio;
  const bool whole = EllipseIsFullTurn(el);
  e->start_angle = whole ? 0.0 : el.startRad;
  e->end_angle = whole ? 2.0 * kPi : el.startRad + el.sweepRad;
}

// REQ-312 / GitHub issue #435: DWG equivalent of DxfOcsToWorld / DxfExtrusionIsFlat.
[[nodiscard]] inline bool DwgExtrusionIsFlat(double nx, double ny, double nz) {
  return nx == 0.0 && ny == 0.0 && nz == 1.0;
}

[[nodiscard]] inline bool DwgOcsToWorld(double x, double y, double z, double nx, double ny, double nz,
                                        ray3d::Vec3* out) {
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
    return false;
  if (out)
    *out = ucs::UcsToWorld(frame, {x, y, z});
  return true;
}

inline void RotateExtrusionByXf(const Xf2& xf, double* nx, double* ny) {
  if (nx == nullptr || ny == nullptr)
    return;
  if (std::fabs(xf.ang) < 1e-12)
    return;
  const double c = std::cos(xf.ang);
  const double s = std::sin(xf.ang);
  const double ox = *nx;
  const double oy = *ny;
  *nx = c * ox - s * oy;
  *ny = s * ox + c * oy;
}

// LibreDWG keeps table/entity strings in the file's *native* encoding. For R2007+ DWGs that is
// UTF-16LE (BITCODE_TU); casting straight to char* truncates the name at the first NUL byte
// (issue #140). IS_FROM_TU_DWG is LibreDWG's own decode-side gate for this.
std::string FromT(const Dwg_Data* dwg, BITCODE_T t) {
  return libredwgcad_detail::DecodeDwgString(t, dwg != nullptr && IS_FROM_TU_DWG(dwg));
}

static std::string LayoutNameFromT(const Dwg_Data* dwg, BITCODE_T t) {
  // LibreDWG's DXF LAYOUT reader stores layout_name as TU even though the rest of the
  // DXF-imported text remains UTF-8. DWG_OPTS_INDXF disables IS_FROM_TU_DWG globally.
  const bool utf16le = dwg != nullptr &&
                       (IS_FROM_TU_DWG(dwg) || (dwg->opts & DWG_OPTS_INDXF) != 0);
  return libredwgcad_detail::DecodeDwgString(t, utf16le);
}

std::string LayerName(Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  if (dwg == nullptr || ent == nullptr || ent->layer == nullptr)
    return "0";
  Dwg_Object* o = dwg_resolve_handle_silent(dwg, ent->layer->absolute_ref);
  if (o == nullptr || o->fixedtype != DWG_TYPE_LAYER || o->tio.object == nullptr)
    return "0";
  const Dwg_Object_LAYER* ly = o->tio.object->tio.LAYER;
  if (ly == nullptr)
    return "0";
  const std::string n = LayoutNameFromT(dwg, ly->name);
  return n.empty() ? std::string("0") : n;
}

std::string ColorStorage(const Dwg_Color& c) {
  // R2004+ entity ENC: true RGB in the low 24 bits when flag 0x80 is set (common_entity_data.spec).
  if ((c.flag & 0x80) != 0) {
    const unsigned rgb24 = static_cast<unsigned>(c.rgb) & 0xFFFFFFu;
    // ENC explicitly identifies these bytes as RGB. CMC palette/sentinel heuristics do not
    // apply: pure blue, black and #000100 are ordinary true colors in this representation.
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%06X", rgb24);
    return std::string(buf);
  }
  return libredwgcad_detail::ColorToStorage(static_cast<int>(c.index), c.method,
                                            static_cast<unsigned>(c.rgb));
}

std::string EntityLinetypeName(Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  if (dwg == nullptr || ent == nullptr)
    return "ByLayer";
  // ltype_flags: 0 ByLayer, 1 ByBlock, 2 Continuous, 3 has explicit handle.
  if (ent->ltype_flags == 1)
    return "ByBlock";
  if (ent->ltype_flags != 3 || ent->ltype == nullptr)
    return "ByLayer";
  Dwg_Object* o = dwg_resolve_handle_silent(dwg, ent->ltype->absolute_ref);
  if (o == nullptr || o->fixedtype != DWG_TYPE_LTYPE || o->tio.object == nullptr ||
      o->tio.object->tio.LTYPE == nullptr)
    return "ByLayer";
  std::string n = FromT(dwg, o->tio.object->tio.LTYPE->name);
  const std::string l = LowerAscii(n);
  if (l.empty() || l == "bylayer")
    return "ByLayer";
  if (l == "continuous")
    return "Continuous";
  return n;
}

static std::string PlotStyleNameFromRef(Dwg_Data* dwg, BITCODE_H ref) {
  if (dwg == nullptr || ref == nullptr) return "Normal";
  const std::uint64_t handle = ref->absolute_ref;
  BITCODE_H dictRef = dwg->header_vars.DICTIONARY_PLOTSTYLENAME;
  Dwg_Object* dictObj = dictRef ? dwg_resolve_handle_silent(dwg, dictRef->absolute_ref) : nullptr;
  if (dictObj == nullptr || dictObj->fixedtype != DWG_TYPE_DICTIONARYWDFLT || dictObj->tio.object == nullptr ||
      dictObj->tio.object->tio.DICTIONARYWDFLT == nullptr) return "Normal";
  const auto* dict = dictObj->tio.object->tio.DICTIONARYWDFLT;
  if (dict->defaultid != nullptr && dict->defaultid->absolute_ref == handle) return "Normal";
  for (BITCODE_BL i = 0; i < dict->numitems; ++i) {
    if (dict->itemhandles != nullptr && dict->itemhandles[i] != nullptr &&
        dict->itemhandles[i]->absolute_ref == handle && dict->texts != nullptr) {
      const std::string name = FromT(dwg, dict->texts[i]);
      return name.empty() ? "Normal" : name;
    }
  }
  return "Normal";
}

// REQ-170, issue #609: DWG stores lineweight as a table index (see dxf_cvt_lweight in dwg.c);
// GoSurvey stores millimetres on paper, or -1 for ByLayer / default.
float LineweightMmFromDwgIndex(BITCODE_RC idx) {
  return CadDxfLineweightMmFromEnum370(dxf_cvt_lweight(static_cast<BITCODE_BSd>(idx)));
}

BITCODE_RC LineweightDwgIndexFromMm(float mm, bool layerRow) {
  if (mm < 0.f)  // -3 default / -2 ByBlock / -1 ByLayer
    return static_cast<BITCODE_RC>(layerRow ? 31 : mm == kLineweightByBlockMm ? 30 : 29);
  return static_cast<BITCODE_RC>(dxf_revcvt_lweight(CadDxfLineweightEnum370FromMm(mm)));
}

/// The color flag that says the entity carries its own transparency.
constexpr uint16_t kEncHasTransparency = 0x20;

/// The transparency an entity's color carries; -1 when it is ByLayer or ByBlock. The packed value is DXF group 440's.
float Transparency01FromEntityColor(const Dwg_Color& c) {
  if ((c.flag & kEncHasTransparency) == 0)
    return -1.f;
  // GoSurvey up to 0.9.0 wrote type 3, which AutoCAD never does, and transparency in place of opacity (ADR 0033).
  if (c.alpha_type == 3)
    return static_cast<float>(std::round(100.0 * c.alpha / 255.0) / 100.0);
  return DxfTransparency01From440(static_cast<int>((static_cast<BITCODE_BL>(c.alpha_type) << 24) | c.alpha));
}

/// Gives an entity's color its own transparency, 0 included. A negative one is ByLayer and leaves the color alone.
void ApplyEntityTransparency(Dwg_Color* color, float transparency01) {
  int packed = 0;
  if (color == nullptr || !DxfTransparency440(transparency01, &packed))
    return;
  color->flag = static_cast<uint16_t>(color->flag | kEncHasTransparency);
  color->alpha_raw = static_cast<BITCODE_BL>(packed);
  color->alpha_type = static_cast<BITCODE_BB>(color->alpha_raw >> 24);
  color->alpha = static_cast<BITCODE_RC>(color->alpha_raw & 0xFFu);
}

EntityAttributes AttrFromEnt(Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  EntityAttributes a{};
  a.layer = LayerName(dwg, ent);
  if (ent != nullptr) {
    a.color = ColorStorage(ent->color);
    a.plotStyleName = ent->plotstyle_flags == 3 ? PlotStyleNameFromRef(dwg, ent->plotstyle)
                       : ent->plotstyle_flags == 1 ? "ByBlock" : "ByLayer";
    a.linetype = EntityLinetypeName(dwg, ent);
    a.lineweightMm = dxf_cvt_lweight(static_cast<BITCODE_BSd>(ent->linewt)) == -2 ? kLineweightByBlockMm
                                                                                  : LineweightMmFromDwgIndex(ent->linewt);
    a.transparency = Transparency01FromEntityColor(ent->color);
  }
  return a;
}

void NoteSkip(std::unordered_map<std::string, int>* hist, const char* name) {
  if (hist == nullptr || name == nullptr)
    return;
  ++(*hist)[name];
}

static void PushImportedMesh(AppCommandState& st, Dwg_Data* dwg, Dwg_Object_Entity* owner,
                             std::shared_ptr<CadMesh> mesh, EntityAttributes at) {
  if (dwg != nullptr && owner != nullptr)
    DwgImportApplyEntityMaterial(dwg, owner, &at);
  st.drawing.cadMeshes.push_back(std::move(mesh));
  st.drawing.cadMeshAttrs.push_back(at);
}

void LocalLine(AppCommandState& st, double x0, double y0, double z0, double x1, double y1, double z1,
               const EntityAttributes& at) {
  st.drawing.pushLine(CadLineRecord{x0 - st.drawing.worldDocumentOriginX, y0 - st.drawing.worldDocumentOriginY, z0,
                            x1 - st.drawing.worldDocumentOriginX, y1 - st.drawing.worldDocumentOriginY, z1});
  st.drawing.userLineAttrs.push_back(at);
}

void LocalCircle(AppCommandState& st, double cx, double cy, double r, double z, const EntityAttributes& at,
                 double nx = 0.0, double ny = 0.0, double nz = 1.0) {
  st.drawing.pushCircle(CadCircleRecord{cx - st.drawing.worldDocumentOriginX, cy - st.drawing.worldDocumentOriginY, z, r});
  st.drawing.userCircleAttrs.push_back(at);
  PushCircleNormal(st.drawing.userCircleNormals, nx, ny,
                   static_cast<double>(nz));
}

template <class T>
void ArcFromAngles(double a0, double a1, T* startRad, T* sweepRad) {
  double sweep = a1 - a0;
  if (std::fabs(sweep) < 1e-12)
    sweep = 2.0 * kPi;
  while (sweep < 0.0)
    sweep += 2.0 * kPi;
  while (sweep > 2.0 * kPi)
    sweep -= 2.0 * kPi;
  if (sweep < 1e-12)
    sweep = 2.0 * kPi;
  *startRad = static_cast<T>(a0);
  *sweepRad = static_cast<T>(sweep);
}

void LocalArc(AppCommandState& st, double cx, double cy, double r, double a0, double a1, double z,
              const EntityAttributes& at, double nx = 0.0, double ny = 0.0, double nz = 1.0) {
  if (r <= 1e-12)
    return;
  CadArc arc{};
  arc.cx = cx - st.drawing.worldDocumentOriginX;
  arc.cy = cy - st.drawing.worldDocumentOriginY;
  arc.r = r;
  ArcFromAngles(a0, a1, &arc.startRad, &arc.sweepRad);
  arc.z = z;
  arc.nx = nx;
  arc.ny = ny;
  arc.nz = nz;
  st.drawing.userArcs.push_back(arc);
  st.drawing.userArcAttrs.push_back(at);
}

// REQ-316 / ADR-047: `bulge`, when given, is one entry per vertex (DXF group 42's own convention) —
// null or shorter than `xyz`'s vertex count means every segment stays straight, matching every
// caller that predates bulge support (POLYLINE_2D/POLYLINE_3D below have no bulge concept at all).
void LocalPolyline(AppCommandState& st, const std::vector<double>& xyz, bool closed,
                   const EntityAttributes& at, const std::vector<double>* bulge = nullptr,
                   const ray3d::Vec3& normal = {0.0, 0.0, 1.0}) {
  const size_t nv = xyz.size() / 3;
  if (nv < 2)
    return;
  const int base = st.drawing.userPolylineOffsets.empty() ? 0 : st.drawing.userPolylineOffsets.back();
  if (st.drawing.userPolylineOffsets.empty())
    st.drawing.userPolylineOffsets.push_back(base);
  for (size_t i = 0; i < nv; ++i) {
    st.drawing.pushVertex(CadPolyVertex{xyz[i * 3 + 0] - st.drawing.worldDocumentOriginX, xyz[i * 3 + 1] - st.drawing.worldDocumentOriginY, xyz[i * 3 + 2]});
  }
  st.drawing.userPolylineOffsets.push_back(base + static_cast<int>(nv));
  st.drawing.userPolylineClosed.push_back(closed ? uint8_t{1} : uint8_t{0});
  st.drawing.userPolylineAttrs.push_back(at);
  bool anyBulge = bulge != nullptr;
  if (anyBulge) {
    anyBulge = false;
    for (size_t i = 0; i < nv && i < bulge->size(); ++i)
      if ((*bulge)[i] != 0.0) { anyBulge = true; break; }
  }
  if (anyBulge || !st.drawing.userPolylineVertsBulge.empty()) {
    SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
    const size_t tail = st.drawing.userPolylineVertsBulge.size() >= nv ? st.drawing.userPolylineVertsBulge.size() - nv : 0;
    if (bulge)
      for (size_t i = 0; i < nv && i < bulge->size(); ++i)
        st.drawing.userPolylineVertsBulge[tail + i] = (*bulge)[i];
  }
  auto& normals = st.drawing.userPolylineVertsNormal;
  const bool tilted = !DwgExtrusionIsFlat(normal.x, normal.y, normal.z);
  if (tilted || !normals.empty())
    SyncPolylineNormal(normals, st.drawing.userPolylineVerts.size());
  if (tilted) {
    for (size_t k = normals.size() - nv * 3; k < normals.size(); k += 3) {
      normals[k] = normal.x;
      normals[k + 1] = normal.y;
      normals[k + 2] = normal.z;
    }
  }
}

void ImportAnnotativeVisibilityFromEntityEed(const Dwg_Object_Entity* ent, std::vector<std::string>* out);

static void MergeDefaultMtextContextIntoAnnotation(const Dwg_Data* dwg, const Dwg_Object_Entity* ent,
                                                   const Xf2& xf, AppCommandState& st,
                                                   CadAnnotation* a) {
  assert(dwg != nullptr && ent != nullptr && a != nullptr);
  if (!a->annotative)
    return;
  const Dwg_Object* ctxObj = DwgImportResolveDefaultContextObject(dwg, ent);
  if (ctxObj == nullptr || ctxObj->fixedtype != DWG_TYPE_MTEXTOBJECTCONTEXTDATA ||
      ctxObj->tio.object == nullptr)
    return;
  const Dwg_Object_MTEXTOBJECTCONTEXTDATA* ctx = ctxObj->tio.object->tio.MTEXTOBJECTCONTEXTDATA;
  if (ctx == nullptr)
    return;
  double wx = 0.0;
  double wy = 0.0;
  xf.apply(ctx->ins_pt.x, ctx->ins_pt.y, &wx, &wy);
  // Issue #1667: the context gives insertion, direction and attachment. Its DXF 40 is the BOX height, not
  // the text height, so the entity's text height and frame size are kept and re-placed around it.
  const double w = CadMtextFrameWidth(*a), h = CadMtextFrameHeight(*a);
  a->insX = wx - st.drawing.worldDocumentOriginX;
  a->insY = wy - st.drawing.worldDocumentOriginY;
  a->insZ = ctx->ins_pt.z;
  if (std::hypot(ctx->x_axis_dir.x, ctx->x_axis_dir.y) > 1e-12)
    a->rotationRad = std::atan2(ctx->x_axis_dir.y, ctx->x_axis_dir.x) + xf.ang;
  if (ctx->attachment >= 1 && ctx->attachment <= 9)
    a->mtextAttach = static_cast<int>(ctx->attachment);
  CadMtextPlaceFrame(*a, w, h);
  DwgImportNoteDefaultContextMerged();
}

static void MergeDefaultTextContextIntoAnnotation(const Dwg_Data* dwg, const Dwg_Object_Entity* ent,
                                                  const Xf2& xf, AppCommandState& st, CadAnnotation* a) {
  assert(dwg != nullptr && ent != nullptr && a != nullptr);
  if (!a->annotative)
    return;
  const Dwg_Object* ctxObj = DwgImportResolveDefaultContextObject(dwg, ent);
  if (ctxObj == nullptr || ctxObj->fixedtype != DWG_TYPE_TEXTOBJECTCONTEXTDATA ||
      ctxObj->tio.object == nullptr)
    return;
  const Dwg_Object_TEXTOBJECTCONTEXTDATA* ctx = ctxObj->tio.object->tio.TEXTOBJECTCONTEXTDATA;
  if (ctx == nullptr)
    return;
  double wx = 0.0;
  double wy = 0.0;
  xf.apply(ctx->ins_pt.x, ctx->ins_pt.y, &wx, &wy);
  a->insX = wx - st.drawing.worldDocumentOriginX;
  a->insY = wy - st.drawing.worldDocumentOriginY;
  a->rotationRad = ctx->rotation + xf.ang;
  DwgImportNoteDefaultContextMerged();
}

// An imported MTEXT's frame (issue #1667): see CadMtextPlaceImportedFrame.
struct ImportedMtextFrame {
  int attachment = 1;
  double definedWidth = 0.0;
  double extentsWidth = 0.0;
  double extentsHeight = 0.0;
  double definedHeight = 0.0;
};
void LocalText(AppCommandState& st, double x, double y, double z, double height, double rotRad,
               const std::string& text, CadAnnotation::Kind kind, const EntityAttributes& at,
               bool annotative = false, const Dwg_Object_Entity* ownerEnt = nullptr,
               const Dwg_Data* dwg = nullptr, const Xf2* xf = nullptr,
               const ImportedMtextFrame& frame = {}, double annotativeSourceMup = 0.0) {
  CadAnnotation a{};
  a.kind = kind;
  a.insX = x - st.drawing.worldDocumentOriginX;
  a.insY = y - st.drawing.worldDocumentOriginY;
  a.insZ = z;
  const double mup = std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1e-6);
  // Issue #1685: an annotative object's size is stored at the file's annotation scale.
  const double sourceMup = annotative && annotativeSourceMup > 0.0 ? annotativeSourceMup : mup;
  a.plottedHeightInches = height / sourceMup;
  a.rotationRad = rotRad;
  a.text = text;
  a.annotative = annotative;
  if (kind == CadAnnotation::Kind::Mtext) {
    // Issue #1667: the insertion is the DXF 71 attachment point of the frame, turned with the text.
    CadMtextPlaceImportedFrame(a, height, frame.attachment, frame.definedWidth, frame.extentsWidth, frame.extentsHeight);
    // An annotative frame is kept at the drawing scale and drawn at the annotation scale (ADR 0013).
    if (sourceMup != mup || frame.definedHeight > 0.0) {
      const double toDrawingScale = mup / sourceMup;
      const double frameHeight = frame.definedHeight > 0.0 ? frame.definedHeight : CadMtextFrameHeight(a);
      CadMtextPlaceFrame(a, CadMtextFrameWidth(a) * toDrawingScale,
                         static_cast<double>(frameHeight * toDrawingScale));
    }
  }
  if (ownerEnt != nullptr)
    ImportAnnotativeVisibilityFromEntityEed(ownerEnt, &a.annotativeVisibleScaleNames);
  st.drawing.cadAnnotations.push_back(std::move(a));
  st.drawing.cadAnnotationAttrs.push_back(at);
  if (ownerEnt != nullptr && dwg != nullptr && xf != nullptr) {
    CadAnnotation* back = &st.drawing.cadAnnotations.back();
    if (kind == CadAnnotation::Kind::Mtext)
      MergeDefaultMtextContextIntoAnnotation(dwg, ownerEnt, *xf, st, back);
    else if (kind == CadAnnotation::Kind::Text)
      MergeDefaultTextContextIntoAnnotation(dwg, ownerEnt, *xf, st, back);
  }
}

// A TEXT or MTEXT standing in a tilted plane (issue #1700), read at the top level: \p a is put in
// the plane of \p extrusion, its insertion \p worldIns (world coordinates) and its reading direction
// \p worldDir read in that plane. False, leaving \p a in plan, for a normal in plan or a degenerate one.
static bool PlaceTiltedImportedText(const AppCommandState& st, CadAnnotation* a, const BITCODE_3BD& extrusion,
                                    const ray3d::Vec3& worldIns, const ray3d::Vec3& worldDir) {
  const ray3d::Vec3 n{extrusion.x, extrusion.y, extrusion.z};
  if (!std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.z) ||
      IsFlatNormal(n.x, n.y, n.z))
    return false;
  ucs::Ucs ocs;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, n, &ocs))
    return false;
  const bool mtext = a->kind == CadAnnotation::Kind::Mtext;
  const double w = mtext ? CadMtextFrameWidth(*a) : 0.0;
  const double h = mtext ? CadMtextFrameHeight(*a) : 0.0;
  const ray3d::Vec3 local{worldIns.x - st.drawing.worldDocumentOriginX, worldIns.y - st.drawing.worldDocumentOriginY,
                          worldIns.z};
  a->nx = ocs.zAxis.x;
  a->ny = ocs.zAxis.y;
  a->nz = ocs.zAxis.z;
  a->insZ = ray3d::Dot(local, ocs.zAxis);
  const ucs::Point2D q = CadAnnotationLocalToPlane(*a, local);
  a->insX = q.x;
  a->insY = q.y;
  if (ray3d::Length(worldDir) > 1e-12)
    a->rotationRad = std::atan2(ray3d::Dot(worldDir, ocs.yAxis), ray3d::Dot(worldDir, ocs.xAxis));
  if (mtext)
    CadMtextPlaceFrame(*a, w, h);
  return true;
}

#include "LibreDwgReadCurvesAndMeshes.inl"

#include "LibreDwgReadLeaders.inl"

#include "LibreDwgReadBlocksAndSolids.inl"

#include "LibreDwgReadDimensionsAndHatches.inl"

#include "LibreDwgReadCivilObjects.inl"

#include "LibreDwgReadModelEntities.inl"

#include "LibreDwgReadLayersAndStyles.inl"

#include "LibreDwgWriteLayersAndStyles.inl"

#include "LibreDwgWriteBlockDefinitions.inl"

#include "LibreDwgAlignmentEed.inl"

#include "LibreDwgWriteAnnotationScales.inl"

#include "LibreDwgWritePaperSpaceBlocks.inl"

#include "LibreDwgWriteMeshesAndSolids.inl"

#include "LibreDwgExportLosses.inl"

#include "LibreDwgWriteEntityGeometry.inl"

#include "LibreDwgWriteLayouts.inl"

#include "LibreDwgReadLayouts.inl"

#include "LibreDwgWriteModelEntities.inl"

bool WriteDxfFile(const char* pathUtf8, Dwg_Data* dwg, const std::string& currentTab,
                  std::vector<std::string>& log) {
  // dwg_write_dxf walks BLOCK_HEADER.first_entity. A drawing built only with
  // dwg_add_* often encodes to DWG correctly but has an empty DXF ENTITIES
  // section until it is read back.
  const auto output = std::filesystem::u8path(pathUtf8);
  const auto tmp = std::filesystem::u8path(output.u8string() + ".gosurvey-tmp.dwg");
  std::error_code ec;
  std::filesystem::remove(tmp, ec);
  if (dwg_write_file(tmp.u8string().c_str(), dwg) != DWG_NOERR) {
    log.push_back("DXF export — LibreDWG could not encode an intermediate DWG.");
    std::filesystem::remove(tmp, ec);
    return false;
  }
  Dwg_Data loaded;
  std::memset(&loaded, 0, sizeof(loaded));
  const int rd = dwg_read_file(tmp.u8string().c_str(), &loaded);
  std::filesystem::remove(tmp, ec);
  if (rd >= DWG_ERR_CRITICAL) {
    log.push_back("DXF export — LibreDWG could not re-read the intermediate DWG.");
    dwg_free(&loaded);
    return false;
  }

  Bit_Chain dat;
  std::memset(&dat, 0, sizeof(dat));
  dat.version = loaded.header.version;
  dat.from_version = loaded.header.from_version;
#if defined(_MSC_VER)
  if (_wfopen_s(&dat.fh, output.c_str(), L"wb") != 0 || dat.fh == nullptr) {
#else
  dat.fh = std::fopen(pathUtf8, "wb");
  if (dat.fh == nullptr) {
#endif
    log.push_back("DXF export failed: could not create " + std::string(pathUtf8) + ".");
    dwg_free(&loaded);
    return false;
  }
  const int err = dwg_write_dxf(&dat, &loaded);
  const int closeResult = std::fclose(dat.fh);
  if (dat.chain != nullptr)
    std::free(dat.chain);
  dwg_free(&loaded);
  if (err >= DWG_ERR_CRITICAL || closeResult != 0) {
    log.push_back("DXF export — LibreDWG encode failed.");
    std::filesystem::remove(output, ec);
    return false;
  }
  if (!BumpExportedDxfHandseed(pathUtf8) || !SetExportedDxfCurrentTab(pathUtf8, currentTab)) {
    log.push_back("DXF export — could not finish writing drawing metadata.");
    std::filesystem::remove(output, ec);
    return false;
  }
  return true;
}

bool WriteDwgFile(const char* pathUtf8, Dwg_Data* dwg, std::vector<std::string>& log) {
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0')
    return false;
  const std::filesystem::path dst = std::filesystem::u8path(pathUtf8);
  const std::filesystem::path tmp =
      std::filesystem::path(dst.u8string() + u8".gosurvey-tmp.dwg");
  std::error_code ec;
  std::filesystem::remove(tmp, ec);
  const std::string tmpUtf8 = tmp.u8string();
  const int err = dwg_write_file(tmpUtf8.c_str(), dwg);
  if (err != DWG_NOERR) {
    log.push_back("DWG export — LibreDWG encode failed.");
    std::filesystem::remove(tmp, ec);
    return false;
  }
  std::filesystem::rename(tmp, dst, ec);
  if (ec) {
    ec.clear();
    std::filesystem::copy_file(tmp, dst, std::filesystem::copy_options::overwrite_existing, ec);
    const unsigned long osErr = ec ? static_cast<unsigned long>(ec.value()) : 0ul;
    std::error_code rmEc;
    std::filesystem::remove(tmp, rmEc);
    if (ec) {
      log.push_back("DWG export failed: " + gosurvey::io::FormatFileWriteFailureMessage(dst, osErr));
      return false;
    }
  }
  return true;
}

}  // namespace

/// REQ-362: the drawing's GEODATA (the one hosted by model space, else the first), copied out for
/// ApplyDwgGeoData. False when the file has none.
static bool ReadDwgGeoData(Dwg_Data* dwg, DwgGeoData* out) {
  const Dwg_Object* ms = dwg_model_space_object(dwg);
  const BITCODE_RLL msHandle = ms != nullptr ? ms->handle.value : 0;
  const Dwg_Object_GEODATA* found = nullptr;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_GEODATA || o->tio.object == nullptr || o->tio.object->tio.GEODATA == nullptr)
      continue;
    const Dwg_Object_GEODATA* g = o->tio.object->tio.GEODATA;
    if (g == nullptr)
      continue;
    if (found == nullptr)
      found = g;
    if (g->host_block != nullptr && g->host_block->absolute_ref == msHandle) {
      found = g;
      break;
    }
  }
  if (found == nullptr)
    return false;
  const Dwg_Object_GEODATA& g = *found;
  out->designX = g.design_pt.x;
  out->designY = g.design_pt.y;
  out->reference = g.coord_type == 3   ? DwgGeoData::Reference::Geographic
                   : g.coord_type == 2 ? DwgGeoData::Reference::ProjectedGrid
                                       : DwgGeoData::Reference::None;
  out->refX = g.ref_pt.x;
  out->refY = g.ref_pt.y;
  out->northX = g.north_dir.x;
  out->northY = g.north_dir.y;
  if (g.class_version <= 1) {
    // The 2009 layout (R2000-R2007 files; REQ-362 item 3): the reference point is (latitude,
    // longitude) and north is an angle in radians from +Y, with no north vector.
    out->reference = DwgGeoData::Reference::Geographic;
    out->refX = g.ref_pt.y;
    out->refY = g.ref_pt.x;
    out->northX = std::sin(g.north_dir_angle_deg);
    out->northY = std::cos(g.north_dir_angle_deg);
  }
  out->scaleEstimation = static_cast<int>(g.scale_est);
  out->userScaleFactor = g.user_scale_factor;
  out->seaLevelCorrection = g.do_sea_level_corr != 0;
  out->seaLevelElevation = g.sea_level_elev;
  out->projectionRadius = g.coord_proj_radius;
  out->coordinateSystemDefinition = FromT(dwg, g.coord_system_def);
  return true;
}

// LibreDWG has no dwg_add_GEODATA (HAVE_NO_DWG_ADD_GEODATA). Its own NEW_OBJECT / API_ADD_OBJECT
// macros (src/dwg_api.c) do what WriteDwgGeoData does, with these two library functions that dwg.h
// does not declare (src/dwg.c, src/decode.c; both non-static).
extern "C" void dwg_set_next_objhandle(Dwg_Object* obj);
extern "C" void dwg_resolve_objectrefs_silent(Dwg_Data* dwg);

/// REQ-362 item 2: \p g as a GEODATA on model space's extension dictionary (`ACAD_GEOGRAPHICDATA`),
/// laid out as AutoCAD writes it in an R2000 file (REQ-362 item 3): the reference point stored as
/// (latitude, longitude), north as an angle in radians from +Y in all three angle fields, and
/// coordinate type 0. The encoder writes the class-version-1 layout at R2000 by itself.
static bool WriteDwgGeoData(Dwg_Data* dwg, const DwgGeoData& g) {
  // A new document's *Model_Space has no extension dictionary; never replace one that exists.
  const Dwg_Object* msBefore = dwg_model_space_object(dwg);
  if (msBefore == nullptr || (msBefore->tio.object->xdicobjhandle != nullptr &&
                              msBefore->tio.object->xdicobjhandle->absolute_ref != 0))
    return false;
  // Returns the new class's number (500 and up), or -1.
  const int classNumber = dwg_add_class(dwg, "GEODATA", "AcDbGeoData", "ObjectDBX Classes", false);
  if (classNumber < 0)
    return false;
  const BITCODE_BL geoIndex = dwg->num_objects;
  // 0, or -1 when dwg->object[] moved (then re-resolve, as NEW_OBJECT does), or DWG_ERR_OUTOFMEM.
  const int added = dwg_add_object(dwg);
  if (added > 0)
    return false;
  if (added < 0)
    dwg_resolve_objectrefs_silent(dwg);
  Dwg_Object* obj = &dwg->object[geoIndex];
  obj->supertype = DWG_SUPERTYPE_OBJECT;
  obj->type = static_cast<BITCODE_BS>(classNumber);
  obj->fixedtype = DWG_TYPE_GEODATA;
  // Match LibreDWG's string ownership convention: DWG_OPTS_IN frees dxfname on dwg_free.
  obj->name = (dwg->opts & DWG_OPTS_IN) ? _strdup("GEODATA") : const_cast<char*>("GEODATA");
  obj->dxfname = (dwg->opts & DWG_OPTS_IN) ? _strdup("GEODATA") : const_cast<char*>("GEODATA");
  obj->tio.object = static_cast<Dwg_Object_Object*>(std::calloc(1, sizeof(Dwg_Object_Object)));
  if (obj->tio.object == nullptr)
    return false;
  obj->tio.object->objid = obj->index;
  obj->tio.object->dwg = dwg;
  auto* geo = static_cast<Dwg_Object_GEODATA*>(std::calloc(1, sizeof(Dwg_Object_GEODATA)));
  if (geo == nullptr)
    return false;
  obj->tio.object->tio.GEODATA = geo;
  geo->parent = obj->tio.object;
  dwg_set_next_objhandle(obj);
  const BITCODE_HV geoHandle = obj->handle.value;

  // The extension dictionary holding it: owned by *Model_Space, as AutoCAD does it.
  Dwg_Object_DICTIONARY* dict = dwg_add_DICTIONARY(dwg, nullptr, "ACAD_GEOGRAPHICDATA", geoHandle);
  int err = 0;
  Dwg_Object* dictObj = dict != nullptr ? dwg_obj_generic_to_object(dict, &err) : nullptr;
  Dwg_Object* ms = dwg_model_space_object(dwg);
  if (dictObj == nullptr || err != 0 || ms == nullptr)
    return false;
  const BITCODE_HV dictHandle = dictObj->handle.value;
  const BITCODE_HV msHandle = ms->handle.value;
  // Owner plus one reactor pointing at it — the links AutoCAD writes on both objects.
  auto ownBy = [dwg](Dwg_Object_Object* o, BITCODE_HV owner) {
    o->ownerhandle = dwg_add_handleref(dwg, 4, owner, nullptr);
    o->num_reactors = 1;
    o->reactors = static_cast<BITCODE_H*>(std::calloc(1, sizeof(BITCODE_H)));
    if (o->reactors != nullptr)
      o->reactors[0] = dwg_add_handleref(dwg, 4, owner, nullptr);
    else
      o->num_reactors = 0;
  };
  ownBy(dictObj->tio.object, msHandle);
  ms->tio.object->xdicobjhandle = dwg_add_handleref(dwg, 3, dictHandle, nullptr);

  obj = &dwg->object[geoIndex];  // dwg->object[] may have moved while the dictionary was added
  ownBy(obj->tio.object, dictHandle);
  obj->tio.object->xdicobjhandle = dwg_add_handleref(dwg, 3, 0, nullptr);

  geo = obj->tio.object->tio.GEODATA;
  const double northRad = std::atan2(g.northX, g.northY);  // from +Y towards +X
  geo->host_block = dwg_add_handleref(dwg, 4, msHandle, nullptr);
  const bool geodataV2 = dwg->header.version >= R_2010;
  geo->class_version = geodataV2 ? 2 : 1;
  if (geodataV2) {
    geo->coord_type = g.reference == DwgGeoData::Reference::Geographic
                          ? static_cast<BITCODE_BS>(3)
                          : g.reference == DwgGeoData::Reference::ProjectedGrid
                                ? static_cast<BITCODE_BS>(2)
                                : static_cast<BITCODE_BS>(1);
    geo->ref_pt = {g.refX, g.refY, 0.0};
  } else {
    geo->coord_type = 0;
    geo->ref_pt = {g.refY, g.refX, 0.0};  // (latitude, longitude), 2009 layout
  }
  geo->design_pt = {g.designX, g.designY, 0.0};
  geo->obs_pt = {0.0, 0.0, 0.0};
  geo->up_dir = {0.0, 0.0, 1.0};
  geo->north_dir = {g.northX, g.northY};
  geo->north_dir_angle_deg = northRad;
  geo->north_dir_angle_rad = northRad;
  geo->scale_vec = {1.0, 1.0, 1.0};
  geo->units_value_horiz = static_cast<BITCODE_BL>(g.horizontalUnits);
  geo->unit_scale_horiz = g.horizontalUnitScale;
  geo->units_value_vert = static_cast<BITCODE_BL>(g.horizontalUnits);
  geo->unit_scale_vert = g.horizontalUnitScale;
  geo->scale_est = static_cast<BITCODE_BL>(g.scaleEstimation);
  geo->user_scale_factor = g.userScaleFactor;
  geo->do_sea_level_corr = g.seaLevelCorrection ? 1 : 0;
  geo->sea_level_elev = g.seaLevelElevation;
  geo->coord_proj_radius = g.projectionRadius;
  geo->coord_system_def = dwg_add_u8_input(dwg, g.coordinateSystemDefinition.c_str());
  geo->geo_rss_tag = dwg_add_u8_input(dwg, "");
  geo->coord_system_datum = dwg_add_u8_input(dwg, "");
  geo->coord_system_wkt = dwg_add_u8_input(dwg, "");
  geo->observation_from_tag = dwg_add_u8_input(dwg, "");
  geo->observation_to_tag = dwg_add_u8_input(dwg, "");
  geo->observation_coverage_tag = dwg_add_u8_input(dwg, "");
  geo->has_civil_data = 1;
  return true;
}

void ImportAnnotationScales(AppCommandState& st, Dwg_Data* dwg) {
  st.drawing.annotationScales.clear();
  if (dwg == nullptr)
    return;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_SCALE || o->tio.object == nullptr || o->tio.object->tio.SCALE == nullptr)
      continue;
    const Dwg_Object_SCALE* sc = o->tio.object->tio.SCALE;
    if (sc->flag != 0)
      continue;  // skip temporary scales
    CadAnnotationScale entry;
    entry.name = LayoutNameFromT(dwg, sc->name);
    if (entry.name.rfind(kViewportZoomScaleDwgPrefix, 0) == 0)
      continue;
    entry.paperUnits = sc->paper_units;
    entry.drawingUnits = sc->drawing_units;
    if (entry.name.empty() || entry.paperUnits <= 0.0 || entry.drawingUnits <= 0.0)
      continue;
    st.drawing.annotationScales.push_back(std::move(entry));
  }
}

void ImportViewportZoomScales(AppCommandState& st, Dwg_Data* dwg) {
  st.drawing.viewportZoomScales.clear();
  st.currentViewportZoomScaleIndex = -1;
  if (dwg == nullptr)
    return;
  const std::size_t prefixLen = std::strlen(kViewportZoomScaleDwgPrefix);
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_SCALE || o->tio.object == nullptr || o->tio.object->tio.SCALE == nullptr)
      continue;
    const Dwg_Object_SCALE* sc = o->tio.object->tio.SCALE;
    if (sc->flag != 0)
      continue;
    CadAnnotationScale entry;
    entry.name = LayoutNameFromT(dwg, sc->name);
    if (entry.name.rfind(kViewportZoomScaleDwgPrefix, 0) != 0)
      continue;
    entry.name = entry.name.substr(prefixLen);
    entry.paperUnits = sc->paper_units;
    entry.drawingUnits = sc->drawing_units;
    if (entry.name.empty() || entry.paperUnits <= 0.0 || entry.drawingUnits <= 0.0)
      continue;
    st.drawing.viewportZoomScales.push_back(std::move(entry));
  }
}

bool ImportLibreCadFile(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log, bool asDxf,
                        ImportedDimensions* dimensionsByHandle) {
  const std::lock_guard<std::mutex> lock(LibreDwgFileMutex());
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0') {
    log.push_back(asDxf ? "DXF import — no path." : "DWG import — no path.");
    return false;
  }
  if (!asDxf) {
    const std::string ver = DwgVersionName(pathUtf8);
    if (ver.empty()) {
      log.push_back("DWG import — file is not a DWG (no AC#### format tag).");
      return false;
    }
    log.push_back("DWG import — LibreDWG (" + ver + ").");
  } else {
    log.push_back("DXF import — LibreDWG.");
  }

  Dwg_Data dwg;
  if (!LoadDwgData(pathUtf8, asDxf, &dwg, log))
    return false;
  dwg_resolve_objectrefs_silent(&dwg);
  LegacyLeaderScaleContext legacyLeaderScale = ReadLegacyLeaderScaleContext(&dwg);
  legacyLeaderScale.goSurveyWritten = !asDxf && DwgFileHasGoSurveyPayload(pathUtf8);
  SavedModelViewport savedModelViewport;
  const bool hasSavedModelViewport = !asDxf && ReadSavedModelViewport(&dwg, &savedModelViewport);
  DwgMaterialImportBegin();
  DwgAnnotContextImportBegin();
  DwgLightImportBegin();

  const double oldOx = st.drawing.worldDocumentOriginX;
  const double oldOy = st.drawing.worldDocumentOriginY;
  ResetCadToolStateToIdle(st);
  ClearCadGeometry(st);
  st.selectedSurveyPointIndices.clear();
  const bool hadPts = !st.drawing.surveyPoints.empty();
  if (hadPts) {
    if (oldOx != 0.0 || oldOy != 0.0)
      CadCoord::ShiftAllStorageBy(st, oldOx, oldOy);
    for (SurveyPoint& p : st.drawing.surveyPoints)
      p.labelMtextAnnId = 0;
  }

  const int fileInsUnits = static_cast<int>(dwg.header_vars.INSUNITS);
  if (CadDrawingInsUnitsOffered(fileInsUnits))
    st.drawing.drawingInsUnits = fileInsUnits;
  else if (fileInsUnits == kInsUnitsUsSurveyFeet)  // GoSurvey works in feet; the save writes 21 back
    st.drawing.drawingInsUnits = kInsUnitsFeet;
  // Issue #1788: keep the header values GoSurvey does not edit, so a DWG save can write them back,
  // and count the Civil 3D content a save cannot keep, so the save can say so.
  DrawingContent::SourceDrawing& source = st.drawing.sourceDrawing;
  source = {};
  source.present = true;
  source.insUnits = fileInsUnits;
  source.importedInsUnits = st.drawing.drawingInsUnits;
  source.measurement = static_cast<int>(dwg.header_vars.MEASUREMENT);
  source.linearUnits = dwg.header_vars.LUNITS;
  source.linearPrecision = dwg.header_vars.LUPREC;
  source.limitsMin = {dwg.header_vars.LIMMIN.x, dwg.header_vars.LIMMIN.y};
  source.limitsMax = {dwg.header_vars.LIMMAX.x, dwg.header_vars.LIMMAX.y};
  std::map<std::string, int> skippedClasses;
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object& object = dwg.object[i];
    if (dwg.header.version >= R_2010b && object.fixedtype == DWG_TYPE_TABLE) {
      ++skippedClasses["ACAD_TABLE"];
      if (object.tio.entity != nullptr && object.tio.entity->tio.TABLE != nullptr &&
          DwgTableHasUnmodeledContents(*object.tio.entity->tio.TABLE))
        ++skippedClasses["ACAD_TABLE cell formatting or rich content"];
    }
    if (object.type < 500 || object.type - 500 >= dwg.num_classes)
      continue;
    const char* name = dwg.dwg_class[object.type - 500].dxfname;
    if (name != nullptr && (std::strncmp(name, "AECC_", 5) == 0 || std::strncmp(name, "AEC_", 4) == 0 ||
                            std::strncmp(name, "AECS_", 5) == 0))
      ++skippedClasses[name];
  }
  // REQ-456 / issue #1010: point display travels with the drawing (PDMODE, PDSIZE).
  st.drawing.pdMode = static_cast<int>(dwg.header_vars.PDMODE);
  st.drawing.pdSize = dwg.header_vars.PDSIZE;
  // Civil's drawing scale governs paper-sized markers and label/style measurements. Read it
  // before converting native text/style sizes; the application default is not the source scale.
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const auto& object = dwg.object[i];
    if (object.type < 500 || object.type - 500 >= dwg.num_classes ||
        std::strcmp(dwg.dwg_class[object.type - 500].dxfname, "AEC_VARS_DWG_SETUP") != 0) continue;
    if (const auto scale = libredwgcivil::DecodeDrawingScale(object.unknown_bits, object.num_unknown_bits)) {
      st.drawing.modelUnitsPerPlottedInch = static_cast<float>(*scale);
      log.push_back("Civil drawing scale decoded: " + std::to_string(*scale) + " model units per plotted inch.");
      break;
    }
  }

  const double minX = dwg.header_vars.EXTMIN.x;
  const double minY = dwg.header_vars.EXTMIN.y;
  const double maxX = dwg.header_vars.EXTMAX.x;
  const double maxY = dwg.header_vars.EXTMAX.y;
  const double span = std::max(std::fabs(maxX - minX), std::fabs(maxY - minY));
  const double mag = std::max({std::fabs(minX), std::fabs(maxX), std::fabs(minY), std::fabs(maxY)});
  if (span < 1e6 && mag >= CadCoord::kLargeCoordinateRebaseThreshold)
    CadCoord::ApplyDocumentOriginRebase(st, 0.5 * (minX + maxX), 0.5 * (minY + maxY), &log);

  ImportLayers(st, &dwg, log);
  st.drawing.linetypes = DwgReadLinetypes(&dwg, [&](char* t) { return FromT(&dwg, reinterpret_cast<BITCODE_T>(t)); });
  ImportStyles(st, &dwg);
  std::unordered_map<std::string, int> skipHist;
  int degenerateExtrusions = 0;
  const auto civilPointStyles = ImportCivilPointStyles(st, &dwg, log, &skipHist, &degenerateExtrusions,
                                                       legacyLeaderScale);
  const auto civilLabelStyles = ImportCivilPointLabelStyles(st, &dwg, log, &skipHist);
  std::unordered_set<int> explicitCivilPointStyles;
  std::unordered_set<int> explicitCivilLabelStyles;
  const std::size_t civilPointsStart = st.drawing.surveyPoints.size();
  ImportCivilSurfaceStyles(st, &dwg, log);
  // The Civil point node owns coordinates even when a point's display style hides its proxy.
  // Decode it once, then let the COGO entities supply their layer references during traversal.
  for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
    const Dwg_Object& object = dwg.object[i];
    if (object.type < 500 || object.type - 500 >= dwg.num_classes) continue;
    const char* name = dwg.dwg_class[object.type - 500].dxfname;
    if (name == nullptr || std::strcmp(name, "AECC_POINT_NODE") != 0) continue;
    const auto locations = libredwgcivil::DecodePointNodeLocations(
        object.unknown_bits, static_cast<std::size_t>(object.num_unknown_bits));
    if (!locations.has_value()) continue;
    std::unordered_map<int, std::string> assignedStyles;
    std::unordered_map<int, std::string> assignedLabelStyles;
    const std::size_t prefix = object.common_size + object.bitsize_pos;
    if (object.tio.object != nullptr && object.bitsize >= prefix) {
      const std::size_t commonHandles = 1 + object.tio.object->num_reactors +
                                       (object.tio.object->is_xdic_missing ? 0 : 1);
      if (const auto references = libredwgcivil::DecodePointNodeMarkerStyles(object.unknown_bits,
              object.num_unknown_bits, object.bitsize - prefix, commonHandles, object.handle.value)) {
        for (const auto& reference : *references) {
          const auto style = civilPointStyles.find(reference.second);
          if (style != civilPointStyles.end()) {
            assignedStyles.emplace(reference.first, style->second);
            explicitCivilPointStyles.insert(reference.first);
          }
          else NoteSkip(&skipHist, "AECC_COGO_POINT(marker style reference not decoded)");
        }
      }
      if (const auto labelRefs = libredwgcivil::DecodePointNodeLabelStyles(object.unknown_bits,
              object.num_unknown_bits, object.bitsize - prefix, commonHandles, object.handle.value)) {
        for (const auto& reference : *labelRefs) {
          std::string labelName;
          if (const auto it = civilLabelStyles.find(reference.second); it != civilLabelStyles.end())
            labelName = it->second;
          else
            labelName = CivilLabelCollectorStyleName(&dwg, reference.second);
          if (!labelName.empty()) {
            assignedLabelStyles.emplace(reference.first, std::move(labelName));
            explicitCivilLabelStyles.insert(reference.first);
          }
        }
      }
    }
    // Raw descriptions (Table 6) and optional DescriptionFormat (Table 3) for FullDescription.
    std::unordered_map<int, std::pair<std::string, std::string>> descriptions;
    if (object.has_strings) {
      const std::size_t trailer = object.stringstream_size >= 32768 ? 33 : 17;
      if (object.bitsize >= prefix + trailer + object.stringstream_size) {
        const std::size_t strings = object.bitsize - prefix - trailer - object.stringstream_size;
        if (const auto decoded = libredwgcivil::DecodePointNodeDescriptions(
                object.unknown_bits, object.num_unknown_bits, strings, object.stringstream_size)) {
          for (const auto& description : *decoded) {
            if (description.literal || !description.text.empty() || !description.descriptionFormat.empty()) {
              std::string raw = libredwgcad_detail::DecodeDwgString(description.text.c_str(), true);
              std::string fmt = libredwgcad_detail::DecodeDwgString(description.descriptionFormat.c_str(), true);
              descriptions.emplace(description.number, std::make_pair(std::move(raw), std::move(fmt)));
            } else {
              NoteSkip(&skipHist, "AECC_COGO_POINT(built-in description token has no stored text)");
            }
          }
        } else {
          NoteSkip(&skipHist, "AECC_COGO_POINT(descriptions not decoded)");
        }
      }
    }
    for (const auto& location : *locations) {
      SurveyPoint point{};
      point.id = location.number;
      if (const auto text = descriptions.find(point.id); text != descriptions.end()) {
        point.rawDescription = text->second.first;
        point.description = text->second.second.empty()
            ? text->second.first
            : libredwgcivil::ExpandCivilDescriptionFormat(text->second.second, text->second.first);
      }
      point.easting = location.location.x - st.drawing.worldDocumentOriginX;
      point.northing = location.location.y - st.drawing.worldDocumentOriginY;
      point.elevation = location.location.z;
      point.labelStyle = SurveyPointLabelStyle::None;
      point.labelStyleName = "<none>";
      point.labelSuppressed = !location.labelVisible;
      if (const auto assigned = assignedStyles.find(point.id); assigned != assignedStyles.end())
        point.styleName = assigned->second;
      if (const auto assignedLabel = assignedLabelStyles.find(point.id); assignedLabel != assignedLabelStyles.end())
        point.labelStyleName = assignedLabel->second;
      st.drawing.surveyPoints.push_back(std::move(point));
    }
    log.push_back("Civil point-node coordinates decoded: " + std::to_string(locations->size()));
    if (!descriptions.empty())
      log.push_back("Civil point descriptions decoded: " + std::to_string(descriptions.size()));
  }
  ImportCivilPointGroups(st, &dwg, log, civilPointStyles, explicitCivilPointStyles, explicitCivilLabelStyles);
  for (std::size_t idx = civilPointsStart; idx < st.drawing.surveyPoints.size(); ++idx) {
    SurveyPoint& point = st.drawing.surveyPoints[idx];
    point.labelStyle = ResolveSurveyPointLabelStyle(point, st.drawing.surveyPointStyles,
                                                    st.drawing.surveyPointLabelStyles);
  }
  ImportCivilPointTableStyles(st, &dwg, log);
  if (!asDxf) {  // REQ-362: an AutoCAD / Civil 3D drawing's geolocation (read only, D-2026-09-29-g)
    DwgGeoData geo;
    if (ReadDwgGeoData(&dwg, &geo))
      ApplyDwgGeoData(st, geo, log);
  }

  const Xf2 id{};
  std::unordered_set<BITCODE_RLL> importedModelHandles;
  const auto importModelEntity = [&](Dwg_Object* entity) {
    if (!importedModelHandles.insert(entity->handle.value).second) return;
    const size_t index = st.drawing.cadAnnotations.size();
    ImportObject(st, &dwg, entity, id, 0, &skipHist, &degenerateExtrusions, nullptr, legacyLeaderScale);
    NoteImportedDimension(*entity, -1, st.drawing.cadAnnotations, index, dimensionsByHandle);
  };
  std::vector<TaggedAlignment> taggedAlignments;  // REQ-496.2: GoSurvey alignment entities, rebuilt below
  const std::unordered_set<BITCODE_RLL> civilAlignments = ImportCivilAlignments(st, &dwg, log);  // REQ-496.3
  Dwg_Object* mspace = dwg_model_space_object(&dwg);
  if (mspace != nullptr) {
    for (Dwg_Object* e = get_first_owned_entity(mspace); e != nullptr; e = get_next_owned_entity(mspace, e)) {
      if (IsPaperLayoutEntity(&dwg, e) || civilAlignments.count(e->handle.value) != 0 ||
          CollectTaggedAlignmentEntity(st, &dwg, e, &taggedAlignments))
        continue;
      importModelEntity(e);
    }
    ImportPlantParts(st, &dwg, mspace, &skipHist);
  }
  ImportCivilContourLabels(st, &dwg, &skipHist);
  const bool emptyGeom = st.drawing.userLinesFlat.empty() && st.drawing.userCirclesCxCyZR.empty() && st.drawing.userArcs.empty() &&
                         st.drawing.userPolylineVerts.empty() && st.drawing.cadAnnotations.empty() && st.drawing.userEllipses.empty() &&
                         st.drawing.cadMultileaders.empty() && st.drawing.cadBlockRefs.empty() && st.drawing.cadSolids.empty() &&
                         st.drawing.cadSplines.empty() && st.drawing.cadPoints.empty() &&
                         st.drawing.cadSurfaces.empty() && taggedAlignments.empty() && civilAlignments.empty();
  // DXF decode often leaves BLOCK_HEADER.first_entity unset or pointing at BLOCK/ENDBLK only.
  if (emptyGeom) {
    for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
      Dwg_Object* o = &dwg.object[i];
      if (o->supertype != DWG_SUPERTYPE_ENTITY || o->tio.entity == nullptr)
        continue;
      if (o->tio.entity->entmode == 1 || IsPaperLayoutEntity(&dwg, o))
        continue;
      const Dwg_Object_Type ty = o->fixedtype;
      if (ty == DWG_TYPE_VERTEX_2D || ty == DWG_TYPE_VERTEX_3D || ty == DWG_TYPE_VERTEX_MESH ||
          ty == DWG_TYPE_VERTEX_PFACE || ty == DWG_TYPE_VERTEX_PFACE_FACE || ty == DWG_TYPE_SEQEND ||
          ty == DWG_TYPE_ENDBLK || ty == DWG_TYPE_BLOCK)
        continue;
      if (ty == DWG_TYPE_POLYLINE_PFACE || ty == DWG_TYPE_POLYLINE_MESH || ty == DWG_TYPE__3DFACE)
        continue;
      if (!civilAlignments.count(o->handle.value)) importModelEntity(o);
    }
  }
  if (st.drawing.cadMeshes.empty()) {
    for (BITCODE_BL i = 0; i < dwg.num_objects; ++i) {
      Dwg_Object* o = &dwg.object[i];
      if (o->supertype != DWG_SUPERTYPE_ENTITY || o->tio.entity == nullptr)
        continue;
      if (o->tio.entity->entmode == 1)
        continue;
      const Dwg_Object_Type ty = o->fixedtype;
      if (ty != DWG_TYPE_POLYLINE_PFACE && ty != DWG_TYPE_POLYLINE_MESH && ty != DWG_TYPE__3DFACE)
        continue;
      ImportObject(st, &dwg, o, id, 0, &skipHist, &degenerateExtrusions, nullptr, legacyLeaderScale);
    }
  }
  ImportTaggedAlignments(st, &dwg, taggedAlignments, &skipHist, log, legacyLeaderScale);

  ImportPaperLayoutsFromDwg(st, &dwg, &skipHist, &degenerateExtrusions, legacyLeaderScale, dimensionsByHandle);
  if (const auto tables = skippedClasses.find("ACAD_TABLE"); tables != skippedClasses.end()) {
    auto countNative = [](const std::vector<CadTable>& tableList) {
      return static_cast<int>(std::count_if(tableList.begin(), tableList.end(),
                                            [](const CadTable& table) { return table.nativeDwgTable; }));
    };
    int nativeTables = countNative(st.drawing.cadTables);
    for (const auto& layout : st.drawing.paperLayouts)
      nativeTables += countNative(layout.paperTables);
    tables->second -= nativeTables;
    if (tables->second <= 0)
      skippedClasses.erase(tables);
  }
  source.skippedClasses.assign(skippedClasses.begin(), skippedClasses.end());
  if (dwg.header.version >= R_2007)
    st.drawing.display.viewportVisualStyle = DwgImportModelVisualStyle(&dwg);
  ImportAnnotationScales(st, &dwg);
  // AutoCAD persists its active annotation context in AcDbVariableDictionary.CANNOSCALE.
  // Keep it as the authority when present; GoSurvey EED is only the compatibility fallback.
  bool hasNativeCannoscale = false;
  if (!st.drawing.annotationScales.empty()) {
    const char* nativeScale = dwg_variable_dict(&dwg, "CANNOSCALE");
    const std::string savedScale = nativeScale != nullptr
                                       ? FromT(&dwg, reinterpret_cast<BITCODE_T>(const_cast<char*>(nativeScale)))
                                       : std::string{};
    if (!savedScale.empty()) {
      for (int i = 0; i < static_cast<int>(st.drawing.annotationScales.size()); ++i) {
        if (st.drawing.annotationScales[static_cast<size_t>(i)].name == savedScale) {
          st.currentAnnotationScaleIndex = i;
          hasNativeCannoscale = true;
          break;
        }
      }
    }
  }

  ImportViewportZoomScales(st, &dwg);
  const Dwg_Object* msForCannoscale = dwg_model_space_object(&dwg);
  if (!hasNativeCannoscale &&
      (msForCannoscale == nullptr || msForCannoscale->tio.object == nullptr ||
       !ApplyGosurveyCannoscaleFromEed(reinterpret_cast<Dwg_Object_Entity*>(msForCannoscale->tio.object), st)))
    SyncCurrentAnnotationScaleIndex(st);

  if (!asDxf) {
    DwgLightImportCapture(&dwg, st);
    DwgAnnotContextImportScan(&dwg);
  }

  dwg_free(&dwg);

  CadCoord::MaybeRebaseLargeCoordinates(st, &log);
  const int fbW = std::max(st.viewportLastFbW, 1);
  const int fbH = std::max(st.viewportLastFbH, 1);
  const float aspect = static_cast<float>(fbW) / static_cast<float>(fbH);
  const bool restoredSavedModelViewport = hasSavedModelViewport &&
                                          ApplySavedModelViewport(st, savedModelViewport);
  if (!restoredSavedModelViewport && !CadCoord::FitViewportToDrawing(st, aspect, fbW, fbH))
    st.pendingZoomExtents = true;
  else if (restoredSavedModelViewport)
    st.pendingZoomExtents = false;
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i)
    EnsureSurveyPointLabelMtext(st, i, nullptr);

  const size_t nLines = st.drawing.lineCount();
  const size_t nCirc = st.drawing.circleCount();
  const size_t nPoly = st.drawing.userPolylineOffsets.empty() ? 0 : st.drawing.userPolylineOffsets.size() - 1;
  log.push_back((asDxf ? std::string("DXF") : std::string("DWG")) + " import — " + std::to_string(nLines) +
                " line(s), " + std::to_string(nCirc) + " circle(s), " + std::to_string(nPoly) + " polyline(s), " +
                std::to_string(st.drawing.userArcs.size()) + " arc(s).");
  if (degenerateExtrusions > 0) {
    log.push_back((asDxf ? std::string("DXF") : std::string("DWG")) +
                  " import — refused " + std::to_string(degenerateExtrusions) +
                  " ARC/CIRCLE record(s) whose extrusion is a zero-length vector.");
  }
  // REQ-366, issue #607: dimensions are now counted, not silently omitted, on import too.
  size_t nDimsImported = 0;
  for (const CadAnnotation& a : st.drawing.cadAnnotations)
    if (CadAnnotationIsDimension(a))
      ++nDimsImported;
  if (nDimsImported > 0)
    log.push_back((asDxf ? std::string("DXF") : std::string("DWG")) + " import — " +
                  std::to_string(nDimsImported) + " dimension(s) (REQ-366).");
  if (!st.drawing.cadFilledRegions.empty())
    log.push_back((asDxf ? std::string("DXF") : std::string("DWG")) + " import — " +
                  std::to_string(st.drawing.cadFilledRegions.size()) + " HATCH fill(s) (REQ-170, issue #608).");
  if (!st.drawing.paperLayouts.empty()) {
    size_t nVp = 0;
    for (const PaperLayout& pl : st.drawing.paperLayouts)
      nVp += pl.viewports.size();
    log.push_back((asDxf ? std::string("DXF") : std::string("DWG")) + " import — " +
                  std::to_string(st.drawing.paperLayouts.size()) + " paper layout(s), " +
                  std::to_string(nVp) + " viewport(s) (REQ-170, issue #610).");
  }
  int printed = 0;
  for (const auto& kv : skipHist) {
    const bool surfaceFailure = kv.first.rfind("AECC_TIN_SURFACE(unreadable;", 0) == 0;
    if (!surfaceFailure && printed >= 8)
      continue;
    log.push_back("  skipped \"" + kv.first + "\" × " + std::to_string(kv.second));
    if (!surfaceFailure) ++printed;
  }
  DwgMaterialImportAppendLog(log);
  DwgLightImportAppendLog(log);
  DwgAnnotContextImportAppendLog(log);
  CadTableSyncSurveyPointTables(st.drawing.cadTables, st.drawing.tableStyles, st.drawing.modelUnitsPerPlottedInch);
  BumpCadGpuCache(st);
  return true;
}

std::vector<DwgExportLoss> ComputeDwgSourceExportLosses(const AppCommandState& st, DwgSaveVersion version) {
  std::vector<DwgExportLoss> losses;
  for (const auto& [className, count] : st.drawing.sourceDrawing.skippedClasses)
    losses.push_back({className, count});
  const auto countFlattened = [version](const std::vector<CadTable>& tables) {
    return static_cast<int>(std::count_if(tables.begin(), tables.end(), [version](const CadTable& table) {
      return table.nativeDwgTable &&
             (version != DwgSaveVersion::R2018 || !dwg_table_export::CanWriteNativeTable(table));
    }));
  };
  int flattened = countFlattened(st.drawing.cadTables);
  for (const auto& layout : st.drawing.paperLayouts)
    flattened += countFlattened(layout.paperTables);
  if (flattened > 0)
    losses.push_back({"ACAD_TABLE (saved as grid and text)", flattened});
  return losses;
}

std::vector<DwgExportLoss> ComputeDwgExportLosses(const AppCommandState& st) {
  return ComputeDwgExportLosses(st, st.dwgExportVersion);
}

std::vector<DwgExportLoss> ComputeDwgExportLosses(const AppCommandState& st, DwgSaveVersion version) {
  return ComputeDwgExportLossesImpl(st, version);
}

static bool DrawingNeedsNativeCivil3dExport(const AppCommandState& st, bool includeSurveyPoints) {
  if (includeSurveyPoints && !st.drawing.surveyPoints.empty()) return true;
  for (const CadSurface& s : st.drawing.cadSurfaces) {
    if (s.tin != nullptr && s.tin->vertexCount() >= 3 && s.tin->indices.size() >= 3) return true;
  }
  for (const alignment::Alignment& al : st.drawing.alignments) {
    if (!al.Entities().empty()) return true;
  }
  for (std::size_t i = 0; i + 1 < st.drawing.featureLineOffsets.size(); ++i) {
    const int a = st.drawing.featureLineOffsets[i];
    const int b = st.drawing.featureLineOffsets[i + 1];
    if (a >= 0 && b - a >= 2 && static_cast<std::size_t>(b) <= st.drawing.featureLineVerts.size() / 3)
      return true;
  }
  return false;
}

bool ExportLibreCadFile(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                        bool asDxf) {
  const std::lock_guard<std::mutex> lock(LibreDwgFileMutex());
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0') {
    log.push_back(asDxf ? "DXF export — no path." : "DWG export — no path.");
    return false;
  }

  // DXF carries the drawing's native annotation scale list only in the R2018 format selected for
  // issue #1013. This is independent of the user's DWG save-version preference.
  const DwgSaveVersion outputVersion = asDxf ? DwgSaveVersion::R2018 : st.dwgExportVersion;
  const Dwg_Version_Type libVer = LibreDwgVersionFromExport(outputVersion);
  // Issue #1788: start from the template that matches the drawing (LibreDWG's metric one set
  // MEASUREMENT to metric and the limits to A3 on every feet drawing).
  const DrawingContent::SourceDrawing& source = st.drawing.sourceDrawing;
  const bool imperial = source.present ? source.measurement == 0
                                       : (st.drawing.drawingInsUnits == 1 || st.drawing.drawingInsUnits == 2);
  const bool useCivilSeed = !asDxf && outputVersion == DwgSaveVersion::R2018 &&
                            DrawingNeedsNativeCivil3dExport(st, !ProjectOwnsActiveTabPoints(st));
  Dwg_Data* dwg = useCivilSeed ? libredwgcivil::LoadNativeCivil3dSeedDwg() : nullptr;
  if (dwg == nullptr)
    dwg = dwg_new_Document(libVer, imperial ? 1 : 0, /*loglevel=*/0);
  if (dwg == nullptr) {
    log.push_back("CAD export — LibreDWG could not create a drawing.");
    return false;
  }
  Dwg_Object_BLOCK_HEADER* hdr = ModelHeader(dwg);
  if (hdr == nullptr) {
    dwg_free(dwg);
    std::free(dwg);
    log.push_back("CAD export — missing model space.");
    return false;
  }
  // Drawing unit (REQ-022) and, with "Set drawing variables to match" (REQ-357), LUNITS / AUNITS.
  // An opened drawing keeps its own INSUNITS (such as US survey feet) unless the unit was changed.
  const bool keepSourceUnits = source.present && st.drawing.drawingInsUnits == source.importedInsUnits;
  dwg->header_vars.INSUNITS =
      static_cast<BITCODE_BS>(keepSourceUnits ? source.insUnits : st.drawing.drawingInsUnits);
  if (source.present) {
    dwg->header_vars.MEASUREMENT = static_cast<BITCODE_BS>(source.measurement);
    dwg->header_vars.LUNITS = static_cast<BITCODE_BS>(source.linearUnits);
    dwg->header_vars.LUPREC = static_cast<BITCODE_BS>(source.linearPrecision);
    dwg->header_vars.LIMMIN = {source.limitsMin[0], source.limitsMin[1]};
    dwg->header_vars.LIMMAX = {source.limitsMax[0], source.limitsMax[1]};
  } else if (useCivilSeed && !imperial && st.drawing.drawingInsUnits != 0) {
    dwg->header_vars.MEASUREMENT = 1;
  }
  dwg->header_vars.PDMODE = static_cast<BITCODE_BS>(st.drawing.pdMode);  // REQ-456 / issue #1010
  dwg->header_vars.PDSIZE = st.drawing.pdSize;
  if (st.drawing.drawingSettings.setDrawingVariables) {
    if (!source.present)
      dwg->header_vars.LUNITS = 2;
    dwg->header_vars.AUNITS = static_cast<BITCODE_BS>(DrawingAunitsCode(st.drawing.drawingSettings.angularUnits));
  }
  FillFromState(st, dwg, hdr, log, outputVersion, asDxf);
  dwg_resolve_objectrefs_silent(dwg);
  // LibreDWG creates 3D polyline vertices on layer 0 before the writer sets the parent's layer.
  // AutoCAD AUDIT requires the vertices to use the same layer as the owning polyline.
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    auto& obj = dwg->object[i];
    if (obj.fixedtype != DWG_TYPE_VERTEX_3D || obj.tio.entity == nullptr ||
        obj.tio.entity->ownerhandle == nullptr)
      continue;
    auto* vertex = obj.tio.entity;
    const auto* owner = dwg_resolve_handle_silent(dwg, vertex->ownerhandle->absolute_ref);
    if (owner != nullptr && owner->fixedtype == DWG_TYPE_POLYLINE_3D && owner->tio.entity != nullptr)
      vertex->layer = owner->tio.entity->layer;
  }
  // Issue #1788: the current layer (CLAYER) travels with the drawing; LibreDWG's template leaves it at 0.
  if (BITCODE_H layer = dwg_find_tablehandle(dwg, st.drawing.currentLayer.c_str(), "LAYER");
      layer != nullptr && layer->absolute_ref != 0)
    dwg->header_vars.CLAYER = dwg_add_handleref(dwg, 5, layer->absolute_ref, nullptr);
  if (!asDxf) {  // REQ-362 item 2: the map pin other programs read (DWG only)
    DwgGeoData geo;
    std::string why;
    if (!BuildDwgGeoData(st, &geo, &why))
      log.push_back("DWG export — no GEODATA written: " + why + ".");
    else if (!WriteDwgGeoData(dwg, geo))
      log.push_back("DWG export — LibreDWG could not add the GEODATA; the location is kept in GoSurvey's data only.");
    else {
      char buf[160];
      std::snprintf(buf, sizeof(buf), "DWG export — GEODATA written: zone %s, marker at %.3f, %.3f.",
                    geo.coordinateSystemDefinition.c_str(), geo.designX, geo.designY);
      log.push_back(buf);
    }
  }
  // DWG R2004 and later store the block's owned-entity array. Only older DWGs encode
  // prev/next entity links, which need rebuilding for AutoCAD (issue #590).
  if (asDxf || libVer <= R_2000)
    LibreDwgLinkBlockEntities(dwg);
  if (!asDxf && !WriteNativeCannoscale(st, dwg) && !st.drawing.annotationScales.empty())
    log.push_back("DWG export — AutoCAD's CANNOSCALE could not be written; GoSurvey scale metadata was retained.");
  WriteGosurveyCannoscaleOnModelSpace(st, dwg);
  bool ok = false;
  if (asDxf) {
    const std::string currentTab =
        st.activeSpaceIndex >= 0 && static_cast<size_t>(st.activeSpaceIndex) < st.drawing.paperLayouts.size()
            ? st.drawing.paperLayouts[static_cast<size_t>(st.activeSpaceIndex)].name
            : std::string("Model");
    ok = WriteDxfFile(pathUtf8, dwg, currentTab, log);
    if (ok) {
      size_t nPaperTables = 0;
      size_t nPaperMultileaders = 0;
      for (const PaperLayout& layout : st.drawing.paperLayouts)
        {
          nPaperTables += layout.paperTables.size();
          nPaperMultileaders += layout.paperMultileaders.size();
        }
      if (nPaperMultileaders > 0)
        log.push_back("DXF export — " + std::to_string(nPaperMultileaders) +
                      " paper-space multileader(s) written as LEADER plus MTEXT.");
      if (nPaperTables > 0)
        log.push_back("DXF export — " + std::to_string(nPaperTables) +
                      " paper-space table(s) written as grid lines plus cell text (REQ-113). Table identity is not retained.");
      log.push_back("DXF export complete: R2018 (LibreDWG ASCII; independent of the DWG save-version preference).");
    }
  } else {
    // The LibreDWG template's model view points at unrelated coordinates. Preserve GoSurvey's
    // unrotated model view so AutoCAD opens at the drawing's working area.
    if (st.activeSpaceIndex == kModelSpaceIndex && CadViewIsPlan(st) &&
        st.viewportRollDeg == 0.f && st.viewportProjection == Camera::Projection::Orthographic &&
        std::isfinite(st.viewportZoom) && st.viewportZoom > 0.f) {
      const auto camera = CadViewCamera(st);
      const double x = camera.targetX + st.drawing.worldDocumentOriginX;
      const double y = camera.targetY + st.drawing.worldDocumentOriginY;
      auto* viewport = FindActiveModelViewport(dwg);
      if (viewport != nullptr && viewport->VIEWSIZE > 0.0 &&
          std::isfinite(x) && std::isfinite(y)) {
        const double height = 2.0 * camera.orthoHalfH;
        viewport->view_width *= height / viewport->VIEWSIZE;
        viewport->VIEWSIZE = height;
        viewport->VIEWCTR = {x, y};
        viewport->VIEWMODE &= ~1u;  // Orthographic projection.
      }
    }
    ok = WriteDwgFile(pathUtf8, dwg, log);
    if (ok) {
      log.push_back(std::string("DWG export complete: ") + DwgSaveVersionDisplayName(outputVersion) +
                    " (" + DwgSaveVersionAcTag(outputVersion) + ") via LibreDWG.");
      // Issue #1788: a save names what it dropped, not only the Export DWG warning.
      for (const DwgExportLoss& loss : ComputeDwgExportLossesImpl(st, outputVersion))
        log.push_back("DWG export — dropped or changed: " + std::to_string(loss.count) + " " + loss.label + ".");
    }
  }
  dwg_free(dwg);
  std::free(dwg);
  return ok;
}
