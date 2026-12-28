#pragma once

#include "CadCommands.hpp"

#include <string>
#include <vector>

/// POINTCLOUDSTRAY [<distance>|AUTO] [<neighbours>] (issue #1953): starts a background search for points with next to
/// nothing around them. \ref TickPointCloudStray (CadPointCloudCommands.hpp) gives them class 7, Noise, and hides it.
void RunPointCloudStray(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
