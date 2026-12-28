#pragma once

#include "GoSurvey/PointCloud/TankFinder.hpp"
#include "pointcloud/CadScanShapes.hpp"

#include <array>
#include <string>
#include <vector>

/// POINTCLOUDTANK: tanks and vessels where the scan has them, with their lean, roundness and volume by height (issue #1953).
void RunPointCloudTank(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

class PointCloudTankSession final : public ScanShapeSession {
 public:
  PointCloudTankSession();
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudTank; }
  [[nodiscard]] std::vector<ScanShapeOption> options(const AppCommandState& st) const override;

 protected:
  [[nodiscard]] Finder finder(const AppCommandState& st) const override;
  [[nodiscard]] std::string take(const AppCommandState& st, std::any found, const ray3d::Vec3& clicked) override;
  void makeReview(const AppCommandState& st) override;
  [[nodiscard]] bool place(AppCommandState& st, std::string* why) override;
  [[nodiscard]] bool setOption(AppCommandState& st, const std::string& word, const std::string& value) override;

 private:
  [[nodiscard]] pointcloud::ScannedTank drawnTank(const AppCommandState& st) const;
  [[nodiscard]] std::string nameOf(std::size_t end) const;
  void addShapeRows(const AppCommandState& st, const pointcloud::ScannedTank& drawn);
  void addVolumes(const AppCommandState& st, const pointcloud::ScannedTank& drawn);

  pointcloud::ScannedTank tank_;
  enum class End : unsigned char { Auto, Flat, Cone, TwoToOne, Hemi };
  std::array<End, 2> ends_{};  ///< as chosen; the lower one first
  CadSolidPtr solid_;
};

}  // namespace stepengine
