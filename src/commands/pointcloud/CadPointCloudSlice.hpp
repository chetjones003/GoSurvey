#pragma once

#include "CadCommands.hpp"
#include "engine/CommandSession.hpp"

#include <optional>
#include <string>
#include <vector>

/// POINTCLOUDSLICE LEVEL|VERTICAL|UCS|MOVE <offset>|THICKNESS <thickness>|OFF: shows a thin slab of the scans to draw over
/// (issue #1953). Belongs to the view: no undo step, and not saved.
void RunPointCloudSlice(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

/// The clicks that say where a slice goes: a height, or a line seen from above.
class PointCloudSliceSession final : public CommandSession {
 public:
  explicit PointCloudSliceSession(bool vertical) : vertical_(vertical) {}

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudSlice; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) override;
  void onCancel(AppCommandState&, std::vector<std::string>&) override {}

 private:
  /// True when the slice is made.
  [[nodiscard]] bool addPoint(AppCommandState& st, const ray3d::Vec3& p, std::vector<std::string>& log);

  bool vertical_;
  std::optional<ray3d::Vec3> first_;
};

}  // namespace stepengine
