// coop/dev/clump_probe.cpp -- see coop/dev/clump_probe.h.

#include "coop/dev/clump_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/session.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/trash_native_hold.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::clump_probe {

UE_FACT_FN(kRowFinish, "dev.clump_probe", L"GameplayStatics", L"FinishSpawningActor", Declared);

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace UH = ue_wrap::ufunction_hook;
namespace PT = coop::prop_element_tracker;
using ue_wrap::FVector;

constexpr size_t   kCap = 512;            // clumps probed at once on the host
constexpr size_t   kPileRing = 64;        // recent chip-pile births kept for the end test
constexpr size_t   kMirrorCap = 64;       // client mirrors waiting for their second reading
constexpr float    kMovingCmS = 5.f;      // over this the clump counts as in flight
constexpr float    kConvertCm = 50.f;     // a pile born this near, in the tick, is the clump's conversion
constexpr uint64_t kMirrorDelayMs = 1000;
constexpr uint64_t kRetryMs = 1000;
constexpr int      kMaxTries = 30;

bool On() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::clump_probe);
    return on;
}

// One probed host clump. The place is the root's own, read from memory each tick; the speed is the displacement over the
// time between two reads.
struct Probed {
    ue_wrap::CachedObjRef ref;
    int64_t  bornQpc = 0;
    int64_t  lastQpc = 0;
    uint32_t bornTick = 0;
    FVector  born;
    FVector  last;
    float    flightMs = -1.f;  // the first read at rest after it moved; -1 until then
    bool     haveLast = false;
    bool     nextRead = false;
    bool     everMoved = false;
    bool     moving = false;
};

struct PileBirth {
    FVector at;
    uint32_t tick = 0;
    bool used = true;  // a blank slot is spent
};

struct Mirror {
    ue_wrap::CachedObjRef ref;
    uint32_t eid = 0;
    FVector  at;
    uint64_t dueMs = 0;
};

coop::net::Session* g_session = nullptr;
bool     g_hooked = false;
bool     g_failed = false;
int      g_tries = 0;
uint64_t g_triedAt = 0;

std::vector<Probed> g_set;
std::vector<Mirror> g_mirrors;
PileBirth g_piles[kPileRing];
size_t    g_pileHead = 0;
uint32_t  g_tickNo = 0;
int64_t   g_censusQpc = 0;
int64_t   g_costQpc = 0;
uint32_t  g_bornSec = 0;
uint32_t  g_bornTotal = 0;
uint32_t  g_refused = 0;
uint32_t  g_converted = 0;
uint32_t  g_destroyed = 0;
bool      g_fullSaid = false;

int64_t Qpc() {
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    return t.QuadPart;
}
double Freq() {
    static const double f = [] {
        LARGE_INTEGER x;
        ::QueryPerformanceFrequency(&x);
        return static_cast<double>(x.QuadPart);
    }();
    return f;
}
double MsBetween(int64_t a, int64_t b) { return static_cast<double>(b - a) * 1000.0 / Freq(); }

float Dist(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
float Len(const FVector& v) { return std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z); }

const char* RoleText() {
    if (!g_session) return "none";
    return g_session->role() == coop::net::Role::Host ? "host" : "client";
}

std::wstring RootClassOf(void* actor) {
    void* const root = E::RootComponentOf(actor);
    return root ? R::ClassNameOf(root) : std::wstring(L"none");
}

void NotePile(void* pile) {
    FVector at;
    if (!E::TryGetActorLocation(pile, at)) return;
    PileBirth& p = g_piles[g_pileHead++ % kPileRing];
    p.at = at;
    p.tick = g_tickNo;
    p.used = false;
}

void NoteClump(void* actor) {
    if (!R::IsLive(actor)) return;
    FVector at, lin, ang;
    E::TryGetActorLocation(actor, at);
    const bool vel = E::GetActorRootPhysicsVelocity(actor, lin, ang);
    const uint32_t eid = PT::GetPropElementIdForActor(actor);
    ++g_bornTotal;
    ++g_bornSec;
    UE_LOGI("clump_probe: BORN %p %ls eid=%u(%s) place=(%.1f %.1f %.1f) vel=(%.1f %.1f %.1f) |v|=%.1f%s", actor,
            R::ClassNameOf(actor).c_str(), eid, eid == coop::element::kInvalidId ? "none" : "bound", at.X, at.Y,
            at.Z, lin.X, lin.Y, lin.Z, Len(lin), vel ? "" : " (velocity unread)");
    if (g_set.size() >= kCap) {
        ++g_refused;
        if (!g_fullSaid) {
            g_fullSaid = true;
            UE_LOGW("clump_probe: FULL at %zu probed clumps -- later births are logged here and not followed", kCap);
        }
        return;
    }
    Probed p;
    p.ref.Set(actor);
    p.bornQpc = p.lastQpc = Qpc();
    p.bornTick = g_tickNo;
    p.born = p.last = at;
    p.haveLast = true;
    g_set.push_back(p);
}

