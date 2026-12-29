#pragma once

#include "CadCommands.hpp"
#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

/// Builds drawing-unit TreeOptions from \p drawingInsUnits (issue #1867).
[[nodiscard]] GoSurvey::Survey::f2f::TreeOptions FieldToFinishTreeOptions(int drawingInsUnits);

/// Materializes managed tree symbols (F2F_TREE / F2F_TREE_CONIFER), canopy dripline circles, upright tree MTEXT
/// labels, and refreshes any live tree inventory tables (issue #1867).
void SyncFieldToFinishTrees(AppCommandState& st, const GoSurvey::Survey::f2f::FieldToFinishResult& built,
                            const std::unordered_map<std::string, std::uint64_t>& oldCircleIds,
                            const std::unordered_map<std::string, std::uint64_t>& oldBlockIds,
                            bool syncLayerStyles, FieldToFinishRebuildSummary* summary);

/// Refreshes all live tree inventory CadTables in the drawing from \p trees.
void RefreshFieldToFinishTreeTables(AppCommandState& st, const std::vector<GoSurvey::Survey::f2f::GeneratedTree>& trees);

/// Places a live tree inventory table (F2FTREETABLE [x y]).
bool PlaceTreeTable(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
