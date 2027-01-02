// coop/dev/atv_seat_drill_crash.cpp -- the ATV seat drill's `crash` run: three peers, the first client driving, the second in
// passenger seat 1 and the host in seat 2; see coop/dev/atv_seat_drill.h.
//   c1 C1 drives, C2 and H board    c2 a hard crash with the seat belt fitted: nobody leaves    c3 the same with no belt: the
//   driver and both passengers are thrown    c4 all board again, C1 gets off, the host's ATV explodes: both passengers are thrown
// The crash is the game's own `impulse` on the driving machine and the explosion its own `explode` on the host's, each with the
// ATV's `interpVel` set to a known velocity, so the speed a passenger is thrown at says whose it was.

#include "atv_seat_drill_detail.h"

#include "coop/interactables/atv_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <cstdint>
#include <string>

namespace coop::dev::atv_seat_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
using ue_wrap::FVector;

constexpr uint8_t F = kFree;
constexpr float kImpulse = 2.2e6f;               // over the 2.0e6 (4 x 500000) above which `impulse` throws the driver
constexpr float kVelX = 600.f, kVelZ = 300.f;    // the ATV's velocity at the crash, cm/s
constexpr float kThrownCmS = 335.4f;             // half its length, as the game throws the driver
constexpr float kThrownSlackCmS = 5.f;

bool AwaitOccupant(uint8_t who) {
    return PollFn("the host's table to name the driver", kEventS, [who] {
        bool is = false;
        OnGt([&] {
            coop::atv_sync::TableView table;
            is = coop::atv_sync::ReadTable(g_key, table) && table.occupantSlot == who;
        });
        return is ? 1 : 0;
    });
}

// The driver's machine runs the ATV until it rests; an explosion on the host's copy before that is no explosion.
bool AwaitHostRuns() {
    return PollFn("the ATV back with the host", kEventS, [] {
        bool is = false;
        OnGt([&] {
            coop::atv_sync::TableView table;
            is = coop::atv_sync::ReadTable(g_key, table) && table.occupantSlot == kFree && table.syncerSlot == 0;
        });
        return is ? 1 : 0;
    });
}

// The ATV's velocity as its own tick would hold it, and the game's own function that throws; both in one game-thread call,
// since the tick writes the velocity again.
bool Hit(const wchar_t* fn, const wchar_t* param, const FVector& value, int belt, float& before, float& after) {
    bool ran = false;
    before = AD::ReadVitals(g_key).health;
    OnGt([&] {
        void* const atv = AD::Atv(g_key);
        void* const f = atv ? R::FindDispatchFunctionCached(R::ClassOf(atv), fn) : nullptr;
        const int32_t vel = atv ? R::FindPropertyOffset(R::ClassOf(atv), L"interpVel") : -1;
        int32_t off = -1;
        uint8_t mask = 0;
        if (!f || vel < 0 || !R::FindBoolProperty(R::ClassOf(atv), L"hasBelt", off, mask) || off < 0 || !mask) return;
        uint8_t* const base = static_cast<uint8_t*>(atv);
        *reinterpret_cast<FVector*>(base + vel) = FVector{kVelX, 0.f, kVelZ};
        if (belt >= 0) base[off] = static_cast<uint8_t>(belt ? base[off] | mask : base[off] & ~mask);
        ue_wrap::ParamFrame frame(f);
        ran = frame.valid() && frame.Set<FVector>(param, value) && ue_wrap::Call(atv, frame);
    });
    after = AD::ReadVitals(g_key).health;
    if (!ran) Invalid("the ATV's own function did not run");
    return ran;
}

// This passenger's throw after `cursor`, at the speed the ATV's velocity gives and with the seat ended inside it.
bool JudgeThrown(const std::string& step, uint32_t cursor, bool already) {
    const int32_t tag = Tag();
    DE::Rec r;
    const auto next = [&] { return NextRec(DE::kThrown, cursor, [tag](const DE::Rec& x) { return x.i1 == tag; }, r); };
    // The host's own throw runs before the driver's leave is judged, so once the table shows no driver it has run or never will.
    if (already ? !next() : !PollFn("this passenger's throw", kEventS, [&] { return next() ? 1 : 0; })) {
        if (already) Fail(step, "throw_off", "the driver is off the ATV and this passenger was not thrown");
        return false;
    }
    if (r.i2 != 1) {
        Fail(step, "", "the throw ran and left this passenger in its seat");
        return false;
    }
    if (std::fabs(r.f0 - kThrownCmS) > kThrownSlackCmS) {
        Fail(step, "", "thrown at " + std::to_string(static_cast<int>(r.f0)) + " cm/s, the ATV's velocity gives " +
                           std::to_string(static_cast<int>(kThrownCmS)));
        return false;
    }
    bool ragdoll = false, dead = false;
    OnGt([&] { E::ReadMainPlayerRagdollState(AD::Me(), ragdoll, dead); });
    StepPass(step, "thrown off at " + std::to_string(static_cast<int>(r.f0)) + " cm/s, ragdoll=" + (ragdoll ? "1" : "0"));
    return true;
}

bool GetUp() {
    OnGt([] { E::ForceMainPlayerGetUp(AD::Me()); });
    return PollFn("the player out of the ragdoll", kEventS, [] {
        bool up = false;
        OnGt([&] {
            bool ragdoll = true, dead = false;
            up = E::ReadMainPlayerRagdollState(AD::Me(), ragdoll, dead) && !ragdoll;
            if (!up) E::ForceMainPlayerGetUp(AD::Me());
        });
        return up ? 1 : 0;
    });
}

