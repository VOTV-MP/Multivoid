// coop/shots/shot_hosted.cpp -- see coop/shots/shot_hosted.h.

#include "coop/shots/shot_hosted.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_fire_body.h"
#include "coop/shots/shot_rows.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace coop::shots::hosted {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// The object types the sonic gun's sphere overlap asks for (the Blueprint library's dynamic-physics set). Refused inside a
// reach body on a client, its out array stays empty and the overlap finds nothing.
UE_FACT_FN(kRowObjDynPhys, "shots", L"lib_obj_C", L"obj_dynphys", Declared);
constexpr int kTagReach = 0x53485248;  // 'SHRH'

std::atomic<coop::net::Session*> g_session{nullptr};

// A dissolve row's local shot actors held until the host's confirm (HoldLocal): the shot number and the actor by its slot's serial.
struct Held {
    uint16_t              seq = 0;
    ue_wrap::CachedObjRef ref;
};
constexpr int kHeldCap = 4;
Held          g_held[kHeldCap];

// The shot actors made for judged reports (Make), by their object slot's serial, the latest few: a laser lives about two
// seconds and a shot actor its begin play, so a handful holds every one that can still hit.
constexpr int         kMadeCap = 16;
ue_wrap::CachedObjRef g_made[kMadeCap];
int                   g_madeNext = 0;

constexpr uint64_t kResolveRetryMs  = 1000;
constexpr int      kMaxResolveTries = 30;
bool     g_registered = false, g_live = false, g_gaveUp = false;
int      g_tries      = 0;
uint64_t g_nextTryMs  = 0;
uint32_t g_madeSaid   = 0;

constexpr float kRadToDeg = 57.2957795f;

bool IsClient() {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Client;
}

SG::Verdict OnDynPhysPre(const SG::Call&) {
    if (!IsClient() || !HostWillJudge() || !HostedReachBodyActive()) return SG::Verdict::Run;
    if (ReachOff()) {
        ++detail::MutCounters().hostedReachRan;
        return SG::Verdict::Run;
    }
    ++detail::MutCounters().hostedReachCut;
    return SG::Verdict::Cancel;
}

FRotator FacingOf(const float dir[3]) {
    FRotator rot{};
    const float z = dir[2] > 1.f ? 1.f : (dir[2] < -1.f ? -1.f : dir[2]);
    rot.Pitch = std::asin(z) * kRadToDeg;
    rot.Yaw   = std::atan2(dir[1], dir[0]) * kRadToDeg;
    return rot;
}

void* PuppetActor(uint8_t slot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// The row's class, loaded outside a budget: a judged shot is made now or refused.
void* ClassOf(const wchar_t* name) {
    namespace CR = ue_wrap::class_resolve;
    const CR::Resolved found = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate);
    return found.state == CR::ClassState::Found ? found.cls : nullptr;
}

// AActor::SetOwner, between the begin and the finish of a spawn: the shot's begin play reads its owner to leave it out.
void SetOwner(void* actor, void* owner) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"SetOwner");
    ue_wrap::ParamFrame f(fn);
    if (f.valid() && f.Set<void*>(L"NewOwner", owner)) ue_wrap::Call(actor, f);
}

// What the item's own spawn writes before the finish (SetBoolPropertyByName, SetVectorPropertyByName): the Erie hold's
// drag-off follows its velocity; a thrown item's projectile leaves along the aim at the row's speed.
void WriteBeforeFinish(void* actor, const Row& row, const float dir[3]) {
    if (row.hostFlag) {
        int32_t off  = -1;
        uint8_t mask = 0;
        if (R::FindBoolProperty(R::ClassOf(actor), row.hostFlag, off, mask) && off >= 0)
            *(static_cast<uint8_t*>(actor) + off) |= mask;
    }
    if (row.hostVelocity) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), row.hostVelocity);
        const FVector vel{dir[0] * row.speedCmS, dir[1] * row.speedCmS, dir[2] * row.speedCmS};
        if (off >= 0) *reinterpret_cast<FVector*>(static_cast<uint8_t*>(actor) + off) = vel;
    }
}

