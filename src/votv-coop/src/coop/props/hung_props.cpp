// coop/props/hung_props.cpp -- see coop/props/hung_props.h.

#include "coop/props/hung_props.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/roster.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_wire_parity.h"
#include "coop/session/world_load_episode.h"
#include "ue_wrap/actors/nail.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace coop::hung_props {
namespace {

namespace PD = coop::prop_drive_host;
namespace NL = ue_wrap::nail;

constexpr float    kSamePlaceCm = 1.f;     // a prop farther than this from where it was fixed was moved since: it hangs no more
constexpr uint64_t kOweMs       = 60000;   // a row still not opened after this long is given up: the prop has no id or is held

constexpr long long kSettleMs  = 20000;    // CLIENT: an End this long after the load settled is no longer the join's
constexpr uint64_t  kWatchMs   = 45000;    // CLIENT: how long a hanging copy is looked after
constexpr float     kSunkCm    = 1.f;      // CLIENT: lower than this under its pose, a copy fell
constexpr float     kAsideCm   = 5.f;      // CLIENT: farther aside than this, something pushed it: that is not a fall
constexpr int       kPutBackMax = 5;

struct Watched {
    ue_wrap::CachedObjRef ref;
    ue_wrap::FVector      at{};
    ue_wrap::FRotator     rot{};
    uint64_t              sinceMs = 0;
    int                   putBack = 0;
};
std::vector<Watched> g_watched;

struct Fixed {
    ue_wrap::CachedObjRef ref;
    ue_wrap::FVector      at{};
};
std::vector<Fixed> g_fixed;

struct Owed {
    ue_wrap::CachedObjRef ref;
    uint64_t              sinceMs;
    const char*           why;   // a literal
};
std::vector<Owed> g_owed;

void Owe(void* actor, const char* why) {
    for (const Owed& o : g_owed)
        if (o.ref.Get() == actor) return;
    Owed o{{}, ::GetTickCount64(), why};
    o.ref.Set(actor);
    g_owed.push_back(o);
}

// A frozen or static prop stays where it is on every copy by its flags alone.
bool Follows(void* actor) {
    return actor && ue_wrap::prop::IsDescendantOfProp(actor) && coop::prop_wire_parity::FlagBitsOf(actor) == 0;
}

void OweEnds(void* nail, bool pairsOnly, const char* why) {
    void* a = nullptr;
    void* b = nullptr;
    if (!NL::EndActors(nail, a, b)) return;
    if (pairsOnly && !(a && b && ue_wrap::prop::IsDescendantOfProp(a) && ue_wrap::prop::IsDescendantOfProp(b))) return;
    if (Follows(a)) Owe(a, why);
    if (b != a && Follows(b)) Owe(b, why);
}

void OweNailed(void*, void* nail) { OweEnds(nail, /*pairsOnly=*/true, "pinned, for a joiner"); }

}  // namespace

bool Enabled() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::hung_off);
    return !off;
}

void NoteFixed(void* actor) {
    UE_ASSERT_GAME_THREAD("hung_props::NoteFixed");
    ue_wrap::FVector at{};
    if (!Enabled() || !Follows(actor) || !ue_wrap::engine::TryGetActorLocation(actor, at)) return;
    g_fixed.erase(std::remove_if(g_fixed.begin(), g_fixed.end(),
                                 [actor](const Fixed& f) { void* a = f.ref.Get(); return !a || a == actor; }),
                  g_fixed.end());
    Fixed f;
    f.ref.Set(actor);
    f.at = at;
    g_fixed.push_back(f);
    UE_LOGI("hung_props: fixed in place at (%.1f, %.1f, %.1f) -- %zu hang", at.X, at.Y, at.Z, g_fixed.size());
}

void OnNailed(void* nail) {
    if (Enabled() && nail && coop::roster::LocalIsHost()) OweEnds(nail, /*pairsOnly=*/false, "pinned");
}

