// coop/dev/window_drill_hand.cpp -- see coop/dev/window_drill_hand.h.

#include "coop/dev/window_drill_hand.h"

#include "coop/interactables/window_draw_stream.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/window_canvas.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::dev::window_drill {
namespace {
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace WC = ue_wrap::window_canvas;
namespace WS = coop::window_draw_stream;
}  // namespace

// The window's own dirtify, called as its timer calls it.
bool CallDirtify() {
    void* const win = WS::Window();
    void* const fn = win ? R::FindFunction(R::ClassOf(win), L"dirtify") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(win, f);
}

// A point on the glass, `dx` centimetres along the window's own right.
bool GlassPoint(float dx, ue_wrap::FVector& out) {
    void* const win = WS::Window();
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!win || !E::TryGetActorLocation(win, at) || !E::TryGetActorRotation(win, rot)) return false;
    const float yaw = rot.Yaw * 3.14159265f / 180.f;
    out = ue_wrap::FVector{at.X + dx * std::cos(yaw), at.Y + dx * std::sin(yaw), at.Z};
    return true;
}

// A sponge made and picked up as a player's own pickup does. The pickup DESTROYS the spawned actor and the hand slot's equip makes
// a new one (the hand item, `holding_actor`), so the spawned pointer is dead from here: HeldSponge finds the hand's.
const char* PickUpSponge() {
    void* const player = coop::players::Registry::Get().Local();
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_sponge.prop_sponge_C");
    ue_wrap::FVector at{};
    if (!player || !cls || !E::TryGetActorLocation(player, at)) return "the sponge class did not load or the player's place is unread";
    void* const sponge = E::SpawnActor(cls, {at.X, at.Y, at.Z + 60.f});
    bool collected = false;
    if (!sponge || !E::CallMainPlayerHoldObject(player, sponge, collected) || !collected)
        return "this client's own sponge could not be spawned and held";
    return nullptr;
}

// The sponge in the local hand, with water in it (the window's own verb needs `power` above 0); null while the hand's item is not made.
void* HeldSponge() {
    void* const player = coop::players::Registry::Get().Local();
    void* found[8];
    const int32_t n = player ? ue_wrap::world_instances::Find(L"prop_sponge_C", found, 8) : 0;
    for (int32_t i = 0; i < n; ++i) {
        if (!WC::HoldsActor(player, found[i])) continue;
        const int32_t power = R::FindPropertyOffset(R::ClassOf(found[i]), L"power");
        if (power < 0) return nullptr;
        const float one = 1.f;
        std::memcpy(static_cast<uint8_t*>(found[i]) + power, &one, sizeof(one));
        return found[i];
    }
    return nullptr;
}

// The window's cleanAtPoint(sponge, point). No game code calls it: a held sponge's use runs cleanOnHit, whose cleanball flies from the
// camera and calls cleanPhys with a face-indexed physics hit, which needs the player placed and aimed at the glass. It is kept because
// the arm tests the draw (the sponge's own brush through K2_DrawMaterial from the window's frame, which the hook reads), not the aim.
bool CleanAt(void* sponge, const ue_wrap::FVector& at) {
    void* const win = WS::Window();
    void* const fn = win ? R::FindFunction(R::ClassOf(win), L"cleanAtPoint") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"sponge", sponge) && f.SetRaw(L"Location", &at, sizeof(at)) && ue_wrap::Call(win, f);
}

// HOST, dab_held: a world-ready client's body, as this host last streamed it, stands within reachCm of the window's bounds.
bool ClientInReach(coop::net::Session& s, float reachCm) {
    void* const win = WS::Window();
    ue_wrap::FVector centre{}, extent{};
    if (!win || !E::GetActorBounds(win, true, centre, extent)) return false;
    const auto out = [](float d, float half) { return (std::max)(std::fabs(d) - half, 0.f); };
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        if (!s.IsSlotWorldReady(slot)) continue;
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
        ue_wrap::FVector at{};
        if (!rp || !rp->valid() || !rp->TryGetStreamedLocation(at)) continue;
        const float dx = out(at.X - centre.X, extent.X), dy = out(at.Y - centre.Y, extent.Y), dz = out(at.Z - centre.Z, extent.Z);
        if (std::sqrt(dx * dx + dy * dy + dz * dz) <= reachCm) return true;
    }
    return false;
}

}  // namespace coop::dev::window_drill
