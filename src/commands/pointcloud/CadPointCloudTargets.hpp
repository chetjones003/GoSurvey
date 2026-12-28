#pragma once

#include "CadCommands.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <atomic>
#include <cstdint>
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

/// \ref TargetClouds without the ones on locked layers. Empty after a logged refusal: a read-only project, a search for
/// stray points still running, or no cloud.
[[nodiscard]] std::vector<std::uint64_t> StartOn(AppCommandState& st, const char* verb, std::vector<std::string>& log);

/// The visible scan point under the cursor that is nearest the eye. False when there is none.
[[nodiscard]] bool ScanPointUnder(AppCommandState& st, const ray3d::Ray& ray, ray3d::Vec3* at);

/// Reads the preview sample of a scan: about \p previewCap of the points \p cache shows, spread over all of it. This reads
/// the whole cache, so \p leavesRead and \p totalLeaves report how far it is, and \p cancel stops it.
void ReadSample(const pointcloudcache::OpenCache& cache, std::int64_t previewCap, pointcloud::PointSet* out,
                std::atomic<std::int64_t>* leavesRead = nullptr, std::atomic<std::int64_t>* totalLeaves = nullptr,
                const std::atomic<bool>* cancel = nullptr);
/// About the most points a preview has.
inline constexpr std::int64_t kPreviewCap = 2'000'000;

/// Points of a placed cloud, back in cache coordinates.
void MapToCache(const pointcloud::Placement& place, std::vector<double>* xyz);

}  // namespace pointcloudcmd