// The post hook on every actor spawn in the process: the gates run cheapest first, and the work is the clump's and the
// chip pile's only.
void OnFinish(void* /*context*/, void* /*srcObj*/, void* result) {
    if (!result || !g_session) return;
    if (!GT::IsGameThread()) return;
    if (!g_session->running() || g_session->role() != coop::net::Role::Host) return;
    const bool clump = ue_wrap::prop::IsGarbageClump(result);
    if (!clump && !ue_wrap::prop::IsChipPile(result)) return;
    const int64_t t0 = Qpc();
    if (clump) NoteClump(result);
    else NotePile(result);
    g_costQpc += Qpc() - t0;
}

void SayNextTick(void* actor, const Probed& e) {
    FVector at, lin, ang;
    E::TryGetActorLocation(actor, at);
    const bool vel = E::GetActorRootPhysicsVelocity(actor, lin, ang);
    UE_LOGI("clump_probe: NEXT-TICK %p place=(%.1f %.1f %.1f) moved=%.1f vel=(%.1f %.1f %.1f) |v|=%.1f "
            "ang=(%.1f %.1f %.1f) root=%ls sim=%d%s",
            actor, at.X, at.Y, at.Z, Dist(at, e.born), lin.X, lin.Y, lin.Z, Len(lin), ang.X, ang.Y, ang.Z,
            RootClassOf(actor).c_str(), E::IsActorRootSimulatingPhysics(actor) ? 1 : 0,
            vel ? "" : " (velocity unread)");
}

// A clump that is gone: converted when a pile was born within kConvertCm of its last place in the interval before
// this tick, destroyed otherwise.
void SayEnd(const Probed& e, int64_t now) {
    PileBirth* hit = nullptr;
    float nearest = -1.f;
    for (PileBirth& p : g_piles) {
        if (p.used || p.tick + 1 < g_tickNo) continue;
        const float d = Dist(p.at, e.last);
        if (nearest < 0.f || d < nearest) {
            nearest = d;
            if (d <= kConvertCm) hit = &p;
        }
    }
    if (hit) {
        hit->used = true;
        ++g_converted;
    } else {
        ++g_destroyed;
    }
    UE_LOGI("clump_probe: END %p age=%.0f ms flight=%.0f ms end=%s nearest_pile_cm=%.1f last=(%.1f %.1f %.1f)",
            e.ref.Raw(), MsBetween(e.bornQpc, now), e.flightMs, hit ? "converted" : "destroyed", nearest, e.last.X,
            e.last.Y, e.last.Z);
}

void TickHostSet(int64_t now) {
    for (size_t i = g_set.size(); i-- > 0;) {
        Probed& e = g_set[i];
        void* const a = e.ref.Get();
        if (!a) {
            SayEnd(e, now);
            g_set[i] = g_set.back();
            g_set.pop_back();
            continue;
        }
        FVector p;
        if (E::TryGetRootLocationRaw(a, p)) {
            const double dt = (now - e.lastQpc) / Freq();
            if (dt > 0.0) {
                e.moving = Dist(p, e.last) / dt > kMovingCmS;
                if (e.moving) e.everMoved = true;
                else if (e.everMoved && e.flightMs < 0.f) e.flightMs = static_cast<float>(MsBetween(e.bornQpc, now));
            }
            e.last = p;
            e.lastQpc = now;
        }
        if (!e.nextRead && g_tickNo > e.bornTick) {
            e.nextRead = true;
            SayNextTick(a, e);
        }
    }
}

