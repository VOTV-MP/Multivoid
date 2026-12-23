// coop/dev/event_trigger.cpp -- see coop/dev/event_trigger.h.

#include "coop/dev/event_trigger.h"

#include "coop/dev/dev_gate.h"
#include "coop/cheats/world_cheats.h"
#include "l10n/mark.h"
#include "coop/world/event_fire_sync.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <string>

// The eventer resolution and the reflected runEvent/runSpecialEvent dispatch live in
// coop/world/event_fire_sync, which is the single owner: the menu's fire goes through that seam
// so the host's verb watches broadcast it to clients exactly once (a dev fire is entered with no
// Blueprint caller, which the watch reports as the 'dev-call' origin). Only the ambient/weather
// verb table stays here -- those are dev-only levers on daynightCycle/mainGamemode timers, never
// on the wire.

namespace coop::dev::event_trigger {
namespace {

namespace R = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;

}  // namespace

const char* CategoryName(Category c) {
    switch (c) {
        case Category::Story:    return L10N_MARK("Story");
        case Category::Ariral:   return L10N_MARK("Ariral");
        case Category::Creature: return L10N_MARK("Creature");
        case Category::Signal:   return L10N_MARK("Signal");
        case Category::Prop:     return L10N_MARK("Prop");
        case Category::Cosmetic: return L10N_MARK("Cosmetic");
        case Category::Sound:    return L10N_MARK("Sound");
        case Category::Scare:    return L10N_MARK("Scare");
        case Category::Teleport: return L10N_MARK("Teleport");
        case Category::Physics:  return L10N_MARK("Physics");
        case Category::Dream:    return L10N_MARK("Dream");
        case Category::World:    return L10N_MARK("World");
        case Category::Weather:  return L10N_MARK("Weather");
        default:                 return "Other";
    }
}

const std::vector<EventInfo>& Events() {
    using D = Dispatch;
    using C = Category;
    // The natively-triggerable events of BOTH dispatchers, ordered BY CATEGORY then day: 64 runEvent
    // rows, 30 addressable runSpecialEvent rows, one random ariral prank and 6 ambient/weather
    // verbs. Not listed: paperGray, whose trigger box is keyed as the roar's. dayZ is the
    // list_events DataTable's time.Z (-1 = trigger- or reputation-gated) and `time` is the native
    // trigger time of day -- the time.X:time.Y hour:minute anchor, "trigger" for a build-or-story
    // event, "rep-gated" for the prank pool.
    static const std::vector<EventInfo> kEvents = {
        // ---- Story (narrative / save progression) ----
        { "break_RomeoSierra", D::RunEvent, C::Story, 7,  "01:44", L10N_MARK("The Romeo and Sierra satellite dish servers break down."), Risk::Dangerous },
        { "arirShip",          D::RunEvent, C::Story, 12, "00:01", L10N_MARK("After you enter the radio tower, a ship shows on radar and sends a garbled email."), Risk::Caution },
        { "treehouse_0",       D::RunEvent, C::Story, 16, "trigger",L10N_MARK("The treehouse in the far forest jumps to building stage 1 of 6."), Risk::Dangerous },
        { "break_Victor",      D::RunEvent, C::Story, 16, "01:11", L10N_MARK("The Victor satellite dish server breaks down."), Risk::Dangerous },
        { "treehouse_1",       D::RunEvent, C::Story, 17, "trigger",L10N_MARK("The treehouse in the far forest jumps to building stage 2 of 6."), Risk::Dangerous },
        { "treehouse_2",       D::RunEvent, C::Story, 18, "trigger",L10N_MARK("The treehouse in the far forest jumps to building stage 3 of 6."), Risk::Dangerous },
        { "treehouse_3",       D::RunEvent, C::Story, 19, "trigger",L10N_MARK("The treehouse in the far forest jumps to building stage 4 of 6."), Risk::Dangerous },
        { "break_Victor2",     D::RunEvent, C::Story, 19, "01:02", L10N_MARK("Breaks the same Victor satellite dish server as break_Victor."), Risk::Dangerous },
        { "treehouse_4",       D::RunEvent, C::Story, 20, "trigger",L10N_MARK("The treehouse in the far forest jumps to building stage 5 of 6."), Risk::Dangerous },
        { "treehouse_5",       D::RunEvent, C::Story, 21, "trigger",L10N_MARK("The treehouse in the far forest jumps to building stage 6 of 6."), Risk::Dangerous },
        { "obelisk",           D::RunEvent, C::Story, 24, "15:40", L10N_MARK("Walk to a certain spot and an obelisk appears outside the base."), Risk::Dangerous },
        { "looker_0-1",        D::RunEvent, C::Story, 27, "20:00", L10N_MARK("The next signal you catch is a live view of the sky above the base."), Risk::Caution },
        { "looker_1-1",        D::RunEvent, C::Story, 27, "22:00", L10N_MARK("The next signal you catch is a live view of a window in your base."), Risk::Caution },
        { "looker_2-1",        D::RunEvent, C::Story, 28, "00:00", L10N_MARK("The next signal you catch is a live view of a vent in your base."), Risk::Caution },
        { "looker_3-1",        D::RunEvent, C::Story, 28, "02:00", L10N_MARK("A signal from a locker camera; looking into that locker saves and quits the game."), Risk::Dangerous },
        { "looker_4-1",        D::RunEvent, C::Story, 28, "04:00", L10N_MARK("The next signal is a view behind you; it downloads itself, then an email arrives."), Risk::Caution },
        { "piramid",           D::RunEvent, C::Story, 30, "18:00", L10N_MARK("Walk into the Signal Lab: killer wisps and a giant three-legged walker appear."), Risk::Dangerous },
        { "dreambase",         D::RunEvent, C::Story, 30, "18:00", L10N_MARK("Nothing right away; a special dream is queued for a later sleep."), Risk::Dangerous },
        { "borgRozital",       D::RunEvent, C::Story, 37, "11:00", L10N_MARK("A huge alien ship passes over and the whole world shakes."), Risk::Dangerous },
        { "rozitalHole",       D::RunEvent, C::Story, 38, "00:00", L10N_MARK("A hole opens in the base grate onto a strange room with a patrol inside."), Risk::Dangerous },
        { "call0",             D::RunEvent, C::Story, 47, "00:01", L10N_MARK("Walk to a certain spot: a huge distant call sounds and the screen shakes."), Risk::Dangerous },

        // ---- Ariral (faction NPCs / reputation interactions + pranks) ----
        { "arirBuster",   D::RunEvent,     C::Ariral, 14, "17:00",   L10N_MARK("A notebook and a small camp with crates and food appear far from the base."), Risk::Caution },
        { "soltoClean",   D::RunEvent,     C::Ariral, 34, "19:00",   L10N_MARK("A visitor washes the ATV, unjams doors and leaves a sponge behind."), Risk::Caution },
        { "arirFollower", D::RunEvent,     C::Ariral, -1, "trigger", L10N_MARK("An ariral appears far away, follows you, grabs things, eats food and may punch."), Risk::Caution },
        { "susArir",      D::RunEvent,     C::Ariral, -1, "trigger", L10N_MARK("With the Funny rule on, walk to a certain spot: a following ariral appears upstairs."), Risk::Caution },
        { "ariralPrank",  D::RandomPrank,  C::Ariral, -1, "rep-gated",L10N_MARK("One random gift or prank by the arirals, picked by your standing with them."), Risk::Caution },
        { "food",         D::SpecialEvent, C::Ariral, -1, "rep-gated",L10N_MARK("Food is thrown to you."), Risk::Safe },
        { "drive",        D::SpecialEvent, C::Ariral, -1, "rep-gated",L10N_MARK("A data drive is thrown to you."), Risk::Safe },
        { "atvFuel",      D::SpecialEvent, C::Ariral, -1, "rep-gated",L10N_MARK("An ariral comes and refuels your ATV."), Risk::Safe },
        { "atvFix",       D::SpecialEvent, C::Ariral, -1, "rep-gated",L10N_MARK("An ariral comes with a toolbox to work on your ATV."), Risk::Safe },
        { "poisonFood",   D::SpecialEvent, C::Ariral, -1, "rep-gated",L10N_MARK("Bad food is thrown to you; do not eat it."), Risk::Caution },
        { "expDrive",     D::SpecialEvent, C::Ariral, -1, "rep-gated",L10N_MARK("Data drives are thrown to you, and they explode."), Risk::Dangerous },

        // ---- Creature (hostile/ambient spawns + invasions) ----
        { "ventCrawler",  D::RunEvent,     C::Creature, 4,  "23:27",   L10N_MARK("Something crawls through the vents and bursts out; a keypad door may open."), Risk::Caution },
        { "ventKnocker",  D::RunEvent,     C::Creature, 11, "00:38",   L10N_MARK("Something knocks several times on a metal door, then stops."), Risk::Caution },
        { "wisps",        D::RunEvent,     C::Creature, 13, "19:17",   L10N_MARK("Walk to a certain spot and a swarm of glowing wisps appears far in the sky."), Risk::Caution },
        { "tentacleBalls",D::RunEvent,     C::Creature, 32, "18:00",   L10N_MARK("Hostile tentacle balls appear and a base transformer breaks."), Risk::Dangerous },
        { "morningGay",   D::RunEvent,     C::Creature, 36, "10:50",   L10N_MARK("A UFO flies across the sky."), Risk::Caution },
        { "fallbody_0",   D::RunEvent,     C::Creature, 39, "23:11",   L10N_MARK("A UFO drops a body; a nearby kerfur may lose a part while it is there."), Risk::Caution },
        { "fallbody_1",   D::RunEvent,     C::Creature, 40, "04:18",   L10N_MARK("A UFO drops a body at another spot; a kerfur may lose a part while it is there."), Risk::Caution },
        { "fallcar_0",    D::RunEvent,     C::Creature, 41, "22:28",   L10N_MARK("A UFO drops an explosive vehicle."), Risk::Caution },
        { "graysforest",  D::RunEvent,     C::Creature, 42, "17:01",   L10N_MARK("A transformer and your ATV fail, and a grey attacks you."), Risk::Dangerous },
        { "graystank",    D::RunEvent,     C::Creature, 43, "18:01",   L10N_MARK("A transformer breaks and a UFO drops a tank or a boar-like creature."), Risk::Dangerous },
        { "boarwar",      D::RunEvent,     C::Creature, 46, "03:00",   L10N_MARK("A fight breaks out around the treehouse: gunmen, boar creatures and tanks."), Risk::Dangerous },
        { "eggvasion",    D::RunEvent,     C::Creature, -1, "trigger", L10N_MARK("Many eggs rain down from high in the sky."), Risk::Dangerous },
        { "trashBase",    D::SpecialEvent, C::Creature, -1, "rep-gated",L10N_MARK("Clumps of garbage are dumped."), Risk::Caution },
        { "rockThrow",    D::SpecialEvent, C::Creature, -1, "rep-gated",L10N_MARK("Rocks are thrown at the base."), Risk::Caution },
        { "hillRoller",   D::SpecialEvent, C::Creature, -1, "rep-gated",L10N_MARK("Props and food roll down a hill."), Risk::Caution },
        { "alienJump",    D::SpecialEvent, C::Creature, -1, "rep-gated",L10N_MARK("An alien cry, then junk, food and nails are flung across part of the base."), Risk::Caution },

        // ---- Signal (SETI / forceObjects beats) ----
        { "peace",     D::RunEvent, C::Signal, 5,  "23:14", L10N_MARK("The next signal you catch is a picture of an alien ship."), Risk::Safe },
        { "arirSignal",D::RunEvent, C::Signal, 8,  "18:00", L10N_MARK("The next signal you catch is a picture of what looks like a wormhole."), Risk::Safe },
        { "arirSpk",   D::RunEvent, C::Signal, 10, "00:02", L10N_MARK("The next signal you catch shows two ariral ships and alien writing."), Risk::Safe },
        { "picSignal", D::RunEvent, C::Signal, 11, "23:10", L10N_MARK("The next signal you catch shows two ariral ships and a strange message."), Risk::Safe },
        { "arirSat_0", D::RunEvent, C::Signal, 25, "11:00", L10N_MARK("The next signal you catch shows an ariral satellite and code-like text."), Risk::Safe },
        { "arirSat_1", D::RunEvent, C::Signal, 25, "12:00", L10N_MARK("The next signal you catch shows the ariral satellite again, with new text."), Risk::Safe },
        { "arirSat_2", D::RunEvent, C::Signal, 25, "13:00", L10N_MARK("The next signal you catch shows a third ariral satellite message."), Risk::Safe },
        { "piramid_sig",D::RunEvent,C::Signal, 29, "18:00", L10N_MARK("The next signal you catch is a picture of a pyramid head."), Risk::Safe },

        // ---- Prop (world prop spawn/remove) ----
        { "picnic",       D::RunEvent,     C::Prop, 7,  "00:44",   L10N_MARK("A picnic with empty shrimp packs and a heater appears far from the base."), Risk::Safe },
        { "destroyPicnic",D::RunEvent,     C::Prop, 9,  "00:00",   L10N_MARK("The picnic is removed, along with every item lying within 30 m of it."), Risk::Dangerous },
        { "enasus",       D::RunEvent,     C::Prop, 14, "08:49",   L10N_MARK("A drone delivers a sushi order with a note."), Risk::Safe },
        { "enacros",      D::RunEvent,     C::Prop, 19, "08:49",   L10N_MARK("A drone delivers five croissants with a note."), Risk::Safe },
        { "salt",         D::RunEvent,     C::Prop, 24, "18:00",   L10N_MARK("A salt pile appears far away with a small item dropped beside it."), Risk::Safe },
        { "cookier",      D::RunEvent,     C::Prop, 24, "05:30",   L10N_MARK("Walk to a certain spot: an ariral visits with cookies; some can be poisoned."), Risk::Caution },
        { "arirEgg",      D::RunEvent,     C::Prop, -1, "trigger",  L10N_MARK("Walk to a certain spot: knocks on a metal door, then an alien egg appears."), Risk::Safe },
        { "cookiebox",    D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("A box of cookies appears in the base."), Risk::Safe },
        { "trashPiles",   D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Walk to a certain spot and piles of garbage appear."), Risk::Safe },
        // arirGraff: the switch has ONLY the 7 per-variant cases (arirGraff_0..6) -- a bare
        // "arirGraff" falls through the SwitchName to RETURN, a silent no-op. Listing the variants is
        // what makes the whole family reachable from the menu.
        { "arirGraff_0",  D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Graffiti of a sneaky ariral is painted on a wall."), Risk::Safe },
        { "arirGraff_1",  D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Graffiti of a big-eyed face is painted on a wall."), Risk::Safe },
        { "arirGraff_2",  D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Graffiti of a burger is painted on a wall."), Risk::Safe },
        { "arirGraff_3",  D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Graffiti of an ariral holding a shrimp is painted on a wall."), Risk::Safe },
        { "arirGraff_4",  D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Graffiti of a shrimp at a window is painted on a wall."), Risk::Safe },
        { "arirGraff_5",  D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Graffiti of rain is painted on a wall."), Risk::Safe },
        { "arirGraff_6",  D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Graffiti of a mushroom is painted on a wall."), Risk::Safe },
        { "vaccine",      D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("A crate with a vaccine and a note urging you to use it appears in the base."), Risk::Caution },
        { "oil",          D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Oil stains appear around the base."), Risk::Caution },
        { "begos",        D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Bursts of spiked balls go off at four places around the base."), Risk::Dangerous },
        { "gascans",      D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("Walk to a certain spot and two strange gas cans appear in the base."), Risk::Dangerous },
        { "bombBox",      D::SpecialEvent, C::Prop, -1, "rep-gated",L10N_MARK("A box appears in the base; it explodes when you use it."), Risk::Dangerous },

        // ---- Cosmetic (sky / particle visuals) ----
        { "starRain", D::RunEvent, C::Cosmetic, 1, "00:17", L10N_MARK("A shower of shooting stars crosses the sky."), Risk::Safe },
        { "solar",    D::RunEvent, C::Cosmetic, 3, "00:10", L10N_MARK("A solar blast cuts the base power: switches, lights and sockets go off."), Risk::Caution },

        // ---- Sound (audio cue) ----
        { "alienSounds", D::SpecialEvent, C::Sound, -1, "rep-gated", L10N_MARK("Strange alien cries are heard from three directions far away."), Risk::Safe },

        // ---- Scare (per-player jumpscare / hallucination) ----
        { "toeStab",    D::RunEvent, C::Scare, 23, "02:03",   L10N_MARK("With the Funny rule on, at a certain spot: a scream, a thud, then a gun and shrimp pack."), Risk::Caution },
        { "falseEnter", D::RunEvent, C::Scare, -1, "trigger", L10N_MARK("Walk to a certain spot and a door keypad types by itself, then refuses the code."), Risk::Caution },
        { "mann",       D::RunEvent, C::Scare, -1, "trigger", L10N_MARK("Walk to a certain spot and mannequins and cups appear in the base."), Risk::Caution },
        { "vent",       D::RunEvent, C::Scare, -1, "trigger", L10N_MARK("Walk to a spot upstairs: a vent cover bursts off and crashes down."), Risk::Caution },
        { "fakeGrays",  D::RunEvent, C::Scare, -1, "trigger", L10N_MARK("The Tango dish server breaks; grey cut-outs wait for you at that dish."), Risk::Dangerous },

        // ---- Teleport (relocates the triggering player) ----
        { "earthTp", D::RunEvent, C::Teleport, 26, "11:27", L10N_MARK("The sky goes pitch black, then comes back with a black hole in it."), Risk::Dangerous },

        // ---- Physics ----
        { "agrav", D::RunEvent, C::Physics, 16, "01:00", L10N_MARK("A generator breaks and loose things in the base float, then fall."), Risk::Dangerous },

        // ---- Dream (sleep subsystem) ----
        { "bedEvent",       D::RunEvent,     C::Dream, -1, "trigger", L10N_MARK("Next time you wake, you and your bed are somewhere far away."), Risk::Caution },
        { "treehouseSleep", D::SpecialEvent, C::Dream, -1, "rep-gated",L10N_MARK("Next time you wake, you are on a pillow in the treehouse."), Risk::Caution },

        // ---- World (non-prop device / world state) ----
        { "vehtp",      D::RunEvent,     C::World, -1, "trigger",  L10N_MARK("Your ATV flashes back to the base and its fuel is reset."), Risk::Caution },
        { "crys",       D::RunEvent,     C::World, -1, "trigger",  L10N_MARK("The base power cuts out, then fluorescent tubes fall from above."), Risk::Caution },
        { "console",    D::SpecialEvent, C::World, -1, "rep-gated",L10N_MARK("Scripted hacker text appears on the computer console."), Risk::Caution },
        { "lightswitch",D::SpecialEvent, C::World, -1, "rep-gated",L10N_MARK("Walk by: a door opens, and a few seconds later the lights are switched."), Risk::Caution },
        { "keypadGuess",D::SpecialEvent, C::World, -1, "rep-gated",L10N_MARK("Walk by: someone enters the keypad code and a locked door opens."), Risk::Caution },
        { "atvExplode", D::SpecialEvent, C::World, -1, "rep-gated",L10N_MARK("Your ATV is booby-trapped and blows up when you drive it."), Risk::Dangerous },

        // ---- Weather (the AMBIENT layer -- daynightCycle/mainGamemode timer verbs, not the eventer;
        //      each button calls the SAME UFunction the game's own timer/RNG calls, on the live instance) ----
        { "spawnFog",       D::Ambient, C::Weather, -1, "ambient", L10N_MARK("Fog rolls in for a while."), Risk::Safe },
        { "rain ON",        D::Ambient, C::Weather, -1, "ambient", L10N_MARK("It starts raining."), Risk::Safe },
        { "rain OFF",       D::Ambient, C::Weather, -1, "ambient", L10N_MARK("The rain stops."), Risk::Safe },
        { "spawnRedSky",    D::Ambient, C::Weather, -1, "ambient", L10N_MARK("Switches the red sky on; run it again to switch it off."), Risk::Caution },
        { "spawnBlackFog",  D::Ambient, C::Weather, -1, "ambient", L10N_MARK("A black fog with whispers falls, and eyes may watch you from it."), Risk::Caution },
        { "badSun",         D::Ambient, C::Weather, -1, "ambient", L10N_MARK("A deadly sun appears; stay under cover or it wounds you."), Risk::Caution },
    };
    return kEvents;
}

bool Trigger(const EventInfo& ev) {
    if (!::coop::cheats::world_cheats::On()) {
        ::coop::cheats::world_cheats::Refuse("the event");
        return false;
    }
    if (!::coop::dev_gate::Allowed()) {
        UE_LOGW("event_trigger: REFUSED -- dev features are disabled while connected as a client");
        return false;
    }
    // Copy the POD fields -- the GT task may outlive this render-thread frame.
    const std::string name = ev.name;
    const Dispatch dispatch = ev.dispatch;
    if (dispatch != Dispatch::Ambient) {
        // The three eventer paths route through the SHARED fire seam: the native dispatch, which the
        // host's verb watches broadcast, so connected clients replay it per policy.
        namespace efs = coop::event_fire_sync;
        const std::wstring wname(name.begin(), name.end());
        const bool random = (dispatch == Dispatch::RandomPrank);
        const bool special = (dispatch == Dispatch::SpecialEvent);
        // false only on the client-role refusal (HostFire logs it); resolution + the world-up
        // check happen inside the posted game-thread task and warn loudly on their own.
        return efs::HostFire(
            special ? efs::FireKind::SpecialEvent : efs::FireKind::RunEvent,
            random ? L"arirInteraction_0" : wname,
            random ? L"ariralPrank" : L"None");
    }
    // Ambient/weather layer: these verbs are NOT eventer cases -- the game fires them from
    // daynightCycle/mainGamemode timers + RNG rolls. "Maximally native" here = call the SAME
    // UFunction the timer's success-arm calls, on the live instance (the exact pattern the
    // autonomous fogprobe proved; autotest_fog_probe.cpp). The host fires it; a player's request for it is judged by coop/cheats first.
    GT::Post([name] {
        struct AmbientVerb { const wchar_t* cls; const wchar_t* fn; int boolArg; const wchar_t* boolName; };
        static const struct { const char* key; AmbientVerb v; } kAmbient[] = {
            { "spawnFog",          { L"daynightCycle_C", L"spawnFog",          -1, nullptr } },
            { "rain ON",           { L"daynightCycle_C", L"causeRain",          1, L"isRaining" } },
            { "rain OFF",          { L"daynightCycle_C", L"causeRain",          0, L"isRaining" } },
            { "spawnRedSky",       { L"mainGamemode_C",  L"spawnRedSky",       -1, nullptr } },
            { "spawnBlackFog",     { L"mainGamemode_C",  L"spawnBlackFog",     -1, nullptr } },
            { "badSun",            { L"mainGamemode_C",  L"Spawn Bad Sun",     -1, nullptr } },
        };
        const AmbientVerb* verb = nullptr;
        for (const auto& a : kAmbient) if (name == a.key) { verb = &a.v; break; }
        if (!verb) { UE_LOGW("event_trigger: unknown ambient verb '%s'", name.c_str()); return; }
        void* inst = nullptr;
        for (void* obj : R::FindObjectsByClass(verb->cls)) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) {
                inst = obj;
                break;
            }
        }
        if (!inst) { UE_LOGW("event_trigger: no live %ls instance (world not up?)", verb->cls); return; }
        void* fn = R::FindFunction(R::ClassOf(inst), verb->fn);
        if (!fn) { UE_LOGW("event_trigger: %ls::%ls unresolved", verb->cls, verb->fn); return; }
        ue_wrap::ParamFrame f(fn);
        if (!f.valid()) return;
        if (verb->boolArg >= 0) f.Set<bool>(verb->boolName, verb->boolArg != 0);
        if (ue_wrap::Call(inst, f))
            UE_LOGI("event_trigger: ambient %ls::%ls dispatched ('%s')", verb->cls, verb->fn, name.c_str());
        else
            UE_LOGW("event_trigger: ambient %ls::%ls dispatch FAILED", verb->cls, verb->fn);
    });
    return true;
}

}  // namespace coop::dev::event_trigger
