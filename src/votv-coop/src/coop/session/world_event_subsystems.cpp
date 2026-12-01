// coop/session/world_event_subsystems.cpp -- see coop/session/world_event_subsystems.h.

#include "coop/session/world_event_subsystems.h"

#include "coop/creatures/ambient_creature_sync.h"
#include "coop/dev/perf_probe.h"
#include "coop/world/ambient_births.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/world/creature_event_relay.h"  // the host's creature events, carried to every client's count
#include "coop/world/event_active_sync.h"  // the native activeEvents registry probe
#include "coop/world/event_cue_sync.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/sus_hole_intent.h"
#include "ue_wrap/core/walk_timer.h"  // per-sync [WALK-TIME] attribution (diagnostic)

namespace coop::subsystems::world_events {

void Install(coop::net::Session& session) {
    coop::ambient_births::Install();  // the ambient actors' births and deaths, named once for the two lanes below
    coop::ambient_creature_sync::Install(&session);  // the host's deer and walking trees
    coop::ambient_fixture_sync::Install(&session);  // the host's dirt holes and beehive branches
    coop::event_cue_sync::Install(&session);  // cosmetic emitter cues: the host's runEvent watch and its emitter-birth listener send them, the client replays
    coop::event_fire_sync::Install(&session);  // scheduled events: the host's runEvent/runSpecialEvent watches -> EventFire; client hold + policy replay
    coop::event_active_sync::Install(&session);  // the host's setEvent watch: begin/end edges; the join snapshot reads the game's registry
    coop::creature_event_relay::Install(&session);  // a creature's setEvent: the host's count per creature, applied to its mirror on a client
}

void Tick(coop::net::Session& session) {
    namespace PP = coop::dev::perf_probe;
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:ambient_creature"}; coop::ambient_creature_sync::Tick(); }  // the walking trees' size and landing
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:ambient_fixture"}; coop::ambient_fixture_sync::Tick(); }  // the holes' and branches' poll
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:sus_hole_intent"}; coop::sus_hole_intent::Tick(session); }  // CLIENT: its stamped sus holes go to the host; HOST: the queued ones are made
}

void OnDisconnect() {
    coop::event_cue_sync::OnDisconnect();  // drop the session the cue watch sends on
    coop::ambient_creature_sync::OnDisconnect();
    coop::ambient_fixture_sync::OnDisconnect();
    coop::sus_hole_intent::OnDisconnect();
    coop::ambient_births::OnDisconnect();
    coop::event_fire_sync::OnDisconnect();  // restore the client scheduler (allEvents.Num) + drop the queued fires
    coop::event_active_sync::OnDisconnect();  // drop the begun-events map and its world stamp
    coop::creature_event_relay::OnDisconnect();  // a client's applied creature events back out; both halves' state; the session
}

}  // namespace coop::subsystems::world_events
