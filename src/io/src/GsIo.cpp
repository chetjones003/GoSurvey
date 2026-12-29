#include "GsIo.hpp"
#include "LinetypeIo.hpp"
#include "GsAnnotationJson.hpp"
#include "GsPointLooksJson.hpp"
#include "GsFieldPhotosJson.hpp"
#include "GoSurvey/IO/PdfPlacementJson.hpp"
#include <GoSurvey/IO/E57Setups.hpp>
#include <GoSurvey/IO/FieldCodeLibraryIo.hpp>

#include "CadCommands.hpp"
#include <GoSurvey/Survey/AlignmentLabelSetPublic.hpp>
#include <GoSurvey/Survey/AlignmentStylePublic.hpp>
#include "GsMigrate.hpp"
#include "ProjectPoints.hpp"
#include "TextStyle.hpp"
#include "DimensionStyle.hpp"
#include "CadCoordinateFrame.hpp"
#include <GoSurvey/Document/HatchGeom.hpp>
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include <GoSurvey/Geometry/meshgeom.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include "GoSurvey/PointCloud/CacheStorage.hpp"
#include "BrepJson.hpp"
#include "ScanViewJson.hpp"
#include "SurfaceScanJson.hpp"

#include <algorithm>
#include <initializer_list>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <nlohmann/json.hpp>

namespace {

// kGsFormatVersion now lives in GsMigrate.hpp — it is the migration target, and the updater needs
// to read it without pulling in this translation unit.

using nlohmann::json;

// REQ-364: a captured map tile's image travels in the trailer JSON as standard base64 (RFC 4648,
// padded). Private here: this file is its only reader and writer.
constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64Encode(const std::string& in) {
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
                       static_cast<unsigned char>(in[i + 2]);
    out += kBase64[(v >> 18) & 63];
    out += kBase64[(v >> 12) & 63];
    out += kBase64[(v >> 6) & 63];
    out += kBase64[v & 63];
  }
  if (i < in.size()) {
    unsigned v = static_cast<unsigned char>(in[i]) << 16;
    if (i + 1 < in.size())
      v |= static_cast<unsigned char>(in[i + 1]) << 8;
    out += kBase64[(v >> 18) & 63];
    out += kBase64[(v >> 12) & 63];
    out += i + 1 < in.size() ? kBase64[(v >> 6) & 63] : '=';
    out += '=';
  }
  return out;
}

/// False on any character outside the alphabet or a bad length: a damaged tile is dropped, not
/// half-decoded.
bool Base64Decode(const std::string& in, std::string* out) {
  if (in.size() % 4 != 0)
    return false;
  out->clear();
  out->reserve(in.size() / 4 * 3);
  auto value = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };
  for (size_t i = 0; i < in.size(); i += 4) {
    const bool last = i + 4 == in.size();
    const int pad = last ? (in[i + 3] == '=') + (in[i + 2] == '=') : 0;
    int v[4] = {};
    for (int k = 0; k < 4 - pad; ++k)
      if ((v[k] = value(in[i + k])) < 0)
        return false;
    const unsigned n = (v[0] << 18) | (v[1] << 12) | (v[2] << 6) | v[3];
    out->push_back(static_cast<char>((n >> 16) & 0xFF));
    if (pad < 2)
      out->push_back(static_cast<char>((n >> 8) & 0xFF));
    if (pad < 1)
      out->push_back(static_cast<char>(n & 0xFF));
  }
  return true;
}

// REQ-357: the Drawing Settings object of the trailer. Shared by the drawing and by a project's
// defaults (REQ-375), so the two can never disagree about a setting's stored form.
json DrawingSettingsToJson(const DrawingSettings& ds) {
  json o;
  o["angularUnits"] = ds.angularUnits == DrawingSettings::AngularUnits::Radians ? "radians"
                      : ds.angularUnits == DrawingSettings::AngularUnits::Grads ? "grads"
                                                                                 : "degrees";
  o["footDefinition"] =
      ds.footDefinition == DrawingSettings::FootDefinition::International ? "international" : "usSurvey";
  o["scaleInsertedObjects"] = ds.scaleInsertedObjects;
  o["setDrawingVariables"] = ds.setDrawingVariables;
  o["zone"] = ds.zoneCode;  // REQ-358: CS-MAP code, "" = No Datum, No Projection
  // REQ-359 item 4: the geographic marker (WORLD design point + north, degrees CCW from +X).
  o["markerX"] = ds.markerX;
  o["markerY"] = ds.markerY;
  o["markerNorthDeg"] = ds.markerNorthDeg;
  {  // REQ-360: the Transformation tab. Angles in degrees, L_ref / rotation point WORLD.
    const DrawingSettings::Transform& t = ds.transform;
    json x;
    x["apply"] = t.apply;
    x["applySeaLevel"] = t.applySeaLevel;
    x["elevation"] = t.elevation;
    x["spheroidRadiusM"] = t.spheroidRadiusM;
    x["computation"] =
        t.computation == DrawingSettings::Transform::Computation::UserDefined ? "userDefined" : "referencePoint";
    x["userScaleFactor"] = t.userScaleFactor;
    x["refLocal"] = json::array({t.refLocalX, t.refLocalY});
    x["refGrid"] = json::array({t.refGridE, t.refGridN});
    x["refPointNumber"] = t.refPointNumber;
    x["rotation"] = t.rotation == DrawingSettings::Transform::Rotation::RotationPoint ? "rotationPoint"
                    : t.rotation == DrawingSettings::Transform::Rotation::Azimuth    ? "azimuth"
                                                                                     : "toNorth";
    x["rotLocal"] = json::array({t.rotLocalX, t.rotLocalY});
    x["rotGrid"] = json::array({t.rotGridE, t.rotGridN});
    x["rotPointNumber"] = t.rotPointNumber;
    x["toNorthDeg"] = t.toNorthDeg;
    x["localAzimuthDeg"] = t.localAzimuthDeg;
    x["gridAzimuthDeg"] = t.gridAzimuthDeg;
    o["transform"] = std::move(x);
  }
  {  // REQ-361: the Object Layers rows, in ObjectLayerKind order.
    json rows = json::array();
    for (const ObjectLayerRow& r : ds.objectLayers) {
      json j;
      j["layer"] = r.layer;
      j["modifier"] = r.modifier == ObjectLayerRow::Modifier::Prefix   ? "prefix"
                      : r.modifier == ObjectLayerRow::Modifier::Suffix ? "suffix"
                                                                       : "none";
      j["value"] = r.value;
      j["locked"] = r.locked;
      rows.push_back(std::move(j));
    }
    o["objectLayers"] = std::move(rows);
  }
  // REQ-363: the online map, by name so a reordered enum cannot change a saved choice.
  o["onlineMap"] = OnlineMapStorageName(ds.onlineMap);
  if (ds.overridden != 0) {  // REQ-375: which project defaults this drawing overrides, by name
    json names = json::array();
    for (unsigned k = 0; k < kProjectDefaultKeyCount; ++k)
      if (ds.IsOverridden(static_cast<ProjectDefaultKey>(k)))
        names.push_back(kProjectDefaultKeyNames[k]);
    o["overridden"] = std::move(names);
  }
  // REQ-364: captured map areas — each tile's image exactly as it was served, base64.
  if (!ds.capturedAreas.empty()) {
    json areas = json::array();
    for (const DrawingSettings::CapturedArea& a : ds.capturedAreas) {
      json ja;
      ja["map"] = OnlineMapStorageName(a.map);
      ja["level"] = a.level;
      json tiles = json::array();
      for (const DrawingSettings::CapturedTile& t : a.tiles) {
        if (!t.image)
          continue;
        json jt;
        jt["x"] = t.x;
        jt["y"] = t.y;
        jt["image"] = Base64Encode(*t.image);
        tiles.push_back(std::move(jt));
      }
      ja["tiles"] = std::move(tiles);
      areas.push_back(std::move(ja));
    }
    o["capturedAreas"] = std::move(areas);
  }
  return o;
}

void DrawingSettingsFromJson(const json& o, DrawingSettings& ds, std::vector<std::string>& log) {
  const std::string ang = o.value("angularUnits", std::string("degrees"));
  ds.angularUnits = ang == "radians" ? DrawingSettings::AngularUnits::Radians
                                    : ang == "grads" ? DrawingSettings::AngularUnits::Grads
                                                     : DrawingSettings::AngularUnits::Degrees;
  ds.footDefinition = o.value("footDefinition", std::string("usSurvey")) == "international"
                                          ? DrawingSettings::FootDefinition::International
                                          : DrawingSettings::FootDefinition::UsSurvey;
  ds.scaleInsertedObjects = o.value("scaleInsertedObjects", true);
  ds.setDrawingVariables = o.value("setDrawingVariables", true);
  // REQ-358: kept verbatim, even when this dictionary does not know it (nothing silently dropped).
  if (o.contains("zone") && o["zone"].is_string())
    ds.zoneCode = o["zone"].get<std::string>();
  ds.markerX = o.value("markerX", 0.0);
  ds.markerY = o.value("markerY", 0.0);
  ds.markerNorthDeg = o.value("markerNorthDeg", 90.0);
  // REQ-363: absent or unknown → Map Off.
  ds.onlineMap = OnlineMapFromStorageName(o.value("onlineMap", std::string()));
  ds.overridden = 0;
  if (o.contains("overridden") && o["overridden"].is_array())
    for (const json& n : o["overridden"])
      for (unsigned k = 0; k < kProjectDefaultKeyCount; ++k)
        if (n.is_string() && n.get<std::string>() == kProjectDefaultKeyNames[k])
          ds.SetOverridden(static_cast<ProjectDefaultKey>(k), true);
  // REQ-364: captured map areas. A damaged tile (or an area of an unknown map) is dropped and said.
  if (o.contains("capturedAreas") && o["capturedAreas"].is_array()) {
    int dropped = 0;
    for (const json& ja : o["capturedAreas"]) {
      if (!ja.is_object() || !ja.contains("tiles") || !ja["tiles"].is_array()) {
        ++dropped;
        continue;
      }
      DrawingSettings::CapturedArea a;
      a.map = OnlineMapFromStorageName(ja.contains("map") && ja["map"].is_string() ? ja["map"].get<std::string>()
                                                                                   : std::string());
      a.level = ja.contains("level") && ja["level"].is_number_integer() ? ja["level"].get<int>() : -1;
      if (a.map == DrawingSettings::OnlineMap::Off || a.level < 0 || a.level > 30) {
        dropped += static_cast<int>(ja["tiles"].size());
        continue;
      }
      for (const json& jt : ja["tiles"]) {
        std::string image;
        if (!jt.is_object() || !jt.contains("x") || !jt["x"].is_number_integer() || !jt.contains("y") ||
            !jt["y"].is_number_integer() || !jt.contains("image") || !jt["image"].is_string() ||
            !Base64Decode(jt["image"].get<std::string>(), &image) || image.empty()) {
          ++dropped;
          continue;
        }
        a.tiles.push_back({jt["x"].get<int>(), jt["y"].get<int>(), std::make_shared<const std::string>(std::move(image))});
      }
      if (!a.tiles.empty())
        ds.capturedAreas.push_back(std::move(a));
    }
    if (dropped > 0)
      log.push_back("Open: " + std::to_string(dropped) + " damaged captured map tile(s) were dropped (REQ-364).");
  }
  if (o.contains("transform") && o["transform"].is_object()) {  // REQ-360; absent → the defaults
    const json& x = o["transform"];
    DrawingSettings::Transform& t = ds.transform;
    const auto pair = [&](const char* key, double* a, double* b) {
      if (x.contains(key) && x[key].is_array() && x[key].size() == 2 && x[key][0].is_number() &&
          x[key][1].is_number()) {
        *a = x[key][0].get<double>();
        *b = x[key][1].get<double>();
      }
    };
    t.apply = x.value("apply", false);
    t.applySeaLevel = x.value("applySeaLevel", false);
    t.elevation = x.value("elevation", 0.0);
    t.spheroidRadiusM = x.value("spheroidRadiusM", 0.0);
    t.computation = x.value("computation", std::string("referencePoint")) == "userDefined"
                        ? DrawingSettings::Transform::Computation::UserDefined
                        : DrawingSettings::Transform::Computation::ReferencePoint;
    t.userScaleFactor = x.value("userScaleFactor", 1.0);
    pair("refLocal", &t.refLocalX, &t.refLocalY);
    pair("refGrid", &t.refGridE, &t.refGridN);
    t.refPointNumber = x.value("refPointNumber", 0);
    const std::string rot = x.value("rotation", std::string("toNorth"));
    t.rotation = rot == "rotationPoint" ? DrawingSettings::Transform::Rotation::RotationPoint
                 : rot == "azimuth"     ? DrawingSettings::Transform::Rotation::Azimuth
                                        : DrawingSettings::Transform::Rotation::ToNorth;
    pair("rotLocal", &t.rotLocalX, &t.rotLocalY);
    pair("rotGrid", &t.rotGridE, &t.rotGridN);
    t.rotPointNumber = x.value("rotPointNumber", 0);
    t.toNorthDeg = x.value("toNorthDeg", 0.0);
    t.localAzimuthDeg = x.value("localAzimuthDeg", 0.0);
    t.gridAzimuthDeg = x.value("gridAzimuthDeg", 0.0);
  }
  // REQ-361 item 6: absent (or a row missing) → the NCS defaults.
  if (o.contains("objectLayers") && o["objectLayers"].is_array()) {
    const json& rows = o["objectLayers"];
    for (size_t i = 0; i < rows.size() && i < ds.objectLayers.size(); ++i) {
      if (!rows[i].is_object())
        continue;
      ObjectLayerRow& r = ds.objectLayers[i];
      r.layer = rows[i].value("layer", r.layer);
      const std::string mod = rows[i].value("modifier", std::string("none"));
      r.modifier = mod == "prefix"   ? ObjectLayerRow::Modifier::Prefix
                   : mod == "suffix" ? ObjectLayerRow::Modifier::Suffix
                                     : ObjectLayerRow::Modifier::None;
      r.value = rows[i].value("value", std::string());
      r.locked = rows[i].value("locked", false);
    }
  }
}