// One passenger boards; the driving client, which gets no block of its own ATV but the one the change brings, arms first.
bool BoardOne(const std::string& id, Role who, uint8_t seat, const Rows& before, const Rows& expect) {
    std::string t;
    const Since change{DE::Count(DE::kPassengerRows), true, before};
    if (MyRole() == kC1) PS::Mark(Mk(id, "armed").c_str());
    if (MyRole() == kHost) {
        if (!AwaitMark(Mk(id, "armed"), t, kSignalS + kWalkS)) return false;
        if (who == kHost) {
            if (!Board(id, seat)) return false;
        } else {
            Go(id);
            if (!AwaitAct(id, t)) return false;
        }
        Done(id);
    } else if (MyRole() == who) {
        if (!AwaitGo(id) || !Board(id, seat)) return false;
        ActDone(id, "seated");
    }
    return Settle(id, id, expect, "", MyRole() == kC1 ? &change : nullptr) && (MyRole() != kHost || AwaitOks(id));
}

// The first client in the driver's seat with the ATV parked, then the second client in seat 1 and the host in seat 2.
bool AllAboard(const std::string& id) {
    std::string t, why;
    if (MyRole() == kC1) {
        if (!AwaitGo(id + "d")) return false;
        if (!AD::WalkToAtv(g_key, why)) {
            Invalid(why);
            return false;
        }
        if (!SitDriver()) {
            Invalid("the client's seat verb did not seat it as the driver");
            return false;
        }
        if (!Park()) return false;
        ActDone(id + "d", "seated");
    } else if (MyRole() == kHost) {
        Go(id + "d");
        if (!AwaitAct(id + "d", t) || !AwaitOccupant(kC1)) return false;
    }
    return BoardOne(id + "a", kC2, 1, MakeRows(F, F, F), MakeRows(kC2, F, F)) &&
           BoardOne(id + "b", kHost, 2, MakeRows(kC2, F, F), MakeRows(kC2, kHost, F));
}

// c2: the belt. The crash is real when it cost the ATV health; the driver and both passengers keep their seats.
bool Belted() {
    std::string t;
    const uint32_t thrown = DE::Count(DE::kThrown);
    if (MyRole() == kC1) {
        float before = 0.f, after = 0.f;
        if (!AwaitGo("c2") || !Hit(L"impulse", L"value", FVector{kImpulse, 0.f, 0.f}, 1, before, after)) return false;
        if (after >= before) {
            Invalid("the crash cost the ATV no health, so it was none");
            return false;
        }
        if (!AD::ReadVitals(g_key).seated) {
            Fail("c2", "", "the belted driver was thrown");
            return false;
        }
        ActDone("c2", "crashed");
        SayOk("c2");
        return true;
    }
    if (MyRole() == kHost) {
        Go("c2");
        if (!AwaitAct("c2", t)) return false;
        Done("c2");
    }
    if (!Settle("c2", "c2", MakeRows(kC2, kHost, F), "")) return false;
    if (DE::Count(DE::kThrown) != thrown) {
        Fail("c2", "", "a passenger was thrown off a belted ATV");
        return false;
    }
    return MyRole() != kHost || AwaitOks("c2");
}

// c3: no belt.
bool Unbelted() {
    std::string t;
    const uint32_t thrown = DE::Count(DE::kThrown);
    if (MyRole() == kC1) {
        float before = 0.f, after = 0.f;
        if (!AwaitGo("c3") || !Hit(L"impulse", L"value", FVector{kImpulse, 0.f, 0.f}, 0, before, after)) return false;
        if (!PollFn("the driver thrown", kEventS, [] { return AD::ReadVitals(g_key).seated ? 0 : 1; }) || !GetUp()) return false;
        ActDone("c3", "crashed");
    } else {
        if (MyRole() == kHost) {
            Go("c3");
            if (!AwaitOccupant(kFree)) return false;
        }
        if (!JudgeThrown("c3", thrown, MyRole() == kHost) || !GetUp()) return false;
        if (MyRole() == kC2) PS::Mark("c3_up");
        else if (!AwaitAct("c3", t) || !AwaitMark("c3_up", t, kSignalS)) return false;
        else Done("c3");
    }
    return Settle("c3", "c3", MakeRows(F, F, F), "") && (MyRole() != kHost || AwaitOks("c3"));
}

// c4: the driver gets off, so the ATV is the host's, and it explodes. The blast may kill, so the throw alone is judged.
bool Explosion() {
    std::string t, why;
    const uint32_t thrown = DE::Count(DE::kThrown);
    if (MyRole() == kC1) {
        if (!AwaitGo("c4")) return false;
        if (!AD::Leave(g_key, why)) {
            Invalid(why);
            return false;
        }
        ActDone("c4", "left");
        return true;
    }
    if (MyRole() == kC2) {
        if (!JudgeThrown("c4", thrown, false)) return false;
        PS::Mark("c4_thrown");
        return true;
    }
    float before = 0.f, after = 0.f;
    Go("c4");
    if (!AwaitAct("c4", t) || !AwaitHostRuns()) return false;
    if (!Hit(L"explode", L"fullBody", FVector{0.f, 0.f, 250.f}, -1, before, after)) return false;
    if (!JudgeThrown("c4", thrown, true) || !AwaitMark("c4_thrown", t, kSignalS)) return false;
    return PollFn("both passenger rows free", kEventS, [] {
        Rows rows;
        return ReadRows(rows) && rows.seat[0] == F && rows.seat[1] == F && rows.seat[2] == F ? 1 : 0;
    });
}

}  // namespace

bool CrashSteps() { return AllAboard("c1") && Belted() && Unbelted() && AllAboard("c5") && Explosion(); }

}  // namespace coop::dev::atv_seat_drill::detail
