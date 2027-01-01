// coop/player/level_visit.h -- a trip to the backrooms (or the two maps a clip can pick instead) is the clipping
// player's alone, and comes back to the world as a death does.

// A player's tick traces from last frame's camera to this one, and a hit on static geometry saves the game and
// travels to sl_backroomsObsolete, or by a roll to untitled_untitled or untitled_219 (mainPlayer_C's ReceiveTick,
// through lib_C::loadLevel). A session holds one world, and the travel took the clipping peer out of it, or every
// peer with the host. While a session runs that travel is refused at the script-body gate and the map is loaded into
// the running world instead, far below it (ue_wrap/world/level_instance), on the clipping player's machine alone; the
// player is moved into it and every other player stays in the world. A trip is this machine's own player's alone: a
// copy cannot author one (the clip trips only for the player the local view follows, and a copy's actor tick is off),
// but the visited map's placed player can, so a clip check or a loadLevel from any other mainPlayer_C is refused. A
// second loadLevel while a visit is under way, or after the host closed the backrooms, is refused, not a trip.

#pragma once

#include "coop/session/subsystems.h"  // DisconnectEdge

#include <cstdint>
#include <string>

// Each map ends the game itself: the backrooms after 600 s (lib_C::End, which quits), the others by lib_C::End and
// direct calls of QuitGame on their own timers and triggers. A call of either from the visited level is refused and
// answered as a death: coop/player/death_revive revives the player in the world, carrying what it carried. The refusal
// holds from the trip's start, while the map still loads too (its level is then any but the world's own); a map that ends
// before it has loaded ends a visit the player never began, and nothing is revived. A visitor
// who comes back any other way (a death the usual revive answers) ends the visit too. At the end the level is
// unloaded and what its script changed for the whole process is put back: the game instance's slot name and game
// mode, the event it raised, the reverb, and the two strings the clip writes (a map checks them). A map's own props
// stay out of the prop lanes, its copy of the world's ATV is removed and its day-night cycle stops ticking. On every
// peer a player's copy is hidden by its pose: every pose a peer sends carries its position, so a pose below
// kVisitFloorZ is a player in a visited map. Divergence from MTA, which keeps a player's interior and dimension as
// a reliable state with a snapshot for a joiner (CStaticFunctionDefinitions.cpp:1526,1592; CPlayerListPacket.cpp:201,208):
// here the visited map is a place in the same world, so the position the pose stream already carries is the state, and
// it is read on every pose (level-triggered), so a joiner, a respawned copy and a lost packet need nothing of their own.

namespace coop::net { class Session; }
namespace ue_wrap::script_gate { struct Call; }

// A map loaded into the running world brings what a world of its own has. Its placed player takes this machine's
// controller as its level begins play: the controller goes back to the visitor, and the placed player and the black
// screen it put up are removed. The world's sky, which reaches that far down without bound (its height fog, sun, sky
// light, atmosphere, clouds and post process), is hidden on this machine for the visit, so the map is as dark as the
// game leaves it. A trip asked while seated or riding is refused, as the game's clip check refuses one. What a map's
// script spawns lands in the world's own level, far below it, and counts as the map's.
// untitled_untitled's hook check ends the map for a grappling hook in the map only, not for one in the world.
// The game's own clip check (mainGamemode_C::canBackrooms, which the player's tick asks before every clip trip) is
// answered no for this machine's player while a visit runs and for 5 s after it, so the view's jump into the map and
// back out is not a clip, and while the host has closed the backrooms (world.backrooms, Settings > Multiplayer: Co-op rules
// section): no clip is taken and no trip is sent. Open, the game's own logic answers. A visit already running ends as
// usual.

namespace coop::level_visit {

// A pose below this height is a player in a visited map: its copy is hidden while its pose stays below it. The maps stand at
// -60000, with nothing placed higher than -54300; the deepest place of the world itself, the room at the bottom of the Hole,
// is at -34210.
inline constexpr float kVisitFloorZ = -45000.f;

// Cache the session, register the watches (lib_C::loadLevel and canBackrooms), the QuitGame hook, the world.backrooms
// follower and the pose listener. Idempotent; safe every tick. Game thread.
void Install(coop::net::Session* session);

// A call of lib_C::End, which coop/player/run_end_quit's watch asks about first. True: the visit's own, answered here
// (a visited map's end, or the map's check that is no end), so the call must not run. Game thread.
bool JudgeEnd(const ue_wrap::script_gate::Call& call);

// Per pump tick: the visit's load, arrival and return, and the visit reason of each copy's hidden flag, from what its
// last pose recorded.
void Tick();

// A slot's occupant left: what its poses recorded is forgotten.
void OnPeerLeft(uint8_t slot);

// SessionEnd: a visit in progress is undone and the player put back where it clipped. LastPeerLeft: everything is kept,
// the trip is this machine's own and goes on. No world change needs a listener of its own: a travel out of the gameplay
// world ends the session (the registry reaper's end of a travel), so SessionEnd finishes the visit then, and with guests
// on the same state lives by the same rule.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// One judge of each QuitGame this module lets through, `caller` its author and `via` the name for a log: true refuses it.
// It is set, not named here, so run_end_quit, which asks JudgeEnd, can set its own. Game thread.
using QuitJudge = bool (*)(void* caller, const wchar_t* via);
void SetQuitJudge(QuitJudge judge);

// One listener offered the caller of each QuitGame this module lets through, before it runs (a lane that must act
// before the game ends); it refuses nothing. Game thread.
using QuitListener = void (*)(void* caller);
void SetQuitListener(QuitListener listener);

// One of the maps a clip sends a player to (the case of the name does not matter): the visit's, which no other
// seam refuses. Any thread.
bool IsVisitMap(const std::wstring& level);

// True while a visit runs and `actor` belongs to a level other than the world's own, or stands far below the world
// (what the map's script spawned): an actor of the visited map, which the prop lanes leave alone (it is this
// machine's, and goes with the map). Game thread.
bool InVisitedMap(void* actor);

// What slot `slot`'s last pose said: its player stands below the visit floor, in a visited map. Game thread.
bool SlotBelow(int slot);

// Whether this machine's player is on a visit: its trip let through, loading or arrived. Game thread.
bool Visiting();

// [dev] Instruments for the drill: the visit's map, and how it last ended. Game thread.
std::wstring CurrentMap();
std::wstring LastEnd();
void* CurrentLevel();  // the visited ULevel once the player is in it, else null
bool ReturnPending();  // the visitor's dropped item is still to be given back
struct DrillStats {
    uint32_t tripsStarted;       // visits this machine's player began (a clip's loadLevel the gate turned into a visit; a
                                 // second call while one is under way, or while the host has the backrooms closed, is none)
    uint32_t clipsHeldClosed;    // the game's clip check answered no because the host closed the backrooms
    uint32_t clipChecksAsked;    // the game's clip check asked for this machine's own player
    int lastClipWhy;             // last ask answered by: 0 the game's logic, 1 closed, 2 visit, 3 quiet window, -1 none
};
DrillStats Stats();

}  // namespace coop::level_visit
