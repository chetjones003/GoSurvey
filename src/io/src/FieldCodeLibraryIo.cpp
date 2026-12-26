#include <GoSurvey/IO/FieldCodeLibraryIo.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <sstream>

namespace f2f = GoSurvey::Survey::f2f;
using json = nlohmann::json;

namespace f2fio {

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
  if (!e.pointStyleName.empty()) o["pointStyleName"] = e.pointStyleName;
  if (!e.blockName.empty()) o["blockName"] = e.blockName;
  if (e.blockScale != 1.0) o["blockScale"] = e.blockScale;
  return o;
}

bool EntryFromJson(const json& o, f2f::FieldCodeEntry* out) {
  if (!o.is_object() || !out) return false;
  f2f::FieldCodeEntry e;
  e.code = o.value("code", std::string());
  if (e.code.empty()) return false;
  e.fullDescription = o.value("fullDescription", std::string());
  e.layer = o.value("layer", std::string());
  e.color = o.value("color", std::string("ByLayer"));
  e.linetype = o.value("linetype", std::string("ByLayer"));
  const std::string kindStr = o.value("kind", std::string("point"));
  e.kind = (kindStr == "line" || kindStr == "Line") ? f2f::FeatureKind::Line : f2f::FeatureKind::Point;
  e.breakline = o.value("breakline", false);
  e.connect3d = o.value("connect3d", true);
  e.pointStyleName = o.value("pointStyleName", std::string());
  e.blockName = o.value("blockName", std::string());
  e.blockScale = o.value("blockScale", 1.0);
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
  return o;
}

bool LibraryFromJsonObject(const json& o, f2f::FieldCodeLibrary* out) {
  if (!o.is_object() || !out) return false;
  f2f::FieldCodeLibrary lib;
  lib.name = o.value("name", std::string("Custom"));
  if (o.contains("entries") && o["entries"].is_array()) {
    for (const auto& item : o["entries"]) {
      f2f::FieldCodeEntry e;
      if (EntryFromJson(item, &e)) lib.entries.push_back(std::move(e));
    }
  }
  *out = std::move(lib);
  return true;
}

}  // namespace

std::string LibraryToJsonString(const f2f::FieldCodeLibrary& lib) {
  return LibraryToJsonObject(lib).dump(2);
}

bool LibraryFromJsonString(const std::string& jsonText, f2f::FieldCodeLibrary* out, std::string* err) {
  const json parsed = json::parse(jsonText, nullptr, false);
  if (parsed.is_discarded() || !parsed.is_object()) {
    if (err) *err = "Invalid Field-to-Finish library JSON.";
    return false;
  }
  if (!LibraryFromJsonObject(parsed, out)) {
    if (err) *err = "Field-to-Finish library JSON has unexpected shape.";
    return false;
  }
  return true;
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
  std::filesystem::rename(tmp, file, ec);
  if (ec) {
    std::error_code rmEc;
    std::filesystem::remove(file, rmEc);
    ec.clear();
    std::filesystem::rename(tmp, file, ec);
    if (ec) {
      std::filesystem::remove(tmp, rmEc);
      if (err) *err = "Could not replace code library file.";
      return false;
    }
  }
  return true;
}

std::optional<f2f::FieldCodeLibrary> ReadProjectLibrary(const std::string& projectSettingsJson) {
  if (projectSettingsJson.empty()) return std::nullopt;
  const json root = json::parse(projectSettingsJson, nullptr, false);
  if (!root.is_object()) return std::nullopt;
  const auto it = root.find("fieldToFinishLibrary");
  if (it == root.end() || !it->is_object()) return std::nullopt;
  f2f::FieldCodeLibrary lib;
  if (!LibraryFromJsonObject(*it, &lib)) return std::nullopt;
  return lib;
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
