#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

/// The link of a surface to the point clouds it was made from, in the drawing payload (issue #1953). Additive: a surface
/// without one writes nothing. Included by GsIo.cpp after what declares `CadSurfaceScan`.
namespace gsio {

using nlohmann::json;

[[nodiscard]] inline json SurfaceScanToJson(const CadSurfaceScan& scan) {
  const bool even = scan.thin == CadSurfaceScan::Thin::EvenSpacing;
  json o = {{"clouds", scan.cloudIds},     {"groundOnly", scan.groundOnly}, {"thin", even ? "spacing" : "tolerance"},
            {"tolerance", scan.tolerance}, {"spacing", scan.spacing},       {"maxPoints", scan.maxPoints},
            {"readFrom", scan.readFrom}};
  if (scan.points)
    o["points"] = *scan.points;
  return o;
}

/// False when it is malformed: \p scan is then not to be used.
[[nodiscard]] inline bool SurfaceScanFromJson(const json& o, CadSurfaceScan* scan) {
  try {
    o.at("clouds").get_to(scan->cloudIds);
    o.at("groundOnly").get_to(scan->groundOnly);
    const std::string thin = o.at("thin").get<std::string>();
    if (thin != "tolerance" && thin != "spacing")
      return false;
    scan->thin = thin == "spacing" ? CadSurfaceScan::Thin::EvenSpacing : CadSurfaceScan::Thin::Tolerance;
    o.at("tolerance").get_to(scan->tolerance);
    o.at("spacing").get_to(scan->spacing);
    o.at("maxPoints").get_to(scan->maxPoints);
    o.at("readFrom").get_to(scan->readFrom);
    if (const auto it = o.find("points"); it != o.end())
      scan->points = std::make_shared<const std::vector<double>>(it->get<std::vector<double>>());
  } catch (const json::exception&) {
    return false;
  }
  const auto positive = [](double v) { return std::isfinite(v) && v > 0.0; };
  if (!scan->linked() || !positive(scan->tolerance) || !positive(scan->spacing) ||
      scan->maxPoints < CadSurfaceScan::kFewestMaxPoints || scan->maxPoints > CadSurfaceScan::kMostMaxPoints)
    return false;
  return !scan->points || (scan->points->size() % 3 == 0 && std::all_of(scan->points->begin(), scan->points->end(),
                                                                       [](double v) { return std::isfinite(v); }));
}

}  // namespace gsio
