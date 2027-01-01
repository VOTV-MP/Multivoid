// coop/world/arir_rep_sync.h -- the Arirals' reputation is the host's, and every player's machine holds it.
//
// The reputation is one float in the save slot, `arirReputation`, and lib_C's `addAriralRep` (clamped to 100 either way)
// is its only writer in play. HOST: the value goes to every client when an addAriralRep moved it (EventCue 105, x the
// value), and to a joiner. CLIENT: its own addAriralRep is refused, since the host runs the world's callers for itself,
// and the host's value is written in. A client's own swing beside a following Ariral the host makes as its own: its
// `playerSwing` takes 2 off. A swing counts with the rule of extreme combat on by any swing, else by one that hit
// something. A copy never hears it, so the client tells the host (AriralSwingAsk, no payload), which judges the sender (a
// tool that swings in its hand, alive, on this map, one swing a reload of that tool) and runs playerSwing on every
// following Ariral in reach of it, the sender served as its player (coop/creatures/served_player).
// Known limits, each the guest's alone before too: a photo of the Ariral ship, a boar it kills, a firetank, a night on
// the Ariral pillow (the host cannot see the feed that night rolls) and the cheat menu's plus or minus 5 do not reach the
// shared number. Washing the Arirals' graffiti does: the host grants a guest's wash and destroys its own decal there.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::arir_rep_sync {

// The EventCue id; the ids are append-only.
inline constexpr uint32_t kCueArirRep = 105;

// The watches, once per process; called every pump tick.
void Install(coop::net::Session* session);

// HOST: one queued swing of each client. Every pump tick.
void Tick();

// HOST: the value to a joiner at its ready edge.
void SendJoin(int slot);

// CLIENT: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: a client swung beside an Ariral. The dispatch has checked the role, the slot and the size.
void OnSwingAsk(int senderSlot);

void OnDisconnect();

namespace dev {  // for the drill
struct Counts {
    uint32_t asked = 0;    // CLIENT: swings told
    uint32_t swings = 0;   // HOST: swings run
    uint32_t refused = 0;  // HOST: swings refused
    // CLIENT: this player's swings seen, and what the latest of them read.
    uint32_t seen = 0;
    bool  hitRead = false;   // the swing's `hit` was read ...
    bool  hit = false;       // ... and was true
    bool  combat = false;    // the rule of extreme combat
    float nearestCm = -1.f;  // the nearest Ariral copy, below 0 for none
};
Counts Read();
bool ReadValue(float& out);  // this machine's own copy of the reputation
bool Add(float amount);      // lib_C's addAriralRep, as the game calls it here
bool Set(float value);       // HOST: the reputation written, and the clients told as by any change
}  // namespace dev

}  // namespace coop::arir_rep_sync
