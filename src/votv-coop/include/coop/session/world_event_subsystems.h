// coop/session/world_event_subsystems.h -- the world events' and creatures' slice of the sync-module fan-out.
//
// The lanes that carry a host-only world event or an ambient creature to every peer: the ambient
// births, the deer and trees, the dirt holes and branches, the event cues, the scheduled events, the
// begin and end edges of the game's event registry, the creature events, the host-only events a lane
// carries to every peer (the event count, the Arirals' reputation and tower ship, the obelisk, the
// event box, the Rozital scouts, the flyovers, the siren post, the wanderers), and the sus holes' tick
// and teardown. A new event lane's three calls go here, never in subsystems.cpp. subsystems.cpp calls
// each of the three entries from one place; the event lanes' ticks run together at the entry's head.
// The sus hole's install stays in subsystems.cpp: it runs in the load window, ahead of the world.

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
