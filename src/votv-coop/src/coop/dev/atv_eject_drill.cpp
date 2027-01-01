// coop/dev/atv_eject_drill.cpp -- see coop/dev/atv_eject_drill.h. A REAL eject through the game's own path, getTire(index)
// -> damageWheel(index, 200, component): durability to zero, ejectWheel, the wheel prop, tires[i] = false and updTires,
// the native transaction rather than a hand-poked array. Each peer acts on an edge the other one said in the lobby chat,
// never on a clock, and ends on its own DONE or FAIL line; the arm's verdict is the judging peer's DONE line (the
// client's in arm host, the host's in arm client), the other peer's line says only that its own act ran.
//   arm host:   the host fires on its idle, host-synced ATV; the client's live copy must lose the wheel, updTires +1.
//   arm client: the client sits, becomes the syncer and fires on its copy, takes the spare and fits a held wheel, staying
//               the syncer. It says each step once its own copy shows it, which only the host's word can do; the host then
//               holds its own ATV and its world's wheel props against that step and says so, and the client goes on. Then
//               the host puts a spare into its own ATV's box, which the driver's copy must show. Then the client gets out and judges two steps on its copy: wheel (it loses a wheel, the host's next block puts it
//               back) and park (set off the parked author, it is re-placed three times and then left). It says the verdict.
// The bounds below only say INVALID and are never waits: every phase leaves on its edge.

#include "coop/dev/atv_eject_drill.h"

#include "atv_eject_acts.h"  // co-located private header
#include "atv_seat.h"        // SitTry (co-located private header)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/interactables/atv_condition_sync.h"
#include "coop/interactables/atv_corrector.h"
#include "coop/interactables/atv_host_sync.h"
#include "coop/interactables/atv_part_intent.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_condition.h"
#include "ue_wrap/devices/atv_rig.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

namespace coop::dev::atv_eject_drill {
namespace {

namespace AC = ue_wrap::atv_condition;
namespace CD = coop::atv_corrector::dev;
namespace CS = coop::atv_condition_sync;
namespace DC = coop::dev::drill_chat;
namespace R  = ue_wrap::reflection;
using coop::atv_sync::TableView;
using atv_eject_acts::FitHeld;
using atv_eject_acts::KnockOff;
using atv_eject_acts::TakeSpare;
using atv_eject_acts::WheelProps;
using Clock = std::chrono::steady_clock;

enum class Arm : uint8_t { Off, Host, Client };

constexpr const wchar_t* kKey = L"ATV";   // the world's own ATV, under its game key
constexpr uint8_t        kSlot = 1;       // the one slot the drill acts on
constexpr uint8_t        kNoSeat = 0xFF;
constexpr int32_t        kWheel = 2;      // backWheel_R in the ATV's getTire switch
constexpr uint8_t        kWheelBit = 1u << kWheel;
constexpr auto           kFailBound = std::chrono::seconds(180);   // a bound: INVALID when it passes, never a wait
constexpr auto           kSeatBound = std::chrono::seconds(360);   // the client's walk and its sit, never a wait
constexpr float          kSitReachCm = 400.f;   // the director's walk ends this close to the ATV's root
constexpr int            kWalkDeadlineS = 300;
constexpr float          kFitDurability = 62.f;   // the held wheel's, which the host's socket must hold after the fit
constexpr const wchar_t* kWheelClass = L"prop_atvWheel_C";
constexpr const wchar_t* kWheelItem  = L"atvwheel";

// The charge half of arm client: the host fits its copy with kCharge at the ready line, the client's seated copy spends
// kSpent of it before the eject, and the block that carries the eject carries that charge.
constexpr float          kCharge = 50.f, kSpent = 5.f;

// Arm client's steps, each said by the client once its copy shows it: the wheel on or off, the spare, the wheel props more
// than at the ready line.
struct StepWant {
    const char* line;
    bool        wheel, spare;
    int         props;
};
constexpr StepWant kSteps[] = {
    {"ATVEJ client knocked the wheel off", false, true, 1},
    {"ATVEJ client took the spare", false, false, 2},
    {"ATVEJ client fitted a wheel", true, false, 2},
    {"ATVEJ client shows the host's spare", true, true, 2},   // the host's act, and no ask of the client's
};
constexpr int kStepCount = static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));
constexpr int kAskCount = kStepCount - 1;
constexpr const char* kKeptLine = "ATVEJ host ran the three";

// The host's spare: the driver's blocks go on differing from the host's copy until it is told, which the lane does at its own
// pace (kPresenceTellMs). Three differing blocks, each more than that pace after the last counted, say that it is not.
constexpr int  kUntoldBlocks = 3;
constexpr auto kTellPace = std::chrono::milliseconds(1200);

