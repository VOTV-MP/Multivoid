// coop/dev/generator_drill.cpp -- see coop/dev/generator_drill.h.

#include "coop/dev/generator_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/drill_hand.h"
#include "coop/interactables/generator_sync.h"
#include "coop/items/item_contents.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/remote_prop.h"
#include "coop/save/save_transfer.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/generator_portable.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>

namespace coop::dev::generator_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace G  = ue_wrap::generator_portable;
namespace GC = ue_wrap::gas_can;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace DR = coop::director;
namespace GS = coop::generator_sync;

constexpr const char* kTag = "generator";
constexpr const wchar_t* kCanClass = L"prop_gascan_C";
constexpr const wchar_t* kBigCanClass = L"prop_gascan_big_full_C";
constexpr const wchar_t* kStagedCanKey = L"drillcan_generator";   // the key the staged can carries, which the host counts
constexpr int kJoinSec = 480;       // the other peer's arrival
constexpr int kSignalSec = 240;     // a step of the other peer
constexpr int kCopySec = 40;        // a state reaches a copy: the send, the round trip, the apply
constexpr int kBurnSec = 90;        // the spin-up, then the fuel falling by a measurable amount
constexpr int kStillSec = 30;       // a spawned prop comes to rest
constexpr int kLeaveSec = 300;      // the client's first life ends, and the second is cut a world
constexpr int kGrabTries = 3;
constexpr float kFuelTol = 1.0f;    // a copy against the host's reading; a running generator burns 0.025 a second
constexpr float kBurnDrop = 0.1f;
constexpr float kCanFuel = 50.f;    // the plain can's load: its hold record without it loads empty
constexpr float kGenAheadCm = 150.f;   // the generator, and then the can, are set in front of the client's player
constexpr float kCanAheadCm = 70.f;
constexpr float kStillCm = 2.f;
constexpr int kStillReadings = 6;
constexpr float kCopyCm = 30.f;
constexpr float kGrabReachCm = 110.f;  // inside the use key's horizontal reach of about 113 cm

template <class Fn>
void OnGT(Fn&& fn) {
    ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); });
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }
std::string Narrow(const std::wstring& w) {
    std::string s;
    for (const wchar_t c : w) s.push_back(static_cast<char>(c));   // a prop key is ASCII
    return s;
}

double FieldOf(const std::string& text, const char* name, double none = -1.0) {
    const size_t at = text.find(name);
    return at == std::string::npos ? none : std::strtod(text.c_str() + at + std::strlen(name), nullptr);
}

// ---- the generator's copy on this peer ----

struct Reading {
    float fuel = -1.f;
    int active = -1;
};

void* GenOf(const std::wstring& key) {
    void* g = coop::prop_key_index::Find(key);
    return G::IsGenerator(g) ? g : nullptr;
}

Reading ReadOf(void* g) {
    Reading r;
    float fuel = 0.f;
    bool active = false;
    if (G::Read(g, fuel, active)) {
        r.fuel = fuel;
        r.active = active ? 1 : 0;
    }
    return r;
}

Reading Now(const std::wstring& key) {
    Reading r;
    OnGT([&] { r = ReadOf(GenOf(key)); });
    return r;
}

std::string Text(const Reading& r) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "fuel=%.2f active=%d", static_cast<double>(r.fuel), r.active);
    return buf;
}

Reading Parse(const std::string& text) {
    Reading r;
    r.fuel = static_cast<float>(FieldOf(text, "fuel="));
    r.active = static_cast<int>(FieldOf(text, "active="));
    return r;
}

GS::DrillView ViewNow() {
    GS::DrillView v;
    OnGT([&] { v = GS::ReadForDrill(); });
    return v;
}

// The join states the host queued for the generator of `key`, and the states this peer's copy of it applied: its own, so
// another generator's cannot cover a missing one.
unsigned long long JoinSentNow(const std::wstring& key) {
    unsigned long long n = 0;
    OnGT([&] { n = GS::JoinSentFor(key); });
    return n;
}

unsigned long long AppliedNow(const std::wstring& key) {
    unsigned long long n = 0;
    OnGT([&] { n = GS::AppliedFor(key); });
    return n;
}

