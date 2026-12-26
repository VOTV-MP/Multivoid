// coop/dev/end_red.h -- [dev] mutes the handlers of the ends the engine tells the creature, trash, owner-entity and hook
// lanes and a prop element's (coop/props/prop_end). The end_red row's deaf mutes all of them for a whole run; the end
// drill mutes one of them, for one actor or for every one, in its own process, for a control whose check must see the
// fault. The row's late, ghost and props each switch off one part of a prop's end. Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::end_red {

enum class Red : uint8_t {
    Npc,           // the creature lane's handler does nothing
    NpcStillOurs,  // the creature lane retires without its "still ours" test; the row's deaf does not arm it
    Prop,          // prop_end's handler and the trash channel's do nothing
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
// Arm `red` for every actor. Clear disarms it with the rest. Game thread.
void SetAll(Red red);
void Clear();

// The row's late: a due scan of dead elements skips the drain it does first. Its ghost: the trash channel's land commit
// skips its test for a pile that ended inside the window. Game thread.
bool Late();
bool Ghost();

// The row's props: prop_end's handler does nothing, for every prop, for the whole run. The trash channel's handler and
// the other lanes' stand. Game thread.
bool Props();

}  // namespace coop::dev::end_red