// The park step: the copy set this far off its author along X, inside the band the corrector must leave after three.
// Off by 6 it crept back under 5 against the wheels the steps before leave lying by it.
constexpr float kOffCm = 8.f, kBandCm = 5.f, kLeftCm = 10.f;
constexpr int   kLeftChecks = 2;

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::atv_eject_drill);
        if (v == "host") return Arm::Host;
        if (v == "client") return Arm::Client;
        return Arm::Off;
    }();
    return a;
}

const char* NameOf(Arm a) { return a == Arm::Host ? "host" : a == Arm::Client ? "client" : "off"; }

// Lines no save can hold, as a prop class or a place could.
std::string ReadyLine(Arm a) { return std::string("ATVEJ client ready ") + NameOf(a); }

// One role's phase: its name for the lines, when it began and when its bounded stretch did. `done` once it printed its
// verdict.
struct Run {
    int               phase = 0;
    const char*       name = "wait";
    Clock::time_point at{}, from{};
    bool              done = false;
};

void Enter(Run& r, const char* role, Arm a, int phase, const char* name) {
    r.phase = phase;
    r.name = name;
    r.at = Clock::now();
    UE_LOGI("[ATV-EJECT-DRILL] %s arm=%s phase=%s", role, NameOf(a), name);
}

bool Past(Clock::time_point since, std::chrono::seconds bound) { return Clock::now() - since > bound; }

long long Ms(Clock::time_point from, Clock::time_point to) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
}

void Fail(const char* role, Arm a, Run& r, const std::string& what, const std::string& got, const std::string& want) {
    UE_LOGW("[ATV-EJECT-DRILL] FAIL %s arm=%s phase=%s: %s, got %s, want %s", role, NameOf(a), r.name, what.c_str(),
            got.c_str(), want.c_str());
    coop::rig_verdict::Say("atv-eject-drill", coop::rig_verdict::Outcome::Fail, "%s arm=%s phase=%s: %s", role,
                           NameOf(a), r.name, what.c_str());
    r.done = true;
}

// A run that could not decide: no event came and a bound ran out. Neither green nor red; the rig ends on the line.
void Invalid(const char* role, Arm a, Run& r, const std::string& what, const std::string& got, const std::string& want) {
    UE_LOGW("[ATV-EJECT-DRILL] INVALID %s arm=%s phase=%s: %s, got %s, want %s", role, NameOf(a), r.name, what.c_str(),
            got.c_str(), want.c_str());
    coop::rig_verdict::Say("atv-eject-drill", coop::rig_verdict::Outcome::Invalid, "%s arm=%s phase=%s: %s", role,
                           NameOf(a), r.name, what.c_str());
    r.done = true;
}

void Pass(const char* role, Arm a, Run& r, const std::string& numbers) {
    UE_LOGI("[ATV-EJECT-DRILL] %s DONE PASS arm=%s %s", role, NameOf(a), numbers.c_str());
    r.done = true;
}

std::string Plus(uint64_t n) { return "+" + std::to_string(n); }

std::string Hex(uint8_t m) {
    char b[8];
    std::snprintf(b, sizeof(b), "%02X", static_cast<unsigned>(m));
    return b;
}

bool ReadMask(void* actor, uint8_t* mask) {
    AC::Snapshot snap;
    if (!AC::Read(actor, snap)) return false;
    *mask = snap.mask;
    return true;
}

// The host's word that its own ATV and world stood at step `step`, on which the client's next act waits.
std::string HeldLine(int step) { return "ATVEJ host holds step " + std::to_string(step + 1); }

// Whether this peer's copy and world stand as `w` wants them; `got` says what they are.
bool Stands(void* actor, const StepWant& w, int baseProps, std::string* got) {
    AC::Snapshot s;
    if (!AC::Read(actor, s)) {
        *got = "no read";
        return false;
    }
    const int props = WheelProps() - baseProps;
    *got = "mask " + Hex(s.mask) + " spare " + (s.hasSpare ? "1" : "0") + " props " + (props < 0 ? "" : "+") +
           std::to_string(props);
    return ((s.mask & kWheelBit) != 0) == w.wheel && s.hasSpare == w.spare && props == w.props;
}

std::string Wanted(const StepWant& w) {
    return std::string("bit 2 ") + (w.wheel ? "set" : "clear") + " spare " + (w.spare ? "1" : "0") + " props +" +
           std::to_string(w.props);
}

// The client acts once its own streams run, as a player in a settled world does.
bool StreamsRun() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle &&
           coop::net_pump::IsWorldSettled() && coop::join_membership_sweep::HasLoadTailQuiesced();
}

// ---- the host ----

enum class HPh : int { Wait, Own, Fire, Judge, Seated };

struct HostState {
    Run                 run;
    bool                readySeen = false;
    uint8_t             before = 0;
    int                 baseProps = 0;    // arm client: the world's wheel props at the client's ready line
    int                 step = 0;         // arm client: the step whose line is awaited
    coop::atv_part_intent::Stats parts{}; // arm client: the part lane's counters at the ready line
    unsigned long long  differed = 0;     // arm client: the differing blocks counted so far, since the host's own spare
    int                 untold = 0;
    Clock::time_point   untoldAt{};
} g_h;

