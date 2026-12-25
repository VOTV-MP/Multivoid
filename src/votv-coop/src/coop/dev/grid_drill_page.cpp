// coop/dev/grid_drill_page.cpp -- see grid_drill_page.h.

#include "grid_drill_page.h"

#include "grid_drill_checks.h"  // co-located private header (src tree, not include/)

#include "coop/dev/director/director.h"
#include "coop/world/power_panel.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile_names.h"  // the KPP gate
#include "ue_wrap/core/types.h"              // FVector
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/devices/laptop_widget.h"
#include "ue_wrap/devices/power_control.h"
#include "ue_wrap/engine/engine.h"  // TryGetActorLocation

#include <chrono>
#include <memory>

namespace coop::dev::grid_drill {
namespace {

namespace DR = coop::director;
namespace PC = ue_wrap::power_control;
namespace PN = ue_wrap::profile::name;
namespace R  = ue_wrap::reflection;

constexpr uint8_t kDownBit = 0x02;  // the download breaker, the one the page's breakerComp_down works
constexpr const wchar_t* kToggleClick =
    L"BndEvt__ui_breakerComp_button_toggle_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature";
constexpr uint8_t kEnterAction = 4;  // the computer's enter, as a player's E on its screen dispatches it
constexpr float kAwayReachCm = 150.f;
constexpr int   kAwayDeadlineS = 110;
// Out of the host's reach of the computer, its pads for the target's size and the puppet's lag included (some 12 m).
constexpr float kAwayUU = 2000.f;
// A walker this far from the computer has left it: its click is with the host, and the way out may be placed. The page
// waits some 10 s at the least, too short for the stairs and the doors on foot.
constexpr float kLeftUU = 500.f;
constexpr uint64_t kOpenBoundMs = 15000;
// The page's delay is at most 25 s; this says only that no press ever followed the click.
constexpr uint64_t kPressBoundMs = 60000;

enum class Leg : uint8_t { Find, Open, Click, Press, Answer, Done };

Leg      g_leg = Leg::Find;
bool     g_far = false;  // the click is made from out of reach
uint64_t g_legMs = 0;
uint64_t g_sent0 = 0;
uint8_t  g_maskBefore = 0;
std::shared_ptr<DR::BackgroundWalk> g_away;
bool     g_placing = false;  // the walk away has left the computer: its next walk takes the director's stage
R::InstanceOffset g_downWidget{L"breakerComp_down"};  // ui_laptop_C
R::InstanceOffset g_gamemode{L"gamemode"};            // ui_breakerComp_C, set as the widget is built

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

void Go(Leg l) {
    g_leg = l;
    g_legMs = NowMs();
}

void StopWalk() {
    if (g_away && g_away->state.load() == 0) DR::CancelBackgroundWalk(*g_away);
    g_away.reset();
    g_placing = false;
}

void WalkAway(bool fromHere) {
    g_away = DR::StartBackgroundWalk({PN::kKPPSpawnX, PN::kKPPSpawnY, PN::kKPPSpawnZ}, kAwayReachCm, kAwayDeadlineS,
                                     false, nullptr, false, fromHere);
}

void End() {
    StopWalk();
    g_leg = Leg::Done;
}

void Abandon(const char* why) {
    UE_LOGW("[GRID-DRILL] ABANDONED on the client: %s", why);
    End();
}

void Fail(const char* why) {
    UE_LOGW("[GRID-DRILL] FAIL on the client: %s", why);
    End();
}

void* LiveObjectAt(void* owner, R::InstanceOffset& member) {
    const int32_t off = owner ? member.Of(owner) : -1;
    if (off < 0) return nullptr;
    void* v = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(owner) + off);
    return (v && R::IsLive(v)) ? v : nullptr;
}

// The page's download breaker widget, and whether the page was built (its gamemode is set then).
void* DownBreaker(bool& built) {
    void* page = ue_wrap::laptop_widget::Widget();
    void* breaker = LiveObjectAt(page, g_downWidget);
    built = LiveObjectAt(breaker, g_gamemode) != nullptr;
    return breaker;
}

// The computer's enter and, once the page is built, its exit, so that the client walks away.
void CloseScreen(void* player) {
    if (ue_wrap::device_screen::ReadActiveInterface(player)) ue_wrap::device_screen::ForceExitInterface(player);
}

bool ReadDistToComputer(void* player, float& uu) {
    void* laptop = ue_wrap::laptop::Instance();
    ue_wrap::FVector me{}, at{};
    if (!laptop || !ue_wrap::engine::TryGetActorLocation(player, me) ||
        !ue_wrap::engine::TryGetActorLocation(laptop, at))
        return false;
    uu = Dist(me, at);
    return true;
}

// The walk away starts on foot; once the player has left the computer it goes on as a staged walk, which the director
// places at the KPP anchor. One walk ends before the next begins, since both hold the same keys.
void LeaveComputer(void* player) {
    if (!g_away) return;
    float dist = 0.f;
    if (!g_placing) {
        if (!ReadDistToComputer(player, dist) || dist <= kLeftUU) return;
        g_placing = true;
        if (g_away->state.load() == 0) DR::CancelBackgroundWalk(*g_away);
    } else if (g_away->goal.walkFromHere && g_away->state.load() != 0) {
        WalkAway(/*fromHere=*/false);
    }
}

}  // namespace

