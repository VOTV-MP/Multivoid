// coop/moderation/host_notice.h -- what the host is told of a guest's doing: a count of one kind of act inside a window
// (host_notice_core) and one line on the host's own screen when it reaches its limit. Nobody else is told and nobody is
// acted on. Host only, game thread.

#pragma once

#include "coop/moderation/host_notice_core.h"

namespace coop::moderation::host_notice {

// Subscribes the feeders, and drops a slot's counts when it changes hands. Once.
void Install();

// One more of `kind` by the guest in `slot`. The host's own slot 0 is not counted.
void Count(int slot, Kind kind);

// [dev] what coop/dev/lightning_drill reads: how many times the host was told since the process began. Game thread.
namespace dev {
uint32_t Told();
}  // namespace dev

}  // namespace coop::moderation::host_notice
