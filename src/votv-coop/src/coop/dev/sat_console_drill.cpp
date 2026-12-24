// coop/dev/sat_console_drill.cpp -- see coop/dev/sat_console_drill.h.

#include "coop/dev/sat_console_drill.h"
#include "coop/dev/sat_console_drill_holds.h"

#include "coop/config/config.h"
#include "coop/interactables/sat_console_sync.h"
#include "coop/session/rig_verdict.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // LocalPeerId: the typist is slot 1, an observer is not
#include "coop/session/host_world_settle.h"  // the solo arm starts when the host's world has settled
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <string>
#include <vector>

namespace coop::dev::sat_console_drill {
namespace {

namespace SC = ue_wrap::sat_console;
namespace SU = coop::sat_console_sync;
namespace D  = ue_wrap::dish;
namespace SB = ue_wrap::serverbox;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

constexpr float    kFixture       = 0.4242f; // the host's lowered calibration, a value no dish rests at: 35 s back to full
constexpr float    kFixtureNear   = 0.002f;  // the client knows the fixture dish by its value
constexpr int      kRejoinDishes  = 5;       // rejoin: dishes lowered to nothing, a minute's ramp each
constexpr float    kFull          = 0.999f;
constexpr uint64_t kArmBoundMs    = 60000;   // the fixture crosses by the calibration lane's poll
constexpr uint64_t kCalBoundMs    = 120000;  // a ramp from 0.4242 takes 35 s; a round trip and the lane's poll on top
constexpr float    kZeroed        = 0.01f;   // rejoin, conflict: a dish the host zeroed has reached this client
constexpr uint64_t kAnswerBoundMs = 30000;
constexpr int      kDishes        = 64;
constexpr uint64_t kCheckEveryMs  = 250;     // a wait reads the log and counts gift boxes (an object walk) 4 a second
constexpr int      kTagCal        = 0x53434443;  // 'SCDC'
UE_FACT_FN(kRowCalibratteDish, "dev.sat_console_drill", L"ui_console_C", L"calibratteDish", Declared);

enum class Step : uint8_t { Arm, CalWait, SauceWait, HashWait, AllWait, ConflictHold, ConflictWait, Done };
Step     g_step = Step::Arm;
uint64_t g_stepMs = 0;
int      g_session = 1;
int32_t  g_dish = -1;
int      g_boxesBefore = 0;
bool     g_sawBusy = false;  // the terminal read busy while the host's calibration ran
bool     g_watched = false;
int      g_calHere = 0;        // calibratteDish bodies on this peer's own terminal
int      g_calForClients = 0;  // HOST: calibratteDish bodies on a terminal it runs for a client
uint64_t g_nextCheckMs = 0;
bool     g_hostArmed = false;
bool     g_entered = false;        // CLIENT: its player entered a console, which its lines are typed at
bool     g_claimed = false;        // CLIENT: that console's claim stood, and the arm's bound counts from there
bool     g_conflictEntered = false;  // HOST, conflict: its player entered the first console
bool     g_conflictTyped = false;  // HOST, conflict: its sd.calall was typed at the first console
uint64_t g_baseConflicts = 0, g_baseHostRan = 0, g_baseHostRefused = 0;  // HOST, conflict: the lane's counts when it typed
bool     g_hostDone = false;
int      g_hostBoxesBefore = 0;  // HOST: gift boxes when it armed

const std::string& Mode() {
    static const std::string s = coop::config::ResolveString(::coop::config_registry::rows::sat_console_drill);
    return s;
}
bool Rejoin() { return Mode() == "rejoin"; }
// rejoin: this process is the second life of the typist, which the rig restarted.
bool Returned() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::sat_console_drill_life) == "2";
    return Rejoin() && s;
}
bool Conflict() { return Mode() == "conflict" || Mode() == "conflict_red"; }
bool Zeroes() { return Rejoin() || Conflict(); }  // the arms that need an sd.calall that outlasts the moment: dishes lowered to nothing
bool Solo() { return Mode() == "solo"; }
bool Enabled() { return Mode() == "run" || Zeroes() || Mode() == "holds" || Solo(); }

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

bool Expired(uint64_t bound) { return ::GetTickCount64() - g_stepMs > bound; }

void Fail(const char* why) {
    UE_LOGW("[SAT-DRILL] FAIL in session %d: %s", g_session, why);
    g_step = Step::Done;
}

