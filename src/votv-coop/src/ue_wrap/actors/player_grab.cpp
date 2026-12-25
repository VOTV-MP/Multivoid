// ue_wrap/actors/player_grab.cpp -- see ue_wrap/actors/player_grab.h.

#include "ue_wrap/actors/player_grab.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflected_offset.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_attach.h"

#include <cstdint>

namespace ue_wrap::player_grab {
namespace {
namespace R = ue_wrap::reflection;

// A bool of the player's class: its byte and bit, resolved once per class.
struct PlayerFlag {
    const wchar_t* name;
    void* cls = nullptr;
    int32_t off = -1;
    uint8_t mask = 0;
    bool Resolve(void* c) {
        if (c == cls) return true;
        cls = nullptr;
        if (!R::FindBoolProperty(c, name, off, mask)) return false;
        cls = c;
        return true;
    }
};
PlayerFlag g_lookingAt{L"isLookingAt"};
PlayerFlag g_justDropped{L"justDropped"};
}  // namespace

bool PickUpIntoHand(void* player, void* actor) {
    if (!player || !actor || !R::IsLive(player) || !R::IsLive(actor)) return false;
    void* const cls = R::ClassOf(player);
    if (!g_lookingAt.Resolve(cls) || !g_justDropped.Resolve(cls)) return false;
    const int32_t lookOff = g_lookingAt.off, justOff = g_justDropped.off;
    const uint8_t lookMask = g_lookingAt.mask, justMask = g_justDropped.mask;
    const int32_t compOff = ue_wrap::reflected_offset::MainPlayer_grabbing_component();
    void* const root = ue_wrap::engine::RootComponentOf(actor);
    if (compOff < 0 || !root) return false;
    ParamFrame pick(R::FindDispatchFunctionCached(cls, L"pickupObjectDirect"));
    if (!pick.valid() || !pick.Set<void*>(L"actor", actor) || !pick.Set<void*>(L"component", nullptr)) return false;

    uint8_t* const base = static_cast<uint8_t*>(player);
    const bool looked = (base[lookOff] & lookMask) != 0;
    const bool justDropped = (base[justOff] & justMask) != 0;
    // The game's pickupObject returns before its grip unless the player looks at something; the asker did when it pressed.
    base[lookOff] |= lookMask;
    // grabbing_actor is written before the grip and proves nothing; the held component does.
    const bool held = Call(player, pick) && *reinterpret_cast<void**>(base + compOff) == root;
    if (!held) {
        ParamFrame drop(R::FindDispatchFunctionCached(cls, L"dropGrabObject"));
        if (drop.valid()) Call(player, drop);
    }
    // Both flags as they were: a justDropped left set would make the next tap of the use key drop nothing.
    base[lookOff] = static_cast<uint8_t>(looked ? base[lookOff] | lookMask : base[lookOff] & ~lookMask);
    base[justOff] = static_cast<uint8_t>(justDropped ? base[justOff] | justMask : base[justOff] & ~justMask);
    return held;
}

}  // namespace ue_wrap::player_grab
