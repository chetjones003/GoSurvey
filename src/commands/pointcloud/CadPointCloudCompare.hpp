#pragma once

#include "CadCommands.hpp"
#include "pointcloud/CadScanDesign.hpp"

#include "GoSurvey/PointCloud/Deviation.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

/// POINTCLOUDCOMPARE and POINTCLOUDCLASH (issue #1953). Both only look: neither changes the drawing, and what they find is
/// not saved with it.

/// What both of them checked, to tell when that is not what the drawing has any more.
struct ScanCheck {
  const char* working = "";  ///< "Comparing the Scan", while it is
  ScanDesign design;
  std::vector<std::shared_ptr<const CadPointCloud>> clouds;
  bool everyCloud = false;  ///< all that were visible, as none was selected
  bool changed = false;     ///< the scan or the design is not what was checked any more
};

/// What a scan was compared with, and how far from it the scan is.
struct ScanComparison : ScanCheck {
  // What it was compared with: a surface, else the objects of the design.
  std::uint64_t surfaceId = 0;
  std::string surfaceName;
  std::shared_ptr<const CadTin> surface;

  pointcloud::DeviationSummary summary;
  std::shared_ptr<const ScanDeviations> deviations;  ///< for the clouds as they were

  [[nodiscard]] std::string against() const { return surface ? "surface \"" + surfaceName + "\"" : design.text(); }
  /// What a distance over 0 and one below it are called.
  [[nodiscard]] const char* overWord() const { return surface ? "above" : "outside"; }
  [[nodiscard]] const char* underWord() const { return surface ? "below" : "inside"; }
};

/// How near the scan comes to each object of the design.
struct ScanClashes : ScanCheck {
  /// The first are listed first. NotChecked: the shape of the object could not be worked out.
  enum class Kind : unsigned char { Clash, TooClose, NotChecked, Clear, NothingNear };
  struct Row {
    std::size_t object = 0;  ///< of \ref design
    Kind kind = Kind::NothingNear;
    double gap = 0.0;        ///< to the nearest scan point, or below 0 how deep the deepest one is inside
    ray3d::Vec3 scanPoint, designPoint;
    std::int64_t inside = 0;    ///< scan points in the object, deeper than \ref overlap
    std::int64_t tooClose = 0;  ///< and nearer than \ref clearance, outside or not as deep
  };
  double clearance = 0.0, overlap = 0.0;
  double searched = 0.0;  ///< nothing farther than this is looked for
  std::vector<Row> rows;  ///< the worst first
  int shown = -1;         ///< the row marked in the drawing

  [[nodiscard]] int count(Kind kind) const;
};
[[nodiscard]] const char* ScanClashKindText(ScanClashes::Kind kind);

/// Lengths used last, or the defaults, in drawing units.
[[nodiscard]] double PointCloudCompareTolerance(const AppCommandState& st);
[[nodiscard]] double PointCloudCompareWithin(const AppCommandState& st);
[[nodiscard]] double PointCloudClashClearance(const AppCommandState& st);
[[nodiscard]] double PointCloudClashOverlap(const AppCommandState& st);

/// The report of \p comparison for the tolerance in use, as lines of what and how much.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> ScanComparisonReport(const AppCommandState& st,
                                                                                    const ScanComparison& comparison);
/// "1234.50, 678.90, 101.20", in world coordinates.
[[nodiscard]] std::string ScanPlaceText(const AppCommandState& st, const ray3d::Vec3& at);

/// Reaps a finished run, and keeps what is shown of the last ones in step with the drawing. Call every service tick.
void TickPointCloudCompare(AppCommandState& st, std::vector<std::string>& log);
/// Drops both results, as when another drawing is opened.
void EndPointCloudCompare(AppCommandState& st);
/// Shows the results a drawing had when it was left; either can be null.
void ResumePointCloudCompare(AppCommandState& st, std::shared_ptr<ScanComparison> comparison, std::shared_ptr<ScanClashes> clashes);

void RunPointCloudCompare(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunPointCloudClash(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
