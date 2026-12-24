// coop/player/firm_ground.h -- THE PLACE A GUEST CLAIMS, ASKED OF THE HOST'S OWN WORLD. A guest's /tphere puts a player
// where the guest's pose says the guest is, and a changed client can say under the world, high in the air or inside a
// wall. So the host judges the place before it sends anyone there and puts the player on the floor it found, never at
// the claimed height. The rule asks, in this order: the caller's seat, the visited maps' line, then lets a standing body
// down at the claim (ue_wrap::trace::CapsuleDrop) as far as kBelowCm under its feet: one that starts in a solid is inside
// something, one that meets nothing is in the air, and what it comes to rest on is the floor, a loose prop and a
// creature too. A body and not a line: beside a step or a ridge a line finds a floor no body fits on. Only a guest's
// bring asks it, once per accepted command.

#pragma once

#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::firm_ground {

enum class Refusal : uint8_t { None, Seated, OtherMap, Untraced, InAir, Inside };

// How far under the feet the body is let down: a jump, a step and a ladder's foot pass, and the player is put on the floor
// below them.
constexpr float kBelowCm = 300.f;

// The bodies of the remote players, which hold no claim up: fills `out`, which has room for players::kMaxPeers, and answers
// how many. Game thread.
int32_t PlayerBodies(void** out);

// The log's words for a refusal.
const char* Why(Refusal r);

// What became of a body let down.
struct Drop {
    bool  asked = false;   // the world could be asked
    bool  inside = false;  // it started inside a solid
    bool  landed = false;
    float fellCm = 0.f;    // before it came to rest
};
// A capsule `halfCm` tall to each side of `centre`, let down by `downCm`.
using DropFn = Drop (*)(void* ctx, const ue_wrap::FVector& centre, float halfCm, float downCm);

// The rule over any world. `halfCm` is the claiming capsule's half height, `standHalfCm` that of the player to be put
// down. On None `*stand` is the floor found plus `standHalfCm`. `floorZ`, when given, takes the floor's
// height and keeps its value when the body came to rest on none. Touches no state.
Refusal Judge(bool callerSeated, const ue_wrap::FVector& centre, float halfCm, float standHalfCm, DropFn drop, void* ctx,
              ue_wrap::FVector* stand, float* floorZ = nullptr);

// Judge over the host's own world, for the claim `centre` of the player at `callerSlot`: its capsule, the smaller one
// while it is crouched. -1 asks of a place nobody claims, with the host's own capsule ([dev] coop/dev/helper_drill).
// `met`, when given, takes what the body met. Game thread.
Refusal FirmGround(int callerSlot, bool callerSeated, const ue_wrap::FVector& centre, ue_wrap::FVector* stand,
                   float* floorZ = nullptr, ue_wrap::trace::Hit* met = nullptr);

}  // namespace coop::firm_ground
