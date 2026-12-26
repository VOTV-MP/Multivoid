// coop/dev/end_red.h -- [dev] mutes the handlers of the ends the engine tells the creature, trash, owner-entity and hook
// lanes. The end_red row mutes all of them for a whole run; the end drill mutes one of them for one actor in its own
// process, for a control whose check must see the fault. Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::end_red {

enum class Red : uint8_t {
    Npc,           // the creature lane's handler does nothing
    NpcStillOurs,  // the creature lane retires without its "still ours" test; the row's deaf does not arm it
    Prop,          // the trash channel's handler does nothing
    Eyer,          // the owner-entity lane's handler does nothing
    Hook,          // the hook lane's handler does nothing
    kCount,
};

// Whether anything is armed: a latched row read and one flag, for the handlers to ask first. Game thread.
bool Armed();

// Whether `red` is armed for `actor`: by the row (end_red=deaf, every actor) or by Set. Game thread.
bool Is(Red red, const void* actor);

// Arm `red` for this one actor in this process; a null actor disarms it. Clear disarms all. Game thread.
void Set(Red red, const void* actor);
void Clear();

}  // namespace coop::dev::end_red
