// coop/dev/state_events_drill.cpp -- see coop/dev/state_events_drill.h.
//
// The host acts and says what it saw by a word on the drill marker (the reliable stream the lanes' own lines ride), at
// least kSettleTicks ticks after the act, so the lane's line is ahead of the word. The client judges kSettleTicks ticks
// after the word arrives. A message is two markers, a word and its value. Every verdict is decided by an event and said
// once, with no step after a FAIL; a time bound only says INVALID.

#include "coop/dev/state_events_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/alarm_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/economy.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::state_events_drill {
namespace {

namespace DC = ue_wrap::drive_chain;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

enum class Arm : uint8_t { Off, Green, BalanceRed, AlarmRed, DriveRed };

constexpr const char* kTag = "state-events";
constexpr int      kSlot = 1;            // the client the drill judges
constexpr int      kSettleTicks = 3;     // between an act and its word, and between a word and its judgement
constexpr uint64_t kBoundMs = 90000;     // a wait that ends on no event says INVALID after this
constexpr uint64_t kPollMs = 250;        // the client's look for the drive
constexpr int32_t  kAddPoints = 37;
constexpr float    kDriveAboveCm = 60.f;

// The words; each travels with one value.
constexpr uint32_t kEnded = 1;      // either peer: it said its verdict, the other stops
constexpr uint32_t kReady = 2;      // client to host: its world is up
constexpr uint32_t kDriveLaid = 3;  // host to client: the value is the drive's element id
constexpr uint32_t kSawDrive = 4;   // client to host: that drive stands here
constexpr uint32_t kBalance = 5;    // host to client: the value is the points
constexpr uint32_t kAlarm = 6;      // host to client: the value is the trigger's state
constexpr uint32_t kSlotState = 7;  // host to client: the value is role * 2 + occupied
constexpr uint32_t kSeen = 8;       // client to host: the last state holds here
constexpr uint32_t kYourAlarm = 9;  // host to client: run your own alarm the other way
constexpr uint32_t kMyAlarm = 10;   // client to host: the value is the state its trigger took

enum class HostStep : uint8_t { Arm, Balance, AlarmFlip, AlarmBack, DriveLay, DriveIn, DriveOut, ClientFirst,
                                ClientSecond, Done };

struct Msg { uint32_t word = 0; uint32_t value = 0; };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::state_events_drill);
        return v == "green" ? Arm::Green : v == "balance_red" ? Arm::BalanceRed : v == "alarm_red" ? Arm::AlarmRed
             : v == "drive_red" ? Arm::DriveRed : Arm::Off;
    }();
    return arm;
}

coop::net::Session* g_session = nullptr;
bool     g_ended = false, g_started = false, g_isHost = false;
uint32_t g_markBase = 0, g_read = 0;

// The word owed once its ticks run out; 0 = none.
uint32_t g_sayWord = 0;
int      g_sayTicks = 0;

// HOST
HostStep g_step = HostStep::Arm;
uint64_t g_stepMs = 0;
bool     g_clientReady = false;
bool     g_acted = false;        // the step's act is made
bool     g_waiting = false;      // the step waits for the client's answer
int32_t  g_value = 0;            // the value the step's word carries
void*    g_drive = nullptr;
uint32_t g_driveEid = 0;
int      g_role = -1;
int      g_judgeTicks = 0;       // the client's alarm state, judged once these run out; 0 = none
bool     g_judgeState = false;
bool     g_alarmFirst = false;   // the host's trigger before its first flip

// CLIENT
bool     g_saidReady = false;
Msg      g_due{};                // the state being judged, or the alarm it runs; word 0 = none
int      g_dueTicks = 0;
uint32_t g_wantEid = EL::kInvalidId;   // the drive it looks for
uint64_t g_wantMs = 0, g_nextLookMs = 0;

char Who() { return g_isHost ? 'H' : 'C'; }

void Fact(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[STATE-EVENTS] [%c] %s", Who(), buf);
}

