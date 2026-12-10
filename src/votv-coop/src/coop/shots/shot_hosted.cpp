// coop/shots/shot_hosted.cpp -- see coop/shots/shot_hosted.h.

#include "coop/shots/shot_hosted.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_effect.h"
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
#include <cstddef>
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
// A held fireball's own tick: its begin play never ran (spawn_authority refuses it on a client), so its tick would trace
// from a place it never read. The watch counts it and refuses it; PrepareHeld turns the tick off before the first one.
UE_FACT_FN(kRowFireballTick, "shots", L"fireball_C", L"ReceiveTick", Declared);
constexpr int kTagHeldTick = 0x53485448;  // 'SHTH'

std::atomic<coop::net::Session*> g_session{nullptr};

// A dissolve row's local shot bodies held until the host's confirm (HoldLocal): the shot number and the actor by its slot's
// serial, every birth under a number. A list grown as the shots come: each leaves it at the confirm or the row's bound.
struct Held {
    uint16_t              seq = 0;
    ue_wrap::CachedObjRef ref;
    uint64_t              atMs = 0;      // when it was held
    uint32_t              lifeMs = 0;    // the row's bound for a shot no confirm comes for; 0 is none
    bool                  prepared = false;
};
std::vector<Held> g_held;

// The shot actors made for judged reports (Make), per slot, by their object slot's serial: a laser lives about two seconds
// and a shot actor its begin play, so a handful per slot holds every one that can still hit. A slot at its cap is refused.
constexpr int         kSlotCap = 8;
ue_wrap::CachedObjRef g_made[coop::roster_ledger::kMaxSlots][kSlotCap];

constexpr uint64_t kResolveRetryMs  = 1000;
constexpr int      kMaxResolveTries = 30;
uint64_t g_nextTryMs  = 0;
uint32_t g_madeSaid   = 0;

constexpr float kRadToDeg = 57.2957795f;

bool IsClient() {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Client;
}

SG::Verdict OnHeldTick(const SG::Call& c);

// The two script-gate watches this module holds, each registered, resolved and settled on a one-second throttle.
struct Watch {
    const ue_wrap::facts::Function* row;
    int                             tag;
    SG::Verdict                   (*pre)(const SG::Call&);
    const char*                     what;
    bool                            registered = false, live = false, gaveUp = false;
    int                             tries = 0;
    int                             rounds = 0;   // resolve rounds spent registered and not yet live or settled
};
SG::Verdict OnDynPhysPre(const SG::Call&);
Watch       g_watches[] = {{&kRowObjDynPhys, kTagReach, &OnDynPhysPre, "reach"},
                           {&kRowFireballTick, kTagHeldTick, &OnHeldTick, "held tick"}};

SG::Verdict OnDynPhysPre(const SG::Call&) {
    if (!IsClient() || !HostWillJudge() || !HostedReachBodyActive()) return SG::Verdict::Run;
    if (ReachOff()) {
        ++detail::MutCounters().hostedReachRan;
        return SG::Verdict::Run;
    }
    ++detail::MutCounters().hostedReachCut;
    return SG::Verdict::Cancel;
}

// A tick of a fireball this client holds (HoldLocal): counted and refused.
SG::Verdict OnHeldTick(const SG::Call& c) {
    if (!c.object || !IsClient()) return SG::Verdict::Run;
    for (const Held& h : g_held)
        if (h.ref.Is(c.object)) {
            ++detail::MutCounters().hostedHeldTicked;
            return SG::Verdict::Cancel;
        }
    return SG::Verdict::Run;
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
// drag-off follows its velocity; a thrown item's projectile leaves along the aim at the row's speed. A name that does not
// resolve on the class says an [ERROR] naming it, once, and the row refuses: a still projectile is no shot.
const char* WriteBeforeFinish(void* actor, const Row& row, const float dir[3]) {
    static bool s_said[2] = {};
    const auto  unreadable = [](int which, const wchar_t* name) {
        if (!s_said[which]) {
            s_said[which] = true;
            UE_LOGE("shots: the hosted field '%ls' does not resolve on its class, so its row's shots are refused", name);
        }
        return "hosted field unreadable";
    };
    if (row.hostFlag) {
        int32_t off  = -1;
        uint8_t mask = 0;
        if (!R::FindBoolProperty(R::ClassOf(actor), row.hostFlag, off, mask) || off < 0) return unreadable(0, row.hostFlag);
        *(static_cast<uint8_t*>(actor) + off) |= mask;
    }
    if (row.hostVelocity) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), row.hostVelocity);
        if (off < 0) return unreadable(1, row.hostVelocity);
        *reinterpret_cast<FVector*>(static_cast<uint8_t*>(actor) + off) =
            FVector{dir[0] * row.speedCmS, dir[1] * row.speedCmS, dir[2] * row.speedCmS};
    }
    return nullptr;
}

