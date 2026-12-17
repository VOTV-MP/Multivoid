// coop/props/prop_act_state.h -- the state a prop_act family's prop carries, the same on every peer.
//
// A family that names a state kind (coop/props/prop_act_families: the treasure chest, the bee box) has a prop whose state the
// host owns: a verb run for a client, the host's own use and the prop's own tick all change it there, and every peer's copy takes
// it from the host. The exception is an aspect that takes a client's report (Family::acceptReport: a prop's health): the client that
// authors the prop reports it, and the host judges it and relays it to the others. One message carries a state (PropActState): the
// family's kind and its own bytes, at most 200. The host sends it when the state differs from what the clients were last told (the
// family's `signature` says how finely, a hash of the bytes by default), to every live prop of every family when a peer's world is
// ready (a joiner's snapshot, which plays no transition), and for a prop it expressed with a state past its class's default. A client
// writes it through the family's own `write`, holds one for a copy not bound yet and writes it at the bind. A family whose state is an
// EVENT (Family::event) is told on every Changed, never held, never repeated to a joiner. A family that is an ASPECT (Family::aspect:
// fire) is a level of any element beside its class's own family: its element is resolved by its own type, and its joiner's snapshot is
// its own provider's. The shape is MTA's element data: one store the host synchronises, sent at the entity's add to a joiner
// (CEntityAddPacket.cpp:178-181), and a client's change to protected data dropped (CGame.cpp:2745-2752); a reported aspect is MTA's
// object sync (CObjectSync.cpp:214-229). Game thread unless marked.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct PropActStatePayload;
}  // namespace coop::net

