// coop/world/world_speed_sync.h -- the time clock's world speed, the host's on every copy.
//
// A client's press of a time clock runs on the host (coop/props/prop_act_self), whose clock's timeline then sets the
// world's speed (SetGlobalTimeDilation) on the host alone. Here each step of the host's clock timeline sends the speed
// (WorldSpeed) when it moved by 0.02 or the timeline ended, and a client sets its world to it. A joiner is sent it at its
// world-ready, a speed set while the host was alone included.
//
// A sleep ends with the world back at 1 on the machine that slept (coop/player/sleep_rest): the host's wake is told to the
// clients, and a client's wake takes the host's speed again. A client asleep keeps its rest's own speed until then.
// Game thread.
#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::world_speed_sync {

void Install(coop::net::Session* session);

// HOST, a joiner's world-ready edge: the clock's speed, to that slot, while the world still runs at it.
void SendJoin(int slot);

// CLIENT: the host's world speed, its bounds checked by the dispatcher.
void OnState(float speed);

// The clock timelines that have ended on this machine, for a drill that judges after a turn.
uint32_t ClockEnds();

// This peer's session ended: a client forgets the host's speed. The host keeps its own, for the next joiner.
void OnDisconnect();

}  // namespace coop::world_speed_sync
