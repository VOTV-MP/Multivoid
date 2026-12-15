// coop/creatures/furfur_sight.h -- a client's sighting of the Furfur makes the host's vanish.
//
// The Furfur (wendussy_C) runs on the host; the client it haunts holds a copy the host shows (coop/creatures/
// furfur_haunt), whose own sight test (`sens`) reads the client's camera and, once it is spotted there, runs
// `disappear`. That body drops the shared world's bones, totem and dreamer, so a client may not run it. CLIENT: the
// body is cancelled; the copy fades as the game fades it (its `vis` run back, then hidden), this player's next
// nightmare is the Furfur's dream when it was on screen (the game's own wendigoDreamer reads only the local camera),
// and the host is asked by the copy's element id (FurfurSeen). HOST: the asks queue per sender at a budget; a served
// one is judged (the sender alive, the Furfur live, haunting the sender, shown, within reach of the sender's body) and
// runs the Furfur's own `disappear`, whose bones and totem cross. A refused ask is counted by reason, said once a
// window, and answered with the host's state of that Furfur. One `disappear` a showing: a second, while it fades or is
// away, is refused. Network logic only. Game thread.

#pragma once

#include "coop/player/slot_count.h"

#include <cstdint>

namespace coop::net {
class Session;
struct FurfurSeenPayload;
}  // namespace coop::net

namespace coop::furfur_sight {

void Install(coop::net::Session* session);

// HOST, per frame: serve each sender's queued sightings at the budget and close the tally's window.
void Tick();

// Whether this lane's watch on the Furfur's disappear was made. While it is not, coop/world/spawn_authority's row refuses a
// client's disappear instead, so the copy never runs the body. Any thread.
bool OwnsDisappear();

// HOST: a client saw a Furfur (the dispatch checked the size and the sender's slot).
void OnSeen(const coop::net::FurfurSeenPayload& p, uint8_t senderSlot);

// HOST: `furfur` showed again (its `appear` ran): its next `disappear` is its own.
void NoteShown(void* furfur);

// CLIENT, at its nightmare's begin (coop/player/nightmare_roll): dream_wend_C when this player saw the Furfur on screen
// and is still within 50 m of where it stood, as the game's wendigoDreamer test reads; null otherwise.
void* TakeDream();

// CLIENT: this player saw the Furfur at that place (coop/creatures/furfur_haunt, the host's word of its vanishing).
void NoteSeen(float x, float y, float z);

// [dev] the drill's read. CLIENT: a copy's `disappear` met, sightings sent. HOST: disappears run for a sender, and
// refusals, per slot.
struct DevCounts {
    uint32_t met = 0;
    uint32_t sent = 0;
    uint32_t vanished[coop::players::kMaxPeers] = {};
    uint32_t refused[coop::players::kMaxPeers] = {};
};
const DevCounts& DevRead();

// [dev] HOST: while held, the host's Furfur ignores its own sight test; only a client's sighting vanishes it.
void DevHoldOwnSight(bool held);

void OnDisconnect();

}  // namespace coop::furfur_sight
