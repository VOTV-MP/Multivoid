// coop/dev/nameplate_stage.h -- [dev] the stand a plate drill puts the host on: beside one client, looking at it, so that
// client's plate is in view. A plate is gone past 40 m, and a joining client stands far from a host that loaded a save. The host
// is put there the way the director puts a walker beside a peer (peer_stand.h): a place the NavMesh holds, clear of the body,
// taken through the game's own teleport, facing the puppet. The event is the host standing within 150 cm of that stand. Game
// thread, the host.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace coop::dev::nameplate_stage {

struct Move {
    bool             sent = false;   // the host was sent to its stand
    ue_wrap::FVector stand{};        // that stand: the capsule's centre
};

enum class State { Going, Stood, Invalid };

// One tick of the move to the stand beside the client of `slot`. `sinceMs` is when the move began and `nowMs` the time now: no
// stand, a refused teleport or 60 s passing is Invalid, the reason in `why`. `logTag` heads the line that says the host was
// sent, and `tick` stands in it.
State Step(Move& move, int slot, uint64_t sinceMs, uint64_t nowMs, const char* logTag, uint64_t tick, char* why, size_t whyLen);

}  // namespace coop::dev::nameplate_stage