void HostPhase(Arm a, HPh p, const char* name) { Enter(g_h.run, "host", a, static_cast<int>(p), name); }

void HostFail(Arm a, const std::string& what, const std::string& got, const std::string& want) {
    Fail("host", a, g_h.run, what, got, want);
}

// A bound that ran out with no event to decide on.
void HostInvalid(Arm a, const std::string& what, const std::string& got, const std::string& want) {
    Invalid("host", a, g_h.run, what, got, want);
}

// A spare into the box of the host's own ATV, as `snap` reads it.
bool GiveSpare(void* actor, AC::Snapshot& snap) {
    snap.spareDur = 100.f;
    return AC::WriteAccumulators(actor, snap) && AC::WritePresence(actor, snap.mask, true) &&
           AC::CallVerb(actor, AC::Verb::UpdSpareTire);
}

// The client's ready line, then the arm's start: arm host waits for the idle ATV, arm client takes the counters.
void HostWait(Arm a) {
    HostState& h = g_h;
    if (!h.readySeen && DC::PollDue()) h.readySeen = DC::ChatHasLive(ReadyLine(a));
    if (!h.readySeen) {
        if (Past(h.run.at, kFailBound)) HostInvalid(a, "the client never said it was ready", "no line", ReadyLine(a));
        return;
    }
    if (a == Arm::Host) return HostPhase(a, HPh::Own, "own");
    TableView t;
    if (!coop::atv_sync::ReadTable(kKey, t)) return HostFail(a, "the ATV is gone", "no ATV", "the world's ATV");
    if (!ReadMask(t.actor, &h.before) || !(h.before & kWheelBit))
        return HostFail(a, "the ATV has no rear wheel to knock off", "mask " + Hex(h.before), "bit 2 set");
    coop::atv_host_sync::Vitals was;
    if (!coop::atv_host_sync::ReadVitals(t.actor, was) || !ue_wrap::atv::SetBattery(t.actor, kCharge))
        return HostFail(a, "the ATV's charge could not be set", "no charge", "50");
    coop::atv_host_sync::PublishIfChanged(kKey, t.actor, was);
    AC::Snapshot snap;
    if (!AC::Read(t.actor, snap)) return HostFail(a, "the ATV's condition does not read", "no read", "a read");
    if (!snap.hasSpare && !GiveSpare(t.actor, snap))   // the arm needs a spare to take
        return HostFail(a, "the ATV could not be given a spare", "not written", "spare 1");
    h.baseProps = WheelProps();
    h.parts = coop::atv_part_intent::GetStats();
    h.run.from = Clock::now();
    HostPhase(a, HPh::Seated, "seated");
}

// arm host: the host owns the idle ATV (it syncs it and nobody sits in it).
void HostOwn(Arm a, const TableView& t) {
    if (t.syncerSlot == 0 && t.occupantSlot == kNoSeat) return HostPhase(a, HPh::Fire, "fire");
    if (!Past(g_h.run.at, kFailBound)) return;
    char got[64];
    std::snprintf(got, sizeof(got), "occupant %u syncer %u", static_cast<unsigned>(t.occupantSlot),
                  static_cast<unsigned>(t.syncerSlot));
    HostInvalid(a, "the host never owned the idle ATV", got, "occupant 255 syncer 0");
}

void HostFire(Arm a, const TableView& t) {
    HostState& h = g_h;
    if (!ReadMask(t.actor, &h.before) || !(h.before & kWheelBit))
        return HostFail(a, "the ATV has no rear wheel to knock off", "mask " + Hex(h.before), "bit 2 set");
    std::string why;
    if (!KnockOff(t.actor, kWheel, &why)) return HostFail(a, "the host's eject did not run", why, "damageWheel called");
    HostPhase(a, HPh::Judge, "judge");
}

// arm host: the host's own wheel is gone, which the game's eject does in the same call.
void HostJudgeHost(Arm a, const TableView& t) {
    uint8_t now = 0;
    if (ReadMask(t.actor, &now) && !(now & kWheelBit)) {
        char nums[64];
        std::snprintf(nums, sizeof(nums), "mask %02X -> %02X in %lld ms", static_cast<unsigned>(g_h.before),
                      static_cast<unsigned>(now), Ms(g_h.run.at, Clock::now()));
        Pass("host", a, g_h.run, nums);
        return;
    }
    if (Past(g_h.run.at, kFailBound))
        HostInvalid(a, "the host's damageWheel did not eject the wheel", "mask " + Hex(now), "bit 2 clear");
}

