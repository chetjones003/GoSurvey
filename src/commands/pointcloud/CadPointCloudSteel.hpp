#pragma once

#include "GoSurvey/PointCloud/SteelFinder.hpp"
#include "pointcloud/CadScanShapes.hpp"

#include <optional>
#include <string>
#include <vector>

/// POINTCLOUDSTEEL: beams, columns, channels, angles and tube of the AISC tables where the scan has them (issue #1953).
void RunPointCloudSteel(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

class PointCloudSteelSession final : public ScanShapeSession {
 public:
  PointCloudSteelSession();
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudSteel; }
  [[nodiscard]] std::vector<ScanShapeOption> options(const AppCommandState& st) const override;

 protected:
  [[nodiscard]] Finder finder(const AppCommandState& st) const override;
  [[nodiscard]] std::string take(const AppCommandState& st, std::any found, const ray3d::Vec3& clicked) override;
  void makeReview(const AppCommandState& st) override;
  [[nodiscard]] bool place(AppCommandState& st, std::string* why) override;
  [[nodiscard]] bool setOption(AppCommandState& st, const std::string& word, const std::string& value) override;

 private:
  [[nodiscard]] std::optional<pointcloud::SteelFit> chosenFit() const;
  void addSizeRow(const char* what, double standard, bool acrossX, const pointcloud::SteelSection& shape, const pointcloud::SteelPlace& place);

  pointcloud::ScannedSteel steel_;
  std::string type_ = "Auto";
  std::string size_;  ///< chosen instead of the best one; empty for that
  std::string drawnSize_;
  CadSolidPtr solid_;
};

}  // namespace stepengine