// A live made actor's place in the slot's table: a free one, or null at the slot's cap.
ue_wrap::CachedObjRef* MadeSlot(uint8_t slot) {
    if (slot >= coop::roster_ledger::kMaxSlots) return nullptr;
    for (ue_wrap::CachedObjRef& r : g_made[slot])
        if (!r.Get()) return &r;
    return nullptr;
}

const char* MakeActor(uint8_t slot, const Row& row, const float origin[3], const float dir[3]) {
    void* cls = ClassOf(row.shotClass);
    if (!cls) return "hosted class not loaded";
    void* owner = PuppetActor(slot);
    if (!owner) return "no puppet";
    // A forging holder buys one persistent world actor a press: the slot's live ones are capped, the rest refused and counted.
    ue_wrap::CachedObjRef* place = MadeSlot(slot);
    if (!place) {
        ++detail::MutCounters().hostedCapRefused;
        return "hosted actor cap";
    }
    const FVector  at{origin[0], origin[1], origin[2]};
    const FRotator rot = FacingOf(dir);
    void* actor = E::BeginDeferredSpawn(cls, at, rot);
    if (!actor) return "hosted spawn refused";
    if (const char* why = WriteBeforeFinish(actor, row, dir)) {
        E::DestroyActor(actor);   // the unfinished actor is no shot: it must not stand
        return why;
    }
    // Noted before the finish: its begin play traces and damages, and that damage must find the actor judged.
    place->Set(actor);
    // The shooter's puppet owns what its gun fires, so the shot's own trace leaves the shooter out; a dissolve row of an item
    // that is no gun (the Erie hold's drag-off, the thrown plunger) has no owner.
    if (row.hosted != HostedMode::Dissolve || row.heldIsGun) SetOwner(actor, owner);
    if (!E::FinishDeferredSpawn(actor, at, rot)) {
        place->Reset();
        E::DestroyActor(actor);
        return "hosted spawn did not finish";
    }
    // A world actor's mirror on every peer, and a joiner's: the enrol dedupes against the lane's own interceptor and is 0
    // for a class the allowlist does not name (the kavotia and Igetis shots end in their begin play).
    if (coop::world_actor_sync::HostEnrollExSpawn(actor)) ++detail::MutCounters().hostedEnrolled;
    return nullptr;
}

// The sonic gun's own numbers: its class defaults, read once and kept (they are never written). A class not loaded on the host
// is retried on a one-second throttle and the gun's own Blueprint defaults stand meanwhile.
struct SonicNumbers {
    float radius = 500.f, force = 1.f, damage = 0.f;
    bool  have = false;
};
SonicNumbers SonicDefaults() {
    static SonicNumbers s_n;
    static uint64_t     s_nextMs = 0;
    if (s_n.have) return s_n;
    const uint64_t now = coop::net::NowMs();
    if (now < s_nextMs) return s_n;
    s_nextMs = now + 1000;
    void* const cdo = R::FindClassDefaultObject(L"prop_sonicGun_C");
    if (!cdo) return s_n;
    const auto field = [cdo](const wchar_t* name, float fallback) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(cdo), name);
        return off >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(cdo) + off) : fallback;
    };
    s_n.radius = std::fmin(field(L"radius", 500.f), 1000.f);
    s_n.force  = field(L"forceMultiply", 1.f);
    s_n.damage = field(L"damage", 0.f);
    s_n.have   = true;
    return s_n;
}