void Abandon(const char* why) {
    UE_LOGW("[SAT-DRILL] ABANDONED on the client in session %d: %s", g_session, why);
    g_step = Step::Done;
}

sg::Verdict OnCalPre(const sg::Call& c) {
    if (c.object == SC::LocalTerminal()) ++g_calHere;
    else ++g_calForClients;
    return sg::Verdict::Run;
}

void EnsureWatched() {
    if (g_watched) return;
    g_watched = true;
    sg::WatchName(kRowCalibratteDish, kTagCal, OnCalPre, nullptr);
}

std::wstring Log(void* term) {
    std::wstring log;
    SC::ReadLog(term, log);
    return log;
}

// Each step starts from a cleared log: the log keeps only its last 3000 characters, so a position in it
// does not survive a long answer. `clr` is the terminal's own, run here and never sent: the control.
bool Type(void* term, const wchar_t* line, Step next) {
    const uint64_t sent = SU::LaneCounts().linesSent;
    SC::RunCommand(term, L"clr");
    if (SU::LaneCounts().linesSent != sent) {
        Fail("clr, the terminal's own command, was sent to the host");
        return false;
    }
    SC::RunCommand(term, line);
    UE_LOGI("[SAT-DRILL] client: typed '%ls'", line);
    Go(next);
    return true;
}

int GiftBoxes() {
    int n = 0;
    for (void* o : R::FindObjectsByClass(L"prop_container_giftbox_C"))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}

// The dish the host lowered for the drill, known by its value, or -1 until the calibration lane brings it.
int32_t FixtureDish(float& cal) {
    D::DishCalibration rows[kDishes];
    const int32_t n = D::ReadCalibrations(rows, kDishes);
    for (int32_t i = 0; i < n; ++i) {
        if (std::fabs(rows[i].value - kFixture) <= kFixtureNear) {
            cal = rows[i].value;
            return rows[i].index;
        }
    }
    return -1;
}

float CalibrationOf(int32_t index) {
    D::DishCalibration rows[kDishes];
    const int32_t n = D::ReadCalibrations(rows, kDishes);
    for (int32_t i = 0; i < n; ++i)
        if (rows[i].index == index) return rows[i].value;
    return -1.f;
}