PageState PageTick(void* player) {
    const uint64_t now = NowMs();
    switch (g_leg) {
    case Leg::Find: {
        bool built = false;
        if (DownBreaker(built) && built) { Go(Leg::Click); break; }
        void* laptop = ue_wrap::laptop::Instance();
        if (!laptop || !ue_wrap::appliance::CallAction(laptop, player, kEnterAction)) {
            Abandon("the breaker page is not built and the computer's enter did not dispatch");
            break;
        }
        UE_LOGI("[GRID-DRILL] client: the breaker page is not built, opening the computer");
        Go(Leg::Open);
        break;
    }
    case Leg::Open: {
        bool built = false;
        if (DownBreaker(built) && built) {
            CloseScreen(player);
            Go(Leg::Click);
            break;
        }
        if (now - g_legMs > kOpenBoundMs) {
            CloseScreen(player);
            Abandon("the breaker page's download widget has no gamemode, the computer opened or not");
        }
        break;
    }
    case Leg::Click: {
        bool built = false;
        void* breaker = DownBreaker(built);
        if (!breaker || !built || !PC::ReadPress(PC::Panel(), g_maskBefore)) {
            Abandon("the breaker widget or the panel is unread");
            break;
        }
        g_sent0 = coop::power_panel::ClientPressesSent();
        if (!ue_wrap::component_calls::CallParamlessNamed(breaker, kToggleClick)) {
            Abandon("the click on the breaker's button did not run");
            break;
        }
        UE_LOGI("[GRID-DRILL] client: clicked the download breaker on the page %s", g_far ? "from out of reach"
                                                                                           : "at the computer");
        if (!g_far) WalkAway(/*fromHere=*/true);
        Go(Leg::Press);
        break;
    }
    case Leg::Press: {
        // The press follows the page's delay; the near click's walk goes on until it does.
        if (coop::power_panel::ClientPressesSent() == g_sent0) {
            LeaveComputer(player);
            if (now - g_legMs > kPressBoundMs) Abandon("no press followed the click on the page");
            break;
        }
        if (!g_far) {
            float dist = 0.f;
            if (!ReadDistToComputer(player, dist)) {
                Abandon("this client's distance to the computer is unread");
                break;
            }
            StopWalk();
            UE_LOGI("[GRID-DRILL] client: the page pressed the breaker %.0f uu from the computer", dist);
            if (dist <= kAwayUU) {
                Abandon("the player had not walked out of reach");
                break;
            }
        }
        Go(Leg::Answer);
        break;
    }
    case Leg::Answer: {
        if (coop::power_panel::PendingPresses() != 0) {
            if (now - g_legMs > kAckBoundMs) Abandon("the host never answered the press");
            break;
        }
        // The answer acknowledges a refused press too, and reverts it.
        uint8_t mask = 0;
        if (!PC::ReadPress(PC::Panel(), mask)) { Abandon("the panel is unread"); break; }
        const bool flipped = ((mask ^ g_maskBefore) & kDownBit) != 0;
        if (!g_far) {
            if (!flipped) { Fail("the host refused a click made at the computer"); break; }
            if (!Say("client", "the click made at the computer taken")) { End(); break; }
            g_far = true;
            Go(Leg::Click);
            break;
        }
        if (flipped) { Fail("the host took a click made out of reach"); break; }
        if (Say("client", "a click made out of reach refused")) SayDone();
        End();
        break;
    }
    case Leg::Done:
        break;
    }
    return g_leg == Leg::Done ? PageState::Ended : PageState::Running;
}

void PageReset() {
    StopWalk();
    g_leg = Leg::Find;
    g_far = false;
    g_legMs = g_sent0 = 0;
    g_maskBefore = 0;
}

}  // namespace coop::dev::grid_drill
