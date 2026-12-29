#pragma once

#include "CadCommands.hpp"

#include <string>
#include <vector>

/// POINTCLOUDSURFACE <name>[, GROUND|ALL][, WITHIN <height>|EVERY <spacing>][, MAX <points>] (issue #1953, ADR 0027):
/// starts reading the scans for a surface linked to them. Naming a surface that is linked already gives it these settings
/// and reads its scans again.
void RunPointCloudSurface(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
