#pragma once

#include <GoSurvey/Survey/FieldPhotos.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <string>
#include <vector>

namespace gsio {

inline void WriteFieldPhotosJson(const std::vector<GoSurvey::Survey::FieldPhotoLink>& photos, nlohmann::json& doc) {
  if (photos.empty()) return;
  nlohmann::json photosArr = nlohmann::json::array();
  for (const auto& ph : photos) {
    if (ph.relativePath.empty()) continue;
    nlohmann::json po = {{"id", ph.id},
                         {"pointId", ph.pointId},
                         {"relativePath", ph.relativePath},
                         {"fileName", ph.fileName},
                         {"matchSource", static_cast<int>(ph.matchSource)}};
    if (!ph.contentHash.empty()) po["contentHash"] = ph.contentHash;
    if (!ph.capturedAtIso.empty()) po["capturedAtIso"] = ph.capturedAtIso;
    if (ph.hasGps) {
      po["hasGps"] = true;
      po["lat"] = ph.latitudeDeg;
      po["lon"] = ph.longitudeDeg;
    }
    if (ph.hasAltitude) {
      po["hasAlt"] = true;
      po["alt"] = ph.altitudeMeters;
    }
    if (ph.exifOrientation != 1) po["orientation"] = ph.exifOrientation;
    if (ph.matchDistance > 0.0 && std::isfinite(ph.matchDistance)) po["matchDistance"] = ph.matchDistance;
    if (!ph.caption.empty()) po["caption"] = ph.caption;
    photosArr.push_back(std::move(po));
  }
  if (!photosArr.empty()) doc["fieldPhotos"] = std::move(photosArr);
}

inline void ReadFieldPhotosJson(const nlohmann::json& doc, std::vector<GoSurvey::Survey::FieldPhotoLink>& out) {
  out.clear();
  if (!doc.contains("fieldPhotos") || !doc["fieldPhotos"].is_array()) return;
  auto strOr = [](const nlohmann::json& o, const char* k, const char* def) -> std::string {
    const auto it = o.find(k);
    return (it != o.end() && it->is_string()) ? it->get<std::string>() : std::string(def);
  };
  auto intOr = [](const nlohmann::json& o, const char* k, int def) -> int {
    const auto it = o.find(k);
    return (it != o.end() && it->is_number_integer()) ? it->get<int>() : def;
  };
  auto boolOr = [](const nlohmann::json& o, const char* k, bool def) -> bool {
    const auto it = o.find(k);
    return (it != o.end() && it->is_boolean()) ? it->get<bool>() : def;
  };
  auto numOr = [](const nlohmann::json& o, const char* k, double def) -> double {
    const auto it = o.find(k);
    return (it != o.end() && it->is_number()) ? it->get<double>() : def;
  };
  for (const auto& po : doc["fieldPhotos"]) {
    if (!po.is_object()) continue;
    GoSurvey::Survey::FieldPhotoLink ph;
    ph.id = strOr(po, "id", "");
    ph.pointId = intOr(po, "pointId", 0);
    ph.relativePath = strOr(po, "relativePath", "");
    ph.fileName = strOr(po, "fileName", "");
    ph.contentHash = strOr(po, "contentHash", "");
    ph.capturedAtIso = strOr(po, "capturedAtIso", "");
    ph.hasGps = boolOr(po, "hasGps", false);
    ph.latitudeDeg = numOr(po, "lat", 0.0);
    ph.longitudeDeg = numOr(po, "lon", 0.0);
    if (!std::isfinite(ph.latitudeDeg) || !std::isfinite(ph.longitudeDeg) ||
        std::fabs(ph.latitudeDeg) > 90.0 || std::fabs(ph.longitudeDeg) > 180.0) {
      ph.hasGps = false;
      ph.latitudeDeg = ph.longitudeDeg = 0.0;
    }
    ph.hasAltitude = boolOr(po, "hasAlt", false);
    ph.altitudeMeters = numOr(po, "alt", 0.0);
    if (!std::isfinite(ph.altitudeMeters)) {
      ph.hasAltitude = false;
      ph.altitudeMeters = 0.0;
    }
    const int orient = intOr(po, "orientation", 1);
    ph.exifOrientation = (orient >= 1 && orient <= 8) ? orient : 1;
    const int srcInt = intOr(po, "matchSource", 0);
    ph.matchSource = (srcInt >= 0 && srcInt <= 2)
                         ? static_cast<GoSurvey::Survey::PhotoMatchSource>(srcInt)
                         : GoSurvey::Survey::PhotoMatchSource::Manual;
    const double md = numOr(po, "matchDistance", 0.0);
    ph.matchDistance = (std::isfinite(md) && md >= 0.0) ? md : 0.0;
    ph.caption = strOr(po, "caption", "");
    if (!ph.relativePath.empty() && ph.pointId > 0) {
      if (ph.fileName.empty()) ph.fileName = ph.relativePath;
      if (ph.id.empty()) ph.id = "photo_" + std::to_string(out.size() + 1);
      out.push_back(std::move(ph));
    }
  }
}

}  // namespace gsio