// arm client: the client sits and syncs the ATV.
void HostSeated(Arm a, const TableView& t) {
    if (t.occupantSlot == kSlot && t.syncerSlot == kSlot) return HostPhase(a, HPh::Judge, "judge");
    if (!Past(g_h.run.from, kSeatBound)) return;
    char got[64];
    std::snprintf(got, sizeof(got), "occupant %u syncer %u", static_cast<unsigned>(t.occupantSlot),
                  static_cast<unsigned>(t.syncerSlot));
    HostInvalid(a, "the table never named the client occupant and syncer", got, "occupant 1 syncer 1");
}

// arm client, the host's own spare: whether the driver's blocks differed once too often since.
bool Untold() {
    HostState& h = g_h;
    const unsigned long long n = CS::ReadCounters().presenceSkippedDiffering;
    if (n == h.differed || Clock::now() - h.untoldAt < kTellPace) return false;
    h.differed = n;
    h.untoldAt = Clock::now();
    return ++h.untold >= kUntoldBlocks;
}

// arm client, the three asks ran: what they left on the host's copy, and one run for each ask.
bool AsksHeld(Arm a, const TableView& t) {
    AC::Snapshot s;
    if (!AC::Read(t.actor, s) || s.dur[kWheel] < kFitDurability - 1.f || s.dur[kWheel] > kFitDurability + 0.1f)
        return HostFail(a, "the socket does not hold the fitted wheel's durability", std::to_string(s.dur[kWheel]),
                        std::to_string(kFitDurability)), false;
    const float charge = ue_wrap::atv::GetBattery(t.actor);
    if (charge > kCharge - kSpent + 0.2f || charge < kCharge - 2.f * kSpent)
        return HostFail(a, "the host's copy did not take the charge the driver's copy spent", std::to_string(charge),
                        std::to_string(kCharge - kSpent)), false;
    const auto st = coop::atv_part_intent::GetStats();
    const uint64_t ran = st.ran - g_h.parts.ran, refused = st.refused - g_h.parts.refused;
    if (ran != kAskCount || refused != 0)
        return HostFail(a, "the host did not run each ask once", "ran " + Plus(ran) + " refused " + Plus(refused),
                        "ran +3 refused +0"), false;
    UE_LOGI("[ATV-EJECT-DRILL] host arm=client the asks left durability %.1f, charge %.1f", s.dur[kWheel], charge);
    return true;
}

// arm client: at each line of the client the host's ATV and world stand as the step wants, the client still the syncer. The
// client's copy shows a step only by the host's word, so the host's own is there before the line and a miss is no wait.
void HostJudgeClient(Arm a, const TableView& t) {
    HostState& h = g_h;
    const StepWant& w = kSteps[h.step];
    if (!DC::PollDue() || !DC::ChatHasLive(w.line)) {
        if (h.step == kAskCount && Untold())
            return HostFail(a, "the driver is not told of the host's own spare", "its blocks go on differing", w.line);
        if (Past(h.run.at, kSeatBound)) HostInvalid(a, "the client never said its step", "no line", w.line);
        return;
    }
    std::string got;
    if (!Stands(t.actor, w, h.baseProps, &got))
        return HostFail(a, std::string("the host's ATV does not stand as the client's after: ") + w.line, got, Wanted(w));
    if (t.syncerSlot != kSlot)
        return HostInvalid(a, "the client no longer synced the ATV", "syncer " + std::to_string(t.syncerSlot), "syncer 1");
    UE_LOGI("[ATV-EJECT-DRILL] host arm=client step %d stands: %s", h.step + 1, got.c_str());
    if (h.step + 1 == kStepCount) {
        Pass("host", a, h.run, got);
        DC::Say(kKeptLine);
        return;
    }
    if (h.step + 1 == kAskCount) {
        AC::Snapshot s;
        if (!AsksHeld(a, t)) return;
        if (!AC::Read(t.actor, s) || !GiveSpare(t.actor, s))
            return HostInvalid(a, "the host's own ATV could not be given a spare", "not written", "spare 1");
        h.differed = CS::ReadCounters().presenceSkippedDiffering;
        h.untoldAt = Clock::now();
    }
    DC::Say(HeldLine(h.step));
    ++h.step;
    h.run.at = Clock::now();
}

void HostTick(coop::net::Session* s, Arm a) {
    HostState& h = g_h;
    if (h.run.done) return;
    if (h.run.at == Clock::time_point{}) {   // the bounds run from the edge of slot 1 being in the world
        if (!s->IsSlotWorldReady(kSlot)) return;
        HostPhase(a, HPh::Wait, "wait");
    }
    const HPh p = static_cast<HPh>(h.run.phase);
    if (p == HPh::Wait) return HostWait(a);
    TableView t;
    if (!coop::atv_sync::ReadTable(kKey, t)) {   // a miss is a wait: the index may be rebuilding
        if (Past(h.run.at, kFailBound)) HostInvalid(a, "the ATV left the table", "no ATV", "the world's ATV");
        return;
    }
    switch (p) {
    case HPh::Own:    return HostOwn(a, t);
    case HPh::Fire:   return HostFire(a, t);
    case HPh::Judge:  return a == Arm::Host ? HostJudgeHost(a, t) : HostJudgeClient(a, t);
    case HPh::Seated: return HostSeated(a, t);
    case HPh::Wait:   return;
    }
}

