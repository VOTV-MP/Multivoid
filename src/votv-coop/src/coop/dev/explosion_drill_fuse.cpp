// coop/dev/explosion_drill_fuse.cpp -- see coop/dev/explosion_drill_internal.h.
//
// The fuse arm (fuse_client): the client throws three explosives from its hand, each after the leg before it is over: a
// grenade, a pipe bomb, and a grenade with 0.05 s of fuse left, which ends before the host can have answered. The host
// holds each copy's fuse 0.5 s longer (the third's it sets to 0.5 s), so the client's copy reaches its end first: a copy
// that ended by its own fuse takes the host's with it. A leg is over on the client once a blast of the host's was applied
// there since the throw and no copy of the class that the throw brought stands there, the hand's left out. PASS is the
// client's, after the third leg; FAIL is the host's, for a thrown explosive that ended with no blast; a leg that could
// not be walked or judged is INVALID.

#include "coop/dev/explosion_drill_internal.h"

#include "explosion_drill_source.h"  // the source arms' legs and hand verbs (co-located private header)

#include "coop/dev/drill_hold.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::explosion_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace ES = coop::explosion_sync;
namespace PD = coop::prop_drop_intent;
namespace DH = coop::dev::drill_hold;

constexpr int   kThrows = 3;
constexpr int   kShortThrow = 2;         // the one thrown with kShortFuse left
constexpr float kShortFuse = 0.05f;      // s
constexpr float kHostHold = 0.5f;        // s
constexpr Kind  kThrowKind[kThrows] = {Kind::Grenade, Kind::Pipebomb, Kind::Grenade};
constexpr const char* kHostTag = "[EXPLOSION-DRILL] fuse role=host";

// The client's half. The leg's own steps are the source arms' (g_src.step).
struct Thrower {
    bool              ready = false, done = false;
    int               leg = 0;
    Clock::time_point at{}, thrownAt{};
    uint32_t          applied0 = 0;   // the host's blasts applied here before the throw
};

// One thrown prop on the host.
struct Row {
    ue_wrap::CachedObjRef ref;
    std::wstring          key, cls;
    uint32_t              captured0 = 0;  // the host's explosion captures at its birth
    bool                  held = false, ended = false;
};
struct Judge {
    bool              active = false, joined = false, done = false;
    int               rows = 0, passed = 0, guardedAt = -1;
    int               invincBefore = -1;
    Clock::time_point at{};
    Row               row[kThrows];
};

Thrower g_t;
Judge   g_j;

float* FloatOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<uint8_t*>(obj) + off) : nullptr;
}

uint32_t Applied() {
    const ES::Counters c = ES::GetCounters();
    return c.applied[0] + c.applied[1] + c.applied[2];
}

// ---- the client ----

void ClientInvalid(const char* why) {
    UE_LOGW("rig: VERDICT explosion-fuse INVALID -- client throw %d: %s", g_t.leg + 1, why);
    Unguard();
    g_t.done = true;
}

void StartLeg() {
    g_src.r = Reading{};
    g_src.aim = g_src.B;
    Enter(LStep::Begin);
}

// The actors of `cls` that stand here and did not at the throw, the hand's left out. The index is brought current first,
// so a birth of this tick counts; a destroyed actor stays listed until the engine collects it, so each is asked.
int CopiesHere(const wchar_t* cls) {
    OI::DrainAll();
    g_scan.clear();
    Count(cls, true, &g_scan);
    int n = 0;
    for (void* a : g_scan)
        if (R::IsLive(a) && !coop::hand_item::IsHandAxisActor(a)) ++n;
    return n;
}

// The throw, with the third leg's fuse shortened on the held item first; the thrown actor is a new one of its class.
void ThrowStep(const LegDef& d, void* player) {
    void* held = HeldOf(player, d.cls);
    if (!held) return ClientInvalid("the held actor is gone before the throw");
    if (g_t.leg == kShortThrow) {
        float* const timer = FloatOf(held, L"timer");
        if (!timer) return ClientInvalid("the grenade's timer is unreadable");
        *timer = kShortFuse;
    }
    OI::DrainAll();   // what stands before the throw is all in the snapshot
    SnapshotPre();
    g_t.applied0 = Applied();
    Act2(d, player);
    if (g_src.r.skip) return;
    g_t.thrownAt = Clock::now();
    if (!CopiesHere(d.cls)) ClientInvalid("no thrown actor stood after the throw");
}

void AwaitEnd(const LegDef& d) {
    const uint32_t blasts = Applied() - g_t.applied0;
    if (!blasts) {
        if (Past(g_t.thrownAt, kBound)) ClientInvalid("no blast of the host's was applied here");
        return;
    }
    if (CopiesHere(d.cls)) {
        if (Past(g_t.thrownAt, kBound)) ClientInvalid("a copy is still here");
        return;
    }
    Info("fuse role=client leg=%d cls=%ls over ms=%lld blasts=%u", g_t.leg + 1, d.cls, Since(g_t.thrownAt), blasts);
    if (++g_t.leg < kThrows) return StartLeg();
    UE_LOGI("rig: VERDICT explosion-fuse PASS -- three thrown explosives blasted on the host and none is left here");
    Unguard();
    g_t.done = true;
}