const char* MakeActor(uint8_t slot, const Row& row, const float origin[3], const float dir[3]) {
    void* cls = ClassOf(row.shotClass);
    if (!cls) return "hosted class not loaded";
    void* owner = PuppetActor(slot);
    if (!owner) return "no puppet";
    const FVector  at{origin[0], origin[1], origin[2]};
    const FRotator rot = FacingOf(dir);
    void* actor = E::BeginDeferredSpawn(cls, at, rot);
    if (!actor) return "hosted spawn refused";
    // Noted before the finish: its begin play traces and damages, and that damage must find the actor judged.
    g_made[g_madeNext].Set(actor);
    g_madeNext = (g_madeNext + 1) % kMadeCap;
    WriteBeforeFinish(actor, row, dir);
    if (row.hosted != HostedMode::Dissolve) SetOwner(actor, owner);
    if (!E::FinishDeferredSpawn(actor, at, rot)) return "hosted spawn did not finish";
    // A world actor's mirror on every peer, and a joiner's: the enrol dedupes against the lane's own interceptor and is 0
    // for a class the allowlist does not name (the kavotia and Igetis shots end in their begin play).
    coop::world_actor_sync::HostEnrollExSpawn(actor);
    return nullptr;
}

// A float default of the sonic gun's class, or `fallback`.
float SonicField(void* cdo, const wchar_t* name, float fallback) {
    const int32_t off = cdo ? R::FindPropertyOffset(R::ClassOf(cdo), name) : -1;
    return off >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(cdo) + off) : fallback;
}

// The sonic gun's left use, on the host's own physics props: each within the gun's radius of the origin takes the aim
// times 7500 times its forceMultiply, scaled by how squarely it lies ahead and by (1 - distance / 10 m) cubed, over
// (mass / 100 + 1); one with an addDamage takes that falloff of the gun's damage. Level geometry between the origin and
// the prop shields it, as the gun's own trace does. The props are the element registry's, never an object-array walk.
const char* SonicBlast(const float origin[3], const float dir[3], int& pushed) {
    void* const cdo    = R::FindClassDefaultObject(L"prop_sonicGun_C");
    const float radius = std::fmin(SonicField(cdo, L"radius", 500.f), 1000.f);
    const float force  = SonicField(cdo, L"forceMultiply", 1.f);
    const float damage = SonicField(cdo, L"damage", 0.f);
    const FVector eye{origin[0], origin[1], origin[2]};
    std::vector<coop::element::Registry::ActorIdPair> props;
    coop::element::Registry::Get().SnapshotActorsByType(coop::element::ElementType::Prop, props);
    static void* s_massFn = nullptr;
    if (!s_massFn)
        if (void* pc = R::FindClass(L"PrimitiveComponent")) s_massFn = R::FindFunction(pc, L"GetMass");
    static constexpr uint8_t kStatic[] = {0};
    pushed = 0;
    for (const auto& e : props) {
        void*   o = e.actor;
        FVector at{};
        if (!o || !R::IsLiveByIndex(o, e.internalIdx) || !E::TryGetActorLocation(o, at)) continue;
        const FVector d{at.X - eye.X, at.Y - eye.Y, at.Z - eye.Z};
        const float   dist = std::sqrt(d.X * d.X + d.Y * d.Y + d.Z * d.Z);
        if (dist > radius || dist < 1.f || !E::IsActorRootSimulatingPhysics(o)) continue;
        // A prop's origin may sit at its base on the floor: the sight test aims 20 cm above it and stops 10 cm short.
        const FVector up{at.X, at.Y, at.Z + 20.f};
        const FVector to{up.X - (up.X - eye.X) * 10.f / dist, up.Y - (up.Y - eye.Y) * 10.f / dist,
                         up.Z - (up.Z - eye.Z) * 10.f / dist};
        ue_wrap::trace::Hit wall{};
        if (!ue_wrap::trace::LineHitForObjects(o, eye, to, kStatic, 1, nullptr, 0, &wall) || wall.blocked) continue;
        const float fall  = std::pow(1.f - std::fmin(dist, 1000.f) / 1000.f, 3.f);
        const float ahead = std::fmax(0.f, (d.X * dir[0] + d.Y * dir[1] + d.Z * dir[2]) / dist);
        ue_wrap::ParamFrame mf(s_massFn);
        void* const root = E::RootComponentOf(o);
        const float mass = root && mf.valid() && ue_wrap::Call(root, mf) ? mf.Get<float>(L"ReturnValue") : 100.f;
        const float k    = 7500.f * ahead * fall / (mass / 100.f + 1.f) * force;
        FVector lin{}, ang{};
        if (k > 0.f && E::GetActorRootPhysicsVelocity(o, lin, ang) &&
            E::SetActorRootPhysicsVelocity(o, FVector{lin.X + dir[0] * k, lin.Y + dir[1] * k, lin.Z + dir[2] * k}, ang))
            ++pushed;
        if (damage > 0.f && fall > 0.f) {
            ue_wrap::ParamFrame df(R::FindDispatchFunctionCached(R::ClassOf(o), L"addDamage"));
            if (df.valid() && df.Set<float>(L"damage", damage * fall)) ue_wrap::Call(o, df);
        }
    }
    return nullptr;
}

}  // namespace

