#pragma once

#include "GoSurvey/PointCloud/SteelFinder.hpp"
#include "pointcloud/CadScanShapes.hpp"
#include <GoSurvey/Document/StandardSteelShapes.hpp>

#include <optional>
#include <string>
#include <vector>

/// POINTCLOUDSTEEL: beams, columns, channels, angles and tube of the AISC tables where the scan has them (issue
/// #1953), or European HE and IPE (issue #1988).
void RunPointCloudSteel(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

class PointCloudSteelSession final : public ScanShapeSession {
 public:
  explicit PointCloudSteelSession(SteelStandard standard);
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudSteel; }
  [[nodiscard]] std::vector<ScanShapeOption> options(const AppCommandState& st) const override;

 protected:
  [[nodiscard]] Finder finder(const AppCommandState& st) const override;
  [[nodiscard]] std::string take(const AppCommandState& st, std::any found, const ray3d::Vec3& clicked) override;
  void makeReview(const AppCommandState& st) override;
  [[nodiscard]] bool place(AppCommandState& st, std::string* why) override;
  [[nodiscard]] bool setOption(AppCommandState& st, const std::string& word, const std::string& value) override;

 private:
  [[nodiscard]] const StandardSteelShape& shapeOf(const pointcloud::SteelFit& fit) const;
  /// Whether \p shape is of the type that was chosen.
  [[nodiscard]] bool isType(const StandardSteelShape& shape) const;
  [[nodiscard]] const pointcloud::SteelFit& withUsualWall(const pointcloud::SteelFit& fit) const;
  /// In the unit its tables have.
  [[nodiscard]] std::string sizeText(double feet) const;
  [[nodiscard]] std::optional<pointcloud::SteelFit> chosenFit() const;
  void addSizeRow(const char* what, double standard, bool acrossX, const pointcloud::SteelSection& shape, const pointcloud::SteelPlace& place);

  SteelStandard standard_;          ///< the tables to look in
  pointcloud::ScannedSteel steel_;  ///< found in those tables
  std::string type_ = "Auto";
  std::string size_;  ///< chosen instead of the best one; empty for that
  std::string drawnSize_;
  CadSolidPtr solid_;
};

}  // namespace stepengine
