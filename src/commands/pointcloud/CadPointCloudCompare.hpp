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

/// What a scan was compared with, and how far from it the scan is.
struct ScanComparison {
  // What it was compared with: a surface, else the objects.
  std::uint64_t surfaceId = 0;
  std::string surfaceName;
  std::shared_ptr<const CadTin> surface;
  ScanDesign design;

  pointcloud::DeviationSummary summary;
  std::shared_ptr<const ScanDeviations> deviations;  ///< for the clouds as they were
  bool changed = false;  ///< the scan or the design is not what was compared any more

  [[nodiscard]] std::string against() const { return surface ? "surface \"" + surfaceName + "\"" : design.text(); }
  /// What a distance over 0 and one below it are called.
  [[nodiscard]] const char* overWord() const { return surface ? "above" : "outside"; }
  [[nodiscard]] const char* underWord() const { return surface ? "below" : "inside"; }
};

/// How near the scan comes to each object of the design.
struct ScanClashes {
  enum class Kind : unsigned char { Clash, TooClose, Clear, NothingNear };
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
  ScanDesign design;
  std::vector<std::shared_ptr<const CadPointCloud>> clouds;
  std::vector<Row> rows;  ///< the worst first
  int shown = -1;         ///< the row marked in the drawing
  bool changed = false;   ///< as in \ref ScanComparison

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

void RunPointCloudCompare(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunPointCloudClash(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