// ---- the client ----

enum class CPh : int { Ready, Walk, Sit, Owned, Judge, Told, Hold, Kept, GotOut, Back, Park };

struct ClientState {
    Run                                             run;
    bool                                            idleSaid = false;
    CS::Counters                                    base{};    // the lane's counters at the ready line
    uint8_t                                         before = 0;
    int                                             baseProps = 0;   // arm client: wheel props at the ready line
    int                                             step = 0;        // arm client: the step awaited on this copy
    Clock::time_point                               readyAt{};
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    atv_seat::SitTry                                sit;
    uint64_t                                        appliedAtLeave = 0;   // the blocks applied at the get-out, then at the loss
    uint32_t                                        seenCheck = 0, placesAtSpent = 0, seenMoves = 0;
    bool                                            spent = false;
    int                                             held = 0;
    std::string                                     failed;   // the steps that failed
} g_c;

void ClientPhase(Arm a, CPh p, const char* name) { Enter(g_c.run, "client", a, static_cast<int>(p), name); }

void WalkCancel() {
    if (g_c.walk && g_c.walk->state.load() == 0) coop::director::CancelBackgroundWalk(*g_c.walk);
    g_c.walk.reset();
}

void ClientFail(Arm a, const std::string& what, const std::string& got, const std::string& want) {
    Fail("client", a, g_c.run, what, got, want);
    WalkCancel();
}

// A bound that ran out with no event to decide on.
void ClientInvalid(Arm a, const std::string& what, const std::string& got, const std::string& want) {
    Invalid("client", a, g_c.run, what, got, want);
    WalkCancel();
}

// The client's streams run and the table holds an ATV whose copy still has its rear wheel: the base counters are taken,
// the ready line said, and the arm starts (arm host judges, arm client walks to the ATV).
void ClientReady(Arm a) {
    ClientState& c = g_c;
    TableView t;
    if (StreamsRun() && coop::atv_sync::ReadTable(kKey, t)) {
        if (!ReadMask(t.actor, &c.before) || !(c.before & kWheelBit))
            return ClientFail(a, "the ATV has no rear wheel to knock off", "mask " + Hex(c.before), "bit 2 set");
        ue_wrap::FVector at{};
        ue_wrap::FRotator rot{};
        if (a == Arm::Client && !ue_wrap::atv::GetRootTransform(t.actor, at, rot))
            return ClientFail(a, "the ATV's root does not read", "no transform", "root transform");
        c.base = CS::ReadCounters();
        c.baseProps = WheelProps();
        c.readyAt = Clock::now();
        c.run.from = c.readyAt;
        DC::Say(ReadyLine(a));
        if (a == Arm::Host) return ClientPhase(a, CPh::Judge, "judge");
        c.walk = coop::director::StartBackgroundWalk(at, kSitReachCm, kWalkDeadlineS);
        UE_LOGI("[ATV-EJECT-DRILL] client arm=client the ATV is at (%.0f,%.0f,%.0f), walking to it", at.X, at.Y, at.Z);
        return ClientPhase(a, CPh::Walk, "walk");
    }
    if (Past(c.run.at, kFailBound))
        ClientInvalid(a, "the client's streams or the ATV's table never held", "not ready", "streams running, ATV indexed");
}

// arm host: the client's live copy loses the wheel once, through the verb the lane runs on a mirror: with the bit clear,
// updTires +1 passes and more than one call is the 20 Hz refire a mis-gated presence rule causes.
void ClientJudgeHost(Arm a, const TableView& t) {
    ClientState& c = g_c;
    const CS::Counters now = CS::ReadCounters();
    const uint64_t skipped = now.presenceSkippedDiffering - c.base.presenceSkippedDiffering;
    if (skipped != 0)
        return ClientFail(a, "the host's wheel presence was skipped on the client", "skipped " + Plus(skipped),
                          "skipped +0");
    const uint64_t tires = now.updTiresCalled - c.base.updTiresCalled;
    uint8_t mask = 0;
    const bool read = ReadMask(t.actor, &mask);
    if (read && !(mask & kWheelBit) && tires > 1)
        return ClientFail(a, "the client's copy ran updTires more than once for one eject", "updTires " + Plus(tires),
                          "updTires +1");
    if (read && !(mask & kWheelBit) && tires == 1) {
        char nums[64];
        std::snprintf(nums, sizeof(nums), "updTires %s, mask %02X, %lld ms after ready", Plus(tires).c_str(),
                      static_cast<unsigned>(mask), Ms(c.readyAt, Clock::now()));
        Pass("client", a, c.run, nums);
        return;
    }
    if (Past(c.readyAt, kFailBound))
        ClientInvalid(a, "the host's eject never reached the client's copy",
                      "updTires " + Plus(tires) + ", mask " + Hex(mask), "updTires +1, bit 2 clear");
}

