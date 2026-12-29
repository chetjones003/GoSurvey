#pragma once

#include "GoSurvey/PointCloud/ScanFit.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

struct AppCommandState;
struct CadPointCloud;

/// POINTCLOUDFIT (issue #1953): moves a scan onto control points, or onto the other scans. Nothing moves before the user has
/// seen what would be left over.

/// A place clicked on the scan and where it belongs, in drawing coordinates.
struct ScanFitPair : pointcloud::FitPair {
  std::string name;  ///< what it belongs on: "point 101", or the file of a scan. Empty for coordinates and other snaps
  std::optional<int> point;                   ///< the number of that survey point
  std::shared_ptr<const CadPointCloud> scan;  ///< or that scan as it was then
};

/// What the running command has so far.
struct ScanFitReview {
  struct Row {
    std::string what, found;
  };
  std::string scan;  ///< the file of the one that will move; empty before it is known
  std::vector<ScanFitPair> pairs;
  std::vector<ray3d::Vec3> off;  ///< for each pair, how far the scan ends up from where it belongs
  bool waiting = false;          ///< a place on the scan was clicked, and not yet where it belongs
  bool ready = false;            ///< there is a move to make
  std::vector<Row> report;
  int shown = -1;         ///< the pair pointed out in the drawing
  unsigned revision = 0;  ///< another one for each change
};
/// Null while the command does not run.
[[nodiscard]] const ScanFitReview* ScanFitInReview(const AppCommandState& st);
/// The pairs, and the box round the scan where it would be: two points a segment. Empty while the command does not run.
[[nodiscard]] std::vector<double> ScanFitPreview(const AppCommandState& st);

/// How far off a scan is looked for on the others, in drawing units: what was used last, or the default.
[[nodiscard]] double PointCloudFitReach(const AppCommandState& st);

/// Takes what the worker found to the command. Call every service tick.
void TickPointCloudFit(AppCommandState& st, std::vector<std::string>& log);

void RunPointCloudFit(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
