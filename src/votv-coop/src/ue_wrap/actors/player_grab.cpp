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

bool IsSet(const uint8_t* base, const PlayerFlag& f) { return (base[f.off] & f.mask) != 0; }
void Put(uint8_t* base, const PlayerFlag& f, bool on) {
    base[f.off] = static_cast<uint8_t>(on ? base[f.off] | f.mask : base[f.off] & ~f.mask);
}
}  // namespace

LookScope::LookScope(void* player) {
    if (!player || !R::IsLive(player)) return;
    void* const cls = R::ClassOf(player);
    if (!g_lookingAt.Resolve(cls) || !g_justDropped.Resolve(cls)) return;
    base_ = static_cast<uint8_t*>(player);
    looked_ = IsSet(base_, g_lookingAt);
    justDropped_ = IsSet(base_, g_justDropped);
    Put(base_, g_lookingAt, true);
}

LookScope::~LookScope() {
    if (!base_) return;
    Put(base_, g_lookingAt, looked_);
    Put(base_, g_justDropped, justDropped_);
}

bool Grips(void* player, void* actor) {
    if (!player || !actor || !R::IsLive(player) || !R::IsLive(actor)) return false;
    const int32_t compOff = ue_wrap::reflected_offset::MainPlayer_grabbing_component();
    void* const root = ue_wrap::engine::RootComponentOf(actor);
    return compOff >= 0 && root && *reinterpret_cast<void**>(static_cast<uint8_t*>(player) + compOff) == root;
}

bool PickUpIntoHand(void* player, void* actor) {
    if (!player || !actor || !R::IsLive(player) || !R::IsLive(actor)) return false;
    void* const cls = R::ClassOf(player);
    ParamFrame pick(R::FindDispatchFunctionCached(cls, L"pickupObjectDirect"));
    if (!pick.valid() || !pick.Set<void*>(L"actor", actor) || !pick.Set<void*>(L"component", nullptr)) return false;

    const LookScope look(player);
    if (!look.ok()) return false;
    const bool held = Call(player, pick) && Grips(player, actor);
    if (!held) {
        ParamFrame drop(R::FindDispatchFunctionCached(cls, L"dropGrabObject"));
        if (drop.valid()) Call(player, drop);
    }
    return held;
}

}  // namespace ue_wrap::player_grab