void ClientWalk(Arm a) {
    const int state = g_c.walk->state.load();
    if (state == 2) return ClientFail(a, "the director's walk to the ATV did not arrive", "walk failed", "arrived");
    if (state == 1) ClientPhase(a, CPh::Sit, "sit");
}

// The seat through the game's own verb, then the host's grant.
void ClientSit(Arm a, const TableView& t, void* player, uint8_t self) {
    ClientState& c = g_c;
    if (!atv_seat::TrySit(player, t.actor, c.sit)) {
        if (Past(c.run.from, kSeatBound)) ClientInvalid(a, "the sit never finished", "no grant", "seated");
        return;
    }
    if (coop::atv_sync::ActorSeatedBy(self) != t.actor)
        return ClientFail(a, "the sit did not take (see the [ATVP] sit lines)", "not seated", "seated");
    ClientPhase(a, CPh::Owned, "owned");
}

// The host's table names this client the syncer: the copy owns the tick, and the eject is fired on it.
void ClientOwned(Arm a, const TableView& t, uint8_t self) {
    ClientState& c = g_c;
    if (t.syncerSlot != self) {
        if (!Past(c.run.from, kSeatBound)) return;
        char got[32];
        std::snprintf(got, sizeof(got), "syncer %u", static_cast<unsigned>(t.syncerSlot));
        return ClientInvalid(a, "the table never named this client the syncer", got, "syncer = this client");
    }
    if (!ReadMask(t.actor, &c.before) || !(c.before & kWheelBit))
        return ClientFail(a, "the ATV has no rear wheel to knock off", "mask " + Hex(c.before), "bit 2 set");
    AC::Snapshot snap;
    if (!AC::Read(t.actor, snap) || !snap.hasSpare)
        return ClientFail(a, "the host's spare is not on this copy", "spare 0", "spare 1");
    const float charge = ue_wrap::atv::GetBattery(t.actor);
    if (charge < kCharge - 1.f || charge > kCharge + 1.f)
        return ClientFail(a, "the host's charge is not on this copy", std::to_string(charge), std::to_string(kCharge));
    ue_wrap::atv::SetBattery(t.actor, charge - kSpent);
    std::string why;
    if (!KnockOff(t.actor, kWheel, &why)) return ClientFail(a, "the client's eject did not run", why, "damageWheel called");
    ClientPhase(a, CPh::Judge, kSteps[0].line);
}

// arm client: this copy stands as the awaited step wants: the line goes out.
void ClientJudgeClient(Arm a, const TableView& t) {
    ClientState& c = g_c;
    const StepWant& w = kSteps[c.step];
    std::string got;
    if (!Stands(t.actor, w, c.baseProps, &got)) {
        if (Past(c.run.at, kFailBound)) ClientInvalid(a, "this copy never stood as its act leaves it", got, Wanted(w));
        return;
    }
    DC::Say(w.line);
    UE_LOGI("[ATV-EJECT-DRILL] client arm=client step %d stands: %s", c.step + 1, got.c_str());
    if (++c.step == kStepCount) return ClientPhase(a, CPh::Kept, "kept");
    ClientPhase(a, CPh::Told, "told");
}

// arm client: the host held its own ATV against the last step: the next act runs.
void ClientTold(Arm a, const TableView& t, void* player) {
    ClientState& c = g_c;
    const std::string held = HeldLine(c.step - 1);
    if (!DC::PollDue() || !DC::ChatHasLive(held)) {
        if (Past(c.run.at, kFailBound)) ClientInvalid(a, "the host never held the step", "no line", held);
        return;
    }
    if (c.step == kAskCount) return ClientPhase(a, CPh::Judge, kSteps[kAskCount].line);
    if (c.step == 1) {
        if (!TakeSpare(player, t.actor)) return ClientFail(a, "the spare's take did not run", "no call", "called");
        return ClientPhase(a, CPh::Judge, kSteps[1].line);
    }
    if (!coop::dev::drill_hand::TakeIntoHandNow(kWheelItem, kWheelClass))
        return ClientInvalid(a, "the client's hand did not take a wheel", "not held", "a wheel held");
    ClientPhase(a, CPh::Hold, "hold");
}

// arm client: the wheel is in the hand: into the bare socket with it.
void ClientHold(Arm a, const TableView& t) {
    void* held = coop::hand_item::LocalHandActor();
    if (!held || !R::IsLive(held) || !coop::hand_item::IsLocalHandViewActor(held)) {
        if (Past(g_c.run.at, kFailBound)) ClientInvalid(a, "no wheel came into the client's hand", "empty", "a wheel held");
        return;
    }
    if (!FitHeld(t.actor, held, kWheel, kFitDurability)) return ClientFail(a, "the fit did not run", "no call", "putTire called");
    ClientPhase(a, CPh::Judge, kSteps[2].line);
}