void OnPeerWorldReady() {
    UE_ASSERT_GAME_THREAD("hung_props::OnPeerWorldReady");
    if (!Enabled()) return;
    const size_t before = g_owed.size();
    g_fixed.erase(std::remove_if(g_fixed.begin(), g_fixed.end(), [](const Fixed& f) {
        void* const a = f.ref.Get();
        ue_wrap::FVector at{};
        if (!a || !ue_wrap::engine::TryGetActorLocation(a, at)) return true;
        const float dx = at.X - f.at.X, dy = at.Y - f.at.Y, dz = at.Z - f.at.Z;
        if (dx * dx + dy * dy + dz * dz > kSamePlaceCm * kSamePlaceCm || !Follows(a)) return true;
        Owe(a, "fixed, for a joiner");
        return false;
    }), g_fixed.end());
    NL::ForEachLiveNail(&OweNailed, nullptr);
    if (g_owed.size() > before)
        UE_LOGI("hung_props: a joiner's world is up: %zu hanging prop(s) followed again", g_owed.size() - before);
}

void Tick() {
    if (g_owed.empty()) return;
    const uint64_t now = ::GetTickCount64();
    for (size_t i = 0; i < g_owed.size();) {
        void* const actor = g_owed[i].ref.Get();
        const bool done = !actor || now - g_owed[i].sinceMs > kOweMs || PD::IsDriven(actor);
        if (!done) {
            // No id yet, in a hand (its release speaks for it) or no room under the cap: the next tick asks again.
            if (coop::prop_element_tracker::GetPropElementIdForActor(actor) == coop::element::kInvalidId ||
                PD::InAHand(actor) || !PD::JoinSlotFree() || !PD::Coast(actor, g_owed[i].why)) {
                ++i;
                continue;
            }
        }
        g_owed.erase(g_owed.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void NoteEnd(void* actor, uint8_t physFlags, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    namespace WL = coop::world_load_episode;
    if (!Enabled() || !actor) return;
    std::erase_if(g_watched, [actor](const Watched& w) { return w.ref.Get() == actor; });
    if (!coop::prop_wire_parity::HangsAtEdge(physFlags)) return;
    if (WL::HasQuiesced() && !WL::InReconcileWindow() && WL::MsSinceQuiesced() > kSettleMs) return;
    Watched w;
    w.ref.Set(actor);
    w.at = at;
    w.rot = rot;
    w.sinceMs = ::GetTickCount64();
    g_watched.push_back(w);
}

void TickClient() {
    if (g_watched.empty()) return;
    const uint64_t now = ::GetTickCount64();
    std::erase_if(g_watched, [now](Watched& w) {
        void* const actor = w.ref.Get();
        ue_wrap::FVector at{};
        if (!actor || now - w.sinceMs > kWatchMs || PD::InAHand(actor) || coop::prop_drive_stream::IsParked(actor) ||
            !ue_wrap::engine::TryGetActorLocation(actor, at))
            return true;
        const float dx = at.X - w.at.X, dy = at.Y - w.at.Y;
        if (w.at.Z - at.Z <= kSunkCm) return false;
        if (dx * dx + dy * dy > kAsideCm * kAsideCm || ++w.putBack > kPutBackMax) return true;
        ue_wrap::engine::SetActorLocation(actor, w.at);
        ue_wrap::engine::SetActorRotation(actor, w.rot);
        void* const mesh = ue_wrap::prop::GetStaticMesh(actor);
        ue_wrap::engine::SetComponentLinearVelocity(mesh, 0.f, 0.f, 0.f);
        ue_wrap::engine::SetComponentAngularVelocity(mesh, 0.f, 0.f, 0.f);
        ue_wrap::engine::PutComponentToSleep(mesh);
        UE_LOGI("hung_props: CLIENT a hanging copy sank %.1f cm while the load settled -- put back (%d)", w.at.Z - at.Z, w.putBack);
        return false;
    });
}

void OnDisconnect() {
    g_owed.clear();
    g_watched.clear();
}

}  // namespace coop::hung_props
