// coop/world/sleep_events.h -- the eventer's sleep events reach whichever player they find first.
//
// The eventer runs on the host, so its three sleep events answered the host's player alone. bedEvent (bedEvent_C) moves
// the slept-in bed to the event and the player beside it on the next wake; treehouseSleep (event_arirTreehouseSleep_C)
// sends the player to the treehouse pillow on the next wake; a dreamer (dreamer_C and its kin, the dreambase's among
// them) waits in the gamemode's `dreamers` so the next nightmare is its dream.
//   - The wake events, HOST: a client's wake from its rest (the sleep lane's state change) takes a waiting wake event:
//     the bed nearest its body moved, a teleport order to the event's place, and the event ended.
//   - The dreamer, HOST to every client (DreamerState): the first dreamer's dream and day, sent when a dreamer's
//     BeginPlay or Destroyed runs and at each join cut. A client's nightmare (nightmare_roll) dreams it and claims it
//     (DreamerClaim); the host judges the claim (the sender alive and resting, the dream still waiting) and ends its
//     dreamer, and a refused asker is answered with the host's state.
// Network logic only; the engine through ue_wrap::sleep_event_actors. Overview: docs/events-and-weather.md.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct DreamerPayload;
}  // namespace coop::net

namespace coop::sleep_events {

void Install(coop::net::Session* session);

// Per pump tick: the dreamer watches' resolve, and the host's claims served at their budget. Game thread.
void Tick(coop::net::Session& session);

// Wire ingest, the dispatch's checks done (size, role, sender slot). Game thread.
void OnDreamerState(const coop::net::DreamerPayload& p);                      // CLIENT
void OnDreamerClaim(const coop::net::DreamerPayload& p, uint8_t senderSlot);  // HOST

// HOST, at a joiner's world-ready replay: the host's dreamer, waiting or not.
void QueueConnectBroadcastForSlot(int slot);

// CLIENT, at its nightmare's begin (coop/player/nightmare_roll): the dream class the host's waiting dreamer holds, its
// day come, claimed of the host; null when none waits (the game then picks the dream). The dream is the client's own
// screen and runs at once; the claim asks only for the dreamer's end, so a refusal ends nothing here. Game thread.
void* TakeWaitingDream();

// [dev] the drill's reads: what this host took up, ran, received, took and refused, the dreams this client claimed,
// and whether this client holds a waiting dreamer.
struct DevCounts {
    uint32_t wakesJudged = 0;     // HOST: client wakes the lane took up, a wake event run or not
    uint32_t wakeEventsRun = 0;
    uint32_t dreamerEdges = 0;    // HOST: dreamer BeginPlays and Destroyeds the lane read after
    uint32_t claimsReceived = 0;
    uint32_t claimsTaken = 0;
    uint32_t claimsRefused = 0;
    uint32_t dreamsClaimed = 0;
    bool     waitingHere = false;
};
DevCounts DevRead();

void OnDisconnect();

}  // namespace coop::sleep_events