// The host ran the three and its own ATV held each: the client gets out through the ATV's own dismount.
void ClientKept(Arm a, const TableView& t) {
    ClientState& c = g_c;
    if (DC::PollDue() && DC::ChatHasLive(kKeptLine)) {
        c.appliedAtLeave = CS::ReadCounters().applied;
        if (!ue_wrap::atv::Dismount(t.actor))
            return ClientInvalid(a, "the game's dismount did not run", "no call", "dismount");
        ClientPhase(a, CPh::GotOut, "got-out");
        return;
    }
    if (Past(c.run.at, kFailBound)) ClientInvalid(a, "the host never said it ran the three steps", "no line", kKeptLine);
}

// A step that failed is said at once; with the drill's red row on, the drill goes on to the next step.
bool GoesOn() {
    static const bool on = coop::config::ResolveEnum(coop::config_registry::rows::atv_eject_after_red) != "off";
    return on;
}

void StepFailed(const char* step, const std::string& what) {
    UE_LOGW("[ATV-EJECT-DRILL] STEP FAIL %s: %s", step, what.c_str());
    if (!g_c.failed.empty()) g_c.failed += ", ";
    g_c.failed += step;
}

void ClientEnd() {
    ClientState& c = g_c;
    CD::WatchRest(nullptr);
    c.run.done = true;
    namespace RV = coop::rig_verdict;
    if (c.failed.empty())
        RV::Say("atv-eject-drill", RV::Outcome::Pass, "the wheel came back and the parked copy was left after three");
    else
        RV::Say("atv-eject-drill", RV::Outcome::Fail, "steps: %s", c.failed.c_str());
}

void ParkBegin(Arm a, const TableView& t) {
    CD::WatchRest(t.actor);
    g_c.seenCheck = g_c.placesAtSpent = g_c.seenMoves = 0;
    g_c.spent = false;
    g_c.held = 0;
    ClientPhase(a, CPh::Park, "park");
}

// The ATV is the host's again and a block of it was applied here, which seeds the lane's baseline: this copy alone loses the
// wheel, with no prop, as no act of the game's does since the host runs them all.
void ClientGotOut(Arm a, const TableView& t) {
    ClientState& c = g_c;
    const uint64_t applied = CS::ReadCounters().applied;
    AC::Snapshot have;
    if (t.syncerSlot != 0 || applied == c.appliedAtLeave || !AC::Read(t.actor, have)) {
        if (Past(c.run.at, kFailBound))
            ClientInvalid(a, "no block of the host's was applied after the get-out", "applied +0", "applied >= +1");
        return;
    }
    if (!AC::WritePresence(t.actor, static_cast<uint8_t>(have.mask & ~kWheelBit), have.hasSpare) ||
        !AC::CallVerb(t.actor, AC::Verb::UpdTires))
        return ClientInvalid(a, "the wheel could not be taken off this copy", "no write", "bit 2 clear");
    c.appliedAtLeave = applied;
    ClientPhase(a, CPh::Back, "back");
}

// Step wheel: the host's next block must put the wheel back on this copy. A block applied since with the wheel still off
// is the failure.
void ClientBack(Arm a, const TableView& t) {
    ClientState& c = g_c;
    uint8_t now = 0;
    const bool read = ReadMask(t.actor, &now);
    if (read && (now & kWheelBit)) {
        UE_LOGI("[ATV-EJECT-DRILL] client STEP PASS wheel: the host's block put it back, mask %02X",
                static_cast<unsigned>(now));
        return ParkBegin(a, t);
    }
    const uint64_t applied = CS::ReadCounters().applied - c.appliedAtLeave;
    if (read && t.syncerSlot == 0 && applied > 0) {
        StepFailed("wheel", "a block of the host's was applied after the loss and the mask is " + Hex(now));
        if (!GoesOn()) return ClientEnd();
        // The park step is judged on a whole copy.
        AC::Snapshot have;
        if (!AC::Read(t.actor, have) || !AC::WritePresence(t.actor, have.mask | kWheelBit, have.hasSpare) ||
            !AC::CallVerb(t.actor, AC::Verb::UpdTires))
            return ClientInvalid(a, "the wheel could not be put back on this copy", "no write", "mask bit 2");
        return ParkBegin(a, t);
    }
    if (Past(c.run.at, kFailBound))
        ClientInvalid(a, "no block of the host's was applied after the loss", "applied " + Plus(applied),
                      "applied >= +1");
}