// The local player's press of the switch, as the use key sends it.
bool Press(const std::wstring& key) {
    bool ran = false;
    OnGT([&] { ran = G::CallPress(GenOf(key), coop::players::Registry::Get().Local()); });
    return ran;
}

// ---- the verdict and the signals ----

// The end of the drill, said once: the other peer's waits read the `end` signal and stop silently.
void End(RV::Outcome outcome, const char* fmt, ...) {
    char what[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(what, sizeof(what), fmt, ap);
    va_end(ap);
    PS::Mark("end");
    RV::Say(kTag, outcome, "%s", what);
}

// The other peer's signal, or false: it ended the drill (it said why), or nothing came in the bound (INVALID, said here).
bool Next(const char* name, std::string& out, int seconds = kSignalSec) {
    std::string ended;
    PS::WaitFor(name, seconds, [&] { return PS::Peek(name, out) || PS::Peek("end", ended); }, false);
    if (PS::Peek(name, out)) return true;
    if (!PS::Peek("end", ended)) End(RV::Outcome::Invalid, "no '%s' from the other peer in %d s", name, seconds);
    return false;
}

// A wait on a state of this peer: false, with the drill ended INVALID, when it did not come in the bound.
template <class Pred>
bool Until(const char* what, int seconds, Pred pred) {
    if (PS::WaitFor(what, seconds, pred, false)) return true;
    End(RV::Outcome::Invalid, "%s: not within %d s", what, seconds);
    return false;
}

bool HostPuppetUp() {
    return Until("the announced world", kJoinSec, [] {
               bool ready = false;
               OnGT([&] { ready = coop::net_pump::HasAnnouncedWorldReady(); });
               return ready;
           }) &&
           Until("the host's puppet", 60, [] {
               bool have = false;
               OnGT([&] {
                   coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(0);
                   have = p && p->valid();
               });
               return have;
           });
}

bool CopyResolves(const std::wstring& key, const wchar_t* cls) {
    return Until("the prop the host named", 120, [&] {
        bool found = false;
        OnGT([&] {
            void* p = coop::prop_key_index::Find(key);
            found = p && R::IsLive(p) && R::ClassNameOf(p) == cls;
        });
        return found;
    });
}

// ---- HOST ----

// A prop of class `cls` spawned by its class resolver in front of the client's player, and its key (empty when the spawn
// failed or no key came); then still for kStillReadings readings.
std::wstring SpawnBeside(const wchar_t* cls, float aheadCm, float upCm, ue_wrap::FVector& rest) {
    ue_wrap::CachedObjRef actor;
    OnGT([&] {
        coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(1);
        void* who = p && p->valid() ? p->GetActor() : nullptr;
        ue_wrap::FVector at{};
        if (!who || !E::TryGetActorLocation(who, at)) return;
        const ue_wrap::FVector f = E::GetActorForwardVector(who);
        actor.Set(ue_wrap::item_spawn::Spawn(cls, {at.X + f.X * aheadCm, at.Y + f.Y * aheadCm, at.Z + upCm}));
    });
    if (!actor.Raw()) return {};
    std::wstring key;
    PS::WaitFor("the spawned prop's key", 10, [&] {
        OnGT([&] {
            if (void* a = actor.Get()) {
                std::wstring k = ue_wrap::prop::GetKeyString(a);
                if (!k.empty() && k != L"None") key = std::move(k);
            }
        });
        return !key.empty();
    }, false);
    if (key.empty()) return {};
    ue_wrap::FVector last{};
    int still = 0;
    const bool ok = PS::WaitFor("the spawned prop at rest", kStillSec, [&] {
        bool read = false;
        ue_wrap::FVector now{};
        OnGT([&] {
            void* a = actor.Get();
            read = a && E::TryGetActorLocation(a, now);
        });
        if (!read) return false;
        const float dx = now.X - last.X, dy = now.Y - last.Y, dz = now.Z - last.Z;
        still = std::sqrt(dx * dx + dy * dy + dz * dz) < kStillCm ? still + 1 : 0;
        last = now;
        rest = now;
        return still >= kStillReadings;
    }, false);
    return ok ? key : std::wstring();
}

// The client's copy follows the host's reading: the host names its reading, the client waits for its copy to read it and
// says what it read. False when the client's copy had not reached the host's state in the bound (INVALID, said here).
bool CopyFollowed(const char* leg, const Reading& host, const char* hostSignal, const char* clientSignal) {
    PS::Mark(hostSignal, Text(host));
    std::string shown;
    if (!Next(clientSignal, shown)) return false;
    UE_LOGI("generator: ARM %s the client's copy reads %s against the host's %s", leg, shown.c_str(), Text(host).c_str());
    if (shown.find("late") != std::string::npos) {
        End(RV::Outcome::Invalid, "%s: the client's copy did not reach the host's state in %d s (%s, the host's %s)", leg,
            kCopySec, shown.c_str(), Text(host).c_str());
        return false;
    }
    return true;
}

// One pour, said by the client and judged by the host: PASS only when the host did it once by the gain. `leg` names it.
bool JudgePour(const char* leg, const wchar_t* kind, const std::wstring& key, const Reading& before, const GS::DrillView& v0,
               float gained) {
    if (!(gained > 1.f)) {
        End(RV::Outcome::Invalid, "%s: the client's copy gained %.2f from %ls: nothing for the host to judge", leg,
            static_cast<double>(gained), kind);
        return false;
    }
    PS::WaitFor("the host judges the pour", kCopySec, [&] {
        const GS::DrillView v = ViewNow();
        return v.pours > v0.pours || v.refused > v0.refused;
    }, false);
    const GS::DrillView v = ViewNow();
    if (v.refused > v0.refused) {
        End(RV::Outcome::Fail, "%s: the host refused the pour of %.2f from %ls: %s (%llu for the can)", leg,
            static_cast<double>(gained), kind, v.lastRefusal, v.refusedCan - v0.refusedCan);
        return false;
    }
    if (v.pours == v0.pours) {
        End(RV::Outcome::Invalid, "%s: the host judged no pour in %d s", leg, kCopySec);
        return false;
    }
    const Reading after = Now(key);
    char what[200];
    std::snprintf(what, sizeof(what), "the client's copy gained %.2f; the host's fuel %.2f -> %.2f", static_cast<double>(gained),
                  static_cast<double>(before.fuel), static_cast<double>(after.fuel));
    const bool once = std::fabs(after.fuel - (before.fuel + gained)) <= kFuelTol;
    UE_LOGI("generator: ARM %s %s -- %s", leg, once ? "PASS" : "FAIL", what);
    if (!once) {
        End(RV::Outcome::Fail, "%s: the host took another amount than the client's copy gained: %s", leg, what);
        return false;
    }
    return CopyFollowed(leg, after, (std::string(leg) + "_host").c_str(), (std::string(leg) + "_client").c_str());
}

// g3b. The host drains ITS OWN copy of the can the client carries, by the can's own getFuel (a pour into a tank with room for
// all of it), and the client pours from the can it carries: the host holds nothing of that can, so it must refuse the pour as
// an empty can, and the tank must not rise. The content is then written back, a staging write since no game path gives a can
// fuel, for g3's pour of the same can. The red generator_carried_bound_off skips the judge's read of the can: FAIL here.
bool HostDrainedCanLeg(const std::wstring& key, const std::wstring& canKey) {
    constexpr float kDrainRoom = 1.0e6f;   // a tank with room for every unit of the can
    float content = 0.f, taken = 0.f, left = -1.f, seen = -1.f;
    bool drained = false, judged = false;
    OnGT([&] {
        void* can = coop::prop_key_index::Find(canKey);
        drained = can && GC::ReadAmount(can, content) && GC::CallGetFuel(can, 0.f, kDrainRoom, taken) &&
                  GC::ReadAmount(can, left);
        judged = coop::hand_item::CarriedGasCanContent(1, seen);
    });
    if (!drained || !(left <= 0.01f) || !judged || !(seen <= 0.01f)) {
        End(RV::Outcome::Invalid, "g3b: the host's copy of the carried can did not drain by its own getFuel (it held %.2f, took "
                                  "%.2f, left %.2f; the judge reads %.2f, carried=%d)", static_cast<double>(content),
            static_cast<double>(taken), static_cast<double>(left), static_cast<double>(seen), judged ? 1 : 0);
        return false;
    }
    const Reading f = Now(key);
    const GS::DrillView v = ViewNow();
    PS::Mark("g3b_go", Text(f));
    std::string t;
    if (!Next("g3b_poured", t)) return false;
    const float gained = static_cast<float>(FieldOf(t, "gained="));
    if (!(gained > 1.f)) {
        End(RV::Outcome::Invalid, "g3b: the client's copy gained %.2f from the carried can: nothing for the host to judge",
            static_cast<double>(gained));
        return false;
    }
    PS::WaitFor("the host judges the pour from the drained can", kCopySec, [&] {
        const GS::DrillView w = ViewNow();
        return w.pours > v.pours || w.refused > v.refused;
    }, false);
    const GS::DrillView w = ViewNow();
    const Reading after = Now(key);
    if (w.pours > v.pours || after.fuel > f.fuel + kFuelTol) {
        End(RV::Outcome::Fail, "g3b: the host took a pour of %.2f from a carried can it holds nothing of: the tank %.2f -> %.2f",
            static_cast<double>(gained), static_cast<double>(f.fuel), static_cast<double>(after.fuel));
        return false;
    }
    if (w.refusedEmpty == v.refusedEmpty) {
        // The exact-class red refuses a carried can as no can at all, which is its own FAIL: the can was never counted.
        if (w.refusedCan > v.refusedCan)
            End(RV::Outcome::Fail, "g3b: the host refused the carried can as no gas can: %s", w.lastRefusal);
        else if (w.refused > v.refused)
            End(RV::Outcome::Invalid, "g3b: the host refused the pour for another reason than the empty can: %s", w.lastRefusal);
        else
            End(RV::Outcome::Invalid, "g3b: the host judged no pour in %d s", kCopySec);
        return false;
    }
    UE_LOGI("generator: ARM g3b PASS -- the host refused a pour of %.2f from a carried can it holds %.2f of (it held %.2f): %s",
            static_cast<double>(gained), static_cast<double>(left), static_cast<double>(content), w.lastRefusal);
    if (!CopyFollowed("g3b", after, "g3b_host", "g3b_client")) return false;
    bool restored = false;
    OnGT([&] {
        void* can = coop::prop_key_index::Find(canKey);
        float back = 0.f;
        restored = can && GC::WriteAmount(can, content) && GC::ReadAmount(can, back) && std::fabs(back - content) < 0.01f;
    });
    if (!restored) {
        End(RV::Outcome::Invalid, "g3b: the host's copy of the carried can did not take its content back (%.2f)",
            static_cast<double>(content));
        return false;
    }
    return true;
}

// g1 to g3: the pour of a plain can in the hand, the switch, and the pour of a carried big can.
bool HostLegs(const std::wstring& key) {
    std::string t;
    // g1. The client pours the plain can in its hand.
    const Reading f1 = Now(key);
    const GS::DrillView v1 = ViewNow();
    PS::Mark("g1_go", Text(f1));
    if (!Next("g1_poured", t)) return false;
    if (!JudgePour("g1", L"the plain can", key, f1, v1, static_cast<float>(FieldOf(t, "gained=")))) return false;

    // g2. The client presses the switch: refused on its copy and asked, so its copy runs only when the host's state says so.
    const Reading f2 = Now(key);
    const GS::DrillView v2 = ViewNow();
    PS::Mark("g2_go", Text(f2));
    if (!Next("g2_pressed", t)) return false;
    if (t.find("ran=1") == std::string::npos) {
        End(RV::Outcome::Invalid, "g2: the client's press of the switch did not run");
        return false;
    }
    PS::WaitFor("the host judges the press", kCopySec, [&] {
        const GS::DrillView v = ViewNow();
        return v.presses > v2.presses || v.refused > v2.refused;
    }, false);
    const GS::DrillView w2 = ViewNow();
    if (w2.refused > v2.refused) {
        End(RV::Outcome::Fail, "g2: the host refused the client's press: %s", w2.lastRefusal);
        return false;
    }
    if (w2.presses == v2.presses) {
        End(RV::Outcome::Invalid, "g2: the host judged no press in %d s", kCopySec);
        return false;
    }
    if (!Until("g2: the host's generator runs and burns", kBurnSec, [&] {
            const Reading r = Now(key);
            return r.active == 1 && r.fuel <= f2.fuel - kBurnDrop;
        }))
        return false;
    const Reading h2 = Now(key);
    UE_LOGI("generator: ARM g2 PASS -- the host's generator runs: %s (was %s)", Text(h2).c_str(), Text(f2).c_str());
    if (!CopyFollowed("g2", h2, "g2_host", "g2_client")) return false;

    // g3. The client carries a big full can by the grab and pours it.
    ue_wrap::FVector canAt{};
    const std::wstring canKey = SpawnBeside(kBigCanClass, kCanAheadCm, 20.f, canAt);
    if (canKey.empty()) {
        End(RV::Outcome::Invalid, "g3: the host could not spawn a big full gas can in front of the client's player");
        return false;
    }
    char canText[160];
    std::snprintf(canText, sizeof(canText), "%s %.1f %.1f %.1f", Narrow(canKey).c_str(), canAt.X, canAt.Y, canAt.Z);
    UE_LOGI("generator: HOST spawned the big can '%ls' at rest", canKey.c_str());
    PS::Mark("g3_can", canText);
    if (!Next("g3_grabbed", t, 600)) return false;
    if (t != "ok") {
        End(RV::Outcome::Invalid, "g3: %s", t.c_str());
        return false;
    }
    if (!Until("g3: the client's carried can here", 30, [&] {
            bool carried = false;
            OnGT([&] { carried = coop::remote_prop::CarriesClassA(1, kCanClass); });
            return carried;
        }))
        return false;
    if (!HostDrainedCanLeg(key, canKey)) return false;
    const Reading f3 = Now(key);
    const GS::DrillView v3 = ViewNow();
    PS::Mark("g3_go", Text(f3));
    if (!Next("g3_poured", t)) return false;
    return JudgePour("g3", L"the carried big can", key, f3, v3, static_cast<float>(FieldOf(t, "gained=")));
}

// g4. The host switches the generator off by the game's verb and the client leaves. The host cuts the returning client a
// world, and only then switches the generator on again: from the cut on, a change reaches the joiner through the lanes'
// replays alone, so its copy can read the host's switch only from the join's state.
bool HostSwitchTo(const std::wstring& key, int want) {
    if (Press(key) && PS::WaitFor("the host's own press", 10, [&] { return Now(key).active == want; }, false)) return true;
    End(RV::Outcome::Invalid, "g4: the host's own press did not switch the generator %s (%s)", want ? "on" : "off",
        Text(Now(key)).c_str());
    return false;
}

void HostJoinLeg(const std::wstring& key) {
    if (!HostSwitchTo(key, 0)) return;
    const uint32_t life1Gen = harness::session_runtime::Session().peerGenerationForSlot(1);
    uint32_t capturesBefore = 0;
    OnGT([&] { capturesBefore = coop::save_transfer::WorldCapturesFor(1); });
    PS::Mark("g4_on", Text(Now(key)));
    std::string t;
    if (!Next("client_done", t)) return;
    PS::Mark("host_ack");   // now watching slot 1: life 1 may end
    if (!Until("g4: the client's life 1 gone from slot 1", kLeaveSec, [life1Gen] {
            auto& s = harness::session_runtime::Session();
            return !s.IsSlotConnected(1) || s.peerGenerationForSlot(1) != life1Gen;
        }))
        return;
    if (!Until("g4: the host cuts the returning client's world", kLeaveSec, [&] {
            bool cut = false;
            OnGT([&] { cut = coop::save_transfer::WorldTakenFor(1) && coop::save_transfer::WorldCapturesFor(1) > capturesBefore; });
            return cut;
        }))
        return;
    if (!HostSwitchTo(key, 1)) return;
    UE_LOGI("generator: HOST switched '%ls' on after the cut of the returning client's world: %s", key.c_str(),
            Text(Now(key)).c_str());
    const GS::DrillView j0 = ViewNow();
    const unsigned long long sentBefore = JoinSentNow(key);
    if (!Until("g4: the host's join replay runs", kLeaveSec, [&] { return ViewNow().joinCalls > j0.joinCalls; })) return;
    if (JoinSentNow(key) == sentBefore) {
        End(RV::Outcome::Fail, "g4: the host's join replay ran and queued no generator state, though '%ls' changed after the "
                               "cut of the joiner's world (%s)", key.c_str(), Text(Now(key)).c_str());
        return;
    }
    if (!Next("rejoin_ready", t, kJoinSec)) return;
    PS::Mark("e_key", Narrow(key));
    if (!Next("rejoin_done", t, kJoinSec)) return;
    const Reading r4 = Parse(t);
    const Reading h4 = Now(key);
    char what[220];
    std::snprintf(what, sizeof(what), "the rejoined client's copy reads %s (%.0f states applied); the host's %s", Text(r4).c_str(),
                  FieldOf(t, "applied="), Text(h4).c_str());
    if (!(FieldOf(t, "applied=") >= 1.0)) {
        End(RV::Outcome::Invalid, "g4: no state of the host reached the joiner's copy in %d s: %s", kCopySec, what);
        return;
    }
    const bool ok = r4.active == h4.active && std::fabs(r4.fuel - h4.fuel) <= kFuelTol;
    UE_LOGI("generator: ARM g4 %s -- %s", ok ? "PASS" : "FAIL", what);
    if (ok) End(RV::Outcome::Pass, "%s", what);
    else End(RV::Outcome::Fail, "g4: %s", what);
}

void RunHost() {
    std::string t;
    if (!Next("client_arrived", t, kJoinSec)) return;
    if (!Until("the client's puppet here", 60, [] {
            bool have = false;
            OnGT([&] {
                coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(1);
                have = p && p->valid();
            });
            return have;
        }))
        return;
    ue_wrap::FVector at{};
    const std::wstring key = SpawnBeside(L"prop_generatorP_C", kGenAheadCm, 60.f, at);
    if (key.empty()) {
        End(RV::Outcome::Invalid, "the host could not spawn a portable generator in front of the client's player");
        return;
    }
    UE_LOGI("generator: HOST spawned '%ls' at rest", key.c_str());
    // The client stages its can by its own hold record, so the host saw no take of it: its count is made here, as the take's.
    bool counted = false;
    OnGT([&] { counted = coop::item_contents::dev::SeedStaged(1, kStagedCanKey, kCanClass, kCanFuel); });
    if (!counted) {
        End(RV::Outcome::Invalid, "the host could not count the can the client stages");
        return;
    }
    PS::Mark("gen_key", Narrow(key));
    if (!Next("can_in_hand", t)) return;
    if (!Until("the client's gas can in hand here", 30, [&] {
            bool held = false;
            OnGT([&] { held = coop::hand_item::HeldClassIs(1, kCanClass); });
            return held;
        }))
        return;
    if (!HostLegs(key)) return;
    HostJoinLeg(key);
    UE_LOGI("generator: DONE on host");
}

// ---- CLIENT ----

bool CanInHand() {
    bool in = false;
    OnGT([&] {
        void* h = coop::hand_item::LocalHandActor();
        in = h && R::ClassNameOf(h) == kCanClass;
    });
    return in;
}

// The player's pour of the can it holds into this peer's copy, through the generator's own gascanFuel as the can's use does;
// the gate's watch on the call reads the fuel the copy gained and asks the host. The copy's gain, or -1 when the call did not
// run.
float Pour(const std::wstring& key, bool carried) {
    float gained = -1.f;
    OnGT([&] {
        void* g = GenOf(key);
        void* me = coop::players::Registry::Get().Local();
        void* can = carried ? (me ? DR::Grabbing(me) : nullptr) : coop::hand_item::LocalHandActor();
        void* fn = g ? R::FindDispatchFunctionCached(R::ClassOf(g), L"gascanFuel") : nullptr;
        const Reading before = ReadOf(g);
        if (!fn || !me || !can || before.fuel < 0.f) return;
        ue_wrap::ParamFrame f(fn);
        if (!f.valid() || !f.Set<void*>(L"gascan", can) || !f.Set<void*>(L"player", me) || !f.Set<bool>(L"back", false) ||
            !ue_wrap::Call(g, f))
            return;
        const Reading after = ReadOf(g);
        gained = after.fuel - before.fuel;
        UE_LOGI("generator: CLIENT pour from a %ls: the copy's fuel %.2f -> %.2f", R::ClassNameOf(can).c_str(),
                static_cast<double>(before.fuel), static_cast<double>(after.fuel));
    });
    return gained;
}

// Says what the copy reads once it follows the host's reading `hostText` (its fuel within kFuelTol of the host's, and the same
// switch), or `late` when it did not in the bound.
void ReportCopy(const std::wstring& key, const char* signal, const std::string& hostText) {
    const Reading host = Parse(hostText);
    const bool followed = PS::WaitFor("the copy at the host's state", kCopySec, [&] {
        const Reading r = Now(key);
        return std::fabs(r.fuel - host.fuel) <= kFuelTol && r.active == host.active;
    }, false);
    const Reading c = Now(key);
    UE_LOGI("generator: CLIENT copy %s (%s)", Text(c).c_str(), followed ? "follows" : "late");
    PS::Mark(signal, Text(c) + (followed ? "" : " late"));
}

// The director walks beside the can and the game's grab takes it, ticked until it answers; false with the cause in `why`.
bool GrabCan(const std::wstring& key, const ue_wrap::FVector& at, std::string& why) {
    if (!harness::autotest::meet::WalkToPoint(kTag, at, kGrabReachCm, "the big can")) {
        why = "the director could not walk to the big can";
        return false;
    }
    why = "no try ran";
    for (int attempt = 0; attempt < kGrabTries; ++attempt) {
        std::shared_ptr<DR::AimedGrab> grab;
        OnGT([&] {
            void* me = coop::players::Registry::Get().Local();
            void* p = coop::prop_key_index::Find(key);
            if (me && p) grab = std::make_shared<DR::AimedGrab>(me, p);
        });
        DR::GrabState st = DR::GrabState::Failed;
        for (int i = 0; grab && i < 1200; ++i) {
            OnGT([&] { st = grab->Tick(); });
            if (st != DR::GrabState::Working) break;
            ::Sleep(16);
        }
        if (st == DR::GrabState::Grabbed) return true;
        why = grab ? grab->Why() : "no can or player";
        UE_LOGI("generator: CLIENT grab try %d of the big can failed (%s)", attempt + 1, why.c_str());
    }
    why = "the grab took no big can in " + std::to_string(kGrabTries) + " tries (" + why + ")";
    return false;
}

void RunClient() {
    if (!HostPuppetUp()) return;
    PS::Mark("client_ready");
    if (!harness::autotest::meet::WalkToHost(kTag)) {
        End(RV::Outcome::Invalid, "the director could not walk the client to the host");
        return;
    }
    PS::Mark("client_arrived");
    std::string t;
    if (!Next("gen_key", t)) return;
    const std::wstring key = Widen(t);
    if (!CopyResolves(key, L"prop_generatorP_C")) return;
    OnGT([] { coop::dev::drill_hand::TakeIntoHandNow(L"gascan", kCanClass, &kCanFuel, kStagedCanKey); });
    if (!Until("the gas can in this hand", 20, [] { return CanInHand(); })) return;
    PS::Mark("can_in_hand");

    // g1.
    if (!Next("g1_go", t)) return;
    const float gained1 = Pour(key, false);
    UE_LOGI("generator: CLIENT poured the plain can: the copy gained %.2f", static_cast<double>(gained1));
    PS::Mark("g1_poured", "gained=" + std::to_string(gained1));
    if (!Next("g1_host", t)) return;
    ReportCopy(key, "g1_client", t);

    // g2: the press is refused on the copy and asked; the copy shows the switch when the host's state comes.
    if (!Next("g2_go", t)) return;
    const bool pressed = Press(key);
    UE_LOGI("generator: CLIENT pressed the switch (ran=%d)", pressed ? 1 : 0);
    PS::Mark("g2_pressed", pressed ? "ran=1" : "ran=0");
    if (!Next("g2_host", t)) return;
    ReportCopy(key, "g2_client", t);

    // g3.
    if (!Next("g3_can", t, 600)) return;
    std::string keyText;
    ue_wrap::FVector canAt{};
    std::istringstream canFact(t);
    if (!(canFact >> keyText >> canAt.X >> canAt.Y >> canAt.Z)) {
        End(RV::Outcome::Invalid, "g3: the host's fact about the big can does not parse: %s", t.c_str());
        return;
    }
    const std::wstring canKey = Widen(keyText);
    if (!CopyResolves(canKey, kBigCanClass)) return;
    const bool standing = PS::WaitFor("this peer's copy of the big can stands where the host's does", 60, [&] {
        bool there = false;
        OnGT([&] {
            ue_wrap::FVector now{};
            void* p = coop::prop_key_index::Find(canKey);
            there = p && E::TryGetActorLocation(p, now) && std::fabs(now.X - canAt.X) <= kCopyCm &&
                    std::fabs(now.Y - canAt.Y) <= kCopyCm && std::fabs(now.Z - canAt.Z) <= kCopyCm;
        });
        return there;
    }, false);
    std::string why;
    OnGT([] { coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr); });
    const bool empty = PS::WaitFor("this hand empty", 20, [] { return !CanInHand(); }, false);
    const bool grabbed = standing && empty && GrabCan(canKey, canAt, why);
    if (!standing) why = "this peer's copy of the big can does not stand where the host's does";
    else if (!empty) why = "the plain can would not leave this hand";
    PS::Mark("g3_grabbed", grabbed ? std::string("ok") : "the client's grab: " + why);
    if (!grabbed) return;
    // g3b: a pour from the carried can the host has drained; the host's refusal puts this copy back.
    if (!Next("g3b_go", t)) return;
    const float gained3b = Pour(key, true);
    UE_LOGI("generator: CLIENT poured the carried can the host drained: the copy gained %.2f", static_cast<double>(gained3b));
    PS::Mark("g3b_poured", "gained=" + std::to_string(gained3b));
    if (!Next("g3b_host", t)) return;
    ReportCopy(key, "g3b_client", t);
    if (!Next("g3_go", t)) return;
    const float gained3 = Pour(key, true);
    UE_LOGI("generator: CLIENT poured the big can it carries: the copy gained %.2f", static_cast<double>(gained3));
    PS::Mark("g3_poured", "gained=" + std::to_string(gained3));
    if (!Next("g3_host", t)) return;
    ReportCopy(key, "g3_client", t);

    // g4: this life's end, as the woodchipper drill's: the DONE line is the rig's cue to kill it.
    if (!Next("g4_on", t)) return;
    PS::Mark("client_done", "left");
    if (!Next("host_ack", t, 60)) return;
    OnGT([] {
        auto& s = harness::session_runtime::Session();
        if (s.running()) coop::net_pump::FleeAfterNativeMenuTravel(s, "generator drill: life 1 leaves for the rejoin");
    });
    PS::WaitFor("this life's session stopped", 15, [] { return !harness::session_runtime::Session().running(); }, false);
    UE_LOGI("generator: DONE on client");
}

// The second life: the copy after the host's first state applied here, the world's cut and the join's state in between.
void RunRejoin() {
    if (!HostPuppetUp()) return;
    PS::Mark("rejoin_ready");
    std::string keyText;
    if (!Next("e_key", keyText, 120)) return;
    const std::wstring key = Widen(keyText);
    if (!CopyResolves(key, L"prop_generatorP_C")) return;
    PS::WaitFor("a state of the host applied here", kCopySec, [&] { return AppliedNow(key) > 0; }, false);
    const Reading r = Now(key);
    char text[96];
    std::snprintf(text, sizeof(text), "%s applied=%llu", Text(r).c_str(), AppliedNow(key));
    UE_LOGI("generator: REJOIN the copy reads %s", text);
    PS::Mark("rejoin_done", text);
    UE_LOGI("generator: REJOIN DONE");
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    if (!harness::autotest::IsClientRole()) RunHost();
    else if (coop::config::ReadEnv("VOTVCOOP_GENERATOR_DRILL_REJOIN") == "1") RunRejoin();
    else RunClient();
    return 0;
}

}  // namespace coop::dev::generator_drill