// The sonic gun's left use, on the host's own physics bodies: each within the gun's radius of the origin takes the aim
// times 7500 times its forceMultiply, scaled by how squarely it lies ahead and by (1 - distance / 10 m) cubed, over
// (mass / 100 + 1); one with an addDamage takes that falloff of the gun's damage. Level geometry between the origin and
// the body shields it, as the gun's own trace does. The bodies are what the engine's sphere overlap answers at the origin
// (the gun's own Blueprint asks the same of the engine: dynamic and physics-body objects), at most kSonicMax of them: a
// count cap the Blueprint has not, stated as a decision. The shooter's puppet is left out.
constexpr int32_t kSonicMax = 32;
const char* SonicBlast(uint8_t slot, const float origin[3], const float dir[3], int& pushed) {
    const SonicNumbers n = SonicDefaults();
    const FVector eye{origin[0], origin[1], origin[2]};
    void* const puppet = PuppetActor(slot);
    if (!puppet) return "no puppet";
    static constexpr uint8_t kDynPhys[] = {1, 3};   // WorldDynamic, PhysicsBody: lib_obj's obj_dynPhys
    void*   found[kSonicMax];
    int32_t nFound = 0;
    void* const ignore[1] = {puppet};
    pushed = 0;
    if (!ue_wrap::trace::SphereOverlapActors(puppet, eye, n.radius, kDynPhys, 2, ignore, 1, found, kSonicMax, &nFound))
        return "sonic overlap unresolved";
    static void*    s_massFn = nullptr;
    static uint64_t s_massNextMs = 0;
    if (!s_massFn && coop::net::NowMs() >= s_massNextMs) {
        s_massNextMs = coop::net::NowMs() + 1000;
        if (void* pc = R::FindClass(L"PrimitiveComponent")) s_massFn = R::FindFunction(pc, L"GetMass");
    }
    static constexpr uint8_t kStatic[] = {0};
    for (int32_t i = 0; i < nFound; ++i) {
        void*   o = found[i];
        FVector at{};
        if (!o || !R::IsLive(o) || !E::TryGetActorLocation(o, at)) continue;
        const FVector d{at.X - eye.X, at.Y - eye.Y, at.Z - eye.Z};
        const float   dist = std::sqrt(d.X * d.X + d.Y * d.Y + d.Z * d.Z);
        if (dist > n.radius || dist < 1.f || !E::IsActorRootSimulatingPhysics(o)) continue;
        // A body's origin may sit at its base on the floor: the sight test aims 20 cm above it and stops 10 cm short.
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
        const float k    = 7500.f * ahead * fall / (mass / 100.f + 1.f) * n.force;
        FVector lin{}, ang{};
        if (k > 0.f && E::GetActorRootPhysicsVelocity(o, lin, ang) &&
            E::SetActorRootPhysicsVelocity(o, FVector{lin.X + dir[0] * k, lin.Y + dir[1] * k, lin.Z + dir[2] * k}, ang))
            ++pushed;
        if (n.damage > 0.f && fall > 0.f) {
            ue_wrap::ParamFrame df(R::FindDispatchFunctionCached(R::ClassOf(o), L"addDamage"));
            if (df.valid() && df.Set<float>(L"damage", n.damage * fall)) ue_wrap::Call(o, df);
        }
    }
    return nullptr;
}

}  // namespace

bool HostWillJudge() {
    static const bool s_off = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_ready_off);
    if (s_off) return false;
    // The join cover is down (`joined`) and the world's announce stands (`world-ready`, not waiting on a re-announce):
    // the host marks this slot world-ready on that announce, and a shot it holds judged is one it can make.
    return IsClient() && coop::net_pump::IsWorldSettled() && !coop::join_progress::Active();
}

bool HoldVisible() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_hold_visible);
    return s;
}

bool FamilyOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_family_off);
    return s;
}

bool DissolveEarly() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_dissolve_early);
    return s;
}

void HoldLocal(uint16_t seq, void* actor, uint32_t lifeMs) {
    if (!actor) return;
    Held h;
    h.seq    = seq;
    h.atMs   = coop::net::NowMs();
    h.lifeMs = lifeMs;
    h.ref.Set(actor);
    g_held.push_back(h);   // every birth under a shot number is held; none is evicted
    ++detail::MutCounters().hostedHeld;
    // Hidden at once (its flag outlives the finish); the rest waits for the finish, PrepareHeld.
    if (!HoldVisible()) E::SetActorHiddenInGame(actor, true);
}

void PrepareHeld(uint16_t seq) {
    for (Held& h : g_held) {
        if (h.seq != seq || h.prepared) continue;
        h.prepared = true;
        void* const actor = h.ref.Get();
        if (!actor) continue;
        LaneCounters& lane = detail::MutCounters();
        ++lane.hostedHeldPrepared;
        // The red leaves it as the game made it: visible and ticking.
        if (HoldVisible()) continue;
        // Its own tick, physics and collision off, as a show copy's (shot_show.cpp TurnOff): the shot is the host's, and this
        // body only waits for the confirm. Run in the body's own post, so no tick of the engine's came first.
        const bool hidden = E::SetActorHiddenInGame(actor, true);
        E::SetActorTickEnabled(actor, false);
        E::SetActorSimulatePhysics(actor, false);
        E::SetActorEnableCollision(actor, false);
        if (hidden) ++lane.hostedHeldHidden;
        if (!E::IsActorTickEnabled(actor)) ++lane.hostedHeldTickOff;
    }
}

