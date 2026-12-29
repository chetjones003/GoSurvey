#pragma once

#include "pointcloud/CadPointCloudCompare.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

/// What POINTCLOUDCOMPARE and POINTCLOUDCLASH share (issue #1953).
namespace scanchecks {

using CompareRun = AppCommandState::PointCloudCompareAsync;

struct OpenScan {
  std::shared_ptr<const CadPointCloud> cloud;
  pointcloudcache::OpenCache cache;
};
/// Opens the clouds of \p run on its worker with nothing hidden, and adds how many points are to be read. Empty with the
/// error set when one cannot be.
[[nodiscard]] std::vector<OpenScan> OpenEveryPoint(CompareRun* run);

/// Gives \p check the clouds to work on and hands it to a worker, which does \p work; \p take then shows it. False after a
/// logged refusal.
bool StartCheck(AppCommandState& st, const char* verb, std::shared_ptr<ScanCheck> check, std::function<void(CompareRun*)> work,
                std::function<void(AppCommandState&, std::vector<std::string>&)> take, std::vector<std::string>& log);

/// Zooms to the stretch from \p from to \p to, \p size long, and marks it until the next mark.
void MarkPlace(AppCommandState& st, const ray3d::Vec3& from, const ray3d::Vec3& to, double size, std::vector<std::string>& log);

/// \p usedFeet in drawing units, or the default when that is 0.
[[nodiscard]] double UsedOr(const AppCommandState& st, double usedFeet, double defaultFeet);

/// The drawing still shows what \p check looked at, and nothing more when that was all of it.
[[nodiscard]] bool CheckedStill(AppCommandState& st, const ScanCheck& check);

}  // namespace scanchecks
