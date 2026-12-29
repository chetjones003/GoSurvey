#include <GoSurvey/IO/FieldCodeLibraryIo.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace f2f = GoSurvey::Survey::f2f;
using json = nlohmann::json;

namespace f2fio {

const char* ArcFitName(f2f::ArcFit fit) {
  switch (fit) {
    case f2f::ArcFit::Off: break;
    case f2f::ArcFit::HardEdge: return "Hard";
    case f2f::ArcFit::SoftEdge: return "Soft";
  }
  return "Off";
}

f2f::ArcFit ArcFitFromName(std::string_view name) {
  std::string word = f2f::UpperAscii(name);
  word.erase(std::remove_if(word.begin(), word.end(), [](char c) { return c == ' ' || c == '\t'; }), word.end());
  if (word == "HARD" || word == "HARDEDGE" || word == "YES") return f2f::ArcFit::HardEdge;
  if (word == "SOFT" || word == "SOFTEDGE") return f2f::ArcFit::SoftEdge;
  return f2f::ArcFit::Off;
}

namespace {

json EntryToJson(const f2f::FieldCodeEntry& e) {
  json o = json::object();
  o["code"] = e.code;
  if (!e.fullDescription.empty()) o["fullDescription"] = e.fullDescription;
  if (!e.layer.empty()) o["layer"] = e.layer;
  if (!e.color.empty() && e.color != "ByLayer") o["color"] = e.color;
  if (!e.linetype.empty() && e.linetype != "ByLayer") o["linetype"] = e.linetype;
  o["kind"] = (e.kind == f2f::FeatureKind::Line) ? "line" : "point";
  if (e.breakline) o["breakline"] = true;
  if (!e.connect3d) o["connect3d"] = false;
  if (e.arcFit != f2f::ArcFit::Off) o["arcFit"] = ArcFitName(e.arcFit);
  if (e.squareCorners) o["squareCorners"] = true;
  if (e.utilityStructure) o["utilityStructure"] = true;
  if (e.treeFeature) o["treeFeature"] = true;
  if (!e.pointStyleName.empty()) o["pointStyleName"] = e.pointStyleName;
  if (!e.labelStyleName.empty()) o["labelStyleName"] = e.labelStyleName;
  if (!e.blockName.empty()) o["blockName"] = e.blockName;
  if (e.blockScale != 1.0) o["blockScale"] = e.blockScale;
  return o;
}

bool ReadStringField(const json& o, const char* key, std::string* dst, const char* defVal = "") {
  const auto it = o.find(key);
  if (it == o.end() || it->is_null()) {
    *dst = defVal;
    return true;
  }
  if (!it->is_string()) return false;
  *dst = it->get<std::string>();
  return true;
}

bool ReadBoolField(const json& o, const char* key, bool* dst, bool defVal) {
  const auto it = o.find(key);
  if (it == o.end() || it->is_null()) {
    *dst = defVal;
    return true;
  }
  if (!it->is_boolean()) return false;
  *dst = it->get<bool>();
  return true;
}

bool ReadDoubleField(const json& o, const char* key, double* dst, double defVal) {
  const auto it = o.find(key);
  if (it == o.end() || it->is_null()) {
    *dst = defVal;
    return true;
  }
  if (!it->is_number()) return false;
  *dst = it->get<double>();
  return true;
}

bool EntryFromJson(const json& o, f2f::FieldCodeEntry* out) {
  if (!o.is_object() || !out) return false;
  f2f::FieldCodeEntry e;
  if (!ReadStringField(o, "code", &e.code) || e.code.empty()) return false;
  std::string kindStr, arcFit;
  if (!ReadStringField(o, "fullDescription", &e.fullDescription) || !ReadStringField(o, "layer", &e.layer) ||
      !ReadStringField(o, "color", &e.color, "ByLayer") || !ReadStringField(o, "linetype", &e.linetype, "ByLayer") ||
      !ReadStringField(o, "kind", &kindStr, "point") || !ReadBoolField(o, "breakline", &e.breakline, false) ||
      !ReadBoolField(o, "connect3d", &e.connect3d, true) || !ReadStringField(o, "arcFit", &arcFit) ||
      !ReadBoolField(o, "squareCorners", &e.squareCorners, false) ||
      !ReadBoolField(o, "utilityStructure", &e.utilityStructure, false) ||
      !ReadBoolField(o, "treeFeature", &e.treeFeature, false) ||
      !ReadStringField(o, "pointStyleName", &e.pointStyleName) ||
      !ReadStringField(o, "labelStyleName", &e.labelStyleName) || !ReadStringField(o, "blockName", &e.blockName) ||
      !ReadDoubleField(o, "blockScale", &e.blockScale, 1.0)) {
    return false;
  }
  e.kind = (kindStr == "line" || kindStr == "Line") ? f2f::FeatureKind::Line : f2f::FeatureKind::Point;
  e.arcFit = ArcFitFromName(arcFit);
  if (!std::isfinite(e.blockScale) || e.blockScale <= 0.0) e.blockScale = 1.0;
  *out = std::move(e);
  return true;
}

json LibraryToJsonObject(const f2f::FieldCodeLibrary& lib) {
  json o = json::object();
  o["name"] = lib.name;
  json arr = json::array();
  for (const f2f::FieldCodeEntry& e : lib.entries) {
    if (!e.code.empty()) arr.push_back(EntryToJson(e));
  }
  o["entries"] = std::move(arr);
  if (!lib.aliases.empty()) {
    json aliasArr = json::array();
    for (const f2f::FieldCodeAlias& a : lib.aliases) {
      if (a.fromCode.empty() || a.toCode.empty()) continue;
      json ao = json::object();
      ao["from"] = a.fromCode;
      ao["to"] = a.toCode;
      aliasArr.push_back(std::move(ao));
    }
    if (!aliasArr.empty()) o["aliases"] = std::move(aliasArr);
  }
  if (!lib.treeSpecies.empty()) {
    json spArr = json::array();
    for (const f2f::TreeSpeciesEntry& sp : lib.treeSpecies) {
      if (sp.code.empty() || sp.fullName.empty()) continue;
      json so = {{"code", sp.code}, {"name", sp.fullName}};
      if (sp.conifer) so["conifer"] = true;
      spArr.push_back(std::move(so));
    }
    if (!spArr.empty()) o["treeSpecies"] = std::move(spArr);
  }
  if (std::isfinite(lib.treeCanopyRatio) && lib.treeCanopyRatio >= 0.0 && lib.treeCanopyRatio != 1.0) {
    o["treeCanopyRatio"] = std::min(lib.treeCanopyRatio, 20.0);
  }
  if (!lib.treeShowLabel) o["treeShowLabel"] = false;
  if (lib.treeShowPointLabel) o["treeShowPointLabel"] = true;
  return o;
}

bool LibraryFromJsonObject(const json& o, f2f::FieldCodeLibrary* out) {
  if (!o.is_object() || !out) return false;
  f2f::FieldCodeLibrary lib;
  if (!ReadStringField(o, "name", &lib.name, "Custom")) return false;
  const auto entriesIt = o.find("entries");
  if (entriesIt != o.end() && !entriesIt->is_null()) {
    if (!entriesIt->is_array()) return false;
    for (const auto& item : *entriesIt) {
      f2f::FieldCodeEntry e;
      if (!EntryFromJson(item, &e)) return false;
      lib.entries.push_back(std::move(e));
    }
  }
  const auto aliasesIt = o.find("aliases");
  if (aliasesIt != o.end() && !aliasesIt->is_null()) {
    if (!aliasesIt->is_array()) return false;
    for (const auto& item : *aliasesIt) {
      if (!item.is_object()) return false;
      std::string fromCode, toCode;
      if (!ReadStringField(item, "from", &fromCode) || !ReadStringField(item, "to", &toCode)) return false;
      if (!fromCode.empty() && !toCode.empty()) lib.SetAlias(fromCode, toCode);
    }
  }
  const auto spIt = o.find("treeSpecies");
  if (spIt != o.end() && !spIt->is_null()) {
    if (!spIt->is_array()) return false;
    for (const auto& item : *spIt) {
      if (!item.is_object()) return false;
      f2f::TreeSpeciesEntry sp;
      if (!ReadStringField(item, "code", &sp.code) || !ReadStringField(item, "name", &sp.fullName) ||
          !ReadBoolField(item, "conifer", &sp.conifer, false)) {
        return false;
      }
      if (!sp.code.empty() && !sp.fullName.empty()) {
        sp.code = f2f::UpperAscii(sp.code);
        lib.treeSpecies.push_back(std::move(sp));
      }
    }
  }
  double ratio = 1.0;
  if (!ReadDoubleField(o, "treeCanopyRatio", &ratio, 1.0)) return false;
  lib.treeCanopyRatio = (std::isfinite(ratio) && ratio >= 0.0 && ratio <= 20.0) ? ratio : 1.0;
  if (!ReadBoolField(o, "treeShowLabel", &lib.treeShowLabel, true)) return false;
  if (!ReadBoolField(o, "treeShowPointLabel", &lib.treeShowPointLabel, false)) return false;
  *out = std::move(lib);
  return true;
}

}  // namespace

std::string LibraryToJsonString(const f2f::FieldCodeLibrary& lib) {
  return LibraryToJsonObject(lib).dump(2);
}

bool LibraryFromJsonString(const std::string& jsonText, f2f::FieldCodeLibrary* out, std::string* err) {
  try {
    const json parsed = json::parse(jsonText, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
      if (err) *err = "Invalid Field-to-Finish library JSON.";
      return false;
    }
    if (!LibraryFromJsonObject(parsed, out)) {
      if (err) *err = "Field-to-Finish library JSON has unexpected shape or field types.";
      return false;
    }
    return true;
  } catch (const std::exception&) {
    if (err) *err = "Invalid Field-to-Finish library JSON.";
    return false;
  }
}

bool LoadLibraryFile(const std::filesystem::path& file, f2f::FieldCodeLibrary* out, std::string* err) {
  if (file.empty()) {
    if (err) *err = "No code library path provided.";
    return false;
  }
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    if (err) *err = "Could not open code library file.";
    return false;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  if (in.bad()) {
    if (err) *err = "Failed reading code library file.";
    return false;
  }
  return LibraryFromJsonString(ss.str(), out, err);
}

bool SaveLibraryFile(const std::filesystem::path& file, const f2f::FieldCodeLibrary& lib, std::string* err) {
  if (file.empty()) {
    if (err) *err = "No code library path provided.";
    return false;
  }
  std::error_code ec;
  if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path tmp = file;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      if (err) *err = "Could not create temporary code library file.";
      return false;
    }
    const std::string data = LibraryToJsonString(lib);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.flush();
    if (!out.good()) {
      if (err) *err = "Failed writing code library file.";
      return false;
    }
  }