void Send(uint32_t word, uint32_t value) {
    if (!g_session) return;
    const bool ok = g_isHost ? DM::SendToSlot(*g_session, kSlot, DM::Tag::kStateEvents, word) &&
                                   DM::SendToSlot(*g_session, kSlot, DM::Tag::kStateEvents, value)
                             : DM::Send(*g_session, DM::Tag::kStateEvents, word) &&
                                   DM::Send(*g_session, DM::Tag::kStateEvents, value);
    if (!ok) UE_LOGW("[STATE-EVENTS] [%c] word %u refused by the send", Who(), word);
}

// The verdict said, the other peer told, nothing after it.
void End(RV::Outcome outcome, const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, outcome, "%s", buf);
    Send(kEnded, 0);
    g_ended = true;
}

// The next message of the other peer, when both its markers are here.
bool Read(Msg& m) {
    if (DM::Count(DM::Tag::kStateEvents) - g_markBase < g_read + 2) return false;
    m.word = DM::TokenAt(DM::Tag::kStateEvents, g_markBase + g_read);
    m.value = DM::TokenAt(DM::Tag::kStateEvents, g_markBase + g_read + 1);
    g_read += 2;
    return true;
}

bool HostMayStart(coop::net::Session& s) {
    return coop::host_world_settle::Settled() && s.IsSlotWorldReady(kSlot) &&
           coop::prop_snapshot::IsBracketClosed(kSlot) && !coop::join_window_baseline::IsLateWindowOpen(kSlot);
}

bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

const char* Occupancy(bool occupied) { return occupied ? "occupied" : "empty"; }

// ---- HOST -------------------------------------------------------------------------------------

void Next(HostStep step) {
    g_step = step;
    g_stepMs = ::GetTickCount64();
    g_acted = g_waiting = false;
}

// The step's word, said kSettleTicks ticks from now; the step then waits for the client's answer.
void SayLater(uint32_t word, int32_t value) {
    g_sayWord = word;
    g_value = value;
    g_sayTicks = kSettleTicks;
}

// The host still stands at what the word says: the act was taken, and the game itself moved nothing since.
bool HostHolds() {
    if (g_sayWord == kAlarm) {
        bool active = false;
        return coop::alarm_sync::ReadLocalActive(active) && active == (g_value != 0);
    }
    if (g_sayWord == kBalance) {
        int32_t points = 0;
        return ue_wrap::economy::ReadPoints(&points) && points == g_value;
    }
    if (g_sayWord == kSlotState) {
        void* const slot = DC::SlotActor(g_value / 2);
        return slot && (DC::SlotDrive(slot) != nullptr) == ((g_value & 1) != 0);
    }
    return true;
}

// The act is checked on the host at the word's own tick, then said.
void SayDue() {
    if (!HostHolds()) {
        const uint32_t word = g_sayWord;
        g_sayWord = 0;
        End(RV::Outcome::Invalid, "word %u: the host itself no longer stands at value %d", word, g_value);
        return;
    }
    Send(g_sayWord, static_cast<uint32_t>(g_value));
    Fact("said word %u value %d", g_sayWord, g_value);
    g_sayWord = 0;
    g_waiting = true;
    g_stepMs = ::GetTickCount64();
}

void ActBalance() {
    int32_t before = 0, after = 0;
    if (!ue_wrap::economy::ReadPoints(&before)) return;  // not resolved yet: the step's bound says it
    if (!ue_wrap::economy::AddPoints(kAddPoints) || !ue_wrap::economy::ReadPoints(&after) ||
        after != before + kAddPoints) {
        End(RV::Outcome::Invalid, "balance: AddPoints did not move the host's points");
        return;
    }
    g_acted = true;
    Fact("balance: the host adds %d, %d -> %d", kAddPoints, before, after);
    SayLater(kBalance, after);
}

void ActAlarm(bool back) {
    bool active = false;
    if (!coop::alarm_sync::ReadLocalActive(active)) return;  // not bound yet: the step's bound says it
    if (!back) g_alarmFirst = active;
    const bool want = back ? g_alarmFirst : !g_alarmFirst;
    g_acted = true;
    coop::alarm_sync::DevForce(want);
    Fact("alarm: the host runs runTrigger(%d)", want ? 1 : 0);
    SayLater(kAlarm, want ? 1 : 0);
}

