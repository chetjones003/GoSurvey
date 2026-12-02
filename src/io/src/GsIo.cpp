#include "GsIo.hpp"
#include "LinetypeIo.hpp"
#include "GsAnnotationJson.hpp"
#include "GoSurvey/IO/PdfPlacementJson.hpp"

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

#include <algorithm>
#include <array>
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
    for (float b : c.userPolylineVertsBulge)
      if (b != 0.0f) { anyBulge = true; break; }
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
    c.userCircleNormals = o["circleNormals"].get<std::vector<float>>();   // REQ-312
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
    c.userPolylineVertsBulge = o["polyVertsBulge"].get<std::vector<float>>();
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
      a.localX = aj.value("localX", 0.f);
      a.localY = aj.value("localY", 0.f);
      a.localZ = aj.value("localZ", 0.f);
      a.height = aj.value("height", 0.125f);
      a.rotationRad = aj.value("rotationRad", 0.f);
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
      p.value = pj.value("value", 0.f);
      d.parameters.push_back(std::move(p));
    }
  }
  if (o.contains("actions") && o["actions"].is_array()) {
    for (const auto& aj : o["actions"]) {
      CadBlockAction a;
      a.kind = static_cast<CadBlockActionKind>(aj.value("kind", 0));
      a.paramName = aj.value("paramName", "");
      a.originX = aj.value("originX", 0.f);
      a.originY = aj.value("originY", 0.f);
      a.dirX = aj.value("dirX", 1.f);
      a.dirY = aj.value("dirY", 0.f);
      a.threshold = aj.value("threshold", 0.f);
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
      c.x = cj.value("x", 0.f);
      c.y = cj.value("y", 0.f);
      c.z = cj.value("z", 0.f);
      c.nx = cj.value("nx", 0.f);
      c.ny = cj.value("ny", 0.f);
      c.nz = cj.value("nz", 1.f);
      c.nominalSize = cj.value("nominalSize", "");
      c.role = ParseCadBlockConnectionRole(cj.value("role", std::string()));
      c.compatibilityTag = cj.value("compatibilityTag", "");
      c.engagementLength = cj.value("engagementLength", 0.f);
      if (cj.contains("modes") && cj["modes"].is_array()) {
        for (const auto& mj : cj["modes"]) {
          CadBlockConnectionMode m;
          m.name = mj.value("name", "");
          m.target = ParseCadConnectionModeTarget(mj.value("target", std::string()));
          m.role = ParseCadBlockConnectionRole(mj.value("role", std::string()));
          m.compatibilityTag = mj.value("compatibilityTag", "");
          m.engagementLength = mj.value("engagementLength", 0.f);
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
        v.localX = e["at"][0].get<float>();
        v.localY = e["at"][1].get<float>();
        v.localZ = e["at"][2].get<float>();
        v.height = e["at"][3].get<float>();
        v.rotationRad = e["at"][4].get<float>();
        v.nx = e["at"][5].get<float>();
        v.ny = e["at"][6].get<float>();
        v.nz = e["at"][7].get<float>();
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
      p.value = e.value("value", 0.f);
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
  if (a.z != 0.f)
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
  if (e.z != 0.f)  // additive, omitted when flat — see CadArcToJson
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

json BuildRoot(const AppCommandState& st) {
  json root;
  root["format"] = "gosurvey";
  root["version"] = kGsFormatVersion;

  json doc;
  doc["worldDocumentOriginX"] = st.drawing.worldDocumentOriginX;
  {  // REQ-483.4: written only when it differs from the default, so legacy drawings save unchanged
    const alignment::StationFormat& sf = st.drawing.alignmentStationFormat;
    const alignment::StationFormat def{};
    if (sf.delimiter != def.delimiter || sf.digitsRight != def.digitsRight || sf.decimals != def.decimals ||
        sf.prefix != def.prefix || sf.suffix != def.suffix)
      doc["stationFormat"] = {{"delimiter", sf.delimiter == '\0' ? std::string() : std::string(1, sf.delimiter)},
                              {"digits", sf.digitsRight},
                              {"decimals", sf.decimals},
                              {"prefix", sf.prefix},
                              {"suffix", sf.suffix}};
  }
  doc["worldDocumentOriginY"] = st.drawing.worldDocumentOriginY;
  // The section plane (REQ-343 amended, GitHub issue #479 acceptance 8). Additive: a reader that
  // does not know the key ignores it, and a file saved before this loads with the clip off — the
  // same "legacy file loads unchanged" rule every other additive section here follows (ADR-020
  // (d)), so no kGsFormatVersion bump. Local coordinates, like every other frame in this file.
  //
  // Gated on `viewportSectionClipFrameValid`, NOT just `viewportSectionClip` — REQ-341's
  // `SECTIONCLIP` (aimed from the active UCS, no face) stays the view state it always was and is
  // still NEVER written to `internal document payload`, exactly like it is never undo-tracked (see
  // `CaptureGeometrySnapshot`'s comment, ADR-059 (i)). Without this gate a plain `SECTIONCLIP ON`
  // with no `SECTIONPLANE` ever placed would start round-tripping through save/reopen, which REQ-341
  // explicitly rules out.
  if (st.viewportSectionClip && st.viewportSectionClipFrameValid) {
    json sp;
    sp["active"] = true;
    sp["frameValid"] = true;
    sp["frame"] = UcsFrameToJson(st.viewportSectionClipFrame);
    sp["offset"] = st.viewportSectionClipOffset;
    sp["flip"] = st.viewportSectionClipFlip;
    if (st.viewportSectionClipExtent.valid) {
      json ext;
      ext["cu"] = st.viewportSectionClipExtent.cu;
      ext["cv"] = st.viewportSectionClipExtent.cv;
      ext["halfU"] = st.viewportSectionClipExtent.halfU;
      ext["halfV"] = st.viewportSectionClipExtent.halfV;
      sp["extent"] = std::move(ext);
    }
    doc["sectionPlane"] = std::move(sp);
  }
  // REQ-076: the id counter is saved so ids are not reused across a save/load, which is what makes a
  // stored reference safe over a file's whole life rather than only within one session.
  doc["nextEntityId"] = st.nextEntityId;
  // Named point groups (REQ-067). Additive section — a reader that does not know it ignores it, and
  // a file without it loads with no groups. Rules only: membership is resolved from the current
  // points on demand, so persisting a member list would only let it go stale.
  {
    json groups = json::array();
    for (const PointGroup& g : st.drawing.pointGroups) {
      json o;
      o["name"] = g.name;
      o["idRanges"] = g.rule.idRangesText;
      o["descriptionMatch"] = g.rule.descriptionMatch;
      o["rawDescriptionMatch"] = g.rule.rawDescriptionMatch;
      o["explicitIds"] = g.rule.explicitIds;
      o["pointStyleName"] = g.pointStyleName;
      o["labelStyleName"] = g.labelStyleName;
      o["displayPriority"] = g.displayPriority;
      o["pointStyleOverride"] = g.pointStyleOverride;
      o["labelStyleOverride"] = g.labelStyleOverride;
      groups.push_back(std::move(o));
    }
    doc["pointGroups"] = std::move(groups);
  }
  doc["modelUnitsPerPlottedInch"] = st.drawing.modelUnitsPerPlottedInch;
  doc["drawingInsUnits"] = st.drawing.drawingInsUnits;
  doc["drawingSettings"] = DrawingSettingsToJson(st.drawing.drawingSettings);  // REQ-357; additive: absent opens with the defaults
  doc["defaultPlottedTextHeightInches"] = st.drawing.defaultPlottedTextHeightInches;
  doc["currentLayer"] = st.drawing.currentLayer;
  doc["currentColor"] = st.drawing.currentColor;  // REQ-356; additive, older readers ignore it
  // Named text styles (REQ-044). Additive — older readers ignore it; no kGsFormatVersion bump.
  doc["activeTextStyleName"] = st.drawing.activeTextStyleName;
  {
    json styles = json::array();
    for (const TextStyle& s : st.drawing.textStyles) {
      json o;
      o["name"] = s.name;
      if (!s.fontFamily.empty()) o["fontFamily"] = s.fontFamily;
      o["heightInches"] = s.heightInches;
      if (!s.props.empty()) o["props"] = s.props;
      o["widthFactor"] = s.widthFactor;
      if (s.obliqueDeg != 0.f) o["obliqueDeg"] = s.obliqueDeg;
      if (s.bold)   o["bold"] = true;
      if (s.italic) o["italic"] = true;
      styles.push_back(std::move(o));
    }
    doc["textStyles"] = std::move(styles);
  }
  // Named surface styles (REQ-070 / ADR-036 (d)). Additive, no kGsFormatVersion bump — ADR-020 (d),
  // the same rule the mesh and surface sections follow.
  //
  // **Written only when the table holds more than the untouched default**, so a drawing with no
  // surfaces — or one whose surfaces all use an unedited "Standard" — still serialises byte for byte
  // as it did before this section existed. Resave idempotence is what BUG-015 and BUG-019 were both
  // made of, and a section that appears on every file the moment it is opened is exactly that defect.
  {
    const bool onlyUntouchedStandard =
        st.drawing.surfaceStyles.size() == 1 && st.drawing.surfaceStyles[0] == SurfaceStyles::StandardSurfaceStyle();
    if (!st.drawing.surfaceStyles.empty() && !onlyUntouchedStandard) {
      const auto componentToJson = [](const SurfaceComponentStyle& c) {
        json o;
        o["visible"] = c.visible;
        o["color"] = c.color;
        o["linetype"] = c.linetype;
        o["lineweightMm"] = c.lineweightMm;
        return o;
      };
      const auto bandsToJson = [](const std::vector<SurfaceBand>& bands) {
        json a = json::array();
        for (const SurfaceBand& b : bands) {
          json o;
          o["upperBound"] = b.upperBound;
          o["color"] = b.color;
          a.push_back(std::move(o));
        }
        return a;
      };
      json styles = json::array();
      for (const SurfaceStyle& s : st.drawing.surfaceStyles) {
        json o;
        o["name"] = s.name;
        o["triangles"] = componentToJson(s.triangles);
        o["border"] = componentToJson(s.border);
        o["majorContour"] = componentToJson(s.majorContour);
        o["minorContour"] = componentToJson(s.minorContour);
        o["points"] = componentToJson(s.points);
        o["minorIntervalFt"] = s.minorIntervalFt;
        o["majorIntervalFt"] = s.majorIntervalFt;
        // REQ-072 analysis (ADR-036 (g)). Written only when the style actually carries some, so a
        // drawing saved before REQ-072 existed — and any style that never opens the Analysis tab —
        // still resaves byte for byte. The same rule the section around it follows, applied per
        // style: a key that appears on every file the moment it is opened is what BUG-015 and
        // BUG-019 were both made of.
        if (s.analysisMode != SurfaceAnalysisMode::None || s.slopeArrowsOn || !s.bands.empty() ||
            !s.arrowBands.empty() || !s.userContourFt.empty() || s.contourSmoothPasses != 0 ||
            s.contourLabelSpacingFt != 0.0) {
          o["analysisMode"] = static_cast<int>(s.analysisMode);
          o["slopeArrowsOn"] = s.slopeArrowsOn;
          o["bands"] = bandsToJson(s.bands);
          o["arrowBands"] = bandsToJson(s.arrowBands);
          if (!s.userContourFt.empty())
            o["userContourFt"] = s.userContourFt;
          if (s.contourSmoothPasses != 0)
            o["contourSmoothPasses"] = s.contourSmoothPasses;
          if (s.contourLabelSpacingFt != 0.0)
            o["contourLabelSpacingFt"] = s.contourLabelSpacingFt;
        }
        styles.push_back(std::move(o));
      }
      doc["surfaceStyles"] = std::move(styles);
    }
  }
  {
    const bool onlyUntouchedStandard =
        st.drawing.alignmentStyles.size() == 1 && st.drawing.alignmentStyles[0] == AlignmentStyles::StandardAlignmentStyle();
    if (!st.drawing.alignmentStyles.empty() && !onlyUntouchedStandard) {
      const auto componentToJson = [](const SurfaceComponentStyle& c) {
        json o;
        o["visible"] = c.visible;
        o["color"] = c.color;
        o["linetype"] = c.linetype;
        o["lineweightMm"] = c.lineweightMm;
        return o;
      };
      json styles = json::array();
      for (const AlignmentStyle& s : st.drawing.alignmentStyles) {
        json o;
        o["name"] = s.name;
        o["tangent"] = componentToJson(s.tangent);
        o["curve"] = componentToJson(s.curve);
        o["spiral"] = componentToJson(s.spiral);
        o["ticks"] = componentToJson(s.ticks);  // REQ-491
        o["majorTickLength"] = s.majorTickLength;
        o["minorTickLength"] = s.minorTickLength;
        o["tickSide"] = s.tickSide;
        o["markers"] = componentToJson(s.markers);
        o["markerHalfSize"] = s.markerHalfSize;
        o["arrows"] = componentToJson(s.arrows);
        o["arrowLength"] = s.arrowLength;
        o["labelsVisible"] = s.labelsVisible;
        if (!s.checkSetName.empty()) o["checkSet"] = s.checkSetName;  // REQ-502 / D-2026-11-04-b
        if (!s.codeMarkers.empty()) {  // REQ-491 per-code markers
          json markers = json::array();
          for (const AlignmentMarkerSpec& m : s.codeMarkers)
            markers.push_back({{"code", m.code}, {"shape", static_cast<int>(m.shape)}, {"halfSize", m.halfSize},
                               {"color", m.color}});
          o["codeMarkers"] = std::move(markers);
        }
        styles.push_back(std::move(o));
      }
      doc["alignmentStyles"] = std::move(styles);
    }
  }
  if (st.drawing.alignmentStyleCurrent != AlignmentStyles::kStandardName) doc["alignmentStyleCurrent"] = st.drawing.alignmentStyleCurrent;
  {
    const bool onlyUntouchedStandard =
        st.drawing.alignmentLabelSets.size() == 1 && st.drawing.alignmentLabelSets[0] == AlignmentLabelSets::StandardLabelSet();
    if (!st.drawing.alignmentLabelSets.empty() && !onlyUntouchedStandard) {
      json sets = json::array();
      for (const AlignmentLabelSet& s : st.drawing.alignmentLabelSets) {
        json o;
        o["name"] = s.name;
        o["majorStationsOn"] = s.majorStationsOn;
        o["minorStationsOn"] = s.minorStationsOn;
        o["equationsOn"] = s.equationsOn;  // REQ-492.1
        o["geometryPointsOn"] = s.geometryPointsOn;  // D-2026-11-04-c
        o["designSpeedsOn"] = s.designSpeedsOn;
        o["majorInterval"] = s.majorInterval;
        o["minorInterval"] = s.minorInterval;
        json styles;  // REQ-492.5: the label style of each item
        styles["major"] = s.majorStyle;
        styles["geometry"] = s.geometryStyle;
        styles["speeds"] = s.speedStyle;
        styles["equations"] = s.equationStyle;
        styles["segments"] = s.segmentStyle;
        styles["offsets"] = s.offsetStyle;
        o["styles"] = std::move(styles);
        if (!s.geometryCodes.empty()) o["geometryCodes"] = s.geometryCodes;  // REQ-492.1 repeated items
        if (!s.extraGeometryItems.empty()) {
          json items = json::array();
          for (const AlignmentGeometryLabelItem& item : s.extraGeometryItems)
            items.push_back({{"style", item.style}, {"codes", item.codes}});
          o["geometryItems"] = std::move(items);
        }
        if (s.profileGeometryPointsOn) o["profileGeometryPointsOn"] = true;  // REQ-492.1 placeholders
        if (s.superelevationPointsOn) o["superelevationPointsOn"] = true;
        sets.push_back(std::move(o));
      }
      doc["alignmentLabelSets"] = std::move(sets);
    }
  }
  {  // REQ-492.5: alignment label styles (omitted while only an untouched Standard exists)
    const bool onlyUntouchedStandard = st.drawing.alignmentLabelStyles.size() == 1 &&
                                       st.drawing.alignmentLabelStyles[0] == AlignmentLabelStyles::StandardLabelStyle();
    if (!st.drawing.alignmentLabelStyles.empty() && !onlyUntouchedStandard) {
      json styles = json::array();
      for (const AlignmentLabelStyle& s : st.drawing.alignmentLabelStyles) {
        json o;
        o["name"] = s.name;
        o["textStyle"] = s.textStyle;
        o["heightInches"] = s.heightInches;
        o["color"] = s.color;
        if (s.precision >= 0) o["precision"] = s.precision;  // REQ-492.5 formatting
        if (!s.prefix.empty()) o["prefix"] = s.prefix;
        if (!s.suffix.empty()) o["suffix"] = s.suffix;
        if (s.viewOriented) o["viewOriented"] = true;
        styles.push_back(std::move(o));
      }
      doc["alignmentLabelStyles"] = std::move(styles);
    }
  }
  {  // REQ-502: drawing-owned check sets (omitted when there are none)
    if (!st.drawing.alignmentCheckSets.empty()) {
      json sets = json::array();
      for (const alignment::AlignmentCheckSet& s : st.drawing.alignmentCheckSets) sets.push_back(CheckSetToJson(s));
      doc["alignmentCheckSets"] = std::move(sets);
    }
  }
  // Dimension style (issue #99). Single active style, additive, no version bump.
  {
    const DimensionStyle& ds = st.drawing.activeDimensionStyle;
    const DimensionStyle def = DimensionStyles::Default();
    const bool isDefault = (ds == def);
    if (!isDefault) {
      json o;
      o["name"] = ds.name;
      o["textSizeInches"] = ds.textSizeInches;
      if (!ds.textFont.empty()) o["textFont"] = ds.textFont;
      o["textColor"] = ds.textColor;
      o["textAlign"] = static_cast<int>(ds.textAlign);
      o["dimLineColor"] = ds.dimLineColor;
      o["dimLineType"] = ds.dimLineType;
      o["extLineColor"] = ds.extLineColor;
      o["extLineType"] = ds.extLineType;
      o["arrowSizeInches"] = ds.arrowSizeInches;
      o["arrowType"] = static_cast<int>(ds.arrowType);
      o["arrowColor"] = ds.arrowColor;
      o["unitFormat"] = static_cast<int>(ds.unitFormat);
      o["unitPrecision"] = ds.unitPrecision;
      o["unitScale"] = ds.unitScale;
      if (!ds.unitSuffix.empty()) o["unitSuffix"] = ds.unitSuffix;
      if (!ds.props.empty()) o["props"] = ds.props;
      doc["dimensionStyle"] = std::move(o);
    }
    json all = json::array();
    std::vector<DimensionStyle> styles =
        st.drawing.dimensionStyles.empty() ? DimensionStyles::DefaultStyles() : st.drawing.dimensionStyles;
    auto active = std::find_if(styles.begin(), styles.end(), [&](const DimensionStyle& style) {
      return style.name == ds.name;
    });
    if (active == styles.end())
      styles.push_back(ds);
    else
      *active = ds;
    for (const DimensionStyle& style : styles) {
      json o;
      o["name"] = style.name;
      o["textSizeInches"] = style.textSizeInches;
      o["textFont"] = style.textFont;
      o["textColor"] = style.textColor;
      o["textAlign"] = static_cast<int>(style.textAlign);
      o["dimLineColor"] = style.dimLineColor;
      o["dimLineType"] = style.dimLineType;
      o["extLineColor"] = style.extLineColor;
      o["extLineType"] = style.extLineType;
      o["arrowSizeInches"] = style.arrowSizeInches;
      o["arrowType"] = static_cast<int>(style.arrowType);
      o["arrowColor"] = style.arrowColor;
      o["unitFormat"] = static_cast<int>(style.unitFormat);
      o["unitPrecision"] = style.unitPrecision;
      o["unitScale"] = style.unitScale;
      if (!style.unitSuffix.empty()) o["unitSuffix"] = style.unitSuffix;
      if (!style.props.empty()) o["props"] = style.props;
      all.push_back(std::move(o));
    }
    doc["dimensionStyles"] = std::move(all);
  }
  {
    const MultileaderStyle& ms = st.drawing.activeMultileaderStyle;
    const MultileaderStyle def = MultileaderStyles::Default();
    if (ms != def) {
      json o;
      if (!ms.name.empty() && ms.name != "Standard")
        o["name"] = ms.name;
      if (ms.annotativeDefault)
        o["annotativeDefault"] = true;
      o["textSizeInches"] = ms.textSizeInches;
      if (!ms.textFont.empty())
        o["textFont"] = ms.textFont;
      o["arrowSizeInches"] = ms.arrowSizeInches;
      o["landingGapInches"] = ms.landingGapInches;
      if (!ms.props.empty()) o["props"] = ms.props;
      doc["multileaderStyle"] = std::move(o);
    }
    json all = json::array();
    std::vector<MultileaderStyle> named =
        st.drawing.multileaderStyles.empty() ? MultileaderStyles::DefaultStyles() : st.drawing.multileaderStyles;
    auto active = std::find_if(named.begin(), named.end(), [&](const MultileaderStyle& style) {
      return style.name == ms.name;
    });
    if (active == named.end())
      named.push_back(ms);
    else
      *active = ms;
    for (const MultileaderStyle& style : named) {
      json item;
      item["name"] = style.name;
      item["textSizeInches"] = style.textSizeInches;
      item["textFont"] = style.textFont;
      item["arrowSizeInches"] = style.arrowSizeInches;
      item["landingGapInches"] = style.landingGapInches;
      item["annotativeDefault"] = style.annotativeDefault;
      if (!style.props.empty()) item["props"] = style.props;
      all.push_back(std::move(item));
    }
    doc["multileaderStyles"] = std::move(all);
  }
  {
    json styles = json::array();
    for (const CadTableStyle& style : st.drawing.tableStyles) {
      json o;
      o["name"] = style.name;
      o["point"] = style.point;
      o["headerRow"] = style.headerRow;
      o["textHeightInches"] = style.textHeightInches;
      o["columnWidthInches"] = style.columnWidthInches;
      o["rowHeightInches"] = style.rowHeightInches;
      o["columnHeaders"] = style.columnHeaders;
      o["columnExpressions"] = style.columnExpressions;
      o["columnWidths"] = style.columnWidths;
      if (!style.props.empty()) o["props"] = style.props;
      o["title"] = style.title;
      o["civilStyleName"] = style.civilStyleName;
      o["textStyleName"] = style.textStyleName;
      o["headerTextStyleName"] = style.headerTextStyleName;
      o["titleTextStyleName"] = style.titleTextStyleName;
      o["headerTextHeightInches"] = style.headerTextHeightInches;
      o["titleTextHeightInches"] = style.titleTextHeightInches;
      if (!style.dataTextColor.empty()) o["dataTextColor"] = style.dataTextColor;
      if (!style.headerTextColor.empty()) o["headerTextColor"] = style.headerTextColor;
      if (!style.titleTextColor.empty()) o["titleTextColor"] = style.titleTextColor;
      if (!style.gridLineColor.empty()) o["gridLineColor"] = style.gridLineColor;
      if (!style.borderColor.empty()) o["borderColor"] = style.borderColor;
      json columns = json::array();
      for (CadPointTableColumn column : style.pointColumns) columns.push_back(static_cast<int>(column));
      o["pointColumns"] = std::move(columns);
      styles.push_back(std::move(o));
    }
    doc["tableStyles"] = std::move(styles);
  }
  // Paper space layouts (REQ-031). Viewports/frozen layers persist in a later increment.
  {
    // REQ-155: while floating model space is entered, the floating viewport's active UCS is held
    // live in st.activeUcs and has not yet been folded back into its Viewport — serialize the live
    // one for that viewport so a save mid-float records what the user sees.
    auto liveViewportUcs = [&](const PaperLayout& l, const Viewport& v) -> const ucs::Ucs& {
      if (st.floatingUcsSwapActive && st.floatingViewportLayout >= 0 &&
          static_cast<size_t>(st.floatingViewportLayout) < st.drawing.paperLayouts.size() &&
          &st.drawing.paperLayouts[static_cast<size_t>(st.floatingViewportLayout)] == &l &&
          st.floatingViewportIndex >= 0 &&
          static_cast<size_t>(st.floatingViewportIndex) < l.viewports.size() &&
          &l.viewports[static_cast<size_t>(st.floatingViewportIndex)] == &v)
        return st.activeUcs;
      return v.activeUcs;
    };
    json layouts = json::array();
    for (const PaperLayout& l : st.drawing.paperLayouts) {
      json o;
      o["name"] = l.name;
      o["portraitWidthIn"] = l.portraitWidthIn;
      o["portraitHeightIn"] = l.portraitHeightIn;
      o["landscape"] = l.landscape;
      o["presetIdx"] = l.presetIdx;
      o["pageSetupName"] = l.pageSetupName;
      if (!l.plotStyleTablePath.empty())
        o["plotStyleTablePath"] = l.plotStyleTablePath;
      o["fitToPaper"] = l.fitToPaper;
      o["scaleModelPerPaperIn"] = l.scaleModelPerPaperIn;
      o["plotArea"] = l.plotArea;
      o["offsetXIn"] = l.offsetXIn;
      o["offsetYIn"] = l.offsetYIn;
      o["centerPlot"] = l.centerPlot;
      o["viewPanX"] = l.viewPanX;
      o["viewPanY"] = l.viewPanY;
      o["viewZoom"] = l.viewZoom;
      o["viewInit"] = l.viewInit;
      json vps = json::array();
      for (const Viewport& v : l.viewports) {
        json vo;
        vo["paperXIn"] = v.paperXIn;
        vo["paperYIn"] = v.paperYIn;
        vo["paperWIn"] = v.paperWIn;
        vo["paperHIn"] = v.paperHIn;
        if (!v.clipBoundary.empty()) {
          json boundary = json::array();
          for (const Viewport::ClipVertex& vertex : v.clipBoundary)
            boundary.push_back({vertex.xIn, vertex.yIn, vertex.bulge});
          vo["clipBoundary"] = std::move(boundary);
        }
        vo["modelCenterX"] = v.modelCenterX;
        vo["modelCenterY"] = v.modelCenterY;
        vo["scaleModelPerPaperIn"] = v.scaleModelPerPaperIn;
        if (!v.annotationScaleName.empty())
          vo["annotationScaleName"] = v.annotationScaleName;
        vo["visualStyle"] = static_cast<int>(v.visualStyle);  // REQ-371 (additive)
        vo["camAzimuthDeg"] = v.camAzimuthDeg;      // REQ-061: per-viewport camera (additive)
        vo["camElevationDeg"] = v.camElevationDeg;
        vo["camRollDeg"] = v.camRollDeg;
        vo["camPerspective"] = v.camPerspective;
        vo["camFovDeg"] = v.camFovDeg;
        {
          const ucs::Ucs& vUcs = liveViewportUcs(l, v);  // REQ-155: per-viewport active UCS
          if (!ucs::IsWorld(vUcs))  // additive; absent on read = World (every legacy internal document payload)
            vo["ucs"] = UcsFrameToJson(vUcs);
        }
        vo["layer"] = v.layer;
        vo["frozenLayers"] = v.frozenLayers;
        vo["on"] = v.on;  // REQ-482: independent paper viewport display state.
        vo["locked"] = v.locked;
        vo["hidePlot"] = v.hidePlot;
        vo["vpColorLayers"] = v.vpColorLayers;    // REQ-046: per-viewport layer color override (parallel arrays)
        vo["vpColorValues"] = v.vpColorValues;
        vps.push_back(vo);
      }
      o["viewports"] = vps;
      // Native paper-space geometry (REQ-037): lines + text in paper inches, owned by the layout.
      o["paperLines"] = l.paperLines;  // flat x0,y0,z0,x1,y1,z1 per segment
      {
        json plAttrs = json::array();
        for (const EntityAttributes& a : l.paperLineAttrs) {
          json ao;
          EntityAttributesToJson(a, ao);
          plAttrs.push_back(ao);
        }
        o["paperLineAttrs"] = std::move(plAttrs);
        json pTexts = json::array();
        for (const CadAnnotation& a : l.paperTexts) {
          json ao;
          CadAnnotationToJson(a, ao);
          pTexts.push_back(ao);
        }
        o["paperTexts"] = std::move(pTexts);
        json ptAttrs = json::array();
        for (const EntityAttributes& a : l.paperTextAttrs) {
          json ao;
          EntityAttributesToJson(a, ao);
          ptAttrs.push_back(ao);
        }
        o["paperTextAttrs"] = std::move(ptAttrs);
      }
      // Full paper-space primitive store (REQ-038, ADR-013): circles/arcs/ellipses/polylines, paper inches.
      {
        auto attrsToJson = [](const std::vector<EntityAttributes>& src) {
          json arr = json::array();
          for (const EntityAttributes& a : src) {
            json ao;
            EntityAttributesToJson(a, ao);
            arr.push_back(ao);
          }
          return arr;
        };
        o["paperCircles"] = l.paperCircles;  // flat cx,cy,r triples
        o["paperCircleAttrs"] = attrsToJson(l.paperCircleAttrs);
        json arcs = json::array();
        for (const CadArc& a : l.paperArcs) {
          json ao;
          CadArcToJson(a, ao);
          arcs.push_back(ao);
        }
        o["paperArcs"] = std::move(arcs);
        o["paperArcAttrs"] = attrsToJson(l.paperArcAttrs);
        json ells = json::array();
        for (const CadEllipse& e : l.paperEllipses) {
          json eo;
          CadEllipseToJson(e, eo);
          ells.push_back(eo);
        }
        o["paperEllipses"] = std::move(ells);
        json pimgs = json::array();  // REQ-457 / issue #1010: sheet raster IMAGE underlays
        for (const CadRasterImage& im : l.paperImages) {
          json io;
          io["path"] = im.path;
          io["insX"] = im.insX;
          io["insY"] = im.insY;
          io["width"] = im.width;
          io["height"] = im.height;
          io["rotationRad"] = im.rotationRad;
          io["pixelW"] = im.pixelW;
          io["pixelH"] = im.pixelH;
          pimgs.push_back(io);
        }
        o["paperImages"] = std::move(pimgs);
        o["paperImageAttrs"] = attrsToJson(l.paperImageAttrs);
        o["paperEllAttrs"] = attrsToJson(l.paperEllAttrs);
        o["paperPolyOffsets"] = l.paperPolyOffsets;
        o["paperPolyVerts"] = l.paperPolyVerts;
        o["paperPolyVertsBulge"] = l.paperPolyVertsBulge;
        json pc = json::array();
        for (uint8_t c : l.paperPolyClosed)
          pc.push_back(static_cast<int>(c));
        o["paperPolyClosed"] = std::move(pc);
        o["paperPolyAttrs"] = attrsToJson(l.paperPolyAttrs);
        json pfills = json::array();
        for (const CadFilledRegion& fr : l.paperFilledRegions) {
          json fo;
          // Paper fills are 2D by definition (ADR-025 (g)) — write the XY pairs the schema has
          // always held and no Z sidecar, so these entries stay byte-identical to older files.
          json pv = json::array();
          for (size_t i = 0; i + 2 < fr.vertsXyz.size(); i += 3) {
            pv.push_back(fr.vertsXyz[i + 0]);
            pv.push_back(fr.vertsXyz[i + 1]);
          }
          fo["verts"] = std::move(pv);
          fo["loops"] = fr.loopStart;
          pfills.push_back(std::move(fo));
        }
        o["paperFilledRegions"] = std::move(pfills);
        o["paperFilledRegionAttrs"] = attrsToJson(l.paperFilledRegionAttrs);
        json pbr = json::array();
        for (const CadBlockRef& r : l.paperBlockRefs)
          pbr.push_back(CadBlockRefToJson(r));
        o["paperBlockRefs"] = std::move(pbr);
        o["paperBlockRefAttrs"] = attrsToJson(l.paperBlockRefAttrs);
        json psp = json::array();
        for (const CadSpline& s : l.paperSplines) {
          json so;
          so["degree"] = s.degree;
          so["periodic"] = s.periodic;
          so["knots"] = s.knots;
          so["ctrl"] = json::array();
          for (const ray3d::Vec3& p : s.ctrl)
            so["ctrl"].push_back({p.x, p.y, p.z});
          so["weights"] = s.weights;
          so["fit"] = json::array();
          for (const ray3d::Vec3& p : s.fit)
            so["fit"].push_back({p.x, p.y, p.z});
          psp.push_back(std::move(so));
        }
        o["paperSplines"] = std::move(psp);
        o["paperSplineAttrs"] = attrsToJson(l.paperSplineAttrs);
        json ppt = json::array();
        for (const CadPoint& p : l.paperPoints)
          ppt.push_back({p.x, p.y, p.z});
        o["paperPoints"] = std::move(ppt);
        o["paperPointAttrs"] = attrsToJson(l.paperPointAttrs);
      }
      layouts.push_back(o);
    }
    doc["paperLayouts"] = layouts;
    doc["activeSpaceIndex"] = st.activeSpaceIndex;
    json setups = json::array();
    for (const PageSetup& ps : st.drawing.savedPageSetups) {
      json o;
      o["name"] = ps.name;
      o["presetIdx"] = ps.presetIdx;
      o["portraitWidthIn"] = ps.portraitWidthIn;
      o["portraitHeightIn"] = ps.portraitHeightIn;
      o["landscape"] = ps.landscape;
      o["fitToPaper"] = ps.fitToPaper;
      o["scaleModelPerPaperIn"] = ps.scaleModelPerPaperIn;
      o["plotArea"] = ps.plotArea;
      o["offsetXIn"] = ps.offsetXIn;
      o["offsetYIn"] = ps.offsetYIn;
      o["centerPlot"] = ps.centerPlot;
      if (!ps.plotStyleTablePath.empty())
        o["plotStyleTablePath"] = ps.plotStyleTablePath;
      setups.push_back(o);
    }
    doc["savedPageSetups"] = setups;
  }
  doc["lineVerts"] = st.drawing.userLinesFlat;
  json lineAttrs = json::array();
  for (const auto& a : st.drawing.userLineAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    lineAttrs.push_back(std::move(o));
  }
  doc["lineAttrs"] = std::move(lineAttrs);
  // In memory circles are cx,cy,z,r (stride 4). On disk the long-standing "circles" key stays
  // cx,cy,r triples and Z rides in an additive "circlesZ" (one per circle), omitted when all zero
  // — same tolerant-key pattern as filled regions (ADR-020 (d)), no kGsFormatVersion bump. An
  // older build therefore still reads correct flat circles, and unchanged drawings still save
  // byte-identically.
  {
    json cxyr = json::array();
    json cz = json::array();
    json cn = json::array();
    bool anyZ = false;
    bool anyTilted = false;
    for (size_t ci = 0; ci < st.drawing.circleCount(); ++ci) {
      const CadCircleRecord c = st.drawing.circle(ci);
      cxyr.push_back(c.cx);
      cxyr.push_back(c.cy);
      cxyr.push_back(c.r);  // radius
      cz.push_back(c.cz);   // z
      anyZ = anyZ || c.cz != 0.f;
      // The plane normal (REQ-312), in an additive "circlesN" of 3 floats per circle — the same
      // shape and the same bargain as "circlesZ" above. Omitted when every circle is flat, which is
      // every drawing that predates the field, so those still save byte-identically.
      float nx = kFlatNormalX;
      float ny = kFlatNormalY;
      float nz = kFlatNormalZ;
      CircleNormalAt(st.drawing.userCircleNormals, ci, &nx, &ny, &nz);
      cn.push_back(nx);
      cn.push_back(ny);
      cn.push_back(nz);
      anyTilted = anyTilted || !IsFlatNormal(nx, ny, nz);
    }
    doc["circles"] = std::move(cxyr);
    if (anyZ)
      doc["circlesZ"] = std::move(cz);
    if (anyTilted)
      doc["circlesN"] = std::move(cn);
  }
  json circleAttrs = json::array();
  for (const auto& a : st.drawing.userCircleAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    circleAttrs.push_back(std::move(o));
  }
  doc["circleAttrs"] = std::move(circleAttrs);

  json arcs = json::array();
  for (const auto& a : st.drawing.userArcs) {
    json o;
    CadArcToJson(a, o);
    arcs.push_back(std::move(o));
  }
  doc["arcs"] = std::move(arcs);
  json arcAttrs = json::array();
  for (const auto& a : st.drawing.userArcAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    arcAttrs.push_back(std::move(o));
  }
  doc["arcAttrs"] = std::move(arcAttrs);

  json ells = json::array();
  for (const auto& e : st.drawing.userEllipses) {
    json o;
    CadEllipseToJson(e, o);
    ells.push_back(std::move(o));
  }
  doc["ellipses"] = std::move(ells);
  json ellAttrs = json::array();
  for (const auto& a : st.drawing.userEllAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    ellAttrs.push_back(std::move(o));
  }
  doc["ellAttrs"] = std::move(ellAttrs);

  doc["polylineOffsets"] = st.drawing.userPolylineOffsets;
  doc["polylineVerts"] = st.drawing.userPolylineVerts;
  // REQ-316 / ADR-047: additive, no kGsFormatVersion bump. Written only when at least one segment
  // is actually curved, so a drawing with no arcs re-saves byte-identically to a pre-ADR-047 file.
  {
    bool anyBulge = false;
    for (float b : st.drawing.userPolylineVertsBulge)
      if (b != 0.0f) { anyBulge = true; break; }
    if (anyBulge)
      doc["polylineVertsBulge"] = st.drawing.userPolylineVertsBulge;
  }
  // REQ-325 / ADR-053: the plane each curved segment turns in. Additive and guarded exactly as the
  // bulge array above is — written only when something is actually tilted, so a drawing with nothing
  // tilted re-saves byte-identically. Without it a section on a vertical or tilted plane came back
  // from its own file lying flat, and exported flat (GitHub #521): the store existed but no file
  // carried it.
  {
    bool anyTilted = false;
    for (std::size_t i = 0; i + 2 < st.drawing.userPolylineVertsNormal.size(); i += 3)
      if (!IsFlatNormal(st.drawing.userPolylineVertsNormal[i], st.drawing.userPolylineVertsNormal[i + 1],
                        st.drawing.userPolylineVertsNormal[i + 2])) { anyTilted = true; break; }
    if (anyTilted)
      doc["polylineVertsNormal"] = st.drawing.userPolylineVertsNormal;
  }
  json polyClosed = json::array();
  for (uint8_t c : st.drawing.userPolylineClosed)
    polyClosed.push_back(static_cast<int>(c));
  doc["polylineClosed"] = std::move(polyClosed);
  json polyAttrs = json::array();
  for (const auto& a : st.drawing.userPolylineAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    polyAttrs.push_back(std::move(o));
  }
  doc["polylineAttrs"] = std::move(polyAttrs);

  // Feature lines (REQ-087). Same shape as polylines, plus the per-vertex elevation-point flag and
  // the per-line name. All six arrays are additive — a drawing written before REQ-087 has none of
  // them, and the reader guards on that.
  doc["featureLineOffsets"] = st.drawing.featureLineOffsets;
  doc["featureLineVerts"] = st.drawing.featureLineVerts;
  json flClosed = json::array();
  for (uint8_t c : st.drawing.featureLineClosed)
    flClosed.push_back(static_cast<int>(c));
  doc["featureLineClosed"] = std::move(flClosed);
  json flElev = json::array();
  for (uint8_t c : st.drawing.featureLineElevPt)
    flElev.push_back(static_cast<int>(c));
  doc["featureLineElevPt"] = std::move(flElev);
  json flInfo = json::array();
  for (const CadFeatureLineInfo& i : st.drawing.featureLineInfo) {
    json o;
    o["name"] = i.name;
    o["description"] = i.description;
    if (i.sourceAlignmentId != 0) {  // REQ-498.2: the link, so a refresh can rebuild the line from its alignment
      json link;
      link["alignmentId"] = i.sourceAlignmentId;
      link["interval"] = i.sampleInterval;
      link["tolerance"] = i.chordTolerance;
      link["hasSurface"] = i.hasSurface;
      link["surface"] = i.surfaceName;
      link["z"] = i.constantZ;
      o["alignmentLink"] = std::move(link);
    }
    if (i.grading) {  // REQ-398 / issue #997: written only on grading results
      json g;
      g["baselineId"] = i.grading->baselineId;
      g["surfaceId"] = i.grading->surfaceId;
      g["cutRun"] = i.grading->cutRun;
      g["fillRun"] = i.grading->fillRun;
      g["sideLeft"] = i.grading->sideLeft;
      if (i.grading->target != CadGradingDefinition::Target::Surface) {
        g["target"] = static_cast<int>(i.grading->target);
        g["targetValue"] = i.grading->targetValue;
        if (i.grading->target == CadGradingDefinition::Target::Distance)
          g["distanceGradePercent"] = i.grading->distanceGradePercent;
      }
      o["grading"] = std::move(g);
    }
    flInfo.push_back(std::move(o));
  }
  doc["featureLineInfo"] = std::move(flInfo);
  if (!st.drawing.gradingPresets.empty()) {
    json presets = json::array();
    for (const CadGradingPreset& p : st.drawing.gradingPresets) {
      json o;
      o["name"] = p.name;
      o["targetSurfaceId"] = p.targetSurfaceId;
      o["cutRun"] = p.cutRun;
      o["fillRun"] = p.fillRun;
      o["sideLeft"] = p.sideLeft;
      o["target"] = static_cast<int>(p.target);
      o["targetValue"] = p.targetValue;
      o["distanceGradePercent"] = p.distanceGradePercent;
      presets.push_back(std::move(o));
    }
    doc["gradingPresets"] = std::move(presets);
  }
  json flAttrs = json::array();
  for (const auto& a : st.drawing.featureLineAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    flAttrs.push_back(std::move(o));
  }
  doc["featureLineAttrs"] = std::move(flAttrs);

  json anns = json::array();
  for (const auto& a : st.drawing.cadAnnotations) {
    json o;
    CadAnnotationToJson(a, o);
    anns.push_back(std::move(o));
  }
  doc["annotations"] = std::move(anns);
  json annAttrs = json::array();
  for (const auto& a : st.drawing.cadAnnotationAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    annAttrs.push_back(std::move(o));
  }
  doc["annotationAttrs"] = std::move(annAttrs);

  json tables = json::array();
  for (const auto& t : st.drawing.cadTables) {
    json o;
    CadTableToJson(t, o);
    tables.push_back(std::move(o));
  }
  if (!tables.empty())
    doc["tables"] = std::move(tables);
  json tableAttrs = json::array();
  for (const auto& a : st.drawing.cadTableAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    tableAttrs.push_back(std::move(o));
  }
  if (!tableAttrs.empty())
    doc["tableAttrs"] = std::move(tableAttrs);

  // Position Markers (REQ-359 item 3): additive arrays, absent when empty (ADR-020 (d)).
  json markers = json::array();
  for (const CadPositionMarker& m : st.drawing.cadPositionMarkers) {
    json o;
    o["x"] = m.x;
    o["y"] = m.y;
    o["z"] = m.z;
    o["lat"] = m.latitudeDeg;
    o["lon"] = m.longitudeDeg;
    json label;
    CadAnnotationToJson(m.label, label);
    o["label"] = std::move(label);
    markers.push_back(std::move(o));
  }
  if (!markers.empty())
    doc["positionMarkers"] = std::move(markers);
  json markerAttrs = json::array();
  for (const auto& a : st.drawing.cadPositionMarkerAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    markerAttrs.push_back(std::move(o));
  }
  if (!markerAttrs.empty())
    doc["positionMarkerAttrs"] = std::move(markerAttrs);

  json multileaders = json::array();
  for (const CadMultileader& ml : st.drawing.cadMultileaders) {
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
      for (const std::vector<float>& branch : ml.extraLeaderPaths)
        extras.push_back(branch);
      o["extraPaths"] = std::move(extras);
    }
    json label;
    CadAnnotationToJson(ml.label, label);
    o["label"] = std::move(label);
    multileaders.push_back(std::move(o));
  }
  if (!multileaders.empty())
    doc["multileaders"] = std::move(multileaders);
  json multileaderAttrs = json::array();
  for (const auto& a : st.drawing.cadMultileaderAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    multileaderAttrs.push_back(std::move(o));
  }
  if (!multileaderAttrs.empty())
    doc["multileaderAttrs"] = std::move(multileaderAttrs);

  json splines = json::array();
  for (const CadSpline& s : st.drawing.cadSplines)
    splines.push_back(CadSplineToJson(s));
  if (!splines.empty())
    doc["splines"] = std::move(splines);
  json splineAttrs = json::array();
  for (const auto& a : st.drawing.cadSplineAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    splineAttrs.push_back(std::move(o));
  }
  if (!splineAttrs.empty())
    doc["splineAttrs"] = std::move(splineAttrs);

  json points = json::array();
  for (const CadPoint& p : st.drawing.cadPoints)
    points.push_back({p.x, p.y, p.z});
  if (!points.empty())
    doc["cadPoints"] = std::move(points);
  json pointAttrs = json::array();
  for (const auto& a : st.drawing.cadPointAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    pointAttrs.push_back(std::move(o));
  }
  if (!pointAttrs.empty())
    doc["cadPointAttrs"] = std::move(pointAttrs);
  if (st.drawing.pdMode != 0)
    doc["pdMode"] = st.drawing.pdMode;
  if (st.drawing.pdSize != 0.0)
    doc["pdSize"] = st.drawing.pdSize;

  doc["drawingInsUnits"] = st.drawing.drawingInsUnits;
  json blockDefs = json::array();
  for (const CadBlockDefinition& d : st.drawing.blockDefs)
    blockDefs.push_back(CadBlockDefToJson(d));
  if (!blockDefs.empty())
    doc["blockDefs"] = std::move(blockDefs);
  json blockRefs = json::array();
  for (const CadBlockRef& r : st.drawing.cadBlockRefs)
    blockRefs.push_back(CadBlockRefToJson(r));
  if (!blockRefs.empty())
    doc["blockRefs"] = std::move(blockRefs);
  json blockRefAttrs = json::array();
  for (const auto& a : st.drawing.cadBlockRefAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    blockRefAttrs.push_back(std::move(o));
  }
  if (!blockRefAttrs.empty())
    doc["blockRefAttrs"] = std::move(blockRefAttrs);
  if (!st.blockFavorites.empty())
    doc["blockFavorites"] = st.blockFavorites;
  if (!st.blockRecent.empty())
    doc["blockRecent"] = st.blockRecent;

  // Filled regions (ADR-011): each is {verts:[x,y,…], loops:[startPairIdx,…]} + a parallel attribute object.
  json fills = json::array();
  for (const auto& fr : st.drawing.cadFilledRegions) {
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
      anyZ = anyZ || fr.vertsXyz[i + 2] != 0.f;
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
    fills.push_back(std::move(o));
  }
  doc["filledRegions"] = std::move(fills);

  if (!st.drawing.linetypes.empty()) LinetypesToJson(st.drawing.linetypes, &doc["linetypes"]);
  if (!st.drawing.annotationScales.empty()) {
    json scales = json::array();
    for (const CadAnnotationScale& s : st.drawing.annotationScales) {
      json o;
      o["name"] = s.name;
      o["paperUnits"] = s.paperUnits;
      o["drawingUnits"] = s.drawingUnits;
      scales.push_back(std::move(o));
    }
    doc["annotationScales"] = std::move(scales);
    if (st.currentAnnotationScaleIndex >= 0)
      doc["currentAnnotationScaleIndex"] = st.currentAnnotationScaleIndex;
  }

  if (!st.drawing.viewportZoomScales.empty()) {
    json scales = json::array();
    for (const CadAnnotationScale& s : st.drawing.viewportZoomScales) {
      json o;
      o["name"] = s.name;
      o["paperUnits"] = s.paperUnits;
      o["drawingUnits"] = s.drawingUnits;
      scales.push_back(std::move(o));
    }
    doc["viewportZoomScales"] = std::move(scales);
    if (st.currentViewportZoomScaleIndex >= 0)
      doc["currentViewportZoomScaleIndex"] = st.currentViewportZoomScaleIndex;
  }

  if (!st.dwgImportedLights.empty() || st.dwgImportedSunPresent || st.dwgImportedLightListPresent) {
    json lights = json::array();
    for (const CadDwgImportedLight& l : st.dwgImportedLights) {
      json o;
      if (!l.name.empty())
        o["name"] = l.name;
      o["type"] = l.type;
      o["on"] = l.on;
      o["colorRgb24"] = l.colorRgb24;
      o["intensity"] = l.intensity;
      o["pos"] = json::array({l.posX, l.posY, l.posZ});
      o["target"] = json::array({l.targetX, l.targetY, l.targetZ});
      if (l.hotspotAngle != 0.0)
        o["hotspotAngle"] = l.hotspotAngle;
      if (l.falloffAngle != 0.0)
        o["falloffAngle"] = l.falloffAngle;
      lights.push_back(std::move(o));
    }
    doc["dwgImportedLights"] = std::move(lights);
    if (st.dwgImportedSunPresent) {
      json sun;
      sun["on"] = st.dwgImportedSun.on;
      sun["colorRgb24"] = st.dwgImportedSun.colorRgb24;
      sun["intensity"] = st.dwgImportedSun.intensity;
      sun["hasShadow"] = st.dwgImportedSun.hasShadow;
      sun["julianDay"] = st.dwgImportedSun.julianDay;
      sun["msecs"] = st.dwgImportedSun.msecs;
      sun["isDst"] = st.dwgImportedSun.isDst;
      doc["dwgImportedSun"] = std::move(sun);
    }
    if (st.dwgImportedLightListPresent) {
      json reg;
      reg["classVersion"] = st.dwgImportedLightList.classVersion;
      if (!st.dwgImportedLightListDictKey.empty())
        reg["dictKey"] = st.dwgImportedLightListDictKey;
      json entries = json::array();
      for (const CadDwgImportedLightListEntry& e : st.dwgImportedLightList.entries) {
        json o;
        if (!e.name.empty())
          o["name"] = e.name;
        entries.push_back(std::move(o));
      }
      reg["entries"] = std::move(entries);
      doc["dwgImportedLightList"] = std::move(reg);
    }
  }

  // Imported meshes (REQ-063). Additive section — omitted entirely when there are none, so every
  // pre-REQ-063 drawing still serializes byte-identically and no kGsFormatVersion bump is needed
  // (the ADR-020 (d) tolerant-key precedent).
  //
  // Positions and normals are written as flat float arrays and indices as flat integers: the JSON
  // is large for a big model, but it is exact. Vertex positions must reload bit-identically
  // (REQ-063 acceptance), which is why nothing here is rounded or reformatted on the way out.
  if (!st.drawing.cadMeshes.empty()) {
    json meshes = json::array();
    for (const auto& mp : st.drawing.cadMeshes) {
      if (!mp)
        continue;
      json m;
      m["verts"] = mp->vertsXyz;
      m["normals"] = mp->normalsXyz;
      m["indices"] = mp->indices;
      if (!mp->sourceName.empty())
        m["source"] = mp->sourceName;
      json parts = json::array();
      for (const CadMeshPart& p : mp->parts) {
        json jp;
        jp["name"] = p.name;
        jp["begin"] = p.indexBegin;
        jp["count"] = p.indexCount;
        jp["rgb"] = json::array({p.r, p.g, p.b});
        parts.push_back(std::move(jp));
      }
      m["parts"] = std::move(parts);
      meshes.push_back(std::move(m));
    }
    doc["meshes"] = std::move(meshes);
    json meshAttrs = json::array();
    for (const auto& a : st.drawing.cadMeshAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      meshAttrs.push_back(std::move(o));
    }
    doc["meshAttrs"] = std::move(meshAttrs);
  }

  // Point clouds (REQ-171 / ADR-042/ADR-060). Additive section — omitted entirely when there are
  // none, same ADR-020 (d) tolerant-key precedent as meshes above. Only the bounded PREVIEW sample
  // (`CadPointCloud::pointsXyz`) is written, not the full cloud — `cloudCache` names the `.gscloud`
  // sidecar the LOD renderer pages full detail from, so this is not the only copy of the data. A
  // cloud with no cache (e.g. `cloudCachePath` empty) still round-trips its preview sample alone.
  if (!st.drawing.cadPointClouds.empty()) {
    json clouds = json::array();
    for (const auto& pc : st.drawing.cadPointClouds) {
      if (!pc)
        continue;
      json c;
      c["points"] = pc->pointsXyz;
      if (!pc->colorsRgb.empty())
        c["colors"] = pc->colorsRgb;
      if (!pc->intensity.empty())
        c["intensity"] = pc->intensity;
      if (!pc->sourcePath.empty())
        c["source"] = pc->sourcePath;
      if (!pc->cloudCachePath.empty())
        c["cloudCache"] = pc->cloudCachePath;
      c["totalPointCount"] = pc->totalPointCount;
      if (!pc->placement.isIdentity()) {  // omitted for an unplaced cloud, so its file is unchanged (issue #1700)
        const pointcloud::Placement& pl = pc->placement;
        c["placement"] = {{"origin", {pl.origin[0], pl.origin[1], pl.origin[2]}},
                          {"xAxis", {pl.xAxis[0], pl.xAxis[1], pl.xAxis[2]}},
                          {"yAxis", {pl.yAxis[0], pl.yAxis[1], pl.yAxis[2]}},
                          {"zAxis", {pl.zAxis[0], pl.zAxis[1], pl.zAxis[2]}}};
      }
      clouds.push_back(std::move(c));
    }
    doc["pointClouds"] = std::move(clouds);
    json cloudAttrs = json::array();
    for (const auto& a : st.drawing.cadPointCloudAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      cloudAttrs.push_back(std::move(o));
    }
    doc["pointCloudAttrs"] = std::move(cloudAttrs);
  }

  // B-rep solids (REQ-313 / ADR-045). Additive and omitted when there are none, so every drawing
  // written before solids existed still serializes byte-identically — the same ADR-020 (d)
  // precedent the mesh section above follows. See SolidToJson for why the topology is written
  // rather than the recipe.
  if (!st.drawing.cadSolids.empty()) {
    json solids = json::array();
    for (const CadSolidPtr& sp : st.drawing.cadSolids) {
      if (!sp)
        continue;
      solids.push_back(gsio::SolidToJson(*sp));
    }
    doc["solids"] = std::move(solids);
    json solidAttrs = json::array();
    for (const auto& a : st.drawing.cadSolidAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      solidAttrs.push_back(std::move(o));
    }
    doc["solidAttrs"] = std::move(solidAttrs);
  }

  // Pipe runs (issue #486 increment B1 / REQ-345). Additive and omitted when there are none. Only
  // the PATH and its size/class labels are written — never the swept solid, which
  // `RebuildPipeRunWorldSolids` derives from this on load, the same "topology, not geometry" split
  // CadPipeRun's own doc comment explains.
  if (!st.drawing.cadPipeRuns.empty()) {
    json pipeRuns = json::array();
    for (const CadPipeRun& r : st.drawing.cadPipeRuns) {
      json o;
      o["vertsXyz"] = r.vertsXyz;
      if (!r.name.empty())  // issue #486, "pipe runs need to be namable"
        o["name"] = r.name;
      if (!r.nominalSize.empty())
        o["nominalSize"] = r.nominalSize;
      // Wall thickness (D-2026-09-23-a). Omitted when unstated, so a run left at the schedule-40
      // default re-saves byte-identically to how it loaded and a reader without this key is
      // unaffected (ADR-020 (d), additive).
      if (r.wallThicknessIn > 0.0)
        o["wallThicknessIn"] = r.wallThicknessIn;
      if (!r.pressureClassTag.empty())
        o["pressureClassTag"] = r.pressureClassTag;
      pipeRuns.push_back(std::move(o));
    }
    doc["pipeRuns"] = std::move(pipeRuns);
    json pipeRunAttrs = json::array();
    for (const auto& a : st.drawing.cadPipeRunAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      pipeRunAttrs.push_back(std::move(o));
    }
    doc["pipeRunAttrs"] = std::move(pipeRunAttrs);
  }

  // Alignments (REQ-480 / REQ-496, ADR-075). Additive and omitted when there are none. Exact parameters
  // only - never a sampled polyline (REQ-480.2) - in drawing-local doubles.
  if (!st.drawing.alignments.empty()) {
    json arr = json::array();
    for (const alignment::Alignment& a : st.drawing.alignments) {
      json o;
      o["id"] = a.id;
      o["name"] = a.name;
      if (!a.description.empty()) o["description"] = a.description;
      o["layer"] = a.layer;
      o["style"] = a.style;
      if (a.labelSet != AlignmentLabelSets::kStandardName) o["labelSet"] = a.labelSet;
      o["type"] = static_cast<int>(a.type);
      o["startingStation"] = a.startingStation;
      if (a.hasReference) o["referenceDistance"] = a.referenceDistance;  // REQ-483.1
      if (!a.metadata.empty()) {  // REQ-480.1
        json meta = json::array();
        for (const auto& [key, value] : a.metadata) meta.push_back(json::array({key, value}));
        o["metadata"] = std::move(meta);
      }
      if (a.continuityRequirement != alignment::ContinuityRequirement::C1)
        o["continuityRequirement"] = static_cast<int>(a.continuityRequirement);
      if (a.parentId != 0) {  // REQ-488: a linked offset alignment
        o["parentId"] = a.parentId;
        o["offsetDistance"] = a.offsetDistance;
        if (a.HasOffsetRange()) {  // REQ-488.1: an offset of part of the parent
          o["offsetFrom"] = a.offsetFromStation;
          o["offsetTo"] = a.offsetToStation;
        }
      }
      if (a.segmentLabels) o["segmentLabels"] = true;  // REQ-492.3 / REQ-493.3
      if (!a.segmentLabelStations.empty()) o["segmentLabelStations"] = a.segmentLabelStations;  // single segment labels
      if (!a.checkSetName.empty()) o["checkSet"] = a.checkSetName;  // REQ-502: criteria applied to this alignment
      if (!a.designSpeeds.empty()) {  // REQ-502: design speed by internal station
        json speeds = json::array();
        for (const alignment::DesignSpeed& d : a.designSpeeds)
          speeds.push_back({{"station", d.internalStation}, {"speed", d.speed}});
        o["designSpeeds"] = std::move(speeds);
      }
      if (!a.profileIds.empty()) o["profiles"] = a.profileIds;  // REQ-500: profile references, ids only
      if (!a.stationLabels.empty()) {  // REQ-492.4: station/offset labels, owned by the alignment
        json labels = json::array();
        for (const alignment::StationOffsetLabel& l : a.stationLabels)
          labels.push_back({{"fixed", l.fixed}, {"station", l.internalStation}, {"offset", l.offset},
                            {"x", l.fixedPoint.x}, {"y", l.fixedPoint.y}});
        o["stationLabels"] = std::move(labels);
      }
      if (!a.tables.empty()) {  // REQ-493: the table links, so dynamic tables keep following their alignment
        json links = json::array();
        for (const alignment::AlignmentTableLink& t : a.tables) {
          json link = {{"id", t.tableId}, {"kind", static_cast<int>(t.kind)}, {"dynamic", t.dynamic}};
          if (t.firstRow != 0 || t.rowCount != 0) {
            link["firstRow"] = t.firstRow;
            link["rowCount"] = t.rowCount;
          }
          links.push_back(std::move(link));
        }
        o["tables"] = std::move(links);
      }
      json ents = json::array();
      for (const alignment::Entity& e : a.Entities()) {
        json q;
        q["k"] = e.kind == alignment::EntityKind::Line ? "L" : e.kind == alignment::EntityKind::Arc ? "A" : "S";
        q["x"] = e.start.x;
        q["y"] = e.start.y;
        q["az"] = e.startAzimuth;
        q["len"] = e.length;
        if (e.kind == alignment::EntityKind::Arc) {
          q["r"] = e.radius;
          q["right"] = e.right;
        }
        if (e.kind == alignment::EntityKind::Spiral) {
          q["r"] = e.radius;
          q["rs"] = e.startRadius;
          q["right"] = e.right;
        }
        q["c"] = static_cast<int>(e.constraint);
        if (e.locks != 0) q["lk"] = static_cast<int>(e.locks);
        if (e.kind == alignment::EntityKind::Arc && e.definedByLength) q["dl"] = true;  // D-2026-11-04-f
        if (e.sizeBy != alignment::Entity::SizeBy::Radius) q["sz"] = static_cast<int>(e.sizeBy);  // REQ-481.5a
        ents.push_back(std::move(q));
      }
      o["entities"] = std::move(ents);
      if (!a.equations.empty()) {
        json eqs = json::array();
        for (const alignment::StationEquation& q : a.equations)
          eqs.push_back({{"rawBack", q.rawBack}, {"ahead", q.ahead}, {"increasing", q.increasing}});
        o["equations"] = std::move(eqs);
      }
      arr.push_back(std::move(o));
    }
    doc["alignments"] = std::move(arr);
  }

  // View frame groups (REQ-517). Only the settings are stored; the frames are rebuilt from them on load, so the file
  // holds no derived geometry and cannot disagree with the alignment it follows.
  if (!st.drawing.viewFrameGroups.empty()) {
    json arr = json::array();
    for (const alignment::ViewFrameGroup& g : st.drawing.viewFrameGroups) {
      json o;
      o["id"] = g.id;
      o["alignmentId"] = g.alignmentId;
      o["name"] = g.name;
      o["startStation"] = g.settings.startStation;
      o["endStation"] = g.settings.endStation;
      o["sheetWidthIn"] = g.settings.sheetWidthIn;
      o["sheetHeightIn"] = g.settings.sheetHeightIn;
      o["groundPerInch"] = g.settings.groundPerInch;
      o["overlap"] = g.settings.overlap;
      o["placement"] = static_cast<int>(g.settings.placement);
      o["sheetName"] = g.settings.sheetName;
      o["scaleName"] = g.settings.scaleName;
      arr.push_back(std::move(o));
    }
    doc["viewFrameGroups"] = std::move(arr);
  }

  // Sample lines (REQ-519). Their geometry is stored in plan coordinates and their sections as sampled, so a line and its
  // section persist with the drawing and stay put when the alignment is edited (REQ-519.13).
  if (!st.drawing.sampleLines.empty()) {
    json arr = json::array();
    for (const alignment::SampleLine& l : st.drawing.sampleLines) {
      json o;
      o["id"] = l.id;
      o["alignmentId"] = l.alignmentId;
      o["name"] = l.name;
      o["internalStation"] = l.internalStation;
      o["originX"] = l.origin.x;
      o["originY"] = l.origin.y;
      o["directionX"] = l.direction.x;
      o["directionY"] = l.direction.y;
      o["leftWidth"] = l.leftWidth;
      o["rightWidth"] = l.rightWidth;
      o["hasSection"] = l.hasSection;
      o["surfaceName"] = l.surfaceName;
      json points = json::array();
      for (const alignment::SectionPoint& p : l.section) points.push_back(json::array({p.offset, p.ground, p.gapAfter}));
      o["section"] = std::move(points);
      arr.push_back(std::move(o));
    }
    doc["sampleLines"] = std::move(arr);
  }

  // Design vertical profiles (REQ-521): the PVIs and the alignment id each belongs to. A deleted alignment's id is kept,
  // so the profile reports "alignment missing" rather than vanishing (REQ-521.7). Omitted when there are none.
  if (!st.drawing.profiles.empty()) {
    json arr = json::array();
    for (const alignment::VerticalProfile& p : st.drawing.profiles) {
      json o;
      o["id"] = p.id;
      o["name"] = p.name;
      o["alignmentId"] = p.alignmentId;
      json pvis = json::array();
      for (const alignment::VerticalPoint& q : p.points)
        pvis.push_back(json::array({q.station, q.elevation, q.curveLength}));
      o["points"] = std::move(pvis);
      arr.push_back(std::move(o));
    }
    doc["designProfiles"] = std::move(arr);
  }

  if (!st.drawing.surfaceProfiles.empty()) {
    json profiles = json::array();
    for (const CadSurfaceProfile& profile : st.drawing.surfaceProfiles) {
      json p;
      p["id"] = profile.id; p["name"] = profile.name; p["surfaceId"] = profile.surfaceId;
      p["alignmentId"] = profile.alignmentId; p["sampleInterval"] = profile.sampleInterval;
      p["viewX"] = profile.viewX; p["viewY"] = profile.viewY;
      p["horizontalScale"] = profile.horizontalScale; p["verticalScale"] = profile.verticalScale;
      p["stations"] = profile.stations; p["elevations"] = profile.elevations;
      p["viewEntityIds"] = profile.viewEntityIds;
      profiles.push_back(std::move(p));
    }
    doc["surfaceProfiles"] = std::move(profiles);
  }

  // Piping networks (issue #486 increment B3 / REQ-345). Additive and omitted when there are none,
  // same ADR-020 (d) shape as pipeRuns just above — a network is metadata only (a name plus indices
  // into pipeRuns), never geometry.
  if (!st.drawing.cadPipingSystems.empty()) {
    json pipingSystems = json::array();
    for (const CadPipingSystem& sys : st.drawing.cadPipingSystems) {
      json o;
      o["name"] = sys.name;
      o["pipeRunIndices"] = sys.pipeRunIndices;
      pipingSystems.push_back(std::move(o));
    }
    doc["pipingSystems"] = std::move(pipingSystems);
  }

  // TIN surfaces (REQ-068). Additive and omitted when there are none, so a pre-REQ-068 drawing still
  // serializes byte-identically — the same ADR-020 (d) precedent the mesh section above follows.
  //
  // The triangulation is written out rather than rebuilt on load, for two reasons: rebuilding would
  // make opening a drawing depend on its point groups still resolving the same way, and REQ-068's
  // acceptance requires vertex positions to reload **bit-identically**, which only storing them can
  // guarantee. Nothing here is rounded or reformatted on the way out.
  if (!st.drawing.cadSurfaces.empty()) {
    json surfaces = json::array();
    for (const CadSurface& s : st.drawing.cadSurfaces) {
      json o;
      o["name"] = s.name;
      if (s.reducedDisplayLod)
        o["reducedDisplayLod"] = true;
      if (s.dataShortcutReadOnly) {
        o["dataShortcut"] = {{"drawing", s.dataShortcutDrawing},
                             {"surfaceId", s.dataShortcutSurfaceId}};
      }
      if (s.gradingGroup) {
        o["gradingMembers"] = json::array();
        for (const auto &member : s.gradingMembers) {
          json row = {{"gradingId", member.gradingId},
                      {"strips", member.strips ? json(*member.strips) : json::array()}};
          if (member.infill) row["infill"] = true;
          o["gradingMembers"].push_back(std::move(row));
        }
      }
      // REQ-070: the style is a reference by name, and it is omitted when empty so a surface that
      // has never been given one writes exactly the bytes it wrote before styles existed.
      if (!s.styleName.empty())
        o["styleName"] = s.styleName;
      o["sourcePointGroups"] = s.sourcePointGroups;
      // REQ-086: linked point files travel with their layout, because a point file does not describe
      // its own column order and a link that re-guessed would swap northing for easting on reload.
      json pointFiles = json::array();
      for (const CadSurfacePointFile& pf : s.sourcePointFiles) {
        json pfo;
        pfo["path"] = pf.path;
        pfo["layoutIndex"] = pf.layoutIndex;
        pfo["skipFirstRow"] = pf.skipFirstRow;
        pointFiles.push_back(std::move(pfo));
      }
      o["sourcePointFiles"] = std::move(pointFiles);
      // REQ-069: breaklines/boundaries are stored by stable entity id (REQ-076), never index —
      // the same rule every other cross-object reference in this file follows.
      //
      // REQ-075 gave both a descriptive string, so breaklines became objects like boundaries already
      // were. The old `breaklineIds` array of bare numbers is still READ below; it is no longer
      // written, so a file makes exactly one trip through the change.
      json breaklines = json::array();
      for (const CadSurfaceBreakline& bl : s.breaklines) {
        json blo;
        blo["entityId"] = bl.entityId;
        blo["description"] = bl.description;
        breaklines.push_back(std::move(blo));
      }
      o["breaklines"] = std::move(breaklines);
      json corrections = json::array();
      for (const CadSurfaceCrossingCorrection& correction : s.crossingCorrections) {
        json co;
        co["entityA"] = correction.entityA;
        co["entityB"] = correction.entityB;
        co["x"] = correction.x;
        co["y"] = correction.y;
        co["customElevation"] = correction.customElevation;
        switch (correction.kind) {
        case CadSurfaceCrossingCorrection::Kind::Higher: co["kind"] = "higher"; break;
        case CadSurfaceCrossingCorrection::Kind::Lower: co["kind"] = "lower"; break;
        case CadSurfaceCrossingCorrection::Kind::Average: co["kind"] = "average"; break;
        case CadSurfaceCrossingCorrection::Kind::Custom: co["kind"] = "custom"; break;
        case CadSurfaceCrossingCorrection::Kind::TrimA: co["kind"] = "trimA"; break;
        case CadSurfaceCrossingCorrection::Kind::TrimB: co["kind"] = "trimB"; break;
        }
        corrections.push_back(std::move(co));
      }
      if (!corrections.empty()) o["crossingCorrections"] = std::move(corrections);
      json contours = json::array();
      for (const CadSurfaceBreakline& c : s.contourSources) {
        json co;
        co["entityId"] = c.entityId;
        co["description"] = c.description;
        contours.push_back(std::move(co));
      }
      o["contourSources"] = std::move(contours);
      json boundaries = json::array();
      for (const CadSurfaceBoundary& b : s.boundaries) {
        json bo;
        bo["entityId"] = b.entityId;
        bo["kind"] = b.kind == CadBoundaryKind::Outer ? "outer"
                    : b.kind == CadBoundaryKind::Hide  ? "hide"
                    : b.kind == CadBoundaryKind::Show  ? "show"
                    : b.kind == CadBoundaryKind::Mask  ? "mask"
                                                       : "clip";
        bo["name"] = b.name;
        boundaries.push_back(std::move(bo));
      }
      o["boundaries"] = std::move(boundaries);
      if (s.kind != SurfaceKind::Tin)
        o["kind"] = s.kind == SurfaceKind::Grid         ? "grid"
                    : s.kind == SurfaceKind::TinVolume  ? "tinVolume"
                    : s.kind == SurfaceKind::GridVolume ? "gridVolume"
                                                        : "corridor";
      if (!s.description.empty())
        o["description"] = s.description;
      if (s.kind == SurfaceKind::Grid || s.kind == SurfaceKind::GridVolume) {
        o["gridOriginX"] = s.gridOriginX;
        o["gridOriginY"] = s.gridOriginY;
        o["gridSpacingX"] = s.gridSpacingX;
        o["gridSpacingY"] = s.gridSpacingY;
        o["gridCols"] = s.gridCols;
        o["gridRows"] = s.gridRows;
        o["gridZ"] = s.gridZ;
      }
      if (!s.swappedEdgePicks.empty()) {
        json swaps = json::array();
        for (const auto& p : s.swappedEdgePicks) {
          json sp;
          sp["x"] = p.first;
          sp["y"] = p.second;
          swaps.push_back(std::move(sp));
        }
        o["swappedEdgePicks"] = std::move(swaps);
      }
      if (!s.deletedEdgePicks.empty()) {
        json delsE = json::array();
        for (const auto& p : s.deletedEdgePicks) {
          json sp;
          sp["x"] = p.first;
          sp["y"] = p.second;
          delsE.push_back(std::move(sp));
        }
        o["deletedEdgePicks"] = std::move(delsE);
      }
      if (!s.addedPointXyz.empty())
        o["addedPointXyz"] = s.addedPointXyz;
      if (!s.deletedPointPicks.empty()) {
        json dels = json::array();
        for (const auto& p : s.deletedPointPicks) {
          json dp;
          dp["x"] = p.first;
          dp["y"] = p.second;
          dels.push_back(std::move(dp));
        }
        o["deletedPointPicks"] = std::move(dels);
      }
      if (!s.movedPoints.empty()) {
        json moves = json::array();
        for (const auto& m : s.movedPoints) {
          json mo;
          mo["fromX"] = m.fromX;
          mo["fromY"] = m.fromY;
          mo["toX"] = m.toX;
          mo["toY"] = m.toY;
          mo["toZ"] = m.toZ;
          moves.push_back(std::move(mo));
        }
        o["movedPoints"] = std::move(moves);
      }
      json corr = json::array();
      for (const CadSurfaceBreakline& fl : s.corridorFeatureLines) {
        json flo;
        flo["entityId"] = fl.entityId;
        flo["description"] = fl.description;
        corr.push_back(std::move(flo));
      }
      if (!corr.empty())
        o["corridorFeatureLines"] = std::move(corr);
      if (!s.volumeBaseName.empty())
        o["volumeBaseName"] = s.volumeBaseName;
      if (!s.volumeComparisonName.empty())
        o["volumeComparisonName"] = s.volumeComparisonName;
      if (s.importedFixedTin) o["importedFixedTin"] = true;
      if (s.tin) {
        o["verts"] = s.tin->vertsXyz;
        o["indices"] = s.tin->indices;
      }
      surfaces.push_back(std::move(o));
    }
    doc["surfaces"] = std::move(surfaces);
    json surfAttrs = json::array();
    for (const auto& a : st.drawing.cadSurfaceAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      surfAttrs.push_back(std::move(o));
    }
    doc["surfaceAttrs"] = std::move(surfAttrs);
  }
  if (!st.drawing.cadRasterImages.empty()) {
    json images = json::array();
    for (const CadRasterImage& image : st.drawing.cadRasterImages) {
      images.push_back({{"id", image.id}, {"surfaceId", image.surfaceId}, {"path", image.path},
                        {"layer", image.layer}, {"insX", image.insX}, {"insY", image.insY},
                        {"width", image.width}, {"height", image.height},
                        {"rotationRad", image.rotationRad}, {"pixelW", image.pixelW},
                        {"pixelH", image.pixelH}});
    }
    doc["modelImages"] = std::move(images);
  }
  doc["pdfAttachments"] = PdfAttachmentsToJson(st.drawing.pdfAttachments);
  json fillAttrs = json::array();
  for (const auto& a : st.drawing.cadFilledRegionAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    fillAttrs.push_back(std::move(o));
  }
  doc["filledRegionAttrs"] = std::move(fillAttrs);

  json layers = json::array();
  for (const auto& r : st.drawing.drawingLayerTable) {
    json o;
    CadLayerRowToJson(r, o);
    layers.push_back(std::move(o));
  }
  doc["layers"] = std::move(layers);

  json survey = json::array();
  // REQ-376 / ADR-065 (c): a project drawing's trailer carries no points, only its rules and overrides.
  const std::vector<SurveyPoint> noPoints;
  for (const auto& p : ProjectOwnsActiveTabPoints(st) ? noPoints : st.drawing.surveyPoints) {
    json o;
    o["id"] = p.id;
    o["easting"] = p.easting;
    o["northing"] = p.northing;
    o["elevation"] = p.elevation;
    o["description"] = p.description;
    o["rawDescription"] = p.rawDescription;  // REQ-066; additive, no format-version bump
    o["layer"] = p.layer;
    o["labelStyle"] = static_cast<int>(p.labelStyle);
    o["styleName"] = p.styleName;
    o["labelStyleName"] = p.labelStyleName;
    o["labelMtextAnnId"] = p.labelMtextAnnId;  // annotation entity id since REQ-076, not an index
    survey.push_back(std::move(o));
  }
  doc["surveyPoints"] = std::move(survey);
  {
    json styles = json::array();
    for (const SurveyPointStyleDefinition& style : st.drawing.surveyPointStyles) {
      json item;
      item["name"] = style.name;
      item["crossSpanPlottedInches"] = style.crossSpanPlottedInches;
      item["color"] = style.color;
      item["labelStyleName"] = style.labelStyleName;
      item["markerVisible"] = style.markerVisible;
      item["labelVisible"] = style.labelVisible;
      item["annotative"] = style.annotative;
      item["hasExplicitMarkerGeometry"] = style.hasExplicitMarkerGeometry;
      item["markerType"] = style.markerType;
      item["customMarker"] = style.customMarker;
      item["markerOverlay"] = style.markerOverlay;
      item["markerSizeType"] = style.markerSizeType;
      item["markerOrientation"] = style.markerOrientation;
      item["markerDisplay3dType"] = style.markerDisplay3dType;
      item["markerSize"] = style.markerSize;
      item["markerRotationRad"] = style.markerRotationRad;
      item["markerFixedScale"] = style.markerFixedScale;
      item["markerElevation"] = style.markerElevation;
      item["markerScaleFactor"] = style.markerScaleFactor;
      item["markerBlockName"] = style.markerBlockName;
      item["displayComponents"] = json::array();
      for (const auto& component : style.displayComponents)
        item["displayComponents"].push_back({{"visible", component.visible}, {"color", component.color},
            {"layer", component.layer}, {"linetype", component.linetype},
            {"lineweight", component.lineweight}, {"linetypeScale", component.linetypeScale}});
      styles.push_back(std::move(item));
    }
    doc["surveyPointStyles"] = std::move(styles);
  }
  {
    json styles = json::array();
    for (const SurveyPointLabelStyleDefinition& style : st.drawing.surveyPointLabelStyles) {
      json item;
      item["name"] = style.name;
      json templates;
      SurveyLabelTemplatesToJson(style.templates, templates);
      item["templates"] = std::move(templates);
      item["fontFamily"] = style.fontFamily;
      item["textHeightPlottedInches"] = style.textHeightPlottedInches;
      item["color"] = style.color;
      item["visible"] = style.visible;
      item["civilTextContents"] = style.civilTextContents;
      styles.push_back(std::move(item));
    }
    doc["surveyPointLabelStyles"] = std::move(styles);
  }
  doc["createPointsNextId"] = st.drawing.createPointsNextId;
  if (!st.drawing.pointVisibility.IsDefault()) {  // REQ-377: a project drawing's point visibility rules; additive
    const projpts::Rules& r = st.drawing.pointVisibility;
    json v;
    v["idRanges"] = r.idRanges;
    v["description"] = r.description;
    v["useElevation"] = r.useElevation;
    v["elevMin"] = r.elevMin;
    v["elevMax"] = r.elevMax;
    v["group"] = r.group;
    v["sourceDrawing"] = r.sourceDrawing;
    v["shown"] = projpts::IdsToText(r.shown);
    v["hidden"] = projpts::IdsToText(r.hidden);
    doc["pointVisibility"] = std::move(v);
  }
  json cpo;
  CreatePointsOptionsToJson(st.drawing.createPointsOpts, cpo);
  doc["createPointsOptions"] = std::move(cpo);

  // Saved view (REQ-055): reopen the drawing looking at what the user left on screen.
  // The pan is the view CENTRE in local storage space, but it is written in WORLD coordinates —
  // loading may rebase the document origin (MaybeRebaseLargeCoordinates), which would silently move a
  // local pan somewhere else in the drawing. World coordinates are invariant under that rebase.
  json view;
  view["panWorldX"] = st.viewportPanX + st.drawing.worldDocumentOriginX;
  view["panWorldY"] = st.viewportPanY + st.drawing.worldDocumentOriginY;
  view["zoom"] = st.viewportZoom;
  // Camera orientation and work plane (REQ-058), additive and omitted at their defaults so a
  // drawing that was never orbited still serializes exactly as before.
  if (st.viewportPanZ != 0.0)
    view["panZ"] = st.viewportPanZ;
  if (st.viewportAzimuthDeg != 0.f)
    view["azimuthDeg"] = st.viewportAzimuthDeg;
  if (st.viewportElevationDeg != 90.f)
    view["elevationDeg"] = st.viewportElevationDeg;
  if (st.viewportRollDeg != 0.f)  // #153: screen roll under a tilted-UCS PLAN
    view["rollDeg"] = st.viewportRollDeg;
  // Projection (REQ-309), additive and omitted at its default for the same reason as the camera
  // keys above: a drawing that was never switched to perspective still serializes exactly as
  // before, and a build that predates this key reads such a file unchanged.
  if (st.viewportProjection != Camera::Projection::Orthographic)
    view["projection"] = "perspective";
  if (st.viewportFovDeg != kDefaultFovDeg)
    view["fovDeg"] = st.viewportFovDeg;
  // The UCS (REQ-154), additive and omitted at its default for the same reason as the camera keys
  // above: a drawing that never used UCS still serializes byte-for-byte as before.
  //
  // `ucsElevation` is still written whenever the frame is a plain elevation change, so a drawing
  // saved by this build still opens correctly in one that predates the full UCS. Newer builds
  // prefer the `ucs` object and only fall back to `ucsElevation` when it is absent.
  auto writeUcs = [](const ucs::Ucs& u) { return UcsFrameToJson(u); };
  // REQ-155: while floating model space is entered, st.activeUcs is a VIEWPORT's frame — the
  // drawing's own UCS is parked in the stash. Persist the drawing-scoped one.
  const ucs::Ucs& drawUcs = CadDrawingScopedUcs(st);
  if (!ucs::IsWorld(drawUcs)) {
    view["ucs"] = writeUcs(drawUcs);
    // A pure elevation change — world axes, origin only in Z — is exactly what the old key meant,
    // so that (and only that) case stays readable by an older build.
    const bool elevationOnly = ucs::IsWorld(ucs::WithOrigin(drawUcs, {0.0, 0.0, 0.0})) &&
                               drawUcs.origin.x == 0.0 && drawUcs.origin.y == 0.0;
    if (elevationOnly)
      view["ucsElevation"] = drawUcs.origin.z;
  }
  if (st.ucsFollow)
    view["ucsFollow"] = true;
  if (!st.drawing.ucsNamed.empty()) {
    json named = json::array();
    for (const NamedUcs& n : st.drawing.ucsNamed) {
      json entry = writeUcs(n.frame);
      entry["name"] = n.name;
      named.push_back(std::move(entry));
    }
    view["namedUcs"] = std::move(named);
  }
  // Named views (REQ-106), additive and omitted when empty for the same reason as the keys above: a
  // drawing that never saved a view serializes byte-for-byte as it did before this existed, so no
  // format-version bump is needed (the ADR-020 (d) / ADR-025 (g) precedent).
  if (!st.drawing.namedViews.empty()) {
    json views = json::array();
    for (const NamedView& v : st.drawing.namedViews) {
      json e;
      e["name"] = v.name;
      e["panX"] = v.panX;
      e["panY"] = v.panY;
      if (v.panZ != 0.0)
        e["panZ"] = v.panZ;
      e["zoom"] = v.zoom;
      e["azimuthDeg"] = v.azimuthDeg;
      e["elevationDeg"] = v.elevationDeg;
      if (v.rollDeg != 0.f)  // #153
        e["rollDeg"] = v.rollDeg;
      // Projection rides with the view too (REQ-309) — without it a view saved in perspective
      // would silently restore as orthographic. Omitted at the default, like the keys above.
      if (v.projection != Camera::Projection::Orthographic)
        e["projection"] = "perspective";
      if (v.fovDeg != kDefaultFovDeg)
        e["fovDeg"] = v.fovDeg;
      // The frame rides with the view (REQ-106). Omitted at World so the common case stays compact.
      if (!ucs::IsWorld(v.ucs))
        e["ucs"] = writeUcs(v.ucs);
      views.push_back(std::move(e));
    }
    view["namedViews"] = std::move(views);
  }
  if (!st.activeViewName.empty())
    view["activeViewName"] = st.activeViewName;
  doc["view"] = std::move(view);

  root["document"] = std::move(doc);

  json settings;
  settings["surveyPointCrossSpanPlottedInches"] = st.surveyPointCrossSpanPlottedInches;
  settings["surveyPointShowIdInViewport"] = st.surveyPointShowIdInViewport;
  settings["surveyPointLabelPlottedHeightInches"] = st.surveyPointLabelPlottedHeightInches;
  settings["surveyLabelOffsetEastPlottedIn"] = st.surveyLabelOffsetEastPlottedIn;
  settings["surveyLabelOffsetNorthPlottedIn"] = st.surveyLabelOffsetNorthPlottedIn;
  settings["surveyLabelBoxWidthPlottedIn"] = st.surveyLabelBoxWidthPlottedIn;
  settings["surveyLabelBoxHeightPlottedIn"] = st.surveyLabelBoxHeightPlottedIn;
  settings["surveyLabelLeaderArrowPx"] = st.surveyLabelLeaderArrowPx;
  json tpl;
  SurveyLabelTemplatesToJson(st.surveyLabelTemplates, tpl);
  settings["surveyLabelTemplates"] = std::move(tpl);

  settings["viewportCrosshairR"] = st.viewportCrosshairR;
  settings["viewportCrosshairG"] = st.viewportCrosshairG;
  settings["viewportCrosshairB"] = st.viewportCrosshairB;
  settings["viewportBgR"] = st.viewportBgR;
  settings["viewportBgG"] = st.viewportBgG;
  settings["viewportBgB"] = st.viewportBgB;
  settings["viewportCrosshairArmFracX"] = st.viewportCrosshairArmFracX;
  settings["viewportCrosshairArmFracY"] = st.viewportCrosshairArmFracY;
  settings["viewportCrosshairPickHalfPxX"] = st.viewportCrosshairPickHalfPxX;
  settings["viewportCrosshairPickHalfPxY"] = st.viewportCrosshairPickHalfPxY;
  settings["viewportCrosshairHairPx"] = st.viewportCrosshairHairPx;
  // REQ-310. Written UNCONDITIONALLY, like every other key in this settings block — and unlike the
  // REQ-309 camera keys in the view block, which are omitted at their defaults to keep an un-orbited
  // drawing byte-identical.
  //
  // The difference matters and was found by a test, not by reading: `b()` below only assigns when
  // the key is PRESENT, so a conditionally-written key that is absent leaves whatever the current
  // session already had. Opening a drawing saved with the 3D crosshair OFF, from a session with it
  // ON, then kept it ON — the file silently failed to describe its own state.
  settings["viewportCrosshair3d"] = st.viewportCrosshair3d;

  settings["viewportTextMinPx"] = st.viewportTextMinPx;
  settings["viewportTextMaxPx"] = st.viewportTextMaxPx;
  settings["viewportMtextMinPx"] = st.viewportMtextMinPx;
  settings["viewportMtextMaxPx"] = st.viewportMtextMaxPx;

  settings["viewportDimExtLinePx"] = st.viewportDimExtLinePx;
  settings["viewportDimDimLinePx"] = st.viewportDimDimLinePx;
  settings["viewportDimArrowScale"] = st.viewportDimArrowScale;
  settings["viewportDimTextMinPx"] = st.viewportDimTextMinPx;
  settings["viewportDimTextMaxPx"] = st.viewportDimTextMaxPx;

  settings["objectSnapEnabled"] = st.objectSnapEnabled;
  settings["objectSnapEndpoint"] = st.objectSnapEndpoint;
  settings["objectSnapMidpoint"] = st.objectSnapMidpoint;
  settings["objectSnapCenter"] = st.objectSnapCenter;
  settings["objectSnapQuadrant"] = st.objectSnapQuadrant;
  settings["objectSnapStation"] = st.objectSnapStation;
  settings["objectSnapNode"] = st.objectSnapNode;
  settings["objectSnapPerpendicular"] = st.objectSnapPerpendicular;
  settings["objectSnapSurveyPoint"] = st.objectSnapSurveyPoint;
  settings["objectSnapGeometricCenter"] = st.objectSnapGeometricCenter;
  settings["viewportVisualStyle"] = static_cast<int>(st.viewportVisualStyle);
  settings["objectSnapIntersection"] = st.objectSnapIntersection;
  settings["objectSnapApparentIntersection"] = st.objectSnapApparentIntersection;
  settings["objectSnapSurface"] = st.objectSnapSurface;
  settings["objectSnapSolid"] = st.objectSnap3dEnabled;  // REQ-325/#395: standalone `.gs` was retired;
                                                          // this key remains in DWG payload JSON and
                                                          // `.gst` templates for compatibility.
  settings["viewportSolidIsolines"] = st.viewportSolidIsolines;
  settings["objectSnapAperturePx"] = st.objectSnapAperturePx;
  settings["objectSnapGlyphHalfPx"] = st.objectSnapGlyphHalfPx;

  root["settings"] = std::move(settings);
  return root;
}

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

void ApplySettingsFromJson(AppCommandState& st, const json& s) {
  if (!s.is_object())
    return;
  auto num = [](const json& j, const char* k, float* out) {
    if (j.contains(k) && j[k].is_number())
      *out = j[k].get<float>();
  };
  auto b = [](const json& j, const char* k, bool* out) {
    if (j.contains(k) && j[k].is_boolean())
      *out = j[k].get<bool>();
  };

  num(s, "surveyPointCrossSpanPlottedInches", &st.surveyPointCrossSpanPlottedInches);
  b(s, "surveyPointShowIdInViewport", &st.surveyPointShowIdInViewport);
  num(s, "surveyPointLabelPlottedHeightInches", &st.surveyPointLabelPlottedHeightInches);
  num(s, "surveyLabelOffsetEastPlottedIn", &st.surveyLabelOffsetEastPlottedIn);
  num(s, "surveyLabelOffsetNorthPlottedIn", &st.surveyLabelOffsetNorthPlottedIn);
  num(s, "surveyLabelBoxWidthPlottedIn", &st.surveyLabelBoxWidthPlottedIn);
  num(s, "surveyLabelBoxHeightPlottedIn", &st.surveyLabelBoxHeightPlottedIn);
  num(s, "surveyLabelLeaderArrowPx", &st.surveyLabelLeaderArrowPx);
  if (s.contains("surveyLabelTemplates") && s["surveyLabelTemplates"].is_object())
    st.surveyLabelTemplates = SurveyLabelTemplatesFromJson(s["surveyLabelTemplates"]);

  num(s, "viewportCrosshairR", &st.viewportCrosshairR);
  num(s, "viewportCrosshairG", &st.viewportCrosshairG);
  num(s, "viewportCrosshairB", &st.viewportCrosshairB);
  num(s, "viewportBgR", &st.viewportBgR);
  num(s, "viewportBgG", &st.viewportBgG);
  num(s, "viewportBgB", &st.viewportBgB);
  num(s, "viewportCrosshairArmFracX", &st.viewportCrosshairArmFracX);
  num(s, "viewportCrosshairArmFracY", &st.viewportCrosshairArmFracY);
  num(s, "viewportCrosshairPickHalfPxX", &st.viewportCrosshairPickHalfPxX);
  num(s, "viewportCrosshairPickHalfPxY", &st.viewportCrosshairPickHalfPxY);
  num(s, "viewportCrosshairHairPx", &st.viewportCrosshairHairPx);
  b(s, "viewportCrosshair3d", &st.viewportCrosshair3d);  // REQ-310; absent = off, as before

  num(s, "viewportTextMinPx", &st.viewportTextMinPx);
  num(s, "viewportTextMaxPx", &st.viewportTextMaxPx);
  num(s, "viewportMtextMinPx", &st.viewportMtextMinPx);
  num(s, "viewportMtextMaxPx", &st.viewportMtextMaxPx);

  num(s, "viewportDimExtLinePx", &st.viewportDimExtLinePx);
  num(s, "viewportDimDimLinePx", &st.viewportDimDimLinePx);
  num(s, "viewportDimArrowScale", &st.viewportDimArrowScale);
  num(s, "viewportDimTextMinPx", &st.viewportDimTextMinPx);
  num(s, "viewportDimTextMaxPx", &st.viewportDimTextMaxPx);

  // Visual style (REQ-064). Read through a range check rather than a raw cast: an out-of-range or
  // hand-edited value must land on the default style, not on an enum value that does not exist.
  if (s.contains("viewportVisualStyle") && s["viewportVisualStyle"].is_number_integer()) {
    const int vsRaw = s["viewportVisualStyle"].get<int>();
    st.viewportVisualStyle = (vsRaw >= 0 && vsRaw <= static_cast<int>(VisualStyle::Shaded))
                                 ? static_cast<VisualStyle>(vsRaw)
                                 : VisualStyle::Wireframe2D;
  }

  b(s, "objectSnapEnabled", &st.objectSnapEnabled);
  b(s, "objectSnapEndpoint", &st.objectSnapEndpoint);
  b(s, "objectSnapMidpoint", &st.objectSnapMidpoint);
  b(s, "objectSnapCenter", &st.objectSnapCenter);
  b(s, "objectSnapQuadrant", &st.objectSnapQuadrant);
  b(s, "objectSnapStation", &st.objectSnapStation);
  b(s, "objectSnapNode", &st.objectSnapNode);
  b(s, "objectSnapPerpendicular", &st.objectSnapPerpendicular);
  b(s, "objectSnapSurveyPoint", &st.objectSnapSurveyPoint);
  b(s, "objectSnapGeometricCenter", &st.objectSnapGeometricCenter);
  b(s, "objectSnapIntersection", &st.objectSnapIntersection);
  b(s, "objectSnapApparentIntersection", &st.objectSnapApparentIntersection);
  b(s, "objectSnapSurface", &st.objectSnapSurface);
  b(s, "objectSnapSolid", &st.objectSnap3dEnabled);  // REQ-325/#395: see save-side comment above.
  // ISOLINES (REQ-313 as amended). Clamped on read, so a hand-edited file cannot ask for a wireframe
  // dense enough to cost the frame budget, and an absent key keeps the default rather than zero -
  // which would silently strip every curved solid back to its edges.
  if (s.contains("viewportSolidIsolines") && s["viewportSolidIsolines"].is_number_integer())
    st.viewportSolidIsolines =
        std::clamp(s["viewportSolidIsolines"].get<int>(), 0, kSolidMaxIsolines);
  num(s, "objectSnapAperturePx", &st.objectSnapAperturePx);
  num(s, "objectSnapGlyphHalfPx", &st.objectSnapGlyphHalfPx);
  st.objectSnapAperturePx = std::clamp(st.objectSnapAperturePx, 4.f, 64.f);
  st.objectSnapGlyphHalfPx = std::clamp(st.objectSnapGlyphHalfPx, 3.f, 48.f);
}

void ApplyDocumentFromJson(AppCommandState& st, const json& doc, std::vector<std::string>& log) {
  st.drawing.worldDocumentOriginX = doc.value("worldDocumentOriginX", 0.0);
  const auto pdfs = doc.find("pdfAttachments");
  st.drawing.pdfAttachments = pdfs == doc.end() ? std::vector<PdfAttachment>{}
      : PdfAttachmentsFromJson(*pdfs, log);
  st.drawing.alignmentStationFormat = alignment::StationFormat{};
  if (doc.contains("stationFormat") && doc["stationFormat"].is_object()) {  // REQ-483.4
    const json& sf = doc["stationFormat"];
    const std::string delim = sf.value("delimiter", std::string("+"));
    st.drawing.alignmentStationFormat.delimiter = delim.empty() ? '\0' : delim[0];
    st.drawing.alignmentStationFormat.digitsRight = std::clamp(sf.value("digits", 2), 1, 6);
    st.drawing.alignmentStationFormat.decimals = std::clamp(sf.value("decimals", 2), 0, 6);
    st.drawing.alignmentStationFormat.prefix = sf.value("prefix", std::string());
    st.drawing.alignmentStationFormat.suffix = sf.value("suffix", std::string());
  }
  st.drawing.worldDocumentOriginY = doc.value("worldDocumentOriginY", 0.0);
  // A legacy file has no counter; 1 is correct there because every entity in it also has no id, so
  // the post-load EnsureEntityIds numbers the whole drawing from 1. EnsureEntityIds independently
  // raises the counter above any id actually present, so a hand-edited or newer file cannot make it
  // hand out an id that is already in use.
  st.nextEntityId = doc.value("nextEntityId", static_cast<std::uint64_t>(1));

  // The section plane (REQ-343 amended, issue #479 acceptance 8). Absent → off, which is a fresh
  // document's and a pre-#479 file's state alike.
  st.viewportSectionClip = false;
  st.viewportSectionClipFrameValid = false;
  st.viewportSectionClipFrame = ucs::Ucs{};
  st.viewportSectionClipOffset = 0.0;
  st.viewportSectionClipFlip = false;
  st.viewportSectionClipExtent = SectionPlaneExtent{};
  st.sectionPlaneSelected = false;
  if (doc.contains("sectionPlane") && doc["sectionPlane"].is_object()) {
    const json& sp = doc["sectionPlane"];
    st.viewportSectionClip = sp.value("active", false);
    if (sp.contains("frame")) {
      ucs::Ucs frame;
      if (UcsFrameFromJson(sp["frame"], &frame)) {
        st.viewportSectionClipFrame = frame;
        st.viewportSectionClipFrameValid = sp.value("frameValid", true);
      }
    }
    st.viewportSectionClipOffset = sp.value("offset", 0.0);
    st.viewportSectionClipFlip = sp.value("flip", false);
    if (sp.contains("extent") && sp["extent"].is_object()) {
      const json& ext = sp["extent"];
      SectionPlaneExtent e;
      e.cu = ext.value("cu", 0.0);
      e.cv = ext.value("cv", 0.0);
      e.halfU = ext.value("halfU", 0.0);
      e.halfV = ext.value("halfV", 0.0);
      e.valid = (e.halfU > 1e-9 && e.halfV > 1e-9);
      st.viewportSectionClipExtent = e;
    }
    // A malformed/non-finite offset must not silently clip the whole model or refuse to load it
    // (REQ-201's "refuse rather than misbehave" applies to a hand-edited file too).
    if (!std::isfinite(st.viewportSectionClipOffset)) {
      st.viewportSectionClip = false;
      st.viewportSectionClipOffset = 0.0;
    }
  }

  // Point groups (REQ-067). Absent in every file written before them → no groups, which is the
  // "legacy `internal document payload` loads unchanged" acceptance condition.
  st.drawing.pointGroups.clear();
  if (doc.contains("pointGroups") && doc["pointGroups"].is_array()) {
    for (const auto& o : doc["pointGroups"]) {
      if (!o.is_object())
        continue;
      PointGroup g;
      g.name = o.value("name", std::string());
      if (g.name.empty())
        continue;  // an unnamed group cannot be referenced or edited; dropping it beats keeping it
      g.rule.idRangesText = o.value("idRanges", std::string());
      g.rule.descriptionMatch = o.value("descriptionMatch", std::string());
      g.rule.rawDescriptionMatch = o.value("rawDescriptionMatch", std::string());
      g.pointStyleName = o.value("pointStyleName", std::string());
      g.labelStyleName = o.value("labelStyleName", std::string());
      g.displayPriority = o.value("displayPriority", 0u);
      g.pointStyleOverride = o.value("pointStyleOverride", false);
      g.labelStyleOverride = o.value("labelStyleOverride", false);
      if (o.contains("explicitIds") && o["explicitIds"].is_array())
        for (const auto& v : o["explicitIds"])
          if (v.is_number_integer())
            g.rule.explicitIds.push_back(v.get<int>());
      st.drawing.pointGroups.push_back(std::move(g));
    }
  }
  st.drawing.modelUnitsPerPlottedInch = doc.value("modelUnitsPerPlottedInch", 50.f);
  st.drawing.drawingInsUnits = doc.value("drawingInsUnits", 2);
  st.drawing.drawingSettings = DrawingSettings{};  // REQ-357: absent or partial → the defaults
  if (doc.contains("drawingSettings") && doc["drawingSettings"].is_object())
    DrawingSettingsFromJson(doc["drawingSettings"], st.drawing.drawingSettings, log);
  // Paper space layouts (REQ-031). Missing/garbage → no layouts, model space (no crash).
  st.drawing.paperLayouts.clear();
  if (doc.contains("paperLayouts") && doc["paperLayouts"].is_array()) {
    for (const auto& o : doc["paperLayouts"]) {
      if (!o.is_object())
        continue;
      PaperLayout l;
      if (o.contains("name") && o["name"].is_string())
        l.name = o["name"].get<std::string>();
      l.portraitWidthIn = o.value("portraitWidthIn", l.portraitWidthIn);
      l.portraitHeightIn = o.value("portraitHeightIn", l.portraitHeightIn);
      l.landscape = o.value("landscape", l.landscape);
      l.presetIdx = o.value("presetIdx", l.presetIdx);
      if (o.contains("pageSetupName") && o["pageSetupName"].is_string())
        l.pageSetupName = o["pageSetupName"].get<std::string>();
      l.plotStyleTablePath = o.value("plotStyleTablePath", l.plotStyleTablePath);
      l.fitToPaper = o.value("fitToPaper", l.fitToPaper);
      l.scaleModelPerPaperIn = o.value("scaleModelPerPaperIn", l.scaleModelPerPaperIn);
      l.plotArea = o.value("plotArea", l.plotArea);
      l.offsetXIn = o.value("offsetXIn", l.offsetXIn);
      l.offsetYIn = o.value("offsetYIn", l.offsetYIn);
      l.centerPlot = o.value("centerPlot", l.centerPlot);
      l.viewPanX = o.value("viewPanX", l.viewPanX);
      l.viewPanY = o.value("viewPanY", l.viewPanY);
      l.viewZoom = o.value("viewZoom", l.viewZoom);
      l.viewInit = o.value("viewInit", l.viewInit);
      if (o.contains("viewports") && o["viewports"].is_array()) {
        for (const auto& vo : o["viewports"]) {
          if (!vo.is_object())
            continue;
          Viewport v;
          v.paperXIn = vo.value("paperXIn", v.paperXIn);
          v.paperYIn = vo.value("paperYIn", v.paperYIn);
          v.paperWIn = vo.value("paperWIn", v.paperWIn);
          v.paperHIn = vo.value("paperHIn", v.paperHIn);
          if (vo.contains("clipBoundary") && vo["clipBoundary"].is_array()) {
            for (const auto& item : vo["clipBoundary"]) {
              if (!item.is_array() || item.size() != 3 || !item[0].is_number() || !item[1].is_number() ||
                  !item[2].is_number()) {
                v.clipBoundary.clear();
                break;
              }
              const float x = item[0].get<float>(), y = item[1].get<float>(), bulge = item[2].get<float>();
              if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(bulge)) {
                v.clipBoundary.clear();
                break;
              }
              v.clipBoundary.push_back({x, y, bulge});
            }
            if (v.clipBoundary.size() >= 2) {
              double twiceArea = 0.0;
              bool validBoundary = true;
              for (size_t i = 0; i < v.clipBoundary.size(); ++i) {
                const auto& a = v.clipBoundary[i];
                const auto& b = v.clipBoundary[(i + 1) % v.clipBoundary.size()];
                ForEachBulgeChord(a.xIn, a.yIn, b.xIn, b.yIn, a.bulge, 16,
                                  [&](double x0, double y0, double x1, double y1) {
                                    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) ||
                                        !std::isfinite(y1)) {
                                      validBoundary = false;
                                      return;
                                    }
                                    twiceArea += x0 * y1 - y0 * x1;
                                  });
              }
              if (!validBoundary || !std::isfinite(twiceArea) || std::fabs(twiceArea) < 1.e-8)
                v.clipBoundary.clear();
            } else if (!v.clipBoundary.empty()) {
              v.clipBoundary.clear();
            }
          }
          v.modelCenterX = vo.value("modelCenterX", v.modelCenterX);
          v.modelCenterY = vo.value("modelCenterY", v.modelCenterY);
          v.scaleModelPerPaperIn = vo.value("scaleModelPerPaperIn", v.scaleModelPerPaperIn);
          v.annotationScaleName = vo.value("annotationScaleName", v.annotationScaleName);
          if (vo.contains("visualStyle") && vo["visualStyle"].is_number_integer()) {
            const int vsRaw = vo["visualStyle"].get<int>();
            v.visualStyle = (vsRaw >= 0 && vsRaw <= static_cast<int>(VisualStyle::Shaded))
                                ? static_cast<VisualStyle>(vsRaw)
                                : VisualStyle::Wireframe2D;
          }
          // REQ-061: per-viewport camera. Absent in a legacy internal document payload -> the defaults (plan view) stand,
          // and ModelToPaperInThroughCamera then reproduces the pre-change projection exactly.
          v.camAzimuthDeg = vo.value("camAzimuthDeg", v.camAzimuthDeg);
          v.camElevationDeg = vo.value("camElevationDeg", v.camElevationDeg);
          v.camRollDeg = vo.value("camRollDeg", v.camRollDeg);
          v.camPerspective = vo.value("camPerspective", v.camPerspective);
          v.camFovDeg = vo.value("camFovDeg", v.camFovDeg);
          // REQ-155: per-viewport active UCS. Absent (legacy internal document payload) or broken -> World, so every
          // pre-REQ-155 file loads with each viewport on the drawing frame, unchanged.
          {
            const auto vu = vo.find("ucs");
            if (vu != vo.end() && !UcsFrameFromJson(*vu, &v.activeUcs))
              v.activeUcs = ucs::Ucs{};
          }
          if (vo.contains("layer") && vo["layer"].is_string())
            v.layer = vo["layer"].get<std::string>();
          v.on = vo.value("on", v.on);
          v.locked = vo.value("locked", v.locked);
          v.hidePlot = vo.value("hidePlot", v.hidePlot);
          if (vo.contains("frozenLayers") && vo["frozenLayers"].is_array()) {
            for (const auto& fl : vo["frozenLayers"]) {
              if (fl.is_string())
                v.frozenLayers.push_back(fl.get<std::string>());
            }
          }
          // REQ-046: per-viewport layer color override (kept as equal-length parallel arrays).
          if (vo.contains("vpColorLayers") && vo["vpColorLayers"].is_array() && vo.contains("vpColorValues") &&
              vo["vpColorValues"].is_array()) {
            const auto& ls = vo["vpColorLayers"];
            const auto& cs = vo["vpColorValues"];
            const size_t n = std::min(ls.size(), cs.size());
            for (size_t k = 0; k < n; ++k) {
              if (ls[k].is_string() && cs[k].is_string()) {
                v.vpColorLayers.push_back(ls[k].get<std::string>());
                v.vpColorValues.push_back(cs[k].get<std::string>());
              }
            }
          }
          l.viewports.push_back(v);
        }
      }
      // Native paper-space geometry (REQ-037). Missing/garbage → empty (no crash); attrs padded to match.
      if (o.contains("paperLines") && o["paperLines"].is_array()) {
        for (const auto& f : o["paperLines"]) {
          if (f.is_number())
            l.paperLines.push_back(f.get<float>());
        }
        if (l.paperLines.size() % 6 != 0)  // drop a trailing partial segment
          l.paperLines.resize(l.paperLines.size() - (l.paperLines.size() % 6));
      }
      if (o.contains("paperLineAttrs") && o["paperLineAttrs"].is_array()) {
        for (const auto& ao : o["paperLineAttrs"])
          if (ao.is_object())
            l.paperLineAttrs.push_back(EntityAttributesFromJson(ao));
      }
      l.paperLineAttrs.resize(l.paperLines.size() / 6);  // keep parallel (default-fill or trim)
      if (o.contains("paperTexts") && o["paperTexts"].is_array()) {
        for (const auto& ao : o["paperTexts"])
          if (ao.is_object())
            l.paperTexts.push_back(CadAnnotationFromJson(ao));
      }
      if (o.contains("paperTextAttrs") && o["paperTextAttrs"].is_array()) {
        for (const auto& ao : o["paperTextAttrs"])
          if (ao.is_object())
            l.paperTextAttrs.push_back(EntityAttributesFromJson(ao));
      }
      l.paperTextAttrs.resize(l.paperTexts.size());  // keep parallel
      // Full paper-space primitive store (REQ-038, ADR-013). Missing → empty; attrs padded to stay parallel.
      {
        auto readAttrs = [&](const char* key, std::vector<EntityAttributes>& dst) {
          if (o.contains(key) && o[key].is_array())
            for (const auto& ao : o[key])
              if (ao.is_object())
                dst.push_back(EntityAttributesFromJson(ao));
        };
        if (o.contains("paperCircles") && o["paperCircles"].is_array()) {
          for (const auto& f : o["paperCircles"])
            if (f.is_number())
              l.paperCircles.push_back(f.get<float>());
          if (l.paperCircles.size() % 3 != 0)
            l.paperCircles.resize(l.paperCircles.size() - (l.paperCircles.size() % 3));
        }
        readAttrs("paperCircleAttrs", l.paperCircleAttrs);
        l.paperCircleAttrs.resize(l.paperCircles.size() / 3);
        if (o.contains("paperArcs") && o["paperArcs"].is_array())
          for (const auto& ao : o["paperArcs"])
            if (ao.is_object())
              l.paperArcs.push_back(CadArcFromJson(ao));
        readAttrs("paperArcAttrs", l.paperArcAttrs);
        l.paperArcAttrs.resize(l.paperArcs.size());
        if (o.contains("paperEllipses") && o["paperEllipses"].is_array())
          for (const auto& eo : o["paperEllipses"])
            if (eo.is_object())
              l.paperEllipses.push_back(CadEllipseFromJson(eo));
        readAttrs("paperEllAttrs", l.paperEllAttrs);
        l.paperEllAttrs.resize(l.paperEllipses.size());
        if (o.contains("paperImages") && o["paperImages"].is_array())
          for (const auto& io : o["paperImages"]) {
            if (!io.is_object() || !io.contains("path") || !io["path"].is_string())
              continue;
            CadRasterImage im;
            im.path = io["path"].get<std::string>();
            im.insX = io.value("insX", 0.f);
            im.insY = io.value("insY", 0.f);
            im.width = io.value("width", 0.f);
            im.height = io.value("height", 0.f);
            im.rotationRad = io.value("rotationRad", 0.f);
            im.pixelW = io.value("pixelW", 0);
            im.pixelH = io.value("pixelH", 0);
            l.paperImages.push_back(im);
          }
        readAttrs("paperImageAttrs", l.paperImageAttrs);
        l.paperImageAttrs.resize(l.paperImages.size());
        if (o.contains("paperPolyOffsets") && o["paperPolyOffsets"].is_array())
          for (const auto& v : o["paperPolyOffsets"])
            if (v.is_number())
              l.paperPolyOffsets.push_back(v.get<int>());
        if (o.contains("paperPolyVerts") && o["paperPolyVerts"].is_array())
          for (const auto& v : o["paperPolyVerts"])
            if (v.is_number())
              l.paperPolyVerts.push_back(v.get<float>());
        if (o.contains("paperPolyVertsBulge") && o["paperPolyVertsBulge"].is_array())
          for (const auto& v : o["paperPolyVertsBulge"])
            if (v.is_number())
              l.paperPolyVertsBulge.push_back(v.get<float>());
        if (o.contains("paperPolyClosed") && o["paperPolyClosed"].is_array())
          for (const auto& v : o["paperPolyClosed"])
            if (v.is_number())
              l.paperPolyClosed.push_back(static_cast<uint8_t>(std::clamp(v.get<int>(), 0, 1)));
        // Drop a malformed offset table (must start at 0 and be monotonic) rather than risk OOB on render.
        const int nPoly = static_cast<int>(l.paperPolyOffsets.size()) - 1;
        if (nPoly < 0 || (!l.paperPolyOffsets.empty() && l.paperPolyOffsets.front() != 0) ||
            (nPoly >= 0 && !l.paperPolyOffsets.empty() &&
             static_cast<size_t>(l.paperPolyOffsets.back()) * 3 != l.paperPolyVerts.size())) {
          l.paperPolyOffsets.clear();
          l.paperPolyVerts.clear();
          l.paperPolyVertsBulge.clear();
          l.paperPolyClosed.clear();
          l.paperPolyAttrs.clear();
        } else {
          readAttrs("paperPolyAttrs", l.paperPolyAttrs);
          l.paperPolyClosed.resize(static_cast<size_t>(std::max(0, nPoly)));
          l.paperPolyAttrs.resize(static_cast<size_t>(std::max(0, nPoly)));
          l.paperPolyVertsBulge.resize(l.paperPolyVerts.size() / 3, 0.f);
        }
        if (o.contains("paperFilledRegions") && o["paperFilledRegions"].is_array())
          for (const auto& el : o["paperFilledRegions"])
            if (el.is_object()) {
              CadFilledRegion fr;
              // "verts" is XY on disk; the store is interleaved XYZ. Paper fills are always
              // Z = 0 (ADR-025 (g)), so expand the pairs with a zero Z.
              if (el.contains("verts")) {
                const auto& pv = el["verts"];
                for (size_t i = 0; i + 1 < pv.size(); i += 2) {
                  fr.vertsXyz.push_back(pv[i + 0].get<double>());
                  fr.vertsXyz.push_back(pv[i + 1].get<double>());
                  fr.vertsXyz.push_back(0.0);
                }
              }
              if (el.contains("loops"))
                for (const auto& v : el["loops"])
                  fr.loopStart.push_back(v.get<int>());
              if (fr.loopStart.empty() && fr.vertsXyz.size() >= 9)  // >= 3 vertices × 3 floats
                fr.loopStart.push_back(0);
              l.paperFilledRegions.push_back(std::move(fr));
            }
        readAttrs("paperFilledRegionAttrs", l.paperFilledRegionAttrs);
        l.paperFilledRegionAttrs.resize(l.paperFilledRegions.size());
        if (o.contains("paperBlockRefs") && o["paperBlockRefs"].is_array())
          for (const auto& br : o["paperBlockRefs"])
            if (br.is_object())
              l.paperBlockRefs.push_back(CadBlockRefFromJson(br));
        readAttrs("paperBlockRefAttrs", l.paperBlockRefAttrs);
        l.paperBlockRefAttrs.resize(l.paperBlockRefs.size());
        if (o.contains("paperSplines") && o["paperSplines"].is_array()) {
          for (const auto& so : o["paperSplines"]) {
            if (!so.is_object())
              continue;
            CadSpline s;
            s.degree = so.value("degree", 3);
            s.periodic = so.value("periodic", false);
            if (so.contains("knots") && so["knots"].is_array())
              for (const auto& k : so["knots"])
                if (k.is_number()) s.knots.push_back(k.get<double>());
            auto readPts = [](const json& list, std::vector<ray3d::Vec3>* out) {
              if (!list.is_array()) return;
              for (const auto& p : list) {
                if (!p.is_array() || p.size() != 3 || !p[0].is_number() || !p[1].is_number() || !p[2].is_number())
                  continue;
                out->push_back({p[0].get<double>(), p[1].get<double>(), p[2].get<double>()});
              }
            };
            if (so.contains("ctrl")) readPts(so["ctrl"], &s.ctrl);
            if (so.contains("fit")) readPts(so["fit"], &s.fit);
            if (so.contains("weights") && so["weights"].is_array())
              for (const auto& w : so["weights"])
                if (w.is_number()) s.weights.push_back(w.get<double>());
            if (spline::Validate(s).empty())
              l.paperSplines.push_back(std::move(s));
          }
        }
        readAttrs("paperSplineAttrs", l.paperSplineAttrs);
        l.paperSplineAttrs.resize(l.paperSplines.size());
        if (o.contains("paperPoints") && o["paperPoints"].is_array()) {
          for (const auto& p : o["paperPoints"]) {
            if (!p.is_array() || p.size() != 3 || !p[0].is_number() || !p[1].is_number() || !p[2].is_number())
              continue;
            l.paperPoints.push_back(CadPoint{p[0].get<double>(), p[1].get<double>(), p[2].get<double>()});
          }
        }
        readAttrs("paperPointAttrs", l.paperPointAttrs);
        l.paperPointAttrs.resize(l.paperPoints.size());
      }
      st.drawing.paperLayouts.push_back(l);
    }
  }
  {
    int asi = doc.value("activeSpaceIndex", kModelSpaceIndex);
    if (asi < 0 || asi >= static_cast<int>(st.drawing.paperLayouts.size()))
      asi = kModelSpaceIndex;
    st.activeSpaceIndex = asi;
    st.lastPaperLayoutIndex =
        st.drawing.paperLayouts.empty() ? 0 : std::max(0, asi < 0 ? 0 : asi);
  }
  st.drawing.savedPageSetups.clear();
  if (doc.contains("savedPageSetups") && doc["savedPageSetups"].is_array()) {
    for (const auto& o : doc["savedPageSetups"]) {
      if (!o.is_object())
        continue;
      PageSetup ps;
      if (o.contains("name") && o["name"].is_string())
        ps.name = o["name"].get<std::string>();
      ps.presetIdx = o.value("presetIdx", ps.presetIdx);
      ps.portraitWidthIn = o.value("portraitWidthIn", ps.portraitWidthIn);
      ps.portraitHeightIn = o.value("portraitHeightIn", ps.portraitHeightIn);
      ps.landscape = o.value("landscape", ps.landscape);
      ps.fitToPaper = o.value("fitToPaper", ps.fitToPaper);
      ps.scaleModelPerPaperIn = o.value("scaleModelPerPaperIn", ps.scaleModelPerPaperIn);
      ps.plotArea = o.value("plotArea", ps.plotArea);
      ps.offsetXIn = o.value("offsetXIn", ps.offsetXIn);
      ps.offsetYIn = o.value("offsetYIn", ps.offsetYIn);
      ps.centerPlot = o.value("centerPlot", ps.centerPlot);
      ps.plotStyleTablePath = o.value("plotStyleTablePath", ps.plotStyleTablePath);
      st.drawing.savedPageSetups.push_back(ps);
    }
  }
  st.drawing.defaultPlottedTextHeightInches = doc.value("defaultPlottedTextHeightInches", 0.125f);
  if (doc.contains("currentLayer") && doc["currentLayer"].is_string())
    st.drawing.currentLayer = doc["currentLayer"].get<std::string>();
  else
    st.drawing.currentLayer = "0";
  // REQ-356: a drawing saved before the current colour existed opens ByLayer, as it was drawn.
  if (doc.contains("currentColor") && doc["currentColor"].is_string() &&
      !doc["currentColor"].get<std::string>().empty())
    st.drawing.currentColor = doc["currentColor"].get<std::string>();
  else
    st.drawing.currentColor = "ByLayer";

  // Named text styles (REQ-044). Read tolerantly: a missing table (older internal document payload) synthesizes "Standard",
  // so existing text — which carries no styleName — renders from its own fields, unchanged.
  const bool hadTextStyles =
      doc.contains("textStyles") && doc["textStyles"].is_array() && !doc["textStyles"].empty();
  st.drawing.textStyles.clear();
  if (hadTextStyles) {
    for (const auto& o : doc["textStyles"]) {
      TextStyle s;
      s.name         = o.value("name", std::string());
      s.fontFamily   = o.value("fontFamily", std::string());
      s.heightInches = o.value("heightInches", 0.125f);
      s.widthFactor  = o.value("widthFactor", 1.f);
      s.obliqueDeg   = o.value("obliqueDeg", 0.f);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) s.props[property.key()] = property.value().get<std::string>();
      }
      s.bold         = o.value("bold", false);
      s.italic       = o.value("italic", false);
      if (!s.name.empty()) st.drawing.textStyles.push_back(std::move(s));
    }
  }
  TextStyles::EnsureStandard(st.drawing.textStyles);
  st.drawing.activeTextStyleName = doc.value("activeTextStyleName", std::string(TextStyles::kStandardName));
  if (!TextStyles::Find(st.drawing.textStyles, st.drawing.activeTextStyleName))
    st.drawing.activeTextStyleName = TextStyles::kStandardName;
  // Keep the active style's height and the new-text default height consistent. For an older file (no
  // table) the synthesized "Standard" inherits the file's default so new-text height is unchanged; for a
  // file that carries styles the active style drives the new-text height.
  if (!hadTextStyles) {
    if (TextStyle* standard = TextStyles::Find(st.drawing.textStyles, TextStyles::kStandardName))
      standard->heightInches = std::max(st.drawing.defaultPlottedTextHeightInches, 1.e-6f);
  } else if (const TextStyle* active = TextStyles::Find(st.drawing.textStyles, st.drawing.activeTextStyleName)) {
    st.drawing.defaultPlottedTextHeightInches = std::max(active->heightInches, 1.e-6f);
  }

  // Named surface styles (REQ-070 / ADR-036 (d)). Read tolerantly, every field with a default: a file
  // with no section synthesizes "Standard" and every surface in it — whose styleName is empty —
  // resolves to it, which is REQ-070's "a legacy `internal document payload` loads unchanged".
  st.drawing.surfaceStyles.clear();
  if (doc.contains("surfaceStyles") && doc["surfaceStyles"].is_array()) {
    const auto componentFromJson = [](const json& o, SurfaceComponentStyle* c) {
      if (!o.is_object())
        return;
      c->visible = o.value("visible", c->visible);
      c->color = o.value("color", c->color);
      c->linetype = o.value("linetype", c->linetype);
      c->lineweightMm = o.value("lineweightMm", c->lineweightMm);
    };
    // Each band carries its own colour, so sorting repairs a hand-edited or corrupt table without
    // repainting anything: AssignBand requires strictly ascending bounds, and a descending pair would
    // otherwise put a value in a band that is not its own. Reordering is the honest fix here; drawing
    // from a table known to violate its own precondition is not.
    const auto bandsFromJson = [](const json& a, std::vector<SurfaceBand>* out) {
      out->clear();
      if (!a.is_array())
        return;
      for (const auto& e : a) {
        if (!e.is_object())
          continue;
        SurfaceBand b;
        b.upperBound = e.value("upperBound", 0.0);
        b.color = e.value("color", std::string("ByLayer"));
        out->push_back(std::move(b));
      }
      std::stable_sort(out->begin(), out->end(),
                       [](const SurfaceBand& x, const SurfaceBand& y) {
                         return x.upperBound < y.upperBound;
                       });
    };
    for (const auto& o : doc["surfaceStyles"]) {
      if (!o.is_object())
        continue;
      // Seeded from the built-in default rather than from a value-initialised SurfaceStyle, so a key
      // REQ-072 adds to this object later reads back as the default it was written against instead of
      // as a zero nobody chose. ADR-020 (d)'s additive read, applied forward as well as backward.
      SurfaceStyle s = SurfaceStyles::StandardSurfaceStyle();
      s.name = o.value("name", std::string());
      if (s.name.empty())
        continue;  // an unnamed style cannot be referenced
      componentFromJson(o.value("triangles", json::object()), &s.triangles);
      componentFromJson(o.value("border", json::object()), &s.border);
      componentFromJson(o.value("majorContour", json::object()), &s.majorContour);
      componentFromJson(o.value("minorContour", json::object()), &s.minorContour);
      componentFromJson(o.value("points", json::object()), &s.points);
      s.minorIntervalFt = o.value("minorIntervalFt", s.minorIntervalFt);
      s.majorIntervalFt = o.value("majorIntervalFt", s.majorIntervalFt);
      // REQ-072 analysis. Absent keys leave the seeded defaults alone — banding off — which is what
      // makes a pre-REQ-072 drawing open with its plain display rather than with a zeroed table.
      if (o.contains("analysisMode")) {
        // An unrecognised mode falls back to None rather than becoming an enum value no switch
        // handles: a file written by a later version must degrade to "not banded", not to undefined.
        const int mode = o.value("analysisMode", 0);
        s.analysisMode = mode == 1   ? SurfaceAnalysisMode::Elevation
                         : mode == 2 ? SurfaceAnalysisMode::Slope
                         : mode == 3 ? SurfaceAnalysisMode::Direction
                         : mode == 4 ? SurfaceAnalysisMode::SlopeAngle
                                     : SurfaceAnalysisMode::None;
      }
      s.slopeArrowsOn = o.value("slopeArrowsOn", s.slopeArrowsOn);
      if (o.contains("userContourFt") && o["userContourFt"].is_array())
        s.userContourFt = o["userContourFt"].get<std::vector<double>>();
      s.contourSmoothPasses = o.value("contourSmoothPasses", s.contourSmoothPasses);
      s.contourLabelSpacingFt = o.value("contourLabelSpacingFt", s.contourLabelSpacingFt);
      if (o.contains("bands"))
        bandsFromJson(o["bands"], &s.bands);
      if (o.contains("arrowBands"))
        bandsFromJson(o["arrowBands"], &s.arrowBands);
      st.drawing.surfaceStyles.push_back(std::move(s));
    }
  }
  SurfaceStyles::EnsureStandard(st.drawing.surfaceStyles);

  st.drawing.alignmentStyles.clear();
  if (doc.contains("alignmentStyles") && doc["alignmentStyles"].is_array()) {
    const auto componentFromJson = [](const json& o, SurfaceComponentStyle* c) {
      if (!o.is_object() || c == nullptr) return;
      if (o.contains("visible") && o["visible"].is_boolean()) c->visible = o["visible"].get<bool>();
      if (o.contains("color") && o["color"].is_string()) c->color = o["color"].get<std::string>();
      if (o.contains("linetype") && o["linetype"].is_string()) c->linetype = o["linetype"].get<std::string>();
      if (o.contains("lineweightMm") && o["lineweightMm"].is_number()) c->lineweightMm = o["lineweightMm"].get<float>();
    };
    for (const auto& o : doc["alignmentStyles"]) {
      if (!o.is_object() || !o.contains("name") || !o["name"].is_string()) continue;
      AlignmentStyle s;
      s.name = o["name"].get<std::string>();
      if (o.contains("tangent")) componentFromJson(o["tangent"], &s.tangent);
      if (o.contains("curve")) componentFromJson(o["curve"], &s.curve);
      if (o.contains("spiral")) componentFromJson(o["spiral"], &s.spiral);
      if (o.contains("ticks")) componentFromJson(o["ticks"], &s.ticks);  // REQ-491; a style saved before these read as defaults
      if (o.contains("majorTickLength") && o["majorTickLength"].is_number()) s.majorTickLength = o["majorTickLength"].get<double>();
      if (o.contains("minorTickLength") && o["minorTickLength"].is_number()) s.minorTickLength = o["minorTickLength"].get<double>();
      if (o.contains("tickSide") && o["tickSide"].is_number_integer()) s.tickSide = std::clamp(o["tickSide"].get<int>(), 0, 2);
      if (o.contains("markers")) componentFromJson(o["markers"], &s.markers);
      if (o.contains("markerHalfSize") && o["markerHalfSize"].is_number()) s.markerHalfSize = o["markerHalfSize"].get<double>();
      s.arrows.visible = false;  // a style saved before arrows existed has none (REQ-491)
      if (o.contains("arrows")) componentFromJson(o["arrows"], &s.arrows);
      if (o.contains("arrowLength") && o["arrowLength"].is_number()) s.arrowLength = o["arrowLength"].get<double>();
      if (o.contains("labelsVisible") && o["labelsVisible"].is_boolean()) s.labelsVisible = o["labelsVisible"].get<bool>();
      if (o.contains("checkSet") && o["checkSet"].is_string()) s.checkSetName = o["checkSet"].get<std::string>();
      if (o.contains("codeMarkers") && o["codeMarkers"].is_array()) {
        for (const auto& m : o["codeMarkers"]) {
          if (!m.is_object() || !m.contains("code") || !m["code"].is_string()) continue;
          AlignmentMarkerSpec spec;
          spec.code = m["code"].get<std::string>();
          if (m.contains("shape") && m["shape"].is_number_integer())
            spec.shape = static_cast<AlignmentMarkerShape>(std::clamp(m["shape"].get<int>(), 0, 4));
          if (m.contains("halfSize") && m["halfSize"].is_number()) spec.halfSize = std::max(0.0, m["halfSize"].get<double>());
          if (m.contains("color") && m["color"].is_string()) spec.color = m["color"].get<std::string>();
          s.codeMarkers.push_back(std::move(spec));
        }
      }
      st.drawing.alignmentStyles.push_back(std::move(s));
    }
  }
  AlignmentStyles::EnsureStandard(st.drawing.alignmentStyles);
  st.drawing.alignmentStyleCurrent = AlignmentStyles::kStandardName;  // REQ-491 current style
  if (doc.contains("alignmentStyleCurrent") && doc["alignmentStyleCurrent"].is_string()) {
    const std::string current = doc["alignmentStyleCurrent"].get<std::string>();
    if (AlignmentStyles::Find(st.drawing.alignmentStyles, current) != nullptr) st.drawing.alignmentStyleCurrent = current;
    else log.push_back("ALIGNMENTSTYLE — current style \"" + current + "\" is missing; using Standard.");
  }

  st.drawing.alignmentLabelSets.clear();
  if (doc.contains("alignmentLabelSets") && doc["alignmentLabelSets"].is_array()) {
    for (const auto& o : doc["alignmentLabelSets"]) {
      if (!o.is_object() || !o.contains("name") || !o["name"].is_string()) continue;
      AlignmentLabelSet s;
      s.name = o["name"].get<std::string>();
      if (o.contains("equationsOn") && o["equationsOn"].is_boolean())
        s.equationsOn = o["equationsOn"].get<bool>();
      if (o.contains("geometryPointsOn") && o["geometryPointsOn"].is_boolean())
        s.geometryPointsOn = o["geometryPointsOn"].get<bool>();
      if (o.contains("designSpeedsOn") && o["designSpeedsOn"].is_boolean())
        s.designSpeedsOn = o["designSpeedsOn"].get<bool>();
      if (o.contains("majorStationsOn") && o["majorStationsOn"].is_boolean())
        s.majorStationsOn = o["majorStationsOn"].get<bool>();
      if (o.contains("minorStationsOn") && o["minorStationsOn"].is_boolean())
        s.minorStationsOn = o["minorStationsOn"].get<bool>();
      if (o.contains("majorInterval") && o["majorInterval"].is_number())
        s.majorInterval = o["majorInterval"].get<double>();
      if (o.contains("minorInterval") && o["minorInterval"].is_number())
        s.minorInterval = o["minorInterval"].get<double>();
      if (o.contains("styles") && o["styles"].is_object()) {  // REQ-492.5
        const json& styles = o["styles"];
        const std::array<std::pair<const char*, std::string*>, 6> items{{
            {"major", &s.majorStyle},       {"geometry", &s.geometryStyle}, {"speeds", &s.speedStyle},
            {"equations", &s.equationStyle}, {"segments", &s.segmentStyle},  {"offsets", &s.offsetStyle}}};
        for (const auto& [key, field] : items)
          if (styles.contains(key) && styles[key].is_string()) *field = styles[key].get<std::string>();
      }
      if (o.contains("geometryCodes") && o["geometryCodes"].is_array())
        for (const auto& c : o["geometryCodes"])
          if (c.is_string()) s.geometryCodes.push_back(c.get<std::string>());
      if (o.contains("geometryItems") && o["geometryItems"].is_array()) {
        for (const auto& it : o["geometryItems"]) {
          if (!it.is_object()) continue;
          AlignmentGeometryLabelItem item;
          if (it.contains("style") && it["style"].is_string()) item.style = it["style"].get<std::string>();
          if (it.contains("codes") && it["codes"].is_array())
            for (const auto& c : it["codes"])
              if (c.is_string()) item.codes.push_back(c.get<std::string>());
          s.extraGeometryItems.push_back(std::move(item));
        }
      }
      s.profileGeometryPointsOn = o.value("profileGeometryPointsOn", false);
      s.superelevationPointsOn = o.value("superelevationPointsOn", false);
      st.drawing.alignmentLabelSets.push_back(std::move(s));
    }
  }
  AlignmentLabelSets::EnsureStandard(st.drawing.alignmentLabelSets);

  st.drawing.alignmentLabelStyles.clear();  // REQ-492.5
  if (doc.contains("alignmentLabelStyles") && doc["alignmentLabelStyles"].is_array()) {
    for (const auto& o : doc["alignmentLabelStyles"]) {
      if (!o.is_object() || !o.contains("name") || !o["name"].is_string()) continue;
      AlignmentLabelStyle s;
      s.name = o["name"].get<std::string>();
      if (o.contains("textStyle") && o["textStyle"].is_string()) s.textStyle = o["textStyle"].get<std::string>();
      if (o.contains("heightInches") && o["heightInches"].is_number()) s.heightInches = o["heightInches"].get<double>();
      if (o.contains("color") && o["color"].is_string()) s.color = o["color"].get<std::string>();
      if (!(s.heightInches > 0.0) || !std::isfinite(s.heightInches)) s.heightInches = AlignmentLabelStyle{}.heightInches;
      if (o.contains("precision") && o["precision"].is_number_integer()) s.precision = std::clamp(o["precision"].get<int>(), -1, 8);
      if (o.contains("prefix") && o["prefix"].is_string()) s.prefix = o["prefix"].get<std::string>();
      if (o.contains("suffix") && o["suffix"].is_string()) s.suffix = o["suffix"].get<std::string>();
      s.viewOriented = o.value("viewOriented", false);
      st.drawing.alignmentLabelStyles.push_back(std::move(s));
    }
  }
  AlignmentLabelStyles::EnsureStandard(st.drawing.alignmentLabelStyles);
  for (AlignmentLabelSet& set : st.drawing.alignmentLabelSets) {  // REQ-492.5: a label set's styles must exist
    for (std::string* ref : AlignmentLabelStyles::References(set)) {
      if (AlignmentLabelStyles::Find(st.drawing.alignmentLabelStyles, *ref) != nullptr) continue;
      log.push_back("ALIGNMENTLABELSET — label set \"" + set.name + "\" references missing label style \"" + *ref +
                    "\"; using Standard.");
      *ref = AlignmentLabelStyles::kStandardName;
    }
  }

  st.drawing.alignmentCheckSets.clear();  // REQ-502
  if (doc.contains("alignmentCheckSets") && doc["alignmentCheckSets"].is_array()) {
    for (const auto& o : doc["alignmentCheckSets"]) {
      alignment::AlignmentCheckSet s;
      if (CheckSetFromJson(o, &s)) st.drawing.alignmentCheckSets.push_back(std::move(s));
    }
  }

  // Dimension style (issue #99). Missing section -> default.
  {
    DimensionStyle ds = DimensionStyles::Default();
    if (doc.contains("dimensionStyle") && doc["dimensionStyle"].is_object()) {
      const auto& o = doc["dimensionStyle"];
      ds.name = o.value("name", ds.name);
      ds.textSizeInches = o.value("textSizeInches", ds.textSizeInches);
      ds.textFont = o.value("textFont", ds.textFont);
      ds.textColor = o.value("textColor", ds.textColor);
      ds.textAlign = static_cast<DimTextAlign>(o.value("textAlign", static_cast<int>(ds.textAlign)));
      ds.dimLineColor = o.value("dimLineColor", ds.dimLineColor);
      ds.dimLineType = o.value("dimLineType", ds.dimLineType);
      ds.extLineColor = o.value("extLineColor", ds.extLineColor);
      ds.extLineType = o.value("extLineType", ds.extLineType);
      ds.arrowSizeInches = o.value("arrowSizeInches", ds.arrowSizeInches);
      ds.arrowType = static_cast<DimArrowType>(o.value("arrowType", static_cast<int>(ds.arrowType)));
      ds.arrowColor = o.value("arrowColor", ds.arrowColor);
      ds.unitFormat = static_cast<DimUnitFormat>(o.value("unitFormat", static_cast<int>(ds.unitFormat)));
      ds.unitPrecision = o.value("unitPrecision", ds.unitPrecision);
      ds.unitScale = o.value("unitScale", ds.unitScale);
      ds.unitSuffix = o.value("unitSuffix", ds.unitSuffix);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) ds.props[property.key()] = property.value().get<std::string>();
      }
    }
    st.drawing.dimensionStyles.clear();
    if (doc.contains("dimensionStyles") && doc["dimensionStyles"].is_array()) {
      for (const auto& o : doc["dimensionStyles"]) {
        if (!o.is_object()) continue;
        DimensionStyle style = DimensionStyles::Default();
        style.name = o.value("name", style.name);
        style.textSizeInches = o.value("textSizeInches", style.textSizeInches);
        style.textFont = o.value("textFont", style.textFont);
        style.textColor = o.value("textColor", style.textColor);
        style.textAlign = static_cast<DimTextAlign>(o.value("textAlign", static_cast<int>(style.textAlign)));
        style.dimLineColor = o.value("dimLineColor", style.dimLineColor);
        style.dimLineType = o.value("dimLineType", style.dimLineType);
        style.extLineColor = o.value("extLineColor", style.extLineColor);
        style.extLineType = o.value("extLineType", style.extLineType);
        style.arrowSizeInches = o.value("arrowSizeInches", style.arrowSizeInches);
        style.arrowType = static_cast<DimArrowType>(o.value("arrowType", static_cast<int>(style.arrowType)));
        style.arrowColor = o.value("arrowColor", style.arrowColor);
        style.unitFormat = static_cast<DimUnitFormat>(o.value("unitFormat", static_cast<int>(style.unitFormat)));
        style.unitPrecision = o.value("unitPrecision", style.unitPrecision);
        style.unitScale = o.value("unitScale", style.unitScale);
        style.unitSuffix = o.value("unitSuffix", style.unitSuffix);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) style.props[property.key()] = property.value().get<std::string>();
      }
        if (std::none_of(st.drawing.dimensionStyles.begin(), st.drawing.dimensionStyles.end(), [&](const DimensionStyle& existing) {
              return existing.name == style.name;
            })) st.drawing.dimensionStyles.push_back(std::move(style));
      }
    }
    if (st.drawing.dimensionStyles.empty()) st.drawing.dimensionStyles.push_back(ds);
    if (const DimensionStyle* active = DimensionStyles::Find(st.drawing.dimensionStyles, ds.name)) ds = *active;
    st.drawing.activeDimensionStyle = ds;
    st.dimStyleDraft = ds;
  }

  {
    MultileaderStyle ms = MultileaderStyles::Default();
    if (doc.contains("multileaderStyle") && doc["multileaderStyle"].is_object()) {
      const auto& o = doc["multileaderStyle"];
      ms.name = o.value("name", ms.name);
      ms.textSizeInches = o.value("textSizeInches", ms.textSizeInches);
      ms.textFont = o.value("textFont", ms.textFont);
      ms.arrowSizeInches = o.value("arrowSizeInches", ms.arrowSizeInches);
      ms.landingGapInches = o.value("landingGapInches", ms.landingGapInches);
      ms.annotativeDefault = o.value("annotativeDefault", false);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) ms.props[property.key()] = property.value().get<std::string>();
      }
    }
    st.drawing.activeMultileaderStyle = ms;
    st.mleaderStyleDraft = ms;
    st.drawing.multileaderStyles.clear();
    if (doc.contains("multileaderStyles") && doc["multileaderStyles"].is_array()) {
      for (const auto& o : doc["multileaderStyles"]) {
        if (!o.is_object()) continue;
        MultileaderStyle style = MultileaderStyles::Default();
        style.name = o.value("name", style.name);
        if (style.name.empty()) continue;
        style.textSizeInches = o.value("textSizeInches", style.textSizeInches);
        style.textFont = o.value("textFont", style.textFont);
        style.arrowSizeInches = o.value("arrowSizeInches", style.arrowSizeInches);
        style.landingGapInches = o.value("landingGapInches", style.landingGapInches);
        style.annotativeDefault = o.value("annotativeDefault", style.annotativeDefault);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) style.props[property.key()] = property.value().get<std::string>();
      }
        if (MultileaderStyles::Find(st.drawing.multileaderStyles, style.name) == nullptr)
          st.drawing.multileaderStyles.push_back(std::move(style));
      }
    }
    if (st.drawing.multileaderStyles.empty()) st.drawing.multileaderStyles.push_back(ms);
    if (MultileaderStyles::Find(st.drawing.multileaderStyles, ms.name) == nullptr)
      st.drawing.multileaderStyles.push_back(ms);
    else if (const MultileaderStyle* active = MultileaderStyles::Find(st.drawing.multileaderStyles, ms.name))
      ms = *active;
    st.drawing.activeMultileaderStyle = ms;
    st.mleaderStyleDraft = ms;
  }
  st.drawing.tableStyles.clear();
  if (doc.contains("tableStyles") && doc["tableStyles"].is_array()) {
    for (const auto& o : doc["tableStyles"]) {
      if (!o.is_object()) continue;
      CadTableStyle style;
      style.name = o.value("name", std::string());
      if (style.name.empty()) continue;
      style.point = o.value("point", false);
      style.headerRow = o.value("headerRow", true);
      style.textHeightInches = o.value("textHeightInches", style.textHeightInches);
      style.columnWidthInches = o.value("columnWidthInches", style.columnWidthInches);
      style.rowHeightInches = o.value("rowHeightInches", style.rowHeightInches);
      style.columnHeaders = o.value("columnHeaders", style.columnHeaders);
      style.columnExpressions = o.value("columnExpressions", style.columnExpressions);
      style.columnWidths = o.value("columnWidths", style.columnWidths);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) style.props[property.key()] = property.value().get<std::string>();
      }
      style.title = o.value("title", style.title);
      style.civilStyleName = o.value("civilStyleName", style.civilStyleName);
      style.textStyleName = o.value("textStyleName", style.textStyleName);
      style.headerTextStyleName = o.value("headerTextStyleName", style.headerTextStyleName);
      style.titleTextStyleName = o.value("titleTextStyleName", style.titleTextStyleName);
      style.headerTextHeightInches = o.value("headerTextHeightInches", style.headerTextHeightInches);
      style.titleTextHeightInches = o.value("titleTextHeightInches", style.titleTextHeightInches);
      style.dataTextColor = o.value("dataTextColor", style.dataTextColor);
      style.headerTextColor = o.value("headerTextColor", style.headerTextColor);
      style.titleTextColor = o.value("titleTextColor", style.titleTextColor);
      style.gridLineColor = o.value("gridLineColor", style.gridLineColor);
      style.borderColor = o.value("borderColor", style.borderColor);
      if (o.contains("pointColumns") && o["pointColumns"].is_array()) {
        for (const auto& column : o["pointColumns"]) {
          const int value = column.get<int>();
          if (value >= 0 && value <= static_cast<int>(CadPointTableColumn::Description))
            style.pointColumns.push_back(static_cast<CadPointTableColumn>(value));
        }
      }
      if (std::none_of(st.drawing.tableStyles.begin(), st.drawing.tableStyles.end(), [&](const CadTableStyle& existing) {
            return existing.name == style.name;
          })) st.drawing.tableStyles.push_back(std::move(style));
    }
  }
  if (st.drawing.tableStyles.empty()) st.drawing.tableStyles = CadTableBuiltinStyles();

  st.drawing.userLinesFlat.clear();
  for (const auto& v : doc["lineVerts"])
    st.drawing.userLinesFlat.push_back(v.get<double>());
  st.drawing.userLineAttrs.clear();
  for (const auto& o : doc["lineAttrs"])
    st.drawing.userLineAttrs.push_back(EntityAttributesFromJson(o));

  // "circles" is cx,cy,r on disk; "circlesZ" is the additive per-circle Z (absent → all flat,
  // which is exactly how every pre-3D drawing loads).
  st.drawing.userCirclesCxCyZR.clear();
  {
    const auto& cxyr = doc["circles"];
    const bool hasZ = doc.contains("circlesZ");
    const auto& cz = hasZ ? doc["circlesZ"] : cxyr;  // cz unread unless hasZ
    size_t ci = 0;
    for (size_t i = 0; i + 2 < cxyr.size(); i += 3, ++ci) {
      st.drawing.pushCircle(CadCircleRecord{cxyr[i + 0].get<double>(), cxyr[i + 1].get<double>(),
                                            hasZ && ci < cz.size() ? cz[ci].get<double>() : 0.0, cxyr[i + 2].get<double>()});
    }
  }
  // The plane normals (REQ-312), from the additive "circlesN" written beside "circles". Absent
  // means every circle is flat, which is exactly how a drawing written before that key existed
  // loads — as the world-XY circles it has always been.
  //
  // CLEARED first, not merely resized. `EnsureCircleNormals` only grows or truncates, so loading a
  // second document over a first would have kept the first document's normals for every index the
  // new one also has. Invisible while every normal in every file was +Z; a real cross-document leak
  // the moment one is not.
  st.drawing.userCircleNormals.clear();
  if (doc.contains("circlesN") && doc["circlesN"].is_array())
    for (const auto& v : doc["circlesN"])
      st.drawing.userCircleNormals.push_back(v.get<float>());
  // Short, long or absent, the side-car ends up matching the circle count, so `docinvariants`
  // cannot fire on a freshly loaded document (REQ-204).
  EnsureCircleNormals(st.drawing.userCircleNormals, st.drawing.circleCount());
  st.drawing.userCircleAttrs.clear();
  for (const auto& o : doc["circleAttrs"])
    st.drawing.userCircleAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.userArcs.clear();
  for (const auto& o : doc["arcs"])
    st.drawing.userArcs.push_back(CadArcFromJson(o));
  st.drawing.userArcAttrs.clear();
  for (const auto& o : doc["arcAttrs"])
    st.drawing.userArcAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.userEllipses.clear();
  for (const auto& o : doc["ellipses"])
    st.drawing.userEllipses.push_back(CadEllipseFromJson(o));
  st.drawing.userEllAttrs.clear();
  for (const auto& o : doc["ellAttrs"])
    st.drawing.userEllAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.userPolylineOffsets.clear();
  for (const auto& v : doc["polylineOffsets"])
    st.drawing.userPolylineOffsets.push_back(v.get<int>());
  st.drawing.userPolylineVerts.clear();
  for (const auto& v : doc["polylineVerts"])
    st.drawing.userPolylineVerts.push_back(v.get<double>());
  // REQ-316 / ADR-047: additive, guarded (no kGsFormatVersion bump) — a pre-ADR-047 file has no
  // "polylineVertsBulge" key and loads with the array left EMPTY, which every reader treats as
  // "all segments straight". Kept empty (not zero-filled) so a straight drawing re-saves identically.
  st.drawing.userPolylineVertsBulge.clear();
  if (doc.contains("polylineVertsBulge"))
    for (const auto& v : doc["polylineVertsBulge"])
      st.drawing.userPolylineVertsBulge.push_back(v.get<float>());
  if (!st.drawing.userPolylineVertsBulge.empty())
    SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
  // REQ-325 / ADR-053, same guarded shape: a file without the key loads with the array EMPTY, which
  // every reader treats as "every segment flat" (GitHub #521).
  st.drawing.userPolylineVertsNormal.clear();
  if (doc.contains("polylineVertsNormal"))
    for (const auto& v : doc["polylineVertsNormal"])
      st.drawing.userPolylineVertsNormal.push_back(v.get<float>());
  if (!st.drawing.userPolylineVertsNormal.empty())
    SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
  st.drawing.userPolylineClosed.clear();
  for (const auto& v : doc["polylineClosed"])
    st.drawing.userPolylineClosed.push_back(static_cast<uint8_t>(std::clamp(v.get<int>(), 0, 1)));
  st.drawing.userPolylineAttrs.clear();
  for (const auto& o : doc["polylineAttrs"])
    st.drawing.userPolylineAttrs.push_back(EntityAttributesFromJson(o));

  // Feature lines (REQ-087). Every key is guarded, unlike the polyline block above, because these
  // arrays are NEW: a drawing written before REQ-087 has none of them and `doc["..."]` on a missing
  // key would throw rather than yield an empty surface.
  st.drawing.featureLineOffsets.clear();
  st.drawing.featureLineVerts.clear();
  st.drawing.featureLineClosed.clear();
  st.drawing.featureLineElevPt.clear();
  st.drawing.featureLineInfo.clear();
  st.drawing.gradingPresets.clear();
  st.drawing.featureLineAttrs.clear();
  if (doc.contains("featureLineOffsets") && doc["featureLineOffsets"].is_array())
    for (const auto& v : doc["featureLineOffsets"])
      st.drawing.featureLineOffsets.push_back(v.get<int>());
  if (doc.contains("featureLineVerts") && doc["featureLineVerts"].is_array())
    for (const auto& v : doc["featureLineVerts"])
      st.drawing.featureLineVerts.push_back(v.get<double>());
  if (doc.contains("featureLineClosed") && doc["featureLineClosed"].is_array())
    for (const auto& v : doc["featureLineClosed"])
      st.drawing.featureLineClosed.push_back(static_cast<uint8_t>(std::clamp(v.get<int>(), 0, 1)));
  if (doc.contains("featureLineElevPt") && doc["featureLineElevPt"].is_array())
    for (const auto& v : doc["featureLineElevPt"])
      st.drawing.featureLineElevPt.push_back(static_cast<uint8_t>(std::clamp(v.get<int>(), 0, 1)));
  if (doc.contains("featureLineInfo") && doc["featureLineInfo"].is_array())
    for (const auto& o : doc["featureLineInfo"]) {
      CadFeatureLineInfo i;
      if (o.is_object()) {
        i.name = o.value("name", std::string());
        i.description = o.value("description", std::string());
        const auto link = o.find("alignmentLink");  // REQ-498.2; a line saved before links read as ordinary
        if (link != o.end() && link->is_object()) {
          i.sourceAlignmentId = link->value("alignmentId", std::uint64_t{0});
          i.sampleInterval = link->value("interval", 10.0);
          i.chordTolerance = link->value("tolerance", 0.01);
          i.hasSurface = link->value("hasSurface", false);
          i.surfaceName = link->value("surface", std::string());
          i.constantZ = link->value("z", 0.0);
          if (!(i.sampleInterval >= 0.0) || !(i.chordTolerance > 0.0)) i.sourceAlignmentId = 0;
        }
        // Issue #997. A definition without a usable baseline or slope is dropped, leaving an
        // ordinary feature line, rather than one that can never be rebuilt.
        const auto g = o.find("grading");
        if (g != o.end() && g->is_object()) {
          CadGradingDefinition d;
          d.baselineId = g->value("baselineId", std::uint64_t{0});
          d.surfaceId = g->value("surfaceId", std::uint64_t{0});
          d.cutRun = g->value("cutRun", 0.0);
          d.fillRun = g->value("fillRun", 0.0);
          d.sideLeft = g->value("sideLeft", true);
          const int target = g->value("target", 0);
          const bool validTarget = target >= 0 && target <= 3;
          if (validTarget) d.target = static_cast<CadGradingDefinition::Target>(target);
          d.targetValue = g->value("targetValue", 0.0);
          d.distanceGradePercent = g->value("distanceGradePercent", 0.0);
          if (d.baselineId != 0 && std::isfinite(d.cutRun) && d.cutRun > 0.0 &&
              std::isfinite(d.fillRun) && d.fillRun > 0.0 &&
              validTarget && std::isfinite(d.targetValue) && std::isfinite(d.distanceGradePercent) &&
              (d.target != CadGradingDefinition::Target::Distance || d.targetValue > 0.0))
            i.grading = d;
        }
      }
      st.drawing.featureLineInfo.push_back(std::move(i));
    }
  if (doc.contains("gradingPresets") && doc["gradingPresets"].is_array())
    for (const auto& o : doc["gradingPresets"]) {
      CadGradingPreset p;
      p.name = o.at("name").get<std::string>();
      p.targetSurfaceId = o.at("targetSurfaceId").get<std::uint64_t>();
      p.cutRun = o.at("cutRun").get<double>();
      p.fillRun = o.at("fillRun").get<double>();
      p.sideLeft = o.at("sideLeft").get<bool>();
      p.target = static_cast<CadGradingDefinition::Target>(o.at("target").get<int>());
      p.targetValue = o.at("targetValue").get<double>();
      p.distanceGradePercent = o.at("distanceGradePercent").get<double>();
      st.drawing.gradingPresets.push_back(std::move(p));
    }
  if (doc.contains("featureLineAttrs") && doc["featureLineAttrs"].is_array())
    for (const auto& o : doc["featureLineAttrs"])
      st.drawing.featureLineAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.cadAnnotations.clear();
  for (const auto& o : doc["annotations"])
    st.drawing.cadAnnotations.push_back(CadAnnotationFromJson(o));
  st.drawing.cadAnnotationAttrs.clear();
  for (const auto& o : doc["annotationAttrs"])
    st.drawing.cadAnnotationAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.cadTables.clear();
  st.drawing.cadTableAttrs.clear();
  if (doc.contains("tables") && doc["tables"].is_array()) {
    for (const auto& o : doc["tables"])
      st.drawing.cadTables.push_back(CadTableFromJson(o));
  }
  if (doc.contains("tableAttrs") && doc["tableAttrs"].is_array()) {
    for (const auto& o : doc["tableAttrs"])
      st.drawing.cadTableAttrs.push_back(EntityAttributesFromJson(o));
  }
  st.drawing.cadTableAttrs.resize(st.drawing.cadTables.size());
  MigrateLegacyAnnotationTables(st);
  CadTableSyncSurveyPointTables(st.drawing.cadTables, st.drawing.tableStyles, st.drawing.modelUnitsPerPlottedInch);

  // Position Markers (REQ-359 item 3). Missing / garbage entries are skipped, never a crash.
  st.drawing.cadPositionMarkers.clear();
  st.drawing.cadPositionMarkerAttrs.clear();
  if (doc.contains("positionMarkers") && doc["positionMarkers"].is_array()) {
    for (const auto& o : doc["positionMarkers"]) {
      if (!o.is_object())
        continue;
      CadPositionMarker m;
      m.x = o.value("x", 0.0);
      m.y = o.value("y", 0.0);
      m.z = o.value("z", 0.f);
      m.latitudeDeg = o.value("lat", 0.0);
      m.longitudeDeg = o.value("lon", 0.0);
      if (o.contains("label") && o["label"].is_object())
        m.label = CadAnnotationFromJson(o["label"]);
      m.label.kind = CadAnnotation::Kind::Mtext;
      st.drawing.cadPositionMarkers.push_back(std::move(m));
    }
  }
  if (doc.contains("positionMarkerAttrs") && doc["positionMarkerAttrs"].is_array()) {
    for (const auto& o : doc["positionMarkerAttrs"])
      st.drawing.cadPositionMarkerAttrs.push_back(EntityAttributesFromJson(o));
  }
  st.drawing.cadPositionMarkerAttrs.resize(st.drawing.cadPositionMarkers.size());

  st.drawing.cadMultileaders.clear();
  st.drawing.cadMultileaderAttrs.clear();
  if (doc.contains("multileaders") && doc["multileaders"].is_array()) {
    for (const auto& o : doc["multileaders"]) {
      if (!o.is_object())
        continue;
      CadMultileader ml;
      ml.arrowSizeWorld = o.value("arrowSizeWorld", ml.arrowSizeWorld);
      ml.labelWidthWorld = o.value("labelWidthWorld", ml.labelWidthWorld);
      ml.labelHeightWorld = o.value("labelHeightWorld", ml.labelHeightWorld);
      if (o.contains("path") && o["path"].is_array()) {
        for (const auto& v : o["path"])
          if (v.is_number())
            ml.pathXyz.push_back(static_cast<float>(v.get<double>()));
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
          std::vector<float> path;
          for (const auto& v : branch)
            if (v.is_number())
              path.push_back(static_cast<float>(v.get<double>()));
          if (path.size() >= 6)
            ml.extraLeaderPaths.push_back(std::move(path));
        }
      }
      if (o.contains("label") && o["label"].is_object())
        ml.label = CadAnnotationFromJson(o["label"]);
      ml.label.kind = CadAnnotation::Kind::Mtext;
      if (ml.pathXyz.size() >= 6)
        st.drawing.cadMultileaders.push_back(std::move(ml));
    }
  }
  if (doc.contains("multileaderAttrs") && doc["multileaderAttrs"].is_array()) {
    for (const auto& o : doc["multileaderAttrs"])
      st.drawing.cadMultileaderAttrs.push_back(EntityAttributesFromJson(o));
  }
  st.drawing.cadMultileaderAttrs.resize(st.drawing.cadMultileaders.size());

  st.drawing.cadSplines.clear();
  st.drawing.cadSplineAttrs.clear();
  if (doc.contains("splines") && doc["splines"].is_array()) {
    const json* attrs = doc.contains("splineAttrs") && doc["splineAttrs"].is_array()
                            ? &doc["splineAttrs"] : nullptr;
    size_t splineIndex = 0;
    for (const auto& o : doc["splines"]) {
      const size_t attrIndex = splineIndex++;
      if (!o.is_object())
        continue;
      CadSpline s = CadSplineFromJson(o);
      if (spline::Validate(s).empty()) {
        st.drawing.cadSplines.push_back(std::move(s));
        st.drawing.cadSplineAttrs.push_back(attrs != nullptr && attrIndex < attrs->size() && (*attrs)[attrIndex].is_object()
                                        ? EntityAttributesFromJson((*attrs)[attrIndex])
                                        : EntityAttributes{});
      }
    }
  }
  st.drawing.cadSplineAttrs.resize(st.drawing.cadSplines.size());

  st.drawing.cadPoints.clear();
  st.drawing.cadPointAttrs.clear();
  if (doc.contains("cadPoints") && doc["cadPoints"].is_array()) {
    const json* attrs = doc.contains("cadPointAttrs") && doc["cadPointAttrs"].is_array()
                            ? &doc["cadPointAttrs"] : nullptr;
    size_t i = 0;
    for (const auto& p : doc["cadPoints"]) {
      const size_t attrIndex = i++;
      if (!p.is_array() || p.size() != 3 || !p[0].is_number() || !p[1].is_number() || !p[2].is_number())
        continue;
      st.drawing.cadPoints.push_back(CadPoint{p[0].get<double>(), p[1].get<double>(), p[2].get<double>()});
      st.drawing.cadPointAttrs.push_back(attrs != nullptr && attrIndex < attrs->size() && (*attrs)[attrIndex].is_object()
                                     ? EntityAttributesFromJson((*attrs)[attrIndex])
                                     : EntityAttributes{});
    }
  }
  st.drawing.cadPointAttrs.resize(st.drawing.cadPoints.size());
  st.drawing.pdMode = doc.value("pdMode", 0);
  st.drawing.pdSize = doc.value("pdSize", 0.0);

  st.drawing.drawingInsUnits = doc.value("drawingInsUnits", st.drawing.drawingInsUnits);
  st.drawing.blockDefs.clear();
  st.drawing.cadBlockRefs.clear();
  st.drawing.cadBlockRefAttrs.clear();
  if (doc.contains("blockDefs") && doc["blockDefs"].is_array()) {
    for (const auto& o : doc["blockDefs"])
      st.drawing.blockDefs.push_back(CadBlockDefFromJson(o));
  }
  if (doc.contains("blockRefs") && doc["blockRefs"].is_array()) {
    for (const auto& o : doc["blockRefs"])
      st.drawing.cadBlockRefs.push_back(CadBlockRefFromJson(o));
  }
  if (doc.contains("blockRefAttrs") && doc["blockRefAttrs"].is_array()) {
    for (const auto& o : doc["blockRefAttrs"])
      st.drawing.cadBlockRefAttrs.push_back(EntityAttributesFromJson(o));
  }
  st.drawing.cadBlockRefAttrs.resize(st.drawing.cadBlockRefs.size());
  if (doc.contains("blockFavorites") && doc["blockFavorites"].is_array())
    st.blockFavorites = doc["blockFavorites"].get<std::vector<std::string>>();
  if (doc.contains("blockRecent") && doc["blockRecent"].is_array())
    st.blockRecent = doc["blockRecent"].get<std::vector<std::string>>();

  // Imported meshes (REQ-063). Guarded with contains(), so a pre-REQ-063 drawing simply has none —
  // the "legacy internal document payload loads unchanged" acceptance condition.
  //
  // Every mesh is VALIDATED before it is stored. A malformed or truncated file must be refused with
  // a specific reason rather than partly loaded (REQ-201): an index that overruns the vertex array
  // would otherwise reach the GPU, where it is an out-of-bounds read rather than an error message.
  st.drawing.cadMeshes.clear();
  st.drawing.cadMeshAttrs.clear();
  if (doc.contains("meshes") && doc["meshes"].is_array()) {
    int meshIdx = 0;
    for (const auto& el : doc["meshes"]) {
      ++meshIdx;
      if (!el.is_object())
        continue;
      auto m = std::make_shared<CadMesh>();
      if (el.contains("verts"))
        m->vertsXyz = el["verts"].get<std::vector<float>>();
      if (el.contains("normals"))
        m->normalsXyz = el["normals"].get<std::vector<float>>();
      if (el.contains("indices"))
        m->indices = el["indices"].get<std::vector<std::uint32_t>>();
      if (el.contains("source"))
        m->sourceName = el["source"].get<std::string>();
      std::vector<std::pair<int, int>> partRanges;
      if (el.contains("parts") && el["parts"].is_array()) {
        for (const auto& jp : el["parts"]) {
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
          partRanges.emplace_back(p.indexBegin, p.indexCount);
          m->parts.push_back(std::move(p));
        }
      }
      const meshgeom::MeshProblem problem =
          meshgeom::ValidateMesh(m->vertsXyz, m->normalsXyz, m->indices, partRanges);
      if (problem != meshgeom::MeshProblem::Ok) {
        log.push_back(std::string("Mesh ") + std::to_string(meshIdx) + " skipped — " +
                      meshgeom::MeshProblemText(problem) + ".");
        continue;
      }
      if (m->normalsXyz.empty() && !m->indices.empty())
        meshgeom::ComputeVertexNormals(m->vertsXyz, m->indices, &m->normalsXyz);
      // One part covering everything, so a mesh saved without parts still draws.
      if (m->parts.empty() && !m->indices.empty()) {
        CadMeshPart p;
        p.indexBegin = 0;
        p.indexCount = static_cast<int>(m->indices.size());
        m->parts.push_back(std::move(p));
      }
      st.drawing.cadMeshes.push_back(std::move(m));
    }
  }
  if (doc.contains("meshAttrs") && doc["meshAttrs"].is_array())
    for (const auto& o : doc["meshAttrs"])
      st.drawing.cadMeshAttrs.push_back(EntityAttributesFromJson(o));
  st.drawing.cadMeshAttrs.resize(st.drawing.cadMeshes.size());  // keep the parallel arrays length-locked

  // Point clouds (REQ-171 / ADR-042). Guarded with contains(), so a pre-REQ-171 drawing simply has
  // none — the "legacy internal document payload loads unchanged" acceptance condition, same as meshes above.
  //
  // A cloud whose points array is not a multiple of 3, or whose parallel colour/intensity array
  // does not match the point count, is refused (REQ-201) rather than loaded with a silently
  // truncated or misaligned channel.
  st.drawing.cadPointClouds.clear();
  st.drawing.cadPointCloudAttrs.clear();
  // Which saved cloud each loaded one is, so `pointCloudAttrs` (a parallel array) stays aligned
  // when a malformed cloud is skipped.
  std::vector<size_t> loadedCloudSources;
  if (doc.contains("pointClouds") && doc["pointClouds"].is_array()) {
    int cloudIdx = 0;
    for (const auto& el : doc["pointClouds"]) {
      ++cloudIdx;
      if (!el.is_object())
        continue;
      auto pc = std::make_shared<CadPointCloud>();
      if (el.contains("points"))
        pc->pointsXyz = el["points"].get<std::vector<double>>();
      if (el.contains("colors"))
        pc->colorsRgb = el["colors"].get<std::vector<float>>();
      if (el.contains("intensity"))
        pc->intensity = el["intensity"].get<std::vector<float>>();
      if (el.contains("source"))
        pc->sourcePath = el["source"].get<std::string>();
      if (el.contains("cloudCache")) {
        pc->cloudCachePath = el["cloudCache"].get<std::string>();
        // Reopen the .gscloud cache to repopulate the octree the LOD renderer needs. A missing or
        // stale cache is a logged degrade to preview-only display, not a load failure (ADR-060 (d))
        // — the drawing still opens, with this one cloud showing only its bounded preview sample
        // until it is re-imported.
        const pointcloudcache::OpenResult reopened = pointcloudcache::Open(pc->cloudCachePath);
        if (reopened.ok) {
          pc->octree = reopened.cache.octree;
        } else {
          log.push_back("Point cloud " + std::to_string(cloudIdx) + " — .gscloud cache unavailable (" +
                        reopened.errorMessage + "); showing preview sample only until re-imported.");
        }
      }
      pc->totalPointCount = el.contains("totalPointCount")
                                 ? el["totalPointCount"].get<std::int64_t>()
                                 : static_cast<std::int64_t>(pc->pointsXyz.size() / 3);
      if (const auto plIt = el.find("placement"); plIt != el.end()) {
        // Where the cache sits in the drawing (issue #1700). A malformed placement is refused with
        // the cloud, as a malformed channel is below: drawing the cache somewhere else would be wrong.
        pointcloud::Placement pl;
        bool plOk = plIt->is_object();  // present but not an object is malformed, not "unplaced"
        const auto read3 = [&](const char* key, double* out) {
          if (!plOk)
            return;
          const auto it = plIt->find(key);
          if (it == plIt->end() || !it->is_array() || it->size() != 3) {
            plOk = false;
            return;
          }
          for (size_t k = 0; k < 3; ++k) {
            if (!(*it)[k].is_number() || !std::isfinite((*it)[k].get<double>())) {
              plOk = false;
              return;
            }
            out[k] = (*it)[k].get<double>();
          }
        };
        read3("origin", pl.origin);
        read3("xAxis", pl.xAxis);
        read3("yAxis", pl.yAxis);
        read3("zAxis", pl.zAxis);
        if (!plOk || !pl.isSimilarity()) {
          log.push_back("Point cloud " + std::to_string(cloudIdx) + " skipped — malformed placement.");
          continue;
        }
        pc->placement = pl;
      }
      const bool colorsOk = pc->colorsRgb.empty() || pc->colorsRgb.size() == pc->pointsXyz.size();
      const bool intensityOk =
          pc->intensity.empty() || pc->intensity.size() == pc->pointsXyz.size() / 3;
      if (pc->pointsXyz.size() % 3 != 0 || !colorsOk || !intensityOk) {
        log.push_back("Point cloud " + std::to_string(cloudIdx) +
                      " skipped — malformed point/colour/intensity array length.");
        continue;
      }
      st.drawing.cadPointClouds.push_back(std::move(pc));
      loadedCloudSources.push_back(static_cast<size_t>(cloudIdx - 1));
    }
  }
  if (doc.contains("pointCloudAttrs") && doc["pointCloudAttrs"].is_array()) {
    const auto& attrs = doc["pointCloudAttrs"];
    for (size_t src : loadedCloudSources)
      st.drawing.cadPointCloudAttrs.push_back(src < attrs.size() ? EntityAttributesFromJson(attrs[src])
                                                                 : EntityAttributes{});
  }
  st.drawing.cadPointCloudAttrs.resize(st.drawing.cadPointClouds.size());  // keep the parallel arrays length-locked

  // B-rep solids (REQ-313 / ADR-045). Guarded, so a drawing written before them simply has none.
  //
  // Every solid is VALIDATED before it is stored, exactly as a mesh is above and for a sharper
  // reason: an invalid solid does not crash, it quietly reports a wrong volume and hands a Phase 4
  // boolean a shape that is not closed. A file that carries one is refused with the kernel's own
  // reason (REQ-201) rather than partly loaded.
  st.drawing.cadSolids.clear();
  st.drawing.cadSolidAttrs.clear();
  st.solidDisplayCache.clear();
  st.solidDisplayGeometry.solids.clear();
  if (doc.contains("solids") && doc["solids"].is_array()) {
    int solidIdx = 0;
    for (const auto& el : doc["solids"]) {
      ++solidIdx;
      brep::Solid s;
      if (!gsio::SolidFromJson(el, &s)) {
        log.push_back("Solid " + std::to_string(solidIdx) + " skipped — the stored topology is malformed.");
        continue;
      }
      const brep::Problem why = brep::Validate(s);
      if (why != brep::Problem::Ok) {
        log.push_back("Solid " + std::to_string(solidIdx) + " skipped — " + brep::ProblemText(why));
        continue;
      }
      st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(s)));
    }
  }
  if (doc.contains("solidAttrs") && doc["solidAttrs"].is_array())
    for (const auto& o : doc["solidAttrs"])
      st.drawing.cadSolidAttrs.push_back(EntityAttributesFromJson(o));
  st.drawing.cadSolidAttrs.resize(st.drawing.cadSolids.size());  // keep the parallel arrays length-locked

  // Pipe runs (issue #486 increment B1 / REQ-345). Guarded, so a drawing written before them
  // simply has none. `pipeRunWorldSolidsSig` is left at its default (0) so the very next
  // `RefreshSolidDisplayGeometry` call rebuilds the swept solids from the loaded path rather than
  // trusting whatever was cached before the load.
  st.drawing.cadPipeRuns.clear();
  st.drawing.cadPipeRunAttrs.clear();
  st.pipeRunWorldSolids.clear();
  st.pipeRunWorldSolidAttrs.clear();
  st.pipeRunWorldSolidOwnerIndex.clear();
  st.pipeRunWorldSolidsSig = 0;
  if (doc.contains("pipeRuns") && doc["pipeRuns"].is_array()) {
    for (const auto& el : doc["pipeRuns"]) {
      CadPipeRun r;
      if (el.contains("vertsXyz") && el["vertsXyz"].is_array())
        r.vertsXyz = el["vertsXyz"].get<std::vector<double>>();
      if (el.contains("name") && el["name"].is_string())
        r.name = el["name"].get<std::string>();
      if (el.contains("nominalSize") && el["nominalSize"].is_string())
        r.nominalSize = el["nominalSize"].get<std::string>();
      // Absent (every drawing written before pipes were hollow) leaves 0, which builds at the
      // schedule-40 wall for the run's size rather than as a rod — D-2026-09-23-a, the user's call.
      if (el.contains("wallThicknessIn") && el["wallThicknessIn"].is_number())
        r.wallThicknessIn = el["wallThicknessIn"].get<double>();
      if (el.contains("pressureClassTag") && el["pressureClassTag"].is_string())
        r.pressureClassTag = el["pressureClassTag"].get<std::string>();
      st.drawing.cadPipeRuns.push_back(std::move(r));
    }
  }
  if (doc.contains("pipeRunAttrs") && doc["pipeRunAttrs"].is_array())
    for (const auto& o : doc["pipeRunAttrs"])
      st.drawing.cadPipeRunAttrs.push_back(EntityAttributesFromJson(o));
  st.drawing.cadPipeRunAttrs.resize(st.drawing.cadPipeRuns.size());  // keep the parallel arrays length-locked

  // Alignments (REQ-480 / REQ-496). Guarded, so a drawing written before them simply has none. An invalid
  // entity (REQ-499: non-positive length or radius) drops THAT alignment; the entity setter refuses what the
  // spec forbids, so a corrupt entity can never be stored.
  st.drawing.alignments.clear();
  if (doc.contains("alignments") && doc["alignments"].is_array()) {
    for (const auto& el : doc["alignments"]) {
      if (!el.is_object()) continue;
      alignment::Alignment a;
      if (el.contains("id") && el["id"].is_number_unsigned()) a.id = el["id"].get<std::uint64_t>();
      if (el.contains("name") && el["name"].is_string()) a.name = el["name"].get<std::string>();
      if (el.contains("description") && el["description"].is_string()) a.description = el["description"].get<std::string>();
      if (el.contains("layer") && el["layer"].is_string()) a.layer = el["layer"].get<std::string>();
      if (el.contains("style") && el["style"].is_string()) a.style = el["style"].get<std::string>();
      if (el.contains("labelSet") && el["labelSet"].is_string()) a.labelSet = el["labelSet"].get<std::string>();
      if (el.contains("type") && el["type"].is_number_integer()) {
        const int t = el["type"].get<int>();
        if (t >= 1 && t <= 5) a.type = static_cast<alignment::AlignmentType>(t);
      }
      if (el.contains("startingStation") && el["startingStation"].is_number())
        a.startingStation = el["startingStation"].get<double>();
      if (el.contains("referenceDistance") && el["referenceDistance"].is_number()) {
        a.hasReference = true;
        a.referenceDistance = el["referenceDistance"].get<double>();
      }
      if (el.contains("metadata") && el["metadata"].is_array()) {
        for (const auto& kv : el["metadata"])
          if (kv.is_array() && kv.size() == 2 && kv[0].is_string() && kv[1].is_string())
            a.metadata.emplace_back(kv[0].get<std::string>(), kv[1].get<std::string>());
      }
      if (el.contains("continuityRequirement") && el["continuityRequirement"].is_number_integer()) {
        const int cr = el["continuityRequirement"].get<int>();
        if (cr >= 0 && cr <= 2) a.continuityRequirement = static_cast<alignment::ContinuityRequirement>(cr);
      }
      if (el.contains("segmentLabels") && el["segmentLabels"].is_boolean()) a.segmentLabels = el["segmentLabels"].get<bool>();
      if (el.contains("segmentLabelStations") && el["segmentLabelStations"].is_array())
        for (const auto& s : el["segmentLabelStations"])
          if (s.is_number()) a.segmentLabelStations.push_back(s.get<double>());
      if (el.contains("checkSet") && el["checkSet"].is_string()) a.checkSetName = el["checkSet"].get<std::string>();
      if (el.contains("designSpeeds") && el["designSpeeds"].is_array()) {
        for (const auto& d : el["designSpeeds"]) {
          if (!d.is_object() || !d.contains("station") || !d.contains("speed")) continue;
          if (!d["station"].is_number() || !d["speed"].is_number()) continue;
          a.designSpeeds.push_back({d["station"].get<double>(), d["speed"].get<double>()});
        }
      }
      if (el.contains("profiles") && el["profiles"].is_array())
        for (const auto& pid : el["profiles"])
          if (pid.is_number_unsigned()) a.profileIds.push_back(pid.get<std::uint64_t>());
      if (el.contains("stationLabels") && el["stationLabels"].is_array()) {
        for (const auto& l : el["stationLabels"]) {
          alignment::StationOffsetLabel sl;
          if (l.contains("fixed") && l["fixed"].is_boolean()) sl.fixed = l["fixed"].get<bool>();
          if (l.contains("station") && l["station"].is_number()) sl.internalStation = l["station"].get<double>();
          if (l.contains("offset") && l["offset"].is_number()) sl.offset = l["offset"].get<double>();
          if (l.contains("x") && l["x"].is_number()) sl.fixedPoint.x = l["x"].get<double>();
          if (l.contains("y") && l["y"].is_number()) sl.fixedPoint.y = l["y"].get<double>();
          a.stationLabels.push_back(sl);
        }
      }
      if (el.contains("tables") && el["tables"].is_array()) {
        for (const auto& t : el["tables"]) {
          alignment::AlignmentTableLink link;
          if (t.contains("id") && t["id"].is_number_unsigned()) link.tableId = t["id"].get<std::uint64_t>();
          if (t.contains("kind") && t["kind"].is_number_integer()) {
            const int k = t["kind"].get<int>();
            if (k >= 0 && k <= 4) link.kind = static_cast<alignment::AlignmentTableKind>(k);
          }
          if (t.contains("dynamic") && t["dynamic"].is_boolean()) link.dynamic = t["dynamic"].get<bool>();
          if (t.contains("firstRow") && t["firstRow"].is_number_integer()) link.firstRow = std::max(0, t["firstRow"].get<int>());
          if (t.contains("rowCount") && t["rowCount"].is_number_integer()) link.rowCount = std::max(0, t["rowCount"].get<int>());
          if (link.tableId != 0) a.tables.push_back(link);
        }
      }
      if (el.contains("parentId") && el["parentId"].is_number_unsigned()) a.parentId = el["parentId"].get<std::uint64_t>();
      if (el.contains("offsetDistance") && el["offsetDistance"].is_number()) a.offsetDistance = el["offsetDistance"].get<double>();
      if (el.contains("offsetFrom") && el["offsetFrom"].is_number() && el.contains("offsetTo") && el["offsetTo"].is_number()) {
        a.offsetFromStation = el["offsetFrom"].get<double>();
        a.offsetToStation = el["offsetTo"].get<double>();
      }
      bool ok = el.contains("entities") && el["entities"].is_array();
      if (ok) {
        for (const auto& q : el["entities"]) {
          alignment::Entity e;
          e.kind = (q.contains("k") && q["k"].is_string() && q["k"].get<std::string>() == "A") ? alignment::EntityKind::Arc
                   : (q.contains("k") && q["k"].is_string() && q["k"].get<std::string>() == "S")
                         ? alignment::EntityKind::Spiral
                         : alignment::EntityKind::Line;
          if (q.contains("x") && q["x"].is_number()) e.start.x = q["x"].get<double>();
          if (q.contains("y") && q["y"].is_number()) e.start.y = q["y"].get<double>();
          if (q.contains("az") && q["az"].is_number()) e.startAzimuth = q["az"].get<double>();
          if (q.contains("len") && q["len"].is_number()) e.length = q["len"].get<double>();
          if (q.contains("r") && q["r"].is_number()) e.radius = q["r"].get<double>();
          if (q.contains("rs") && q["rs"].is_number()) e.startRadius = q["rs"].get<double>();
          if (q.contains("right") && q["right"].is_boolean()) e.right = q["right"].get<bool>();
          if (q.contains("c") && q["c"].is_number_integer()) {
            const int c = q["c"].get<int>();
            if (c >= 0 && c <= 3) e.constraint = static_cast<alignment::Entity::Constraint>(c);
          }
          if (q.contains("lk") && q["lk"].is_number_integer()) e.locks = static_cast<unsigned char>(q["lk"].get<int>() & alignment::Entity::kLockMask);
          // D-2026-11-04-f: absent in older files, which read as radius-and-delta curves.
          e.definedByLength = e.kind == alignment::EntityKind::Arc && q.contains("dl") && q["dl"].is_boolean() &&
                              q["dl"].get<bool>();
          if (q.contains("sz") && q["sz"].is_number_integer())  // REQ-481.5a
            e.sizeBy = static_cast<alignment::Entity::SizeBy>(std::clamp(q["sz"].get<int>(), 0, 7));
          if (!a.AppendRaw(e)) {
            ok = false;
            break;
          }
        }
      }
      if (!ok) continue;  // an alignment with no geometry yet is valid (REQ-480: ALIGNMENT creates it empty)
      if (el.contains("equations") && el["equations"].is_array()) {
        for (const auto& q : el["equations"]) {
          alignment::StationEquation eq;
          if (q.contains("rawBack") && q["rawBack"].is_number()) eq.rawBack = q["rawBack"].get<double>();
          if (q.contains("ahead") && q["ahead"].is_number()) eq.ahead = q["ahead"].get<double>();
          if (q.contains("increasing") && q["increasing"].is_boolean()) eq.increasing = q["increasing"].get<bool>();
          (void)a.AddStationEquation(eq);  // a refused equation is dropped, never stored half-valid
        }
      }
      st.drawing.alignments.push_back(std::move(a));
    }
  }
  for (alignment::Alignment& a : st.drawing.alignments) {
    if (a.style.empty()) continue;
    if (AlignmentStyles::Find(st.drawing.alignmentStyles, a.style) != nullptr) continue;
    log.push_back("ALIGNMENT — alignment \"" + a.name + "\" references missing style \"" + a.style +
                  "\"; using Standard.");
    a.style = AlignmentStyles::kStandardName;
  }
  // View frame groups (REQ-517). Frames are regenerated from the stored settings against their alignment. A group
  // whose alignment is missing is dropped (REQ-517.9); one whose settings no longer fit is kept and logged.
  st.drawing.viewFrameGroups.clear();
  if (doc.contains("viewFrameGroups") && doc["viewFrameGroups"].is_array()) {
    for (const auto& el : doc["viewFrameGroups"]) {
      if (!el.is_object()) continue;
      alignment::ViewFrameGroup g;
      if (el.contains("id") && el["id"].is_number_unsigned()) g.id = el["id"].get<std::uint64_t>();
      if (el.contains("alignmentId") && el["alignmentId"].is_number_unsigned())
        g.alignmentId = el["alignmentId"].get<std::uint64_t>();
      if (el.contains("name") && el["name"].is_string()) g.name = el["name"].get<std::string>();
      auto num = [&](const char* key, double* out) {
        if (el.contains(key) && el[key].is_number()) *out = el[key].get<double>();
      };
      num("startStation", &g.settings.startStation);
      num("endStation", &g.settings.endStation);
      num("sheetWidthIn", &g.settings.sheetWidthIn);
      num("sheetHeightIn", &g.settings.sheetHeightIn);
      num("groundPerInch", &g.settings.groundPerInch);
      num("overlap", &g.settings.overlap);
      if (el.contains("placement") && el["placement"].is_number_integer()) {
        const int p = el["placement"].get<int>();
        g.settings.placement = p == 1 ? alignment::ViewFramePlacement::Left
                               : p == 2 ? alignment::ViewFramePlacement::Right
                                        : alignment::ViewFramePlacement::Centred;
      }
      if (el.contains("sheetName") && el["sheetName"].is_string()) g.settings.sheetName = el["sheetName"].get<std::string>();
      if (el.contains("scaleName") && el["scaleName"].is_string()) g.settings.scaleName = el["scaleName"].get<std::string>();
      st.drawing.viewFrameGroups.push_back(std::move(g));
    }
  }
  {
    std::vector<std::string> notes;
    alignment::SyncViewFrameGroups(st.drawing.alignments, st.drawing.viewFrameGroups, &notes);
    for (const std::string& n : notes) log.push_back(n);
  }
  // Sample lines (REQ-519): loaded as saved. A line whose alignment is missing is dropped.
  st.drawing.sampleLines.clear();
  if (doc.contains("sampleLines") && doc["sampleLines"].is_array()) {
    for (const auto& el : doc["sampleLines"]) {
      if (!el.is_object()) continue;
      alignment::SampleLine l;
      if (el.contains("id") && el["id"].is_number_unsigned()) l.id = el["id"].get<std::uint64_t>();
      if (el.contains("alignmentId") && el["alignmentId"].is_number_unsigned())
        l.alignmentId = el["alignmentId"].get<std::uint64_t>();
      if (el.contains("name") && el["name"].is_string()) l.name = el["name"].get<std::string>();
      if (el.contains("surfaceName") && el["surfaceName"].is_string()) l.surfaceName = el["surfaceName"].get<std::string>();
      if (el.contains("hasSection") && el["hasSection"].is_boolean()) l.hasSection = el["hasSection"].get<bool>();
      auto num = [&](const char* key, double* out) {
        if (el.contains(key) && el[key].is_number()) *out = el[key].get<double>();
      };
      num("internalStation", &l.internalStation);
      num("originX", &l.origin.x);
      num("originY", &l.origin.y);
      num("directionX", &l.direction.x);
      num("directionY", &l.direction.y);
      num("leftWidth", &l.leftWidth);
      num("rightWidth", &l.rightWidth);
      if (el.contains("section") && el["section"].is_array()) {
        for (const auto& pt : el["section"]) {
          if (pt.is_array() && pt.size() >= 2 && pt[0].is_number() && pt[1].is_number()) {
            const bool gap = pt.size() >= 3 && pt[2].is_boolean() && pt[2].get<bool>();
            l.section.push_back({pt[0].get<double>(), pt[1].get<double>(), gap});
          }
        }
      }
      st.drawing.sampleLines.push_back(std::move(l));
    }
  }
  alignment::SyncSampleLines(st.drawing.alignments, st.drawing.sampleLines);

  // Design vertical profiles (REQ-521). Loaded as saved, with type guards: a field of the wrong type is ignored, never
  // thrown on. A profile is NOT loaded, and the load log names it, when its name is missing or repeats an earlier name,
  // or when its points are missing or malformed (REQ-521.8): a partial profile would show elevations the designer never
  // drew. A profile whose alignment is gone is kept (REQ-521.7).
  st.drawing.profiles.clear();
  if (doc.contains("designProfiles") && doc["designProfiles"].is_array()) {
    size_t entry = 0;  // 1-based position, so a skipped entry with no usable name can still be named
    for (const auto& el : doc["designProfiles"]) {
      ++entry;
      if (!el.is_object()) {
        log.push_back("Design profile entry " + std::to_string(entry) + " was not loaded: it is not an object.");
        continue;
      }
      alignment::VerticalProfile p;
      if (el.contains("id") && el["id"].is_number_unsigned()) p.id = el["id"].get<std::uint64_t>();
      if (el.contains("name") && el["name"].is_string()) p.name = el["name"].get<std::string>();
      if (el.contains("alignmentId") && el["alignmentId"].is_number_unsigned())
        p.alignmentId = el["alignmentId"].get<std::uint64_t>();
      {  // the commands trim a name they are given, so a stored name is trimmed the same way
        const size_t first = p.name.find_first_not_of(" \t\r\n");
        p.name = first == std::string::npos ? std::string() : p.name.substr(first, p.name.find_last_not_of(" \t\r\n") - first + 1);
      }
      if (p.name.empty()) {
        log.push_back("Design profile entry " + std::to_string(entry) + " was not loaded: its name is missing or blank.");
        continue;
      }
      bool repeats = false;  // REQ-521.1: names are unique within the drawing, ignoring capitals
      for (const alignment::VerticalProfile& q : st.drawing.profiles) {
        std::string a = q.name, b = p.name;
        for (char& c : a) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        for (char& c : b) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (a == b) repeats = true;
      }
      if (repeats) {
        log.push_back("Design profile \"" + p.name + "\" was not loaded: another profile in the file already has that name.");
        continue;
      }
      if (!el.contains("points") || !el["points"].is_array()) {
        log.push_back("Design profile \"" + p.name + "\" was not loaded: its stored points are missing.");
        continue;
      }
      bool wellFormed = true;
      for (const auto& pt : el["points"]) {
        if (pt.is_array() && pt.size() == 3 && pt[0].is_number() && pt[1].is_number() && pt[2].is_number() &&
            std::isfinite(pt[0].get<double>()) && std::isfinite(pt[1].get<double>()) && std::isfinite(pt[2].get<double>())) {
          p.points.push_back({pt[0].get<double>(), pt[1].get<double>(), pt[2].get<double>()});
        } else {
          wellFormed = false;
          break;
        }
      }
      if (!wellFormed) {
        log.push_back("Design profile \"" + p.name + "\" was not loaded: a stored vertical point is malformed.");
        continue;
      }
      st.drawing.profiles.push_back(std::move(p));
    }
  }
  st.drawing.surfaceProfiles.clear();
  if (doc.contains("surfaceProfiles") && doc["surfaceProfiles"].is_array()) {
    for (const auto& el : doc["surfaceProfiles"]) {
      if (!el.is_object()) continue;
      CadSurfaceProfile p;
      p.id = el.value("id", p.id); p.name = el.value("name", p.name);
      p.surfaceId = el.value("surfaceId", p.surfaceId); p.alignmentId = el.value("alignmentId", p.alignmentId);
      p.sampleInterval = el.value("sampleInterval", p.sampleInterval); p.viewX = el.value("viewX", p.viewX);
      p.viewY = el.value("viewY", p.viewY); p.horizontalScale = el.value("horizontalScale", p.horizontalScale);
      p.verticalScale = el.value("verticalScale", p.verticalScale);
      if (el.contains("stations") && el["stations"].is_array()) p.stations = el["stations"].get<std::vector<double>>();
      if (el.contains("elevations") && el["elevations"].is_array()) {
        for (const auto& value : el["elevations"])
          p.elevations.push_back(value.is_number() ? value.get<double>() : std::numeric_limits<double>::quiet_NaN());
      }
      if (el.contains("viewEntityIds") && el["viewEntityIds"].is_array()) p.viewEntityIds = el["viewEntityIds"].get<std::vector<std::uint64_t>>();
      if (p.stations.size() != p.elevations.size() || p.sampleInterval <= 0.0 || p.horizontalScale <= 0.0 || p.verticalScale <= 0.0) {
        log.push_back("PROFILE — invalid saved surface profile \"" + p.name + "\" was ignored."); continue;
      }
      st.drawing.surfaceProfiles.push_back(std::move(p));
    }
  }
  for (alignment::Alignment& a : st.drawing.alignments) {
    if (a.labelSet.empty()) continue;
    if (AlignmentLabelSets::Find(st.drawing.alignmentLabelSets, a.labelSet) != nullptr) continue;
    log.push_back("ALIGNMENT — alignment \"" + a.name + "\" references missing label set \"" + a.labelSet +
                  "\"; using Standard.");
    a.labelSet = AlignmentLabelSets::kStandardName;
  }
  for (AlignmentStyle& s : st.drawing.alignmentStyles) {  // REQ-502: a style's check set must exist
    if (s.checkSetName.empty()) continue;
    bool found = false;
    for (const alignment::AlignmentCheckSet& cs : st.drawing.alignmentCheckSets) found = found || cs.name == s.checkSetName;
    if (found) continue;
    log.push_back("ALIGNMENT — style \"" + s.name + "\" references missing check set \"" + s.checkSetName +
                  "\"; no criteria applied.");
    s.checkSetName.clear();
  }
  for (alignment::Alignment& a : st.drawing.alignments) {  // REQ-502
    if (a.checkSetName.empty()) continue;
    bool found = false;
    for (const alignment::AlignmentCheckSet& cs : st.drawing.alignmentCheckSets) found = found || cs.name == a.checkSetName;
    if (found) continue;
    log.push_back("ALIGNMENT — alignment \"" + a.name + "\" references missing check set \"" + a.checkSetName +
                  "\"; no criteria applied.");
    a.checkSetName.clear();
  }

  // Piping networks (issue #486 increment B3 / REQ-345). Guarded, so a drawing written before them
  // simply has none. An out-of-range index (a hand-edited or corrupted file) is dropped rather than
  // trusted — REQ-201: nothing invalid is ever stored, and pipeRuns above is already loaded so its
  // final size is known here.
  st.drawing.cadPipingSystems.clear();
  if (doc.contains("pipingSystems") && doc["pipingSystems"].is_array()) {
    for (const auto& el : doc["pipingSystems"]) {
      if (!el.is_object())
        continue;
      CadPipingSystem sys;
      sys.name = el.value("name", std::string());
      if (sys.name.empty())
        continue;  // an unnamed network cannot be referenced or managed
      if (el.contains("pipeRunIndices") && el["pipeRunIndices"].is_array()) {
        for (const auto& iv : el["pipeRunIndices"]) {
          if (!iv.is_number_integer())
            continue;
          const int idx = iv.get<int>();
          if (idx >= 0 && static_cast<size_t>(idx) < st.drawing.cadPipeRuns.size())
            sys.pipeRunIndices.push_back(idx);
        }
      }
      st.drawing.cadPipingSystems.push_back(std::move(sys));
    }
  }

  // TIN surfaces (REQ-068). Guarded, so a drawing written before them simply has none.
  st.drawing.cadSurfaces.clear();
  st.drawing.cadSurfaceAttrs.clear();
  if (doc.contains("surfaces") && doc["surfaces"].is_array()) {
    for (const auto& el : doc["surfaces"]) {
      if (!el.is_object())
        continue;
      CadSurface s;
      if (el.contains("gradingMembers")) {
        s.gradingGroup = true;
        for (const auto& row : el["gradingMembers"]) {
          CadGradingGroupMember member;
          member.gradingId = row["gradingId"].get<std::uint64_t>();
          member.infill = row.value("infill", false);
          member.strips = std::make_shared<const std::vector<std::vector<double>>>(
              row["strips"].get<std::vector<std::vector<double>>>());
          s.gradingMembers.push_back(std::move(member));
        }
      }
      s.name = el.value("name", std::string());
      if (s.name.empty())
        continue;  // an unnamed surface cannot be referenced or managed
      // REQ-070. Absent in every file written before styles existed, and absent again in any file
      // whose surfaces never left "Standard" — both read as empty, which resolves to the default on
      // read (ADR-036 (d)). A name whose style was since deleted is NOT repaired here: it stays as
      // written and falls back at draw time, so re-pointing the surface at a style with that name
      // later restores it instead of finding the reference silently rewritten.
      s.styleName = el.value("styleName", std::string());
      s.reducedDisplayLod = el.value("reducedDisplayLod", false);
      if (el.contains("dataShortcut") && el["dataShortcut"].is_object()) {
        s.dataShortcutReadOnly = true;
        s.dataShortcutDrawing = el["dataShortcut"].value("drawing", std::string());
        s.dataShortcutSurfaceId = el["dataShortcut"].value("surfaceId", std::uint64_t{0});
      }
      {
        const std::string ks = el.value("kind", std::string());
        s.kind = ks == "grid"          ? SurfaceKind::Grid
                 : ks == "tinVolume"   ? SurfaceKind::TinVolume
                 : ks == "gridVolume"  ? SurfaceKind::GridVolume
                 : ks == "corridor"    ? SurfaceKind::Corridor
                                       : SurfaceKind::Tin;
      }
      s.description = el.value("description", std::string());
      s.gridOriginX = el.value("gridOriginX", 0.0);
      s.gridOriginY = el.value("gridOriginY", 0.0);
      s.gridSpacingX = el.value("gridSpacingX", 1.0);
      s.gridSpacingY = el.value("gridSpacingY", 1.0);
      s.gridCols = el.value("gridCols", 0);
      s.gridRows = el.value("gridRows", 0);
      if (el.contains("gridZ") && el["gridZ"].is_array())
        s.gridZ = el["gridZ"].get<std::vector<float>>();
      if (el.contains("swappedEdgePicks") && el["swappedEdgePicks"].is_array()) {
        for (const auto& sp : el["swappedEdgePicks"]) {
          if (!sp.is_object())
            continue;
          s.swappedEdgePicks.emplace_back(sp.value("x", 0.0), sp.value("y", 0.0));
        }
      }
      if (el.contains("deletedEdgePicks") && el["deletedEdgePicks"].is_array()) {
        for (const auto& sp : el["deletedEdgePicks"]) {
          if (!sp.is_object())
            continue;
          s.deletedEdgePicks.emplace_back(sp.value("x", 0.0), sp.value("y", 0.0));
        }
      }
      if (el.contains("addedPointXyz") && el["addedPointXyz"].is_array())
        s.addedPointXyz = el["addedPointXyz"].get<std::vector<double>>();
      if (el.contains("deletedPointPicks") && el["deletedPointPicks"].is_array()) {
        for (const auto& dp : el["deletedPointPicks"]) {
          if (!dp.is_object())
            continue;
          s.deletedPointPicks.emplace_back(dp.value("x", 0.0), dp.value("y", 0.0));
        }
      }
      if (el.contains("movedPoints") && el["movedPoints"].is_array()) {
        for (const auto& mo : el["movedPoints"]) {
          if (!mo.is_object())
            continue;
          CadSurface::MovedPoint m;
          m.fromX = mo.value("fromX", 0.0);
          m.fromY = mo.value("fromY", 0.0);
          m.toX = mo.value("toX", 0.0);
          m.toY = mo.value("toY", 0.0);
          m.toZ = mo.value("toZ", 0.0);
          s.movedPoints.push_back(m);
        }
      }
      if (el.contains("corridorFeatureLines") && el["corridorFeatureLines"].is_array()) {
        for (const auto& flo : el["corridorFeatureLines"]) {
          if (!flo.is_object() || !flo.contains("entityId"))
            continue;
          CadSurfaceBreakline fl;
          fl.entityId = flo["entityId"].get<std::uint64_t>();
          fl.description = flo.value("description", std::string());
          s.corridorFeatureLines.push_back(std::move(fl));
        }
      }
      s.volumeBaseName = el.value("volumeBaseName", std::string());
      s.volumeComparisonName = el.value("volumeComparisonName", std::string());
      if (el.contains("sourcePointGroups") && el["sourcePointGroups"].is_array())
        for (const auto& g : el["sourcePointGroups"])
          if (g.is_string())
            s.sourcePointGroups.push_back(g.get<std::string>());
      // REQ-069. Ids are resolved lazily against the current drawing the next time the surface
      // rebuilds (BuildSurfaceFromSources / ResolveSurfaceInputs) — the same lazy-resolution rule
      // every other stable-id reference in this codebase already follows (ADR-027). An id that no
      // longer resolves is silently absent here; it is reported and pruned on that next rebuild, not
      // treated as a load-time error — a legacy file predating REQ-069 simply has none of either.
      // REQ-086. Absent in any file written before it — a legacy drawing simply has no linked files.
      if (el.contains("sourcePointFiles") && el["sourcePointFiles"].is_array())
        for (const auto& pfo : el["sourcePointFiles"]) {
          if (!pfo.is_object() || !pfo.contains("path") || !pfo["path"].is_string())
            continue;
          CadSurfacePointFile pf;
          pf.path = pfo["path"].get<std::string>();
          pf.layoutIndex = pfo.value("layoutIndex", 0);
          pf.skipFirstRow = pfo.value("skipFirstRow", false);
          s.sourcePointFiles.push_back(std::move(pf));
        }
      //
      // Breaklines are read in BOTH forms. `breaklines` is the current one, objects carrying the
      // REQ-075 description; `breaklineIds` is what REQ-069 originally wrote, a bare id array. A
      // drawing saved before REQ-075 therefore keeps its breaklines instead of silently losing them,
      // and is written back in the new form — one migration, on first save, with no separate step.
      if (el.contains("breaklines") && el["breaklines"].is_array()) {
        for (const auto& blo : el["breaklines"]) {
          if (!blo.is_object() || !blo.contains("entityId") || !blo["entityId"].is_number_unsigned())
            continue;
          CadSurfaceBreakline bl;
          bl.entityId = blo["entityId"].get<std::uint64_t>();
          bl.description = blo.value("description", std::string());
          s.breaklines.push_back(std::move(bl));
        }
      } else if (el.contains("breaklineIds") && el["breaklineIds"].is_array()) {
        for (const auto& id : el["breaklineIds"])
          if (id.is_number_unsigned()) {
            CadSurfaceBreakline bl;
            bl.entityId = id.get<std::uint64_t>();
            s.breaklines.push_back(std::move(bl));  // legacy: no description existed to carry
          }
      }
      if (el.contains("crossingCorrections") && el["crossingCorrections"].is_array()) {
        for (const auto& co : el["crossingCorrections"]) {
          if (!co.is_object() || !co.contains("entityA") || !co.contains("entityB")) continue;
          CadSurfaceCrossingCorrection correction;
          correction.entityA = co.value("entityA", std::uint64_t{0});
          correction.entityB = co.value("entityB", std::uint64_t{0});
          correction.x = co.value("x", 0.0);
          correction.y = co.value("y", 0.0);
          correction.customElevation = co.value("customElevation", 0.0);
          const std::string kind = co.value("kind", std::string("average"));
          correction.kind = kind == "higher" ? CadSurfaceCrossingCorrection::Kind::Higher
                            : kind == "lower" ? CadSurfaceCrossingCorrection::Kind::Lower
                            : kind == "custom" ? CadSurfaceCrossingCorrection::Kind::Custom
                            : kind == "trimA" ? CadSurfaceCrossingCorrection::Kind::TrimA
                            : kind == "trimB" ? CadSurfaceCrossingCorrection::Kind::TrimB
                                               : CadSurfaceCrossingCorrection::Kind::Average;
          s.crossingCorrections.push_back(correction);
        }
      }
      if (el.contains("contourSources") && el["contourSources"].is_array()) {
        for (const auto& co : el["contourSources"]) {
          if (!co.is_object() || !co.contains("entityId") || !co["entityId"].is_number_unsigned())
            continue;
          CadSurfaceBreakline c;
          c.entityId = co["entityId"].get<std::uint64_t>();
          c.description = co.value("description", std::string());
          s.contourSources.push_back(std::move(c));
        }
      }
      if (el.contains("boundaries") && el["boundaries"].is_array())
        for (const auto& bo : el["boundaries"]) {
          if (!bo.is_object() || !bo.contains("entityId") || !bo["entityId"].is_number_unsigned())
            continue;
          CadSurfaceBoundary b;
          b.entityId = bo["entityId"].get<std::uint64_t>();
          const std::string kindStr = bo.value("kind", std::string("outer"));
          b.kind = kindStr == "hide" ? CadBoundaryKind::Hide
                 : kindStr == "show" ? CadBoundaryKind::Show
                 : kindStr == "clip" ? CadBoundaryKind::Clip
                 : kindStr == "mask" ? CadBoundaryKind::Mask
                                     : CadBoundaryKind::Outer;
          b.name = bo.value("name", std::string());  // absent in a pre-REQ-075 file
          s.boundaries.push_back(std::move(b));
        }
      if (el.contains("verts") && el["verts"].is_array() && el.contains("indices") &&
          el["indices"].is_array()) {
        auto tin = std::make_shared<CadTin>();
        tin->vertsXyz = el["verts"].get<std::vector<double>>();
        tin->indices = el["indices"].get<std::vector<std::uint32_t>>();
        // A triangulation whose arrays do not agree is corrupt; drop it rather than let the renderer
        // index past the end of the vertex array (REQ-201 — refuse, do not absorb).
        const bool sane = (tin->vertsXyz.size() % 3 == 0) && (tin->indices.size() % 3 == 0);
        bool inRange = sane;
        const std::uint32_t nv = static_cast<std::uint32_t>(tin->vertsXyz.size() / 3);
        if (sane)
          for (std::uint32_t ix : tin->indices)
            if (ix >= nv) {
              inRange = false;
              break;
            }
        if (inRange)
          s.tin = std::move(tin);
        else
          log.push_back("Surface \"" + s.name + "\": stored triangulation is inconsistent — dropped.");
      }
      s.importedFixedTin = s.tin && el.value("importedFixedTin", false);
      st.drawing.cadSurfaces.push_back(std::move(s));
    }
  }
  if (doc.contains("surfaceAttrs") && doc["surfaceAttrs"].is_array())
    for (const auto& o : doc["surfaceAttrs"])
      st.drawing.cadSurfaceAttrs.push_back(EntityAttributesFromJson(o));
  st.drawing.cadSurfaceAttrs.resize(st.drawing.cadSurfaces.size());  // length-locked, as with meshes
  st.drawing.cadRasterImages.clear();
  if (doc.contains("modelImages") && doc["modelImages"].is_array()) {
    for (const auto& item : doc["modelImages"]) {
      if (!item.is_object() || !item.contains("path") || !item["path"].is_string()) continue;
      CadRasterImage image;
      image.id = item.value("id", std::uint64_t{0});
      image.surfaceId = item.value("surfaceId", std::uint64_t{0});
      image.path = item["path"].get<std::string>();
      image.layer = item.value("layer", std::string("0"));
      image.insX = item.value("insX", 0.f);
      image.insY = item.value("insY", 0.f);
      image.width = item.value("width", 0.f);
      image.height = item.value("height", 0.f);
      image.rotationRad = item.value("rotationRad", 0.f);
      image.pixelW = item.value("pixelW", 0);
      image.pixelH = item.value("pixelH", 0);
      st.drawing.cadRasterImages.push_back(std::move(image));
    }
  }
  if (!st.drawing.cadMeshes.empty()) {
    // REQ-063 requires the count to be REPORTED, not merely survived: a silent truncation and a
    // successful load are indistinguishable without it.
    long long tris = 0;
    long long parts = 0;
    for (const auto& mp : st.drawing.cadMeshes) {
      tris += mp->triangleCount();
      parts += static_cast<long long>(mp->parts.size());
    }
    log.push_back("Loaded " + std::to_string(st.drawing.cadMeshes.size()) + " mesh(es): " + std::to_string(tris) +
                  " triangles, " + std::to_string(parts) + " part(s).");
  }
  if (!st.drawing.cadPointClouds.empty()) {
    // REQ-172 requires the count to be REPORTED, same reason as meshes above.
    long long pts = 0;
    for (const auto& pc : st.drawing.cadPointClouds) pts += pc->pointCount();
    log.push_back("Loaded " + std::to_string(st.drawing.cadPointClouds.size()) + " point cloud(s): " +
                  std::to_string(pts) + " points.");
  }

  // Filled regions (ADR-011) — guarded with contains() so older internal document payload files load unchanged.
  st.drawing.cadFilledRegions.clear();
  if (doc.contains("filledRegions") && doc["filledRegions"].is_array()) {
    for (const auto& el : doc["filledRegions"]) {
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
          fr.patternAngleDeg = el["patAngle"].get<float>();
        if (el.contains("patScale"))
          fr.patternScale = el["patScale"].get<float>();
        fr.annotative = el.value("annotative", false);
        if (el.contains("annotativeVisibleScaleNames") && el["annotativeVisibleScaleNames"].is_array())
          fr.annotativeVisibleScaleNames = el["annotativeVisibleScaleNames"].get<std::vector<std::string>>();
        if (const auto nIt = el.find("normal");
            nIt != el.end() && nIt->is_array() && nIt->size() == 3 && (*nIt)[0].is_number() &&
            (*nIt)[1].is_number() && (*nIt)[2].is_number()) {
          const float nx = (*nIt)[0].get<float>(), ny = (*nIt)[1].get<float>(), nz = (*nIt)[2].get<float>();
          if (std::isfinite(nx) && std::isfinite(ny) && std::isfinite(nz) && nx * nx + ny * ny + nz * nz > 0.25f) {
            fr.nx = nx;
            fr.ny = ny;
            fr.nz = nz;
          }
        } else if (ray3d::Vec3 n; hatchgeom::BoundaryPlaneNormal(fr, &n) && std::fabs(n.z) < 1.0 - 1e-9) {
          // Saved before hatches had a plane (issue #1700), after ROTATE3D stood one up: its
          // boundary still says which plane it is in.
          fr.nx = static_cast<float>(n.x);
          fr.ny = static_cast<float>(n.y);
          fr.nz = static_cast<float>(n.z);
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
      st.drawing.cadFilledRegions.push_back(std::move(fr));
    }
  }
  st.drawing.cadFilledRegionAttrs.clear();
  if (doc.contains("filledRegionAttrs") && doc["filledRegionAttrs"].is_array()) {
    for (const auto& o : doc["filledRegionAttrs"])
      st.drawing.cadFilledRegionAttrs.push_back(EntityAttributesFromJson(o));
  }

  if (doc.contains("linetypes")) st.drawing.linetypes = LinetypesFromJson(doc["linetypes"]);  // else the DWG's table stands
  st.drawing.annotationScales.clear();
  if (doc.contains("annotationScales") && doc["annotationScales"].is_array()) {
    for (const auto& el : doc["annotationScales"]) {
      CadAnnotationScale s;
      s.name = el.value("name", std::string{});
      s.paperUnits = el.value("paperUnits", 1.f);
      s.drawingUnits = el.value("drawingUnits", 1.f);
      if (!s.name.empty() && s.paperUnits > 0.f && s.drawingUnits > 0.f)
        st.drawing.annotationScales.push_back(std::move(s));
    }
    st.currentAnnotationScaleIndex = doc.value("currentAnnotationScaleIndex", -1);
    if (st.currentAnnotationScaleIndex >= static_cast<int>(st.drawing.annotationScales.size()))
      st.currentAnnotationScaleIndex = st.drawing.annotationScales.empty() ? -1 : 0;
  }

  st.drawing.viewportZoomScales.clear();
  st.currentViewportZoomScaleIndex = -1;
  if (doc.contains("viewportZoomScales") && doc["viewportZoomScales"].is_array()) {
    for (const auto& el : doc["viewportZoomScales"]) {
      CadAnnotationScale s;
      s.name = el.value("name", std::string{});
      s.paperUnits = el.value("paperUnits", 1.f);
      s.drawingUnits = el.value("drawingUnits", 1.f);
      if (!s.name.empty() && s.paperUnits > 0.f && s.drawingUnits > 0.f)
        st.drawing.viewportZoomScales.push_back(std::move(s));
    }
    st.currentViewportZoomScaleIndex = doc.value("currentViewportZoomScaleIndex", -1);
    if (st.currentViewportZoomScaleIndex >= static_cast<int>(st.drawing.viewportZoomScales.size()))
      st.currentViewportZoomScaleIndex = st.drawing.viewportZoomScales.empty() ? -1 : 0;
  }

  st.dwgImportedLights.clear();
  st.dwgImportedSunPresent = false;
  st.dwgImportedLightList = {};
  st.dwgImportedLightListPresent = false;
  st.dwgImportedLightListDictKey.clear();
  if (doc.contains("dwgImportedLights") && doc["dwgImportedLights"].is_array()) {
    for (const auto& el : doc["dwgImportedLights"]) {
      CadDwgImportedLight l;
      l.name = el.value("name", std::string{});
      l.type = el.value("type", 2u);
      l.on = el.value("on", true);
      l.colorRgb24 = el.value("colorRgb24", 0xFFFFFFu);
      l.intensity = el.value("intensity", 1.0);
      if (el.contains("pos") && el["pos"].is_array() && el["pos"].size() >= 3) {
        l.posX = el["pos"][0].get<double>();
        l.posY = el["pos"][1].get<double>();
        l.posZ = el["pos"][2].get<double>();
      }
      if (el.contains("target") && el["target"].is_array() && el["target"].size() >= 3) {
        l.targetX = el["target"][0].get<double>();
        l.targetY = el["target"][1].get<double>();
        l.targetZ = el["target"][2].get<double>();
      }
      l.hotspotAngle = el.value("hotspotAngle", 0.0);
      l.falloffAngle = el.value("falloffAngle", 0.0);
      st.dwgImportedLights.push_back(std::move(l));
    }
  }
  if (doc.contains("dwgImportedSun") && doc["dwgImportedSun"].is_object()) {
    const auto& sun = doc["dwgImportedSun"];
    st.dwgImportedSun.on = sun.value("on", true);
    st.dwgImportedSun.colorRgb24 = sun.value("colorRgb24", 0xFFFFFFu);
    st.dwgImportedSun.intensity = sun.value("intensity", 1.0);
    st.dwgImportedSun.hasShadow = sun.value("hasShadow", true);
    st.dwgImportedSun.julianDay = sun.value("julianDay", 0u);
    st.dwgImportedSun.msecs = sun.value("msecs", 0u);
    st.dwgImportedSun.isDst = sun.value("isDst", false);
    st.dwgImportedSunPresent = true;
  }
  if (doc.contains("dwgImportedLightList") && doc["dwgImportedLightList"].is_object()) {
    const auto& reg = doc["dwgImportedLightList"];
    st.dwgImportedLightListPresent = true;
    st.dwgImportedLightList.classVersion = reg.value("classVersion", 1u);
    st.dwgImportedLightListDictKey = reg.value("dictKey", std::string{});
    if (reg.contains("entries") && reg["entries"].is_array()) {
      for (const auto& el : reg["entries"]) {
        CadDwgImportedLightListEntry e;
        e.name = el.value("name", std::string{});
        st.dwgImportedLightList.entries.push_back(std::move(e));
      }
    }
    if (st.dwgImportedLightListDictKey.empty())
      st.dwgImportedLightListDictKey = "Default";
  }

  st.drawing.drawingLayerTable.clear();
  if (doc.contains("layers") && doc["layers"].is_array()) {
    for (const auto& o : doc["layers"])
      st.drawing.drawingLayerTable.push_back(CadLayerRowFromJson(o));
  }

  st.drawing.surveyPoints.clear();
  if (doc.contains("surveyPoints") && doc["surveyPoints"].is_array()) {
    for (const auto& o : doc["surveyPoints"]) {
      SurveyPoint p;
      p.id = o.value("id", 0);
      p.easting = o.value("easting", 0.0);
      p.northing = o.value("northing", 0.0);
      p.elevation = o.value("elevation", 0.0);
      if (o.contains("description") && o["description"].is_string())
        p.description = o["description"].get<std::string>();
      // Absent in every pre-REQ-066 file, which is exactly the "loads empty and falls back to
      // description" case the acceptance calls for — not an error, not a copy of the description.
      if (o.contains("rawDescription") && o["rawDescription"].is_string())
        p.rawDescription = o["rawDescription"].get<std::string>();
      if (o.contains("layer") && o["layer"].is_string())
        p.layer = o["layer"].get<std::string>();
      p.styleName = o.value("styleName", std::string("Standard"));
      p.labelStyleName = o.value("labelStyleName", std::string("Standard"));
      const int ls = o.value("labelStyle", static_cast<int>(SurveyPointLabelStyle::NumberDesc));
      if (ls >= 0 && ls <= static_cast<int>(SurveyPointLabelStyle::NumberNorthEastElev))
        p.labelStyle = static_cast<SurveyPointLabelStyle>(ls);
      // The pre-REQ-076 "labelMtextAnnIndex" is deliberately not read: a legacy file's links are
      // rebuilt from the annotation side alone (see ReconcileSurveyLabelLinks), which needs one
      // direction, not two that could disagree.
      p.labelMtextAnnId = o.value("labelMtextAnnId", static_cast<std::uint64_t>(0));
      st.drawing.surveyPoints.push_back(std::move(p));
    }
  }
  st.drawing.surveyPointStyles.clear();
  if (doc.contains("surveyPointStyles") && doc["surveyPointStyles"].is_array()) {
    for (const auto& o : doc["surveyPointStyles"]) {
      if (!o.is_object()) continue;
      SurveyPointStyleDefinition style;
      style.name = o.value("name", style.name);
      if (style.name.empty()) continue;
      style.crossSpanPlottedInches = o.value("crossSpanPlottedInches", style.crossSpanPlottedInches);
      style.color = o.value("color", style.color);
      style.labelStyleName = o.value("labelStyleName", style.labelStyleName);
      style.markerVisible = o.value("markerVisible", style.markerVisible);
      style.labelVisible = o.value("labelVisible", style.labelVisible);
      style.annotative = o.value("annotative", style.annotative);
      style.hasExplicitMarkerGeometry = o.value("hasExplicitMarkerGeometry", false);
      style.markerType = o.value("markerType", style.markerType);
      style.customMarker = o.value("customMarker", style.customMarker);
      style.markerOverlay = o.value("markerOverlay", style.markerOverlay);
      style.markerSizeType = o.value("markerSizeType", style.markerSizeType);
      style.markerOrientation = o.value("markerOrientation", style.markerOrientation);
      style.markerDisplay3dType = o.value("markerDisplay3dType", style.markerDisplay3dType);
      style.markerSize = o.value("markerSize", style.markerSize);
      style.markerRotationRad = o.value("markerRotationRad", style.markerRotationRad);
      style.markerFixedScale = o.value("markerFixedScale", style.markerFixedScale);
      style.markerElevation = o.value("markerElevation", style.markerElevation);
      style.markerScaleFactor = o.value("markerScaleFactor", style.markerScaleFactor);
      style.markerBlockName = o.value("markerBlockName", style.markerBlockName);
      if (o.contains("displayComponents") && o["displayComponents"].is_array()) {
        const auto& components = o["displayComponents"];
        for (std::size_t i = 0; i < std::min(components.size(), style.displayComponents.size()); ++i) {
          if (!components[i].is_object()) continue;
          auto& component = style.displayComponents[i];
          component.visible = components[i].value("visible", component.visible);
          component.color = components[i].value("color", component.color);
          component.layer = components[i].value("layer", component.layer);
          component.linetype = components[i].value("linetype", component.linetype);
          component.lineweight = components[i].value("lineweight", component.lineweight);
          component.linetypeScale = components[i].value("linetypeScale", component.linetypeScale);
        }
      }
      st.drawing.surveyPointStyles.push_back(std::move(style));
    }
  }
  if (st.drawing.surveyPointStyles.empty()) st.drawing.surveyPointStyles = DefaultSurveyPointStyles();
  st.drawing.surveyPointLabelStyles.clear();
  if (doc.contains("surveyPointLabelStyles") && doc["surveyPointLabelStyles"].is_array()) {
    for (const auto& o : doc["surveyPointLabelStyles"]) {
      if (!o.is_object()) continue;
      SurveyPointLabelStyleDefinition style;
      style.name = o.value("name", style.name);
      if (style.name.empty()) continue;
      if (o.contains("templates") && o["templates"].is_object())
        style.templates = SurveyLabelTemplatesFromJson(o["templates"]);
      style.fontFamily = o.value("fontFamily", style.fontFamily);
      style.textHeightPlottedInches = o.value("textHeightPlottedInches", style.textHeightPlottedInches);
      style.color = o.value("color", style.color);
      style.visible = o.value("visible", true);
      if (o.contains("civilTextContents") && o["civilTextContents"].is_array())
        for (const auto& content : o["civilTextContents"])
          if (content.is_string()) style.civilTextContents.push_back(content.get<std::string>());
      st.drawing.surveyPointLabelStyles.push_back(std::move(style));
    }
  }
  if (st.drawing.surveyPointLabelStyles.empty()) st.drawing.surveyPointLabelStyles = DefaultSurveyPointLabelStyles();

  st.drawing.createPointsNextId = doc.value("createPointsNextId", 1);
  st.drawing.pointVisibility = projpts::Rules{};  // REQ-377: absent -> show every point of the project
  if (doc.contains("pointVisibility") && doc["pointVisibility"].is_object()) {
    const json& v = doc["pointVisibility"];
    projpts::Rules& r = st.drawing.pointVisibility;
    r.idRanges = v.value("idRanges", std::string());
    r.description = v.value("description", std::string());
    r.useElevation = v.value("useElevation", false);
    r.elevMin = v.value("elevMin", 0.0);
    r.elevMax = v.value("elevMax", 0.0);
    r.group = v.value("group", std::string());
    r.sourceDrawing = v.value("sourceDrawing", std::string());
    r.shown = projpts::IdsFromText(v.value("shown", std::string()));
    r.hidden = projpts::IdsFromText(v.value("hidden", std::string()));
  }
  if (doc.contains("createPointsOptions") && doc["createPointsOptions"].is_object())
    st.drawing.createPointsOpts = CreatePointsOptionsFromJson(doc["createPointsOptions"]);
  else
    st.drawing.createPointsOpts = CreatePointsOptions{};

  CadCoord::MaybeRebaseLargeCoordinates(st, &log);

  // Saved view (REQ-055). Applied AFTER the rebase above, because that is what fixes
  // worldDocumentOrigin — converting the stored world pan to local any earlier would use an origin the
  // drawing no longer has. Files written before this key fall back to framing the drawing, which is
  // still better than the default view they get today; an empty drawing keeps the default.
  if (doc.contains("view") && doc["view"].is_object()) {
    const json& view = doc["view"];
    const double panWorldX = view.value("panWorldX", 0.0);
    const double panWorldY = view.value("panWorldY", 0.0);
    const float zoom = view.value("zoom", 1.f);
    st.viewportPanX = panWorldX - st.drawing.worldDocumentOriginX;
    st.viewportPanY = panWorldY - st.drawing.worldDocumentOriginY;
    // Clamp to the range the zoom controls themselves use, so a corrupt or hand-edited value cannot
    // leave the drawing on an unrecoverable view (REQ-201).
    st.viewportZoom = std::clamp(zoom, 1.e-9f, 1.e9f);
    // Absent keys give plan view at world elevation, which is how every pre-3D drawing loads.
    // Elevation is clamped for the same reason the zoom is: a hand-edited value must not leave the
    // camera somewhere it cannot be recovered from (REQ-201).
    st.viewportPanZ = view.value("panZ", 0.0);
    st.viewportAzimuthDeg = view.value("azimuthDeg", 0.f);
    st.viewportElevationDeg = std::clamp(view.value("elevationDeg", 90.f), -90.f, 90.f);
    st.viewportRollDeg = view.value("rollDeg", 0.f);  // #153
    if (!std::isfinite(st.viewportRollDeg))
      st.viewportRollDeg = 0.f;
    // Projection (REQ-309). An absent key — every drawing saved before this build — is
    // orthographic, which is what makes a legacy file render identically to pre-change. Anything
    // other than the one recognised spelling is treated as orthographic rather than rejected: a
    // hand-edited value should degrade to the safe default, not refuse the file (REQ-201).
    st.viewportProjection = (view.value("projection", std::string()) == "perspective")
                                ? Camera::Projection::Perspective
                                : Camera::Projection::Orthographic;
    st.viewportFovDeg = std::clamp(view.value("fovDeg", kDefaultFovDeg), kMinFovDeg, kMaxFovDeg);
    if (!std::isfinite(st.viewportFovDeg))
      st.viewportFovDeg = kDefaultFovDeg;
    // The UCS (REQ-154). A full frame wins; `ucsElevation` alone is what every drawing saved before
    // the UCS command carries, and still loads as the elevated world-parallel plane it described.
    // A frame that does not survive its own validity check is DISCARDED rather than adopted: a
    // hand-edited or truncated basis would silently skew every coordinate the user then entered,
    // and falling back to the WCS is the one outcome that cannot be wrong (REQ-201).
    auto readVec = [](const json& j, const char* key, ray3d::Vec3 fallback) {
      const auto it = j.find(key);
      if (it == j.end() || !it->is_array() || it->size() != 3)
        return fallback;
      return ray3d::Vec3{(*it)[0].get<double>(), (*it)[1].get<double>(), (*it)[2].get<double>()};
    };
    auto readUcs = [&](const json& j, ucs::Ucs* out) {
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
    };

    st.activeUcs = ucs::Ucs{};
    const auto ucsIt = view.find("ucs");
    if (ucsIt != view.end() && ucsIt->is_object()) {
      if (!readUcs(*ucsIt, &st.activeUcs))
        st.activeUcs = ucs::Ucs{};
    } else {
      st.activeUcs.origin.z = view.value("ucsElevation", 0.0);
    }
    st.ucsFollow = view.value("ucsFollow", false);
    st.drawing.ucsNamed.clear();
    const auto namedIt = view.find("namedUcs");
    if (namedIt != view.end() && namedIt->is_array()) {
      for (const auto& entry : *namedIt) {
        if (!entry.is_object())
          continue;
        NamedUcs n;
        n.name = entry.value("name", std::string());
        if (n.name.empty() || !readUcs(entry, &n.frame))
          continue;
        st.drawing.ucsNamed.push_back(std::move(n));
      }
    }

    // Named views (REQ-106). A view whose numbers are not finite is DISCARDED rather than loaded:
    // restoring it would send the camera somewhere it cannot come back from, and losing one saved
    // bookmark is a far smaller harm than a drawing you cannot look at (REQ-201).
    st.drawing.namedViews.clear();
    const auto nvIt = view.find("namedViews");
    if (nvIt != view.end() && nvIt->is_array()) {
      for (const auto& entry : *nvIt) {
        if (!entry.is_object())
          continue;
        NamedView v;
        v.name = entry.value("name", std::string());
        if (v.name.empty())
          continue;
        v.panX = entry.value("panX", 0.0);
        v.panY = entry.value("panY", 0.0);
        v.panZ = entry.value("panZ", 0.0);
        v.zoom = entry.value("zoom", 1.f);
        v.azimuthDeg = entry.value("azimuthDeg", 0.f);
        v.elevationDeg = std::clamp(entry.value("elevationDeg", 90.f), -90.f, 90.f);
        v.rollDeg = entry.value("rollDeg", 0.f);  // #153
        // REQ-309, same defaulting rule as the active view above.
        v.projection = (entry.value("projection", std::string()) == "perspective")
                           ? Camera::Projection::Perspective
                           : Camera::Projection::Orthographic;
        v.fovDeg = std::clamp(entry.value("fovDeg", kDefaultFovDeg), kMinFovDeg, kMaxFovDeg);
        if (!std::isfinite(v.fovDeg))
          v.fovDeg = kDefaultFovDeg;
        if (!std::isfinite(v.panX) || !std::isfinite(v.panY) || !std::isfinite(v.panZ) ||
            !std::isfinite(v.zoom) || v.zoom <= 0.f || !std::isfinite(v.azimuthDeg) ||
            !std::isfinite(v.rollDeg))
          continue;
        const auto vu = entry.find("ucs");
        if (vu != entry.end() && vu->is_object() && !readUcs(*vu, &v.ucs))
          v.ucs = ucs::Ucs{};  // a broken frame falls back to World, as the active one does
        st.drawing.namedViews.push_back(std::move(v));
      }
    }
    st.activeViewName = view.value("activeViewName", std::string());
    // A name that no longer resolves is dropped rather than shown: the ribbon would otherwise claim
    // the camera is sitting in a view the drawing does not contain.
    if (!st.activeViewName.empty() && !FindNamedView(st, st.activeViewName))
      st.activeViewName.clear();
  } else {
    const int fbW = std::max(st.viewportLastFbW, 1);
    const int fbH = std::max(st.viewportLastFbH, 1);
    CadCoord::FitViewportToDrawing(st, static_cast<float>(fbW) / static_cast<float>(fbH), fbW, fbH);
  }

  // Survey-point ↔ label links (REQ-076). Ids must exist before either branch runs: the legacy path
  // writes an annotation's id into a point, and the current path validates against ids.
  EnsureAttrCounts(st);
  EnsureEntityIds(st);

  // A file with no document-level "nextEntityId" predates REQ-076, so every label link in it is an
  // array index. One flag for the whole file rather than a per-annotation marker, because the format
  // changed as a unit — a file cannot be half-migrated.
  const bool legacyIndexLinks = !doc.contains("nextEntityId");

  if (legacyIndexLinks) {
    // Rebuild both halves from the annotation side. That direction alone is sufficient, and using
    // only one source means the two cannot contradict each other — which the old index pair could,
    // and which is why the code below it existed at all.
    for (SurveyPoint& p : st.drawing.surveyPoints)
      p.labelMtextAnnId = 0;
    int migrated = 0;
    int skippedNotMtext = 0;
    int skippedBadIndex = 0;
    int skippedNoId = 0;
    for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
      CadAnnotation& a = st.drawing.cadAnnotations[ai];
      const int legacyPointIndex = a.surveyPointLabelForId;  // still an index on this path
      a.surveyPointLabelForId = -1;
      if (legacyPointIndex < 0)
        continue;  // not a label at all — an ordinary annotation
      if (a.kind != CadAnnotation::Kind::Mtext) {
        ++skippedNotMtext;
        continue;
      }
      if (static_cast<size_t>(legacyPointIndex) >= st.drawing.surveyPoints.size()) {
        ++skippedBadIndex;
        continue;
      }
      const std::uint64_t annId = st.drawing.cadAnnotationAttrs[ai].id;
      if (annId == 0) {
        // Would silently produce an unlinked label and a duplicate on the next step (REQ-201).
        ++skippedNoId;
        continue;
      }
      SurveyPoint& p = st.drawing.surveyPoints[static_cast<size_t>(legacyPointIndex)];
      a.surveyPointLabelForId = p.id;
      p.labelMtextAnnId = annId;
      ++migrated;
    }
    if (migrated > 0 || skippedNotMtext > 0 || skippedBadIndex > 0 || skippedNoId > 0) {
      std::string msg = "Migrated " + std::to_string(migrated) +
                        " survey-point label link(s) from the pre-REQ-076 format.";
      if (skippedNotMtext > 0)
        msg += " Skipped " + std::to_string(skippedNotMtext) + " (annotation is not MTEXT).";
      if (skippedBadIndex > 0)
        msg += " Skipped " + std::to_string(skippedBadIndex) + " (point index out of range).";
      if (skippedNoId > 0)
        msg += " Skipped " + std::to_string(skippedNoId) + " (annotation had no entity id).";
      log.push_back(msg);
    }
    return;
  }

  // Current files: drop any half-link. Both directions must agree, or neither is trusted — a label
  // pointing at a point that does not point back is an orphan, not a label.
  for (SurveyPoint& p : st.drawing.surveyPoints) {
    const int ai = FindSurveyLabelAnnIndex(st, p);
    if (ai < 0 || st.drawing.cadAnnotations[static_cast<size_t>(ai)].kind != CadAnnotation::Kind::Mtext ||
        st.drawing.cadAnnotations[static_cast<size_t>(ai)].surveyPointLabelForId != p.id)
      p.labelMtextAnnId = 0;
  }
  for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
    CadAnnotation& a = st.drawing.cadAnnotations[ai];
    if (a.surveyPointLabelForId < 0)
      continue;
    const int pi = SurveyPointIndexForId(st, a.surveyPointLabelForId);
    if (pi < 0 || st.drawing.surveyPoints[static_cast<size_t>(pi)].labelMtextAnnId != st.drawing.cadAnnotationAttrs[ai].id)
      a.surveyPointLabelForId = -1;
  }
}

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

std::string SerializeGoSurveyJson(const AppCommandState& st) {
  return BuildRoot(st).dump(2);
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
             "surfaceAttrs", "surveyPoints", "modelImages", "pdfAttachments", "blockFavorites", "blockRecent"})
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

    if (root.contains("settings") && root["settings"].is_object())
      ApplySettingsFromJson(st, root["settings"]);

    if (!st.drawing.annotationScales.empty() &&
        (st.currentAnnotationScaleIndex < 0 ||
         st.currentAnnotationScaleIndex >= static_cast<int>(st.drawing.annotationScales.size())))
      SyncCurrentAnnotationScaleIndex(st);

    EnsureAttrCounts(st);
    SyncDrawingLayerTableWithGeometry(st);
    RepositionAllSurveyPointLabels(st);
    int recreated = 0;
    for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
      if (st.drawing.surveyPoints[i].labelStyle != SurveyPointLabelStyle::None &&
          FindSurveyLabelAnnIndex(st, st.drawing.surveyPoints[i]) < 0) {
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
