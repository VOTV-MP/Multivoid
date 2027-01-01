// coop/dev/virus_drill_run.cpp -- the run arm of coop/dev/virus_drill.h: the host's five steps and what the guest
// answers to each. A guest judges what the host's cue brought behind a drill marker sent after it. Every wait ends on an
// event; a bound only says INVALID, and a FAIL is the verdict at once.

#include "virus_drill_detail.h"  // what the two files share (src-local)

#include "drill_turns.h"  // the turns, the marker and the verdict (src-local)

#include "coop/config/config.h"
#include "coop/interactables/virus_screens.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "harness/session_runtime.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/engine/engine_save.h"  // ReturnToMainMenu
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::virus_drill::detail {
namespace {

namespace CD = ue_wrap::console_desk;
namespace DM = coop::dev::drill_marker;
namespace PS = harness::autotest::peer_signal;
namespace TU = coop::dev::drill_turns;
namespace VS = coop::virus_screens;
namespace WI = ue_wrap::world_identity;

constexpr int kAnswerS = 120;        // the host's wait for a guest's judgement
constexpr int kLeaveBoundS = 120;    // the guest's way to the menu, and the host's sight of it
constexpr int kJoinS = 600;          // the guest's relaunch and join
constexpr int kThroughS = 10;        // the chain takes under 7 s
constexpr uint64_t kLateMs = 10000;  // the held begin goes this long after the host's
constexpr char kDeskSignal[] = "virusdrill_desk";

coop::net::Session& Session() { return harness::session_runtime::Session(); }

// ---- the host ----

// Both desks ready for an event: the blackout over, no screen visible, the watches started.
bool ArmBoth() {
    const std::string why = ArmWatch();
    if (!why.empty()) {
        TU::Invalid("on the host %s", why.c_str());
        return false;
    }
    return TU::Asked("arm", kArmS);
}

bool Fire() {
    bool ran = false;
    TU::OnGT([&] { ran = FireEvent(); });
    if (ran)
        UE_LOGI("virus-screens: the host called the desk's virusEvent");
    else
        TU::Invalid("the host's desk did not run its virusEvent");
    return ran;
}

// Sends the marker behind all the host has sent, and asks the guest to judge `step` behind it.
bool MarkedAsk(const char* step) {
    const uint32_t token = TU::Mark(DM::Tag::kVirusScreens);
    return token != 0 && TU::Asked(TU::Text("%s %u", step, token), kAnswerS);
}

// The host's own widget has run its stop, its screens read meanwhile.
bool AwaitHostEnd() {
    if (TU::Poll("the host's stop", kEndS, [] { Sample(); return EndHandled(); })) return true;
    TU::Invalid("the host's event never ended");
    return false;
}

bool Show() {
    TU::StepIs("show");
    if (!ArmBoth() || !Fire()) return false;
    if (!TU::Poll("the host's 14th screen", kBeginS, [] { Sample(); return Watching().highest == kScreens; })) {
        TU::Invalid("the host's own screens never reached %d", kScreens);
        return false;
    }
    if (!MarkedAsk("show")) return false;
    TU::StepPassed();
    return true;
}

bool Gone() {
    TU::StepIs("gone");
    if (!AwaitHostEnd() || !MarkedAsk("gone")) return false;
    TU::StepPassed();
    return true;
}

bool Late() {
    TU::StepIs("late");
    if (!ArmBoth()) return false;
    TU::OnGT([] { VS::DevHoldNextBegin(); });
    if (!Fire()) return false;
    bool over = false;
    if (!TU::Poll("the host's event to be past 10 s", kBeginS, [&] {
            Sample();
            over = EndHandled();
            const VS::Seen seen = VS::SeenCounts();
            return over || (seen.begins != Watching().begins0 && coop::net::NowMs() - seen.beganMs > kLateMs);
        })) {
        TU::Invalid("the host's event never began");
        return false;
    }
    if (over) {
        TU::Invalid("the host's event ended before the held begin was sent");
        return false;
    }
    int slot = -1;
    TU::OnGT([&] {
        for (int i = 1; i < coop::net::kMaxPeers && slot < 0; ++i)
            if (Session().IsSlotWorldReady(i)) slot = i;
        if (slot > 0) VS::DevSendBegin(slot);
    });
    if (slot < 0) {
        TU::Invalid("no guest was world-ready for the held begin");
        return false;
    }
    if (!AwaitHostEnd() || !MarkedAsk("late")) return false;
    TU::StepPassed();
    return true;
}

bool Alone() {
    TU::StepIs("alone");
    if (!ArmBoth()) return false;
    const int leave = TU::Send("alone");
    if (!Fire()) return false;
    std::string text;
    // Whether the stop had come is read at the first look that finds nobody connected: the guest's answer comes later, from
    // the menu.
    bool gone = false, endedFirst = false;
    const auto look = [&] {
        Sample();
        if (!gone && !Session().connected()) {
            gone = true;
            endedFirst = EndHandled();
        }
        return gone;
    };
    const TU::Answer answer = TU::Await(leave, kAnswerS, text, [] { return false; }, [&] { TU::OnGT(look); });
    if (answer != TU::Answer::Ok) {
        if (!TU::Over()) TU::Invalid("the guest answered GONE");
        return false;
    }
    if (!TU::Poll("the host to have nobody connected", kLeaveBoundS, look)) {
        TU::Invalid("the guest's leaving never reached the host");
        return false;
    }
    if (endedFirst) {
        TU::Invalid("the host's stop came before the guest was gone");
        return false;
    }
    if (!AwaitHostEnd()) return false;
    int visible = -1;
    TU::OnGT([&] { visible = Read().visible; });
    if (visible < 0) {
        TU::Invalid("the host's death screens could not be read after its stop");
        return false;
    }
    if (Watching().highest < kScreens || visible != 0) {
        TU::Fail("with nobody connected the host saw at most %d of %d death screens, and %d after its stop",
                 Watching().highest, kScreens, visible);
        return false;
    }
    TU::StepPassed();
    return true;
}

// The guest comes back and gets the begin of an event that started while it was loading.
bool Join() {
    TU::StepIs("join");
    const std::string why = ArmWatch();  // the host's blackout of the event before over
    if (!why.empty()) {
        TU::Invalid("on the host %s", why.c_str());
        return false;
    }
    // The rig starts the guest's second life on this line: a guest that loads during the blackout is ready before the
    // host can begin.
    UE_LOGI("virus-screens: HOST ALONE JUDGED");
    std::string pid;
    if (!TU::Poll("the returned guest's desk", kJoinS, [&] { return PS::Peek(kDeskSignal, pid); })) {
        TU::Invalid("the guest never came back to a standing desk");
        return false;
    }
    UE_LOGI("virus-screens: the returned guest's desk stands (%hs)", pid.c_str());
    int slot = -1;
    bool ready = false, ran = false;
    TU::OnGT([&] {
        for (int i = 1; i < coop::net::kMaxPeers && slot < 0; ++i)
            if (Session().IsSlotConnected(i)) slot = i;
        if (slot < 0) return;
        ready = Session().IsSlotWorldReady(slot);
        if (!ready) ran = FireEvent();
    });
    if (slot < 0 || ready || !ran) {
        TU::Invalid(slot < 0 ? "the returned guest has no slot"
                             : ready ? "the returned guest was world-ready before the begin"
                                     : "the host's desk did not run its virusEvent");
        return false;
    }
    UE_LOGI("virus-screens: the host called the desk's virusEvent, slot %d still loading", slot);
    bool over = false;
    if (!TU::Poll("the returned guest's world-ready", kEndS, [&] {
            Sample();
            over = EndHandled();
            return over || Session().IsSlotWorldReady(slot);
        })) {
        TU::Invalid("the returned guest was never world-ready");
        return false;
    }
    if (over) {
        TU::Invalid("the returned guest's world came after the host's stop");
        return false;
    }
    if (!MarkedAsk("join") || !AwaitHostEnd() || !MarkedAsk("joined")) return false;
    TU::StepPassed();
    return true;
}

// ---- the guest ----

// How many screens stand behind a marker sent while the host's stand: -1 when unreadable, -2 when the end was already
// handled here with none left, which leaves nothing to judge.
int VisibleWhileTheyStand() {
    int visible = -1;
    TU::OnGT([&] {
        Sample();
        visible = Read().visible;
        if (visible == 0 && EndHandled()) visible = -2;
    });
    return visible;
}

// Behind the marker sent after the host's 14th screen.
std::string JudgeShow() {
    const int visible = VisibleWhileTheyStand();
    if (visible == -2) return "INVALID the end came before the screens could be judged";
    if (visible < 0) return "INVALID the desk's death screens could not be read";
    if (visible == 0) return "FAIL no death screen is visible behind the marker sent after the host's 14th";
    if (!TU::Poll("all the death screens", kBeginS, [] { Sample(); return Watching().highest == kScreens; }))
        return TU::Text("INVALID the death screens reached %d of %d", Watching().highest, kScreens);
    return "ok";
}

// Behind the marker sent after the host's stop, for an event whose screens were all up.
std::string JudgeGone() {
    Reading r;
    uint32_t sounds = 0;
    TU::OnGT([&] {
        Sample();
        r = Read();
        sounds = VS::SeenCounts().sounds - Watching().sounds0;
    });
    if (r.visible < 0) return "INVALID the desk's death screens could not be read";
    if (r.visible != 0 || r.alpha != 0.f || sounds != 1)
        return TU::Text("FAIL behind the host's stop %d of %d death screens are visible, virusAlpha %.2f, %u powerDown",
                        r.visible, kScreens, r.alpha, sounds);
    return "ok";
}

// Behind the marker sent after the returned guest's world-ready, while the host's screens stand.
std::string JudgeJoin() {
    const int visible = VisibleWhileTheyStand();
    if (visible == -2) return "INVALID the end came before the screens could be judged";
    if (visible < 0) return "INVALID the desk's death screens could not be read";
    return visible > 0 ? "ok" : "FAIL the joiner shows no death screen behind the marker sent after its world-ready";
}

// Behind the marker sent after the host's stop, for a begin that came late: the end is owed or done, and once the
// widget's chain is through and the end done, no screen is left, in that look and two more. `mustWait`: the end has to have
// come with screens still to be shown, or the step has measured nothing; a joiner's may come after them.
std::string JudgeLate(bool mustWait) {
    bool handled = false, early = false;
    TU::OnGT([&] {
        Sample();
        const VS::Seen seen = VS::SeenCounts();
        handled = EndHandled() && (seen.owed || seen.sounds != Watching().sounds0);
        early = seen.early != Watching().early0;
    });
    if (!handled) return "FAIL behind the host's stop the end is neither owed nor done";
    if (mustWait && !early) return "INVALID the widget's chain was through before the host's stop";
    std::string wrong;
    int looks = 0;
    if (!TU::Poll("the widget's chain to be through and the end done", kThroughS, [&] {
            Sample();
            if (CD::VirusScreensLeft() != 0 || VS::SeenCounts().owed) return false;
            const Reading r = Read();
            if (r.visible < 0) return false;
            if (r.visible != 0 || r.alpha != 0.f)
                wrong = TU::Text("%d of %d death screens visible, virusAlpha %.2f, with the widget's chain through",
                                 r.visible, kScreens, r.alpha);
            return !wrong.empty() || ++looks == 3;
        }))
        return "INVALID the widget's chain never went through";
    return wrong.empty() ? "ok" : "FAIL " + wrong;
}

// Leaves for the menu by the game's own way once the host's begin shows here.
std::string LeaveShown() {
    if (!TU::Poll("a death screen of the host's begin", kBeginS, [] { Sample(); return Watching().last > 0; }))
        return "INVALID the begin never came";
    bool asked = false;
    TU::OnGT([&] { asked = ue_wrap::engine::ReturnToMainMenu(); });
    if (!asked) return "INVALID the return to the main menu could not be asked";
    if (!TU::Poll("the menu, with no session and no join", kLeaveBoundS, [] {
            return !Session().running() && WI::CurrentWorldKind() == WI::WorldKind::Other &&
                   !coop::join_progress::Active();
        }))
        return "INVALID this player never reached the menu";
    return "ok";
}

}  // namespace

void RunHost() {
    if (Show() && Gone() && Late() && Alone() && Join()) TU::PassAll();
}

std::string RunStep(const std::string& command) {
    if (command == "alone") return LeaveShown();
    const size_t space = command.find(' ');
    if (space == std::string::npos) return "INVALID an unknown command: " + command;
    const std::string step = command.substr(0, space);
    const auto token = static_cast<uint32_t>(std::strtoul(command.c_str() + space + 1, nullptr, 10));
    if (!TU::AwaitMark(DM::Tag::kVirusScreens, token)) return "INVALID the host's marker never came";
    if (step == "show") return JudgeShow();
    if (step == "gone") return JudgeGone();
    if (step == "join") return JudgeJoin();
    if (step == "late") return JudgeLate(true);
    if (step == "joined") return JudgeLate(false);
    return "INVALID an unknown command: " + command;
}

bool Rejoined() {
    static const bool rejoined = coop::config::ReadEnv("VOTVCOOP_VIRUS_DRILL_REJOIN") == "1";
    return rejoined;
}

// Taking the commands from world-ready rather than from the join's end reads the screens while they come up.
void RunRejoined(std::string (*run)(int n, const std::string& command)) {
    if (!PS::Begin(TU::Tag())) return;
    if (!PS::WaitFor("this guest's desk", kJoinS, [] {
            bool stands = false;
            TU::OnGT([&] {
                stands = Session().connected() && CD::EnsureResolved() && CD::Instance() && CD::AtlasWidget();
            });
            return stands;
        }))
        return;
    PS::Mark(kDeskSignal, TU::Text("pid %lu", ::GetCurrentProcessId()));
    TU::RunGuest([] { return coop::net_pump::HasAnnouncedWorldReady(); }, "", [] {}, run);
}

}  // namespace coop::dev::virus_drill::detail
