#pragma once

#include "CadCommands.hpp"
#include "engine/CommandSession.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/// What the point cloud commands share: which clouds they work on, and the checks each makes first.
namespace pointcloudcmd {

/// Entity ids of the selected clouds, or of every visible one when none is selected.
[[nodiscard]] std::vector<std::uint64_t> TargetClouds(const AppCommandState& st);

/// Index of the cloud with entity id \p id, or -1.
[[nodiscard]] int IndexOfCloud(const AppCommandState& st, std::uint64_t id);

/// The locked layer the cloud at \p index is on, or null.
[[nodiscard]] const CadLayerRow* LockedLayerOf(const AppCommandState& st, std::size_t index);

/// The ones of \p ids that may be changed now. Logs why for the rest: a read-only project, a locked layer, or erased.
/// Asked again when a change is made: a command can be long under way by then.
[[nodiscard]] std::vector<std::uint64_t> Changeable(const AppCommandState& st, const char* verb,
                                                    const std::vector<std::uint64_t>& ids, std::vector<std::string>& log);

/// A command is reading a scan in the background.
[[nodiscard]] bool ScanJobRunning(const AppCommandState& st);
/// False after a logged refusal while a command is reading a scan in the background. One at a time: what one finds changes
/// what the others read.
[[nodiscard]] bool NoScanJobRunning(const AppCommandState& st, const char* verb, std::vector<std::string>& log);

/// \ref TargetClouds without the ones on locked layers. Empty after a logged refusal: a read-only project, a scan still
/// being read, or no cloud.
[[nodiscard]] std::vector<std::uint64_t> StartOn(AppCommandState& st, const char* verb, std::vector<std::string>& log);

/// The line of sight through a click. In plan the viewport gives none; it is straight down.
[[nodiscard]] ray3d::Ray SightOf(const stepengine::StepPickInput& pick);

/// The visible scan point under the cursor that is nearest the eye, and the index of its cloud. Only of the clouds \p reads is
/// true for, when it is given. That is enough to say which thing was clicked. When the place itself is \p measured, it is the one nearest
/// the cursor of those in front. False when there is none.
[[nodiscard]] bool ScanPointUnder(AppCommandState& st, const ray3d::Ray& ray, ray3d::Vec3* at, int* cloud = nullptr,
                                  const std::function<bool(int cloud)>& reads = nullptr, bool measured = false);

/// The index of the visible cloud with a point right at \p place, as a snap to one gives it, or -1.
[[nodiscard]] int ScanWithPointAt(AppCommandState& st, const ray3d::Vec3& place);

/// Reads the preview sample of a scan: about \p previewCap of the points \p cache shows, spread over all of it. This reads
/// the whole cache, so \p leavesRead and \p totalLeaves report how far it is, and \p cancel stops it.
void ReadSample(const pointcloudcache::OpenCache& cache, std::int64_t previewCap, pointcloud::PointSet* out,
                std::atomic<std::int64_t>* leavesRead = nullptr, std::atomic<std::int64_t>* totalLeaves = nullptr,
                const std::atomic<bool>* cancel = nullptr);
/// About the most points a preview has.
inline constexpr std::int64_t kPreviewCap = 2'000'000;

/// The class of point \p i, 0 where the scan has none.
[[nodiscard]] inline std::uint8_t ClassAt(const pointcloud::PointSet& points, std::size_t i) {
  return points.classes.empty() ? std::uint8_t{0} : points.classes[i];
}

/// Reads every leaf of \p cache on a worker, telling \p job how far it is. False when \p use returned false, the job was
/// stopped, or a leaf could not be read, which sets \p error. Leaves \p wanted is false for, by their boxes in cache coordinates, are
/// not read.
bool ReadScan(const pointcloudcache::OpenCache& cache, AppCommandState::PointCloudJob* job, std::string* error,
              const std::function<bool(const pointcloud::PointSet&)>& use, const std::function<bool(const pointcloud::Bounds&)>& wanted = nullptr);

/// Gives \p use every point \p cache shows, or only those of class 2, in drawing coordinates and in cache coordinates.
/// Otherwise as \ref ReadScan.
template <class Use>
bool ReadScanPoints(const pointcloudcache::OpenCache& cache, const pointcloud::Placement& placement, bool groundOnly,
                    AppCommandState::PointCloudJob* job, std::string* error, Use use,
                    const std::function<bool(const pointcloud::Bounds&)>& wanted = nullptr) {
  return ReadScan(cache, job, error, [&](const pointcloud::PointSet& leaf) {
    for (std::size_t i = 0; i < leaf.count(); ++i) {
      if (groundOnly && ClassAt(leaf, i) != pointcloud::kClassGround)
        continue;
      const double* p = &leaf.xyz[i * 3];
      double at[3];
      placement.toDrawing(p[0], p[1], p[2], at);
      use(at, p);
    }
    return true;
  }, wanted);
}

struct PlanExtent {
  double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
};
/// About how far the points \p clouds show reach in the drawing's plan. From the preview, or the boxes of the octree's
/// leaves when that is not a sample of what is shown.
[[nodiscard]] PlanExtent ShownPlanExtent(const std::vector<std::shared_ptr<const CadPointCloud>>& clouds);

/// Opens the cache of \p pc on a worker, seen as the drawing shows it. False with \p error set when it cannot be, or when
/// the file with its classes is lost: what is shown is then not known.
[[nodiscard]] bool OpenShown(const CadPointCloud& pc, pointcloudcache::OpenCache* cache, std::string* error);

/// The drawing still shows the points of every one of \p clouds where it did when a worker got them: none was changed,
/// moved, hidden or deleted. Their previews may
/// have been read again meanwhile.
[[nodiscard]] bool StillShown(const AppCommandState& st, const std::vector<std::shared_ptr<const CadPointCloud>>& clouds);

/// Points of a placed cloud, back in cache coordinates.
void MapToCache(const pointcloud::Placement& place, std::vector<double>* xyz);

}  // namespace pointcloudcmd
