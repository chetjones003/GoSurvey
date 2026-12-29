#pragma once

#include "CadCommands.hpp"

#include <string>
#include <vector>

/// Commands that work the classes of a whole scan out in the background (issue #1953). \ref TickPointCloudClassify
/// (CadPointCloudCommands.hpp) applies what they find.

/// POINTCLOUDSTRAY [<distance>|AUTO] [<neighbours>]: points with next to nothing around them become class 7, Noise, which
/// is then hidden.
void RunPointCloudStray(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// POINTCLOUDGROUND [<object size> [<slope %> [<height>]]] [REDO]: the ground becomes class 2. A scan that has ground
/// already keeps it unless REDO is given.
void RunPointCloudGround(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
