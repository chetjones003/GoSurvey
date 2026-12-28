#pragma once

#include "CadCommands.hpp"

namespace stepengine {
class CommandRegistry;
/// Registers FIELDPHOTOS (PHOTOS, POINTPHOTOS, ATTACHPHOTOS) in the command registry (#1868).
void RegisterFieldPhotosCommands(CommandRegistry& reg);
}  // namespace stepengine
