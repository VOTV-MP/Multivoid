// coop/dev/atv_engine_drill.cpp -- see coop/dev/atv_engine_drill.h. The LISTENER reads its own copy's engine components at the
// events the lane records (the seat table's change, a block's throttle edge, the engine's start; each record is written after
// the calls it reports ran, so the read follows them); the DRIVER does what a player does: walks to the ATV, sits, holds the
// throttle, lets go and gets off. Who is which is the mode: `on` the client drives, `host_drives` and `join` the host does.

#include "coop/dev/atv_engine_drill.h"

#include "atv_gate_drill_detail.h"   // co-located private header of the gate drill: ChooseAtv and CopyResolves
#include "atv_seat.h"                // co-located private header: the game's own seat verb

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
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
constexpr uint8_t kSlotHost = 0;
constexpr uint8_t kSlotClient = 1;
constexpr uint8_t kNoSeat = 0xFF;
constexpr int kJoinS = 480;     // the client's boot, join and world load
constexpr int kWalkS = 420;     // the driver's director walk
constexpr int kRejoinS = 480;   // the listener's leaving, restart, boot and join
constexpr int kSignalS = 240;   // a step of the other peer, or an event the lane records
const char kEndMark[] = "engine_end";

enum class Mode : uint8_t { ClientDrives, HostDrives, Join };

std::atomic<bool> g_ended{false};
bool g_host = false;
Mode g_mode = Mode::ClientDrives;
bool g_second = false;   // join: the listener's second life (the rig starts it with VOTVCOOP_ATV_ENGINE_REJOIN=1)
std::wstring g_key;

const char* Me() { return g_host ? "host" : "client"; }
bool DriverIsHost() { return g_mode != Mode::ClientDrives; }
bool IAmDriver() { return g_host == DriverIsHost(); }
uint8_t DriverSlot() { return DriverIsHost() ? kSlotHost : kSlotClient; }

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

// One component of the copy, read on the game thread: false (INVALID said) when it could not be read, since an unread state is
// not an inactive one.
bool ReadPart(A::EngineComponent c, const char* name, bool& on) {
    bool read = false;
    OnGt([&] { read = A::ReadEngineComponentActive(AD::Atv(g_key), c, on); });
    if (!read) Invalid(std::string("the copy's ") + name + " component could not be read");
    return read;
}

// The next record of `ev` after `cursor` for this ATV that `match` accepts (the cursor moves past every record read).
bool NextOf(DE::Event ev, uint32_t& cursor, const std::function<bool(const DE::Rec&)>& match, DE::Rec& out) {
    const int32_t tag = DE::KeyTag(g_key);
    DE::Rec r;
    while (DE::Next(ev, cursor, r)) {
        if (r.i3 != tag || !match(r)) continue;
        out = r;
        return true;
    }
    return false;
}

bool Await(DE::Event ev, uint32_t& cursor, const char* what, const std::function<bool(const DE::Rec&)>& match) {
    DE::Rec r;
    return PollFn(what, kSignalS, [&] { return NextOf(ev, cursor, match, r) ? 1 : 0; });
}

// The seat table's next announced change of this ATV after `cursor`: to the driver's slot, or from it to empty. The record is
// written after every subscriber of the change ran.
bool AwaitSeatChange(uint32_t& cursor, bool toDriver) {
    const uint8_t driver = DriverSlot();
    return Await(DE::kSeatChange, cursor, toDriver ? "the seat change to the driver" : "the seat change to empty",
                 [&](const DE::Rec& r) {
                     const uint8_t before = static_cast<uint8_t>((r.i0 >> 8) & 0xFF), after = static_cast<uint8_t>(r.i0 & 0xFF);
                     return toDriver ? after == driver : (before == driver && after == kNoSeat);
                 });
}

// ---- the listener ----

// 1 the seat's change: the loop active, the start played with the cue (a live seat) or without it (a snapshot's);
// 2 the driver's throttle taken: the drive sound active; 3 the seat's change to empty: the loop and the drive sound off.
// The record counts the listener's steps read from: taken before its baseline mark, so a seat the driver takes after it is never
// before them; a rejoined life reads from the start of its own process.
struct Cursors {
    uint32_t seat, engine, throttle;
};

