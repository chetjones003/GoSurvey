#pragma once

#include "CadCommands.hpp"

namespace stepengine {
class CommandRegistry;
/// Registers F2FREBUILD, F2FRELINK, F2FDETACH, and F2FLIBRARY in the command registry.
void RegisterFieldToFinishCommands(CommandRegistry& reg);
}  // namespace stepengine