// The whole rig set beside the author's pose, at rest.
bool SetOff(void* actor, const CD::RestCheck& r) {
    const ue_wrap::FVector to{r.at.X + kOffCm, r.at.Y, r.at.Z};
    return ue_wrap::atv_rig::TeleportRig(actor, to, r.rot) &&
           ue_wrap::atv_rig::SetRigVelocity(actor, ue_wrap::FVector{}, ue_wrap::FVector{});
}

// Step park: until the episode's three re-places are used the copy is set off again after each check; from then on it
// is left alone, and the corrector must leave it through two checks past the episode. A parked author holds still: one that
// moves starts the count again, and the bound then says INVALID.
void ClientPark(Arm a, const TableView& t) {
    ClientState& c = g_c;
    const CD::RestCheck r = CD::LastRestCheck();
    if (r.seq == c.seenCheck) {
        if (Past(c.run.at, kFailBound))
            ClientInvalid(a, "the corrector's checks of the parked copy stopped", Plus(r.seq) + " checks",
                          "three re-places, then two checks past the episode");
        return;
    }
    c.seenCheck = r.seq;
    // An author that moved ended the episode, and the copy is re-placed anew by design: the step is counted from here.
    if (r.moves != c.seenMoves) {
        UE_LOGI("[ATV-EJECT-DRILL] client park: the host's ATV moved (%u packets), the re-places are counted again",
                static_cast<unsigned>(r.moves - c.seenMoves));
        c.seenMoves = r.moves;
        c.spent = false;
        c.held = 0;
    }
    if (!c.spent) {
        if (r.spent) {
            c.spent = true;
            c.placesAtSpent = r.places;
        }
        if (!SetOff(t.actor, r))
            ClientInvalid(a, "the copy could not be set off its author", "no write", "8 cm off");
        return;
    }
    const std::string dist = std::to_string(r.distCm) + " cm";
    if (r.places > c.placesAtSpent) {
        if (r.distCm > kLeftCm)
            return ClientInvalid(a, "the copy was past the band when it was re-placed", dist, "5 to 10 cm");
        StepFailed("park", "a fourth re-place of a copy " + dist + " off");
        return ClientEnd();
    }
    if (r.distCm <= kBandCm || r.distCm > kLeftCm)
        return ClientInvalid(a, "the copy did not stay in the sag band", dist, "5 to 10 cm");
    if (!r.pastEpisode || ++c.held < kLeftChecks) return;
    UE_LOGI("[ATV-EJECT-DRILL] client STEP PASS park: left %.1f cm off after three re-places, %d checks past the episode",
            r.distCm, c.held);
    ClientEnd();
}

void ClientTick(Arm a) {
    ClientState& c = g_c;
    if (c.run.done) return;
    const uint8_t self = coop::players::Registry::Get().LocalPeerId();
    void* player = coop::players::Registry::Get().Local();
    if (!coop::net_pump::HasAnnouncedWorldReady() || !player || self == 0 || self >= coop::players::kMaxPeers) return;
    if (self != kSlot) {
        if (!c.idleSaid) {
            c.idleSaid = true;
            UE_LOGI("[ATV-EJECT-DRILL] client idles: this client is slot %u, the drill acts on slot %u",
                    static_cast<unsigned>(self), static_cast<unsigned>(kSlot));
        }
        return;
    }
    if (c.run.at == Clock::time_point{}) ClientPhase(a, CPh::Ready, "ready");   // the bounds run from the world-ready edge
    const CPh p = static_cast<CPh>(c.run.phase);
    if (p == CPh::Ready) return ClientReady(a);
    TableView t;
    if (!coop::atv_sync::ReadTable(kKey, t)) {   // a miss is a wait: the index may be rebuilding
        if (Past(c.run.at, kFailBound)) ClientInvalid(a, "the ATV left the table", "no ATV", "the world's ATV");
        return;
    }
    switch (p) {
    case CPh::Walk:   return ClientWalk(a);
    case CPh::Sit:    return ClientSit(a, t, player, self);
    case CPh::Owned:  return ClientOwned(a, t, self);
    case CPh::Judge:  return a == Arm::Host ? ClientJudgeHost(a, t) : ClientJudgeClient(a, t);
    case CPh::Told:   return ClientTold(a, t, player);
    case CPh::Hold:   return ClientHold(a, t);
    case CPh::Kept:   return ClientKept(a, t);
    case CPh::GotOut: return ClientGotOut(a, t);
    case CPh::Back:   return ClientBack(a, t);
    case CPh::Park:   return ClientPark(a, t);
    case CPh::Ready:  return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    const Arm a = ArmOf();
    if (a == Arm::Off || !s) return;
    if (s->role() == coop::net::Role::Host) HostTick(s, a);
    else if (s->connected()) ClientTick(a);
}

void OnDisconnect() {
    CD::WatchRest(nullptr);
    WalkCancel();
    g_h = HostState{};
    g_c = ClientState{};
}

}  // namespace coop::dev::atv_eject_drill
