// coop/props/prop_act_fire_ask_detail.h -- what the fire ask lane's files share: the host's per-sender queues, the budget and
// caps, the tool table, the refusal note and the writable counters (their type is public), and the host half's entry points.
// Impl-private: nothing outside coop/props includes this. The host half is in prop_act_fire_ask_host.cpp, the client half and
// the lifecycle in prop_act_fire_ask.cpp.

#pragma once

#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/props/prop_act_fire_ask.h"

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::prop_act_fire_ask::detail {

// A person lights a prop a few times a second at most, and one click is at most two intents (the lighter's attempt
// and its ignite): a sender is served four a second after a burst of four, with eight pending (the door verbs' bound).
// Source queues a player's commands and spends a tick budget on them, dropping the excess
// (reference/source-sdk-2013/src/game/server/player.cpp:103, :3392); MTA has no per-player rate on gameplay packets.
inline constexpr coop::net::IntentBudget kBudget{4.0f, 4.0f};
inline constexpr size_t kMaxPending = 8;

// The reach a sender's light is judged against: twice the default armLength, the wide lanes' reach, which
// coop/element/intent_authority pads with the prop's bounds and the puppet's lag. A tool that lights along a ray (the
// flamethrower's 250 to 800 cm, the toolgun's trace) has the longer one.
inline constexpr float kReachUU = 400.0f;
inline constexpr float kRayReachUU = 1200.0f;

// What a tool's light is made with: the game's own fuel in every igniting tool's body (the lighter, the torch, the flamethrower,
// the flare and the sauce call ignite(10); the toolgun's ignite tool holds 10 as its default).
inline constexpr float kToolFuel = 10.0f;

// The window the sender's hand must have held the tool in, measured against the intent's receive time: the shot judge's flat
// window (kHolderWindowMs, coop/shots/shot_judge.cpp), which covers the hand lane's pacing.
inline constexpr uint64_t kToolWindowMs = 2000;

// A refusal after the first is said at most this often per sender.
inline constexpr uint64_t kRefusalSayMs = 10000;

// The igniting tools: the class the hand holds (what the hand lane announces and the host's hand history keeps), whether the
// tool also calls the rocket's `attemptIgnite` (only the lighter does), and how far its light reaches.
struct Tool {
    const wchar_t* handClass;
    bool           attempts;
    float          reachUU;
};
inline constexpr Tool kTools[] = {
    {L"prop_lighter_C", true, kReachUU},
    {L"prop_torch_C", false, kReachUU},
    {L"prop_flamethrower_C", false, kRayReachUU},
    {L"prop_toolgun_C", false, kRayReachUU},   // its ignite tool (tool_ignite_C)
    {L"prop_flare_C", false, kReachUU},
    {L"prop_sauce_C", false, kReachUU},
};
inline constexpr size_t kToolCount = sizeof(kTools) / sizeof(kTools[0]);

// The verb of a light a prop's own hit made: its hit's body calls ignite on itself, so the player's light has no tool.
inline constexpr uint8_t kVerbHit = 2;

// The props whose own hit lights them, with the fuel that body passes its ignite (the party demon's addDamage: 5, read off the
// call on a client's hit on build 414's rig).
struct HitLight {
    const wchar_t* cls;
    float          fuel;
};
inline constexpr HitLight kHitLights[] = {
    {L"prop_partydemon_C", 5.0f},
};

struct Item {
    coop::net::PropIgniteIntentPayload p;
    uint64_t                           recvMs;
};

// One sender: its queued intents with their bucket, and the latch that clears with its occupant.
struct Slot {
    coop::net::IntentQueue<Item> queue;
    uint64_t                     nextSayMs = 0;
};

// The session Install stored; null before it.
coop::net::Session* SessionPtr();

// The counters (coop/props/prop_act_fire_ask.h), writable by the lane's own files.
Counters& MutCounters();

// Whether the host has said that a verb it ran on a prop's copy did not run; cleared at disconnect.
bool& NotRunSaid();

// One refusal from `slot`: the counter, and a line the first time and then at most every kRefusalSayMs.
void Refuse(uint8_t slot, Refusal r);

// Host: serve each slot's head; forget every slot's state.
void HostServe(coop::net::Session& s);
void HostReset();

}  // namespace coop::prop_act_fire_ask::detail
