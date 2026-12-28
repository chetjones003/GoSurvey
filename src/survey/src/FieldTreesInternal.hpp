#pragma once

#include <GoSurvey/Survey/FieldTrees.hpp>

#include <string>
#include <vector>

namespace GoSurvey::Survey::f2f::detail {

struct TreeShotInput {
  int pointId = 0;
  std::string code;
  std::string layer;
  std::string color = "ByLayer";
  std::string blockName;
  double blockScale = 1.0;
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  bool connect3d = true;
  ParsedTreeAttributes attrs;
};

/// Builds a GeneratedTree with scaled symbol factor, canopy radius, and display label.
[[nodiscard]] GeneratedTree BuildGeneratedTree(const TreeShotInput& in, double canopyRatio, const TreeOptions& options);

}  // namespace GoSurvey::Survey::f2f::detail