void Census(int64_t now) {
    if (g_set.empty()) {
        g_censusQpc = 0;
        return;
    }
    if (!g_censusQpc) g_censusQpc = now;
    if (MsBetween(g_censusQpc, now) < 1000.0) return;
    uint32_t moving = 0;
    double oldest = -1.0;
    for (const Probed& e : g_set) {
        if (!e.moving) continue;
        ++moving;
        const double age = MsBetween(e.bornQpc, now);
        if (age > oldest) oldest = age;
    }
    UE_LOGI("clump_probe: CENSUS births=%u alive=%zu moving=%u oldest_in_flight_ms=%.0f cost_us=%.0f refused=%u",
            g_bornSec, g_set.size(), moving, oldest, MsBetween(0, g_costQpc) * 1000.0, g_refused);
    g_bornSec = 0;
    g_costQpc = 0;
    g_censusQpc = now;
}

void TickMirrors() {
    if (g_mirrors.empty()) return;
    const uint64_t now = ::GetTickCount64();
    for (size_t i = g_mirrors.size(); i-- > 0;) {
        Mirror& m = g_mirrors[i];
        if (now < m.dueMs) continue;
        void* const a = m.ref.Get();
        if (!a) {
            UE_LOGI("clump_probe: MIRROR+1s eid=%u gone", m.eid);
        } else {
            FVector at, lin, ang;
            E::TryGetActorLocation(a, at);
            const bool vel = E::GetActorRootPhysicsVelocity(a, lin, ang);
            UE_LOGI("clump_probe: MIRROR+1s %p eid=%u moved=%.1f place=(%.1f %.1f %.1f) vel=(%.1f %.1f %.1f) sim=%d "
                    "held=%d%s",
                    a, m.eid, Dist(at, m.at), at.X, at.Y, at.Z, lin.X, lin.Y, lin.Z,
                    E::IsActorRootSimulatingPhysics(a) ? 1 : 0, coop::trash_native_hold::IsHeld(a) ? 1 : 0,
                    vel ? "" : " (velocity unread)");
        }
        g_mirrors[i] = g_mirrors.back();
        g_mirrors.pop_back();
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    if (!On() || !session) return;
    g_session = session;
    if (session->role() != coop::net::Role::Host || g_hooked || g_failed) return;
    const uint64_t now = ::GetTickCount64();
    if (now - g_triedAt < kRetryMs) return;
    g_triedAt = now;
    if (g_set.capacity() < kCap) g_set.reserve(kCap);
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowFinish);
    if (fn && UH::InstallPostHook(fn, &OnFinish)) {
        g_hooked = true;
        UE_LOGI("clump_probe: host finish hook installed on FinishSpawningActor");
    } else if (++g_tries >= kMaxTries) {
        g_failed = true;
        UE_LOGE("clump_probe: FinishSpawningActor did not resolve or take a post hook in %d tries; the host reads no "
                "birth", kMaxTries);
    }
}

void Tick() {
    if (!On() || !GT::IsGameThread()) return;
    const int64_t t0 = Qpc();
    ++g_tickNo;
    TickHostSet(t0);
    TickMirrors();
    Census(t0);
    g_costQpc += Qpc() - t0;
}

void OnMirrorApplied(void* actor, uint32_t elementId) {
    if (!On() || !actor || !R::IsLive(actor)) return;
    FVector at;
    E::TryGetActorLocation(actor, at);
    UE_LOGI("clump_probe: MIRROR %s %p %ls eid=%u root=%ls sim=%d held=%d place=(%.1f %.1f %.1f)", RoleText(), actor,
            R::ClassNameOf(actor).c_str(), elementId, RootClassOf(actor).c_str(),
            E::IsActorRootSimulatingPhysics(actor) ? 1 : 0, coop::trash_native_hold::IsHeld(actor) ? 1 : 0, at.X,
            at.Y, at.Z);
    if (g_mirrors.size() >= kMirrorCap) {
        UE_LOGW("clump_probe: MIRROR cap %zu reached -- this mirror gets no second reading", kMirrorCap);
        return;
    }
    Mirror m;
    m.ref.Set(actor);
    m.eid = elementId;
    m.at = at;
    m.dueMs = ::GetTickCount64() + kMirrorDelayMs;
    g_mirrors.push_back(m);
}

void OnDisconnect() {
    if (!On()) return;
    UE_LOGI("clump_probe: TOTAL births=%u refused=%u converted=%u destroyed=%u still_alive=%zu", g_bornTotal, g_refused,
            g_converted, g_destroyed, g_set.size());
    g_set.clear();
    g_mirrors.clear();
    g_censusQpc = 0;
    g_costQpc = 0;
    g_bornSec = 0;
    g_session = nullptr;
}

}  // namespace coop::dev::clump_probe
