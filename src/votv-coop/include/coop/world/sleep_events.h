// coop/world/sleep_events.h -- the eventer's sleep events reach whichever player they find first.
//
// The eventer runs on the host, so its three sleep events answered the host's player alone. bedEvent (bedEvent_C) moves
// the slept-in bed to the event and the player beside it on the next wake; treehouseSleep (event_arirTreehouseSleep_C)
// sends the player to the treehouse pillow on the next wake; a dreamer (dreamer_C and its kin, the dreambase's among
// them) waits in the gamemode's `dreamers` so the next nightmare is its dream.
//   - The wake events, HOST: a living client's wake (its report going Resting to Awake) takes a waiting wake event,
//     bed event first: the order to the event's place, then the bed it slept in moved and streamed until it rests, and
//     the event ended. A death or a leave is no wake, nor is Resting to Dreaming; a client in a visited map or a seat is
//     passed over and the event stays. The host's own wake is the game's; the bed it moved is streamed after it.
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
    uint32_t wakesJudged = 0;     // HOST: a client's Resting to Awake the lane has decided on, its player alive or not
    uint32_t wakesOwed = 0;       // HOST: those of a sleeper that lived through its rest
    uint32_t wakeEventsRun = 0;
    uint32_t bedsCoasted = 0;     // HOST: moved beds put on the driven-prop stream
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