void ActDriveLay() {
    if (!g_drive) {
        ue_wrap::FVector at{};
        void* const me = coop::players::Registry::Get().Local();
        if (!me || !E::TryGetActorLocation(me, at) || !DC::EnsureResolved() || !DC::DriveClass()) return;
        g_drive = E::SpawnActor(DC::DriveClass(), {at.X, at.Y, at.Z + kDriveAboveCm});
        if (!g_drive) End(RV::Outcome::Invalid, "drive: the host could not spawn a drive");
        return;
    }
    const EL::ElementId eid = EL::Registry::Get().EidForActor(g_drive);
    if (eid == EL::kInvalidId) return;
    g_driveEid = static_cast<uint32_t>(eid);
    g_acted = true;
    Fact("drive: the host spawned a drive, eid=%u", g_driveEid);
    SayLater(kDriveLaid, static_cast<int32_t>(g_driveEid));
}

void ActDriveIn() {
    for (int r = 0; r < DC::kRoleCount && g_role < 0; ++r)
        if (void* slot = DC::SlotActor(r))
            if (!DC::SlotDrive(slot)) g_role = r;
    if (g_role < 0) {
        End(RV::Outcome::Invalid, "drive: no free slot in the host's world");
        return;
    }
    void* const slot = DC::SlotActor(g_role);
    if (!slot || !DC::CallPutDriveIn(slot, g_drive) || DC::SlotDrive(slot) != g_drive) {
        End(RV::Outcome::Invalid, "drive: slot role=%d did not take the host's drive", g_role);
        return;
    }
    g_acted = true;
    Fact("drive: the host's putDriveIn seated the drive in slot role=%d", g_role);
    SayLater(kSlotState, g_role * 2 + 1);
}

void ActDriveOut() {
    void* const slot = DC::SlotActor(g_role);
    if (!slot || !DC::CallDrivePulledOut(slot) || DC::SlotDrive(slot)) {
        End(RV::Outcome::Invalid, "drive: slot role=%d did not let the host's drive go", g_role);
        return;
    }
    g_acted = true;
    Fact("drive: the host's drivePulledOut emptied slot role=%d", g_role);
    SayLater(kSlotState, g_role * 2);
}

void HostAct() {
    switch (g_step) {
    case HostStep::Balance:      ActBalance(); return;
    case HostStep::AlarmFlip:    ActAlarm(false); return;
    case HostStep::AlarmBack:    ActAlarm(true); return;
    case HostStep::DriveLay:     ActDriveLay(); return;
    case HostStep::DriveIn:      ActDriveIn(); return;
    case HostStep::DriveOut:     ActDriveOut(); return;
    case HostStep::ClientFirst:
    case HostStep::ClientSecond:
        g_acted = true;
        SayLater(kYourAlarm, 0);
        g_sayTicks = 1;   // nothing was done here to wait out
        Fact("alarm: the client runs its own alarm now");
        return;
    default: return;
    }
}

void StepPassed() {
    switch (g_step) {
    case HostStep::Balance:      Next(HostStep::AlarmFlip); return;
    case HostStep::AlarmFlip:    Next(HostStep::AlarmBack); return;
    case HostStep::AlarmBack:    Next(HostStep::DriveLay); return;
    case HostStep::DriveLay:     Next(HostStep::DriveIn); return;
    case HostStep::DriveIn:      Next(HostStep::DriveOut); return;
    case HostStep::DriveOut:     Next(HostStep::ClientFirst); return;
    case HostStep::ClientFirst:  Next(HostStep::ClientSecond); return;
    case HostStep::ClientSecond:
        g_step = HostStep::Done;
        End(RV::Outcome::Pass, "the client's copy followed the balance, the alarm and slot role=%d, and the host's "
            "trigger followed the client's", g_role);
        return;
    default: return;
    }
}

