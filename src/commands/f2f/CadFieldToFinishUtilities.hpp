#pragma once

#include "CadCommands.hpp"
#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

/// Materializes managed utility structure symbols, 3D invert-to-invert pipe polylines, downhill flow arrows,
/// pipe slope/size/material labels, and refreshes any live utility structure tables (issue #1866).
void SyncFieldToFinishUtilities(AppCommandState& st, const GoSurvey::Survey::f2f::FieldToFinishResult& built,
                                const std::unordered_map<std::string, std::uint64_t>& oldPolyIds,
                                const std::unordered_map<std::string, std::uint64_t>& oldBlockIds,
                                bool syncLayerStyles, FieldToFinishRebuildSummary* summary);

/// Refreshes all live utility structure CadTables in the drawing from \p network.
void RefreshUtilityStructureTables(AppCommandState& st, const GoSurvey::Survey::f2f::UtilityNetwork& network);

/// Places a live utility structure table (F2FSTRUCTTABLE [x y]).
bool PlaceUtilityStructureTable(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

/// Adds or removes a persisted manual pipe connection between two surveyed structures
/// (F2FCONNECTPIPE <fromPtId> <toPtId> [size] [material]  |  F2FCONNECTPIPE REMOVE <fromPtId> <toPtId>).
bool ConnectUtilityPipeCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
