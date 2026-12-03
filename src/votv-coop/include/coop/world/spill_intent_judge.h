// coop/world/spill_intent_judge.h -- what the host rules on a client's spill intent before it makes anything. See
// coop/world/spill_sync.h.
//
// An intent names a decal class and a place. The ruling is the host's alone: the class must be a row of the lane's table, the
// place within reach of the sender's body, and a mark (blood, a poo's splat) within the mark bound; a wipe asks the host to take
// its own spill away. The ruling reads and spends budgets only: it makes and destroys nothing.

#pragma once

#include "ue_wrap/core/types.h"

#include <string>

namespace coop::net {
struct SpillPayload;
}

namespace coop::spill_sync {

constexpr float kReachCm = 1500.f;   // a client's spill from its body: a cup tipped or thrown near it
constexpr float kGone = -1.f;        // a payload's process: the spill was wiped away (state) or taken (intent)

enum class Kind { Other, Blood, Poo };
// A blood drop or a poo's splat: a mark with no splash. The class name compares without case, as the table does.
Kind KindOf(const std::wstring& cls);

struct IntentRuling {
    const char* refusal = nullptr;   // set: the intent is refused, said with this reason
    bool wipe = false;               // no refusal and a wipe: the host's own spill within reach goes
    bool inReach = false;
    Kind kind = Kind::Other;
};

// HOST: the ruling on `p`, sent by `slot` whose body stands at `by`; `cls` is the class name `p` carries. Game thread.
IntentRuling JudgeIntent(int slot, const coop::net::SpillPayload& p, const std::wstring& cls, const ue_wrap::FVector& by);

}  // namespace coop::spill_sync