bool HostWillJudge() {
    // The join cover is down (`joined`) and the world's announce stands (`world-ready`, not waiting on a re-announce):
    // the host marks this slot world-ready on that announce, and a shot it holds judged is one it can make.
    return IsClient() && coop::net_pump::IsWorldSettled() && !coop::join_progress::Active();
}

bool DissolveEarly() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_dissolve_early);
    return s;
}

void HoldLocal(uint16_t seq, void* actor) {
    if (!actor) return;
    // A free place, or the first whose actor ended; else the one after the last taken (the oldest hold plays out).
    static int s_next = 0;
    int        at    = -1;
    for (int i = 0; i < kHeldCap && at < 0; ++i)
        if (!g_held[i].ref.Get()) at = i;
    if (at < 0) {
        at     = s_next;
        s_next = (s_next + 1) % kHeldCap;
    }
    g_held[at].seq = seq;
    g_held[at].ref.Set(actor);
}

bool IsMadeActor(void* actor) {
    if (!actor) return false;
    for (const ue_wrap::CachedObjRef& r : g_made)
        if (r.Is(actor)) return true;
    return false;
}

void Forget() {
    for (Held& h : g_held) h = Held{};
    for (ue_wrap::CachedObjRef& r : g_made) r.Reset();
}

bool Confirm(uint16_t seq) {
    for (Held& h : g_held) {
        if (h.seq != seq) continue;
        void* const actor = h.ref.Get();
        h = Held{};
        if (!actor) return false;
        E::DestroyActor(actor);
        ++detail::MutCounters().hostedDissolved;
        return true;
    }
    return false;
}

bool CancelOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_cancel_off);
    return s;
}
bool DissolveOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_dissolve_off);
    return s;
}
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_reach_off);
    return s;
}
bool MakeOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_make_off);
    return s;
}

void Install(coop::net::Session* s) {
    g_session.store(s, std::memory_order_release);
    if (g_live || g_gaveUp) return;
    const uint64_t now = coop::net::NowMs();
    if (now < g_nextTryMs) return;
    g_nextTryMs = now + kResolveRetryMs;
    if (!g_registered) {
        if (SG::WatchName(kRowObjDynPhys, kTagReach, &OnDynPhysPre, nullptr)) {
            g_registered = true;
        } else if (++g_tries >= kMaxResolveTries) {
            g_gaveUp = true;
            UE_LOGE("shots: the reach watch gave up: the script gate refused it %d times", kMaxResolveTries);
            return;
        }
    }
    if (!g_registered) return;
    SG::ResolvePendingNames();
    if (SG::NameWatchLive(kRowObjDynPhys, kTagReach)) {
        g_live = true;
        UE_LOGI("shots: the reach watch is live");
    } else if (SG::NameWatchSettled(kRowObjDynPhys, kTagReach)) {
        g_gaveUp = true;
        UE_LOGE("shots: the reach watch gave up: it settled dead in the script gate");
    }
}

// MTA has a projectile packet a client sends and the server relays (CGame.cpp:2953-3016): the shooter makes its projectile
// and the others are told. A hosted shot departs from it: its actor's begin play is its damage, so the host makes it.
const char* Make(uint8_t slot, const Row& row, const float origin[3], const float dir[3]) {
    if (MakeOff()) return nullptr;
    const char* why = nullptr;
    int         pushed = -1;
    if (row.hosted == HostedMode::Reach)
        why = SonicBlast(origin, dir, pushed);
    else
        why = MakeActor(slot, row, origin, dir);
    if (why) return why;
    ++detail::MutCounters().hostedMade;
    if (pushed > 0) detail::MutCounters().hostedPushed += static_cast<uint64_t>(pushed);
    if (g_madeSaid >= 20) return nullptr;
    ++g_madeSaid;
    UE_LOGI("shots: hosted made slot=%u row=%u class=%ls pushed=%d", static_cast<unsigned>(slot),
            static_cast<unsigned>(row.id), row.shotClass ? row.shotClass : L"(blast)", pushed);
    return nullptr;
}

}  // namespace coop::shots::hosted