void ClientTick() {
    // The typist is the client in slot 1, which a rejoin gives back to it; another client runs the same rows and
    // only watches.
    if (g_step == Step::Done || coop::players::Registry::Get().LocalPeerId() != 1) return;
    const uint64_t now = ::GetTickCount64();
    if (g_step != Step::Arm && now < g_nextCheckMs) return;
    g_nextCheckMs = now + kCheckEveryMs;
    if (g_calHere > 0) {
        Fail("calibratteDish ran on this client's own terminal -- the calibration was written here");
        return;
    }
    void* term = SC::LocalTerminal();
    switch (g_step) {
    case Step::Arm: {
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle || !term) {
            g_stepMs = ::GetTickCount64();
            return;
        }
        if (!Conflict()) {
            // A line runs on the host only for the player who holds its console, so the player enters one as the game's
            // panel does and types once its claim stands (the conflict arm enters its own below).
            void* hostPanel = nullptr;
            void* clientPanel = nullptr;
            if (!DrillPanels(hostPanel, clientPanel)) {
                if (Expired(kArmBoundMs)) Abandon("within 60 s (a bound, not a verdict) fewer than two SAT console panels stood");
                return;
            }
            if (!g_entered) {
                if (!EnterConsole(clientPanel)) {
                    Abandon("this player could not enter a console");
                    return;
                }
                g_entered = true;
                return;
            }
            if (!HoldsConsole(clientPanel, static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()))) {
                if (Expired(kArmBoundMs)) Abandon("within 60 s (a bound, not a verdict) this player's claim of its console did not stand");
                return;
            }
            if (!g_claimed) {
                g_claimed = true;
                g_stepMs = ::GetTickCount64();
            }
        }
        if (Zeroes()) {
            // sd.calall runs for minutes once a dish the host zeroed has reached this client.
            D::DishCalibration rows[kDishes];
            const int32_t n = D::ReadCalibrations(rows, kDishes);
            bool zeroed = false;
            for (int32_t i = 0; i < n && !zeroed; ++i) zeroed = rows[i].value <= kZeroed;
            if (!zeroed) {
                if (Expired(kArmBoundMs)) Abandon("no dish the host zeroed reached this client within 60 s");
                return;
            }
            if (Conflict()) {
                // At the second console: the host types at the first. A line runs only for the player who holds its
                // console, so the player enters it as the game's panel does, and types once its claim stands. The red
                // types a line that ends at once, so the host's sd.calall has no run to clash with.
                void* hostPanel = nullptr;
                void* clientPanel = nullptr;
                if (!DrillPanels(hostPanel, clientPanel) || !EnterConsole(clientPanel)) {
                    Abandon("fewer than two SAT console panels stand, or this player could not enter the second");
                    return;
                }
                Go(Step::ConflictHold);
                return;
            }
            Type(term, L"sd.calall", Step::AllWait);
            return;
        }
        float cal = 1.f;
        const int32_t d = FixtureDish(cal);
        if (d < 0) {
            if (Expired(kArmBoundMs)) Abandon("the host's fixture dish did not reach this client within 60 s");
            return;
        }
        g_dish = d;
        // The context, as a panel's con() gives it: the dish and its name.
        if (!SC::CallInit(term, D::TechName(d), false, D::DishByIndex(d))) {
            Abandon("the terminal's init did not run");
            return;
        }
        UE_LOGI("[SAT-DRILL] client: the terminal points at dish %d '%ls' at %.2f", d, D::TechName(d).c_str(), cal);
        Type(term, L"sd.cal", Step::CalWait);
        return;
    }
    case Step::CalWait: {
        bool busy = false;
        if (SC::ReadProcessing(term, busy) && busy) g_sawBusy = true;
        const std::wstring log = Log(term);
        const size_t echo = log.find(L"sd.cal");
        const size_t done = log.find(L"Completed");
        // Read at "Completed": the dish's own precision loss writes it again afterwards.
        const float cal = CalibrationOf(g_dish);
        if (echo == std::wstring::npos || done == std::wstring::npos || done < echo || cal < kFull || busy) {
            if (Expired(kCalBoundMs))
                Abandon("within 120 s (a bound, not a verdict) the host's lines did not show the echo then \"Completed\", the dish did not reach "
                     "full precision here, or the terminal stayed busy");
            return;
        }
        if (!g_sawBusy) {
            Fail("the terminal never read busy while the host's calibration ran");
            return;
        }
        UE_LOGI("[SAT-DRILL] client: the host calibrated dish %d -- its echo and \"Completed\" came back, the terminal "
                "busy for the run, %.3f here", g_dish, cal);
        g_boxesBefore = GiftBoxes();
        Type(term, L"sauce.get", Step::SauceWait);
        return;
    }
    case Step::SauceWait: {
        const std::wstring log = Log(term);
        const int boxes = GiftBoxes();
        if (boxes > g_boxesBefore + 1) {
            Fail("sauce.get made more than one gift box here");
            return;
        }
        if (log.find(L"you got mail") == std::wstring::npos || boxes != g_boxesBefore + 1) {
            if (Expired(kAnswerBoundMs))
                Abandon("within 30 s (a bound, not a verdict) sauce.get did not answer from the host, or the gift boxes here did not go up by one");
            return;
        }
        UE_LOGI("[SAT-DRILL] client: sauce.get answered from the host; gift boxes here %d -> %d", g_boxesBefore, boxes);
        Type(term, L"sv.hash", Step::HashWait);
        return;
    }
    case Step::HashWait: {
        const std::wstring log = Log(term);
        std::wstring code;
        D::ReadHashcode(g_dish, code);
        const std::wstring want = code.empty() ? L"No hashcodes found" : code.substr(0, code.find(L'\n'));
        if (log.find(want) == std::wstring::npos) {
            if (Expired(kAnswerBoundMs)) Abandon("within 30 s (a bound, not a verdict) sv.hash did not answer with this dish's code from the host");
            return;
        }
        const SU::Counts c = SU::LaneCounts();
        UE_LOGI("[SAT-DRILL] client DONE in session %d: %llu line(s) ran on the host, calibratteDish never ran here, "
                "dish %d at full precision, one gift box more, sv.hash answered -- PASS", g_session,
                static_cast<unsigned long long>(c.linesSent), g_dish);
        g_step = Step::Done;
        return;
    }
    case Step::AllWait: {
        // The first life sees its own run start and leaves. The second finds the host's terminal still busy with it,
        // is told so, and gets its lines again; its line answered by a run of its own is the first life's run lost.
        bool busy = false;
        SC::ReadProcessing(term, busy);
        const std::wstring log = Log(term);
        const size_t told = log.find(L"The terminal is busy");
        if (told != std::wstring::npos) {
            const size_t more = log.find(L"recision", told);  // a later "Precision" or "Satellite precision" line
            if (more == std::wstring::npos || !busy) {
                if (Expired(kAnswerBoundMs))
                    Abandon("back at the terminal, told it is busy, but within 30 s (a bound, not a verdict) no line of the running command came, or the "
                         "terminal did not read busy, within 30 s");
                return;
            }
            UE_LOGI("[SAT-DRILL] client DONE in session %d (rejoin): back at a terminal still busy with the command "
                    "left running, told so, and its lines came again -- PASS", g_session);
            g_step = Step::Done;
            return;
        }
        if (Returned()) {
            // Its first answer decides: a run's line after this line's echo, with no "busy" before it, is a new run.
            const size_t echo = log.find(L"sd.calall");
            if (echo != std::wstring::npos && log.find(L"recision", echo) != std::wstring::npos) {
                Fail("the sd.calall the first life left running is lost: this life's was answered by a run of its own, "
                     "not \"The terminal is busy\"");
                return;
            }
            if (Expired(kAnswerBoundMs))
                Abandon("back at the terminal, its sd.calall got neither \"The terminal is busy\" nor a run within 30 s "
                        "(a bound, not a verdict)");
            return;
        }
        if (busy && log.find(L"Precision") != std::wstring::npos) {
            UE_LOGI("[SAT-DRILL] client: leaving mid-command -- the host's sd.calall is busy and printing");
            g_step = Step::Done;
            return;
        }
        if (Expired(kAnswerBoundMs)) Abandon("sd.calall neither started a busy run nor answered busy within 30 s (a bound, not a verdict)");
        return;
    }
    case Step::ConflictHold: {
        void* hostPanel = nullptr;
        void* clientPanel = nullptr;
        if (!DrillPanels(hostPanel, clientPanel)) return;
        if (!HoldsConsole(clientPanel, static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()))) {
            if (Expired(kArmBoundMs)) Abandon("within 60 s (a bound, not a verdict) the claim of the second console did not stand in this client's table");
            return;
        }
        Type(term, Mode() == "conflict" ? L"sd.calall" : L"time", Step::ConflictWait);
        return;
    }
    case Step::ConflictWait: {
        if (Mode() == "conflict_red") {
            if (SU::LaneCounts().linesSent < 1) return;
            UE_LOGI("[SAT-DRILL] client: 'time' went to the host at the second console; its run is already over");
            g_step = Step::Done;
            return;
        }
        bool busy = false;
        SC::ReadProcessing(term, busy);
        if (!busy || Log(term).find(L"Precision") == std::wstring::npos) return;
        UE_LOGI("[SAT-DRILL] client: its sd.calall runs on the host at the second console -- busy and printing; the "
                "host judges the clash");
        g_step = Step::Done;
        return;
    }
    default:
        return;
    }
}

