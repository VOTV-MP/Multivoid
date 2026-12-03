// coop/props/butter_churn_sync.h -- the butter churn's milk, speed and butter are the host's.
//
// The churn (prop_butterchurn_C) takes a held milk carton poured on it (its playerUsedOn: the carton destroyed, its
// `milkPercent` 100), is cranked by its action 4 (its `speed` raised, its tick on), turns the milk to butter in its own
// tick, and gives the butter to the player whose action 7 takes it. Each peer ran that on its own copy, so a client's
// churn made butter on its machine alone and two players could each take one. Here every act is the host's: a client's
// crank, pour and take are refused where they enter and asked of the host (ButterChurnAsk), which judges them as the
// project's intent shape does (a per-sender queue, the sender's reach, a body that has taken a pose, a living sender).
// A pour and a take are two-phase: the host reserves the churn for the asker and grants (ButterChurnState.granted), the
// asker's copy runs its own body (the carton destroyed, the butter pocketed into its own inventory) and answers what
// came of it (poured or not, taken or returned), and only then does the host change the churn. Each change goes to
// every client, whose copy writes the host's milk and butter and replays a crank through its own action 4; the host
// announces the edge its own tick makes (the butter), and a client's copy keeps the host's milk and butter across its
// own tick. A joiner gets every churn at its ready edge. Game thread.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct ButterChurnStatePayload;
struct ButterChurnAskPayload;
}  // namespace coop::net

namespace coop::butter_churn_sync {

// Keep the session and register the watches on the churn's actions, pour and tick and on the pocket. Idempotent.
void Install(coop::net::Session* session);

// Settles the watches; on the host serves each sender's queued asks. Per frame.
void Tick();

// HOST, at a joiner's world-ready edge: every churn's state, to that slot.
void SendJoinSnapshotForSlot(int slot);

// HOST: a client's ask, its length checked by the dispatcher. Queued; Tick judges it.
void OnAsk(int senderSlot, const coop::net::ButterChurnAskPayload& p);

// CLIENT: the host's state, its length checked by the dispatcher.
void OnState(const coop::net::ButterChurnStatePayload& p);

// CLIENT (coop/props/remote_prop): a prop copy was bound to element id `eid`; a state held for it is applied.
void OnBound(uint32_t eid, void* actor);

// HOST: a peer left: what it held reserved is released.
void OnPeerLeft(uint8_t slot);

// CLIENT: the world changed under the session: the states held go.
void OnClientWorldReady();

// Session end.
void OnDisconnect();

// Why the host refused an ask: each reason is counted under its own name.
enum class Why : uint8_t {
    NotWorldReady, QueueFull, BadOp, Dead, NoProp, OutOfReach, NoTarget, NoCarton, PourFull, NoButter, Reserved, NotHolder,
    kCount
};
const char* WhyName(Why w);

// What this peer has done this session, which the [dev] churn drill reads for its events. A read.
struct Counts {
    // HOST
    uint32_t churned = 0;      // a client's crank run on its copy
    uint32_t grantedTake = 0;  // a take reserved and granted
    uint32_t grantedPour = 0;  // a pour reserved and granted
    uint32_t taken = 0;        // a take confirmed: the butter cleared
    uint32_t returned = 0;     // a take answered not taken: the butter kept
    uint32_t poured = 0;       // a pour confirmed: the milk in
    uint32_t notPoured = 0;    // a pour answered not poured
    uint32_t tickSent = 0;     // the butter edge of the host's own tick, sent to every client
    uint32_t refused = 0;
    uint32_t refusedBy[static_cast<int>(Why::kCount)] = {};
    uint32_t answered = 0;     // a state sent to one asker for a refusal
    uint32_t cues = 0;         // a use_deny cue played for an asker
    // CLIENT
    uint32_t askedByOp[8] = {};  // each op sent, by number
    uint32_t received = 0;       // a state of the host's received
    uint32_t gateRan = 0;        // the first-hand action 4 or 7 ran here with the gate off (a red arm)
    uint32_t held = 0;           // states held for a copy not bound yet
    uint32_t heldDropped = 0;    // states past the bound of the held, dropped (said)
    uint32_t pocketed = 0;       // a granted take whose butter was pocketed
    uint32_t pocketFailed = 0;   // a granted take whose butter was not
    uint32_t lastEid = 0;        // the element id the last received state named
};
Counts Read();

// The rig's seams (the [dev] churn drill). SeedMilk: the host writes a churn's milk and sends the state through the lane's
// own send, as a pour's confirmation does; false for no churn, or off the host. SendPing: a marker that rides the lane's own
// ordered stream, so its arrival says that everything sent before it has arrived -- the host sends a state naming
// PingEid(token) (no churn answers to it), a client an ask with op 0 naming it, which the host refuses and counts as BadOp.
// ForgeAsk: the client sends `op` for `churn` as no press of the game would. LiePoured: the client answers a granted pour
// "poured" whatever its copy's body did, the forged answer a host that trusts it would pour on.
namespace dev {
bool SeedMilk(void* churn, float milk);
uint32_t PingEid(uint32_t token);
bool SendPing(uint32_t token);
void LiePoured(bool on);
bool ForgeAsk(void* churn, uint8_t op);
}  // namespace dev

}  // namespace coop::butter_churn_sync
