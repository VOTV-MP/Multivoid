// coop/commands/mv_rights.h -- `rights`, the leaf of `/mv user <who>` (mv_rights.cpp). Private to the folder.

#pragma once

#include "coop/commands/command_registry.h"
#include "coop/commands/mv_ports.h"

namespace coop::commands::mv {

CommandSpec RightsSpec(const Ports& p);

}  // namespace coop::commands::mv
