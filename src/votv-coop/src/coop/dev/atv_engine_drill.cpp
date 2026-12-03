// coop/dev/atv_engine_drill.cpp -- see coop/dev/atv_engine_drill.h. The host reads its own copy's engine loop at the events the
// seat table announces (each record is written after every subscriber ran, so the read follows the engine's start or stop); the
// client does what a player does: walks to the ATV, sits, holds the throttle, lets go and gets off.

#include "coop/dev/atv_engine_drill.h"

#include "atv_gate_drill_detail.h"   // co-located private header of the gate drill: ChooseAtv and CopyResolves
#include "atv_seat.h"                // co-located private header: the game's own seat verb

#include "coop/dev/atv_drive.h"
#include "coop/interactables/atv_drill_events.h"
#include "coop/interactables/atv_sync.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest.h"   // IsClientRole
#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/atv.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace coop::dev::atv_engine_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace AD = coop::dev::atv_drive;
namespace DE = coop::atv_drill_events;
namespace RV = coop::rig_verdict;
namespace A  = ue_wrap::atv;
using AD::OnGt;

constexpr const char* kTag = "atv-engine";
constexpr uint8_t kSlotDriver = 1;
constexpr uint8_t kNoSeat = 0xFF;
constexpr int kJoinS = 480;     // the client's boot, join and world load
constexpr int kWalkS = 420;     // the client's director walk
constexpr int kSignalS = 240;   // a step of the other peer, or an event the seat table announces
const char kEndMark[] = "engine_end";

std::atomic<bool> g_ended{false};
bool g_host = false;
std::wstring g_key;

const char* Me() { return g_host ? "host" : "client"; }

// The run's end, said once by the peer that decided it and marked for the other: 'F' FAIL, 'I' INVALID, 'P' PASS.
void End(char kind, const std::string& text) {
    if (g_ended.exchange(true)) return;
    PS::Mark(kEndMark, std::string(1, kind) + " " + text);
    RV::Say(kTag, kind == 'F' ? RV::Outcome::Fail : kind == 'P' ? RV::Outcome::Pass : RV::Outcome::Invalid, "%s",
            text.c_str());
}

bool Aborted() {
    if (g_ended.load()) return true;
    std::string text;
    if (!PS::Peek(kEndMark, text)) return false;
    g_ended.store(true);
    UE_LOGI("atv-engine: the run was ended by the other peer: %s", text.c_str());
    return true;
}

void Fail(int step, const std::string& why) {
    UE_LOGI("atv-engine: step %d on the %s FAIL: %s", step, Me(), why.c_str());
    End('F', "step " + std::to_string(step) + " on the " + Me() + ": " + why);
}

void Invalid(const std::string& why) {
    UE_LOGI("atv-engine: INVALID on the %s: %s", Me(), why.c_str());
    End('I', std::string("on the ") + Me() + ": " + why);
}

// Polls `fn` each step: 1 done, 0 not yet. False when the run ended or the bound passed (INVALID said).
bool PollFn(const char* what, int boundS, const std::function<int()>& fn) {
    for (int i = 0; i < boundS * 10; ++i) {
        if (Aborted()) return false;
        if (fn() > 0) return true;
        PS::detail::SleepStep();
    }
    if (!Aborted()) Invalid(std::string(what) + " not within " + std::to_string(boundS) + " s");
    return false;
}

bool AwaitMark(const char* name, std::string& out, int boundS) {
    UE_LOGI("atv-engine: the %s waits for '%s' (%d s)", Me(), name, boundS);
    return PollFn(name, boundS, [&] { return PS::Peek(name, out) ? 1 : 0; });
}