void EntityAttributesToJson(const EntityAttributes& e, json& o) {
  o["id"] = e.id;  // REQ-076 stable identity; additive, no format-version bump (ADR-020 (d))
  o["layer"] = e.layer;
  o["color"] = e.color;
  if (e.plotStyleName != "Normal")
    o["plotStyleName"] = e.plotStyleName;
  o["linetype"] = e.linetype;
  o["lineweightMm"] = e.lineweightMm;
  o["transparency"] = e.transparency;
  // Omitted when 0 (not linked), so a drawing with no surface link is byte-identical to one
  // written before this field existed. Additive, no format-version bump (ADR-020 (d), ADR-069).
  if (e.drapedOnSurfaceId != 0)
    o["drapedOnSurfaceId"] = e.drapedOnSurfaceId;
  // REQ-372 inc 3 — additive; omitted when no material override (ADR-020 (d)).
  if (e.materialDiffuseOverride) {
    o["materialDiffuseOverride"] = true;
    o["materialDiffuseR"] = e.materialDiffuseR;
    o["materialDiffuseG"] = e.materialDiffuseG;
    o["materialDiffuseB"] = e.materialDiffuseB;
    if (!e.materialName.empty())
      o["materialName"] = e.materialName;
  }
  if (!e.fieldToFinishKey.empty())
    o["fieldToFinishKey"] = e.fieldToFinishKey;
}

EntityAttributes EntityAttributesFromJson(const json& o) {
  EntityAttributes e;
  // A file written before REQ-076 has no "id", so every entity loads as 0 and EnsureEntityIds
  // assigns in its fixed array order — which is why loading the same legacy file twice yields the
  // same ids, as REQ-076's acceptance requires.
  e.id           = o.value("id",           static_cast<std::uint64_t>(0));
  e.layer        = o.value("layer",        e.layer);
  e.color        = o.value("color",        e.color);
  e.plotStyleName = o.value("plotStyleName", e.plotStyleName);
  e.linetype     = o.value("linetype",     e.linetype);
  e.lineweightMm = o.value("lineweightMm", e.lineweightMm);
  e.transparency = o.value("transparency", e.transparency);
  e.drapedOnSurfaceId = o.value("drapedOnSurfaceId", static_cast<std::uint64_t>(0));
  e.materialDiffuseOverride = o.value("materialDiffuseOverride", false);
  e.materialDiffuseR = o.value("materialDiffuseR", e.materialDiffuseR);
  e.materialDiffuseG = o.value("materialDiffuseG", e.materialDiffuseG);
  e.materialDiffuseB = o.value("materialDiffuseB", e.materialDiffuseB);
  e.materialName = o.value("materialName", e.materialName);
  e.fieldToFinishKey = o.value("fieldToFinishKey", e.fieldToFinishKey);
  return e;
}

void CadBlockXformToJson(const CadBlockXform& xf, json& o) {
  o["x"] = xf.x;
  o["y"] = xf.y;
  o["z"] = xf.z;
  o["sx"] = xf.sx;
  o["sy"] = xf.sy;
  o["sz"] = xf.sz;
  o["rotX"] = xf.rotX;
  o["rotY"] = xf.rotY;
  o["rotZ"] = xf.rotZ;
}

CadBlockXform CadBlockXformFromJson(const json& o) {
  CadBlockXform xf;
  xf.x = o.value("x", xf.x);
  xf.y = o.value("y", xf.y);
  xf.z = o.value("z", xf.z);
  xf.sx = o.value("sx", xf.sx);
  xf.sy = o.value("sy", xf.sy);
  xf.sz = o.value("sz", xf.sz);
  xf.rotX = o.value("rotX", xf.rotX);
  xf.rotY = o.value("rotY", xf.rotY);
  xf.rotZ = o.value("rotZ", xf.rotZ);
  return xf;
}

// REQ-155: a UCS frame (origin + basis) as JSON. Shared by the drawing's active UCS, named UCS
// definitions, saved views, and the per-viewport active UCS (issue #155). A broken/non-orthonormal
// frame on read is DISCARDED back to World — the one fallback that cannot silently skew coordinates
// (REQ-201). Kept as free functions (not a BuildRoot-local lambda) so the viewport loop, which runs
// before that lambda, can call it too.
inline json UcsFrameToJson(const ucs::Ucs& u) {
  json j;
  j["origin"] = {u.origin.x, u.origin.y, u.origin.z};
  j["xAxis"] = {u.xAxis.x, u.xAxis.y, u.xAxis.z};
  j["yAxis"] = {u.yAxis.x, u.yAxis.y, u.yAxis.z};
  j["zAxis"] = {u.zAxis.x, u.zAxis.y, u.zAxis.z};
  return j;
}
inline bool UcsFrameFromJson(const json& j, ucs::Ucs* out) {
  if (!j.is_object() || !out)
    return false;
  auto readVec = [](const json& o, const char* key, ray3d::Vec3 fallback) {
    const auto it = o.find(key);
    if (it == o.end() || !it->is_array() || it->size() != 3)
      return fallback;
    return ray3d::Vec3{(*it)[0].get<double>(), (*it)[1].get<double>(), (*it)[2].get<double>()};
  };
  ucs::Ucs u;
  u.origin = readVec(j, "origin", {0.0, 0.0, 0.0});
  u.xAxis = readVec(j, "xAxis", {1.0, 0.0, 0.0});
  u.yAxis = readVec(j, "yAxis", {0.0, 1.0, 0.0});
  u.zAxis = readVec(j, "zAxis", {0.0, 0.0, 1.0});
  if (!std::isfinite(u.origin.x) || !std::isfinite(u.origin.y) || !std::isfinite(u.origin.z))
    return false;
  if (!ucs::IsRightHandedOrthonormal(u, 1e-6))
    return false;
  *out = u;
  return true;
}

// Defined further down (with the main-drawing entity IO); forward-declared so block
// content can round-trip the same geometry kinds.
void CadArcToJson(const CadArc& a, json& o);
CadArc CadArcFromJson(const json& o);
void CadEllipseToJson(const CadEllipse& e, json& o);
CadEllipse CadEllipseFromJson(const json& o);

json CadMeshToJson(const CadMesh& m) {
  json o;
  o["verts"] = m.vertsXyz;
  o["normals"] = m.normalsXyz;
  o["indices"] = m.indices;
  if (!m.sourceName.empty())
    o["source"] = m.sourceName;
  json parts = json::array();
  for (const CadMeshPart& p : m.parts) {
    json jp;
    jp["name"] = p.name;
    jp["begin"] = p.indexBegin;
    jp["count"] = p.indexCount;
    jp["rgb"] = json::array({p.r, p.g, p.b});
    parts.push_back(std::move(jp));
  }
  o["parts"] = std::move(parts);
  return o;
}

std::shared_ptr<const CadMesh> CadMeshFromJson(const json& o) {
  if (!o.is_object())
    return nullptr;
  auto m = std::make_shared<CadMesh>();
  if (o.contains("verts"))
    m->vertsXyz = o["verts"].get<std::vector<float>>();
  if (o.contains("normals"))
    m->normalsXyz = o["normals"].get<std::vector<float>>();
  if (o.contains("indices"))
    m->indices = o["indices"].get<std::vector<std::uint32_t>>();
  if (o.contains("source"))
    m->sourceName = o["source"].get<std::string>();
  if (o.contains("parts") && o["parts"].is_array()) {
    for (const auto& jp : o["parts"]) {
      CadMeshPart p;
      if (jp.contains("name"))
        p.name = jp["name"].get<std::string>();
      if (jp.contains("begin"))
        p.indexBegin = jp["begin"].get<int>();
      if (jp.contains("count"))
        p.indexCount = jp["count"].get<int>();
      if (jp.contains("rgb") && jp["rgb"].is_array() && jp["rgb"].size() == 3) {
        p.r = jp["rgb"][0].get<float>();
        p.g = jp["rgb"][1].get<float>();
        p.b = jp["rgb"][2].get<float>();
      }
      m->parts.push_back(std::move(p));
    }
  }
  if (m->parts.empty() && !m->indices.empty()) {
    CadMeshPart p;
    p.indexBegin = 0;
    p.indexCount = static_cast<int>(m->indices.size());
    m->parts.push_back(std::move(p));
  }
  return m;
}

void EntityAttrArrayToJson(const std::vector<EntityAttributes>& v, json& out) {
  out = json::array();
  for (const auto& a : v) {
    json e;
    EntityAttributesToJson(a, e);
    out.push_back(std::move(e));
  }
}

void EntityAttrArrayFromJson(const json& o, const char* key, std::vector<EntityAttributes>& v) {
  if (o.contains(key) && o[key].is_array())
    for (const auto& e : o[key])
      v.push_back(EntityAttributesFromJson(e));
}

json FilledRegionToJson(const CadFilledRegion& fr) {
  json o;
  // The in-memory store is interleaved XYZ (ADR-025 (a)), but the ON-DISK schema keeps the
  // long-standing XY "verts" array and adds Z as an additive "vertsZ" sidecar (the ADR-020 (d)
  // tolerant-key pattern, no kGsFormatVersion bump). That is deliberate and is NOT a §11.8
  // violation — §11.8 governs in-memory geometry stores, not the wire format. Splitting here
  // buys both directions: an older build still reads "verts" and gets correct flat geometry,
  // and a newer build reads the Z back. "vertsZ" is omitted entirely when every Z is 0, so
  // existing drawings continue to serialize byte-identically.
  json xy = json::array();
  json zs = json::array();
  bool anyZ = false;
  for (size_t i = 0; i + 2 < fr.vertsXyz.size(); i += 3) {
    xy.push_back(fr.vertsXyz[i + 0]);
    xy.push_back(fr.vertsXyz[i + 1]);
    zs.push_back(fr.vertsXyz[i + 2]);
    anyZ = anyZ || fr.vertsXyz[i + 2] != 0.0;
  }
  o["verts"] = std::move(xy);
  if (anyZ)
    o["vertsZ"] = std::move(zs);
  o["loops"] = fr.loopStart;
  if (!fr.patternName.empty()) {  // omit for solid fills so legacy files stay byte-identical (ADR-018)
    o["pattern"] = fr.patternName;
    o["patAngle"] = fr.patternAngleDeg;
    o["patScale"] = fr.patternScale;
  }
  if (fr.annotative)
    o["annotative"] = true;
  if (!fr.annotativeVisibleScaleNames.empty())
    o["annotativeVisibleScaleNames"] = fr.annotativeVisibleScaleNames;
  if (!hatchgeom::IsFlat(fr))  // omitted in plan, so a flat drawing's file is unchanged
    o["normal"] = {fr.nx, fr.ny, fr.nz};
  return o;
}

