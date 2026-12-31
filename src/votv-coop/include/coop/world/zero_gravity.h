// coop/world/zero_gravity.h -- the zero gravity event's props on every machine.
//
// trigger_agrav_C gathers the loose props within 100 m, switches their gravity off one by one and then back on. The event
// runs on the host alone (coop/world/event_fire_policy has no replay row for it). From its begin to its end this lane
// holds a row on the driven-prop channel (coop/props/prop_drive_host) for every prop it gathered: one that is not up yet
// is lifted by those under it, and one that is down is hit by those that fall after it. At the end the rows are let go,
// all but one a host's verb has claimed meanwhile, and each ends where its prop comes to rest. A client holds no rows:
// the event's ship, light and hum there are coop/world/zero_gravity_show's. Which player the event gathers
// round is coop/world/zero_gravity_camera's.
//
// Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>
#include <vector>

namespace coop::net { class Session; }

namespace coop::zero_gravity {

// Called from the subsystems' install pass, any number of times: keeps the session, watches the
// event's cloak and installs its lanes' seams.
void Install(coop::net::Session* session);

// Per gameplay tick. HOST: holds the gathered props' rows while the event runs, and lets them go after it.
void Tick();

// The last guest leaving keeps the list for the next one; the session's end drops everything.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// [dev] HOST, for the drill: how often the event's cloak has gone up and come down in this process. An end
// counted here has had its cue sent.
struct Seen { uint32_t begins = 0, ends = 0; };
Seen SeenCounts();

// [dev] HOST, for the drill: the running event's listed props. False, `out` empty, before the lane has taken
// them and once the event has ended.
struct Gathered { void* prop = nullptr; uint32_t eid = 0; };
bool ReadGathered(std::vector<Gathered>& out);

}  // namespace coop::zero_gravity
