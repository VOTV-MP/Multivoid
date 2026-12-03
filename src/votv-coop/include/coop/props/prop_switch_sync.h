// coop/props/prop_switch_sync.h -- a store light's or the hot plate's on switch is the host's.
//
// The desk lamp, the floor lamp, the wall lights, the spotlight's head (alone or on its tripod) and the hot plate
// flip their own `active` and run their `upd`, which shows the light, the glow or the heat (the hot plate's heat level,
// its `power`, is stepped the same way and carried with its switch); the beacon sets its `isActive` through `open`, which
// also lights its radar point; the smoke detector sounds through `alarm`, which a client's own fire check never runs and
// a client may only ask silenced. No lane carried the switch, so each peer's press was its own: a client's lamp lit on
// its machine alone, and a client's hot plate cooked nothing on the host. Here the host watches those bodies' ends: each
// change goes to every client (PropSwitchState), and a joiner gets every switch at its ready edge.

// A client's press is refused where the player's verb enters and asked of the host (PropSwitchIntent): nothing of it
// runs on the client's copy until the host's state comes back. The host queues a sender's asks at a bounded rate and
// judges each with the project's intent authority (the sender's reach of the prop, a body that has taken a pose, a
// player who is not dead), then switches its own copy, whose state answers every peer. A refused ask is answered with
// the host's state wherever the prop resolves, which puts the asker's copy right. A client takes a state through the
// prop's own `upd` or `open`, and holds the newest state of a prop whose copy is not bound yet until it is. Game thread.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct PropSwitchPayload;
}  // namespace coop::net

namespace coop::prop_switch_sync {

// Keep the session and register the watches on each switched class's `upd` or `open` and on the presses' entries.
// Idempotent.
void Install(coop::net::Session* session);

// Settles the watches and logs whether they are live; offers the states a client holds that nothing announces; on the
// host serves each sender's queued asks. Per frame.
void Tick();

// HOST, at a joiner's world-ready edge: every switched prop's state, to that slot.
void SendJoinSnapshotForSlot(int slot);

// HOST: a client's ask, its length checked by the dispatcher. Queued; Tick judges it.
void OnIntent(int senderSlot, const coop::net::PropSwitchPayload& p);

// CLIENT: the host's state, its length checked by the dispatcher. A state that changes a lamp whose own action clicks
// plays the `lightswitch` click at the prop, as the presser's machine did, unless it is held for a copy not bound yet or
// arrives while the join's reconcile window (world_load_episode) is up: the host's snapshot rides inside it.
void OnState(const coop::net::PropSwitchPayload& p);

// CLIENT (coop/props/remote_prop): a prop copy was bound to element id `eid`; a state held for it is applied.
void OnBound(uint32_t eid, void* actor);

// CLIENT: the world changed under the session: the states held and the presses asked in the old one go.
void OnClientWorldReady();

// Session end: the records are cleared.
void OnDisconnect();

// What the lane has done this session, which the [dev] switch drill reads for its events. A read.
struct Counts {
    uint32_t landed = 0;      // HOST: a change of its own copy's switch, sent to every client
    uint32_t answered = 0;    // HOST: a state sent to one asker alone, for a refused ask or one that changed nothing
    uint32_t snapshot = 0;    // HOST: a state sent to a joiner at its ready edge
    uint32_t taken = 0;       // HOST: an ask that switched its copy
    uint32_t refused = 0;     // HOST: an ask refused
    uint32_t unlanded = 0;    // HOST: an ask whose body ran and left the switch as it was (a refusal too)
    uint32_t seenFull = 0;    // HOST: a switch past the bound of the states known, sent on every change instead
    uint32_t clicks = 0;      // EITHER: a click played here at a prop another player's press switched (the host's own copy for
                              // a client's ask, a client's copy for the host's state)
    uint32_t asked = 0;       // CLIENT: a press refused here and asked of the host
    uint32_t received = 0;    // CLIENT: a state of the host's received
    uint32_t held = 0;        // CLIENT: states held for a copy not bound yet
    uint32_t heldDropped = 0; // CLIENT: states past the bound of the held, dropped (said)
    uint32_t lastEid = 0;     // CLIENT: the element id the last received state named (a spotlight head's tripod)
    uint32_t checkCancelled = 0;  // CLIENT: the smoke detector's own fire check, cancelled (the first is said)
};
Counts Read();

}  // namespace coop::prop_switch_sync
