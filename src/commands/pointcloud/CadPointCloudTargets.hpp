#pragma once

#include "CadCommands.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <cstdint>
#include <string>
#include <vector>

/// What the point cloud commands share: which clouds they work on, and the checks each makes first.
namespace pointcloudcmd {

/// Entity ids of the selected clouds, or of every visible one when none is selected.
[[nodiscard]] std::vector<std::uint64_t> TargetClouds(const AppCommandState& st);

/// Index of the cloud with entity id \p id, or -1.
[[nodiscard]] int IndexOfCloud(const AppCommandState& st, std::uint64_t id);

/// \ref TargetClouds without the ones on locked layers. Empty after a logged refusal: a read-only project, a search for
/// stray points still running, or no cloud.
[[nodiscard]] std::vector<std::uint64_t> StartOn(AppCommandState& st, const char* verb, std::vector<std::string>& log);

/// The visible scan point under the cursor that is nearest the eye. False when there is none.
[[nodiscard]] bool ScanPointUnder(AppCommandState& st, const ray3d::Ray& ray, ray3d::Vec3* at);

/// Points of a placed cloud, back in cache coordinates.
void MapToCache(const pointcloud::Placement& place, std::vector<double>* xyz);

}  // namespace pointcloudcmd