void HostMessage(const Msg& m) {
    if (m.word == kReady) {
        g_clientReady = true;
        return;
    }
    const bool client = g_step == HostStep::ClientFirst || g_step == HostStep::ClientSecond;
    const uint32_t want = client ? kMyAlarm : g_step == HostStep::DriveLay ? kSawDrive : kSeen;
    if (!g_waiting || m.word != want) {
        End(RV::Outcome::Invalid, "the client said word %u where the host awaited %u", m.word, want);
        return;
    }
    if (client) {
        g_waiting = false;
        g_judgeState = m.value != 0;
        g_judgeTicks = kSettleTicks;
        return;
    }
    StepPassed();
}

void HostTick() {
    Msg m;
    while (!g_ended && Read(m)) {
        if (m.word == kEnded) {
            Fact("the client said its verdict -- the host stops");
            g_ended = true;
            return;
        }
        HostMessage(m);
    }
    if (g_ended) return;
    if (g_judgeTicks > 0) {
        if (--g_judgeTicks > 0) return;
        bool active = false;
        if (!coop::alarm_sync::ReadLocalActive(active)) {
            End(RV::Outcome::Invalid, "alarm: the host's trigger did not read");
        } else if (active != g_judgeState) {
            End(RV::Outcome::Fail, "alarm: the client has %d, the host %d", g_judgeState ? 1 : 0, active ? 1 : 0);
        } else {
            Fact("alarm: the host's trigger followed the client to %d", active ? 1 : 0);
            StepPassed();
        }
        return;
    }
    if (g_sayWord != 0) {
        if (--g_sayTicks <= 0) SayDue();
        return;
    }
    const uint64_t now = ::GetTickCount64();
    if (g_step == HostStep::Arm) {
        if (!g_session->connected()) {
            g_stepMs = now;
        } else if (g_clientReady && HostMayStart(*g_session)) {
            Next(HostStep::Balance);
        } else if (now - g_stepMs > kBoundMs) {
            End(RV::Outcome::Invalid, "the client's world was not ready 90 s after it connected");
        }
        return;
    }
    if (now - g_stepMs > kBoundMs) {
        End(RV::Outcome::Invalid, "host step %d: %s", static_cast<int>(g_step),
            g_waiting ? "no answer from the client within 90 s" : "the act could not be made within 90 s");
        return;
    }
    if (!g_acted) HostAct();
}

// ---- CLIENT -----------------------------------------------------------------------------------

void Answer() {
    Send(kSeen, 0);
    g_due = {};
}

void JudgeBalance(int32_t want) {
    int32_t have = 0;
    if (!ue_wrap::economy::ReadPoints(&have)) {
        End(RV::Outcome::Invalid, "balance: the points did not read here");
    } else if (have != want) {
        End(RV::Outcome::Fail, "balance: the host has %d, this copy %d", want, have);
    } else {
        Fact("balance: this copy has %d, as the host", have);
        Answer();
    }
}

void JudgeAlarm(bool want) {
    bool have = false;
    if (!coop::alarm_sync::ReadLocalActive(have)) {
        End(RV::Outcome::Invalid, "alarm: this copy's trigger did not read");
    } else if (have != want) {
        End(RV::Outcome::Fail, "alarm: the host's trigger is %d, this copy's %d", want ? 1 : 0, have ? 1 : 0);
    } else {
        Fact("alarm: this copy's trigger is %d, as the host's", have ? 1 : 0);
        Answer();
    }
}

void JudgeSlot(uint32_t value) {
    const int role = static_cast<int>(value / 2);
    const bool want = (value & 1u) != 0;
    void* const slot = DC::SlotActor(role);
    if (!slot) {
        End(RV::Outcome::Invalid, "drive: slot role=%d is not in this world", role);
        return;
    }
    void* const have = DC::SlotDrive(slot);
    if ((have != nullptr) != want) {
        End(RV::Outcome::Fail, "drive: the host's slot role=%d is %s, this copy's is %s", role, Occupancy(want),
            Occupancy(have != nullptr));
    } else if (want && have != EL::LivePropActor(static_cast<EL::ElementId>(g_driveEid))) {
        End(RV::Outcome::Fail, "drive: slot role=%d holds another drive than the host's eid=%u", role, g_driveEid);
    } else {
        Fact("drive: this copy's slot role=%d is %s, as the host's", role, Occupancy(want));
        Answer();
    }
}