// The fixture: the first dish whose server works lowered to a value no dish rests at; for the rejoin and the
// conflict, the first five lowered to nothing, so an sd.calall outlasts the client's absence. One attempt: a
// world with no such dish abandons the drill rather than search every frame.
void HostArm(coop::net::Session* s) {
    if (g_hostArmed || g_hostDone || !s->AnyWorldReadyPeer()) return;
    if (!D::EnsureResolved() || !SB::EnsureResolved() || !SB::EnsureBreakResolved()) return;
    g_hostArmed = true;
    std::vector<SB::FarmBox> servers;
    SB::ReadFarm(servers);
    const int want = Zeroes() ? kRejoinDishes : 1;
    const float to = Zeroes() ? 0.f : kFixture;
    int lowered = 0;
    for (int32_t i = 0; i < D::Count() && lowered < want; ++i) {
        const std::wstring name = D::TechName(i);
        for (const SB::FarmBox& b : servers) {
            void* const box = b.box;
            if (SB::ReadName(box) != name || SB::ReadIsBroken(box)) continue;
            D::WriteCalibration(i, to);
            ++lowered;
            UE_LOGI("[SAT-DRILL] host: dish %d '%ls' lowered to %.2f for the client to calibrate", i, name.c_str(), to);
            break;
        }
    }
    if (lowered == 0) {
        UE_LOGW("[SAT-DRILL] ABANDONED on the host in session %d: no dish whose server works", g_session);
        g_hostDone = true;
        return;
    }
    g_hostBoxesBefore = GiftBoxes();
}

