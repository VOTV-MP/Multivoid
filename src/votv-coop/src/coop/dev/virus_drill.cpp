// coop/dev/virus_drill.cpp -- see coop/dev/virus_drill.h. This file reads the desk and its screens and runs the measure
// arm; virus_drill_run.cpp runs the run arm.

#include "coop/dev/virus_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)
#include "virus_drill_detail.h"    // what the two files share (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/virus_screens.h"
#include "coop/net/net_clock.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/devices/power_control.h"

#include <cstdint>
#include <string>

namespace coop::dev::virus_drill {
namespace {

namespace CD = ue_wrap::console_desk;
namespace DS = coop::dev::drill_stage;
namespace PC = ue_wrap::power_control;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace VS = coop::virus_screens;
using detail::kBeginS;
using detail::kEndS;
using detail::kScreens;

constexpr uint8_t kCollapsed = 1, kHidden = 2;  // ESlateVisibility
constexpr int kGoneS = 10;                      // measure: past it, INVALID
constexpr int kAnswerS = 180;                   // measure: the host's wait for the guest's whole watch
constexpr char kHostSaid[] = "virusdrill_host";  // what the host last said, for the guest's INVALID

// The desk widget's death screens, by its members' names.
R::InstanceOffset g_screens[kScreens] = {
    R::InstanceOffset{L"ui_deathscreen"},    R::InstanceOffset{L"ui_deathscreen_1"},
    R::InstanceOffset{L"ui_deathscreen_2"},  R::InstanceOffset{L"ui_deathscreen_3"},
    R::InstanceOffset{L"ui_deathscreen_5"},  R::InstanceOffset{L"ui_deathscreen_6"},
    R::InstanceOffset{L"ui_deathscreen_7"},  R::InstanceOffset{L"ui_deathscreen_9"},
    R::InstanceOffset{L"ui_deathscreen_10"}, R::InstanceOffset{L"ui_deathscreen_11"},
    R::InstanceOffset{L"ui_deathscreen_12"}, R::InstanceOffset{L"ui_deathscreen_13"},
    R::InstanceOffset{L"ui_deathscreen_14"}, R::InstanceOffset{L"ui_deathscreen_15"},
};
R::InstanceOffset g_visibility(L"Visibility");
R::InstanceOffset g_alpha(L"virusAlpha");

detail::Watched g_watch;
std::string g_hostSaid;  // HOST, game thread

// The panel's `disabled`, the virus's 60 s lockout (virus_pb), is over on this machine. Game thread.
bool PowerBack() {
    bool disabled = true;
    return PC::EnsureResolved() && PC::ReadDisabled(PC::Panel(), disabled) && !disabled;
}

void Arm() {
    const VS::Seen seen = VS::SeenCounts();
    g_watch = {seen.begins, seen.ends, seen.sounds, seen.early, detail::Read().visible, 0};
    UE_LOGI("virus-screens: watching from %d of %d death screens visible", g_watch.last, kScreens);
}

// HOST: its own reading, and what it last said left where the guest's verdict can name it. Game thread.
void SampleHost() {
    detail::Sample();
    const VS::Seen seen = VS::SeenCounts();
    const std::string said = TU::Text("begins %u, ends %u, %d of %d death screens visible", seen.begins - g_watch.begins0,
                                      seen.ends - g_watch.ends0, g_watch.last, kScreens);
    if (said == g_hostSaid) return;
    g_hostSaid = said;
    PS::Mark(kHostSaid, said);
}

// ---- the measure arm, the guest ----

std::string Missing(const char* what) {
    std::string host;
    if (!PS::Peek(kHostSaid, host)) host = "nothing";
    return std::string("INVALID the ") + what + " never came; the host last said: " + host;
}

// From the start armed before: the begin, then the end, then the screens gone.
std::string Judge() {
    bool began = false, ended = false;
    int highest = 0, last = -1;
    const auto look = [&] {
        detail::Sample();
        const VS::Seen seen = VS::SeenCounts();
        began = seen.begins != g_watch.begins0;
        ended = seen.ends != g_watch.ends0;
        highest = g_watch.highest;
        last = g_watch.last;
    };
    if (!TU::Poll("the begin", kBeginS, [&] { look(); return began; })) return Missing("begin");
    if (!TU::Poll("the end", kEndS, [&] { look(); return ended; })) return Missing("end");
    if (highest < kScreens)
        return TU::Text("FAIL the end was handled with at most %d of %d death screens seen visible", highest, kScreens);
    if (!TU::Poll("the death screens to go", kGoneS, [&] { look(); return last == 0; }))
        return TU::Text("INVALID %d death screens still read visible after the end", last);
    return "ok";
}

std::string RunCommand(int, const std::string& command) {
    if (command == "arm") {
        const std::string why = detail::ArmWatch();
        return why.empty() ? "ok" : "INVALID on the guest " + why;
    }
    if (command == "watch") return Judge();
    return detail::RunStep(command);
}

// ---- the measure arm, the host ----

void Measure() {
    TU::StepIs("measure");
    if (!TU::Asked("arm", detail::kArmS)) return;
    const std::string why = detail::ArmWatch();
    if (!why.empty()) return TU::Invalid("on the host %s", why.c_str());
    const int watch = TU::Send("watch");
    bool ran = false;
    TU::OnGT([&] { ran = detail::FireEvent(); });
    if (!ran) return TU::Invalid("the host's desk did not run its virusEvent");
    UE_LOGI("virus-screens: the host called the desk's virusEvent");
    PS::Mark(kHostSaid, "virusEvent was called");
    std::string text;
    const TU::Answer answer = TU::Await(watch, kAnswerS, text, [] { return false; }, [] { TU::OnGT(SampleHost); });
    if (answer != TU::Answer::Ok) {
        if (!TU::Over()) TU::Invalid("the guest answered GONE");
        return;
    }
    TU::StepPassed();
    TU::PassAll();
}

}  // namespace

namespace detail {

Reading Read() {
    void* const desk = CD::Instance();
    void* const atlas = CD::AtlasWidget();
    if (!desk || !atlas) return {};
    int visible = 0;
    for (R::InstanceOffset& member : g_screens) {
        const int32_t off = member.Of(atlas);
        if (off < 0) return {};
        void* const screen = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(atlas) + off);
        if (!screen || !R::IsLive(screen)) return {};
        const int32_t vis = g_visibility.Of(screen);
        if (vis < 0) return {};
        const uint8_t v = static_cast<const uint8_t*>(screen)[vis];
        if (v != kCollapsed && v != kHidden) ++visible;
    }
    const int32_t alpha = g_alpha.Of(desk);
    if (alpha < 0) return {};
    return {visible, *reinterpret_cast<const float*>(static_cast<const uint8_t*>(desk) + alpha)};
}

const Watched& Watching() { return g_watch; }

void Sample() {
    const VS::Seen seen = VS::SeenCounts();
    const Reading r = Read();
    if (seen.ends == g_watch.ends0 && r.visible > g_watch.highest) g_watch.highest = r.visible;
    if (r.visible == g_watch.last) return;
    g_watch.last = r.visible;
    if (seen.begins == g_watch.begins0)
        UE_LOGI("virus-screens: %d of %d visible, virusAlpha %.2f, no begin handled yet", r.visible, kScreens, r.alpha);
    else
        UE_LOGI("virus-screens: %d of %d visible, virusAlpha %.2f, %llu ms after the begin", r.visible, kScreens,
                r.alpha, static_cast<unsigned long long>(coop::net::NowMs() - seen.beganMs));
}

bool EndHandled() { return VS::SeenCounts().ends != g_watch.ends0; }

// Screens that already stand would pass without the event, so that is no start.
std::string ArmWatch() {
    if (!TU::Poll("the blackout to be over", kBlackoutS, [] { return PowerBack(); }))
        return "the panel never came out of the blackout";
    int visible = -1;
    if (!TU::Poll("the desk's death screens", 30, [&] {
            visible = Read().visible;
            if (visible == 0) Arm();
            return visible >= 0;
        }))
        return "the desk's death screens could not be read";
    return visible == 0 ? std::string() : TU::Text("%d death screens were visible before the begin", visible);
}

bool FireEvent() {
    void* const desk = CD::Instance();
    if (!desk) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(desk), L"virusEvent"));
    return f.valid() && ue_wrap::Call(desk, f);
}

}  // namespace detail

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveEnum(coop::config_registry::rows::virus_drill);
    if (arm == "off") return 0;
    TU::Open("virus-screens", "virusdrill");
    if (harness::autotest::IsClientRole()) {
        if (arm == "run" && detail::Rejoined())
            detail::RunRejoined(&RunCommand);
        else
            TU::RunGuest(&DS::GuestReady, "alone", [] { UE_LOGI("virus-screens: client life 1 done"); }, &RunCommand);
        return 0;
    }
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return 0;
    if (arm == "measure") Measure();
    if (arm == "run") detail::RunHost();
    return 0;
}

}  // namespace coop::dev::virus_drill
