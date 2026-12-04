// coop/props/prop_verb_sync.h -- the prop verb lane: a verb a client does to a prop whose state lives in the prop itself
// (a flag, a count, a fill) is the host's, family by family.
//
// Each family is a few prop classes whose verbs a client's copy would otherwise run alone: the treasure chest (its key,
// its lid, its gold) and the bee box (its bees, its honey). A client's verb is refused where it enters and asked of the
// host (PropVerbAsk), which judges it as the project's intent shape does (a per-sender queue, the sender's reach, a body
// that has taken a pose, a living sender) and runs it on its own copy. A verb that hands an item across is two-phase, as
// the butter churn's pour and take are: the host reserves the prop for the asker and grants (PropVerbState.granted), the
// asker's copy runs its own body (the bees or the jar leave its hand) and answers what came of it, and only then does the
// host change the prop and spend the held item. Every change goes to every client (PropVerbState), whose copy writes the
// host's state; a joiner gets every prop of every family at its ready edge. Game thread.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct PropVerbStatePayload;
struct PropVerbAskPayload;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::prop_verb_sync {

// Keep the session, declare the fields the families own and register their watches. Idempotent.
void Install(coop::net::Session* session);

// Settles the watches; on the host serves each sender's queued asks; on a client sends an answer whose first send
// failed. Per frame.
void Tick();

// HOST, at a joiner's world-ready edge: every prop of every family, to that slot.
void SendJoinSnapshotForSlot(int slot);

// HOST: a client's ask, its length checked by the dispatcher. A verb is queued and Tick judges it; a holder's answer to a
// grant is judged here at once.
void OnAsk(int senderSlot, const coop::net::PropVerbAskPayload& p);

// CLIENT, the dispatcher: whether the host's state is well formed for its kind's family (its flags, grant and value).
bool WellFormed(const coop::net::PropVerbStatePayload& p);

// CLIENT: the host's state, its length and form checked by the dispatcher.
void OnState(const coop::net::PropVerbStatePayload& p);

// CLIENT (coop/props/remote_prop): a prop copy was bound to element id `eid`; a state held for it is applied.
void OnBound(uint32_t eid, void* actor);

// CLIENT: an event cue of a family's (the car keys' alarm), as the host sent it; true when it was one.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: a peer left: what it held reserved is released.
void OnPeerLeft(uint8_t slot);

// CLIENT: the world changed under the session: the states held go.
void OnClientWorldReady();

// Session end.
void OnDisconnect();

// Why the host refused an ask: each reason is counted on its own (Counts::refusedBy).
enum class Why : uint8_t {
    NotWorldReady, QueueFull, BadOp, Dead, NoProp, OutOfReach, NoTarget, NotNow, NoItem, Reserved, NotHolder, kCount
};

// What this peer has done this session, which the [dev] prop verb drill reads for its events. A read.
struct Counts {
    // HOST
    uint32_t ran = 0;        // a client's one-phase verb run on the host's copy (a chest's open or gold)
    uint32_t granted = 0;    // a two-phase verb reserved and granted
    uint32_t confirmed = 0;  // a grant answered done: the prop changed and the item spent
    uint32_t released = 0;   // a grant answered not done: the reservation released
    uint32_t changes = 0;    // a prop's change sent to every client
    uint32_t refused = 0;
    uint32_t refusedBy[static_cast<int>(Why::kCount)] = {};
    uint32_t answered = 0;   // a state sent to one asker for a refusal
    uint32_t cues = 0;       // a use_deny cue played for an asker
    // CLIENT
    uint32_t asked = 0;        // an ask sent
    uint32_t received = 0;     // a state of the host's received
    uint32_t gateRan = 0;      // a verb ran on this copy with the gate off (a red arm)
    uint32_t refusedHere = 0;  // a key's touch or a hive's roll refused on this copy
    uint32_t held = 0;         // states held for a copy not bound yet
    uint32_t heldDropped = 0;  // states past the bound of the held, dropped (said)
    uint32_t grantsRun = 0;    // a grant whose body ran here
    uint32_t grantsHeld = 0;   // a grant kept unrun while the rig holds grants
};
Counts Read();

// The rig's seams (the [dev] prop verb drill). Seed: the host writes a prop's state (its family's flags and value, as a
// client's copy takes them) and sends it to every client; false for a prop of no family, or off the host. ForgeAsk: the
// client sends `op` for `prop` as no press of the game would. HoldGrants: the client keeps each grant it receives unrun
// and unanswered, so the host's reservation stays open while the rig asks again; off, the kept grants run in order.
namespace dev {
bool Seed(void* prop, uint8_t flags, int32_t value);
bool ForgeAsk(void* prop, uint8_t op);
void HoldGrants(bool on);
}  // namespace dev

}  // namespace coop::prop_verb_sync