CadFilledRegion FilledRegionFromJson(const json& el) {
  CadFilledRegion fr;
  // Current form: {verts, loops}. Legacy form (pre-multi-loop): a bare flat vertex array = one loop.
  if (el.is_object()) {
    // "verts" is XY on disk; "vertsZ" is the additive per-vertex Z sidecar (REQ-057 /
    // ADR-025 (a)). Absent or short → Z = 0, which is exactly how every pre-3D drawing
    // loads: flat, and rendering identically to before.
    if (el.contains("verts")) {
      const auto& pv = el["verts"];
      const bool hasZ = el.contains("vertsZ");
      const auto& pz = hasZ ? el["vertsZ"] : pv;  // pz unread unless hasZ
      size_t vi = 0;
      for (size_t i = 0; i + 1 < pv.size(); i += 2, ++vi) {
        fr.vertsXyz.push_back(pv[i + 0].get<double>());
        fr.vertsXyz.push_back(pv[i + 1].get<double>());
        fr.vertsXyz.push_back(hasZ && vi < pz.size() ? pz[vi].get<double>() : 0.0);
      }
    }
    if (el.contains("loops"))
      for (const auto& v : el["loops"])
        fr.loopStart.push_back(v.get<int>());
    if (el.contains("pattern"))  // absent → solid (ADR-018; legacy fills read back as SOLID)
      fr.patternName = el["pattern"].get<std::string>();
    if (el.contains("patAngle"))
      fr.patternAngleDeg = el["patAngle"].get<double>();
    if (el.contains("patScale"))
      fr.patternScale = el["patScale"].get<double>();
    fr.annotative = el.value("annotative", false);
    if (el.contains("annotativeVisibleScaleNames") && el["annotativeVisibleScaleNames"].is_array())
      fr.annotativeVisibleScaleNames = el["annotativeVisibleScaleNames"].get<std::vector<std::string>>();
    if (const auto nIt = el.find("normal");
        nIt != el.end() && nIt->is_array() && nIt->size() == 3 && (*nIt)[0].is_number() &&
        (*nIt)[1].is_number() && (*nIt)[2].is_number()) {
      const double nx = (*nIt)[0].get<double>(), ny = (*nIt)[1].get<double>(), nz = (*nIt)[2].get<double>();
      if (std::isfinite(nx) && std::isfinite(ny) && std::isfinite(nz) && nx * nx + ny * ny + nz * nz > 0.25) {
        fr.nx = nx;
        fr.ny = ny;
        fr.nz = nz;
      }
    } else if (ray3d::Vec3 n; hatchgeom::BoundaryPlaneNormal(fr, &n) && std::fabs(n.z) < 1.0 - 1e-9) {
      // Saved before hatches had a plane (issue #1700), after ROTATE3D stood one up: its
      // boundary still says which plane it is in.
      fr.nx = n.x;
      fr.ny = n.y;
      fr.nz = n.z;
    }
  } else if (el.is_array()) {
    // Legacy pre-multi-loop form: a bare flat XY array = one loop. Expand to XYZ at Z = 0.
    for (size_t i = 0; i + 1 < el.size(); i += 2) {
      fr.vertsXyz.push_back(el[i + 0].get<double>());
      fr.vertsXyz.push_back(el[i + 1].get<double>());
      fr.vertsXyz.push_back(0.0);
    }
  }
  if (fr.loopStart.empty() && fr.vertsXyz.size() >= 9)  // >= 3 vertices × 3 floats
    fr.loopStart.push_back(0);
  return fr;
}

json CadBlockContentToJson(const CadBlockContent& c) {
  json o;
  o["lines"] = c.userLinesFlat;
  json la = json::array();
  for (const auto& a : c.userLineAttrs) {
    json e;
    EntityAttributesToJson(a, e);
    la.push_back(std::move(e));
  }
  o["lineAttrs"] = std::move(la);
  o["lineVis"] = c.lineVis;
  o["circles"] = c.userCirclesCxCyZR;
  // Block circle normals (REQ-312), omitted when every one is flat so an existing block definition
  // serializes unchanged. BLOCK and BEDIT both round-trip through here, which is why the field
  // exists on CadBlockContent at all — without it, editing a block would flatten a tilted circle
  // inside it on the way out.
  {
    bool anyTilted = false;
    for (size_t i = 0; i < c.circleCount(); ++i)
      anyTilted = anyTilted || !CircleIsFlat(c.userCircleNormals, i);
    if (anyTilted)
      o["circleNormals"] = c.userCircleNormals;
  }
  json ca = json::array();
  for (const auto& a : c.userCircleAttrs) {
    json e;
    EntityAttributesToJson(a, e);
    ca.push_back(std::move(e));
  }
  o["circleAttrs"] = std::move(ca);
  o["circleVis"] = c.circleVis;

  json arcs = json::array();
  for (const CadArc& a : c.userArcs) {
    json aj;
    CadArcToJson(a, aj);
    arcs.push_back(std::move(aj));
  }
  o["arcs"] = std::move(arcs);
  json arcAttrs;
  EntityAttrArrayToJson(c.userArcAttrs, arcAttrs);
  o["arcAttrs"] = std::move(arcAttrs);

  json ellipses = json::array();
  for (const CadEllipse& e : c.userEllipses) {
    json ej;
    CadEllipseToJson(e, ej);
    ellipses.push_back(std::move(ej));
  }
  o["ellipses"] = std::move(ellipses);
  json ellAttrs;
  EntityAttrArrayToJson(c.userEllAttrs, ellAttrs);
  o["ellAttrs"] = std::move(ellAttrs);

  o["polyOffsets"] = c.userPolylineOffsets;
  o["polyVerts"] = c.userPolylineVerts;
  {
    bool anyBulge = false;
    for (double b : c.userPolylineVertsBulge)
      if (b != 0.0) { anyBulge = true; break; }
    if (anyBulge)
      o["polyVertsBulge"] = c.userPolylineVertsBulge;  // REQ-316 / ADR-047, additive
  }
  json polyClosed = json::array();
  for (std::uint8_t v : c.userPolylineClosed)
    polyClosed.push_back(static_cast<int>(v));
  o["polyClosed"] = std::move(polyClosed);
  json polyAttrs;
  EntityAttrArrayToJson(c.userPolylineAttrs, polyAttrs);
  o["polyAttrs"] = std::move(polyAttrs);

  json meshes = json::array();
  for (const auto& mp : c.cadMeshes) {
    if (mp)
      meshes.push_back(CadMeshToJson(*mp));
  }
  o["meshes"] = std::move(meshes);
  json meshAttrs;
  EntityAttrArrayToJson(c.cadMeshAttrs, meshAttrs);
  o["meshAttrs"] = std::move(meshAttrs);

  if (!c.cadSolids.empty()) {
    json solids = json::array();
    for (const CadSolidPtr& sp : c.cadSolids) {
      if (sp)
        solids.push_back(gsio::SolidToJson(*sp));
    }
    o["solids"] = std::move(solids);
    json solidAttrs;
    EntityAttrArrayToJson(c.cadSolidAttrs, solidAttrs);
    o["solidAttrs"] = std::move(solidAttrs);
  }

  json nested = json::array();
  for (const CadBlockNested& n : c.nested) {
    json nj;
    nj["defName"] = n.defName;
    json xf;
    CadBlockXformToJson(n.xf, xf);
    nj["xf"] = std::move(xf);
    nj["visState"] = n.visState;
    json attrs;
    EntityAttributesToJson(n.attrs, attrs);
    nj["attrs"] = std::move(attrs);
    nested.push_back(std::move(nj));
  }
  o["nested"] = std::move(nested);
  json texts = json::array();
  for (const CadAnnotation& t : c.cadAnnotations) {
    json tj;
    CadAnnotationToJson(t, tj);
    texts.push_back(std::move(tj));
  }
  o["texts"] = std::move(texts);
  json textAttrs;
  EntityAttrArrayToJson(c.cadAnnotationAttrs, textAttrs);
  o["textAttrs"] = std::move(textAttrs);
  if (!c.cadFilledRegions.empty()) {
    json fills = json::array();
    for (const CadFilledRegion& fr : c.cadFilledRegions)
      fills.push_back(FilledRegionToJson(fr));
    o["filledRegions"] = std::move(fills);
    json fillAttrs;
    EntityAttrArrayToJson(c.cadFilledRegionAttrs, fillAttrs);
    o["filledRegionAttrs"] = std::move(fillAttrs);
  }
  return o;
}

CadBlockContent CadBlockContentFromJson(const json& o) {
  CadBlockContent c;
  if (o.contains("lines") && o["lines"].is_array())
    c.userLinesFlat = o["lines"].get<std::vector<double>>();
  if (o.contains("lineAttrs") && o["lineAttrs"].is_array()) {
    for (const auto& e : o["lineAttrs"])
      c.userLineAttrs.push_back(EntityAttributesFromJson(e));
  }
  if (o.contains("lineVis") && o["lineVis"].is_array())
    c.lineVis = o["lineVis"].get<std::vector<std::string>>();
  if (o.contains("circles") && o["circles"].is_array())
    c.userCirclesCxCyZR = o["circles"].get<std::vector<double>>();
  EntityAttrArrayFromJson(o, "circleAttrs", c.userCircleAttrs);
  if (o.contains("circleVis") && o["circleVis"].is_array())
    c.circleVis = o["circleVis"].get<std::vector<std::string>>();
  if (o.contains("circleNormals") && o["circleNormals"].is_array())
    c.userCircleNormals = o["circleNormals"].get<std::vector<double>>();   // REQ-312
  EnsureCircleNormals(c.userCircleNormals, c.circleCount());   // absent or short → flat default

  if (o.contains("arcs") && o["arcs"].is_array())
    for (const auto& aj : o["arcs"])
      c.userArcs.push_back(CadArcFromJson(aj));
  EntityAttrArrayFromJson(o, "arcAttrs", c.userArcAttrs);

  if (o.contains("ellipses") && o["ellipses"].is_array())
    for (const auto& ej : o["ellipses"])
      c.userEllipses.push_back(CadEllipseFromJson(ej));
  EntityAttrArrayFromJson(o, "ellAttrs", c.userEllAttrs);

  if (o.contains("polyOffsets") && o["polyOffsets"].is_array())
    c.userPolylineOffsets = o["polyOffsets"].get<std::vector<int>>();
  if (o.contains("polyVerts") && o["polyVerts"].is_array())
    c.userPolylineVerts = o["polyVerts"].get<std::vector<double>>();
  if (o.contains("polyVertsBulge") && o["polyVertsBulge"].is_array())  // REQ-316 / ADR-047
    c.userPolylineVertsBulge = o["polyVertsBulge"].get<std::vector<double>>();
  if (o.contains("polyClosed") && o["polyClosed"].is_array())
    for (const auto& v : o["polyClosed"])
      c.userPolylineClosed.push_back(static_cast<std::uint8_t>(std::clamp(v.get<int>(), 0, 1)));
  EntityAttrArrayFromJson(o, "polyAttrs", c.userPolylineAttrs);

  if (o.contains("meshes") && o["meshes"].is_array())
    for (const auto& mj : o["meshes"]) {
      auto m = CadMeshFromJson(mj);
      if (m)
        c.cadMeshes.push_back(std::move(m));
    }
  EntityAttrArrayFromJson(o, "meshAttrs", c.cadMeshAttrs);

  if (o.contains("solids") && o["solids"].is_array()) {
    for (const auto& el : o["solids"]) {
      brep::Solid s;
      if (gsio::SolidFromJson(el, &s))
        c.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(s)));
    }
  }
  EntityAttrArrayFromJson(o, "solidAttrs", c.cadSolidAttrs);
  c.cadSolidAttrs.resize(c.cadSolids.size());

  if (o.contains("nested") && o["nested"].is_array()) {
    for (const auto& nj : o["nested"]) {
      CadBlockNested n;
      n.defName = nj.value("defName", "");
      if (nj.contains("xf"))
        n.xf = CadBlockXformFromJson(nj["xf"]);
      n.visState = nj.value("visState", "");
      if (nj.contains("attrs") && nj["attrs"].is_object())
        n.attrs = EntityAttributesFromJson(nj["attrs"]);
      c.nested.push_back(std::move(n));
    }
  }
  if (o.contains("texts") && o["texts"].is_array()) {
    for (const auto& t : o["texts"])
      c.cadAnnotations.push_back(CadAnnotationFromJson(t));
  }
  EntityAttrArrayFromJson(o, "textAttrs", c.cadAnnotationAttrs);
  if (o.contains("filledRegions") && o["filledRegions"].is_array())
    for (const auto& el : o["filledRegions"])
      c.cadFilledRegions.push_back(FilledRegionFromJson(el));
  EntityAttrArrayFromJson(o, "filledRegionAttrs", c.cadFilledRegionAttrs);
  c.cadFilledRegionAttrs.resize(c.cadFilledRegions.size());
  return c;
}

