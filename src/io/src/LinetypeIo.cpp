#include "LinetypeIo.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdlib>

#include <dwg.h>

namespace {
constexpr int kMaxElements = 12;  // the DWG and DXF limit
}

std::vector<CadLinetypeDef> DwgReadLinetypes(_dwg_struct* dwg, const std::function<std::string(char*)>& text) {
  std::vector<CadLinetypeDef> out;
  if (dwg == nullptr)
    return out;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_LTYPE || o->tio.object == nullptr || o->tio.object->tio.LTYPE == nullptr)
      continue;
    const Dwg_Object_LTYPE* lt = o->tio.object->tio.LTYPE;
    if (lt->dashes == nullptr || lt->numdashes == 0 || lt->numdashes > kMaxElements)
      continue;
    CadLinetypeDef def;
    def.name = text(reinterpret_cast<char*>(lt->name));
    def.description = text(reinterpret_cast<char*>(lt->description));
    bool finite = !def.name.empty();
    for (int d = 0; d < lt->numdashes; ++d) {
      const Dwg_LTYPE_dash& dash = lt->dashes[d];
      finite = finite && std::isfinite(dash.length);
      def.elements.push_back(dash.length);
      const bool isText = (dash.shape_flag & 2) != 0, isShape = (dash.shape_flag & 4) != 0;
      if (!isText && !isShape)
        continue;
      CadLinetypeEmbed e;
      e.afterElement = d;
      e.text = isText && dash.text != nullptr ? text(reinterpret_cast<char*>(dash.text)) : std::string();
      e.shape = isShape ? dash.complex_shapecode : 0;
      e.scale = std::isfinite(dash.scale) ? dash.scale : 0.1;
      e.rotationRad = std::isfinite(dash.rotation) ? dash.rotation : 0.0;
      e.absoluteRotation = (dash.shape_flag & 1) != 0;
      e.offsetX = std::isfinite(dash.x_offset) ? dash.x_offset : 0.0;
      e.offsetY = std::isfinite(dash.y_offset) ? dash.y_offset : 0.0;
      if (!e.text.empty() || e.shape != 0)
        def.embeds.push_back(std::move(e));
    }
    if (finite)
      out.push_back(std::move(def));
  }
  return out;
}

void DwgWriteLinetypePattern(void* ltype, const CadLinetypeDef& def) {
  auto* lt = static_cast<Dwg_Object_LTYPE*>(ltype);
  const std::size_t n = def.elements.size();
  if (lt == nullptr || n == 0 || n > static_cast<std::size_t>(kMaxElements))
    return;
  auto* dashes = static_cast<Dwg_LTYPE_dash*>(std::calloc(n, sizeof(Dwg_LTYPE_dash)));  // LibreDWG frees it
  if (dashes == nullptr)
    return;
  double length = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    dashes[i].parent = lt;
    dashes[i].length = def.elements[i];
    dashes[i].scale = 1.0;
    length += std::fabs(def.elements[i]);
  }
  std::free(lt->dashes);
  lt->dashes = dashes;
  lt->numdashes = static_cast<BITCODE_RC>(n);
  lt->pattern_len = length;
  lt->alignment = 'A';
}

void LinetypesToJson(const std::vector<CadLinetypeDef>& defs, nlohmann::json* out) {
  *out = nlohmann::json::array();
  for (const CadLinetypeDef& def : defs) {
    nlohmann::json o;
    o["name"] = def.name;
    o["description"] = def.description;
    o["elements"] = def.elements;
    if (!def.embeds.empty()) {
      nlohmann::json embeds = nlohmann::json::array();
      for (const CadLinetypeEmbed& e : def.embeds)
        embeds.push_back({{"after", e.afterElement}, {"text", e.text}, {"shape", e.shape}, {"scale", e.scale},
                          {"rotation", e.rotationRad}, {"absolute", e.absoluteRotation}, {"x", e.offsetX}, {"y", e.offsetY}});
      o["embeds"] = std::move(embeds);
    }
    out->push_back(std::move(o));
  }
}

std::vector<CadLinetypeDef> LinetypesFromJson(const nlohmann::json& in) {
  std::vector<CadLinetypeDef> out;
  if (!in.is_array())
    return out;
  for (const auto& o : in) {
    if (!o.is_object())
      continue;
    CadLinetypeDef def;
    def.name = o.value("name", std::string());
    def.description = o.value("description", std::string());
    if (o.contains("elements") && o["elements"].is_array())
      for (const auto& v : o["elements"])
        if (v.is_number() && std::isfinite(v.get<double>()))
          def.elements.push_back(v.get<double>());
    if (o.contains("embeds") && o["embeds"].is_array())
      for (const auto& v : o["embeds"]) {
        if (!v.is_object())
          continue;
        CadLinetypeEmbed e;
        e.afterElement = v.value("after", 0);
        e.text = v.value("text", std::string());
        e.shape = v.value("shape", 0);
        e.scale = v.value("scale", 0.1);
        e.rotationRad = v.value("rotation", 0.0);
        e.absoluteRotation = v.value("absolute", false);
        e.offsetX = v.value("x", 0.0);
        e.offsetY = v.value("y", 0.0);
        def.embeds.push_back(std::move(e));
      }
    if (!def.name.empty() && !def.elements.empty())
      out.push_back(std::move(def));
  }
  return out;
}
