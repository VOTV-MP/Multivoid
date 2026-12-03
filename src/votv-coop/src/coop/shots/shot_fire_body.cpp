// coop/shots/shot_fire_body.cpp -- see coop/shots/shot_fire_body.h.

#include "coop/shots/shot_fire_body.h"

#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_wire.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>

namespace coop::shots {
namespace {

namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// The two bodies: the base class's, which the pistol, the shotgun and the minigun run, and the crossbow's own.
UE_FACT_FN(kRowFireGun,      "shots", L"prop_funGun_C",          L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowFireCrossbow, "shots", L"prop_funGun_crossbow_C", L"fireBulletPrimary", Declared);

constexpr int kTagFire = 0x53484652;  // 'SHFR'

constexpr int kBodies = 2;
const ue_wrap::facts::Function* const kFireRows[kBodies] = {&kRowFireGun, &kRowFireCrossbow};
const wchar_t* const                  kBodyNames[kBodies] = {L"prop_funGun_C", L"prop_funGun_crossbow_C"};

// The install runs off the pump every tick, so a watch that is refused is retried on a one-second throttle, at most 30
// tries, then said once; never a per-tick retry.
constexpr uint64_t kResolveRetryMs  = 1000;
constexpr int      kMaxResolveTries = 30;

struct Watch {
    bool registered = false;
    bool live       = false;
    bool gaveUp     = false;
    int  tries      = 0;
};
Watch    g_watch[kBodies];
uint64_t g_nextTryMs = 0;

std::atomic<coop::net::Session*> g_session{nullptr};

// One watched body. `fn` is the body's UFunction as its PRE saw it, so the gate's scope can be asked about it; `gun` is
// the gun that ran the last body and `row` its row (null for a gun class no row names), found once per gun.
struct Body {
    ue_wrap::CachedObjRef fn;
    ue_wrap::CachedObjRef gun;
    const Row*            row = nullptr;
    bool                  open = false;
    uint16_t              seq  = 0;
    bool                  viewRead = false;
    FVector               origin{};
    FVector               dir{};
};
Body g_body[kBodies];

// The shot number of this peer's own shots: one counter, since a peer fires only its own guns. It skips 0, which the
// wire keeps for "no shot".
uint16_t g_lastSeq = 0;

struct Counters {
    uint64_t bodies = 0, orphaned = 0, born = 0, unrowed = 0;
};
Counters g_counters;

// The one-shot logs of a session.
bool g_orphanLogged = false;
bool g_unrowedLogged = false;

bool Running() {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->running();
}

const char* RoleName() {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host ? "host" : "client";
}

uint16_t NextSeq() {
    ++g_lastSeq;
    if (g_lastSeq == 0) g_lastSeq = 1;
    return g_lastSeq;
}

// The row whose gun class `className` is, or any class below it; null for a gun no row names.
const Row* RowOfGunClass(const std::wstring& className) {
    for (const Row& row : kRows)
        if (!row.seat && coop::hand_item::ClassNameIsA(className, row.heldClass)) return &row;
    return nullptr;
}

// Where the gun aims, as the gun itself reads it: its own getView, a pure Blueprint function that returns the camera of
// the player holding it (the camera manager's transform), else the character's eye point, else the muzzle. The
// rotation's forward is (cos pitch cos yaw, cos pitch sin yaw, sin pitch), the angles in degrees.
bool ReadView(void* gun, FVector& origin, FVector& dir) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(gun), L"getView");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"OutLocation") < 0 || f.ParamOffset(L"OutRotation") < 0) return false;
    if (!ue_wrap::Call(gun, f)) return false;
    origin = f.Get<FVector>(L"OutLocation");
    const FRotator rot = f.Get<FRotator>(L"OutRotation");
    constexpr float kDegToRad = 3.14159265358979f / 180.0f;
    const float p = rot.Pitch * kDegToRad;
    const float y = rot.Yaw * kDegToRad;
    dir = FVector{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
    return std::isfinite(origin.X) && std::isfinite(origin.Y) && std::isfinite(origin.Z) && std::isfinite(dir.X) &&
           std::isfinite(dir.Y) && std::isfinite(dir.Z);
}

// A shot's end as the body knows it when it ends. A hitscan shot's is its trace's length from the origin, since no hit
// is collected at this stage; a spawn row's is a direction hint, the point 0.1 s of its speed along the aim.
FVector EndOf(const Row& row, const FVector& origin, const FVector& dir) {
    const float len = row.kind == Kind::Hitscan ? row.rangeCm : row.speedCmS * 0.1f;
    return FVector{origin.X + dir.X * len, origin.Y + dir.Y * len, origin.Z + dir.Z * len};
}

// A body that began and never ended: counted, said once a session, closed.
void CloseOrphan(Body& b) {
    b.open = false;
    ++g_counters.orphaned;
    if (g_orphanLogged) return;
    g_orphanLogged = true;
    UE_LOGW("shots: a fire body ended without its post seq=%u row=%u", static_cast<unsigned>(b.seq),
            b.row ? static_cast<unsigned>(b.row->id) : 0u);
}

template <int B>
SG::Verdict OnFirePre(const SG::Call& call) {
    Body& b = g_body[B];
    if (!b.fn.Is(call.function)) b.fn.Set(call.function);
    if (!Running() || !call.object) return SG::Verdict::Run;
    if (b.open) CloseOrphan(b);
    if (!b.gun.Is(call.object)) {
        b.gun.Set(call.object);
        b.row = RowOfGunClass(R::ClassNameOf(call.object));
    }
    if (!b.row) {
        ++g_counters.unrowed;
        if (!g_unrowedLogged) {
            g_unrowedLogged = true;
            UE_LOGI("shots: a fire body of a gun no row names class=%ls", R::ClassNameOf(call.object).c_str());
        }
        return SG::Verdict::Run;
    }
    b.seq      = NextSeq();
    b.open     = true;
    b.viewRead = ReadView(call.object, b.origin, b.dir);
    return SG::Verdict::Run;
}

