#pragma once

#include "ProjectPointRules.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>

// The styles and labels a project drawing gives the shared points (projpts::PointLooks), as written to
// the drawing. Additive: a file without them opens with every point in its default style.

/// \p looks, with those of the points the drawing holds (\p held) in place of any older ones.
[[nodiscard]] inline nlohmann::json PointLooksToJson(projpts::PointLooks looks, const std::vector<SurveyPoint>& held) {
  for (const SurveyPoint& p : held)
    looks[p.id] = projpts::LookOf(p);
  nlohmann::json out = nlohmann::json::array();
  for (const auto& [id, look] : looks) {
    nlohmann::json o{{"id", id}, {"labelMtextAnnId", look.labelMtextAnnId}};
    if (!look.labelOnly) {
      o["styleName"] = look.styleName;
      o["labelStyleName"] = look.labelStyleName;
      o["labelStyle"] = static_cast<int>(look.labelStyle);
      o["labelSuppressed"] = look.labelSuppressed;
    }
    out.push_back(std::move(o));
  }
  return out;
}

/// The looks in \p doc; empty when it has none.
[[nodiscard]] inline projpts::PointLooks PointLooksFromJson(const nlohmann::json& doc) {
  projpts::PointLooks looks;
  const auto list = doc.find("pointLooks");
  if (list == doc.end() || !list->is_array())
    return looks;
  for (const nlohmann::json& o : *list) {
    if (!o.is_object() || !o.contains("id"))
      continue;
    projpts::PointLook look = projpts::LookOf(SurveyPoint{});
    look.labelOnly = !o.contains("styleName");
    look.styleName = o.value("styleName", look.styleName);
    look.labelStyleName = o.value("labelStyleName", look.labelStyleName);
    look.labelStyle = static_cast<SurveyPointLabelStyle>(std::clamp(
        o.value("labelStyle", static_cast<int>(look.labelStyle)), 0, static_cast<int>(SurveyPointLabelStyle::ElevDesc)));
    look.labelSuppressed = o.value("labelSuppressed", false);
    look.labelMtextAnnId = o.value("labelMtextAnnId", std::uint64_t{0});
    looks[o.value("id", 0)] = std::move(look);
  }
  return looks;
}

/// Notes that annotation \p labelId is the label of point \p id, keeping any styles known for it.
inline void RememberPointLabel(projpts::PointLooks& looks, int id, std::uint64_t labelId) {
  projpts::PointLook unknown;
  unknown.labelOnly = true;
  looks.try_emplace(id, unknown).first->second.labelMtextAnnId = labelId;
}
