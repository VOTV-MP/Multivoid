// coop/session/world_event_subsystems.cpp -- see coop/session/world_event_subsystems.h.

#include "coop/session/world_event_subsystems.h"

#include "coop/creatures/firetank_sync.h"
#include "coop/creatures/ambient_creature_sync.h"
#include "coop/creatures/wisp_zap_sync.h"  // the Thunder Wisp's zap for every player
#include "coop/creatures/rufus_hunt.h"  // whom the host's Rufus go for
#include "coop/creatures/furfur_copy.h"   // a guest's copies of the Furfurs
#include "coop/creatures/furfur_dream.h"  // a guest's nightmare after its Furfur
#include "coop/creatures/furfur_haunt.h"  // each Furfur haunts one player
#include "coop/creatures/furfur_toilet.h"  // the toilet's Furfur at 03:33
#include "coop/dev/perf_probe.h"
#include "coop/world/alien_dropper_sync.h"  // the horde's saucer is the host's
#include "coop/world/ambient_births.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/world/argy_spawner.h"  // the shrimp ritual's spawner, the host's
#include "coop/world/arir_rep_sync.h"  // the Arirals' reputation is the host's
#include "coop/world/arir_tower_ship_sync.h"  // the tower's Ariral ship is the host's
#include "coop/world/creature_event_relay.h"  // the host's creature events, carried to every client's count
#include "coop/world/event_active_sync.h"  // the native activeEvents registry probe
#include "coop/world/event_box_authority.h"  // a shared event box fires on the host alone
#include "coop/world/event_cue_sync.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/event_show_sync.h"  // what a story event plays on the host, on every guest
#include "coop/world/church_state_sync.h"  // the angry church's anger, harvests and scream
#include "coop/world/cave_rock_sync.h"  // the rock at the Antibreather's cave
#include "coop/world/halloween_sync.h"  // one count of Halloween pumpkins
#include "coop/world/easter_sync.h"  // one Easter event, the host's
#include "coop/world/easter_laser_show.h"  // the angry Easter bunny's lasers for every player
#include "coop/world/cookier_sync.h"  // the Cookier's walk on every machine
#include "coop/world/flyover_sync.h"  // the sixth week's flyovers on every machine
#include "coop/world/greenfire_sync.h"  // one green fire for every player
#include "coop/world/hexpillar_sync.h"  // the basalt pillars' growth
#include "coop/world/hole_sync.h"  // the Hole Repair's guards and Igetis
#include "coop/world/host_event_presence.h"  // a host-only event counts on every client
#include "coop/world/locker_contents_sync.h"  // the lockers' heads and corpses on every machine
#include "coop/world/madness_sync.h"  // the madness combat event for every player
#include "coop/world/obelisk_sync.h"  // the warning obelisk falls on every machine
#include "coop/world/rod_strike.h"  // a guest's lightning rod strikes the host's world
#include "coop/world/shrimp_eater.h"  // the Arirals eat a shrimp no player is near or watching
#include "coop/world/sirenpost_sync.h"  // the siren post in one place for every player
#include "coop/world/spawner_roll_intent.h"
#include "coop/world/wanderer_sync.h"  // the ghost log, booth, sheet ghost and William in one place
#include "coop/world/zero_gravity.h"  // the zero gravity event's props float on every machine
#include "coop/world/world_speed_sync.h"  // a time clock's world speed is the host's
#include "ue_wrap/core/walk_timer.h"  // per-sync [WALK-TIME] attribution (diagnostic)

