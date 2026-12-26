// coop/creatures/creature_shove.cpp -- see coop/creatures/creature_shove.h.

#include "coop/creatures/creature_shove.h"

#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/props/prop_drive_host.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_attach.h"

#include <atomic>
#include <cstddef>
#include <vector>

namespace coop::creature_shove {
namespace {

namespace E  = ue_wrap::engine;
namespace PD = coop::prop_drive_host;
using ue_wrap::FVector;

constexpr float    kMovedCm = 3.f;          // a shoved prop that moved this far is streamed
constexpr uint64_t kShoveSettleMs = 100;    // by then the shove's force has moved what it can
constexpr size_t   kMaxShoved = 32;

std::atomic<coop::net::Session*> g_session{nullptr};

// A prop a shove may have pushed, and where it lay.
struct Shoved {
    ue_wrap::CachedObjRef prop;
    FVector               at{};
    uint64_t              atMs = 0;
};
std::vector<Shoved> g_shoved;

coop::net::Session* Running() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

float Dist2(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return x * x + y * y + z * z;
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("creature_shove::Install");
    g_session.store(session, std::memory_order_release);
    static bool s_reserved = false;
    if (s_reserved) return;
    s_reserved = true;
    g_shoved.reserve(kMaxShoved);
}

// The props the shove that just ran may have pushed, with where they lie before its force has moved them.
void Note(void* const* actors, int32_t n) {
    const uint64_t now = coop::net::NowMs();
    for (int32_t i = 0; i < n && g_shoved.size() < kMaxShoved; ++i) {
        void* const prop = actors[i];
        if (!prop || !ue_wrap::prop::IsDescendantOfProp(prop) || PD::IsDriven(prop) || PD::InAHand(prop))
            continue;
        Shoved w;
        if (!E::TryGetRootLocationRaw(prop, w.at)) continue;
        w.prop.Set(prop);
        w.atMs = now;
        g_shoved.push_back(w);
    }
}

// The shoved props that moved are streamed until they rest, as a body's push is.
void Tick() {
    UE_ASSERT_GAME_THREAD("creature_shove::Tick");
    if (g_shoved.empty()) return;
    coop::net::Session* const s = Running();
    if (!s || s->role() != coop::net::Role::Host) return;
    const uint64_t now = coop::net::NowMs();
    std::erase_if(g_shoved, [now](const Shoved& w) {
        if (now - w.atMs < kShoveSettleMs) return false;
        void* const prop = w.prop.Get();
        FVector at{};
        if (prop && E::TryGetRootLocationRaw(prop, at) && Dist2(at, w.at) > kMovedCm * kMovedCm &&
            E::IsActorRootSimulatingPhysics(prop) && !PD::CoastCapReached(prop, "an ariral's shove"))
            PD::Coast(prop, "an ariral's shove", PD::CoastCause::BodyPush);
        return true;
    });
}

void OnDisconnect() {
    UE_ASSERT_GAME_THREAD("creature_shove::OnDisconnect");
    g_shoved.clear();
}

}  // namespace coop::creature_shove
