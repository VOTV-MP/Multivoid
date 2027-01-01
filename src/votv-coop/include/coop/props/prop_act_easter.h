// coop/props/prop_act_easter.h -- a guest's act on the ominous bunny: a family of prop_act (coop/props/prop_act_families)
// whose target is the bunny, a world actor. The game's own body is cancelled on the guest (coop/world/easter_sync's watches),
// the act is asked of the host, and the host judges it and runs the bunny's own body.
//
// A given egg is in the guest's hand, which no id of the host's names: the host reads what that hand held as the ask
// arrived and builds a copy of it for the span of the bunny's playerUsedOn (coop/player/hand_carry). The egg leaves the
// guest's hand when the host answers that the bunny took it. Game thread.

#pragma once

#include <cstdint>

namespace coop::prop_act_easter {

enum class Act : uint8_t { TalkEnded = 1, Repeated, Give, Goodbye, Count };

// CLIENT: `act` on this client's copy `bunny`, asked of the host; `egg` is the held egg of a Give, else null. False when
// nothing was asked (the bunny is no copy of the host's, or an egg given before is unanswered).
bool Ask(Act act, void* bunny, void* egg = nullptr);

// [dev] A drill's hold on the ask: while held a client asks nothing, and the game's own body stays cancelled. Game thread.
void DevHoldAsk(bool held);

// [dev] CLIENT: how many times `act` was asked of the host in this process, a held ask left out. Game thread.
uint32_t DevAsked(Act act);

}  // namespace coop::prop_act_easter
