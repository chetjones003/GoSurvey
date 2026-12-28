#pragma once

#include "GoSurvey/PointCloud/EdgeFinder.hpp"
#include "GoSurvey/PointCloud/FlatFace.hpp"
#include "pointcloud/CadScanShapes.hpp"

#include <string>
#include <utility>
#include <vector>

/// Lines taken from a scan (issue #1953): the outlines of flat faces and where they meet, and curbs and other edges.

/// POINTCLOUDFACE: closed 3D polylines round faces, and lines where they meet.
void RunPointCloudFace(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// POINTCLOUDEDGE: 3D polylines along curbs, pavement edges and breaks in the ground.
void RunPointCloudEdge(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace stepengine {

class PointCloudFaceSession final : public ScanShapeSession {
 public:
  PointCloudFaceSession();
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudFace; }
  [[nodiscard]] std::vector<ScanShapeOption> options(const AppCommandState& st) const override;

 protected:
  [[nodiscard]] Finder finder(const AppCommandState& st) const override;
  [[nodiscard]] std::string take(const AppCommandState& st, std::any found, const ray3d::Vec3& clicked) override;
  void makeReview(const AppCommandState& st) override;
  [[nodiscard]] bool place(AppCommandState& st, std::string* why) override;
  [[nodiscard]] bool setOption(AppCommandState& st, const std::string& word, const std::string& value) override;

 private:
  pointcloud::FlatFace scanned_, drawn_;
  struct Placed {
    pointcloud::FlatFace face;  ///< as drawn
    bool outlined = false;
  };
  std::vector<Placed> placed_;  ///< since the command began
  std::vector<std::pair<ray3d::Vec3, ray3d::Vec3>> meets_;  ///< where the drawn one meets them
};

class PointCloudEdgeSession final : public ScanShapeSession {
 public:
  PointCloudEdgeSession();
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudEdge; }
  [[nodiscard]] std::vector<ScanShapeOption> options(const AppCommandState& st) const override;
  [[nodiscard]] ScanShapeSquare square(const AppCommandState& st) const override;

 protected:
  [[nodiscard]] Finder finder(const AppCommandState& st) const override;
  [[nodiscard]] std::string take(const AppCommandState& st, std::any found, const ray3d::Vec3& clicked) override;
  void makeReview(const AppCommandState& st) override;
  [[nodiscard]] bool place(AppCommandState& st, std::string* why) override;
  [[nodiscard]] bool setOption(AppCommandState& st, const std::string& word, const std::string& value) override;
  void setSquare(AppCommandState& st, bool on, double tolerance) const override;

 private:
  pointcloud::ScannedEdge edge_;
  std::vector<std::vector<ray3d::Vec3>> drawn_;
};

}  // namespace stepengine
