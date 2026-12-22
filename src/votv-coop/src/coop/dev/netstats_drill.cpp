// coop/dev/netstats_drill.cpp -- see coop/dev/netstats_drill.h.

#include "coop/dev/netstats_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/game_window.h"
#include "coop/net/net_stats.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/run_end_travel.h"
#include "coop/session/rig_verdict.h"
#include "harness/screenshot.h"
#include "mod_settings_drill_detail.h"   // pause::SendEscape
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ui/chat/chat_lines.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_dialog.h"
#include "ui/native_surface.h"
#include "ui/net_stats_panel.h"
#include "ui/pause_menu_state.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::netstats_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace NT = coop::net::net_stats;
namespace NP = ui::net_stats_panel;
namespace SF = ui::native_surface;
namespace PM = ui::pause_menu_state;
namespace CR = ::coop::config_registry;
namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace PS = coop::dev::mod_settings_drill::detail::pause;

constexpr const char* kTag = "netstats";
constexpr const char* kHostDone = "netstats-drill host steps done";
// A state the panel owes is counted in the session's publishes since the step began: the panel looks once per publish.
constexpr uint32_t kLooks = 2;
constexpr uint32_t kFirstLooks = 5;   // the first showing: the ping is measured a moment after the link is up
// Time bounds, each INVALID: publishes that stopped, the other player (its join, its world, its leave), its done line.
constexpr uint64_t kStepBoundMs = 30000;
constexpr uint64_t kPeerBoundMs = 300000;
constexpr uint64_t kDoneBoundMs = 120000;
constexpr float kEdgeSlackPx = 1.f;   // a rect's edge may sit this far past the line it is judged against

struct Rc {
    float l = 0.f, t = 0.f, r = 0.f, b = 0.f;
};

enum class Step {
    Start, WaitOff, Alone, Appear, Change, WaitPeerWorld, Picture, WaitMenu, WaitHidden, WaitClosed, WaitBack,
    WaitSwitchedOff, WaitOnAgain, WaitHostDone, WaitLeaveMenu, WaitLeave, WaitGone, Done
};
enum Role { kNone, kHost, kClient };

std::atomic<int> g_role{kNone};
Step             g_step = Step::Start;
uint64_t         g_stepMs = 0;
uint32_t         g_stepSeq = 0;
int              g_held = 0;          // HeldBesideChat with the lines off
uint32_t         g_linkSeq = 0;       // the publish the other player was first counted in; 0 = not yet
std::wstring     g_shownText;         // the three lines as first seen
bool             g_wasOn = false;     // ui.netstats as the drill found it

bool Armed() {
    static const bool s = coop::config::ResolveEnum(CR::rows::netstats_drill) != "off";
    return s;
}

// The held surfaces less the chat's lines, which come and go with the chat's store and are not the network stats'.
int HeldBesideChat() { return SF::HeldCount() - (ui::chat_lines::Held() ? 1 : 0); }

uint32_t Seq() {
    NT::Snapshot s;
    NT::Get(s);
    return s.publishSeq;
}

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_stepSeq = Seq();
}

bool Past(uint64_t boundMs) { return ::GetTickCount64() - g_stepMs > boundMs; }

const char* RoleName() { return g_role.load(std::memory_order_acquire) == kHost ? "host" : "client"; }

void Turn(const char* value) { coop::config::SetValue(CR::rows::ui_netstats, value); }