namespace coop::prop_act_state {

// Keeps the session and runs the families' installs once; the host subscribes to the prop births. Idempotent.
void Install(coop::net::Session* session);

// HOST: the props expressed since the last tick whose state is past their class's default are told. Per frame.
void Tick();

// HOST: a prop of a state family changed (a verb ran, its own tick moved it): every client is told when its state differs from what
// they were last told. Called from the family's own seams, and from the hive's pollination at the signature's steps. `kind` 0 is the
// prop's level; the kind of an event family on the prop's class tells that event (a class has one level kind and any number of
// events, each state keyed by its element id and kind).
// True when a state went out (a change test that found nothing new, or no connected client, is false).
bool Changed(void* prop, uint8_t kind = 0);

// CLIENT: this client authors `prop` and its state of `kind` (a family that takes reports, Family::acceptReport) differs from what it last
// took or reported: it is sent to the host, which judges and relays it. True when it went out.
bool Report(void* prop, uint8_t kind);

// HOST: a client's PropActState, from `slot`. Only a kind whose family takes reports is read, and each slot has the family's budget of
// them (an over-budget report is counted, said once and not answered). The family's acceptReport judges the sender and writes the
// host's copy; the state is then relayed to every client but the sender, whose own copy is the truth, unless the family called it
// quiet. A report the family refused is answered with the host's own state, to the sender alone. Anything else is counted and said
// once per kind.
void OnReport(uint8_t slot, const coop::net::PropActStatePayload& p);

// HOST: the prop's state to one slot, as a repeat of what the host holds: an aborted commit's copy is put back, the asker of a
// refused ask is answered with it (prop_act_host sends it for any refused ask whose target a state family covers), and the sender of
// a refused report is, so a copy that was wrong is put right. `kind` 0 is the prop's level; an aspect's kind repeats that aspect.
bool SendStateTo(uint8_t slot, void* prop, uint8_t kind = 0);

// Both roles: element `eid` ended (the death seam), so what the engine remembers of what was told of it goes, every kind: the id is
// handed to the next element at once, and a state's change test must not read the dead one's.
void ForgetElement(uint32_t eid);

// HOST, at a joiner's world-ready edge: every live prop of every state family, to that slot, as a snapshot.
void SendJoinSnapshotForSlot(int slot);

// CLIENT: the host's state, its length, pad and eid checked by the dispatcher. A kind no family owns, or bytes the family
// refuses, is dropped and said once per kind. A write that did not land is held like a state for a copy not bound.
void OnState(const coop::net::PropActStatePayload& p);

// CLIENT: a state held for `prop` is written again, and goes once it landed. Held are the states of a copy not bound yet, and the
// ones its family's write could not land (a part of the copy not made yet). Called at the bind (coop/props/remote_prop) and from a
// family's own event that marks its copy ready, such as the POST of a watch on the function that finishes the copy's making; never
// from a timer. `eid` is the prop's element id where the caller knows it (the bind), else 0. At the bind the held state is written
// as a snapshot (join set), whatever it arrived as: the change happened before this copy existed, so no transition plays; a family's own
// retry (eid 0) keeps the flag the state arrived with. A prop with nothing held costs one lookup.
void Retry(void* prop, uint32_t eid = 0);

// CLIENT: the world changed under the session: the states held go, and so does what this client took and reported (the change test's
// memory), then each family's own (Family::onWorldReady).
void OnClientWorldReady();

// HOST: a slot left: its report budgets are full again for the slot's next occupant.
void OnPeerGone(uint8_t slot);

// Session end.
void OnDisconnect();

// What this peer has done this session, which the drills read for their events.
struct Counts {
    // HOST
    uint32_t changes = 0;      // a state told to every client
    uint32_t snapshot = 0;     // a prop sent to a joining slot
    uint32_t snapshotFailed = 0;   // a prop the snapshot could not send (said once per slot)
    uint32_t resent = 0;       // a state sent to one slot (an aborted commit's)
    uint32_t born = 0;         // a prop expressed with a state past its class's default, told
    // CLIENT
    uint32_t received = 0;     // a state of the host's taken
    uint32_t written = 0;      // a state written onto a copy (live or at its bind)
    uint32_t held = 0;         // states held for a copy not bound yet, now
    uint32_t heldDropped = 0;  // states past the bound of the held, dropped (said)
    uint32_t rejected = 0;     // a kind no family owns, or a state its family refuses
    uint32_t reported = 0;     // CLIENT: a state of an authored prop sent to the host
    // HOST: a client's report
    uint32_t reports = 0;      // received
    uint32_t reportsTaken = 0;     // judged good and written
    uint32_t reportsQuiet = 0;     // of those, the ones the family did not relay (they moved less than it tells)
    uint32_t reportsRefused = 0;   // a kind with no reporting family, a join flag, bad bytes, a gone prop, the budget or the family's refusal
    uint32_t reportsOverBudget = 0;   // of those, the ones past the slot's budget
};
Counts Read();   // a copy of this session's counts, `held` being the states held now
// The snapshot states of one family's kind: sent to joiners (HOST), taken as a joiner's (CLIENT), and held now (CLIENT), so a drill
// counts its own family alone.
uint32_t SnapshotSentOf(uint8_t kind);
uint32_t SnapshotTakenOf(uint8_t kind);
uint32_t HeldOf(uint8_t kind);

// CLIENT, game thread: `fn` is called with the bytes of each state of `kind` held now for a copy not bound (a scan of the held map,
// at most 4096 entries, filtered on the kind). For a reader that must know what a held state still names, such as a table that
// evicts. `fn` must not call back into prop_act_state (no Changed, Write, Retry or OnState inside the walk), because the bind and the
// retry mutate the held map. The bytes are valid only during the callback: compare them, keep nothing. The file has no re-entrancy
// latch, so the rule is the caller's.
using HeldFn = void (*)(const uint8_t* bytes, uint16_t len, void* ctx);
void ForEachHeld(uint8_t kind, HeldFn fn, void* ctx);
// A BOOT SELFTEST'S seed, with no session: `bytes` held for element `eid` of `kind` as one for a copy not bound is, so ForEachHeld has
// a map to walk. No family check. The selftest empties the map again with OnClientWorldReady. Never called in play.
void SeedHeldForSelftest(uint32_t eid, uint8_t kind, const uint8_t* bytes, uint8_t len);


namespace dev {   // called only from src/coop/dev/ (the drills); compiled always, inert unless called
// CLIENT: called after each state the engine wrote onto a copy, held or live; null by default.
using OnWriteFn = void (*)(void* prop, uint8_t kind, const uint8_t* bytes, uint8_t len, bool join);
void SetOnWrite(OnWriteFn fn);
// HOST: the states of `kind` told to every client for element `eid` this session (Counts::changes is every prop's).
uint32_t ToldOf(uint32_t eid, uint8_t kind);
// HOST: the prop's family writes the state onto the host's copy as a client's copy takes it, then tells every client. False for a
// prop of no family, off the host, or a write that did not land.
bool Seed(void* prop, const uint8_t* bytes, uint8_t len);
// CLIENT: a live state (join clear) of `kind` for element `eid` is held as one for a copy not bound is; the bind's Retry writes it.
bool HoldLive(uint32_t eid, uint8_t kind, const uint8_t* bytes, uint8_t len);
}  // namespace dev

}  // namespace coop::prop_act_state
