// coop/props/prop_act_state.h -- the state a prop_act family's prop carries, the same on every peer.
//
// A family that names a state kind (coop/props/prop_act_families: the treasure chest, the bee box) has a prop whose state the
// host owns: a verb run for a client, the host's own use and the prop's own tick all change it there, and every peer's copy takes
// it from the host. One 12-byte message carries it (PropActState): the family's kind, its flags and its value. The host sends
// it when the state differs from what the clients were last told (the family's `signature` says how finely), to every live prop
// of every family when a peer's world is ready (a joiner's snapshot, which plays no transition), and for a prop it expressed
// with a state past its class's default. A client writes it through the family's own `write`, holds one for a copy not bound
// yet and writes it at the bind. The shape is MTA's element data: one store the host synchronises, sent at the entity's add to a
// joiner (CEntityAddPacket.cpp:178-181), and a client's change to protected data dropped (CGame.cpp:2745-2752). Game thread
// unless marked.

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
// they were last told. Called from the family's own seams, and from the hive's pollination at the signature's steps.
void Changed(void* prop);

// HOST: the prop's state to one slot, as a repeat of what the host holds (an aborted commit's copy is put back).
bool SendStateTo(uint8_t slot, void* prop);

// HOST, at a joiner's world-ready edge: every live prop of every state family, to that slot, as a snapshot.
void SendJoinSnapshotForSlot(int slot);

// CLIENT: the host's state, its length, pad and eid checked by the dispatcher. A kind no family owns, or flags and a value the
// family refuses, is dropped and said once per kind.
void OnState(const coop::net::PropActStatePayload& p);

// CLIENT (coop/props/remote_prop): a prop copy was bound to element id `eid`; a state held for it is written.
void OnBound(uint32_t eid, void* actor);

// CLIENT: the world changed under the session: the states held go.
void OnClientWorldReady();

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
    uint32_t bornDropped = 0;  // births the queue could not hold: told at their next change or the next joiner's snapshot
    // CLIENT
    uint32_t received = 0;     // a state of the host's taken
    uint32_t written = 0;      // a state written onto a copy (live or at its bind)
    uint32_t held = 0;         // states held for a copy not bound yet, now
    uint32_t heldDropped = 0;  // states past the bound of the held, dropped (said)
    uint32_t rejected = 0;     // a kind no family owns, or a state its family refuses
};

namespace dev {   // called only from src/coop/dev/ (the drills); compiled always, inert unless called
// CLIENT: called after each state the engine wrote onto a copy, held or live; null by default.
using OnWriteFn = void (*)(void* prop, uint8_t kind, uint8_t flags, int32_t value, bool join);
void SetOnWrite(OnWriteFn fn);
// HOST: the prop's family writes the state onto the host's copy as a client's copy takes it, then tells every client. False for a
// prop of no family or off the host.
bool Seed(void* prop, uint8_t flags, int32_t value);
}  // namespace dev

}  // namespace coop::prop_act_state
