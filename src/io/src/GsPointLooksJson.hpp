#pragma once

#include "ProjectPointRules.hpp"

#include <nlohmann/json.hpp>

// The styles and labels a project drawing gives the shared points (projpts::PointLooks), as written to
// the drawing. Additive: a file without them opens with every point in its default style.

/// \p looks, with those of the points the drawing holds (\p held) in place of any older ones.
[[nodiscard]] inline nlohmann::json PointLooksToJson(projpts::PointLooks looks, const std::vector<SurveyPoint>& held) {
  for (const SurveyPoint& p : held)
    looks[p.id] = projpts::LookOf(p);
  nlohmann::json out = nlohmann::json::array();
  for (const auto& [id, look] : looks)
    out.push_back({{"id", id},
                   {"styleName", look.styleName},
                   {"labelStyleName", look.labelStyleName},
                   {"labelMtextAnnId", look.labelMtextAnnId}});
  return out;
}

/// The looks in \p doc; empty when it has none.
[[nodiscard]] inline projpts::PointLooks PointLooksFromJson(const nlohmann::json& doc) {
  projpts::PointLooks looks;
  const auto list = doc.find("pointLooks");
  if (list == doc.end() || !list->is_array())
    return looks;
  const SurveyPoint defaults;
  for (const nlohmann::json& o : *list)
    if (o.is_object() && o.contains("id"))
      looks[o.value("id", 0)] = {o.value("styleName", defaults.styleName),
                                 o.value("labelStyleName", defaults.labelStyleName),
                                 o.value("labelMtextAnnId", std::uint64_t{0})};
  return looks;
}
