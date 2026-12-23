// coop/interactables/laptop_power.h -- the base computer's power: the host's, said as a level, and followed by every
// other computer with the game's own press.
//
// A press of the computer's button does not switch it: laptop_C's ubergraph runs two latent delays and the second one
// writes isOpened. This lane follows those two nodes at the script gate, by the graph's entry numbers, on every peer,
// and says the level they give: whether a chain is in flight and what the computer is on its way to. The host sends
// its level to every client when it changes and to a joiner at its world-ready. A client compares its own computer
// with it on edges (a level from the host, the end of a delay of its own, a change of its wall power) and, settled on
// the other value, presses its own button. A player's own press on a client is coop/interactables/laptop_power_intent's.
// Game thread throughout.

#pragma once

#include "coop/session/disconnect_edge.h"
#include "ue_wrap/devices/laptop.h"

#include <cstdint>

namespace coop::net {
class Session;
struct LaptopPowerStatePayload;
}  // namespace coop::net

namespace coop::laptop_power {

// actionOptionIndex's power button.
inline constexpr uint8_t kPowerAction = 8;

// The entries of ExecuteUbergraph_laptop the lane follows.
inline constexpr int32_t kEntryFirstResume  = 15;    // the first delay ended
inline constexpr int32_t kEntrySecondResume = 315;   // the second delay ended: isOpened is written
inline constexpr int32_t kEntryAutoPress    = 769;   // BeginPlay's Delay: the game's own press (beginplayTurnOn)
inline constexpr int32_t kEntryPress        = 2079;  // actionOptionIndex
inline constexpr int32_t kEntryPowerChanged = 5925;  // the wall power changed
inline constexpr int32_t kEntryHit          = 10135;  // pcHit: the game's hit on the computer

// chain: 0 none, 1 in flight. target: 0 or 1, the value isOpened will hold once the pending chain has written it with
// the power holding (settled: isOpened itself); kTargetUnknown when both nodes are pending.
inline constexpr uint8_t kTargetUnknown = 2;
struct Level {
    uint8_t chain = 0;
    uint8_t target = 0;
};

// The two latent nodes of a toggle, as booleans. Pure.
class Tracker {
public:
    bool FirstPending() const { return first_; }
    bool SecondPending() const { return second_; }
    // A call of the press entry. It was accepted exactly when it set `anim`; a retrigger is the same node.
    void Press(bool animBefore, bool animAfter) { if (!animBefore && animAfter) first_ = true; }
    // The game's hit. With `anim` set it arms the first delay for a tenth of a second, also while the second one is
    // pending: that resume then only shortens the second delay, so one write of isOpened still comes, sooner.
    void Hit(bool animBefore) { if (animBefore) first_ = true; }
    // The first delay's resume, which starts the second one only with the power on.
    void FirstResume(bool powered) {
        first_ = false;
        if (powered) second_ = true;
    }
    void SecondResume() { second_ = false; }
    bool InFlight() const { return first_ || second_; }

private:
    bool first_ = false;   // the first delay is pending
    bool second_ = false;  // the second delay is pending
};
Level LevelOf(const Tracker& tracker, bool powered, bool isOpened);

// How many calls the watch has seen since the process began. `calls` is every call of the graph, the others the
// followed entries; `armed` the presses that armed the first node.
struct Counts {
    uint64_t calls = 0;
    uint32_t press = 0, armed = 0, firstResume = 0, secondResume = 0, powerChanged = 0, autoPress = 0, hit = 0;
};

// This session's half of the lane as it stands, for a drill. Cleared at both disconnect edges.
struct SessionState {
    bool     hostKnown = false;       // CLIENT: a level from the host has arrived
    bool     comparePending = false;  // CLIENT: an edge's comparison has not run yet
    Level    first;                   // CLIENT: the first level that arrived
    uint32_t presses = 0;             // CLIENT: the presses of this lane that started a chain
    uint32_t shortened = 0;           // CLIENT: those of them it shortened
    uint32_t sent = 0;                // HOST: the levels the session took, one for each client
};

struct View {
    bool watching = false;                    // the watch is live
    bool computer = false;                    // the placed computer was read into `power`
    ue_wrap::laptop::PowerState power;
    Tracker tracker;                          // the placed computer's; clear while the lane has followed none of it
    Level level;
    Counts counts;
    SessionState session;
};
// The placed computer as the lane holds it now. Game thread.
View Read();

// Keep the session and register the watch. Idempotent: one attempt, its outcome said once. Game thread.
void Install(coop::net::Session* session);

// The watch is live. While it is not, nothing is sent, refused or pressed.
bool Watching();

// Whether `computer`'s chain is in flight, by the tracker.
bool InFlight(void* computer);

// Whether this lane's own press on a client is running, which the press gate lets pass.
bool Applying();

// HOST: the placed computer's level to one slot. False without a computer or a live watch, or when the send was
// refused.
bool SendLevelTo(coop::net::Session& session, uint8_t slot);

// HOST: the level in a joiner's connect snapshot, queued behind the wall power's state.
void QueueConnectBroadcastForSlot(int slot);

// CLIENT: the host's level from the wire, its values already checked by the dispatcher.
void OnState(const coop::net::LaptopPowerStatePayload& p);

// CLIENT: compares the computer with the host's level when an edge asked for it; the ask is kept while this client's
// own world is not announced. Once per pump tick; one bool read otherwise.
void Tick(coop::net::Session& session);

// Both edges: the last level sent, the host's level held and the pending comparison go. The tracker stays: a chain in
// flight is still in flight whatever the session does.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// The tracker's and the level's table on pinned states, run on the first call and kept. Pure; true when all passed.
bool RunSelftest();

// [dev] One followed entry, told at its POST. `entry` was read at PRE and carried by the call's depth;
// `frameEntryAtPost` is what the frame holds after the body, where a nested entry of the graph leaves its own.
struct Followed {
    int32_t entry = 0;
    int32_t frameEntryAtPost = 0;
    int     depth = 0;
    ue_wrap::laptop::PowerState before, after;
    Tracker tracker;  // after this entry
    Level level;
};
using Observer = void (*)(const Followed&);
void DevSetObserver(Observer observer);

}  // namespace coop::laptop_power
