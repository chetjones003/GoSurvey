#pragma once

#include "CadCommands.hpp"
#include "GoSurvey/PointCloud/PipeTrace.hpp"
#include "pipe/CadPipeFittedRun.hpp"
#include "pointcloud/CadScanShapes.hpp"

#include <string>
#include <vector>

/// Pipes, flanges and nozzles taken from a scan (issue #1953). Click one on the scan, look at what was found and how well
/// it fits, then place it. Drawn as scanned, or squared up to level, plumb, 45 and 90 degrees and standard sizes.

/// POINTCLOUDPIPE: pipe runs, with their bends and flanges.
void RunPointCloudPipe(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// POINTCLOUDFLANGE [FLANGE|NOZZLE]: one standard part where the scan has a flange.
void RunPointCloudFlange(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

class PointCloudPipeSession final : public ScanShapeSession {
 public:
  /// \p part: a flange or nozzle, not a pipe run.
  explicit PointCloudPipeSession(bool part);

  [[nodiscard]] CadCommandKind kind() const override {
    return part_ ? CadCommandKind::PointCloudFlange : CadCommandKind::PointCloudPipe;
  }
  [[nodiscard]] std::vector<ScanShapeOption> options(const AppCommandState& st) const override;
  [[nodiscard]] ScanShapeSquare square(const AppCommandState& st) const override;

 protected:
  [[nodiscard]] Finder finder(const AppCommandState& st) const override;
  [[nodiscard]] std::string take(const AppCommandState& st, std::any found, const ray3d::Vec3& clicked) override;
  void makeReview(const AppCommandState& st) override;
  [[nodiscard]] bool place(AppCommandState& st, std::string* why) override;
  [[nodiscard]] bool setOption(AppCommandState& st, const std::string& word, const std::string& value) override;

 private:
  struct FlangeFit;
  struct FlangeSpots;
  void reviewRun(const AppCommandState& st);
  void reviewPart(const AppCommandState& st);
  void addFitRow(const AppCommandState& st, const CadPipeRun& drawn, const std::vector<double>& points);
  [[nodiscard]] FlangeSpots findFlanges(std::vector<ray3d::Vec3>* route);
  [[nodiscard]] FlangeFit fitFlange(double diameter) const;

  bool part_;
  pipetrace::Trace trace_;
  ray3d::Vec3 clicked_;
  std::string size_;  ///< chosen instead of the nearest; empty for that
  CadPipePressureClass class_ = CadPipePressureClass::None;  ///< likewise
  std::string nominalSize_;  ///< of what is drawn
  CadPipePressureClass pressureClass_ = CadPipePressureClass::None;  ///< of its flanges
  CadPipeFittedRun placed_;
};

}  // namespace stepengine
