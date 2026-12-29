#pragma once

#include "GoSurvey/PointCloud/ScanView.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

/// A scan's clips, classes and thinning in the drawing payload (issue #1953). Additive: a cloud without a view writes
/// nothing. A malformed view is refused whole, since half of one would show the wrong points.
namespace gsio {

using nlohmann::json;

[[nodiscard]] inline json ScanRegionToJson(const pointcloud::Region& r) {
  json o = {{"origin", r.origin}, {"u", r.uAxis}, {"v", r.vAxis}, {"n", r.nAxis}, {"outline", r.outline}};
  if (std::isfinite(r.minN))  // absent: without end that way
    o["min"] = r.minN;
  if (std::isfinite(r.maxN))
    o["max"] = r.maxN;
  return o;
}

[[nodiscard]] inline json ScanClipsToJson(const std::vector<pointcloud::Clip>& clips) {
  json out = json::array();
  for (const pointcloud::Clip& c : clips)
    out.push_back({{"region", ScanRegionToJson(c.region)}, {"inside", c.keepInside}});
  return out;
}

[[nodiscard]] inline json ScanClassSetToJson(const std::bitset<256>& set) {
  json out = json::array();
  for (std::size_t i = 0; i < set.size(); ++i)
    if (set[i])
      out.push_back(i);
  return out;
}

[[nodiscard]] inline json ScanClassEditsToJson(const std::vector<pointcloud::ClassEdit>& edits) {
  json out = json::array();
  for (const pointcloud::ClassEdit& e : edits)
    out.push_back({{"region", ScanRegionToJson(e.region)},
                   {"class", e.toClass},
                   {"clips", ScanClipsToJson(e.clips)},
                   {"hiddenClasses", ScanClassSetToJson(e.hiddenClasses)}});
  return out;
}

[[nodiscard]] inline json ScanViewToJson(const pointcloud::ScanView& v) {
  json o = json::object();
  if (!v.clips.empty())
    o["clips"] = ScanClipsToJson(v.clips);
  if (!v.classEdits.empty())
    o["classEdits"] = ScanClassEditsToJson(v.classEdits);
  if (!v.layerEdits.empty())
    o["layerEdits"] = ScanClassEditsToJson(v.layerEdits);
  if (v.hiddenClasses.any())
    o["hiddenClasses"] = ScanClassSetToJson(v.hiddenClasses);
  if (v.spacing > 0.0)
    o["spacing"] = v.spacing;
  if (!v.classLayer.empty())
    o["classLayer"] = v.classLayer;
  return o;
}

// The readers below throw nlohmann exceptions on a wrong type; ScanViewFromJson turns them into a refusal.

[[nodiscard]] inline bool ScanRegionFromJson(const json& o, pointcloud::Region* r) {
  o.at("origin").get_to(r->origin);
  o.at("u").get_to(r->uAxis);
  o.at("v").get_to(r->vAxis);
  o.at("n").get_to(r->nAxis);
  o.at("outline").get_to(r->outline);
  if (const auto it = o.find("min"); it != o.end())
    it->get_to(r->minN);
  if (const auto it = o.find("max"); it != o.end())
    it->get_to(r->maxN);
  return r->valid();
}

[[nodiscard]] inline bool ScanClipsFromJson(const json& a, std::vector<pointcloud::Clip>* clips) {
  for (const json& o : a) {
    pointcloud::Clip c;
    if (!ScanRegionFromJson(o.at("region"), &c.region))
      return false;
    o.at("inside").get_to(c.keepInside);
    clips->push_back(std::move(c));
  }
  return true;
}

[[nodiscard]] inline bool ScanClassFromJson(const json& j, std::uint8_t* cls) {
  const std::int64_t n = j.get<std::int64_t>();
  if (n < 0 || n > 255)
    return false;
  *cls = static_cast<std::uint8_t>(n);
  return true;
}

[[nodiscard]] inline bool ScanClassSetFromJson(const json& a, std::bitset<256>* set) {
  for (const json& j : a) {
    std::uint8_t cls = 0;
    if (!ScanClassFromJson(j, &cls))
      return false;
    set->set(cls);
  }
  return true;
}

[[nodiscard]] inline bool ScanClassEditsFromJson(const json& a, std::vector<pointcloud::ClassEdit>* edits) {
  for (const json& j : a) {
    pointcloud::ClassEdit e;
    if (!ScanRegionFromJson(j.at("region"), &e.region) || !ScanClassFromJson(j.at("class"), &e.toClass) ||
        !ScanClipsFromJson(j.at("clips"), &e.clips) || !ScanClassSetFromJson(j.at("hiddenClasses"), &e.hiddenClasses))
      return false;
    edits->push_back(std::move(e));
  }
  return true;
}

[[nodiscard]] inline bool ScanViewFromJson(const json& o, pointcloud::ScanView* v) {
  if (!o.is_object())
    return false;
  try {
    if (const auto it = o.find("clips"); it != o.end() && !ScanClipsFromJson(*it, &v->clips))
      return false;
    if (const auto it = o.find("classEdits"); it != o.end() && !ScanClassEditsFromJson(*it, &v->classEdits))
      return false;
    if (const auto it = o.find("layerEdits"); it != o.end() && !ScanClassEditsFromJson(*it, &v->layerEdits))
      return false;
    if (const auto it = o.find("hiddenClasses"); it != o.end() && !ScanClassSetFromJson(*it, &v->hiddenClasses))
      return false;
    v->spacing = o.value("spacing", 0.0);
    v->classLayer = o.value("classLayer", std::string());
  } catch (const json::exception&) {
    return false;
  }
  // The layer names a file beside the cache, so it must be a plain name.
  const bool plainName = v->classLayer.size() <= 64 && std::all_of(v->classLayer.begin(), v->classLayer.end(), [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_';
  });
  return plainName && std::isfinite(v->spacing) && (v->spacing == 0.0 || v->spacing >= pointcloud::ScanView::kMinSpacing);
}

}  // namespace gsio
