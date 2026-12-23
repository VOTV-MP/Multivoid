// coop/dev/event_trigger.h -- trigger any game event from the Tools window's Events tab, and for a player's request the
// host runs. The event list, in strict categories, each row carrying its native trigger time of day.
//
// The event system funnels through TWO FName dispatchers on the single placed trigger_eventer_C.
// runEvent(event, special) carries the bulk; runSpecialEvent(name)->bool is a FLAT per-name switch
// with no reputation or random gating, so an ariral prank the switch names is INDIVIDUALLY
// addressable -- one it does not, such as a bare `arirGraff` against its seven per-variant cases,
// falls through to a silent return. The game's own normal prank path is runEvent(_, "ariralPrank")
// -> summonArirPrank, which randomizes over a reputation-tier pool and discards the incoming name;
// the table keeps one random-prank row for that. Ambient weather is a third route, fired by
// daynightCycle and mainGamemode timers rather than by either dispatcher, so the menu calls the
// same UFunction on the live instance. The dispatch is the HOST'S alone: a client never dispatches (dev_gate
// refuses), it asks the host (coop/cheats), which judges the request and runs this; the spawned actors and NPCs mirror through the existing coop
// pipelines, which is what these triggers exist to test.

#pragma once

#include <cstdint>
#include <vector>

namespace coop::dev::event_trigger {

enum class Risk : uint8_t {
    Safe = 0,       // cosmetic/prop/self-terminating -- the only risk a player may fire on the host
                    // (coop/cheats/cheat_run OpenToPlayers: Safe and not a Story category)
    Caution = 1,    // spawns hostiles / touches a synced subsystem -- the host's alone
    Dangerous = 2,  // story/save progression, player relocation, broken equipment, destroyed items or a
                    // quit of the game -- the host's alone, and its button asks first
};

// STRICT, CLOSED category set. Every event maps to exactly one; the menu groups by this.
enum class Category : uint8_t {
    Story,     // narrative/save progression (treehouse, server breaks, obelisk/pyramid, looker arc, ending)
    Ariral,    // ariral-faction NPCs / reputation interactions + the addressable pranks
    Creature,  // spawns a hostile/ambient creature or invasion swarm
    Signal,    // a SETI / forceObjects "signal" beat
    Prop,      // spawns/removes world prop(s); no creature or story progression
    Cosmetic,  // pure sky/particle/visual
    Sound,     // primary effect is an audio cue
    Scare,     // per-player jumpscare / hallucination by design
    Teleport,  // relocates the triggering player
    Physics,   // loose-physics manipulation
    Dream,     // enters the sleep/dream subsystem
    World,     // mutates non-prop world/device state (ATV, keypad/console/lights devices)
    Weather,   // the AMBIENT layer: fog/rain/sky verbs fired by daynightCycle/mainGamemode timers+RNG,
               // NOT by the eventer dispatchers -- the dev trigger calls the SAME UFunction the
               // game's own timer calls, on the live instance.
    COUNT
};

// Display name for a category (the menu's section header): the English msgid, which the Events tab looks up.
const char* CategoryName(Category c);

// How the menu dispatches the event.
enum class Dispatch : uint8_t {
    RunEvent,      // runEvent(name, "None") -- the normal 65-case path
    RandomPrank,   // runEvent("arirInteraction_0", "ariralPrank") -- a RANDOM rep-tiered ariral prank
    SpecialEvent,  // runSpecialEvent(name) -- ONE specific, addressable ariral prank
    Ambient,       // an ambient/weather verb on daynightCycle_C / mainGamemode_C (ev.name keys the
                   // verb table in the .cpp) -- the exact UFunction the game's own timer/RNG calls.
                   // NOT exposed (documented, deliberate): superFogEvent (a literal 5%% roll inside --
                   // a deterministic lever needs the superFog_C spawn transform, follow-up),
                   // spawnErrorObject (needs a spawn transform); the sky's setEye and
                   // the jellyfish path's spawn are driven by the world roll drill
                   // (coop/dev/world_roll_drill) instead. fleshRain is not in this table either: the
                   // dev knob flesh_rain_now (coop/dev/clump_probe_rain) spawns the event as the game does.
                   // mainGamemode.flowerSpawner spawns nothing and can quit the game, and
                   // trySpawnInsomniac only returns a spawn point: neither is an event.
};

struct EventInfo {
    const char* name;       // the FName dispatched (ASCII). For RandomPrank this is the display label only.
    Dispatch    dispatch;   // which engine path fires it
    Category    cat;        // strict category (the menu groups by this)
    int         dayZ;       // unlock day as the save counts it (time.Z, from 0; the game shows a day as this + 1); -1 = story/trigger-only or rep-gated
    const char* time;       // native trigger time-of-day: "HH:MM" anchor / "trigger" (build/story) / "rep-gated" (prank pool)
    const char* what;       // what a player sees when it runs: one sentence, at most 90 characters
    Risk        risk;
};

// The full table, static because the dispatcher SwitchNames are fixed per game build, ordered BY
// CATEGORY then day so the menu's grouped layout reads cleanly.
//
// NATIVE TRIGGER TIME: the daynightCycle named clock decomposes as X=Hour, Y=Minute, Z=Day, and a
// row's time.X:time.Y is the event's authored daily anchor. The nightly roller comparing the clock
// to it is native and undumped, so read HH:MM as the scheduled anchor, not a frame-exact fire
// moment. Story builds are trigger-driven and carry no clock anchor; pranks are reputation-gated
// and carry no clock schedule.
const std::vector<EventInfo>& Events();

// Reflected dispatch on the host (runEvent / runSpecialEvent per ev.dispatch).
// Refuses on a connected client (dev_gate: a player's request is run by the host, coop/cheats/cheat_run) and while the eventer/verb is
// unresolved. Safe to call from the menu render path (posts to the game thread).
bool Trigger(const EventInfo& ev);

}  // namespace coop::dev::event_trigger