#if defined(_WIN32)
  const bool replaced =
      MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
  if (!replaced) {
    std::error_code rmEc;
    std::filesystem::remove(tmp, rmEc);
    if (err) *err = "Could not replace code library file.";
    return false;
  }
#else
  std::filesystem::rename(tmp, file, ec);
  if (ec) {
    std::error_code rmEc;
    std::filesystem::remove(tmp, rmEc);
    if (err) *err = "Could not replace code library file.";
    return false;
  }
#endif
  return true;
}

std::optional<f2f::FieldCodeLibrary> ReadProjectLibrary(const std::string& projectSettingsJson) {
  if (projectSettingsJson.empty()) return std::nullopt;
  try {
    const json root = json::parse(projectSettingsJson, nullptr, false);
    if (!root.is_object()) return std::nullopt;
    const auto it = root.find("fieldToFinishLibrary");
    if (it == root.end() || !it->is_object()) return std::nullopt;
    f2f::FieldCodeLibrary lib;
    if (!LibraryFromJsonObject(*it, &lib)) return std::nullopt;
    return lib;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::string WriteProjectLibrary(const std::string& existingProjectSettingsJson,
                                const f2f::FieldCodeLibrary& lib) {
  json root = json::parse(existingProjectSettingsJson, nullptr, false);
  if (!root.is_object()) root = json::object();
  root["fieldToFinishLibrary"] = LibraryToJsonObject(lib);
  return root.dump();
}

f2f::FieldCodeLibrary SeedLibraryForNewDrawing(const std::string& projectSettingsJson,
                                               const std::filesystem::path& userDefaultFile) {
  if (auto proj = ReadProjectLibrary(projectSettingsJson); proj.has_value() && !proj->entries.empty()) {
    return std::move(*proj);
  }
  if (!userDefaultFile.empty()) {
    f2f::FieldCodeLibrary userLib;
    if (LoadLibraryFile(userDefaultFile, &userLib) && !userLib.entries.empty()) {
      return userLib;
    }
  }
  return f2f::DefaultFieldCodeLibrary();
}

}  // namespace f2fio
