// coop/creatures/firetank_sync.cpp -- see coop/creatures/firetank_sync.h.
//
// 0.9.0n. firetankDeploy_C: its begin play sets it on the ground below and keeps the distance in `locStart`; its tick raises
// `alpha` to 1 and moves the box down with it, then 20 s later spawnParts bears the box's parts and the Firetank.
// flamethrower_C::Activate(bNewActive), when that differs from `isActive`: sets it, its own tick, `eff_flamethrower` and
// `loop`, and plays `fire`. The tick calls ignite on what the flame reaches, every frame.

#include "coop/creatures/firetank_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace coop::firetank_sync {
namespace {

namespace EL = coop::element;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowActivate, "creatures.firetank_sync", L"flamethrower_C", L"Activate", Declared);
constexpr int kTagActivate = 0x46544E4B;  // 'FTNK'

constexpr const wchar_t* kTank = L"firetank_C";
constexpr const wchar_t* kBox  = L"firetankDeploy_C";
constexpr float    kMaxFallCm      = 200000.f;  // past the height of any drop
constexpr uint64_t kIgnitePeriodMs = 1000;

std::atomic<N::Session*> g_session{nullptr};
bool     g_wasOn = false;   // HOST: the flame ahead of the Activate now running
uint64_t g_ignitedAt[coop::players::kMaxPeers] = {};

// [dev] The drill's red arms, each on the host.
bool Red(const char* arm) {
    static const std::string s_red = coop::config::ResolveEnum(::coop::config_registry::rows::firetank_red);
    return s_red == arm;
}

N::Session* AsRole(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->role() == role ? s : nullptr;
}

bool IsClass(void* actor, const wchar_t* name) { return actor && R::NameEquals(R::NameOf(R::ClassOf(actor)), name); }

// The Firetank's flame, or null: set by its begin play.
void* FlameOf(void* tank) {
    static R::InstanceOffset sFlame{L"flamethrowerComponent"};
    const int32_t off = sFlame.Of(tank);
    if (off < 0) return nullptr;
    void* const flame = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(tank) + off);
    return flame && R::IsLive(flame) ? flame : nullptr;
}

bool IsOn(void* flame) {
    static int32_t s_off = -1;
    static uint8_t s_mask = 0;
    if (!flame || (s_off < 0 && (!R::FindBoolProperty(R::ClassOf(flame), L"isActive", s_off, s_mask) || s_off < 0)))
        return false;
    return (static_cast<const uint8_t*>(flame)[s_off] & s_mask) != 0;
}

// CLIENT: the game's own switch, then the tick off again, so the copy shows, sounds and burns nobody.
void Show(void* tank, bool on) {
    void* const flame = FlameOf(tank);
    ue_wrap::ParamFrame f(flame ? R::FindDispatchFunctionCached(R::ClassOf(flame), L"Activate") : nullptr);
    if (!f.valid() || !f.Set<bool>(L"bNewActive", on) || !ue_wrap::Call(flame, f)) {
        static bool s_said = false;
        if (!s_said) UE_LOGW("firetank_sync: a copy's flame was not switched (flame=%d) -- said once", flame ? 1 : 0);
        s_said = true;
    }
    if (flame) ue_wrap::engine::SetActorTickEnabled(flame, false);
}

sg::Verdict OnActivatePre(const sg::Call& call) {
    g_wasOn = AsRole(N::Role::Host) && IsOn(call.object);
    return sg::Verdict::Run;
}

