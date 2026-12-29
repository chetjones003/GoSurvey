#pragma once

#include <GoSurvey/Document/cadblock.hpp>

#include <string>
#include <string_view>
#include <vector>

/// One of the standard pipe parts GoSurvey makes itself: butt-weld, socket-weld and threaded fittings, branch
/// outlets, weld-neck flanges and flanged nozzles (ADR 0025). Each is a row of published dimensions; its solid is built when it is
/// used, so the library ships no file for it.
struct StandardPipePart {
  std::string name;  ///< the block's name, e.g. `4in_ELBOW_90_LR`
  std::string description;
  CadPipePartType partType = CadPipePartType::None;
  std::string nominalSize;  ///< the run's size, or a reducer's large end
  std::string secondSize;   ///< the branch or small end when it differs, else empty
  CadPipePressureClass pressureClass = CadPipePressureClass::None;
  bool automatic = false;  ///< the one PIPERUN places for this type and these sizes
};

/// Every standard part, by size within each family.
[[nodiscard]] const std::vector<StandardPipePart>& StandardPipeParts();

/// The standard part called \p name (any case), or nullptr.
[[nodiscard]] const StandardPipePart* FindStandardPipePart(std::string_view name);

/// A standard weld-neck flange and the nozzle with one. Lengths in feet.
struct StandardFlangeSize {
  std::string flange, nozzle;  ///< names in \ref StandardPipeParts; empty for a size or class without one
  double diameter = 0.0;       ///< of the rim
  double flangeLength = 0.0;   ///< from the weld to the face
  double nozzleLength = 0.0;   ///< from the shell to the face
};
[[nodiscard]] StandardFlangeSize StandardFlange(std::string_view nominalSize, CadPipePressureClass pressureClass);

/// The standard long-radius butt-weld elbow of a size.
struct StandardElbowSize {
  std::string part;          ///< its name in \ref StandardPipeParts; empty for a size without one
  double centreToEnd = 0.0;  ///< in feet
};
/// \p type: `Elbow90` or `Elbow45`.
[[nodiscard]] StandardElbowSize StandardElbow(std::string_view nominalSize, CadPipePartType type);

/// Builds \p part's block: one hollow solid in feet and its connection points. False with \p why when its
/// geometry fails to build.
[[nodiscard]] bool BuildStandardPipePart(const StandardPipePart& part, CadBlockDefinition* out, std::string* why);
