#pragma once

#include "GoSurvey/PointCloud/PoleFinder.hpp"
#include "pointcloud/CadScanShapes.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

/// POINTCLOUDPOLE: poles, trees and signs, with their thickness, height and lean, as solids and survey points (issue #1953).
void RunPointCloudPole(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

class PointCloudPoleSession final : public ScanShapeSession {
 public:
  PointCloudPoleSession();
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudPole; }
  [[nodiscard]] std::vector<ScanShapeOption> options(const AppCommandState& st) const override;

 protected:
  [[nodiscard]] Finder finder(const AppCommandState& st) const override;
  [[nodiscard]] std::string take(const AppCommandState& st, std::any found, const ray3d::Vec3& clicked) override;
  void makeReview(const AppCommandState& st) override;
  [[nodiscard]] bool place(AppCommandState& st, std::string* note) override;
  [[nodiscard]] bool setOption(AppCommandState& st, const std::string& word, const std::string& value) override;

 private:
  [[nodiscard]] pointcloud::PoleKind drawnKind() const { return kind_.value_or(pole_.kind); }
  [[nodiscard]] pointcloud::ScannedPole drawnPole(const AppCommandState& st) const;
  /// The top of all of it: the highest leaf, the upper edge of a sign, or the end of the shaft.
  [[nodiscard]] double highest(const pointcloud::ScannedPole& pole) const;
  [[nodiscard]] std::string pointCode(const AppCommandState& st) const;
  void addKindRows(const AppCommandState& st, const pointcloud::ScannedPole& drawn);

  pointcloud::ScannedPole pole_;
  std::optional<pointcloud::PoleKind> kind_;  ///< as chosen
  // What will be placed.
  CadSolidPtr solid_;
  ray3d::Vec3 foot_;
  double crown_ = 0.0;
  std::vector<ray3d::Vec3> panel_;
  std::string description_;
};

}  // namespace stepengine
