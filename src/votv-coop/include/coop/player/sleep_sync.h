// coop/player/sleep_sync.h -- who rests: each peer's sleep state, known to the host and to the other clients.
// Game thread throughout.
//
// Every peer sleeps NATIVELY on its own machine: the game's own sleep entry, view, restore and wake (a client's world is
// held at the normal rate by coop/player/sleep_rest). Nothing here holds a peer's dilation, camera or wake, and nothing
// waits for anyone. The wire carries the fact of rest:
//   - each peer's state (awake, resting in a bed or fainted, dreaming in a nightmare) with the bed's class name, from a
//     client to the host on a change and relayed to the other clients; a client's report also says whether its player
//     has been dead since the rest began (a death ends a rest through wakeup() too, and would read as a wake);
//   - the host's own sleeping flag, which a client shows as one chat line when it rises.
// Late join: a joiner gets the host's flag and every non-awake state; a client repeats a non-awake state on each flag.
// A client holds dreamProbability at 0 for the session, so the game's own roll (a Delay(500) of world time held at 1)
// never makes a second one; coop/player/nightmare_roll makes the rest's one roll at the host's pace. The host's own roll
// is never written (the game's native -1).

#pragma once

#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::sleep_sync {

void Install(coop::net::Session* session);

// Per-tick: poll this peer's own rest state (the gamemode's isSleep, dreaming and bed), and on a
// change send it (a client to the host) or broadcast it (the host); hold a client's dreamProbability.
// Cheap when idle: three cached field reads.
void Tick();

// Wire ingest (both roles; see SleepStatePayload). Every field is checked against the sender's role
// and slot here, and a refusal is one rate-limited warning naming the field. `len` is the message's
// payload length, which must be exactly the payload's size.
void OnReliable(const uint8_t* payload, size_t len, uint8_t senderSlot);

// HOST, game thread, each event_feed update after the reconcile: a client's rest state owed by its pace
// (the host keeps each client's newest and applies a changed one at a pace) is applied once a token
// refills, unless already held.
void PayOwed(coop::net::Session& session);

// HOST: a joiner arrived (world-ready) or re-announced: send it the host's sleeping flag and one rest
// state per slot that is not awake, the host's included. Idempotent.
void QueueConnectBroadcastForSlot(int peerSlot);

// HOST: a leaver's state goes back to awake and every client is told.
void OnDisconnectForSlot(int slot);

// The rest state of `slot` as this peer knows it: on the host, from the clients' reports and its own
// polls; on a client, from the host's relays (slot 0 the host). Awake for a slot out of range.
coop::net::SleepPeerState PeerState(int slot);

// HOST: what the sleeper's reports said besides the state (coop/world/sleep_events). The bed class its last rest that
// was not Awake named, empty when it rested in none (a faint) or has not rested; and whether its player has lived
// through the whole of that rest, false once it has left. Game thread.
std::wstring PeerLastBed(int slot);
bool PeerAlive(int slot);

// A slot's rest state changed as this peer knows it: the host's own polled state (slot 0), a client's report the host
// applied, the host's relay a client took, and a leaver set back to awake. The state itself changed, not only its bed.
// A subscriber runs inside the receive (or the poll), so it only records or does a few engine calls. Each function is
// registered once, at install (nightmare_roll's hide, sleep_rest's host rule); there is no cap. Game thread.
using PeerRestFn = void (*)(int slot, coop::net::SleepPeerState state);
void SubscribePeerRest(PeerRestFn fn);

// Is the host asleep: on the host its own isSleep, on a client the last flag the host sent. For
// instruments. Game thread.
bool HostAsleepNow();

// Instruments (the world_latest drill, coop/dev/hostile_drill_world), game thread: how many of a
// client's rest reports the host applied from `slot`; whether this peer's own polled state is not awake.
uint32_t ReportsApplied(int slot);
bool LocalInBed();

// Why a bed was refused at the door: a length past the name's room, a character outside an identifier, a nonzero
// byte past the length, or an Awake report that carries a bed.
enum class BedRefusal : uint8_t { Length = 0, Charset = 1, Tail = 2, AwakeWithBed = 3 };
// How many reports `slot` sent that were refused for `why` (an instrument: the hostile drill's bed judge).
uint32_t BedRefusalsFrom(int slot, BedRefusal why);

void OnDisconnect();

}  // namespace coop::sleep_sync