bool ListenerSteps(Cursors c) {
    const bool join = g_mode == Mode::Join;
    bool on = false;
    if (!AwaitSeatChange(c.seat, true)) return false;
    if (!ReadPart(A::EngineComponent::DriveLoop, "engine loop", on)) return false;
    if (!on) {
        Fail(1, "the seat was announced as the driver's and this copy's engine loop is not active");
        return false;
    }
    // The cue component itself, not the code's own argument: a live seat's start leaves it active, a snapshot's leaves it as the
    // game left it (inactive; the BP default is bAutoActivate false, ATV.json export 256).
    bool cue = false;
    if (!ReadPart(A::EngineComponent::StartCue, "start cue", cue)) return false;
    if (cue == (join && g_second)) {
        Fail(1, join && g_second ? "the joiner's copy shows an active start cue component for an engine that was already running"
                                 : "a live seat's start left this copy's start cue component inactive");
        return false;
    }
    DE::Rec start;
    if (!NextOf(DE::kEngine, c.engine, [](const DE::Rec& r) { return r.i0 == 0; }, start) || start.i1 != 1) {
        Fail(1, "the engine loop is active and no start of this copy's engine was recorded as run");
        return false;
    }
    if ((start.i2 == 1) == (join && g_second)) {
        Fail(1, join && g_second ? "the joiner's copy played the start cue for an engine that was already running"
                                 : "a live seat's start played no start cue");
        return false;
    }
    UE_LOGI("atv-engine: step 1 PASS: the engine loop is active at the driver's seat change (start cue %s, component %s)",
            start.i2 == 1 ? "played" : "suppressed", cue ? "active" : "inactive");

    // The throttle's edge, judged by what the lane recorded at it: the drive-start component read right after the steer. The
    // driver's hold goes on while the ATV runs on, and that sound follows the ATV's course, so a read made later would judge
    // the ride and not the edge.
    DE::Rec edge;
    if (!PollFn("the driver's throttle taken by this copy", kSignalS, [&] {
            return NextOf(DE::kThrottle, c.throttle, [](const DE::Rec& r) { return r.i0 == 1; }, edge) ? 1 : 0;
        }))
        return false;
    if (edge.i1 == 1 && edge.i2 < 0) {
        Invalid("the copy's drive-start component could not be read at the throttle's edge");
        return false;
    }
    if (edge.i1 != 1 || edge.i2 != 1) {
        Fail(2, edge.i1 != 1 ? "the driver's throttle was taken by a copy that shows no engine"
                             : "the driver's throttle was taken and this copy's drive-start component is not active");
        return false;
    }
    UE_LOGI("atv-engine: step 2 PASS: the throttle was taken and the drive-start component is active");
    PS::Mark(g_second ? "l2_ok" : "l_ok");

    if (!AwaitSeatChange(c.seat, false)) return false;
    bool loop = true, driveOn = true;
    if (!ReadPart(A::EngineComponent::DriveLoop, "engine loop", loop) ||
        !ReadPart(A::EngineComponent::DriveStart, "drive-start", driveOn))
        return false;
    if (loop || driveOn) {
        Fail(3, std::string("the seat was announced empty and this copy's ") + (loop ? "engine loop" : "drive-start component") +
                    " is still active");
        return false;
    }
    UE_LOGI("atv-engine: step 3 PASS: the engine loop and the drive sound are off at the seat's change to empty");
    End('P', "the engine of the listening copy sounded from the driver's seat to its dismount, with its throttle");
    return true;
}

// The listener's baseline, one read on the game thread: the game starts no engine on a down ATV (no fuel, battery or health,
// underwater, zapped), so a down copy is no test of the start; and with no driver the copy's loop and its drive sound are off
// (the BP default of both is bAutoActivate false, ATV.json exports 254 and 255), or the start and the throttle could not be told
// from what was already there. A rejoined life reads each only while its own event is not recorded yet: a seat change for the
// loop, a throttle edge for the drive sound; later it would read an engine already started.
bool Baseline() {
    bool down = false, readDown = false, readLoop = false, readDrive = false, loop = false, drive = false;
    uint32_t seats = 0, throttles = 0;
    OnGt([&] {
        void* const atv = AD::Atv(g_key);
        readDown = A::ReadIsDown(atv, down);
        seats = DE::Count(DE::kSeatChange);
        throttles = DE::Count(DE::kThrottle);
        readLoop = A::ReadEngineComponentActive(atv, A::EngineComponent::DriveLoop, loop);
        readDrive = A::ReadEngineComponentActive(atv, A::EngineComponent::DriveStart, drive);
    });
    if (!readDown || down) {
        Invalid(readDown ? "the ATV is down (fuel, battery, health, water or a zap), so no engine starts on any copy"
                         : "the copy's isDown could not be read");
        return false;
    }
    if (g_second && seats != 0) {
        UE_LOGI("atv-engine: the rejoined copy's seat was announced before its baseline: the loop is not read (a new world's loop is off)");
    } else {
        if (!readLoop) {
            Invalid("the copy's engine loop component could not be read");
            return false;
        }
        if (loop) {
            Invalid("the copy's engine loop is active before any seat, so its start could not be told");
            return false;
        }
    }
    if (g_second && throttles != 0) return true;
    if (!readDrive) {
        Invalid("the copy's drive-start component could not be read");
        return false;
    }
    if (drive) {
        Invalid("the copy's drive-start component is active before any throttle, so its start could not be told");
        return false;
    }
    return true;
}