// ---- the host ----

void HostEnd() {
    DH::Put(coop::players::Registry::Get().Local(), L"startInvinc", g_j.invincBefore, kHostTag);
    g_j.done = true;
}

// A client's throw the host accepted (the lane's own consumer call: it only reads).
void OnBirth(uint8_t /*slot*/, PD::BirthSource source, const std::wstring& key, const std::wstring& cls, void* actor) {
    if (!g_j.active || g_j.done || g_j.rows >= kThrows || source != PD::BirthSource::DropIntent) return;
    if (cls != L"prop_grenade_C" && cls != L"prop_pipebomb_C") return;
    Row& r = g_j.row[g_j.rows++];
    r.ref.Set(actor);
    r.key = key;
    r.cls = cls;
    r.captured0 = ES::GetCounters().captured;
}

// Once the copy's fuse runs: its counter above 0, and for the pipe bomb its `active` too, whose `time` stands at the
// class's default until the thrower's record lands.
void HoldFuse(Row& r, int index, void* prop) {
    const bool pipe = r.cls == L"prop_pipebomb_C";
    float* const counter = FloatOf(prop, pipe ? L"time" : L"timer");
    if (!counter || !(*counter > 0.f)) return;
    bool active = false;
    if (pipe && !(ReadBool(prop, L"active", active) && active)) return;
    *counter = index == kShortThrow ? kHostHold : *counter + kHostHold;
    r.held = true;
    Info("fuse role=host cls=%ls key=%ls held +0.5", r.cls.c_str(), r.key.c_str());
}

}  // namespace

void FuseClientTick() {
    Thrower& t = g_t;
    if (t.done) return;
    void* player = coop::players::Registry::Get().Local();
    if (t.at == Clock::time_point{}) t.at = Clock::now();
    if (!t.ready) {
        const Fix f = ComputeB(player, player, g_src.B);
        if (f == Fix::Blocked) return ClientInvalid("fixture blocked");
        if (f == Fix::NoTrace) return ClientInvalid("fixture trace unresolvable");
        if (f == Fix::Wait) {
            if (Past(t.at, kBound)) ClientInvalid("fixture unreadable");
            return;
        }
        t.ready = true;
        return StartLeg();
    }
    if (!player) return;
    if (g_src.r.skip) return ClientInvalid(g_src.r.skip);
    const LegDef& d = *LegOf(kThrowKind[t.leg]);
    switch (g_src.step) {
    case LStep::Begin:
        if (Guard(false)) {
            if (Late(kStepBound)) ClientInvalid("the guard could not be held");
            return;
        }
        return BeginItem(d);
    case LStep::Held:
        if (HeldOf(player, d.cls)) return Enter(LStep::Aim);
        if (Late(kStepBound)) ClientInvalid("the hand never held the item");
        return;
    case LStep::Aim: return Aim(player);
    case LStep::Act: return Act(d, player);
    case LStep::Act2: return ThrowStep(d, player);
    case LStep::Birth: return AwaitEnd(d);
    default: return ClientInvalid("an unexpected step");
    }
}

void FuseHostTick(coop::net::Session& s) {
    Judge& j = g_j;
    if (j.done) return;
    if (!j.active) {
        PD::SubscribeBirthAccepted(&OnBirth);
        j.active = true;
        j.at = Clock::now();
    }
    if (!j.joined) {
        if (!s.IsSlotWorldReady(1)) {
            if (!Past(j.at, kJudgeBound)) return;
            UE_LOGW("rig: VERDICT explosion-fuse INVALID -- the client never became world-ready");
            return HostEnd();
        }
        j.joined = true;
        j.at = Clock::now();
    }
    // The blasts land beside the host's player too: it is held whole, asked again at each new throw.
    if (j.guardedAt != j.rows &&
        DH::Hold(coop::players::Registry::Get().Local(), L"startInvinc", j.invincBefore, 0, kHostTag))
        j.guardedAt = j.rows;
    for (int i = 0; i < j.rows; ++i) {
        Row& r = j.row[i];
        if (r.ended) continue;
        if (void* prop = r.ref.Get()) {
            if (!r.held) HoldFuse(r, i, prop);
            continue;
        }
        r.ended = true;
        if (ES::GetCounters().captured <= r.captured0) {
            UE_LOGW("rig: VERDICT explosion-fuse FAIL -- %ls %ls ended with no blast", r.cls.c_str(), r.key.c_str());
            return HostEnd();
        }
        if (!r.held) Info("fuse role=host cls=%ls key=%ls blasted before its fuse was held", r.cls.c_str(), r.key.c_str());
        ++j.passed;
    }
    if (j.passed == kThrows) {
        Info("fuse role=host three blasts");
        return HostEnd();
    }
    if (!Past(j.at, kJudgeBound)) return;
    UE_LOGW("rig: VERDICT explosion-fuse INVALID -- %d of %d throws reached the host, %d blasted", j.rows, kThrows,
            j.passed);
    HostEnd();
}

void FuseReset() {
    if (g_j.active && !g_j.done) HostEnd();
    g_t = Thrower{};
    g_j = Judge{};
}

}  // namespace coop::dev::explosion_drill::detail