// Conflict, the host: once the client's run is live on the host (its calibration begun; in the red, its line run), the
// host types sd.calall at the FIRST console. A console may not start the command while another console's runs it, so the
// host must hold the line back, naming the console that runs it, and run nothing. Each outcome is the lane's own count of
// that line's judgement, read the next time the lane has drained the host's lines, never the text on a terminal (the
// terminal's log is repainted when the shown console moves, which this line's own console change causes).
void HostConflict() {
    const bool live = Mode() == "conflict" ? g_calForClients >= 1 : SU::LaneCounts().linesRun >= 1;
    void* term = SC::LocalTerminal();
    void* hostPanel = nullptr;
    void* clientPanel = nullptr;
    if (!live || !term || !DrillPanels(hostPanel, clientPanel)) return;
    if (!g_conflictTyped) {
        // The host's player enters the first console and types once its own claim stands: a line runs only for who holds.
        if (!g_conflictEntered) {
            g_conflictEntered = true;
            if (!EnterConsole(hostPanel)) {
                g_hostDone = true;
                UE_LOGW("[SAT-DRILL] ABANDONED on the host in session %d: its player could not enter the first console", g_session);
            }
            return;
        }
        if (!HoldsConsole(hostPanel, 0)) return;
        g_conflictTyped = true;
        const SU::Counts before = SU::LaneCounts();
        g_baseConflicts = before.conflicts;
        g_baseHostRan = before.hostRan;
        g_baseHostRefused = before.hostRefused;
        SC::RunCommand(term, L"clr");
        SC::RunCommand(term, L"sd.calall");
        UE_LOGI("[SAT-DRILL] host: typed 'sd.calall' at console '%ls' while the client's console runs on",
                SC::PanelName(hostPanel).c_str());
        return;
    }
    const SU::Counts c = SU::LaneCounts();
    if (c.conflicts > g_baseConflicts) {
        g_hostDone = true;
        const std::wstring holder = SU::LastConflictPanel();
        if (holder != SC::PanelName(clientPanel)) {
            UE_LOGW("[SAT-DRILL] FAIL in session %d (%s): the host's sd.calall was held back by console '%ls', not by '%ls' that runs it",
                    g_session, Mode().c_str(), holder.c_str(), SC::PanelName(clientPanel).c_str());
            return;
        }
        UE_LOGI("[SAT-DRILL] host DONE in session %d (%s): sd.calall at '%ls' was held back by '%ls' that runs it, and ran "
                "nowhere -- PASS", g_session, Mode().c_str(), SC::PanelName(hostPanel).c_str(), holder.c_str());
        return;
    }
    if (c.hostRan > g_baseHostRan) {
        g_hostDone = true;
        if (Mode() == "conflict_red")
            UE_LOGW("[SAT-DRILL] FAIL in session %d (%s): the host's sd.calall ran at console '%ls' and nothing held it back: "
                    "console '%ls' had run only 'time', which ended, so no clash stood to be judged (the red arm's end)",
                    g_session, Mode().c_str(), SC::PanelName(hostPanel).c_str(), SC::PanelName(clientPanel).c_str());
        else
            UE_LOGW("[SAT-DRILL] FAIL in session %d (%s): the host's sd.calall ran at console '%ls' although console '%ls' was "
                    "running it", g_session, Mode().c_str(), SC::PanelName(hostPanel).c_str(), SC::PanelName(clientPanel).c_str());
        return;
    }
    if (c.hostRefused > g_baseHostRefused) {
        g_hostDone = true;
        UE_LOGW("[SAT-DRILL] ABANDONED on the host in session %d (%s): the host's sd.calall was refused for another reason "
                "than a clash (the lane's own line says which)", g_session, Mode().c_str());
    }
}

