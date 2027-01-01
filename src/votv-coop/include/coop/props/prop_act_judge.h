// coop/props/prop_act_judge.h -- the steps of prop_act's judge that every verb shares, apart from the host's queue: the target
// a request names (live, held by no other slot), the reach from the sender's last-synced place, and the per-family budget of
// asks. The queue's own waits (the sender's world, its reservation) and the act's own conditions stay in
// coop/props/prop_act_host. Gameplay layer (principle 7). Game thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/props/prop_act_host.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::prop_act_judge {

// The reach a take or use is allowed beyond the target's bounds and the pose-staleness ball. A lenient bound on the
// sender's last-synced place, not its exact range: the shape of MTA's server cutoff (CGame.cpp:3113). A client's pat of an
// Omega is judged by the same reach, and a family that names its own (Family::reachUU) by that.
inline constexpr float kActReachUU = 200.0f;

// Reads the inputs of Decide that name the target, in Decide's order, and stops at the first that decides: the sender's body,
// the live target (a registered family names the element type its target is, and a state family the classes), no other slot
// holding it, the reach (to the target, or to the place its family names: Family::reachPoint). `actor` is
// the target once it is live, `dist` and `allowed` the measured and the allowed reach once the reach was asked. True when the
// request passed every one of them, and the act's own conditions are the caller's to read next.
bool ReadTarget(coop::net::Session& session, uint8_t slot, const coop::net::PropActRequestPayload& req,
                coop::prop_act_host::internal::ActInputs& in, void*& actor, float& dist, float& allowed);

// The same reach asked by itself, for a press judged by a lane of its own: whether `slot`'s body, at its last-synced
// place, reaches `actor`.
bool InReach(coop::net::Session& session, uint8_t slot, void* actor);

// One ask of `slot`'s budget for `family` (its Family::budget): false when the slot is past it, or the byte is no registered
// family's. A family whose budget is {} (burst and rate zero) charges nothing: true, by contract. A family's judge charges it
// where its own conditions say an ask costs one.
bool TakeBudget(uint8_t family, uint8_t slot);

// The slot's buckets are full again for its next occupant (the slot left); every slot's, at the session's end.
void ResetBudgetsOf(uint8_t slot);
void ResetBudgets();

}  // namespace coop::prop_act_judge