void TickHeld() {
    if (g_held.empty()) return;
    const uint64_t now = coop::net::NowMs();
    for (size_t i = 0; i < g_held.size();) {
        Held&      h     = g_held[i];
        void* const actor = h.ref.Get();
        if (actor && !(h.lifeMs && now - h.atMs >= h.lifeMs)) {
            ++i;
            continue;
        }
        // No confirm came (the host refused, and says nothing): a lifetime bound on the body, not a verdict. A body that
        // ended by itself leaves the list as well.
        if (actor) {
            E::DestroyActor(actor);
            ++detail::MutCounters().hostedHeldExpired;
        }
        g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

bool IsMadeActor(void* actor) {
    if (!actor || FamilyOff()) return false;
    for (const auto& slot : g_made)
        for (const ue_wrap::CachedObjRef& r : slot)
            if (r.Is(actor)) return true;
    return false;
}

void Forget() {
    g_held.clear();
    for (auto& slot : g_made)
        for (ue_wrap::CachedObjRef& r : slot) r.Reset();
}

bool Confirm(uint16_t seq) {
    bool any = false;
    for (size_t i = 0; i < g_held.size();) {
        if (g_held[i].seq != seq) {
            ++i;
            continue;
        }
        void* const actor = g_held[i].ref.Get();
        g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        if (!actor) continue;
        E::DestroyActor(actor);
        ++detail::MutCounters().hostedDissolved;
        any = true;
    }
    return any;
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
    bool settled = true;
    for (const Watch& w : g_watches)
        if (!w.live && !w.gaveUp) settled = false;
    if (settled) return;
    const uint64_t now = coop::net::NowMs();
    if (now < g_nextTryMs) return;
    g_nextTryMs = now + kResolveRetryMs;
    bool anyRegistered = false;
    for (Watch& w : g_watches) {
        if (w.live || w.gaveUp) continue;
        if (!w.registered) {
            if (SG::WatchName(*w.row, w.tag, w.pre, nullptr)) {
                w.registered = true;
            } else if (++w.tries >= kMaxResolveTries) {
                w.gaveUp = true;
                UE_LOGE("shots: the %s watch gave up: the script gate refused it %d times", w.what, kMaxResolveTries);
            }
        }
        anyRegistered = anyRegistered || w.registered;
    }
    if (!anyRegistered) return;
    SG::ResolvePendingNames();
    for (Watch& w : g_watches) {
        if (!w.registered || w.live || w.gaveUp) continue;
        if (SG::NameWatchLive(*w.row, w.tag)) {
            w.live = true;
            UE_LOGI("shots: the %s watch is live", w.what);
        } else if (SG::NameWatchSettled(*w.row, w.tag)) {
            w.gaveUp = true;
            UE_LOGE("shots: the %s watch gave up: it settled dead in the script gate", w.what);
        } else if (++w.rounds >= kMaxResolveTries) {
            w.gaveUp = true;
            UE_LOGE("shots: the %s watch gave up: it was neither live nor settled after %d resolve rounds", w.what,
                    kMaxResolveTries);
        }
    }
}

// MTA has a projectile packet a client sends and the server relays (CGame.cpp:2953-3016): the shooter makes its projectile
// and the others are told. A hosted shot departs from it: its actor's begin play is its damage, so the host makes it.
const char* Make(uint8_t slot, uint16_t seq, const Row& row, const float origin[3], const float dir[3]) {
    if (MakeOff()) return nullptr;
    const char* why = nullptr;
    int         pushed = -1;
    bool        made   = true;   // an Effect row that found nothing to take, or whose gate refused, made none
    if (row.hosted == HostedMode::Reach) {
        why = SonicBlast(slot, origin, dir, pushed);
    } else if (row.hosted == HostedMode::Effect) {
        // The third arm: no actor is made, the shot's effect is the world's (coop/shots/shot_effect.h).
        void* const puppet = PuppetActor(slot);
        why = puppet ? effect::Make(slot, seq, puppet, row, origin, dir, made) : "no puppet";
    } else {
        why = MakeActor(slot, row, origin, dir);
    }
    if (why) return why;
    if (!made) return nullptr;
    ++detail::MutCounters().hostedMade;
    if (pushed > 0) detail::MutCounters().hostedPushed += static_cast<uint64_t>(pushed);
    if (g_madeSaid >= 20) return nullptr;
    ++g_madeSaid;
    UE_LOGI("shots: hosted made slot=%u row=%u class=%ls pushed=%d", static_cast<unsigned>(slot),
            static_cast<unsigned>(row.id), row.shotClass ? row.shotClass : L"(blast)", pushed);
    return nullptr;
}

}  // namespace coop::shots::hosted
