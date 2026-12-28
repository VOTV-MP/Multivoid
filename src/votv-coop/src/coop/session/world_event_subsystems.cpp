// coop/session/world_event_subsystems.cpp -- see coop/session/world_event_subsystems.h.

#include "coop/session/world_event_subsystems.h"

#include "coop/creatures/ambient_creature_sync.h"
#include "coop/creatures/furfur_haunt.h"  // each Furfur haunts one player
#include "coop/creatures/furfur_sight.h"  // a client's sighting of the Furfur is the host's
#include "coop/dev/perf_probe.h"
#include "coop/world/ambient_births.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/world/arir_tower_ship_sync.h"  // the tower's Ariral ship is the host's
#include "coop/world/creature_event_relay.h"  // the host's creature events, carried to every client's count
#include "coop/world/event_active_sync.h"  // the native activeEvents registry probe
#include "coop/world/event_box_authority.h"  // a shared event box fires on the host alone
#include "coop/world/event_cue_sync.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/cookier_sync.h"  // the Cookier's walk on every machine
#include "coop/world/flyover_sync.h"  // the sixth week's flyovers on every machine
#include "coop/world/host_event_presence.h"  // a host-only event counts on every client
#include "coop/world/obelisk_sync.h"  // the warning obelisk falls on every machine
#include "coop/world/sirenpost_sync.h"  // the siren post in one place for every player
#include "coop/world/spawner_roll_intent.h"
#include "coop/world/wanderer_sync.h"  // the ghost log, booth, sheet ghost and William in one place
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
    coop::host_event_presence::Install(&session);  // a host-only event counts on every client
    coop::arir_tower_ship_sync::Install(&session);  // the tower's Ariral ship is the host's
    coop::obelisk_sync::Install(&session);  // the warning obelisk falls on every machine
    coop::event_box_authority::Install(&session);  // a shared event box fires on the host alone
    coop::cookier_sync::Install(&session);  // the Cookier's walk on every machine
    coop::flyover_sync::Install(&session);  // the sixth week's flyovers on every machine
    coop::sirenpost_sync::Install(&session);  // the siren post in one place for every player
    coop::wanderer_sync::Install(&session);  // the Anomalous wanderers in one place for every player
    coop::furfur_haunt::Install(&session);  // each Furfur haunts one player, and only it sees it
    coop::furfur_sight::Install(&session);  // a client's sighting of the Furfur is asked of the host
}

void Tick(coop::net::Session& session) {
    namespace PP = coop::dev::perf_probe;
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:event_lanes"};
      coop::host_event_presence::Tick(); coop::arir_tower_ship_sync::Tick(); coop::obelisk_sync::Tick();
      coop::flyover_sync::Tick(); coop::sirenpost_sync::Tick(); coop::wanderer_sync::Tick(); }  // the events' lanes: the event count, the tower ship, the obelisk, the event box, the flyovers, the siren post, the wanderers
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:furfur"}; coop::furfur_haunt::Tick(); coop::furfur_sight::Tick(); }  // a burning skull's place, held showings; the sightings' queues
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:ambient_creature"}; coop::ambient_creature_sync::Tick(); }  // the walking trees' size and landing
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:ambient_fixture"}; coop::ambient_fixture_sync::Tick(); }  // the holes' and branches' poll
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:spawner_roll_intent"};
      coop::spawner_roll_intent::Tick(session); }  // CLIENT: refused rolls go to the host; HOST: the queued are made
}

void OnDisconnect(DisconnectEdge edge) {
    coop::event_cue_sync::OnDisconnect();  // drop the session the cue watch sends on
    coop::ambient_creature_sync::OnDisconnect();
    coop::ambient_fixture_sync::OnDisconnect(edge);  // on LastPeerLeft the host keeps its fixtures and their numbers
    coop::spawner_roll_intent::OnDisconnect();
    coop::ambient_births::OnDisconnect(edge);  // on LastPeerLeft the queues stay and the standing are announced again
    coop::event_fire_sync::OnDisconnect(edge);  // restore the client scheduler (allEvents.Num) + drop the queued fires; a host keeps its session
    coop::event_active_sync::OnDisconnect(edge);  // drop the begun-events map and its world stamp; on LastPeerLeft the host keeps both
    coop::creature_event_relay::OnDisconnect();  // a client's applied creature events back out; both halves' state; the session
    coop::wanderer_sync::OnDisconnect();
    coop::host_event_presence::OnDisconnect();
    coop::arir_tower_ship_sync::OnDisconnect();
    coop::obelisk_sync::OnDisconnect();
    coop::event_box_authority::OnDisconnect();
    coop::flyover_sync::OnDisconnect();
    coop::sirenpost_sync::OnDisconnect();
    coop::furfur_sight::OnDisconnect();
    coop::furfur_haunt::OnDisconnect();  // the host's screen shows each Furfur again
}

}  // namespace coop::subsystems::world_events