// The switch goes back to what it was at the start. The judge cannot do it for the other peer: a client the rig kills on
// the host's verdict keeps the value the drill set last.
void GiveSwitchBack() {
    if (g_wasOn) Turn("1");
    else coop::config::ResetValue(CR::rows::ui_netstats);
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    GiveSwitchBack();
    char what[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s: %s", RoleName(), what);
    Go(Step::Done);
}

// The game window's client area in the space WidgetScreenRect reports in: desktop pixels.
bool WindowRect(Rc& out) {
    const HWND win = coop::dev::game_window::GameWindow();
    POINT origin{0, 0};
    RECT client{};
    if (!win || !::ClientToScreen(win, &origin) || !::GetClientRect(win, &client)) return false;
    out = Rc{static_cast<float>(origin.x), static_cast<float>(origin.y), static_cast<float>(origin.x + client.right),
             static_cast<float>(origin.y + client.bottom)};
    return true;
}

bool Inside(const Rc& a, const Rc& box) {
    return a.l >= box.l - kEdgeSlackPx && a.t >= box.t - kEdgeSlackPx && a.r <= box.r + kEdgeSlackPx &&
           a.b <= box.b + kEdgeSlackPx;
}

bool Overlap(const Rc& a, const Rc& b) {
    const float w = (a.r < b.r ? a.r : b.r) - (a.l > b.l ? a.l : b.l);
    const float h = (a.b < b.b ? a.b : b.b) - (a.t > b.t ? a.t : b.t);
    return w > kEdgeSlackPx && h > kEdgeSlackPx;
}

// Null when the three lines stand: the surface on the viewport, every text block saying something (the first the ping the
// panel wrote) and drawn in the window's lower right quarter, none over another. Else what is missing. A block shown a
// frame or two ago has no rect yet. `all` is the three texts together, `rects` the three from the window's own corner.
const char* Missing(std::wstring& all, Rc (&rects)[3]) {
    const NP::View v = NP::Look();
    if (!v.shown) return "not shown";
    if (v.pingMs < 0) return "no ping written";
    Rc window;
    if (!WindowRect(window)) return "the window's rect could not be read";
    const Rc quarter{(window.l + window.r) * 0.5f, (window.t + window.b) * 0.5f, window.r, window.b};
    all.clear();
    for (int i = 0; i < 3; ++i) {
        std::wstring text;
        if (!v.line[i] || !ui::mod_settings::calls::GetText(v.line[i], L"TextBlock", L"GetText", text) || text.empty())
            return "a line with empty text";
        if (i == 0 && text.find(std::to_wstring(v.pingMs)) == std::wstring::npos) return "the first line holds no ping";
        ue_wrap::FVector2D corner{}, size{};
        if (!U::WidgetScreenRect(v.line[i], corner, size) || size.X <= 0.f || size.Y <= 0.f) return "a line with no rect";
        const Rc at{corner.X, corner.Y, corner.X + size.X, corner.Y + size.Y};
        if (!Inside(at, window)) return "a line outside the window";
        if (!Inside(at, quarter)) return "a line outside the window's lower right quarter";
        rects[i] = Rc{at.l - window.l, at.t - window.t, at.r - window.l, at.b - window.t};
        if (i) all += L" | ";
        all += text;
    }
    if (Overlap(rects[0], rects[1]) || Overlap(rects[1], rects[2]) || Overlap(rects[0], rects[2])) return "two lines overlapping";
    return nullptr;
}

bool Gone() { return !NP::Look().shown && HeldBesideChat() == g_held; }

// A step that waits for the panel: FAIL once the looks are spent, INVALID when the publishes stopped coming.
void Owed(const char* what, const char* missing = nullptr) {
    if (Seq() >= g_stepSeq + kLooks) {
        Finish(RV::Outcome::Fail, "%s%s%s (shown %d, held %d, held before %d)", what, missing ? ": " : "", missing ? missing : "",
               NP::Look().shown ? 1 : 0, HeldBesideChat(), g_held);
    } else if (Past(kStepBoundMs)) {
        Finish(RV::Outcome::Invalid, "%s, and no two publishes came within the bound", what);
    }
}

// True when only the held count stands between the lines and gone, and a dialog of ours, held by the same owner, is up.
bool DialogInTheCount() { return !NP::Look().shown && ui::native_dialog::IsOpen(); }

// A step that waits for the lines to be gone.
void OwedGone(const char* what) {
    if (Seq() >= g_stepSeq + kLooks && DialogInTheCount()) {
        Finish(RV::Outcome::Invalid, "%s: a dialog of ours is up, so the held count says nothing", what);
        return;
    }
    Owed(what);
}

// The pause menu's own function by name (its Resume, its Main menu button's handler). False when the menu or the function
// is not there, or the call was refused.
bool CallPauseMenu(const wchar_t* fnName) {
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    void* const fn = menu ? R::FindFunction(R::ClassOf(menu), fnName) : nullptr;
    if (!fn) return false;
    const int32_t size = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
    return R::CallFunction(menu, fn, frame.empty() ? nullptr : frame.data());
}

void Shoot() {
    const bool host = g_role.load(std::memory_order_acquire) == kHost;
    const bool shot = harness::screenshot::CaptureNamed(host ? L"netstats-host.png" : L"netstats-client.png");
    UE_LOGW("rig: SHOT-READY netstats-%s -> coop-screenshots/netstats-%s.png saved=%d", RoleName(), RoleName(), shot ? 1 : 0);
}

}  // namespace

