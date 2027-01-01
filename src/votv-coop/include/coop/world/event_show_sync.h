// coop/world/event_show_sync.h -- what a story event's actor plays on the host's machine, played on every guest's.
//
// An event's sound and shake run in its actor's own script, on the machine the event runs on, which is the host's. One
// table holds a row for each: a cue id, the watched function, the entry of a graph or any call, before or after the
// body, and what the guest plays. Nothing is sent with nobody connected. A rumble is a moment, so a joiner after it is
// sent none; a cutout or the Ariral ship that is up is told to a joiner at its world-ready. An event's actors that cross
// on the world-actor lane and stand before a session are enrolled here once the host's world has settled, and those that
// read "the player" read the one nearest them. The Ariral ship is the level's own actor on each machine: a guest's copy
// appears with the host's, and goes by that machine's own tick. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::event_show_sync {

inline constexpr uint32_t kCueBoarWar = 208;     // the fossil boar war's rumble; the place is unused
inline constexpr uint32_t kCueHillRoller = 209;  // the hill roller's rumble, at x, y, z
inline constexpr uint32_t kCueAlienUp = 210;     // the jumping alien stands up; x its element id
inline constexpr uint32_t kCueAlienGone = 211;   // it has thrown; x its element id
inline constexpr uint32_t kCueShipUp = 213;      // the level's Ariral ship is up (arirShipAppear_C); no place

// Store the session and register the rows' watches, once. Called every pump tick. Game thread.
void Install(coop::net::Session* session);

// HOST: enrols, once for each world, the standing actors the world-actor lane carries. Game thread.
void Tick();

// CLIENT: an EventCue; true when it was this lane's. Game thread.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: a client's world is ready: every standing actor that reads "the player" reads the one nearest it, and a
// cutout or the Ariral ship that is up is told to it. Game thread.
void OnPeerWorldReady(int slot);

// CLIENT: a world-actor mirror was just spawned with its tick off; the Ariral fighter's flyby plays itself, so its tick
// is given back. Game thread.
void OnMirrorMaterialized(void* actor);

void OnDisconnect();

// [dev] A drill's hold on one row's send: while held the host sends nothing for that cue. Cleared at a session's end.
void DevHold(uint32_t cue, bool held);

// [dev] A drill's hold on the walk that enrols the standing actors: while held it does not run. False when asked to
// hold a walk that has already run. Cleared at a session's end. Game thread.
bool DevHoldWalk(bool held);

// [dev] How many times the host's seam of that cue has fired with a guest connected, held or not. Game thread.
uint32_t DevFired(uint32_t cue);

// [dev] What a client played this session, for the drills. Game thread.
struct Counts {
    uint32_t boarSounds = 0;  // the boar war's 2D sounds played
    uint32_t boarShakes = 0;  // its camera shake's call ran
    uint32_t rollers = 0;     // the hill roller's rumbles played
    uint32_t alienUps = 0;    // cutouts shown
    uint32_t alienGones = 0;  // cutouts that have thrown, hidden here
    uint32_t shipUps = 0;     // times the Ariral ship was raised here
};
Counts GetCounts();

}  // namespace coop::event_show_sync