void JudgeDue() {
    switch (g_due.word) {
    case kBalance:   JudgeBalance(static_cast<int32_t>(g_due.value)); return;
    case kAlarm:     JudgeAlarm(g_due.value != 0); return;
    case kSlotState: JudgeSlot(g_due.value); return;
    case kYourAlarm: {
        bool have = false;
        if (!coop::alarm_sync::ReadLocalActive(have) || have != (g_due.value != 0)) {
            End(RV::Outcome::Invalid, "alarm: this copy's own runTrigger(%u) did not take", g_due.value);
            return;
        }
        Send(kMyAlarm, g_due.value);
        g_due = {};
        return;
    }
    default: g_due = {}; return;
    }
}

void ClientMessage(const Msg& m) {
    if (m.word == kDriveLaid) {
        g_driveEid = g_wantEid = m.value;
        g_wantMs = ::GetTickCount64();
        g_nextLookMs = 0;
        return;
    }
    g_due = m;
    g_dueTicks = kSettleTicks;
    if (m.word != kYourAlarm) return;
    bool active = false;
    if (!coop::alarm_sync::ReadLocalActive(active)) {
        End(RV::Outcome::Invalid, "alarm: this copy's trigger did not read");
        return;
    }
    g_due.value = active ? 0 : 1;
    coop::alarm_sync::DevForce(!active);
    Fact("alarm: this copy runs its own runTrigger(%u)", g_due.value);
}

// The host's drive stands here once its element names a live drive.
void LookForDrive() {
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextLookMs) return;
    g_nextLookMs = now + kPollMs;
    void* const d = EL::LivePropActor(static_cast<EL::ElementId>(g_wantEid));
    if (d && DC::EnsureResolved() && DC::IsDriveClass(R::ClassOf(d))) {
        Fact("drive: the host's drive eid=%u stands here", g_wantEid);
        g_wantEid = EL::kInvalidId;
        Send(kSawDrive, 0);
    } else if (now - g_wantMs > kBoundMs) {
        End(RV::Outcome::Invalid, "drive: the host's drive eid=%u never stood here", g_wantEid);
    }
}

void ClientTick() {
    if (!g_saidReady) {
        if (!g_session->connected() || !ClientMayStart()) return;
        g_saidReady = true;
        Send(kReady, 0);
        Fact("this world is ready");
        return;
    }
    if (g_due.word != 0) {
        if (--g_dueTicks <= 0) JudgeDue();
        return;
    }
    if (g_wantEid != EL::kInvalidId) {
        LookForDrive();
        return;
    }
    Msg m;
    if (!Read(m)) return;
    if (m.word == kEnded) {
        Fact("the host said its verdict -- this one stops");
        g_ended = true;
        return;
    }
    ClientMessage(m);
}

}  // namespace

bool Withholds(Lane lane) {
    const Arm arm = CurrentArm();
    const bool withholds = (arm == Arm::BalanceRed && lane == Lane::Balance) ||
                           (arm == Arm::AlarmRed && lane == Lane::Alarm) ||
                           (arm == Arm::DriveRed && lane == Lane::Drive);
    if (!withholds) return false;
    static bool said = false;
    if (!said) {
        said = true;
        UE_LOGW("[STATE-EVENTS] red: the %s lane keeps no mark of the change",
                lane == Lane::Balance ? "balance" : lane == Lane::Alarm ? "alarm" : "drive");
    }
    return true;
}

void Tick(coop::net::Session* session) {
    if (CurrentArm() == Arm::Off || !session || g_ended) return;
    g_session = session;
    g_isHost = session->role() == coop::net::Role::Host;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kStateEvents);
        g_stepMs = ::GetTickCount64();
    }
    if (g_isHost) HostTick();
    else ClientTick();
}

}  // namespace coop::dev::state_events_drill