json CadBlockDefToJson(const CadBlockDefinition& d) {
  json o;
  o["id"] = d.id;
  o["name"] = d.name;
  o["description"] = d.description;
  o["baseX"] = d.baseX;
  o["baseY"] = d.baseY;
  o["baseZ"] = d.baseZ;
  o["units"] = d.units;
  o["metadata"] = d.metadata;
  if (d.partType != CadPipePartType::None) {
    o["partType"] = std::string(CadPipePartTypeTag(d.partType));
    o["nominalSize"] = d.nominalSize;
    if (d.pressureClass != CadPipePressureClass::None)
      o["pressureClass"] = std::string(CadPipePressureClassTag(d.pressureClass));
    if (!d.partNumber.empty())
      o["partNumber"] = d.partNumber;
  }
  o["content"] = CadBlockContentToJson(d.content);
  json ads = json::array();
  for (const CadBlockAttrDef& a : d.attrDefs) {
    json aj;
    aj["tag"] = a.tag;
    aj["prompt"] = a.prompt;
    aj["defaultValue"] = a.defaultValue;
    aj["localX"] = a.localX;
    aj["localY"] = a.localY;
    aj["localZ"] = a.localZ;
    aj["height"] = a.height;
    aj["rotationRad"] = a.rotationRad;
    if (a.invisible)
      aj["invisible"] = true;
    if (a.constant)
      aj["constant"] = true;
    EntityAttributesToJson(a.attrs, aj["attrs"]);
    if (!a.fontFamily.empty())
      aj["font"] = a.fontFamily;
    ads.push_back(std::move(aj));
  }
  o["attrDefs"] = std::move(ads);
  json pars = json::array();
  for (const CadBlockParameter& p : d.parameters) {
    json pj;
    pj["name"] = p.name;
    pj["kind"] = static_cast<int>(p.kind);
    pj["value"] = p.value;
    pars.push_back(std::move(pj));
  }
  o["parameters"] = std::move(pars);
  json acts = json::array();
  for (const CadBlockAction& a : d.actions) {
    json aj;
    aj["kind"] = static_cast<int>(a.kind);
    aj["paramName"] = a.paramName;
    aj["originX"] = a.originX;
    aj["originY"] = a.originY;
    aj["dirX"] = a.dirX;
    aj["dirY"] = a.dirY;
    aj["threshold"] = a.threshold;
    aj["applyTo"] = a.applyTo;
    aj["labelGroup"] = a.labelGroup;
    acts.push_back(std::move(aj));
  }
  o["actions"] = std::move(acts);
  o["visibilityStates"] = d.visibilityStates;
  if (d.dynamicAnonymous)
    o["dynamicAnonymous"] = true;
  if (!d.connections.empty()) {
    json conns = json::array();
    for (const CadBlockConnection& c : d.connections) {
      json cj;
      cj["name"] = c.name;
      cj["x"] = c.x;
      cj["y"] = c.y;
      cj["z"] = c.z;
      cj["nx"] = c.nx;
      cj["ny"] = c.ny;
      cj["nz"] = c.nz;
      cj["nominalSize"] = c.nominalSize;
      cj["role"] = std::string(CadBlockConnectionRoleTag(c.role));
      if (!c.compatibilityTag.empty())
        cj["compatibilityTag"] = c.compatibilityTag;
      cj["engagementLength"] = c.engagementLength;
      if (c.centreToEnd != 0.0)
        cj["centreToEnd"] = c.centreToEnd;
      if (!c.modes.empty()) {
        json modes = json::array();
        for (const CadBlockConnectionMode& m : c.modes) {
          json mj;
          mj["name"] = m.name;
          mj["target"] = std::string(CadConnectionModeTargetTag(m.target));
          mj["role"] = std::string(CadBlockConnectionRoleTag(m.role));
          if (!m.compatibilityTag.empty())
            mj["compatibilityTag"] = m.compatibilityTag;
          mj["engagementLength"] = m.engagementLength;
          mj["isDefault"] = m.isDefault;
          modes.push_back(std::move(mj));
        }
        cj["modes"] = std::move(modes);
      }
      conns.push_back(std::move(cj));
    }
    o["connections"] = std::move(conns);
  }
  return o;
}

CadBlockDefinition CadBlockDefFromJson(const json& o) {
  CadBlockDefinition d;
  d.id = o.value("id", d.id);
  d.name = o.value("name", d.name);
  d.description = o.value("description", d.description);
  d.baseX = o.value("baseX", d.baseX);
  d.baseY = o.value("baseY", d.baseY);
  d.baseZ = o.value("baseZ", d.baseZ);
  d.units = o.value("units", d.units);
  d.metadata = o.value("metadata", d.metadata);
  d.partType = ParseCadPipePartType(o.value("partType", std::string()));
  d.nominalSize = o.value("nominalSize", d.nominalSize);
  d.pressureClass = ParseCadPipePressureClass(o.value("pressureClass", std::string()));
  d.partNumber = o.value("partNumber", d.partNumber);
  if (o.contains("content"))
    d.content = CadBlockContentFromJson(o["content"]);
  if (o.contains("attrDefs") && o["attrDefs"].is_array()) {
    for (const auto& aj : o["attrDefs"]) {
      CadBlockAttrDef a;
      a.tag = aj.value("tag", "");
      a.prompt = aj.value("prompt", "");
      a.defaultValue = aj.value("defaultValue", "");
      a.localX = aj.value("localX", 0.0);
      a.localY = aj.value("localY", 0.0);
      a.localZ = aj.value("localZ", 0.0);
      a.height = aj.value("height", 0.125);
      a.rotationRad = aj.value("rotationRad", 0.0);
      a.invisible = aj.value("invisible", false);
      a.constant = aj.value("constant", false);
      if (aj.contains("attrs"))
        a.attrs = EntityAttributesFromJson(aj["attrs"]);
      a.fontFamily = aj.value("font", "");
      d.attrDefs.push_back(std::move(a));
    }
  }
  if (o.contains("parameters") && o["parameters"].is_array()) {
    for (const auto& pj : o["parameters"]) {
      CadBlockParameter p;
      p.name = pj.value("name", "");
      p.kind = static_cast<CadBlockParamKind>(pj.value("kind", 0));
      p.value = pj.value("value", 0.0);
      d.parameters.push_back(std::move(p));
    }
  }
  if (o.contains("actions") && o["actions"].is_array()) {
    for (const auto& aj : o["actions"]) {
      CadBlockAction a;
      a.kind = static_cast<CadBlockActionKind>(aj.value("kind", 0));
      a.paramName = aj.value("paramName", "");
      a.originX = aj.value("originX", 0.0);
      a.originY = aj.value("originY", 0.0);
      a.dirX = aj.value("dirX", 1.0);
      a.dirY = aj.value("dirY", 0.0);
      a.threshold = aj.value("threshold", 0.0);
      a.applyTo = aj.value("applyTo", "");
      a.labelGroup = aj.value("labelGroup", "");
      d.actions.push_back(std::move(a));
    }
  }
  if (o.contains("visibilityStates") && o["visibilityStates"].is_array())
    d.visibilityStates = o["visibilityStates"].get<std::vector<std::string>>();
  d.dynamicAnonymous = o.value("dynamicAnonymous", false);
  if (o.contains("connections") && o["connections"].is_array()) {
    for (const auto& cj : o["connections"]) {
      CadBlockConnection c;
      c.name = cj.value("name", "");
      c.x = cj.value("x", 0.0);
      c.y = cj.value("y", 0.0);
      c.z = cj.value("z", 0.0);
      c.nx = cj.value("nx", 0.0);
      c.ny = cj.value("ny", 0.0);
      c.nz = cj.value("nz", 1.0);
      c.nominalSize = cj.value("nominalSize", "");
      c.role = ParseCadBlockConnectionRole(cj.value("role", std::string()));
      c.compatibilityTag = cj.value("compatibilityTag", "");
      c.engagementLength = cj.value("engagementLength", 0.0);
      c.centreToEnd = cj.value("centreToEnd", 0.0);
      if (cj.contains("modes") && cj["modes"].is_array()) {
        for (const auto& mj : cj["modes"]) {
          CadBlockConnectionMode m;
          m.name = mj.value("name", "");
          m.target = ParseCadConnectionModeTarget(mj.value("target", std::string()));
          m.role = ParseCadBlockConnectionRole(mj.value("role", std::string()));
          m.compatibilityTag = mj.value("compatibilityTag", "");
          m.engagementLength = mj.value("engagementLength", 0.0);
          m.isDefault = mj.value("isDefault", false);
          c.modes.push_back(std::move(m));
        }
      }
      d.connections.push_back(std::move(c));
    }
  }
  return d;
}

json CadBlockRefToJson(const CadBlockRef& r) {
  json o;
  o["defName"] = r.defName;
  if (!r.dynamicCanonicalName.empty())
    o["dynamicCanonicalName"] = r.dynamicCanonicalName;
  json xf;
  CadBlockXformToJson(r.xf, xf);
  o["xf"] = std::move(xf);
  o["visState"] = r.visState;
  if (r.annotative)
    o["annotative"] = true;
  if (!r.annotativeVisibleScaleNames.empty())
    o["annotativeVisibleScaleNames"] = r.annotativeVisibleScaleNames;
  json av = json::array();
  for (const CadBlockAttrValue& v : r.attributes) {
    json e;
    e["tag"] = v.tag;
    e["value"] = v.value;
    if (v.placed)
      e["at"] = {v.localX, v.localY, v.localZ, v.height, v.rotationRad, v.nx, v.ny, v.nz};
    if (v.ownLook) {
      e["ownLook"] = true;
      if (v.invisible)
        e["invisible"] = true;
      EntityAttributesToJson(v.attrs, e["attrs"]);
      if (!v.fontFamily.empty())
        e["font"] = v.fontFamily;
    }
    av.push_back(std::move(e));
  }
  o["attributes"] = std::move(av);
  json ps = json::array();
  for (const CadBlockParameter& p : r.paramState) {
    json e;
    e["name"] = p.name;
    e["value"] = p.value;
    ps.push_back(std::move(e));
  }
  o["paramState"] = std::move(ps);
  return o;
}

