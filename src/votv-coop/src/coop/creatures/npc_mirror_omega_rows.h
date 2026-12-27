// coop/creatures/npc_mirror_omega_rows.h -- the entries a kerfur Omega's copy runs, one list per class of the family
// that owns an event graph; a class below one with no graph of its own runs its parent's by its parent's list. Src-local,
// included by npc_mirror_families.cpp alone, whose head says what an entry is.

#pragma once

#include <cstdint>

namespace coop::npc_mirror_brain {

// kerfurOmega_C, and every skin that owns no graph. Refused with the rest: BeginPlay (the set-up makes what of it a
// copy shows), the tick, the overlaps, the murder mode, every move and every timer's body, and ReceiveDestroyed (the
// row's onEnd does what of it a copy needs). The tick's pose of the hands is coop/creatures/kerfur_held's per frame.
inline constexpr int32_t kOmega[] = {
    // A footfall and the footfall after it.
    34864, 33768,
    // The meow.
    34747,
    // actionName: the guest's own pat, equipment and take-the-object. The six orders are taken before it
    // (coop/creatures/kerfur_command_seat).
    20350,
    // The pat's notify and end. The end calls `move`, which is refused, and clears `animation`.
    7114, 7888,
    // The reset of `meow` 0.15 s on: without it a guest's pats would add up to the ragdoll and its five explosions.
    2895,
    // playerUsedOn. Not settingsApplied: it reads no setting, only makes the material anew, without the glow.
    35214,
    // The hand's timeline.
    31528, 36371, 36376,
    // Bind, end and drop of the object held: coop/creatures/kerfur_held runs the first two for what the host's kerfur
    // holds, and the guest's own "take the object", on its copy alone, all three.
    35025, 33582, 33180,
};

// kerfurOmega_mynet_C: its step.
inline constexpr int32_t kOmegaMynet[] = {25};

// kerfurOmega_asmodena_C: playerUsedOn, through which the put-on replay goes.
inline constexpr int32_t kOmegaAsmodena[] = {2049};

// kerfurOmega_col_gamer_C: its tick. The parent's tick it calls (26738) is refused.
inline constexpr int32_t kOmegaColGamer[] = {10};

}  // namespace coop::npc_mirror_brain
