// coop/world/event_fire_policy.cpp -- see coop/world/event_fire_sync.h. The replay policy alone
// lives here so the dupe matrix can grow a row at a time free of the sync logic's size budget.

#include "event_fire_policy.h"

#include <string>

namespace coop::event_fire_sync {

// The replay policy, the dupe matrix: every row's concrete output and which lane already
// carries it. The default is no replay. Replay only rows whose effect is a deterministic
// level, save or cosmetic flip that no existing lane delivers; replaying a lane-covered row
// would double-deliver. Keyed by name only: the few names living in both dispatchers have
// the same verdict either way, and the replay call still uses the received dispatch kind.
const char* const kReplayRows[] = {
    // Story and save flips (level-placed triggers; no lane):
    "treehouse_0", "treehouse_1", "treehouse_2", "treehouse_3", "treehouse_4", "treehouse_5",
    "break_RomeoSierra", "break_Victor", "break_Victor2",
    // Force-object appends (a save array the client's own dish scan reads; no lane):
    "looker_0-1", "looker_1-1", "looker_2-1", "looker_3-1", "looker_4-1",
    "arirSignal", "arirSpk", "picSignal", "peace",
    "arirSat_0", "arirSat_1", "arirSat_2", "piramid_sig",
    // Cosmetic or sound with no lane (the solar row's lights-dark converges with the light lane,
    // the same resulting state, echo-suppressed by its last-known prime):
    "solar", "call0",
    // Trigger-box scare arms, per-viewer scares by design; arming both sides is the correct coop
    // semantics (each player gets the scare on their own overlap). toeStab's box drops a shared gun,
    // so a client's own copy of it is refused (coop/world/event_box_authority) and the host's runs:
    "toeStab", "falseEnter", "mann", "vent", "crys", "fakeGrays", "susArir",
    // Three noisers walk 25 to 35 m around player 0, sound every 5 to 10 s and go when that player sees one: each player
    // gets their own, as with the scares. No lane carries the host's, which walk around the host:
    "alienSounds",
    // Graffiti decal specials (a grime decal spawn; no lane):
    "arirGraff_0", "arirGraff_1", "arirGraff_2", "arirGraff_3",
    "arirGraff_4", "arirGraff_5", "arirGraff_6",
};

struct NoReplayRow { const char* name; const char* lane; };
const NoReplayRow kNoReplayRows[] = {
    // Outputs already ride a lane (a replay is a double delivery):
    { "starRain", "event_cue lane (cue 0)" },
    { "arirFollower", "npc lane" },
    // The swarm's wisps ride the npc lane (the birth catch in npc_world_enum); a replay
    // would arm the client's own swarm trigger and double-spawn client-local creatures on top of
    // the mirrors:
    { "wisps", "npc lane (EX-catch; event-swarm wisp_C mirrored)" },
    // The pyramid's path is host-random (wander and chase timers), so a replay armed the client's
    // own trigger box and a client walk-in spawned a divergent client-local pyramid with
    // unmirrored wisps. The arrival comes by mirror: the world-actor pose stream, npc-lane wisps
    // and the pyramid sync's brain suppression and gather relay.
    { "piramid", "piramid mirror lane (WA pose + piramid_sync brain/gather)" },
    // The ship: the row arms a box whose walk-in raises the level's own arirShipAppear_C. The host's box raises the
    // host's ship, and each guest's rises by the host's cue; a guest's own box is refused (event_box_authority):
    { "arirShip", "the level's ship rides EventCue 197 (event_show_sync)" },
    // The obelisk's graph is not a bare flag flip: obelisk_C spawns prop_C/prop_obelisk_C actors
    // and punches getMainPlayer, so a replay would double-spawn the props client-local. Its fall
    // and landing reach a client through coop/world/obelisk_sync, which makes the client's copy:
    { "obelisk", "obelisk_C's fall rides obelisk_sync (EventCue 107/108); its props the prop lane" },
    // earthTp fires newsky_C.tp, which a client refuses: its sky and black hole flip ride SkyState, its emails the
    // host's append feed and its two 2D sounds EventCue ids 100 and 101 (coop/world/world_sound_sync):
    { "earthTp", "newsky_C.tp: the flip rides SkyState, the emails the append feed, the sounds EventCue 100 and 101" },
    { "vehtp", "atv lane" },
    // bedEvent runs trigger_bedEvent -> bedEvent_C, which moves the bed and teleports getMainPlayer on wake; the host's
    // actor is the one event, which sleep_events runs for whoever wakes first:
    { "bedEvent", "sleep_events carries bedEvent_C: the host's actor, run for the first waker" },
    { "picnic", "prop lane" }, { "destroyPicnic", "prop lane" },
    { "enasus", "prop lane" }, { "enacros", "prop lane" },
    { "cookier", "the Cookier's walk rides the world-actor lane (cookier_sync); its cookies the prop lane" },
    { "paperGray", "prop lane (armed prop)" },
    { "arirEgg", "prop lane (armed prop)" },
    { "console", "device lanes" }, { "lightswitch", "device lanes" },
    { "keypadGuess", "device lanes" },
    // atvExplode sets car.trap on the host's own ATV; the ATV lane carries that flag to every copy in the stamp's
    // bit 4, so the event itself stays host-only (a client's car need not be the host's). `zapped` has no lane:
    { "atvExplode", "car.trap rides the ATV lane's stamp (zapped has no lane)" },
    // Run by the host alone; the props it floats reach the clients as driven props:
    { "agrav", "carried by its own lane (zero_gravity)" },
    // Host-local by design:
    { "treehouseSleep", "sleep_events: the host's actor, run for the first waker" },
    // Creature and save-actor spawns, host-only until mirrored. The crawler, the egger's eggs, the
    // grays and the tentacle balls are mirrored; the eventer's other outputs are not (its catch
    // enrols only what a client's copy is kept inert for, npc_world_enum), so they stay host-only:
    { "ventCrawler", "npc lane (allowlisted; eventer EX-catch)" },
    { "ventKnocker", "host-only actor; its count rides host_event_presence (EventCue 104), its knocks the sound relay" },
    { "tentacleBalls", "npc lane (follower EX-catch)" },
    { "morningGay", "world-actor lane (eventer EX-catch); its show and look ride flyover_sync (EventCue 113)" },
    { "borgRozital", "world-actor lane (eventer EX-catch); its alpha rides flyover_sync (EventCue 115)" },
    { "graysforest", "npc lane (controller EX-catch)" },
    { "graystank", "world-actor lane (combat on: the saucer, its box and the Firetank, firetank_sync; off: the saucer "
                   "and its boar, a prop); the deploy rides flyover_sync (EventCue 114)" },
    { "arirBuster", "the radar blips ride the world-actor lane, the crates and notepad the prop lane" },
    { "eggvasion", "npc and world-actor lanes (eventer and egger EX-catch)" },
    { "boarwar", "creature spawn (no lane yet)" },
    { "soltoClean", "soltomiaCleaning_C's show, throw and end ride soltomia_sync (EventCue 110-112 and 131) on a copy; "
                    "a joiner is answered by its SendJoin" },
    { "salt", "the salt pile rides the world-actor lane (event_show_sync), its heart the prop lane" },
    { "rozitalHole", "the host's controller; its parts and guards are mirrored, the rest rides hole_sync and the prop lane" },
    { "dreambase", "sleep_events: the host's dreamer is told to every client, a nightmare claims it" },
    { "fallbody_0", "world-actor lane, its falling body too; its deploy rides flyover_sync (EventCue 114)" },
    { "fallbody_1", "world-actor lane, its falling body too; its deploy rides flyover_sync (EventCue 114)" },
    { "fallcar_0", "world-actor lane (eventer EX-catch); its deploy rides flyover_sync (EventCue 114)" },
    // The prank layer (host-local RNG; thrown-prop outputs ride the prop lane):
    { "food", "prank special (prop lane)" }, { "drive", "prank special (prop lane)" },
    { "atvFuel", "prank special (prop lane)" }, { "atvFix", "prank special (prop lane)" },
    { "poisonFood", "prank special (prop lane)" }, { "expDrive", "prank special (prop lane)" },
    { "cookiebox", "prank special (prop lane)" }, { "trashPiles", "prank special (prop lane)" },
    { "vaccine", "prank special (prop lane)" }, { "oil", "prank special (spill lane: its stains)" },
    { "begos", "prank special (prop lane)" }, { "gascans", "prank special (prop lane)" },
    { "bombBox", "prank special (prop lane)" },
    { "rockThrow", "its one output is a prop: the prop lane" },
    { "hillRoller", "its props ride the prop lane, its rumble EventCue 193 (event_show_sync)" },
    { "alienJump", "the cutout rides the world-actor lane, its cry and throw EventCue 194 and 195 (event_show_sync)" },
    { "trashBase", "garbage_sync refuses a guest's own; its props ride the prop lane" },
};

// The interaction rows: the row's entire effect is the prank special, host-local RNG.
static bool IsPrankRow(const std::string& n) {
    return n.rfind("arirInteraction_", 0) == 0;
}

bool IsSpecialRow(const std::string& name) { return name == "alienSounds"; }

int ReplayVerdict(const std::string& name, const char** laneOut) {
    for (const char* r : kReplayRows)
        if (name == r) return 1;
    for (const auto& nr : kNoReplayRows)
        if (name == nr.name) { *laneOut = nr.lane; return 0; }
    if (IsPrankRow(name)) { *laneOut = "prank special (host-local RNG)"; return 0; }
    return -1;
}

}  // namespace coop::event_fire_sync
