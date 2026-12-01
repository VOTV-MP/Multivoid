// coop/session/world_event_subsystems.h -- the world events' and creatures' slice of the sync-module fan-out.
//
// The lanes that carry a host-only world event or an ambient creature to every peer: the ambient
// births, the deer and trees, the dirt holes and branches, the event cues, the scheduled events, the
// begin and end edges of the game's event registry, the creature events, and the sus holes' tick and
// teardown. subsystems.cpp calls each of the three entries from the one place its own list held this
// family, so the call order across the whole fan-out is the one it always had. The sus hole's install
// stays in subsystems.cpp: it runs in the load window, ahead of the world.

#pragma once

namespace coop::net { class Session; }

namespace coop::subsystems::world_events {

// The family's observer installs, in the fan-out's order. Game thread only.
void Install(coop::net::Session& session);

// The family's per-tick calls, each in its perf bucket, in the fan-out's order. Game thread only.
void Tick(coop::net::Session& session);

// The family's session teardown calls, in the fan-out's order. Game thread only.
void OnDisconnect();

}  // namespace coop::subsystems::world_events
