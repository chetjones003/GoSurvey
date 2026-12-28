#pragma once

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <string>
#include <vector>

namespace GoSurvey::Survey::f2f::detail {

/// One surveyed shot contributing to the F2F utility structure network.
struct UtilityShotInput {
  int pointId = 0;
  std::string code;
  std::string stringNumber;
  std::string layer;
  std::string color;
  std::string blockName;
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  bool explicitBegin = false;
  bool explicitEnd = false;
  bool explicitClose = false;
  ParsedUtilityAttributes attrs;
};

/// True when a line code represents a gravity utility pipe run (e.g. STM, SAN, STORM, SEWER, PIPE, CULV).
[[nodiscard]] bool IsUtilityPipeLineCode(std::string_view upperCode);

/// Builds the live utility structures and gravity pipes from surveyed structure shots, utility pipe strings,
/// and persisted manual pipe links (issue #1866).
/// Any index in \p allStrings whose entire span was consumed by generated UtilityPipes is flagged in
/// \p outConsumedStringIndices so plain rim-level linework is not drawn on top of invert-to-invert pipes.
[[nodiscard]] UtilityNetwork BuildUtilityNetwork(const std::vector<UtilityShotInput>& structureShots,
                                                 const std::vector<GeneratedString>& allStrings,
                                                 const std::vector<ManualUtilityPipeLink>& manualPipeLinks,
                                                 std::vector<char>* outConsumedStringIndices = nullptr);

}  // namespace GoSurvey::Survey::f2f::detail
