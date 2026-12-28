#pragma once

#include "CadCommands.hpp"
#include "engine/CommandSession.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

/// Which points of a scan the drawing has: clips, classes, stray points and thinning (issue #1953). Nothing here changes
/// the scan or its cache. Each change replaces the immutable cloud with one holding another `pointcloud::ScanView`, so it
/// is one undo step, and everything that reads the cloud follows by itself.

/// \p pc seen through \p view: preview, octree and classes brought up to date. It may show nothing at all. Null with \p why
/// set when the view cannot be used. What takes too long to find out here is left to \ref TickPointCloudRefresh.
[[nodiscard]] std::shared_ptr<const CadPointCloud> PointCloudWithView(const CadPointCloud& pc, pointcloud::ScanView view,
                                                                      std::string* why);

/// \p pc with its preview read again from the scan. Takes as long as reading the whole scan: for a worker. Null when it
/// could not be read or \p cancel was set; \p note is what to tell the user, if anything.
[[nodiscard]] std::shared_ptr<const CadPointCloud> PointCloudReadAgain(const CadPointCloud& pc,
                                                                       const std::atomic<bool>& cancel,
                                                                       std::string* note);

enum class PointCloudShape : std::uint8_t { Rectangle, Polygon, Box };

namespace stepengine {

/// POINTCLOUDCLIP and POINTCLOUDCLASS: draws a rectangle, polygon or box and clips the scans to it, or gives the points
/// inside a class.
class PointCloudRegionSession final : public CommandSession {
 public:
  enum class Action : std::uint8_t { Clip, Paint };

  PointCloudRegionSession(Action action, PointCloudShape shape, std::vector<std::uint64_t> cloudIds)
      : action_(action), shape_(shape), cloudIds_(std::move(cloudIds)) {}

  [[nodiscard]] CadCommandKind kind() const override {
    return action_ == Action::Clip ? CadCommandKind::PointCloudClip : CadCommandKind::PointCloudClass;
  }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;

  /// The edges to rubber-band, two points a segment, with the cursor as the next pick.
  /// \p cursorHasHeight is false when the cursor is on no object: a click then takes a box's height from the scan, which
  /// is not known before it is made.
  [[nodiscard]] std::vector<ray3d::Vec3> previewSegments(const ray3d::Vec3& cursor, bool cursorHasHeight) const;

 private:
  /// The plane the outline is drawn in: the screen for a rectangle or polygon, the UCS for a box.
  struct Frame {
    ray3d::Vec3 u{1.0, 0.0, 0.0}, v{0.0, 1.0, 0.0}, n{0.0, 0.0, 1.0};
  };
  [[nodiscard]] const char* verb() const { return action_ == Action::Clip ? "POINTCLOUDCLIP" : "POINTCLOUDCLASS"; }
  [[nodiscard]] std::vector<ray3d::Vec3> corners(const ray3d::Vec3* cursor) const;
  [[nodiscard]] double heightOf(const ray3d::Vec3& p) const;
  /// Both return true when the command is over.
  [[nodiscard]] bool addPoint(AppCommandState& st, const ray3d::Vec3& p, std::vector<std::string>& log);
  [[nodiscard]] bool apply(AppCommandState& st, std::vector<std::string>& log);

  Action action_;
  PointCloudShape shape_;
  std::vector<std::uint64_t> cloudIds_;
  Frame frame_;
  double datum_ = 0.0;  ///< height of the UCS's elevation 0 above the first corner
  std::vector<ray3d::Vec3> outline_;
  std::vector<double> heights_;  ///< box only: the levels given so far, above the first corner
};

}  // namespace stepengine
