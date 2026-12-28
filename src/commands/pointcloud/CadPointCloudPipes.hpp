#pragma once

#include "CadCommands.hpp"
#include "engine/CommandSession.hpp"
#include "pipe/CadPipeFlangedRun.hpp"

#include <string>
#include <vector>

/// Pipes, flanges and nozzles taken from a scan (issue #1953). Click one on the scan, look at what was found and how well
/// it fits, then place it. Drawn as scanned, or squared up to level, plumb, 45 and 90 degrees and standard sizes.

/// POINTCLOUDPIPE: pipe runs, with their bends and flanges.
void RunPointCloudPipe(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// POINTCLOUDFLANGE [FLANGE|NOZZLE]: one standard part where the scan has a flange.
void RunPointCloudFlange(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

class PointCloudPipeSession final : public CommandSession {
 public:
  /// \p part: a flange or nozzle, not a pipe run.
  explicit PointCloudPipeSession(bool part) : part_(part) {}

  [[nodiscard]] CadCommandKind kind() const override {
    return part_ ? CadCommandKind::PointCloudFlange : CadCommandKind::PointCloudPipe;
  }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  void onReset(AppCommandState& st) override;

  /// The pipe was followed from the scan point \p clicked.
  void found(AppCommandState& st, pipetrace::Trace trace, const ray3d::Vec3& clicked, std::vector<std::string>& log);
  [[nodiscard]] const char* verb() const { return part_ ? "POINTCLOUDFLANGE" : "POINTCLOUDPIPE"; }
  [[nodiscard]] const ScannedPipeReview* review() const { return trace_.ok ? &review_ : nullptr; }
  [[nodiscard]] const std::vector<double>* preview() const { return trace_.ok ? &preview_ : nullptr; }

 private:
  struct FlangeFit;
  struct FlangeSpots;
  void makeReview(const AppCommandState& st);  ///< makes \ref placed_, \ref review_ and \ref preview_ from the trace
  void reviewRun(const AppCommandState& st);
  void reviewPart(const AppCommandState& st);
  void addRow(const std::string& what, const std::string& found) { review_.report.push_back({what, found}); }
  void addFitRow(const AppCommandState& st, const CadPipeRun& drawn, const std::vector<double>& points);
  [[nodiscard]] FlangeSpots findFlanges(std::vector<ray3d::Vec3>* route);
  [[nodiscard]] FlangeFit fitFlange(double diameter) const;
  void logReview(std::vector<std::string>& log) const;

  bool part_;
  pipetrace::Trace trace_;
  ray3d::Vec3 clicked_;
  std::string size_;  ///< chosen instead of the nearest; empty for that
  CadPipePressureClass class_ = CadPipePressureClass::None;  ///< likewise
  CadPipeFlangedRun placed_;
  ScannedPipeReview review_;
  std::vector<double> preview_;
};

}  // namespace stepengine