bool WorldReady() {
    return PollFn("the announced world", kJoinS, [] {
        bool ready = false;
        OnGt([&] { ready = coop::net_pump::HasAnnouncedWorldReady(); });
        return ready ? 1 : 0;
    });
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (const wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

bool LoopActive() {
    bool on = false;
    OnGt([&] { on = A::EngineLoopActive(AD::Atv(g_key)); });
    return on;
}

bool ThrottleShown() {
    bool on = false;
    OnGt([&] { on = A::GetThrottle(AD::Atv(g_key)); });
    return on;
}

// The seat table's next announced change of this ATV after `cursor` that takes the seat from `before` to `after`
// (kNoSeat for either side means free). The record is written after every subscriber of the change ran.
bool AwaitSeatChange(uint32_t& cursor, bool toDriver) {
    const int32_t tag = DE::KeyTag(g_key);
    return PollFn(toDriver ? "the seat change to the driver" : "the seat change to empty", kSignalS, [&] {
        DE::Rec r;
        while (DE::Next(DE::kSeatChange, cursor, r)) {
            if (r.i3 != tag) continue;
            const uint8_t before = static_cast<uint8_t>((r.i0 >> 8) & 0xFF), after = static_cast<uint8_t>(r.i0 & 0xFF);
            if (toDriver ? after == kSlotDriver : (before == kSlotDriver && after == kNoSeat)) return 1;
        }
        return 0;
    });
}

bool RunHost() {
    std::string t, why;
    if (!AwaitMark("c_ready", t, kJoinS)) return false;
    g_key = coop::dev::atv_gate_drill::detail::ChooseAtv();
    if (g_key.empty()) {
        Invalid("the world holds no ATV a route from the host reaches");
        return false;
    }
    UE_LOGI("atv-engine: the host's ATV key='%ls'", g_key.c_str());
    PS::Mark("atv-key", Narrow(g_key));
    if (!AwaitMark("c_at_atv", t, kWalkS)) return false;
    // The baseline: with no driver the copy's loop is off, or its start could not be told from what was already there.
    if (LoopActive()) {
        Invalid("the copy's engine loop is active before any seat, so its start could not be told");
        return false;
    }
    uint32_t cursor = DE::Count(DE::kSeatChange);
    PS::Mark("h_base");

    if (!AwaitSeatChange(cursor, true)) return false;
    if (!LoopActive()) {
        Fail(1, "the seat was announced as the client's and this copy's engine loop is not active");
        return false;
    }
    UE_LOGI("atv-engine: step 1 PASS: the copy's engine loop is active at the driver's seat change");

    if (!AwaitMark("c_driving", t, kSignalS)) return false;
    if (!PollFn("the driver's throttle shown on the copy", kSignalS, [] { return ThrottleShown() ? 1 : 0; })) return false;
    if (!LoopActive()) {
        Fail(2, "the driver's throttle is shown on this copy and its engine loop is not active");
        return false;
    }
    UE_LOGI("atv-engine: step 2 PASS: the driver's throttle is shown and the copy's engine loop is active");
    PS::Mark("h_driving_ok");

    if (!AwaitSeatChange(cursor, false)) return false;
    if (LoopActive()) {
        Fail(3, "the seat was announced empty and this copy's engine loop is still active");
        return false;
    }
    UE_LOGI("atv-engine: step 3 PASS: the copy's engine loop is off at the seat's change to empty");
    End('P', "the engine loop of the host's copy was active from the client's seat to its dismount, with its throttle shown");
    return true;
}

bool RunClient() {
    std::string t, why;
    if (!WorldReady()) return false;
    PS::Mark("c_ready");
    if (!AwaitMark("atv-key", t, kSignalS)) return false;
    g_key.assign(t.begin(), t.end());
    if (!coop::dev::atv_gate_drill::detail::CopyResolves(g_key)) {
        Invalid("this peer's copy of the host's ATV is not indexed");
        return false;
    }
    if (!AD::WalkToAtv(g_key, why)) {
        Invalid(why);
        return false;
    }
    PS::Mark("c_at_atv");
    if (!AwaitMark("h_base", t, kSignalS)) return false;

    coop::dev::atv_seat::SitTry sit;
    bool seated = false;
    PS::WaitFor("the seat verb finishes", 40, [&] {
        bool done = false;
        OnGt([&] {
            void* atv = AD::Atv(g_key);
            void* me = AD::Me();
            done = atv && me && coop::dev::atv_seat::TrySit(me, atv, sit);
            seated = done && coop::atv_sync::ActorSeatedBy(coop::players::Registry::Get().LocalPeerId()) == atv;
        });
        return done;
    }, false);
    if (!seated) {
        Invalid("the seat verb did not seat the client (see the [ATVP] lines)");
        return false;
    }
    if (!AD::DriveOn(g_key, why)) {
        Invalid(why);
        return false;
    }
    PS::Mark("c_driving");
    if (!AwaitMark("h_driving_ok", t, kSignalS)) return false;
    AD::DriveOff(g_key);
    if (!AD::Leave(g_key, why)) {
        Invalid(why);
        return false;
    }
    PollFn("the host's verdict", kSignalS, [] { return Aborted() ? 1 : 0; });
    return true;
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    g_host = !harness::autotest::IsClientRole();
    if (!g_host) {
        uint8_t slot = coop::players::kPeerIdUnknown;
        for (int i = 0; i < 2400; ++i) {
            slot = coop::players::Registry::Get().LocalPeerId();
            if (slot != coop::players::kPeerIdUnknown) break;
            ::Sleep(100);
        }
        if (slot != kSlotDriver) {
            UE_LOGI("atv-engine: this client is slot %d: it takes no part", static_cast<int>(slot));
            return 0;
        }
    }
    if (!PS::Begin(kTag)) return 0;
    UE_LOGI("atv-engine: the %s starts", Me());
    if (g_host) RunHost();
    else RunClient();
    return 0;
}

}  // namespace coop::dev::atv_engine_drill