CadBlockRef CadBlockRefFromJson(const json& o) {
  CadBlockRef r;
  r.defName = o.value("defName", "");
  r.dynamicCanonicalName = o.value("dynamicCanonicalName", "");
  if (o.contains("xf"))
    r.xf = CadBlockXformFromJson(o["xf"]);
  r.visState = o.value("visState", "");
  r.annotative = o.value("annotative", false);
  if (o.contains("annotativeVisibleScaleNames") && o["annotativeVisibleScaleNames"].is_array())
    r.annotativeVisibleScaleNames = o["annotativeVisibleScaleNames"].get<std::vector<std::string>>();
  if (o.contains("attributes") && o["attributes"].is_array()) {
    for (const auto& e : o["attributes"]) {
      CadBlockAttrValue v;
      v.tag = e.value("tag", "");
      v.value = e.value("value", "");
      if (e.contains("at") && e["at"].is_array() && e["at"].size() == 8) {
        v.placed = true;
        v.localX = e["at"][0].get<double>();
        v.localY = e["at"][1].get<double>();
        v.localZ = e["at"][2].get<double>();
        v.height = e["at"][3].get<double>();
        v.rotationRad = e["at"][4].get<double>();
        v.nx = e["at"][5].get<double>();
        v.ny = e["at"][6].get<double>();
        v.nz = e["at"][7].get<double>();
      }
      v.ownLook = e.value("ownLook", false);
      if (v.ownLook) {
        v.invisible = e.value("invisible", false);
        if (e.contains("attrs"))
          v.attrs = EntityAttributesFromJson(e["attrs"]);
        v.fontFamily = e.value("font", "");
      }
      r.attributes.push_back(std::move(v));
    }
  }
  if (o.contains("paramState") && o["paramState"].is_array()) {
    for (const auto& e : o["paramState"]) {
      CadBlockParameter p;
      p.name = e.value("name", "");
      p.value = e.value("value", 0.0);
      r.paramState.push_back(std::move(p));
    }
  }
  return r;
}

void CadLayerRowToJson(const CadLayerRow& r, json& o) {
  o["name"] = r.name;
  o["on"] = r.on;
  o["frozen"] = r.frozen;
  o["locked"] = r.locked;
  o["color"] = r.color;
  if (r.plotStyleName != "Normal")
    o["plotStyleName"] = r.plotStyleName;
  o["linetype"] = r.linetype;
  o["lineweightMm"] = r.lineweightMm;
  o["transparency"] = r.transparency;
  o["plottable"] = r.plottable;
}

CadLayerRow CadLayerRowFromJson(const json& o) {
  CadLayerRow r;
  r.name         = o.value("name",         r.name);
  r.on           = o.value("on",           r.on);
  r.frozen       = o.value("frozen",       r.frozen);
  r.locked       = o.value("locked",       r.locked);
  r.color        = o.value("color",        r.color);
  r.plotStyleName = o.value("plotStyleName", r.plotStyleName);
  r.linetype     = o.value("linetype",     r.linetype);
  r.lineweightMm = o.value("lineweightMm", r.lineweightMm);
  r.transparency = o.value("transparency", r.transparency);
  r.plottable    = o.value("plottable",    r.plottable);
  return r;
}

void CadArcToJson(const CadArc& a, json& o) {
  o["cx"] = a.cx;
  o["cy"] = a.cy;
  o["r"] = a.r;
  o["startRad"] = a.startRad;
  o["sweepRad"] = a.sweepRad;
  // Additive, and omitted when flat (REQ-057 / ADR-025): a drawing with no elevations still
  // serializes byte-identically to a pre-3D one, and older builds ignore the key.
  if (a.z != 0.0)
    o["z"] = a.z;
  // The plane normal (REQ-312, D-2026-08-31-f), under the same rule and for the same reason: it is
  // world +Z on every arc that predates the field and on every arc in a flat drawing, so omitting
  // it there is what makes a legacy drawing re-save byte for byte. `IsFlatNormal` compares exactly,
  // deliberately — a tolerance here would let a normal 1e-9 off +Z save as flat, which is a silent
  // edit to the user's file.
  //
  // An older build reading this back gets the arc without its plane, which is the ADR-020 (d)
  // tolerant-key bargain: it draws the arc flat rather than refusing the file.
  if (!IsFlatNormal(a.nx, a.ny, a.nz)) {
    o["nx"] = a.nx;
    o["ny"] = a.ny;
    o["nz"] = a.nz;
  }
}

CadArc CadArcFromJson(const json& o) {
  CadArc a;
  a.cx       = o.value("cx",       a.cx);
  a.cy       = o.value("cy",       a.cy);
  a.r        = o.value("r",        a.r);
  a.startRad = o.value("startRad", a.startRad);
  a.sweepRad = o.value("sweepRad", a.sweepRad);
  a.z        = o.value("z",        a.z);  // absent → 0: legacy arcs load flat (REQ-057)
  a.nx       = o.value("nx",       a.nx);  // absent → world +Z: legacy arcs load flat (REQ-312)
  a.ny       = o.value("ny",       a.ny);
  a.nz       = o.value("nz",       a.nz);
  return a;
}

void CadEllipseToJson(const CadEllipse& e, json& o) {
  o["cx"] = e.cx;
  o["cy"] = e.cy;
  o["majVx"] = e.majVx;
  o["majVy"] = e.majVy;
  o["ratio"] = e.ratio;
  if (e.z != 0.0)  // additive, omitted when flat — see CadArcToJson
    o["z"] = e.z;
  // Additive and omitted when flat, exactly as a tilted arc's is (REQ-312 / GitHub #531): a drawing
  // with no tilted ellipse re-saves byte-identically, and a pre-#531 file loads with world +Z.
  if (!IsFlatNormal(e.nx, e.ny, e.nz)) {
    o["nx"] = e.nx;
    o["ny"] = e.ny;
    o["nz"] = e.nz;
  }
  // The drawn span, additive and omitted for a closed ellipse — which is every ellipse that existed
  // before an elliptical ARC could (GitHub #520 follow-up), so nothing closed re-saves differently.
  if (!EllipseIsFullTurn(e)) {
    o["startRad"] = e.startRad;
    o["sweepRad"] = e.sweepRad;
  }
}

CadEllipse CadEllipseFromJson(const json& o) {
  CadEllipse e;
  e.cx    = o.value("cx",    e.cx);
  e.cy    = o.value("cy",    e.cy);
  e.majVx = o.value("majVx", e.majVx);
  e.majVy = o.value("majVy", e.majVy);
  e.ratio = o.value("ratio", e.ratio);
  e.z     = o.value("z",     e.z);  // absent → 0: legacy ellipses load flat (REQ-057)
  e.nx    = o.value("nx",    e.nx);  // absent → world +Z: legacy ellipses load flat (GitHub #531)
  e.ny    = o.value("ny",    e.ny);
  e.nz    = o.value("nz",    e.nz);
  e.startRad = o.value("startRad", e.startRad);  // absent → a full turn (GitHub #520 follow-up)
  e.sweepRad = o.value("sweepRad", e.sweepRad);
  return e;
}

void CreatePointsOptionsToJson(const CreatePointsOptions& c, json& o) {
  o["startNumber"] = c.startNumber;
  o["sequentialNumbering"] = c.sequentialNumbering;
  o["pointNumberOffset"] = c.pointNumberOffset;
  o["sequenceNumbersFrom"] = c.sequenceNumbersFrom;
  o["layerOverride"] = c.layer;  // REQ-361: empty = the Object Layers Survey point layer
  o["defaultDescription"] = c.defaultDescription;
  o["defaultElevation"] = c.defaultElevation;
  o["duplicatePolicy"] = static_cast<int>(c.duplicatePolicy);
}

CreatePointsOptions CreatePointsOptionsFromJson(const json& o) {
  CreatePointsOptions c{};
  c.startNumber        = o.value("startNumber",        c.startNumber);
  c.sequentialNumbering = o.value("sequentialNumbering", c.sequentialNumbering);
  c.pointNumberOffset  = o.value("pointNumberOffset",  c.pointNumberOffset);
  c.sequenceNumbersFrom = o.value("sequenceNumbersFrom", c.sequenceNumbersFrom);
  c.layer              = o.value("layerOverride",      c.layer);
  c.defaultDescription = o.value("defaultDescription", c.defaultDescription);
  c.defaultElevation   = o.value("defaultElevation",   c.defaultElevation);
  if (o.contains("duplicatePolicy")) {
    const int p = o["duplicatePolicy"].get<int>();
    if (p >= 0 && p <= static_cast<int>(SurveyDuplicatePolicy::Overwrite))
      c.duplicatePolicy = static_cast<SurveyDuplicatePolicy>(p);
  }
  return c;
}

void SurveyLabelTemplatesToJson(const SurveyLabelStyleTemplates& t, json& o) {
  o["numberDesc"] = t.numberDesc;
  o["numberOnly"] = t.numberOnly;
  o["descOnly"] = t.descOnly;
  o["numberElev"] = t.numberElev;
  o["numberElevDesc"] = t.numberElevDesc;
  o["numberNorthEast"] = t.numberNorthEast;
  o["northEast"] = t.northEast;
  o["numberNorthEastElev"] = t.numberNorthEastElev;
  if (t.elevOnly != "{elev}") o["elevOnly"] = t.elevOnly;
  if (t.elevDesc != "{elev}\n{desc}") o["elevDesc"] = t.elevDesc;
}

SurveyLabelStyleTemplates SurveyLabelTemplatesFromJson(const json& o) {
  SurveyLabelStyleTemplates t;
  t.numberDesc         = o.value("numberDesc",         t.numberDesc);
  t.numberOnly         = o.value("numberOnly",         t.numberOnly);
  t.descOnly           = o.value("descOnly",           t.descOnly);
  t.numberElev         = o.value("numberElev",         t.numberElev);
  t.numberElevDesc     = o.value("numberElevDesc",     t.numberElevDesc);
  t.numberNorthEast    = o.value("numberNorthEast",    t.numberNorthEast);
  t.northEast          = o.value("northEast",          t.northEast);
  t.numberNorthEastElev = o.value("numberNorthEastElev", t.numberNorthEastElev);
  t.elevOnly           = o.value("elevOnly",           t.elevOnly);
  t.elevDesc           = o.value("elevDesc",           t.elevDesc);
  return t;
}


// ---------------------------------------------------------------------------------------------
// B-rep solids (REQ-313 / ADR-045). The TOPOLOGY is what is written, not the recipe: a solid's
// topology is its stored truth (ADR-045 (a)), and rebuilding it from the recipe on load would mean
// a Phase 4 boolean result — which has no recipe — could not be saved at all.
//
// Additive and omitted when there are none, so a drawing written before solids existed still
// serializes byte-identically and no `kGsFormatVersion` bump is needed (the ADR-020 (d) tolerant-key
// precedent the mesh and surface sections above both follow).
//
// Nothing is rounded on the way out. `nlohmann::json` writes a double in its shortest
// round-trip-exact form, so a reloaded solid's volume is the volume that was saved — which is the
// whole reason the analytic faces were worth having (REQ-101).
//
// The frames are written by the `UcsFrameToJson` / `UcsFrameFromJson` pair already defined above
// for REQ-154 rather than by a second encoding of the same four vectors — and the reuse is worth
// more than the saved lines: that reader REFUSES a frame that is not right-handed orthonormal, so a
// hand-edited file cannot present a skewed surface frame that would silently shear a solid.
// ---------------------------------------------------------------------------------------------

// The solid `internal document payload` encoding lives in BrepJson.hpp (namespace `gsio`) so it is linkable without the
// command layer this file drags in. `gsio::SolidToJson` / `gsio::SolidFromJson` are used below.

/// A multileader in the space that owns it: model units in model space, paper inches on a sheet.
static json CadMultileaderToJson(const CadMultileader& ml) {
  json o;
  o["path"] = ml.pathXyz;
  o["arrowSizeWorld"] = ml.arrowSizeWorld;
  o["labelWidthWorld"] = ml.labelWidthWorld;
  o["labelHeightWorld"] = ml.labelHeightWorld;
  if (ml.annotative)
    o["annotative"] = true;
  if (ml.splinePath)
    o["splinePath"] = true;
  if (!ml.showArrow)
    o["showArrow"] = false;
  if (!ml.styleName.empty())
    o["styleName"] = ml.styleName;
  if (!ml.annotativeVisibleScaleNames.empty())
    o["annotativeVisibleScaleNames"] = ml.annotativeVisibleScaleNames;
  if (!ml.extraLeaderPaths.empty()) {
    json extras = json::array();
    for (const std::vector<double>& branch : ml.extraLeaderPaths)
      extras.push_back(branch);
    o["extraPaths"] = std::move(extras);
  }
  json label;
  CadAnnotationToJson(ml.label, label);
  o["label"] = std::move(label);
  return o;
}

