// coop/dev/host_code_drill.cpp -- see coop/dev/host_code_drill.h.

#include "coop/dev/host_code_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/join_code_handoff.h"
#include "coop/net/lobby_announcer.h"
#include "coop/net/lobby_client.h"
#include "coop/net/master_slots.h"
#include "coop/net/online_services.h"
#include "coop/net/protocol.h"   // kDefaultPort
#include "coop/session/host_code.h"
#include "coop/session/host_state.h"
#include "coop/session/rig_ready.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/shutdown.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <thread>

namespace coop::dev::host_code_drill {
namespace {

namespace HC = coop::host_code;
namespace HS = coop::host_state;
namespace RV = coop::rig_verdict;
namespace CR = coop::config_registry;

constexpr const char* kTag = "host-code";

// `insecure` is a launch of its own: its master setting differs at the start.
enum class Arm { Off, All, Insecure };

Arm ArmOf(const std::string& v) {
    if (v == "all") return Arm::All;
    if (v == "insecure") return Arm::Insecure;
    return Arm::Off;
}

Arm g_arm = Arm::Off;

// The steps, in the order they run (`all`: ServicesOff to Done; `insecure`: InsStart to InsDone). Each is judged at its own event and
// says one line, tagged K2-DRILL: step <name> PASS. A control step turns a defect on first and needs the SAME judge as the step that
// follows it to report it; then the defect goes off and the step itself runs.
enum class Step {
    ServicesOff, ControlAnnounce, ServicesOn, ControlFields, Fields, ControlPage, Page, ControlPort, Port, ControlRenew, Renew,
    Handoff, OffMidGame, SessionEnd, Done,
    InsStart, ControlInsecure, Insecure, InsDone
};

const char* NameOf(Step s) {
    switch (s) {
    case Step::ServicesOff:     return "services-off";
    case Step::ControlAnnounce: return "control-announce";
    case Step::ServicesOn:      return "services-on";
    case Step::ControlFields:   return "control-fields";
    case Step::Fields:          return "fields";
    case Step::ControlPage:     return "control-page";
    case Step::Page:            return "page";
    case Step::ControlPort:     return "control-port";
    case Step::Port:            return "port";
    case Step::ControlRenew:    return "control-renew";
    case Step::Renew:           return "renew";
    case Step::Handoff:         return "hand-off";
    case Step::OffMidGame:      return "off-mid-game";
    case Step::SessionEnd:      return "session-end";
    case Step::Done:            return "done";
    case Step::InsStart:        return "insecure-start";
    case Step::ControlInsecure: return "control-insecure";
    case Step::Insecure:        return "insecure";
    case Step::InsDone:         return "done";
    }
    return "?";
}

bool IsControl(Step s) {
    return s == Step::ControlAnnounce || s == Step::ControlFields || s == Step::ControlPage || s == Step::ControlPort ||
           s == Step::ControlRenew || s == Step::ControlInsecure;
}

// The step a control stands in front of: a control that fails says the step it guards.
const char* GuardedName(Step s) {
    switch (s) {
    case Step::ControlAnnounce: return "services-on";
    case Step::ControlFields:   return "fields";
    case Step::ControlPage:     return "page";
    case Step::ControlPort:     return "port";
    case Step::ControlRenew:    return "renew";
    case Step::ControlInsecure: return "insecure";
    default:                    return NameOf(s);
    }
}

// What one run holds between events. The codes are kept here, in memory, for the steps to compare and look up; they are never
// logged. Game thread only: every event arrives on it, and a worker's answer is posted to it.
struct Run {
    Step        step = Step::ServicesOff;
    bool        finished = false;    // the one verdict was said
    bool        sawGetting = false;
    bool        sawBusy = false;
    bool        flipped = false;     // the step turned the switch and waits for what follows
    bool        backOn = false;      // the switch goes on again once its going off was told (OnServicesTold)
    std::string oldCode;
    uint32_t    cleartextBefore = 0; // the count of codes sent to a cleartext master when the step began
    HS::DeferredAnnounce armed;      // the kept announce the insecure launch started with, made again for its real step
};
Run g_run;

void Say(RV::Outcome outcome, const char* what, const char* detail = "") {
    RV::Say(kTag, outcome, "%s%s%s", what, detail[0] ? ": " : "", detail);
}

// A defect's switch, live: set for the control, forgotten (its ini line too) when the control ends.
bool SetDefect(const CR::FlagRow& row, bool on) {
    const auto r = on ? coop::config::SetValue(row, "1") : coop::config::ResetValue(row);
    return r != coop::config::SetResult::Refused;
}

bool SetServices(bool on) {
    return coop::config::SetValue(CR::rows::net_online_services, on ? "1" : "0") != coop::config::SetResult::Refused;
}

void Enter(Step s);

// What a control's end undoes: its defect goes off, and what its defect left is put back where the step it guards starts from.
void Release(Step s) {
    switch (s) {
    case Step::ControlAnnounce:
        SetDefect(CR::rows::k2_red_no_announce, false);
        g_run.backOn = SetServices(false);   // the announce was skipped: services off and on again make the real one
        break;
    case Step::ControlFields:   SetDefect(CR::rows::k2_red_hidden_sends, false); break;
    case Step::ControlPage:
        SetDefect(CR::rows::k2_red_no_publish, false);
        // The page took nothing while the defect was on; the switch's change is told to it (the state is published on every change).
        g_run.backOn = SetServices(false);
        break;
    case Step::ControlPort:
        SetDefect(CR::rows::k2_red_no_port, false);
        g_run.backOn = SetServices(false);   // as above: the page takes the port at the next publish
        break;
    case Step::ControlRenew:    SetDefect(CR::rows::k2_red_renew_keeps, false); break;
    case Step::ControlInsecure:
        SetDefect(CR::rows::k2_red_insecure_sends, false);
        // The control's own create is not the real step's: if the real announce makes none, the step has nothing to judge (INVALID).
        coop::net::lobby::ClearSentFields("host");
        break;
    default: break;
    }
}

// The end of a step: PASS goes on to the next, FAIL and INVALID say the one verdict and the run is over at once. A control that ends in
// a verdict says it before anything is released.
void Conclude(Step s, RV::Outcome outcome, const char* why, const char* detail = "") {
    if (g_run.finished || g_run.step != s) return;
    if (outcome == RV::Outcome::Pass) {
        if (IsControl(s)) Release(s);
        UE_LOGI("[K2-DRILL] step %s PASS", NameOf(s));
        Enter(static_cast<Step>(static_cast<int>(s) + 1));
        return;
    }
    g_run.finished = true;
    UE_LOGI("[K2-DRILL] step %s %s %s%s%s", NameOf(s), outcome == RV::Outcome::Fail ? "FAIL" : "INVALID", why,
            detail[0] ? ": " : "", detail);
    const std::string what = std::string(IsControl(s) ? GuardedName(s) : NameOf(s)) + (IsControl(s) ? " control: " : ": ") + why;
    Say(outcome, what.c_str(), detail);
    if (IsControl(s)) Release(s);
}

// A control's end: its judge reported the defect (`caught`), or it did not, which is the run's FAIL.
void ControlEnds(Step s, bool caught) {
    if (caught) Conclude(s, RV::Outcome::Pass, "");
    else Conclude(s, RV::Outcome::Fail, "the check did not catch the defect");
}

// A worker's answer for `s`, said on the game thread where the steps run.
void Later(Step s, std::function<void()> body) {
    ue_wrap::game_thread::Post([s, body] {
        if (!g_run.finished && g_run.step == s) body();
    });
}

// ---- The judges. Each is the one check of its step; the control in front of that step calls the same function. ----

// An empty string is a pass.

// Services came on and the announce that followed has ended: a Code, reached through Getting.
std::string ServicesOnFault(const HC::View& v, bool sawGetting) {
    if (v.state != HC::State::Code) return std::string("no Code will come: the announce ended in ") + HC::StateName(v.state);
    if (!sawGetting) return "the state reached Code without Getting";
    return std::string();
}

// Whether `names` (comma-joined, as lobby::SentFieldNames gives them) holds the field `one`.
bool HasField(const std::string& names, const std::string& one) {
    size_t pos = 0;
    while (pos <= names.size()) {
        size_t end = names.find(',', pos);
        if (end == std::string::npos) end = names.size();
        if (names.compare(pos, end - pos, one) == 0 && end - pos == one.size()) return true;
        pos = end + 1;
    }
    return false;
}

// What is wrong with the fields a hidden row's create or beat carried: what a listing shows and who plays must not be there, and
// `started` (the master's clock for its reachability check) must. An empty description is no field in the record (SentFieldNames),
// so `desc` here is a description with a value.
std::string FieldsFault(const std::string& names) {
    static const char* const kNot[] = {"players", "desc", "day", "mode", "links", "world", "custom", "cheats"};
    std::string found;
    for (const char* f : kNot) {
        if (!HasField(names, f)) continue;
        if (!found.empty()) found += ",";
        found += f;
    }
    if (!found.empty()) return "carried " + found;
    return HasField(names, "started") ? std::string() : std::string("lacks started");
}

// The Players page reads the host's code as the state holds it.
std::string PageFault(const std::string& code) {
    return ui::pause_players::dev::JoinCodeIs(code) ? std::string() : std::string("the page does not show the host's code");
}

// The Players page holds the open port the session has, which the run sets off the default: a fixed default would pass otherwise.
std::string PortFault(uint16_t live) {
    return ui::pause_players::dev::OpenPort() == live ? std::string() : std::string("the page does not hold the session's open port");
}

// The page is judged for the state's last publish: its code at the page step, its open port at the two port steps.
void JudgePage(Step s) {
    if (s == Step::Page) {
        const std::string fault = PageFault(HC::Now().code);
        if (fault.empty()) Conclude(s, RV::Outcome::Pass, "");
        else Conclude(s, RV::Outcome::Fail, fault.c_str());
        return;
    }
    const uint16_t live = HC::Now().openPort;
    if (live == 0 || live == coop::net::kDefaultPort) {
        Conclude(s, RV::Outcome::Invalid, "the session has no open port off the default, so the page's port proves nothing (run with --port)");
        return;
    }
    const std::string fault = PortFault(live);
    if (s == Step::ControlPort) ControlEnds(s, !fault.empty());
    else if (fault.empty()) Conclude(s, RV::Outcome::Pass, "");
    else Conclude(s, RV::Outcome::Fail, fault.c_str());
}

// New code was pressed and its answer is in: the code must be another one.
std::string RenewFault(const HC::View& v, const std::string& oldCode) {
    if (v.state != HC::State::Code || v.code == oldCode) return "the old code survived the renew";
    return std::string();
}

// A master that is cleartext off this machine was announced to: the create holds no code or tag, and the state is Insecure.
std::string InsecureFault(const std::string& create, uint32_t sentSince, HC::State state) {
    if (sentSince != 0 || HasField(create, "code") || HasField(create, "codeTag"))
        return "a join code or its tag was sent to a cleartext master";
    if (state != HC::State::Insecure) return std::string("a cleartext master and the state is ") + HC::StateName(state);
    return std::string();
}

// The renew's two lookups, on a worker: the old code must answer "no such code" at once and the new one must be joinable. A code
// lookup through the join door, the same POST a friend's join makes. Neither code reaches a log line.
void LookUpBoth(std::string oldCode, std::string newCode) {
    std::thread([oldCode, newCode] {
        const std::string url = coop::net::master_slots::Selected().url;
        const coop::net::lobby::JoinInfo gone = coop::net::lobby::LobbyClient::JoinByCode(url, oldCode, 8000);
        const coop::net::lobby::JoinInfo live = coop::net::lobby::LobbyClient::JoinByCode(url, newCode, 8000);
        char why[160];
        if (gone.ok || gone.status != 404) {
            std::snprintf(why, sizeof(why), "status %d", gone.status);
            Later(Step::Renew, [why = std::string(why)] { Conclude(Step::Renew, RV::Outcome::Fail, "the renew left the old code alive", why.c_str()); });
        } else if (!live.ok) {
            std::snprintf(why, sizeof(why), "status %d", live.status);
            Later(Step::Renew, [why = std::string(why)] { Conclude(Step::Renew, RV::Outcome::Fail, "the new code is not joinable", why.c_str()); });
        } else {
            Later(Step::Renew, [] { Conclude(Step::Renew, RV::Outcome::Pass, ""); });
        }
    }).detach();
}

// The bound of a wait for an answer nothing announces; it says only INVALID.
constexpr int kBoundMs = 120000, kStepMs = 100;

// The beat AFTER the next one answered, judged: nothing announces a beat's answer, so it is looked for on a worker. The next answered
// beat may be one that was built before the step's defect went on (or off) and was in flight, so it is only the signal to ask for
// another: that one is built after it, hence after the defect. `s` is the step whose judge reads the beat's fields.
void JudgeNextBeat(Step s) {
    const auto first = HS::Announcer().LastAnsweredBeat().count;
    HS::Announcer().RequestBeat();
    std::thread([s, first] {
        auto base = first;
        bool asked = false;
        for (int waited = 0; waited < kBoundMs; waited += kStepMs) {
            if (coop::shutdown::IsShuttingDown()) return;
            const auto answered = HS::Announcer().LastAnsweredBeat().count;
            if (answered > base && !asked) {
                asked = true;
                base = answered;
                HS::Announcer().RequestBeat();
            } else if (answered > base) {
                const std::string beat = coop::net::lobby::SentFieldNames("beat");
                const std::string fault = FieldsFault(beat);
                Later(s, [s, beat, fault] {
                    if (beat.empty()) Conclude(s, RV::Outcome::Invalid, "a beat was answered and none was recorded");
                    else if (IsControl(s)) ControlEnds(s, fault.rfind("carried", 0) == 0);
                    else if (!fault.empty()) Conclude(s, RV::Outcome::Fail, "a hidden game's beat is wrong", fault.c_str());
                    else Conclude(s, RV::Outcome::Pass, "");
                });
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(kStepMs));
        }
        Later(s, [s] { Conclude(s, RV::Outcome::Invalid, "no beat was answered"); });
    }).detach();
}

// The control of the page: the answer of a renew made while the page takes nothing. The announcer's event comes on the renew's
// thread, after host_code took the new code (it was added first), so the page is read where the steps run.
std::atomic<bool> g_pageWait{false};
bool g_heldAdded = false;   // game thread: the list is subscribed once, at the first control of the page

void OnHeldCode(const coop::net::lobby::HeldCodeEvent& ev) {
    if (ev.reachOnly || ev.failure != coop::net::lobby::HeldFailure::None || !ev.answerOk) return;
    if (!g_pageWait.exchange(false)) return;
    Later(Step::ControlPage, [] { ControlEnds(Step::ControlPage, !PageFault(HC::Now().code).empty()); });
}

// A renew that is refused or whose answer is lost tells the page nothing and fires no such event, so the control would wait for ever:
// its bound says INVALID, the one thing a time may say.
void WaitForRenewAnswer() {
    std::thread([] {
        for (int waited = 0; waited < kBoundMs; waited += kStepMs) {
            if (coop::shutdown::IsShuttingDown() || !g_pageWait.load()) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(kStepMs));
        }
        Later(Step::ControlPage, [] {
            if (g_pageWait.exchange(false)) Conclude(Step::ControlPage, RV::Outcome::Invalid, "the renew gave no new code, so the page cannot be judged");
        });
    }).detach();
}

// The announce of an insecure launch's real step: the lobby the control made is ended and the kept announce made again, as a
// host's retry does, on a worker (a Stop and an announce block).
void AnnounceAgain() {
    const HS::DeferredAnnounce d = g_run.armed;
    std::thread([d] {
        if (coop::shutdown::IsShuttingDown()) return;
        HS::Announcer().Stop();
        HS::ArmDeferredAnnounce(d.name, d.world, d.locked, d.directPort, d.listed, d.direct);
        HS::AnnounceFromArm(false);
        HC::AnnounceStepFinished(false);
    }).detach();
}

// The start of each step: what it does, where it does something.
void Enter(Step s) {
    g_run.step = s;
    g_run.flipped = false;
    g_run.sawGetting = false;
    g_run.sawBusy = false;
    const HC::View v = HC::Now();
    switch (s) {
    case Step::ControlAnnounce:
        // The announce is skipped: with services on, no Code will come, and the judge of services-on must say so.
        if (!SetDefect(CR::rows::k2_red_no_announce, true) || !SetServices(true))
            Conclude(s, RV::Outcome::Invalid, "a switch could not be set");
        g_run.flipped = true;
        break;
    case Step::ServicesOn:
        g_run.flipped = true;
        if (!g_run.backOn) Conclude(s, RV::Outcome::Invalid, "the services switch could not be set");
        break;
    case Step::ControlFields:
        if (HS::ListedState()) { Conclude(s, RV::Outcome::Invalid, "the host is listed, so a hidden row's body cannot be judged"); break; }
        // A beat that carries the listed body: the judge of fields must name what it must not carry.
        if (!SetDefect(CR::rows::k2_red_hidden_sends, true)) { Conclude(s, RV::Outcome::Invalid, "a switch could not be set"); break; }
        JudgeNextBeat(s);
        break;
    case Step::Fields: {
        // The create now (it was made before any defect), the beat when the master has answered the next.
        const std::string fault = FieldsFault(coop::net::lobby::SentFieldNames("host"));
        if (!fault.empty()) Conclude(s, RV::Outcome::Fail, "a hidden game's create is wrong", fault.c_str());
        else JudgeNextBeat(s);
        break;
    }
    case Step::ControlPage:
        // A renew whose answer the page is not told of: the judge of page must say the page is behind.
        if (!SetDefect(CR::rows::k2_red_no_publish, true)) { Conclude(s, RV::Outcome::Invalid, "a switch could not be set"); break; }
        if (!g_heldAdded) {
            g_heldAdded = true;
            coop::net::lobby::heldCodeEvents.Add(&OnHeldCode);
        }
        g_pageWait.store(true);
        if (!HC::Renew()) { Conclude(s, RV::Outcome::Fail, "New code is not offered with a code held"); break; }
        WaitForRenewAnswer();
        break;
    case Step::Page:
    case Step::Port:
        // Judged once the control's end has turned the switch off and on again, which publishes the state (OnServicesTold).
        if (!g_run.backOn) Conclude(s, RV::Outcome::Invalid, "the services switch could not be set");
        break;
    case Step::ControlPort:
        // A publish with no port, made by the switch going off and on: the judge of port must say the page has none.
        if (!SetDefect(CR::rows::k2_red_no_port, true)) { Conclude(s, RV::Outcome::Invalid, "a switch could not be set"); break; }
        g_run.backOn = SetServices(false);
        if (!g_run.backOn) Conclude(s, RV::Outcome::Invalid, "the services switch could not be set");
        break;
    case Step::ControlRenew:
    case Step::Renew:
        if (s == Step::ControlRenew && !SetDefect(CR::rows::k2_red_renew_keeps, true)) {
            Conclude(s, RV::Outcome::Invalid, "a switch could not be set");
            break;
        }
        g_run.oldCode = v.code;
        if (!HC::Renew()) Conclude(s, RV::Outcome::Fail, "New code is not offered with a code held");
        break;
    case Step::Handoff:
        // The NEW code, now that the old one is refused: the client reads the file once it exists and joins by it. Judged by the
        // host's own milestone for that client (OnMilestone).
        if (!coop::dev::join_code_handoff::Deliver(v.code))
            Conclude(s, RV::Outcome::Invalid, "the hand-off file could not be written (the host's join_code_handoff row)");
        break;
    case Step::OffMidGame:
        g_run.flipped = true;
        if (!SetServices(false)) Conclude(s, RV::Outcome::Invalid, "the services switch could not be set");
        break;
    case Step::SessionEnd:
        // The lobby's end edge, as the harness runs it when the host's session ends: blocking, so on a worker.
        std::thread([] { HS::EndHostedLobby(); }).detach();
        break;
    case Step::Done:
        g_run.finished = true;
        Say(RV::Outcome::Pass, "every step passed, each control caught its defect: services-off, services-on, fields, page, port, renew, hand-off, off-mid-game, session-end");
        break;
    case Step::ControlInsecure:
        // The create carries a code pair for the cleartext master: the judge of insecure must name it.
        if (!HS::PeekDeferredAnnounce(g_run.armed)) { Conclude(s, RV::Outcome::Invalid, "no announce is kept to make"); break; }
        g_run.cleartextBefore = coop::net::lobby::CodeFieldsSentToCleartext();
        if (!SetDefect(CR::rows::k2_red_insecure_sends, true) || !SetServices(true)) Conclude(s, RV::Outcome::Invalid, "a switch could not be set");
        g_run.flipped = true;
        break;
    case Step::Insecure:
        g_run.cleartextBefore = coop::net::lobby::CodeFieldsSentToCleartext();
        AnnounceAgain();
        break;
    case Step::InsDone:
        g_run.finished = true;
        Say(RV::Outcome::Pass, "a cleartext master: Insecure from the session's start, the create carried no code or tag, and the control caught the defect");
        break;
    case Step::ServicesOff:
    case Step::InsStart:
        break;
    }
}

// An announce step ended: the start's (the switch was off), or the one the switch coming on asked for.
void OnStepEnded() {
    const HC::View v = HC::Now();
    if (g_run.finished) return;
    const Step s = g_run.step;
    switch (s) {
    case Step::ServicesOff:
        if (v.state != HC::State::ServicesOff) {
            Conclude(s, RV::Outcome::Fail, "services are off and the state is not ServicesOff", HC::StateName(v.state));
        } else if (HS::Announcer().active() || !coop::net::lobby::SentFieldNames("host").empty()) {
            Conclude(s, RV::Outcome::Fail, "services are off and a lobby was announced");
        } else if (coop::net::online_services::LeakCount() != 0) {
            Conclude(s, RV::Outcome::Fail, "services are off and a contact was refused ('online: LEAK')");
        } else {
            Conclude(s, RV::Outcome::Pass, "");
        }
        break;
    case Step::InsStart:
        if (v.state != HC::State::ServicesOff || !coop::net::lobby::SentFieldNames("host").empty())
            Conclude(s, RV::Outcome::Invalid,
                     "the insecure launch must start with Master server and relay off and nothing announced");
        else
            Conclude(s, RV::Outcome::Pass, "");
        break;
    case Step::ControlAnnounce:
        if (g_run.flipped) ControlEnds(s, ServicesOnFault(v, false).rfind("no Code will come", 0) == 0);
        break;
    case Step::ServicesOn: {
        if (!g_run.flipped) break;
        const std::string fault = ServicesOnFault(v, g_run.sawGetting);
        if (fault.empty()) Conclude(s, RV::Outcome::Pass, "");
        else Conclude(s, RV::Outcome::Fail, fault.c_str());
        break;
    }
    case Step::ControlInsecure:
    case Step::Insecure: {
        if (s == Step::ControlInsecure && !g_run.flipped) break;
        const std::string create = coop::net::lobby::SentFieldNames("host");
        if (create.empty()) { Conclude(s, RV::Outcome::Invalid, "the create was never sent, so what it carries cannot be judged"); break; }
        const std::string fault = InsecureFault(create, coop::net::lobby::CodeFieldsSentToCleartext() - g_run.cleartextBefore, v.state);
        if (s == Step::ControlInsecure) ControlEnds(s, fault.find("code") != std::string::npos);
        else if (fault.empty()) Conclude(s, RV::Outcome::Pass, "");
        else Conclude(s, RV::Outcome::Fail, fault.c_str());
        break;
    }
    default:
        break;
    }
}

void OnChanged(const HC::View& v) {
    if (g_run.finished) return;
    switch (g_run.step) {
    case Step::ServicesOn:
        if (g_run.flipped && v.state == HC::State::Getting) g_run.sawGetting = true;
        break;
    case Step::ControlRenew:
    case Step::Renew: {
        if (v.renewBusy) { g_run.sawBusy = true; break; }
        if (!g_run.sawBusy) break;
        g_run.sawBusy = false;
        const Step s = g_run.step;
        const std::string fault = RenewFault(v, g_run.oldCode);
        if (s == Step::ControlRenew) ControlEnds(s, !fault.empty());
        else if (!fault.empty()) Conclude(s, RV::Outcome::Fail, fault.c_str());
        else LookUpBoth(g_run.oldCode, v.code);
        break;
    }
    case Step::OffMidGame:
        if (!g_run.flipped) break;
        // A view made before the switch turned (the code, still renewable) is not the answer to it: the next one is.
        if (v.state == HC::State::Code && !v.untilGameEnds) break;
        if (v.state != HC::State::Code || v.canRenew || v.canRetry)
            Conclude(g_run.step, RV::Outcome::Fail, "services went off and the held code is not kept until the game ends", HC::StateName(v.state));
        else
            Conclude(g_run.step, RV::Outcome::Pass, "");
        break;
    case Step::SessionEnd:
        if (v.state == HC::State::Empty) Conclude(g_run.step, RV::Outcome::Pass, "");
        break;
    default:
        break;
    }
}

// The switch's change was told. A change is told by a post that reads the value then, so off and on set in one go tell nothing: on
// waits here for off to be told.
void OnServicesTold() {
    if (g_run.finished) return;
    if (!coop::net::online_services::On()) {
        if (!g_run.backOn) return;
        g_run.backOn = false;
        // Posted: the config refuses a set made inside a change's own telling.
        ue_wrap::game_thread::Post([] {
            if (!SetServices(true)) Conclude(g_run.step, RV::Outcome::Invalid, "the services switch could not be set");
        });
        return;
    }
    const Step s = g_run.step;
    if (s != Step::Page && s != Step::ControlPort && s != Step::Port) return;
    // Posted, so the state's own listeners have told the page first.
    Later(s, [s] { JudgePage(s); });
}

// The host's own word that a client joined: the hand-off step's event.
void OnMilestone(const char* milestone) {
    if (g_run.finished || g_run.step != Step::Handoff || std::strcmp(milestone, "peer-world-ready") != 0) return;
    // This is the host's half: a client is in, by whatever way it joined. That the join was BY THE CODE is the client's own verdict.
    UE_LOGI("[K2-DRILL] step hand-off: the host's half -- a client joined; the join by the code is judged by the client's own PASS");
    Conclude(g_run.step, RV::Outcome::Pass, "");
}

}  // namespace

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    g_arm = ArmOf(coop::config::ResolveEnum(CR::rows::k2_drill));
    if (g_arm == Arm::Off) return;
    HC::announceStepEnded.Add(&OnStepEnded);
    if (g_arm == Arm::Insecure) {
        g_run.step = Step::InsStart;
    } else {
        // The file stays empty until the hand-off step gives it the new code.
        coop::dev::join_code_handoff::HoldWrites();
        HC::changed.Add(&OnChanged);
        coop::net::online_services::OnChange(&OnServicesTold);
        coop::rig_ready::milestones.Add(&OnMilestone);
    }
    UE_LOGI("host_code_drill: armed (%s)", coop::config::ResolveEnum(CR::rows::k2_drill).c_str());
}

}  // namespace coop::dev::host_code_drill
