#pragma once

#include "CadCommands.hpp"

namespace stepengine {
class CommandRegistry;
/// Registers IMPORTRW5 and RAWDATA (RAWOBS / RAWEDITOR / F2FRAW) commands (issue #1861).
void RegisterRawObsCommands(CommandRegistry& reg);
}  // namespace stepengine
