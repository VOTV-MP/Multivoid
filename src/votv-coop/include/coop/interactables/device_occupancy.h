// coop/interactables/device_occupancy.h -- OCCUPANCY for the enterable devices, the base computers
// and terminals.
//
// A device you "enter" -- press E and the camera zooms to its RT screen -- is limited to ONE peer
// at a time by a busy state; a second peer pressing E is DENIED and hears the game's own
// save-denied fail sound. Mirroring what is ON those screens is a separate concern, owned by the
// state lanes.
//
// Claim keys are SHARED-WIDGET identities ("desk", "radar", "reactor", "laptop"), a per-console "sat_<hash>",
// a per-instance "tfm_<posKey>" / "arc_<posKey>", and a per-prop "note_<hash>" / "draw_<hash>". Five device families
// render ONE shared widget instance each, so a per-widget claim is correctness rather than
// simplification: two peers in "different" laptops would type into one screen (ue_wrap/device_screen).
//
// Game thread throughout: the poll from the net-pump tick, OnReliable from the event_feed drain,
// the observers from the ProcessEvent detour.

#pragma once

#include "coop/net/protocol.h"
#include "coop/session/subsystems.h"  // DisconnectEdge

#include <string>

namespace coop::net { class Session; }

namespace coop::device_occupancy {

// Store the session + install the InpActEvt_use PRE/POST deny observers
// (idempotent; retried until mainPlayer_C loads). Both roles -- the deny
// gate runs on host AND clients.
void Install(coop::net::Session* session);

// Per-tick: drop the lane drivers past their keep bound, resolve the offsets and classes (throttled), poll the
// local player's activeInterface for claim edges, and retry a pending claim send. Cheap when idle: a scan of the
// held claims (none), one Local() and one pointer read.
//
// DETECT is a poll because every enter and exit dispatch is an EX_LocalVirtualFunction, which
// ProcessEvent cannot see; the rising and falling edges of mainPlayer.activeInterface are read each
// pump tick and classified only on an edge. RELEASE rides the falling edge, which covers every exit
// cause -- ESC, ragdoll, death -- since ragdollMode leaves through the same field; a fall that left the
// field set is dropped by the tick's own read of the player's ragdoll state, and the host ends a fallen
// player's claims on the fall's edge (desk_fsm_hold). The host also clears a leaver's claims on its
// disconnect edge.
void Tick();

// Wire ingest, both roles. HOST: arbitrate a claim or release request and broadcast the verdict,
// first-wins, in the MTA shape of a server-arbitrated entity lock (vehicle-entry occupancy,
// first-claim-wins plus relay; reference/mtasa-blue CVehicle occupant slots). CLIENT: mirror the
// busy table, and force-exit with the deny sound if the broadcast says another slot holds the
// device we are inside. A client claims optimistically and stays in, since a collision needs a
// sub-100 ms race.
//
// DENY is a PRE observer on InpActEvt_use, the one ProcessEvent-visible seam on the enter path:
// when the aim resolves to a wire-busy device it nulls lookAtActor and HitResult.Actor for that
// single dispatch, so the native chain no-ops on its own icast guards, restores them in POST, and
// plays button_keypad_deny. FORCE-EXIT is a reflected setActiveInterface(null, zoom=true, 3D = the
// player's live flag), the way ragdollMode -- the game's own forced exit -- calls it: held inputs
// cleared, GameOnly input and the cursor back, the default FOV restored, the outgoing widget left
// visible, exitInterface broadcast.
void OnReliable(const coop::net::DeviceClaimPayload& p, uint8_t senderSlot);

// True iff the LOCAL peer currently holds the claim `key`. The screen-state channels gate
// their owner-streams on holding "desk". Game thread.
bool LocalHolds(const wchar_t* key);

// True iff this peer holds the claim `key` and the host has not answered it yet; never on the host. Game thread.
bool LocalClaimUnanswered(const wchar_t* key);

// The slot currently holding `key`, or 0xFF if unclaimed. On the host this
// is authoritative; on a client it is the broadcast mirror. Game thread.
uint8_t HolderOf(const wchar_t* key);

// The claim key this peer's table holds a SAT console under: the panel's own (the per-console key), what a drill asks
// to read HolderOf for a console it names. Empty for no panel or while the device classes are unresolved. Game thread.
std::wstring SatClaimKey(void* panel);

// HOST, for the seat-ragdoll drill: whether `slot`'s player lies in its ragdoll or is dead, by the read the desk
// hold's reconcile makes, and how many passes that reconcile has run. A verdict about the hold is taken once a pass has
// run after the knock-down was seen. Game thread.
bool KnockedDown(uint8_t slot);
uint32_t ReconcilePasses();

// A CLAIM IS ONE RECORD PER KEY, held by its DRIVERS. The open interface is one driver (the poll of the player's
// activeInterface above drives it); a LANE is another: a feature that must keep a claim after the interface has
// closed, or hold one with no interface at all, registers itself once and claims by its id. The claim is kept while
// any driver holds it and released, with one release on the wire, when the last one drops. A peer may hold several
// keys at once. Game thread, idempotent, never re-entrant: an EndFn may Drop, never Claim.
//
// A lane's end is told to it by its EndFn, once per driver the lane has on the record:
//   Requested  the host asked this peer to end the claim; the lane finishes what it owes and Drops (it may keep its
//              driver until keepMaxMs, which ends it with Expired)
//   Lost       the claim was lost (a lost race, the host ended it or refused it); the record is already gone
//   Closed     the world went down or the session ended; the record is already gone
//   Expired    the lane's driver outlived keepMaxMs and is dropped
// `reason` is the host's op 3/4 reason when the end came from one (claim_refusal::k*; 0 for none, and for every end the
// host's verdict did not name).
using LaneId = uint8_t;
constexpr LaneId kNoLane = 0xFF;
constexpr int kMaxLanes = 8;
enum class EndCause : uint8_t { Requested, Lost, Closed, Expired };
using EndFn = void (*)(const wchar_t* key, EndCause cause, uint8_t reason);

struct Driver {
    uint8_t bit;
};
// The open interface. Only the edge poll in Tick claims with it.
inline constexpr Driver kInterface{0};
inline constexpr Driver LaneDriver(LaneId lane) {
    return Driver{lane < kMaxLanes ? static_cast<uint8_t>(1 + lane) : uint8_t{0xFF}};  // kNoLane: a driver nothing holds
}

// Register a lane once, from its Install: `name` is the lane's own ("notebook"), `keepMaxMs` the longest its driver
// may stay on a record. A second call with the same name returns the same id; kNoLane when the table is full.
LaneId RegisterLane(const char* name, EndFn end, uint32_t keepMaxMs);

enum class ClaimResult : uint8_t { Granted, Busy };
// Claim `key` for `driver`. Busy: this peer's table names another holder (`*holder` gets it), or the host refused the
// claim at once (`*holder` stays 0xFF, and `*refusal` gets the claim_refusal::k* code; a client's claim is refused later,
// by an op 4, and ends its record). A claim on a key this peer already holds adds the driver to its record. A client's claim
// is optimistic: the host's verdict arrives later and, when it is a loss, ends the record.
ClaimResult Claim(const wchar_t* key, Driver driver, uint8_t* holder = nullptr, uint8_t* refusal = nullptr);
// Remove `driver` from the record of `key`; with none left the claim ends: the release goes out and ClaimEnded fires.
void Drop(const wchar_t* key, Driver driver);

// What a lane has done since the session began; a developer read (the notebook drill's hold leg).
struct LaneStats {
    uint32_t claimedOnClose = 0;   // claims the lane made
    uint32_t releasedByAck = 0;    // drops the lane made itself
    uint32_t droppedByBound = 0;   // drops at keepMaxMs
};
// HOST: ask the holder of `key` to end its claim: an end request (op 2) for the row's generation. The holder answers by
// releasing, or the host ends the row after its class's bound; the host's own claim ends at once. Asked once per row; no
// row, nothing. A lane on the host that needs the key, the class age cap and a developer's trigger call it. Game thread.
void RequestEnd(const wchar_t* key);

// A free of a key whose class has a revision provider (claim_classes::Rule::revisionOf), as this CLIENT hears it: the
// key, the host's revision of it and the slot that ended (the free's `slot`; coop::net::kAnnounceNoHolder for the host's
// announce, which ends no row). Called for an op 0 and an op 3. Game thread.
using FreeRevFn = void (*)(const wchar_t* key, uint32_t rev, uint8_t endingSlot);
void RegisterFreeRev(FreeRevFn fn);

// HOST: announce the revision `rev` of `key` to `peerSlot` alone: an op 0 with the slot kAnnounceNoHolder. No row is
// written or erased on the receiver and its observer's FreedHere does not fire; the receiver's RegisterFreeRev fns hear
// it. Not the host's own slot, and nothing on a client. True when the send took it; false when no word was sent. Game thread.
bool AnnounceRev(int peerSlot, const wchar_t* key, uint32_t rev);

// HOST: the lane that owns the keys beginning with `prefix` hears each verdict the host sends that ends, refuses or loses a
// claim of such a key: `op` is claim_op::kEnded (3, the host ended the claim after its bound; `slot` is the holder it ended),
// claim_op::kRefused (4, the host refused `slot`'s claim; `reason` is the claim_refusal::k* code, 0 for an ended one) or
// claim_op::kClaim (1, `slot`'s claim lost the race to the holder; `reason` 0). Called
// on the game thread AFTER the verdict is queued, so what the hook queues for `slot` goes out behind the verdict. One fn per
// prefix, looked up by the key's prefix: a second fn for a registered prefix is refused. Registered once on either role (a
// client never sends a verdict, so its hook never fires).
using HostVerdictFn = void (*)(const wchar_t* key, uint8_t slot, uint8_t op, uint8_t reason);
void RegisterHostVerdict(const wchar_t* prefix, HostVerdictFn fn);

namespace dev {
LaneStats LaneStatsOf(const char* lane);

// The drivers of this peer's record of `key`: bit 0 the open interface, bit 1 + id a lane; 0 with no record.
uint16_t DriversOf(const wchar_t* key);

// What a drill reads of the claim table, as each change happens (the observer is called on the game thread, inside the
// change: it queues, never acts). HOST: Granted (a new row), Freed (a row released, its holder left or the world went
// down), EndAsked (an end request sent), EndedByBound (a row ended after its bound), BoundFired (a bound's scheduled end
// ran: the row is gone, unless a red arm skipped it), Refused (a claim refused, counted before the reply cap), CapFired (the
// class's age cap asked an end: EndAsked follows). CLIENT: Echoed (the host granted this peer's claim), RefusedHere (a
// refusal applied to a claim not yet granted), EndedHere (the host's end of this peer's claim applied), FreedHere (a
// release broadcast arrived), MirroredHere (a verdict wrote a row of the mirror).
enum class Seen : uint8_t { Granted, Freed, EndAsked, EndedByBound, BoundFired, Refused, Echoed, RefusedHere, EndedHere,
                            FreedHere, CapFired, MirroredHere };
struct Event {
    Seen what;
    std::wstring key;
    uint8_t slot = 0xFF;
    uint8_t gen = 0;
    uint8_t reason = 0;   // claim_refusal::k* for Refused and RefusedHere
};
using ObserverFn = void (*)(const Event&);
void SetObserver(ObserverFn fn);

// CLIENT, test-only: may the mirror apply this verdict row now? Asked once at the row's arrival (`first`, ageMs 0), and each tick
// the row waits (ageMs: how long). A row it refuses waits, behind any earlier waiting row of its key, and applies in arrival
// order once it says yes. None set (the product's state): every row applies at its arrival. Game thread.
using MirrorGateFn = bool (*)(const wchar_t* key, uint32_t ageMs, bool first);
void SetMirrorGate(MirrorGateFn fn);
}  // namespace dev

// A lane that keeps state per claim registers here to be told when the LOCAL claim `key` is over, however it
// ended: released, a lost race, the world going down, the session ending. Fires once when a record ends. A claim
// that was refused before it was ever held names no record and tells nobody. Game thread.
using ClaimEndedFn = void (*)(const wchar_t* key);
void RegisterClaimEnded(ClaimEndedFn fn);

// A lane that keeps the state of an object as its screen opened registers here to be told when the LOCAL open interface takes
// the claim `key` (the rising edge of the interface, once per opening). Game thread.
using ClaimBeganFn = void (*)(const wchar_t* key);
void RegisterClaimBegan(ClaimBeganFn fn);

// HOST: send the current claim table to a joining peer (world-ready replay).
void QueueConnectBroadcastForSlot(int peerSlot);

// Per-slot disconnect: drop every claim held by `slot` (HOST also broadcasts
// the releases so nobody stays locked out by a leaver).
void OnDisconnectForSlot(int slot);

// The session ended: clear the table, the local claim and any pending send. On LastPeerLeft nothing goes: the host keeps
// the claims it holds.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::device_occupancy