// ---- the two peers' shared start ----

// The client's side of the start: its world, the host's ATV key and a copy of it.
bool ClientArrive() {
    std::string t;
    if (!WorldReady()) return false;
    PS::Mark(g_second ? "l2_up" : "c_ready");
    if (!AwaitMark(g_second ? "atv-key2" : "atv-key", t, g_second ? kRejoinS : kSignalS)) return false;
    g_key.assign(t.begin(), t.end());
    if (!coop::dev::atv_gate_drill::detail::CopyResolves(g_key)) {
        Invalid("this peer's copy of the host's ATV is not indexed");
        return false;
    }
    return true;
}

// The host's side: the client is in its world, then an ATV a route from the host reaches.
bool HostChoose() {
    std::string t;
    if (!AwaitMark("c_ready", t, kJoinS)) return false;
    g_key = coop::dev::atv_gate_drill::detail::ChooseAtv();
    if (g_key.empty()) {
        Invalid("the world holds no ATV a route from the host reaches");
        return false;
    }
    UE_LOGI("atv-engine: the host's ATV key='%ls'", g_key.c_str());
    PS::Mark("atv-key", Narrow(g_key));
    return true;
}

// ---- the driver ----

bool DriverSeatAndDrive() {
    std::string t, why;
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
        Invalid("the seat verb did not seat the driver (see the [ATVP] lines)");
        return false;
    }
    if (!AD::DriveOn(g_key, why)) {
        Invalid(why);
        return false;
    }
    PS::Mark("d_driving");
    return true;
}

bool RunDriver() {
    std::string t, why;
    if (g_host) {
        if (!HostChoose()) return false;
    } else if (!ClientArrive()) {
        return false;
    }
    if (!AD::WalkToAtv(g_key, why)) {
        Invalid(why);
        return false;
    }
    PS::Mark("d_at_atv");
    if (!AwaitMark("l_base", t, kSignalS) || !DriverSeatAndDrive()) return false;
    if (g_mode == Mode::Join) {
        // The listener leaves with the throttle still down and comes back; its second life is told the key again.
        if (!AwaitMark("l_leaving", t, kSignalS) || !AwaitMark("l2_up", t, kRejoinS)) return false;
        PS::Mark("atv-key2", Narrow(g_key));
        if (!AwaitMark("l2_ok", t, kRejoinS)) return false;
    } else if (!AwaitMark("l_ok", t, kSignalS)) {
        return false;
    }
    AD::DriveOff(g_key);
    if (!AD::Leave(g_key, why)) {
        Invalid(why);
        return false;
    }
    PollFn("the listener's verdict", kSignalS, [] { return Aborted() ? 1 : 0; });
    return true;
}

// ---- the listener's run ----

bool RunListener() {
    std::string t;
    if (g_host) {
        if (!HostChoose() || !AwaitMark("d_at_atv", t, kWalkS)) return false;
    } else {
        if (!ClientArrive()) return false;
        if (!g_second && g_mode != Mode::ClientDrives && !AwaitMark("d_at_atv", t, kWalkS)) return false;
    }
    const Cursors cursors = g_second ? Cursors{0u, 0u, 0u}
                                     : Cursors{DE::Count(DE::kSeatChange), DE::Count(DE::kEngine), DE::Count(DE::kThrottle)};
    if (!Baseline()) return false;
    if (!g_second) PS::Mark("l_base");
    if (g_mode == Mode::Join && !g_second) {
        // Life 1 ends here: the rig restarts this client at the marker, with the host still on the throttle.
        if (!AwaitMark("d_driving", t, kSignalS)) return false;
        PS::Mark("l_leaving");   // the marker first: the rig restarts this peer on the line below
        UE_LOGI("atv-engine: REJOIN the listener leaves and is restarted by the rig");
        PollFn("the rig's restart of the listener", kSignalS, [] { return 0; });
        return false;
    }
    return ListenerSteps(cursors);
}

Mode ReadMode() {
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::atv_engine_drill);
    return v == "host_drives" ? Mode::HostDrives : v == "join" ? Mode::Join : Mode::ClientDrives;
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
        if (slot != kSlotClient) {
            UE_LOGI("atv-engine: this client is slot %d: it takes no part", static_cast<int>(slot));
            return 0;
        }
    }
    g_mode = ReadMode();
    g_second = coop::config::ReadEnv("VOTVCOOP_ATV_ENGINE_REJOIN") == "1";
    if (!PS::Begin(kTag)) return 0;
    UE_LOGI("atv-engine: the %s starts, as the %s (mode %d, %s life)", Me(), IAmDriver() ? "driver" : "listener",
            static_cast<int>(g_mode), g_second ? "second" : "first");
    if (IAmDriver()) RunDriver();
    else RunListener();
    return 0;
}

}  // namespace coop::dev::atv_engine_drill
