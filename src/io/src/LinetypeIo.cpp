#include "LinetypeIo.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdlib>
#include <cstring>

#include <dwg.h>

namespace {
constexpr int kMaxElements = 12;  // the DWG and DXF limit

// Append UTF-8 string \p text as UTF-16LE + NUL into \p area (size \p cap bytes) starting at \p pos.
// Returns false without advancing \p pos if it does not fit.
bool AppendUtf16LeZ(unsigned char* area, std::size_t cap, std::size_t* pos, const std::string& text) {
  std::vector<uint16_t> units;
  units.reserve(text.size());
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    uint32_t cp = 0xFFFD;
    if (c < 0x80) {
      cp = c;
      ++i;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < text.size()) {
      cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
      i += 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < text.size()) {
      cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 6) |
           (static_cast<unsigned char>(text[i + 2]) & 0x3Fu);
      i += 3;
    } else if ((c & 0xF8) == 0xF0 && i + 3 < text.size()) {
      cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 12) |
           ((static_cast<unsigned char>(text[i + 2]) & 0x3Fu) << 6) | (static_cast<unsigned char>(text[i + 3]) & 0x3Fu);
      i += 4;
    } else {
      ++i;
    }
    if (cp <= 0xFFFFu) {
      units.push_back(static_cast<uint16_t>(cp));
    } else if (cp <= 0x10FFFFu) {
      const uint32_t v = cp - 0x10000u;
      units.push_back(static_cast<uint16_t>(0xD800u + (v >> 10)));
      units.push_back(static_cast<uint16_t>(0xDC00u + (v & 0x3FFu)));
    } else {
      units.push_back(0xFFFDu);
    }
  }
  const std::size_t needed = (units.size() + 1) * 2;
  if (*pos + needed > cap)
    return false;
  for (uint16_t u : units) {
    area[(*pos)++] = static_cast<unsigned char>(u & 0xFFu);
    area[(*pos)++] = static_cast<unsigned char>((u >> 8) & 0xFFu);
  }
  area[(*pos)++] = 0;
  area[(*pos)++] = 0;
  return true;
}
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

void DwgWriteLinetypePattern(_dwg_struct* dwg, void* ltype, const CadLinetypeDef& def) {
  auto* lt = static_cast<Dwg_Object_LTYPE*>(ltype);
  const std::size_t n = def.elements.size();
  if (lt == nullptr || n == 0 || n > static_cast<std::size_t>(kMaxElements))
    return;
  for (double e : def.elements)
    if (!std::isfinite(e))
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
  // Apply embedded text/shape definitions onto their owning dash slot and pack text into strings_area.
  std::vector<const std::string*> dashTexts(n, nullptr);
  bool anyText = false;
  for (const CadLinetypeEmbed& e : def.embeds) {
    if (e.afterElement < 0 || static_cast<std::size_t>(e.afterElement) >= n)
      continue;
    if (e.text.empty() && e.shape == 0)
      continue;
    Dwg_LTYPE_dash& dash = dashes[static_cast<std::size_t>(e.afterElement)];
    BITCODE_BS flag = e.absoluteRotation ? 1 : 0;
    if (!e.text.empty()) {
      flag |= 2;
      dashTexts[static_cast<std::size_t>(e.afterElement)] = &e.text;
      anyText = true;
    } else {
      flag |= 4;
      dash.complex_shapecode = static_cast<BITCODE_BS>(e.shape);
    }
    dash.shape_flag = flag;
    dash.scale = std::isfinite(e.scale) ? e.scale : 0.1;
    dash.rotation = std::isfinite(e.rotationRad) ? e.rotationRad : 0.0;
    dash.x_offset = std::isfinite(e.offsetX) ? e.offsetX : 0.0;
    dash.y_offset = std::isfinite(e.offsetY) ? e.offsetY : 0.0;
    if (dwg != nullptr && dwg->header_vars.TEXTSTYLE != nullptr && dash.style == nullptr)
      dash.style = dwg_add_handleref(dwg, 5, dwg->header_vars.TEXTSTYLE->absolute_ref, nullptr);
  }
  BITCODE_TF area = nullptr;
  BITCODE_B hasStrings = 0;
  if (anyText) {
    const bool unicode = dwg != nullptr && dwg->header.version > R_2004;
    const std::size_t cap = unicode ? 512 : 256;
    area = static_cast<BITCODE_TF>(std::calloc(1, cap));
    if (area != nullptr) {
      std::size_t pos = 0;
      for (std::size_t i = 0; i < n; ++i) {
        if (dashTexts[i] == nullptr)
          continue;
        const std::size_t start = pos;
        bool ok = false;
        if (unicode) {
          ok = AppendUtf16LeZ(reinterpret_cast<unsigned char*>(area), cap, &pos, *dashTexts[i]);
        } else if (pos + dashTexts[i]->size() + 1 <= cap) {
          std::memcpy(area + pos, dashTexts[i]->data(), dashTexts[i]->size());
          pos += dashTexts[i]->size() + 1;
          ok = true;
        }
        if (ok) {
          dashes[i].text = reinterpret_cast<char*>(area + start);
          hasStrings = 1;
        } else {
          dashes[i].shape_flag &= ~static_cast<BITCODE_BS>(2);
        }
      }
      if (!hasStrings) {
        std::free(area);
        area = nullptr;
      }
    } else {
      for (std::size_t i = 0; i < n; ++i)
        if (dashTexts[i] != nullptr)
          dashes[i].shape_flag &= ~static_cast<BITCODE_BS>(2);
    }
  }
  std::free(lt->dashes);
  std::free(lt->strings_area);
  lt->dashes = dashes;
  lt->numdashes = static_cast<BITCODE_RC>(n);
  lt->pattern_len = length;
  lt->alignment = 'A';
  lt->strings_area = area;
  lt->has_strings_area = hasStrings;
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