void OnMilestone(const char* milestone) {
    if (!milestone) return;
    if (std::strcmp(milestone, "hosting") == 0) g_role.store(kHost, std::memory_order_release);
    else if (std::strcmp(milestone, "joined") == 0) g_role.store(kClient, std::memory_order_release);
}

void Tick(const coop::net::Session* session) {
    if (!Armed() || g_step == Step::Done) return;
    const int role = g_role.load(std::memory_order_acquire);
    if (role == kNone || !session || !coop::players::Registry::Get().Local()) return;
    const bool host = role == kHost;
    std::wstring text;
    Rc rects[3];
    switch (g_step) {
    case Step::Start:
        g_wasOn = coop::config::ResolveFlag(CR::rows::ui_netstats);
        if (ui::native_dialog::IsOpen()) {
            Finish(RV::Outcome::Invalid, "a dialog of ours is up at the start, and the held count would hold it");
            return;
        }
        // The client records what the chat shows from here on, so the host's done line is not missed.
        if (!host) coop::dev::drill_chat::SeenHas(kHostDone);
        Turn("0");
        Go(Step::WaitOff);
        return;
    case Step::WaitOff:
        if (!NP::Look().enabled && !NP::Look().shown) {
            g_held = HeldBesideChat();
            Turn("1");
            Go(host ? Step::Alone : Step::Appear);
        } else {
            Owed("the lines did not go with the switch off at the start");
        }
        return;
    case Step::Alone:
        if (!NP::Look().enabled) {   // the panel has not looked at the switch yet
            if (Past(kStepBoundMs)) Finish(RV::Outcome::Invalid, "the panel did not see the switch turned on within the bound");
            return;
        }
        if (session->connectedPeerCount() > 0) {
            Finish(RV::Outcome::Invalid, "a client was already there at the host's alone step");
        } else if (!Gone()) {
            Finish(DialogInTheCount() ? RV::Outcome::Invalid : RV::Outcome::Fail,
                   "not gone with no other player (shown %d, held %d, held before %d, a dialog of ours up %d)",
                   NP::Look().shown ? 1 : 0, HeldBesideChat(), g_held, ui::native_dialog::IsOpen() ? 1 : 0);
        } else {
            UE_LOGI("[NETSTATS-DRILL] host: alone with the switch on, nothing shows");
            Go(Step::Appear);
        }
        return;
    case Step::Appear: {
        NT::Snapshot s;
        NT::Get(s);
        if (!g_linkSeq && s.connected && s.peers > 0) g_linkSeq = s.publishSeq;
        const char* const missing = Missing(text, rects);
        if (!missing) {
            g_shownText = text;
            UE_LOGI("[NETSTATS-DRILL] %s: the lines stand: %ls", RoleName(), text.c_str());
            for (int i = 0; i < 3; ++i)
                UE_LOGI("[NETSTATS-DRILL] %s: line %d in the window: %.0f,%.0f to %.0f,%.0f", RoleName(), i + 1,
                        static_cast<double>(rects[i].l), static_cast<double>(rects[i].t), static_cast<double>(rects[i].r),
                        static_cast<double>(rects[i].b));
            Go(Step::Change);
        } else if (g_linkSeq && s.publishSeq >= g_linkSeq + kFirstLooks) {
            Finish(RV::Outcome::Fail, "no standing lines %u publishes after the other player was counted: %s", kFirstLooks, missing);
        } else if (Past(kPeerBoundMs)) {
            Finish(RV::Outcome::Invalid, "the lines never came within the bound (%s), the other player counted %d", missing,
                   g_linkSeq ? 1 : 0);
        }
        return;
    }
    case Step::Change: {
        const char* const missing = Missing(text, rects);
        if (!missing && Seq() > g_stepSeq && text != g_shownText) {
            UE_LOGI("[NETSTATS-DRILL] %s: the lines changed: %ls", RoleName(), text.c_str());
            Go(host ? Step::WaitPeerWorld : Step::Picture);
        } else {
            Owed("the lines did not change over two later publishes", missing);
        }
        return;
    }
    case Step::WaitPeerWorld:   // the host opens no menu while the client is still loading
        if (session->IsSlotWorldReady(1)) Go(Step::Picture);
        else if (Past(kPeerBoundMs)) Finish(RV::Outcome::Invalid, "the client's world was not ready within the bound");
        return;
    case Step::Picture:
        Shoot();
        if (!PS::SendEscape()) {
            Finish(RV::Outcome::Invalid, "the local player has no Escape event");
            return;
        }
        Go(Step::WaitMenu);
        return;
    case Step::WaitMenu:
        if (PM::IsPauseMenuOpen()) Go(Step::WaitHidden);
        else if (Past(kStepBoundMs)) Finish(RV::Outcome::Invalid, "the pause menu did not open within the bound");
        return;
    case Step::WaitHidden:
        if (Gone()) {
            UE_LOGI("[NETSTATS-DRILL] %s: pause menu open, the lines are gone", RoleName());
            if (!CallPauseMenu(L"resume")) {
                Finish(RV::Outcome::Invalid, "the pause menu's resume could not be called");
                return;
            }
            Go(Step::WaitClosed);
        } else {
            OwedGone("the lines stayed under the pause menu");
        }
        return;
    case Step::WaitClosed:
        if (!PM::IsPauseMenuOpen()) Go(Step::WaitBack);
        else if (Past(kStepBoundMs)) Finish(RV::Outcome::Invalid, "the pause menu did not close within the bound");
        return;
    case Step::WaitBack:
        if (const char* const missing = Missing(text, rects)) {
            Owed("the lines did not come back after the pause menu", missing);
            return;
        }
        UE_LOGI("[NETSTATS-DRILL] %s: pause menu closed, the lines are back", RoleName());
        if (host) {
            coop::dev::drill_chat::Say(kHostDone);
            Go(Step::WaitLeave);
        } else {
            Turn("0");
            Go(Step::WaitSwitchedOff);
        }
        return;
    case Step::WaitSwitchedOff:
        if (!NP::Look().enabled && Gone()) {
            UE_LOGI("[NETSTATS-DRILL] client: switch off, the lines are gone");
            Turn("1");
            Go(Step::WaitOnAgain);
        } else {
            OwedGone("the lines did not go with the switch off");
        }
        return;
    case Step::WaitOnAgain:
        if (const char* const missing = Missing(text, rects)) {
            Owed("the lines did not come back with the switch on again", missing);
        } else {
            UE_LOGI("[NETSTATS-DRILL] client: switch on again, the lines are back");
            Go(Step::WaitHostDone);
        }
        return;
    case Step::WaitHostDone:
        if (!coop::dev::drill_chat::SeenHas(kHostDone)) {
            if (Past(kDoneBoundMs)) Finish(RV::Outcome::Invalid, "the host's done line did not come within the bound");
            return;
        }
        if (!PS::SendEscape()) {
            Finish(RV::Outcome::Invalid, "the local player has no Escape event");
            return;
        }
        Go(Step::WaitLeaveMenu);
        return;
    case Step::WaitLeaveMenu: {
        // The game's own reference to the menu is null for a tick or two after a level change, then asked again.
        if (!PM::IsPauseMenuOpen() || !ue_wrap::ui_menu::PauseMenu()) {
            if (Past(kStepBoundMs)) Finish(RV::Outcome::Invalid, "the pause menu did not open for the leave within the bound");
            return;
        }
        // The Main menu handler counts its travel before it returns, so an unchanged count is the game's refusal.
        const unsigned long long before = coop::player::run_end_travel::MenuTravelsSeen();
        if (!CallPauseMenu(P::name::PauseMenuQuitClickFn)) {
            Finish(RV::Outcome::Invalid, "the pause menu's Main menu handler could not be called");
        } else if (coop::player::run_end_travel::MenuTravelsSeen() == before) {
            Finish(RV::Outcome::Invalid, "the Main menu press did not reach the menu travel (an event is active, or out of bounds)");
        } else {
            UE_LOGI("[NETSTATS-DRILL] client: steps done, all held");
            GiveSwitchBack();
            Go(Step::Done);
        }
        return;
    }
    case Step::WaitLeave: {
        NT::Snapshot s;
        NT::Get(s);
        if (!s.connected || s.peers <= 0) Go(Step::WaitGone);
        else if (Past(kPeerBoundMs)) Finish(RV::Outcome::Invalid, "the client did not leave within the bound");
        return;
    }
    case Step::WaitGone:
        if (Gone()) {
            Finish(RV::Outcome::Pass, "nothing alone, the lines came with the client, changed, went under the pause menu and came "
                                      "back, and went when the client left");
        } else {
            OwedGone("the lines stayed after the client left");
        }
        return;
    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::netstats_drill
