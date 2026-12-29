#pragma once

#include "CadCommands.hpp"
#include "engine/CommandSession.hpp"

#include <string>
#include <vector>

/// Survey points taken from a scan (issue #1953).

/// POINTCLOUDPOINT [<code>]: a numbered survey point at each scan point clicked.
void RunPointCloudPoint(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// POINTCLOUDGRID <spacing> [GROUND|ALL] [<code>]: a survey point at the scan point nearest each crossing of a grid.
void RunPointCloudGrid(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

class PointCloudPointSession final : public CommandSession {
 public:
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudPoint; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;

 private:
  int placed_ = 0;
};

}  // namespace stepengine