namespace coop::subsystems::world_events {

void Install(coop::net::Session& session) {
    coop::ambient_births::Install();  // the ambient actors' births and deaths, named once for the two lanes below
    coop::ambient_creature_sync::Install(&session);  // the host's deer and walking trees
    coop::ambient_fixture_sync::Install(&session);  // the host's dirt holes and beehive branches
    coop::event_cue_sync::Install(&session);  // cosmetic emitter cues: the host's runEvent watch and its emitter-birth listener send them, the client replays
    coop::event_fire_sync::Install(&session);  // scheduled events: the host's runEvent/runSpecialEvent watches -> EventFire; client hold + policy replay
    coop::event_show_sync::Install(&session);  // an event's sounds and shakes, played on every guest
    coop::church_state_sync::Install(&session);  // the angry church as the host has it
    coop::cave_rock_sync::Install(&session);  // the Antibreather's cave as the host has it
    coop::halloween_sync::Install(&session);  // the Halloween pumpkins' count as the host has it
    coop::easter_sync::Install(&session);  // the Easter event's steps, the host's
    coop::easter_laser_show::Install(&session);  // the angry Easter bunny's lasers for every player
    coop::event_active_sync::Install(&session);  // the host's setEvent watch: begin/end edges; the join snapshot reads the game's registry
    coop::creature_event_relay::Install(&session);  // a creature's setEvent: the host's count per creature, applied to its mirror on a client
    coop::host_event_presence::Install(&session);  // a host-only event counts on every client
    coop::arir_rep_sync::Install(&session);  // the Arirals' reputation is the host's
    coop::arir_tower_ship_sync::Install(&session);  // the tower's Ariral ship is the host's
    coop::locker_contents_sync::Install(&session);  // what hides in the lockers is the host's
    coop::obelisk_sync::Install(&session);  // the warning obelisk falls on every machine
    coop::madness_sync::Install(&session);  // the madness combat event for every player
    coop::event_box_authority::Install(&session);  // a shared event box fires on the host alone
    coop::cookier_sync::Install(&session);  // the Cookier's walk on every machine
    coop::world_speed_sync::Install(&session);  // a time clock's world speed is the host's
    coop::flyover_sync::Install(&session);  // the sixth week's flyovers on every machine
    coop::hole_sync::Install(&session);  // the Hole Repair's guards hunt every player
    coop::firetank_sync::Install(&session);  // the Firetank's flame on every machine
    coop::sirenpost_sync::Install(&session);  // the siren post in one place for every player
    coop::wanderer_sync::Install(&session);  // the Anomalous wanderers in one place for every player
    coop::hexpillar_sync::Install(&session);  // the basalt pillars: their growth, and the standing ones
    coop::greenfire_sync::Install(&session);  // one green fire: its touches left and its ending
    coop::zero_gravity::Install(&session);  // the zero gravity event's props float on every machine
    coop::argy_spawner::Install(&session);  // HOST: the shrimp ritual's spawner reads the nearest player
    coop::shrimp_eater::Install(&session);  // the Arirals' shrimp eating
    coop::wisp_zap_sync::Install(&session);  // the Thunder Wisp's zap for every player
    coop::alien_dropper_sync::Install(&session);  // the horde's saucer: its steps told, its help each player's
    coop::rufus_hunt::Install(&session);  // a goose's Rufus go for whoever is nearest
    coop::furfur_haunt::Install(&session);  // each Furfur haunts one player and stands on every screen
    coop::furfur_toilet::Install(&session);  // a guest's toilet scare is asked of the host
}

void Tick(coop::net::Session& session) {
    namespace PP = coop::dev::perf_probe;
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:event_lanes"};
      coop::arir_rep_sync::Tick(); coop::host_event_presence::Tick(); coop::arir_tower_ship_sync::Tick(); coop::obelisk_sync::Tick();
      coop::flyover_sync::Tick(); coop::sirenpost_sync::Tick(); coop::wanderer_sync::Tick(); coop::zero_gravity::Tick();
      coop::hexpillar_sync::Tick(); coop::rod_strike::Tick(); coop::hole_sync::Tick(); coop::alien_dropper_sync::Tick(); coop::madness_sync::Tick(); coop::rufus_hunt::Tick(); coop::event_show_sync::Tick(); coop::cave_rock_sync::Tick(); }  // the events' lanes: the reputation's swings, the event count, the tower ship, the obelisk, the event box, the flyovers, the siren post, the wanderers, zero gravity, the basalt pillars, a guest's lightning rod, the Hole Repair, the horde's saucer, the madness, the Rufus, the Antibreather's cave
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:furfur"}; coop::furfur_haunt::Tick(); }  // a burning skull's place, showings that cannot go on, the watched views
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:ambient_creature"}; coop::ambient_creature_sync::Tick(); }  // the walking trees' size and landing
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:ambient_fixture"}; coop::ambient_fixture_sync::Tick(); }  // the holes' and branches' poll
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:wisp_zap_sync"};
      coop::wisp_zap_sync::Tick(); }  // the zap's two hooks, until both are on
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
    coop::arir_rep_sync::OnDisconnect();
    coop::arir_tower_ship_sync::OnDisconnect();
    coop::locker_contents_sync::OnDisconnect();
    coop::obelisk_sync::OnDisconnect();
    coop::madness_sync::OnDisconnect(edge);  // on LastPeerLeft the host keeps who got the guns
    coop::event_box_authority::OnDisconnect();
    coop::world_speed_sync::OnDisconnect();
    coop::flyover_sync::OnDisconnect();
    coop::firetank_sync::OnDisconnect();
    coop::sirenpost_sync::OnDisconnect();
    coop::hexpillar_sync::OnDisconnect();
    coop::greenfire_sync::OnDisconnect();
    coop::rod_strike::OnDisconnect();
    coop::rufus_hunt::OnDisconnect(edge);  // on LastPeerLeft one that held the leaver still ends
    coop::zero_gravity::OnDisconnect(edge);  // on LastPeerLeft the host's list of floating props stays
    coop::hole_sync::OnDisconnect();
    coop::wisp_zap_sync::OnDisconnect();
    coop::alien_dropper_sync::OnDisconnect(edge);  // on LastPeerLeft the host keeps its standing saucer's record
    coop::event_show_sync::OnDisconnect();
    coop::church_state_sync::OnDisconnect();
    coop::cave_rock_sync::OnDisconnect();
    coop::halloween_sync::OnDisconnect();
    coop::easter_sync::OnDisconnect();
    coop::easter_laser_show::OnDisconnect();
    coop::furfur_haunt::OnDisconnect(edge);  // on LastPeerLeft a showing still ends by its graph
    coop::furfur_copy::OnDisconnect();
    coop::furfur_dream::OnDisconnect();
    coop::furfur_toilet::OnDisconnect();
}

}  // namespace coop::subsystems::world_events