template <int B>
void OnFirePost(const SG::Call&) {
    Body& b = g_body[B];
    if (!b.open) return;
    b.open = false;
    ++g_counters.bodies;
    if (!b.viewRead) {
        UE_LOGI("shots: body seq=%u row=%u role=%s origin=unread end=unread", static_cast<unsigned>(b.seq),
                static_cast<unsigned>(b.row->id), RoleName());
        return;
    }
    const FVector end = EndOf(*b.row, b.origin, b.dir);
    UE_LOGI("shots: body seq=%u row=%u role=%s origin=(%.0f,%.0f,%.0f) end=(%.0f,%.0f,%.0f)",
            static_cast<unsigned>(b.seq), static_cast<unsigned>(b.row->id), RoleName(), b.origin.X, b.origin.Y,
            b.origin.Z, end.X, end.Y, end.Z);
}

constexpr SG::PreFn  kFirePre[kBodies]  = {&OnFirePre<0>, &OnFirePre<1>};
constexpr SG::PostFn kFirePost[kBodies] = {&OnFirePost<0>, &OnFirePost<1>};

bool AllSettled() {
    for (const Watch& w : g_watch)
        if (!w.live && !w.gaveUp) return false;
    return true;
}

bool AnyOpen() {
    for (const Body& b : g_body)
        if (b.open) return true;
    return false;
}

void ForgetBodies() {
    for (Body& b : g_body) {
        b.open = false;
        b.gun.Reset();
        b.row = nullptr;
    }
}

}  // namespace

void Install(coop::net::Session* s) {
    g_session.store(s, std::memory_order_release);
    if (AllSettled()) return;
    const uint64_t now = coop::net::NowMs();
    if (now < g_nextTryMs) return;
    g_nextTryMs = now + kResolveRetryMs;
    bool anyRegistered = false;
    for (int i = 0; i < kBodies; ++i) {
        Watch& w = g_watch[i];
        if (w.live || w.gaveUp) continue;
        if (!w.registered) {
            if (SG::WatchName(*kFireRows[i], kTagFire, kFirePre[i], kFirePost[i])) {
                w.registered = true;
            } else if (++w.tries >= kMaxResolveTries) {
                w.gaveUp = true;
                UE_LOGE("shots: fire watch %ls gave up: the script gate refused it %d times", kBodyNames[i],
                        kMaxResolveTries);
            }
        }
        anyRegistered = anyRegistered || w.registered;
    }
    // WatchName returns at registration; the watch intercepts only once its name resolved.
    if (!anyRegistered) return;
    SG::ResolvePendingNames();
    for (int i = 0; i < kBodies; ++i) {
        Watch& w = g_watch[i];
        if (!w.registered || w.live || w.gaveUp) continue;
        if (SG::NameWatchLive(*kFireRows[i], kTagFire)) {
            w.live = true;
            UE_LOGI("shots: fire watch %ls live", kBodyNames[i]);
        } else if (SG::NameWatchSettled(*kFireRows[i], kTagFire)) {
            w.gaveUp = true;
            UE_LOGE("shots: fire watch %ls gave up: it settled dead in the script gate", kBodyNames[i]);
        }
    }
}

// A body still open while the gate's scope of its function is gone lost its post: the tick runs from the pump, outside
// the body. A tick that did run inside the body leaves it open.
void Tick() {
    FlushRefusals();
    if (!AnyOpen()) return;
    for (Body& b : g_body) {
        if (!b.open) continue;
        void* fn = b.fn.Get();
        if (!fn || !SG::IsBodyActive(fn)) CloseOrphan(b);
    }
}

void OnBirth(void* sourceObject, void* born) {
    if (!born || !AnyOpen()) return;
    void* cls = R::ClassOf(born);
    if (!IsShotActorClass(cls)) return;
    for (Body& b : g_body) {
        if (!b.open || !b.row) continue;
        void* fn = b.fn.Get();
        if (!fn || !SG::IsBodyActive(fn) || !ShotClassMatches(*b.row, cls)) continue;
        const uint8_t slot = coop::players::Registry::Get().LocalPeerId();
        registry::Add(born, registry::Info{slot, b.seq, b.row->id});
        ++g_counters.born;
        UE_LOGI("shots: born class=%ls seq=%u row=%u slot=%u src=%ls held=%zu", R::ClassNameOf(born).c_str(),
                static_cast<unsigned>(b.seq), static_cast<unsigned>(b.row->id), static_cast<unsigned>(slot),
                sourceObject ? R::ClassNameOf(sourceObject).c_str() : L"?", registry::Size());
        return;
    }
}

void OnWorldChange() {
    registry::Clear();
    ForgetBodies();
}

void OnDisconnect() {
    if (g_counters.bodies || g_counters.orphaned || g_counters.born || g_counters.unrowed)
        UE_LOGI("shots: session end bodies=%llu orphaned=%llu born=%llu unrowed=%llu",
                static_cast<unsigned long long>(g_counters.bodies),
                static_cast<unsigned long long>(g_counters.orphaned),
                static_cast<unsigned long long>(g_counters.born),
                static_cast<unsigned long long>(g_counters.unrowed));
    registry::Clear();
    ForgetBodies();
    ResetWire();
    g_counters      = Counters{};
    g_lastSeq       = 0;
    g_orphanLogged  = false;
    g_unrowedLogged = false;
}

}  // namespace coop::shots
