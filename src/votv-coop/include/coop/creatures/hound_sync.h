// coop/creatures/hound_sync.h -- a fossilhound's dig-out and its hit sound on every machine.
//
// A fossilhound is the host's, and a client's copy is a mirror whose graph is refused (coop/creatures/npc_mirror_brain),
// so two things a player sees and hears ran on the host alone:
//   THE DIG-OUT. Its BeginPlay hides it, and its first landing digs a hole, shows it and sets `digout`. A mirror stood
//   in plain view from its birth. CLIENT: a mirror is hidden at its install (OnMirror) until the host's word, by its
//   element id (kCueHoundOut); a word that comes before its mirror is kept for it. HOST: the word goes out once the hound
//   shows, and to a joiner for every hound already out.
//   THE HIT SOUND. addDamage ends in PlaySoundAtLocation(impact_rock_Cue) at the hound, once a frame however many hits
//   landed in it. HOST: a hit on a live hound sends its place once a tick (kCueHoundHit). CLIENT: the same sound there.
// The bite's montage and scream stay the host's alone. Game thread.

#pragma once

#include "coop/element/element.h"

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::hound_sync {

inline constexpr uint32_t kCueHoundHit = 176;  // the hound's place
inline constexpr uint32_t kCueHoundOut = 177;  // x = the hound's element id: it dug out and shows

void Install(coop::net::Session* session);

// HOST: sends what the watches noted since the last tick. Two comparisons when there is nothing.
void Tick();

// CLIENT: the mirror of element `eid`, a fossilhound, was installed (npc_mirror_families' row).
void OnMirror(coop::element::ElementId eid);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST, a joiner's world-ready edge: every hound out of the ground, to that slot.
void SendJoin(int slot);

void OnDisconnect();

// [dev] The drill's: the hit sounds this client played.
uint32_t DevHitsPlayed();

}  // namespace coop::hound_sync