static CadMultileader CadMultileaderFromJson(const json& o) {
  CadMultileader ml;
  ml.arrowSizeWorld = o.value("arrowSizeWorld", ml.arrowSizeWorld);
  ml.labelWidthWorld = o.value("labelWidthWorld", ml.labelWidthWorld);
  ml.labelHeightWorld = o.value("labelHeightWorld", ml.labelHeightWorld);
  if (o.contains("path") && o["path"].is_array()) {
    for (const auto& v : o["path"])
      if (v.is_number())
        ml.pathXyz.push_back(v.get<double>());
  }
  ml.annotative = o.value("annotative", false);
  ml.splinePath = o.value("splinePath", false);
  ml.showArrow = o.value("showArrow", true);
  ml.styleName = o.value("styleName", std::string("Standard"));
  if (o.contains("annotativeVisibleScaleNames") && o["annotativeVisibleScaleNames"].is_array())
    ml.annotativeVisibleScaleNames = o["annotativeVisibleScaleNames"].get<std::vector<std::string>>();
  if (o.contains("extraPaths") && o["extraPaths"].is_array()) {
    for (const auto& branch : o["extraPaths"]) {
      if (!branch.is_array())
        continue;
      std::vector<double> path;
      for (const auto& v : branch)
        if (v.is_number())
          path.push_back(v.get<double>());
      if (path.size() >= 6)
        ml.extraLeaderPaths.push_back(std::move(path));
    }
  }
  if (o.contains("label") && o["label"].is_object())
    ml.label = CadAnnotationFromJson(o["label"]);
  ml.label.kind = CadAnnotation::Kind::Mtext;
  return ml;
}

// REQ-443 / REQ-113 (issue #1010): spline <-> trailer JSON, shared by the model-space and sheet stores.
static json CadSplineToJson(const CadSpline& s) {
  json o;
  o["degree"] = s.degree;
  o["periodic"] = s.periodic;
  o["knots"] = s.knots;
  o["ctrl"] = json::array();
  for (const ray3d::Vec3& p : s.ctrl)
    o["ctrl"].push_back({p.x, p.y, p.z});
  o["weights"] = s.weights;
  o["fit"] = json::array();
  for (const ray3d::Vec3& p : s.fit)
    o["fit"].push_back({p.x, p.y, p.z});
  return o;
}

static CadSpline CadSplineFromJson(const json& o) {
  CadSpline s;
  s.degree = o.value("degree", 3);
  s.periodic = o.value("periodic", false);
  if (o.contains("knots") && o["knots"].is_array())
    for (const auto& k : o["knots"])
      if (k.is_number()) s.knots.push_back(k.get<double>());
  const auto readPoints = [](const json& list, std::vector<ray3d::Vec3>* out) {
    if (!list.is_array()) return;
    for (const auto& p : list) {
      if (!p.is_array() || p.size() != 3 || !p[0].is_number() || !p[1].is_number() || !p[2].is_number())
        continue;
      out->push_back({p[0].get<double>(), p[1].get<double>(), p[2].get<double>()});
    }
  };
  if (o.contains("ctrl")) readPoints(o["ctrl"], &s.ctrl);
  if (o.contains("fit")) readPoints(o["fit"], &s.fit);
  if (o.contains("weights") && o["weights"].is_array())
    for (const auto& w : o["weights"])
      if (w.is_number()) s.weights.push_back(w.get<double>());
  return s;
}

/// One REQ-502 check set as the drawing (and a criteria file) stores it.
json CheckSetToJson(const alignment::AlignmentCheckSet& s) {
  assert(!s.name.empty());
  assert(s.radiusTable.size() < 100000);
  json o;
  o["name"] = s.name;
  o["kind"] = static_cast<int>(s.kind);
  json table = json::array();
  for (const alignment::RadiusRequirement& r : s.radiusTable) table.push_back({{"speed", r.speed}, {"minRadius", r.minRadius}});
  o["radiusTable"] = std::move(table);
  o["minTangent"] = s.minTangent;
  o["minSpiralLength"] = s.minSpiralLength;
  o["minA"] = s.minA;
  o["maxA"] = s.maxA;
  o["maxSuperelevation"] = s.maxSuperelevation;  // REQ-522
  o["minLineLength"] = s.minLineLength;
  o["minSightDistance"] = s.minSightDistance;    // REQ-522
  // REQ-522: friction and clearance are written only when set, so a drawing without them saves exactly as before.
  if (s.sideFriction > 0.0) o["sideFriction"] = s.sideFriction;
  if (s.sightClearance > 0.0) o["sightClearance"] = s.sightClearance;
  if (s.maxTangentDeflection > 0.0) o["maxTangentDeflection"] = s.maxTangentDeflection;
  return o;
}

/// Reads one check set; false (and `s` untouched) for anything without a name.
bool CheckSetFromJson(const json& o, alignment::AlignmentCheckSet* s) {
  assert(s != nullptr);
  if (s == nullptr || !o.is_object() || !o.contains("name") || !o["name"].is_string() || o["name"].get<std::string>().empty())
    return false;
  alignment::AlignmentCheckSet r;
  r.name = o["name"].get<std::string>();
  if (o.contains("kind") && o["kind"].is_number_integer() && o["kind"].get<int>() == 1) r.kind = alignment::CheckSetKind::Rail;
  if (o.contains("radiusTable") && o["radiusTable"].is_array()) {
    for (const auto& row : o["radiusTable"]) {
      if (!row.is_object() || !row.contains("speed") || !row.contains("minRadius")) continue;
      if (!row["speed"].is_number() || !row["minRadius"].is_number()) continue;
      r.radiusTable.push_back({row["speed"].get<double>(), row["minRadius"].get<double>()});
    }
    std::sort(r.radiusTable.begin(), r.radiusTable.end(),
              [](const alignment::RadiusRequirement& x, const alignment::RadiusRequirement& y) { return x.speed < y.speed; });
  }
  const auto number = [&](const char* key, double* v) {
    if (o.contains(key) && o[key].is_number()) *v = o[key].get<double>();
  };
  number("minTangent", &r.minTangent);
  number("minSpiralLength", &r.minSpiralLength);
  number("minA", &r.minA);
  number("maxA", &r.maxA);
  number("maxSuperelevation", &r.maxSuperelevation);
  // REQ-522 item 8: a negative friction or clearance is not loaded (read as zero, the value not set), as SET refuses it.
  const auto nonNegative = [&](const char* key, double* v) {
    if (o.contains(key) && o[key].is_number() && o[key].get<double>() >= 0.0) *v = o[key].get<double>();
  };
  nonNegative("sideFriction", &r.sideFriction);
  number("minLineLength", &r.minLineLength);
  number("minSightDistance", &r.minSightDistance);
  nonNegative("sightClearance", &r.sightClearance);
  number("maxTangentDeflection", &r.maxTangentDeflection);
  *s = std::move(r);
  return true;
}

#include "GsSurfaceAutoSpotJson.inl"
#include "GsDocumentJsonWrite.inl"