void HostTick(coop::net::Session* s) {
    HostArm(s);
    if (Conflict()) {
        if (!g_hostDone) HostConflict();
        return;
    }
    if (g_hostDone || g_calForClients < 1) return;
    const SU::Counts c = SU::LaneCounts();
    if (Rejoin()) {
        // The returning typist is bound to its terminal as its world is ready, still busy with sd.calall.
        if (c.busyRebinds < 1) return;
        g_hostDone = true;
        UE_LOGI("[SAT-DRILL] host DONE in session %d (rejoin): the returning typist was bound to its terminal while it "
                "still ran, %llu line(s) printed back", g_session, static_cast<unsigned long long>(c.linesReturned));
        return;
    }
    if (c.linesRun < 3) return;
    g_hostDone = true;
    const int boxes = GiftBoxes();
    if (boxes != g_hostBoxesBefore + 1) {
        UE_LOGW("[SAT-DRILL] FAIL in session %d: the client's sauce.get left the host with %d gift box(es), not %d",
                g_session, boxes, g_hostBoxesBefore + 1);
        return;
    }
    UE_LOGI("[SAT-DRILL] host DONE in session %d: ran %llu line(s) for the client on its terminal, calibratteDish %d "
            "time(s) there and %d on its own, %llu line(s) printed back, gift boxes %d -> %d", g_session,
            static_cast<unsigned long long>(c.linesRun), g_calForClients, g_calHere,
            static_cast<unsigned long long>(c.linesReturned), g_hostBoxesBefore, boxes);
}

// Solo, the host with no one joined: once its world has settled its player enters the first console, and once its claim
// stands types tw.check, a line the lane runs on the host's terminal for that console. PASS is the lane having run it and
// its echo on the terminal it was typed at. FAIL is the lane refusing it, or not having run it kSoloDrainTicks of this
// drill's ticks on: the lane drains on every one of those. A bound only says INVALID, naming the gate that stood.
enum class SoloStep : uint8_t { Wait, Enter, Hold, Typed, Done };
SoloStep g_solo = SoloStep::Wait;
uint64_t g_soloMs = 0;          // the phase's first tick
uint64_t g_soloBaseRan = 0, g_soloBaseRefused = 0;  // the lane's counts of the host's lines when the line was typed
int g_soloTicks = 0;          // ticks since it was typed
constexpr int kSoloDrainTicks = 60;
constexpr uint64_t kSoloBoundMs = 15000;

void SoloGateShut(const char* gate) {
    g_solo = SoloStep::Done;
    UE_LOGW("[SAT-DRILL] ABANDONED on the host (%s): within 60 s %s", Mode().c_str(), gate);
    coop::rig_verdict::Say("sat-solo", coop::rig_verdict::Outcome::Invalid, "within 60 s %s", gate);
}