void OnActivatePost(const sg::Call& call) {
    N::Session* const s = AsRole(N::Role::Host);
    const bool on = IsOn(call.object);
    if (!s || !s->connected() || on == g_wasOn || Red("flame")) return;
    static std::vector<EL::WorldActor*> s_actors;
    EL::WaMirrors().Snapshot(s_actors);
    for (EL::WorldActor* el : s_actors) {
        void* const tank = el ? el->GetActor() : nullptr;
        if (!tank || !el->HoldsLive(tank) || !IsClass(tank, kTank) || FlameOf(tank) != call.object) continue;
        N::EventCuePayload p{};
        p.cueId = kCueFlame;
        p.x = static_cast<float>(el->GetId());
        p.y = on ? 1.f : 0.f;
        s->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
        return;
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_asked = false;
    if (s_asked) return;
    s_asked = true;
    if (!sg::WatchName(kRowActivate, kTagActivate, &OnActivatePre, &OnActivatePost))
        UE_LOGE("firetank_sync: the gate refused the watch on a flamethrower's Activate -- a guest sees no flame");
}

void EnrolStanding() {
    if (!AsRole(N::Role::Host) || Red("walk")) return;
    void* found[16];
    const int32_t n = ue_wrap::world_instances::Find(kTank, found, 16);
    for (int32_t i = 0; i < n; ++i)
        if (found[i] && R::IsLive(found[i])) coop::world_actor_sync::HostEnroll(found[i]);  // one that has an element keeps it
}

uint8_t ReadBirth(void* actor, uint8_t* out) {
    if (IsClass(actor, kTank)) {
        out[0] = !Red("birth") && IsOn(FlameOf(actor)) ? 1 : 0;
        return 1;
    }
    if (!IsClass(actor, kBox) || Red("birth")) return 0;
    static R::InstanceOffset sStart{L"locStart"}, sAlpha{L"alpha"};
    const int32_t start = sStart.Of(actor), alpha = sAlpha.Of(actor);
    if (start < 0 || alpha < 0) return 0;
    const uint8_t* const base = static_cast<const uint8_t*>(actor);
    std::memcpy(out, base + start + offsetof(ue_wrap::FVector, Z), sizeof(float));
    std::memcpy(out + sizeof(float), base + alpha, sizeof(float));
    return static_cast<uint8_t>(kBirthMax);
}

void OnMirrorMaterialized(void* actor, const uint8_t* birth, uint8_t len) {
    if (IsClass(actor, kTank)) {
        // A guest's own blow lands on the copy alone, and would break its gas tanks into props of the guest's own.
        static int32_t s_off = -1;
        static uint8_t s_mask = 0;
        if (s_off >= 0 || (R::FindBoolProperty(R::ClassOf(actor), L"disableDamage", s_off, s_mask) && s_off >= 0))
            static_cast<uint8_t*>(actor)[s_off] |= s_mask;
        Show(actor, len == 1 && birth[0] == 1);
        return;
    }
    if (!IsClass(actor, kBox)) return;
    ue_wrap::engine::SetActorTickEnabled(actor, true);  // the box falls by its own tick
    if (len != kBirthMax) return;
    float height = 0.f, done = 0.f;
    std::memcpy(&height, birth, sizeof(float));
    std::memcpy(&done, birth + sizeof(float), sizeof(float));
    static R::InstanceOffset sStart{L"locStart"}, sAlpha{L"alpha"};
    const int32_t start = sStart.Of(actor), alpha = sAlpha.Of(actor);
    if (start < 0 || alpha < 0 || !std::isfinite(height) || !std::isfinite(done) || height < 0.f || height > kMaxFallCm ||
        done < 0.f || done > 2.f)
        return;
    uint8_t* const base = static_cast<uint8_t*>(actor);
    std::memcpy(base + start + offsetof(ue_wrap::FVector, Z), &height, sizeof(float));
    std::memcpy(base + alpha, &done, sizeof(float));
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueFlame) return false;
    if (!AsRole(N::Role::Client) || !std::isfinite(p.x) || p.x < 1.f || p.x >= static_cast<float>(EL::kHostRangeSize) ||
        (p.y != 0.f && p.y != 1.f))
        return true;
    // A copy is made in a posted task, so a switch right behind its birth is looked up behind that.
    ue_wrap::game_thread::Post([eid = static_cast<EL::ElementId>(p.x), on = p.y == 1.f] {
        if (!AsRole(N::Role::Client)) return;
        EL::WorldActor* const el = EL::WaMirrors().Get(eid);
        void* const tank = el && el->IsMirror() ? el->GetActor() : nullptr;
        if (tank && el->HoldsLive(tank) && IsClass(tank, kTank)) Show(tank, on);
    });
    return true;
}

bool IsFlame(void* actor) {
    // A big gas can carries a flamethrower_C too, so the flame's parent is asked.
    return IsClass(actor, L"flamethrower_C") && IsClass(ue_wrap::engine::ParentActorOf(actor), kTank);
}

bool IgniteDue(void* flame, uint8_t slot) {
    if (!IsFlame(flame)) return true;
    if (Red("burn") || slot >= coop::players::kMaxPeers) return false;
    const uint64_t now = ::GetTickCount64();
    if (now - g_ignitedAt[slot] < kIgnitePeriodMs) return false;
    g_ignitedAt[slot] = now;
    return true;
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    for (uint64_t& at : g_ignitedAt) at = 0;
}

}  // namespace coop::firetank_sync