bool ValidateDocumentJson(const json& doc, std::vector<std::string>& log) {
  // Validate before the loader clears the current drawing (REQ-001).
  if (doc.contains("gradingPresets")) {
    if (!doc["gradingPresets"].is_array()) {
      log.push_back("Invalid grading presets in drawing.");
      return false;
    }
    std::vector<std::string> names;
    for (const auto& p : doc["gradingPresets"]) {
      if (!p.is_object() || !p.contains("name") || !p["name"].is_string() ||
          !p.contains("targetSurfaceId") || !p["targetSurfaceId"].is_number_unsigned() ||
          !p.contains("cutRun") || !p["cutRun"].is_number() ||
          !p.contains("fillRun") || !p["fillRun"].is_number() ||
          !p.contains("sideLeft") || !p["sideLeft"].is_boolean() ||
          !p.contains("target") || !p["target"].is_number_integer() ||
          !p.contains("targetValue") || !p["targetValue"].is_number() ||
          !p.contains("distanceGradePercent") || !p["distanceGradePercent"].is_number()) {
        log.push_back("Invalid grading preset in drawing.");
        return false;
      }
      const std::string name = p["name"].get<std::string>();
      const double cut = p["cutRun"].get<double>();
      const double fill = p["fillRun"].get<double>();
      const double value = p["targetValue"].get<double>();
      const double grade = p["distanceGradePercent"].get<double>();
      int target = -1;
      if (p["target"].is_number_unsigned()) {
        const auto rawTarget = p["target"].get<std::uint64_t>();
        if (rawTarget <= 3) target = static_cast<int>(rawTarget);
      } else {
        const auto rawTarget = p["target"].get<std::int64_t>();
        if (rawTarget >= 0 && rawTarget <= 3) target = static_cast<int>(rawTarget);
      }
      const std::string folded = [&name] { std::string v = name; std::transform(v.begin(), v.end(), v.begin(),
          [](unsigned char c) { return static_cast<char>(std::tolower(c)); }); return v; }();
      if (name.find_first_not_of(" \t\r\n") == std::string::npos || !std::isfinite(cut) || cut <= 0.0 ||
          !std::isfinite(fill) || fill <= 0.0 || !std::isfinite(value) || !std::isfinite(grade) ||
          target < 0 || target > 3 || (target == 1 && value <= 0.0) ||
          (target == static_cast<int>(CadGradingDefinition::Target::Surface) &&
           p["targetSurfaceId"].get<std::uint64_t>() == 0) ||
          std::find(names.begin(), names.end(), folded) != names.end()) {
        log.push_back("Invalid grading preset in drawing.");
        return false;
      }
      names.push_back(folded);
    }
  }
  if (doc.contains("featureLineInfo") && doc["featureLineInfo"].is_array()) {
    for (const auto& info : doc["featureLineInfo"]) {
      if (!info.is_object() || !info.contains("grading") || !info["grading"].is_object()) continue;
      const auto& grading = info["grading"];
      if (!grading.contains("target")) continue; // legacy REQ-398/997 definition means Surface
      if (!grading["target"].is_number_integer() ||
          (grading.contains("targetValue") && !grading["targetValue"].is_number()) ||
          (grading.contains("distanceGradePercent") && !grading["distanceGradePercent"].is_number())) {
        log.push_back("Invalid grading target in drawing.");
        return false;
      }
      int target = -1;
      if (grading["target"].is_number_unsigned()) {
        const auto raw = grading["target"].get<std::uint64_t>();
        if (raw <= 3) target = static_cast<int>(raw);
      } else {
        const auto raw = grading["target"].get<std::int64_t>();
        if (raw >= 0 && raw <= 3) target = static_cast<int>(raw);
      }
      if (target != static_cast<int>(CadGradingDefinition::Target::Surface) &&
          !grading.contains("targetValue")) {
        log.push_back("Invalid grading target in drawing.");
        return false;
      }
      if (target == static_cast<int>(CadGradingDefinition::Target::Distance) &&
          !grading.contains("distanceGradePercent")) {
        log.push_back("Invalid grading target in drawing.");
        return false;
      }
      const double value = grading.value("targetValue", 0.0);
      const double percent = grading.value("distanceGradePercent", 0.0);
      if (target < 0 || target > 3 || !std::isfinite(value) || !std::isfinite(percent) ||
          (target == static_cast<int>(CadGradingDefinition::Target::Distance) && value <= 0.0)) {
        log.push_back("Invalid grading target in drawing.");
        return false;
      }
    }
  }
  std::vector<std::uint64_t> gradingIds;
  if (doc.contains("surfaces") && doc["surfaces"].is_array()) {
    for (const auto& surface : doc["surfaces"]) {
      if (!surface.is_object() || !surface.contains("gradingMembers")) continue;
      if (surface.contains("gradingOptimize")) {
        const auto& g = surface["gradingOptimize"];
        const auto positive = [&g](const char* key, bool allowZero) {
          if (!g.contains(key)) return true;
          if (!g[key].is_number()) return false;
          const double v = g[key].get<double>();
          return std::isfinite(v) && (allowZero ? v >= 0.0 : v > 0.0);
        };
        if (!g.is_object() || !positive("toleranceFt3", false) || !positive("pondingMinDepthFt", true) ||
            !positive("searchSeconds", false) || !positive("drainageSpacingFt", false) ||
            !positive("drainageSmoothness", true) ||
            (g.contains("drainageSmoothness") && g["drainageSmoothness"].get<double>() > 1.0) ||
            (g.contains("rigid") && !g["rigid"].is_boolean()) ||
            (g.contains("drainage") && !g["drainage"].is_boolean())) {
          log.push_back("Invalid grading optimization settings in drawing.");
          return false;
        }
      }
      const auto& members = surface["gradingMembers"];
      if (!members.is_array()) {
        log.push_back("Invalid grading group membership in drawing.");
        return false;
      }
      for (const auto& row : members) {
        if (!row.is_object() || !row.contains("gradingId") || !row["gradingId"].is_number_unsigned() ||
            row["gradingId"].get<std::uint64_t>() == 0 || !row.contains("strips") ||
            !row["strips"].is_array() || row["strips"].empty()) {
          log.push_back("Invalid grading group member in drawing.");
          return false;
        }
        if (row.contains("infill") && !row["infill"].is_boolean()) {
          log.push_back("Invalid grading group member in drawing.");
          return false;
        }
        if (row.contains("spots")) {
          const auto& spots = row["spots"];
          if (!row.value("infill", false) || !spots.is_array() || spots.size() % 3 != 0 ||
              !std::all_of(spots.begin(), spots.end(), [](const json& v) {
                return v.is_number() && std::isfinite(v.get<double>());
              })) {
            log.push_back("Invalid grading spot elevations in drawing.");
            return false;
          }
        }
        if (row.contains("outlets")) {
          const auto& outlets = row["outlets"];
          if (!row.value("infill", false) || !outlets.is_array() ||
              !std::all_of(outlets.begin(), outlets.end(), [](const json& outlet) {
                return outlet.is_array() && outlet.size() == 4 &&
                       std::all_of(outlet.begin(), outlet.end(), [](const json& v) {
                         return v.is_number() && std::isfinite(v.get<double>());
                       });
              })) {
            log.push_back("Invalid grading outlets in drawing.");
            return false;
          }
        }
        if (row.contains("breaklines") || row.contains("breaklineIds") || row.contains("valleyLines")) {
          const json* lines = row.contains("breaklines") ? &row["breaklines"] : nullptr;
          const json* ids = row.contains("breaklineIds") ? &row["breaklineIds"] : nullptr;
          const bool ok =
              row.value("infill", false) && lines && ids && lines->is_array() && ids->is_array() &&
              lines->size() == ids->size() &&
              (!row.contains("valleyLines") ||
               (row["valleyLines"].is_number_unsigned() && row["valleyLines"].get<size_t>() <= ids->size())) &&
              std::all_of(ids->begin(), ids->end(), [](const json& v) { return v.is_number_unsigned(); }) &&
              std::all_of(lines->begin(), lines->end(), [](const json& line) {
                return line.is_array() && line.size() >= 6 && line.size() % 3 == 0 &&
                       std::all_of(line.begin(), line.end(), [](const json& v) {
                         return v.is_number() && std::isfinite(v.get<double>());
                       });
              });
          if (!ok) {
            log.push_back("Invalid grading ridge or valley lines in drawing.");
            return false;
          }
        }
        CadGradingGroupMember::Mode mode{};
        CadGradingGroupMember::Edge edge{};
        const auto knownWord = [&row](const char* key, const auto& parse) {
          return !row.contains(key) || (row[key].is_string() && parse(row[key].get<std::string>()));
        };
        if (!knownWord("mode", [&](const std::string& w) { return ParseGradingModeWord(w, &mode); }) ||
            !knownWord("edge", [&](const std::string& w) { return ParseGradingEdgeWord(w, &edge); })) {
          log.push_back("Invalid grading group member mode or edge in drawing.");
          return false;
        }
        const auto id = row["gradingId"].get<std::uint64_t>();
        if (std::find(gradingIds.begin(), gradingIds.end(), id) != gradingIds.end()) {
          log.push_back("A grading belongs to more than one group or occurs twice in its group.");
          return false;
        }
        gradingIds.push_back(id);
        for (const auto& strip : row["strips"]) {
          const bool infill = row.value("infill", false);
          if (!strip.is_array() ||
              (infill ? (strip.size() < 9 || strip.size() % 3 != 0) : strip.size() != 12) ||
              !std::all_of(strip.begin(), strip.end(), [](const json& v) {
                return v.is_number() && std::isfinite(v.get<double>());
              })) {
            log.push_back("Invalid baked grading strip in drawing.");
            return false;
          }
        }
      }
    }
  }

  if (!doc.contains("lineVerts") || !doc["lineVerts"].is_array()) {
    log.push_back("internal document payload: missing document.lineVerts array.");
    return false;
  }
  const auto& lv = doc["lineVerts"];
  if (lv.size() % 6 != 0) {
    log.push_back("internal document payload: lineVerts length must be a multiple of 6.");
    return false;
  }
  const size_t nLineSeg = lv.size() / 6;
  if (!doc.contains("lineAttrs") || !doc["lineAttrs"].is_array() || doc["lineAttrs"].size() != nLineSeg) {
    log.push_back("internal document payload: lineAttrs count must match line segment count.");
    return false;
  }
  if (!doc.contains("circles") || !doc["circles"].is_array() || doc["circles"].size() % 3 != 0) {
    log.push_back("internal document payload: circles array length must be a multiple of 3.");
    return false;
  }
  const size_t nCirc = doc["circles"].size() / 3;
  if (!doc.contains("circleAttrs") || !doc["circleAttrs"].is_array() || doc["circleAttrs"].size() != nCirc) {
    log.push_back("internal document payload: circleAttrs count must match circles.");
    return false;
  }
  if (!doc.contains("arcs") || !doc["arcs"].is_array()) {
    log.push_back("internal document payload: missing arcs array.");
    return false;
  }
  const size_t nArc = doc["arcs"].size();
  if (!doc.contains("arcAttrs") || !doc["arcAttrs"].is_array() || doc["arcAttrs"].size() != nArc) {
    log.push_back("internal document payload: arcAttrs count must match arcs.");
    return false;
  }
  if (!doc.contains("ellipses") || !doc["ellipses"].is_array()) {
    log.push_back("internal document payload: missing ellipses array.");
    return false;
  }
  const size_t nEll = doc["ellipses"].size();
  if (!doc.contains("ellAttrs") || !doc["ellAttrs"].is_array() || doc["ellAttrs"].size() != nEll) {
    log.push_back("internal document payload: ellAttrs count must match ellipses.");
    return false;
  }
  if (!doc.contains("polylineOffsets") || !doc["polylineOffsets"].is_array()) {
    log.push_back("internal document payload: missing polylineOffsets.");
    return false;
  }
  if (!doc.contains("polylineVerts") || !doc["polylineVerts"].is_array()) {
    log.push_back("internal document payload: missing polylineVerts.");
    return false;
  }
  const auto& po = doc["polylineOffsets"];
  const auto& pv = doc["polylineVerts"];
  if (pv.size() % 3 != 0) {
    log.push_back("internal document payload: polylineVerts length must be a multiple of 3.");
    return false;
  }
  // Zero polylines: empty offset table (matches save when there are no polylines).
  if (po.empty()) {
    if (!pv.empty()) {
      log.push_back("internal document payload: polylineVerts must be empty when polylineOffsets is empty.");
      return false;
    }
  } else if (po.size() == 1) {
    log.push_back("internal document payload: polylineOffsets invalid (expected empty or at least two entries).");
    return false;
  } else {
    for (size_t i = 0; i < po.size(); ++i) {
      if (!po[i].is_number_integer()) {
        log.push_back("internal document payload: polylineOffsets must be integers.");
        return false;
      }
    }
    for (size_t i = 1; i < po.size(); ++i) {
      if (po[i].get<int>() < po[i - 1].get<int>()) {
        log.push_back("internal document payload: polylineOffsets must be non-decreasing.");
        return false;
      }
    }
    const int lastOff = po.back().get<int>();
    if (lastOff < 0 || static_cast<size_t>(lastOff) * 3 > pv.size()) {
      log.push_back("internal document payload: polylineVerts too short for polylineOffsets.");
      return false;
    }
  }
  const size_t nPoly = po.size() >= 2 ? po.size() - 1 : 0;
  if (!doc.contains("polylineClosed") || !doc["polylineClosed"].is_array() ||
      doc["polylineClosed"].size() != nPoly) {
    log.push_back("internal document payload: polylineClosed length must match polyline count.");
    return false;
  }
  if (!doc.contains("polylineAttrs") || !doc["polylineAttrs"].is_array() ||
      doc["polylineAttrs"].size() != nPoly) {
    log.push_back("internal document payload: polylineAttrs length must match polyline count.");
    return false;
  }
  // REQ-316 / ADR-047: optional; when present it is one bulge per vertex (pv.size() / 3).
  if (doc.contains("polylineVertsBulge")) {
    if (!doc["polylineVertsBulge"].is_array() || doc["polylineVertsBulge"].size() != pv.size() / 3) {
      log.push_back("internal document payload: polylineVertsBulge length must be one entry per polyline vertex.");
      return false;
    }
  }
  if (!doc.contains("annotations") || !doc["annotations"].is_array()) {
    log.push_back("internal document payload: missing annotations array.");
    return false;
  }
  const size_t nAnn = doc["annotations"].size();
  if (!doc.contains("annotationAttrs") || !doc["annotationAttrs"].is_array() ||
      doc["annotationAttrs"].size() != nAnn) {
    log.push_back("internal document payload: annotationAttrs count must match annotations.");
    return false;
  }
  return true;
}

void ApplyDrawingDisplayFromJson(DrawingDisplaySettings& display, const json& s) {
  if (!s.is_object())
    return;
  auto num = [](const json& j, const char* k, float* out, bool positiveOnly = false) {
    if (!j.contains(k) || !j[k].is_number())
      return;
    const double raw = j[k].get<double>();
    if (!std::isfinite(raw))
      return;
    const float v = static_cast<float>(raw);
    if (!std::isfinite(v) || (positiveOnly && v <= 0.f))
      return;
    *out = v;
  };
  auto b = [](const json& j, const char* k, bool* out) {
    if (j.contains(k) && j[k].is_boolean())
      *out = j[k].get<bool>();
  };

  num(s, "surveyPointCrossSpanPlottedInches", &display.surveyPointCrossSpanPlottedInches, true);
  b(s, "surveyPointShowIdInViewport", &display.surveyPointShowIdInViewport);
  num(s, "surveyPointLabelPlottedHeightInches", &display.surveyPointLabelPlottedHeightInches, true);
  num(s, "surveyLabelOffsetEastPlottedIn", &display.surveyLabelOffsetEastPlottedIn);
  num(s, "surveyLabelOffsetNorthPlottedIn", &display.surveyLabelOffsetNorthPlottedIn);
  num(s, "surveyLabelBoxWidthPlottedIn", &display.surveyLabelBoxWidthPlottedIn, true);
  num(s, "surveyLabelBoxHeightPlottedIn", &display.surveyLabelBoxHeightPlottedIn, true);
  num(s, "surveyLabelLeaderArrowPx", &display.surveyLabelLeaderArrowPx, true);
  if (s.contains("surveyLabelTemplates") && s["surveyLabelTemplates"].is_object())
    display.surveyLabelTemplates = SurveyLabelTemplatesFromJson(s["surveyLabelTemplates"]);

  // Visual style (REQ-064). Read through a range check rather than a raw cast: an out-of-range or
  // hand-edited value must land on the default style, not on an enum value that does not exist.
  if (s.contains("viewportVisualStyle") && s["viewportVisualStyle"].is_number_integer()) {
    const std::int64_t vsRaw = s["viewportVisualStyle"].get<std::int64_t>();
    display.viewportVisualStyle = (vsRaw >= 0 && vsRaw <= static_cast<std::int64_t>(VisualStyle::Shaded))
                                 ? static_cast<VisualStyle>(vsRaw)
                                 : VisualStyle::Wireframe2D;
  }

  // ISOLINES (REQ-313 as amended). Clamped on read, so a hand-edited file cannot ask for a wireframe
  // dense enough to cost the frame budget, and an absent key keeps the default rather than zero -
  // which would silently strip every curved solid back to its edges.
  if (s.contains("viewportSolidIsolines") && s["viewportSolidIsolines"].is_number_integer()) {
    const std::int64_t isoRaw = s["viewportSolidIsolines"].get<std::int64_t>();
    display.viewportSolidIsolines = static_cast<int>(
        std::clamp<std::int64_t>(isoRaw, 0, static_cast<std::int64_t>(kSolidMaxIsolines)));
  }
}