void SoloTick(coop::net::Session* s) {
    if (g_solo == SoloStep::Done || s->role() != coop::net::Role::Host) return;
    const uint64_t now = ::GetTickCount64();
    void* term = SC::LocalTerminal();
    void* hostPanel = nullptr;
    void* clientPanel = nullptr;
    if (g_solo == SoloStep::Wait) {
        if (g_soloMs == 0) g_soloMs = now;
        const char* const shut = !coop::host_world_settle::Settled() ? "the world had not settled"
                                 : !term ? "no console terminal stood"
                                 : !DrillPanels(hostPanel, clientPanel) ? "fewer than two SAT console panels stood"
                                                                        : nullptr;
        if (shut) {
            if (now - g_soloMs > kArmBoundMs) SoloGateShut(shut);
            return;
        }
        if (!EnterConsole(hostPanel)) {
            g_solo = SoloStep::Done;
            UE_LOGW("[SAT-DRILL] ABANDONED on the host (%s): its player could not enter the first console", Mode().c_str());
            coop::rig_verdict::Say("sat-solo", coop::rig_verdict::Outcome::Invalid, "the host could not enter the first console");
            return;
        }
        UE_LOGI("[SAT-DRILL] host (%s): entered console '%ls', connected=%d", Mode().c_str(),
                SC::PanelName(hostPanel).c_str(), s->connected() ? 1 : 0);
        g_solo = SoloStep::Hold;
        g_soloMs = now;
        return;
    }
    if (!term || !DrillPanels(hostPanel, clientPanel)) {
        if (now - g_soloMs > kArmBoundMs)
            SoloGateShut(!term ? "no console terminal stood" : "fewer than two SAT console panels stood");
        return;
    }
    const wchar_t* const line = L"tw.check";
    if (g_solo == SoloStep::Hold) {
        if (!HoldsConsole(hostPanel, 0)) {
            if (now - g_soloMs > kArmBoundMs) {
                g_solo = SoloStep::Done;
                UE_LOGW("[SAT-DRILL] ABANDONED on the host (%s): within 60 s its claim of the console did not stand", Mode().c_str());
                coop::rig_verdict::Say("sat-solo", coop::rig_verdict::Outcome::Invalid, "the host's claim of the console never stood");
            }
            return;
        }
        SC::RunCommand(term, L"clr");
        const SU::Counts before = SU::LaneCounts();
        g_soloBaseRan = before.hostRan;
        g_soloBaseRefused = before.hostRefused;
        SC::RunCommand(term, line);
        UE_LOGI("[SAT-DRILL] host (%s): typed '%ls' with no one joined", Mode().c_str(), line);
        g_solo = SoloStep::Typed;
        g_soloMs = now;
        return;
    }
    const SU::Counts counts = SU::LaneCounts();
    if (counts.hostRefused > g_soloBaseRefused) {
        g_solo = SoloStep::Done;
        UE_LOGW("[SAT-DRILL] FAIL (%s): the lane refused '%ls' (its own line says why)", Mode().c_str(), line);
        coop::rig_verdict::Say("sat-solo", coop::rig_verdict::Outcome::Fail, "tw.check typed with no one joined was refused");
        return;
    }
    const std::wstring log = Log(term);
    if (counts.hostRan > g_soloBaseRan && log.find(line) != std::wstring::npos) {
        g_solo = SoloStep::Done;
        UE_LOGI("[SAT-DRILL] host DONE (%s): '%ls' showed on the console it was typed at, %llu ms on, the lane ran %llu of "
                "the host's lines -- PASS", Mode().c_str(), line, static_cast<unsigned long long>(now - g_soloMs),
                static_cast<unsigned long long>(counts.hostRan - g_soloBaseRan));
        coop::rig_verdict::Say("sat-solo", coop::rig_verdict::Outcome::Pass, "tw.check showed on its console %llu ms on, no one joined",
                               static_cast<unsigned long long>(now - g_soloMs));
        return;
    }
    if (counts.hostRan == g_soloBaseRan && ++g_soloTicks >= kSoloDrainTicks) {
        g_solo = SoloStep::Done;
        UE_LOGW("[SAT-DRILL] FAIL (%s): '%ls' was typed %d ticks ago, the lane ran none of it", Mode().c_str(), line, g_soloTicks);
        coop::rig_verdict::Say("sat-solo", coop::rig_verdict::Outcome::Fail, "tw.check typed with no one joined was never run");
        return;
    }
    if (now - g_soloMs > kSoloBoundMs) {
        g_solo = SoloStep::Done;
        UE_LOGW("[SAT-DRILL] ABANDONED on the host (%s): the lane ran '%ls' and it did not show within 15 s; the log reads '%ls'",
                Mode().c_str(), line, log.substr(0, 200).c_str());
        coop::rig_verdict::Say("sat-solo", coop::rig_verdict::Outcome::Invalid, "tw.check was run and did not show within 15 s");
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Enabled() && Solo() && s && s->running()) {
        TickEnterTail();
        SoloTick(s);
        return;
    }
    if (!Enabled() || !s || !s->connected()) return;
    TickEnterTail();
    if (Mode() == "holds") {
        holds::Tick(s);
        return;
    }
    EnsureWatched();
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick();
}

void OnDisconnect() {
    if (!Enabled()) return;
    if (Mode() == "holds") {
        holds::OnDisconnect();
        return;
    }
    // rejoin, the host: the only client's leave runs this while the session lives on, and the run it watches goes on,
    // so its arm stays: a second arm would zero the dishes under the run.
    if (Rejoin() && g_hostArmed) return;
    ++g_session;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_dish = -1;
    g_sawBusy = false;
    g_calHere = g_calForClients = 0;
    g_hostArmed = g_hostDone = false;
    g_entered = g_claimed = false;
    g_conflictEntered = g_conflictTyped = false;
    g_hostBoxesBefore = 0;
    g_nextCheckMs = 0;
}

}  // namespace coop::dev::sat_console_drill