#include "GsDocumentJsonRead.inl"

} // namespace

std::string DrawingSettingsToJsonText(const DrawingSettings& ds) { return DrawingSettingsToJson(ds).dump(); }

std::string AlignmentCheckSetsToJsonText(const std::vector<alignment::AlignmentCheckSet>& sets) {
  json out = json::array();
  for (const alignment::AlignmentCheckSet& s : sets) out.push_back(CheckSetToJson(s));
  return out.dump(2);
}

bool AlignmentCheckSetsFromJsonText(const std::string& jsonText, std::vector<alignment::AlignmentCheckSet>* out,
                                    std::string* err) {
  assert(out != nullptr);
  assert(jsonText.size() < (std::size_t{1} << 30));
  const json parsed = json::parse(jsonText, nullptr, false);
  if (parsed.is_discarded() || !parsed.is_array()) {
    if (err != nullptr) *err = "the file is not a JSON list of check sets";
    return false;
  }
  out->clear();
  for (const json& o : parsed) {
    alignment::AlignmentCheckSet s;
    if (CheckSetFromJson(o, &s)) out->push_back(std::move(s));
  }
  return true;
}

bool DrawingSettingsFromJsonText(const std::string& jsonText, DrawingSettings* out) {
  const json o = json::parse(jsonText, nullptr, false);
  if (!o.is_object())
    return false;
  *out = DrawingSettings{};
  std::vector<std::string> ignored;  // a project default holds no captured tiles worth reporting
  DrawingSettingsFromJson(o, *out, ignored);
  return true;
}

std::string SerializeGoSurveyJson(const AppCommandState& st, bool preserveNativeDwgObjects) {
  json root = BuildRoot(st);
  if (preserveNativeDwgObjects && !st.drawing.sourceDrawing.skippedClasses.empty())
    root["document"]["sourceDwgSkippedClasses"] = st.drawing.sourceDrawing.skippedClasses;
  return root.dump(2);
}

bool SaveGoSurveyTemplateFile(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log) {
  if (!pathUtf8 || !pathUtf8[0]) {
    log.push_back("Save .gst: empty path.");
    return false;
  }
  try {
    json root = BuildRoot(st);
    json& doc = root["document"];
    // Strip non-linework drawing content from the reusable template.
    for (const char* key : {
             "annotations",
             "annotationAttrs", "tables", "tableAttrs", "positionMarkers", "positionMarkerAttrs", "multileaders",
             "multileaderAttrs", "cadPoints", "cadPointAttrs", "blockRefs", "blockRefAttrs", "filledRegions",
             "filledRegionAttrs", "meshes", "meshAttrs", "pointClouds",
             "pointCloudAttrs", "solids", "solidAttrs", "pipeRuns", "pipeRunAttrs", "pipingSystems", "alignments", "viewFrameGroups", "sampleLines", "designProfiles", "surfaceProfiles", "surfaces",
             "surfaceAttrs", "surveyPoints", "pointLooks", "modelImages", "pdfAttachments", "blockFavorites", "blockRecent"})
      doc[key] = json::array();
    // Captured map tiles are source-drawing imagery, not reusable template settings.
    if (doc.contains("drawingSettings") && doc["drawingSettings"].is_object())
      doc["drawingSettings"].erase("capturedAreas");
    // Keep named views and named UCS definitions as reusable drawing standards.
    if (doc.contains("view") && doc["view"].is_object()) {
      json reusableViews = json::object();
      if (doc["view"].contains("namedViews")) reusableViews["namedViews"] = doc["view"]["namedViews"];
      if (doc["view"].contains("namedUcs")) reusableViews["namedUcs"] = doc["view"]["namedUcs"];
      doc["view"] = std::move(reusableViews);
    } else {
      doc.erase("view");
    }
    // Block definitions are limited to dependencies of paper-space border inserts and point-style markers.
    std::set<std::string> neededBlocks;
    auto collectBlock = [&](const json& value, const char* field) {
      if (value.is_object() && value.contains(field) && value[field].is_string())
        neededBlocks.insert(value[field].get<std::string>());
    };
    if (doc.contains("surveyPointStyles") && doc["surveyPointStyles"].is_array())
      for (const auto& style : doc["surveyPointStyles"]) collectBlock(style, "markerBlockName");
    if (doc.contains("paperLayouts") && doc["paperLayouts"].is_array())
      for (const auto& layout : doc["paperLayouts"])
        if (layout.contains("paperBlockRefs") && layout["paperBlockRefs"].is_array())
          for (const auto& ref : layout["paperBlockRefs"]) collectBlock(ref, "defName");
    if (doc.contains("blockDefs") && doc["blockDefs"].is_array()) {
      json defs = doc["blockDefs"];
      json kept = json::array();
      const auto isNeededBlock = [&](const std::string& candidate) {
        return std::any_of(neededBlocks.begin(), neededBlocks.end(), [&](const std::string& needed) {
          return CadBlockEqCi(candidate, needed);
        });
      };
      bool changed = true;
      while (changed) {
        changed = false;
        for (const auto& def : defs) {
          if (!def.is_object() || !def.contains("name") || !def["name"].is_string()) continue;
          const std::string name = def["name"].get<std::string>();
          if (!isNeededBlock(name)) continue;
          bool already = false;
          for (const auto& prior : kept)
            if (prior.is_object() && CadBlockEqCi(prior.value("name", std::string{}), name)) {
              already = true;
              break;
            }
          if (already) continue;
          kept.push_back(def);
          changed = true;
          if (def.contains("content") && def["content"].is_object() &&
              def["content"].contains("nested") && def["content"]["nested"].is_array())
            for (const auto& nested : def["content"]["nested"]) collectBlock(nested, "defName");
        }
      }
      doc["blockDefs"] = std::move(kept);
    }
    if (doc.contains("paperLayouts") && doc["paperLayouts"].is_array()) {
      for (json& layout : doc["paperLayouts"]) {
        for (const char* key : {
                 "paperTexts", "paperTextAttrs", "paperImages", "paperImageAttrs", "paperFilledRegions",
                 "paperFilledRegionAttrs", "paperPoints", "paperPointAttrs", "paperMultileaders",
                 "paperMultileaderAttrs", "paperTables", "paperTableAttrs"})
          layout[key] = json::array();
      }
    }
    std::ofstream f(std::filesystem::path(pathUtf8), std::ios::binary);
    if (!f) {
      log.push_back(std::string("Could not open for write: ") + pathUtf8);
      return false;
    }
    f << root.dump(2);
    if (!f) {
      log.push_back(std::string("Could not finish writing template: ") + pathUtf8);
      return false;
    }
    log.push_back(std::string("Saved GoSurvey template (.gst): ") + pathUtf8);
    return true;
  } catch (const std::exception& e) {
    log.push_back(std::string("Save .gst failed: ") + e.what());
    return false;
  }
}

bool LoadGoSurveyFromJsonUtf8(AppCommandState& st, std::string_view jsonUtf8, std::vector<std::string>& log,
                             bool* hasPdfPlacements) {
  json root;
  try {
    root = json::parse(std::string(jsonUtf8));
  } catch (const std::exception& e) {
    log.push_back(std::string("Parse GoSurvey document failed: ") + e.what());
    return false;
  }
  if (!root.is_object() || !root.contains("format") || root["format"] != "gosurvey") {
    log.push_back("internal document payload: not a GoSurvey file (missing format \"gosurvey\").");
    return false;
  }
  // REQ-079 / ADR-030: accept any version at or below this build's, migrating older documents
  // forward. This used to be `!= kGsFormatVersion`, which meant bumping the version would have
  // made every existing drawing unopenable — the reason the field sat at 1 while eleven changes
  // were routed around it via the tolerant-key pattern.
  if (!root.contains("version") || !root["version"].is_number_integer()) {
    log.push_back("internal document payload: missing or malformed format version.");
    return false;
  }
  if (!root.contains("document") || !root["document"].is_object()) {
    log.push_back("internal document payload: missing document object.");
    return false;
  }
  {
    const int   fileVersion = root["version"].get<int>();
    std::string migrateErr;
    // Migration happens in memory, on the parsed tree, BEFORE the typed loader runs. The file on
    // disk is untouched until the user saves (ADR-030 (3)).
    if (!MigrateGsDocument(root["document"], fileVersion, kGsFormatVersion, log, migrateErr)) {
      log.push_back("internal document payload: " + migrateErr);
      return false;
    }
  }
  const json& doc = root["document"];
  if (!ValidateDocumentJson(doc, log))
    return false;

  try {
    ResetCadToolStateToIdle(st);
    CloseMtextRichEditorUi(st);
    st.mtextRichEditorBuf.clear();
    ClearCadGeometry(st);
    st.drawing.surveyPoints.clear();
    st.surveyPointIdBuffers.clear();
    st.selectedSurveyPointIndices.clear();
    st.drawing.drawingLayerTable.clear();
    st.drawing.textStyles.clear();

    ApplyDocumentFromJson(st, doc, log);

    // Legacy payloads also carried user preferences. Read only drawing-owned fields.
    st.drawing.display = DrawingDisplaySettings{};
    if (const auto settings = root.find("settings"); settings != root.end())
      ApplyDrawingDisplayFromJson(st.drawing.display, *settings);

    if (!st.drawing.annotationScales.empty() &&
        (st.currentAnnotationScaleIndex < 0 ||
         st.currentAnnotationScaleIndex >= static_cast<int>(st.drawing.annotationScales.size())))
      SyncCurrentAnnotationScaleIndex(st);

    EnsureAttrCounts(st);
    SyncDrawingLayerTableWithGeometry(st);
    RepositionAllSurveyPointLabels(st);
    int recreated = 0;
    for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
      auto& point = st.drawing.surveyPoints[i];
      if (point.labelSuppressed) {
        if (point.labelMtextAnnId != 0) EnsureSurveyPointLabelMtext(st, i, &log);
        continue;
      }
      if (FindSurveyLabelAnnIndex(st, point) >= 0) continue;
      if (point.labelStyle == SurveyPointLabelStyle::None) {
        // Older Civil conversions could retain a visible named style with no generated label.
        const auto& styles = st.drawing.surveyPointLabelStyles;
        if (std::any_of(styles.begin(), styles.end(), [&](const auto& style) {
              return style.name == point.labelStyleName && !style.civilTextContents.empty();
            }))
          point.labelStyle = ResolveSurveyPointLabelStyle(point, st.drawing.surveyPointStyles,
                                                         st.drawing.surveyPointLabelStyles);
      }
      if (point.labelStyle != SurveyPointLabelStyle::None) {
        EnsureSurveyPointLabelMtext(st, i, &log);
        ++recreated;
      }
    }
    // Loud on purpose (REQ-201): a point whose label link did not survive the load gets a *new*
    // label, and if the old one is still in the drawing the user sees two. Silence here is what
    // makes that look like a rendering bug instead of a link that failed to resolve.
    if (recreated > 0)
      log.push_back("Recreated " + std::to_string(recreated) +
                    " survey-point label(s) whose link did not resolve on load.");
    RepositionAllSurveyPointLabels(st);
    BumpCadGpuCache(st);
    if (hasPdfPlacements) *hasPdfPlacements = doc.contains("pdfAttachments");
    log.push_back("Opened GoSurvey document.");
    return true;
  } catch (const std::exception& e) {
    log.push_back(std::string("Load GoSurvey document failed: ") + e.what());
    return false;
  }
}

bool LoadGoSurveyTemplateFile(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log) {
  if (!pathUtf8 || !pathUtf8[0]) {
    log.push_back("Open .gst: empty path.");
    return false;
  }
  std::ifstream f(std::filesystem::path(pathUtf8), std::ios::binary);
  if (!f) {
    log.push_back(std::string("Could not open: ") + pathUtf8);
    return false;
  }
  const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (!LoadGoSurveyFromJsonUtf8(st, bytes, log))
    return false;
  log.push_back(std::string("Opened GoSurvey template (.gst): ") + pathUtf8);
  return true;
}
