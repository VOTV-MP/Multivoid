// coop/dev/settings_opener_drill.cpp -- see coop/dev/settings_opener_drill.h.

#include "coop/dev/settings_opener_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/net/master_slots.h"
#include "coop/session/rig_verdict.h"
#include "ui/browser_input_screens.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/mod_settings/settings_opener.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/server_browser_actions.h"
#include "ui/server_browser_panels.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/os_cursor.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace coop::dev::settings_opener_drill {
namespace {

namespace RV    = coop::rig_verdict;
namespace PC    = coop::dev::posted_click;
namespace MS    = ui::mod_settings;
namespace slots = coop::net::master_slots;
namespace NS    = ui::native_screen;
namespace U     = ue_wrap::umg;
namespace R     = ue_wrap::reflection;
namespace BIS   = ui::browser_input_screens;
namespace GW    = coop::dev::game_window;

constexpr const char* kTag = "settings-opener";
// Every step is bounded from its own start: a wait that never ends says INVALID and names what it waited for. No time decides a
// PASS or a FAIL.
constexpr uint64_t kBoundMs = 90000;

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::settings_opener_drill);
    return s;
}

bool RedNoScroll() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::settings_opener_red) == "no_scroll";
    return s;
}

bool RedNoMove() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::settings_opener_red) == "no_move";
    return s;
}

enum class Leg { Browser, Code };
enum class Step { WaitReady, WaitOff, WaitCode, Aim, Down, Up, Released, WaitSettled, WaitHover, WaitOther, WaitReturn, Done };

const char* LegName(Leg l) { return l == Leg::Browser ? "browser" : "code window"; }

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:   return "the Join a game button, the drill cursor and the settings observers";
    case Step::WaitOff:     return "the browser to show the online-services-off notice";
    case Step::WaitCode:    return "the Join by code window to show its services-off view";
    case Step::Aim:         return "the posted pointer to be on Open Settings";
    case Step::Down:        return "the button-down message to be posted";
    case Step::Up:          return "the press to register on Open Settings";
    case Step::Released:    return "the click to take its effect";
    case Step::WaitSettled: return "the opener to end its open (the row painted and the cursor moved onto it)";
    case Step::WaitHover:   return "Slate's frame after the cursor moved onto the row";
    case Step::WaitOther:   return "Slate's frame after the cursor moved onto the other row";
    case Step::WaitReturn: return "the screen the player came from to be open again";
    case Step::Done:        return "nothing";
    }
    return "?";
}

// Game thread only: Tick and OnMenuGone both run there.
Step     g_step = Step::WaitReady;
Leg      g_leg = Leg::Browser;
void*    g_menu = nullptr;   // the ui_menu_C the run began on, compared and never dereferenced past a change
uint64_t g_stepMs = 0;
PC::Aim  g_aim;
// How the opener ended its open (it scrolled to the row and, once painted, moved the cursor onto it, or said why not): the event the
// judgement follows. Set once per leg, spent by the leg's judgement.
std::optional<MS::settings_opener::Pointing> g_pointing;

void OnOpened(MS::settings_opener::Pointing how) { g_pointing = how; }

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    MS::settings_opener::DevSkipScroll(false);
    MS::settings_opener::DevSkipMove(false);
    MS::settings_opener::DevOnOpened(nullptr);
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

void FinishLeg(RV::Outcome o, const char* what) {
    char text[300];
    std::snprintf(text, sizeof(text), "%s leg: %s", LegName(g_leg), what);
    Finish(o, text);
}

// The menu's page switcher shows the game's settings screen.
bool OnSettingsPage(void* menu) {
    void* const switcher = NS::DonorField(menu, L"switcher_widgets");
    void* const settings = NS::DonorField(menu, L"umg_settings");
    const std::optional<int32_t> now = U::SwitcherIndex(switcher);
    return now && settings && *now == U::IndexOfChild(switcher, settings);
}

// The code window shows its services-off view: its code box is collapsed (ApplyCodeView).
bool CodeWindowOff() {
    if (!BIS::IsOpen()) return false;
    const std::optional<uint8_t> vis = U::WidgetVisibility(BIS::FieldBox(BIS::Kind::JoinCode));
    return vis && *vis == 1;
}

void* PressTarget() { return g_leg == Leg::Browser ? ui::server_browser_actions::SettingsButton() : BIS::SettingsButton(); }

void ReadyTick(void* menu) {
    if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return;
    }
    const char* dead = "";
    switch (MS::Watches(&dead)) {
    case MS::WatchState::Pending: return;
    case MS::WatchState::Dead:
        Finish(RV::Outcome::Invalid, (std::string("a settings observer is not live: ") + dead).c_str());
        return;
    case MS::WatchState::Live: break;
    }
    if (RedNoScroll()) MS::settings_opener::DevSkipScroll(true);
    if (RedNoMove()) MS::settings_opener::DevSkipMove(true);
    MS::settings_opener::DevOnOpened(&OnOpened);
    g_menu = menu;
    UE_LOGI("%s: opening the browser the way the Join a game button does", kTag);
    ui::server_browser_surface::Open();
    Go(Step::WaitOff);
}

void WaitOffTick(bool browserShown) {
    if (!browserShown) return;
    if (slots::Reason(slots::SelectedIndex()) != slots::OffReason::OnlineServicesOff) {
        Finish(RV::Outcome::Invalid, "the browser's chosen list is not off for online services: run with net.online_services=0");
        return;
    }
    if (!ui::server_browser_panels::ServicesOffNoticeShown()) return;
    g_leg = Leg::Browser;
    Go(Step::Aim);
}

void WaitCodeTick() {
    if (!BIS::IsOpen()) return;
    if (!CodeWindowOff()) {
        // Open and its boxes standing: the window was decided with the switch on.
        if (BIS::FieldBox(BIS::Kind::JoinCode)) Finish(RV::Outcome::Invalid, "the Join by code window shows its boxes: online services are on");
        return;
    }
    g_leg = Leg::Code;
    Go(Step::Aim);
}

// The press: aim at the button, press it, and judge the click. The pointer is posted window messages, as a player's is, so the
// screens' own hit tests decide.
void ClickTick(void* menu, bool open) {
    void* const w = PressTarget();
    switch (g_step) {
    case Step::Aim:
        if (!open || !w) {
            FinishLeg(RV::Outcome::Invalid, "the screen is not showing Open Settings");
            return;
        }
        switch (PC::AimAtWidget(g_aim, w)) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On:       Go(Step::Down); return;
        }
        return;

    case Step::Down:
        switch (PC::PostDown(g_aim, w)) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Aim); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);
        return;

    case Step::Up:
        switch (PC::AwaitPress(g_aim, w, "Open Settings")) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Aim); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Released);
        return;

    case Step::Released:
        // Slate completes the click inside the message that carries the release, and the opener runs inside the click: the effect
        // is judged first, and FAIL is said the moment that message has been handled and Settings is not up.
        if (OnSettingsPage(menu)) {
            PC::Forget(g_aim);
            ui::native_pointer::Release();
            if (!MS::Built()) {
                FinishLeg(RV::Outcome::Fail, "Settings opened with none of the mod's sections in it");
                return;
            }
            Go(Step::WaitSettled);
            return;
        }
        if (PC::ClickHandled(g_aim)) {
            const char* const lost = PC::LostClick();
            FinishLeg(lost ? RV::Outcome::Invalid : RV::Outcome::Fail,
                      lost ? lost : "a click on Open Settings was handled and Settings did not open");
        }
        return;

    default:
        return;
    }
}

// Whether the control's rect lies inside the scroll box's, to a pixel.
bool Inside(const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz, const ue_wrap::FVector2D& btl,
            const ue_wrap::FVector2D& bsz) {
    return tl.X >= btl.X - 1.f && tl.Y >= btl.Y - 1.f && tl.X + sz.X <= btl.X + bsz.X + 1.f && tl.Y + sz.Y <= btl.Y + bsz.Y + 1.f;
}

// A slot's own description, the text the game's hover puts in the panel (the slot's FText property).
bool SlotDescription(void* slot, std::wstring& out) {
    const int32_t off = slot ? R::FindPropertyOffset(R::ClassOf(slot), L"description") : -1;
    if (off < 0) return false;
    out = ue_wrap::ftext_utils::FTextToString(static_cast<const uint8_t*>(slot) + off);
    return true;
}

// What the settings screen's description panel (its rich text block) holds now.
bool PanelText(std::wstring& out) {
    void* const screen = MS::Screen();
    void* const panel = screen ? NS::DonorField(screen, L"rtb_desc") : nullptr;
    return panel && MS::calls::GetText(panel, L"RichTextBlock", L"GetText", out);
}

// Whether the slot's label holds the hover yellow (1,1,0): the colour its hovered event sets and its unhovered event takes back to
// white. Read off the text block's own ColorAndOpacity, which the text block's setter writes.
bool LabelYellow(void* slot, bool& yellow) {
    void* const label = slot ? NS::DonorField(slot, L"textv") : nullptr;
    const int32_t off = label ? R::FindPropertyOffset(R::ClassOf(label), L"ColorAndOpacity") : -1;
    if (off < 0) return false;
    float c[4] = {};
    std::memcpy(c, static_cast<const uint8_t*>(label) + off, sizeof(c));
    yellow = c[0] > 0.5f && c[1] > 0.5f && c[2] < 0.5f;
    return true;
}

// At most this many characters of a text go into a verdict line.
std::string Clip(const std::wstring& w) {
    const std::string s = MS::calls::Narrow(w);
    return s.size() <= 60 ? s : s.substr(0, 60) + "...";
}

// The Online services row and the row under it, and what each says of itself. False, said, when one cannot be read or the two say
// the same (the panel could not tell them apart).
struct Rows {
    void*        own = nullptr;
    void*        other = nullptr;
    std::wstring ownText, otherText;
};

bool ReadRows(Rows& r) {
    r.own = MS::RowWidget(::coop::config_registry::rows::net_online_services.row);
    r.other = MS::RowWidget(::coop::config_registry::rows::ui_chat_peer_actions.row);
    if (!r.own || !r.other || !SlotDescription(r.own, r.ownText) || !SlotDescription(r.other, r.otherText)) {
        Finish(RV::Outcome::Invalid, "the rows' descriptions could not be read");
        return false;
    }
    if (r.ownText == r.otherText) {
        Finish(RV::Outcome::Invalid, "the two rows carry the same description, so the panel could not tell them apart");
        return false;
    }
    return true;
}

// The OS cursor onto the centre of the other row, as the opener moved it onto the first: Slate hovers it on its next frame, which
// unhovers the first. False, said, when the row is not painted or the cursor was not moved (INVALID, never FAIL: the setup failed).
bool MoveOntoOther(void* slot) {
    ue_wrap::FVector2D tl{}, sz{};
    if (!U::WidgetScreenRect(slot, tl, sz) || sz.X <= 0.f || sz.Y <= 0.f) {
        Finish(RV::Outcome::Invalid, "the other row is not painted, so the cursor cannot be moved onto it");
        return false;
    }
    switch (ue_wrap::os_cursor::MoveTo(coop::dev::game_window::GameWindow(), static_cast<long>(std::floor(tl.X + sz.X * 0.5f)),
                                       static_cast<long>(std::floor(tl.Y + sz.Y * 0.5f)))) {
    case ue_wrap::os_cursor::Move::Moved: return true;
    case ue_wrap::os_cursor::Move::NotForeground:
        Finish(RV::Outcome::Invalid, "the game window is not the foreground window, so the cursor was not moved onto the other row");
        return false;
    case ue_wrap::os_cursor::Move::OutsideWindow:
        Finish(RV::Outcome::Invalid, "the other row's centre is outside the game window, so the cursor was not moved onto it");
        return false;
    case ue_wrap::os_cursor::Move::Refused: break;
    }
    Finish(RV::Outcome::Invalid, "the OS did not take the cursor move onto the other row");
    return false;
}

// What the opener ended its open with, judged once: the row in view and the cursor on it is the pass, a row it could not show is a
// failure, and a cursor it was not allowed to move (a window behind, a mouse moved) is INVALID. The opener waits for the row's
// paint itself, so the callback is the event; the geometry is read after it. A row the box did not bring in is never painted, so it
// has no rect: that is the row outside the view.
void SettledTick() {
    if (!g_pointing) return;
    using P = MS::settings_opener::Pointing;
    const P how = *g_pointing;
    switch (how) {
    case P::NotForeground:
        Finish(RV::Outcome::Invalid, "the game window is not the foreground window, so the opener left the cursor: bring the rig window to the front");
        return;
    case P::MouseMoved:
        Finish(RV::Outcome::Invalid, "the mouse moved between the click and the painted frame, so the opener left the cursor");
        return;
    case P::Refused:
        Finish(RV::Outcome::Invalid, "the OS cursor could not be read or moved onto the row");
        return;
    case P::Left:
        Finish(RV::Outcome::Invalid, "the settings screen was left before the row was painted");
        return;
    case P::NoRow:
        FinishLeg(RV::Outcome::Fail, "Settings opened with the mod's sections but the opener found no row to show");
        return;
    case P::Rests:
    case P::OutOfView: break;
    }
    void* const ctl = MS::Control(::coop::config_registry::rows::net_online_services.row);
    void* const scroll = MS::Scroll();
    if (!ctl || !scroll) {
        Finish(RV::Outcome::Invalid, "the Online services control or the settings scroll box is gone");
        return;
    }
    ue_wrap::FVector2D tl{}, sz{}, btl{}, bsz{};
    U::WidgetScreenRect(scroll, btl, bsz);
    float fraction = -1.f;
    U::ViewOffsetFraction(scroll, fraction);
    const bool painted = U::WidgetScreenRect(ctl, tl, sz) && sz.X > 0.f && sz.Y > 0.f;
    if (!painted || how == P::OutOfView || !Inside(tl, sz, btl, bsz)) {
        char text[300];
        std::snprintf(text, sizeof(text),
                      "the Online services row is outside the settings view: %s (%.0f,%.0f) %.0fx%.0f, view (%.0f,%.0f) %.0fx%.0f, "
                      "scrolled to %.3f",
                      painted ? "row" : "row never painted", double(tl.X), double(tl.Y), double(sz.X), double(sz.Y), double(btl.X),
                      double(btl.Y), double(bsz.X), double(bsz.Y), double(fraction));
        FinishLeg(RV::Outcome::Fail, text);
        return;
    }
    if (RedNoScroll()) {
        Finish(RV::Outcome::Invalid, "red arm: the row was in view with no scroll asked for, so the red proves nothing here");
        return;
    }
    // The cursor moved at this frame tail: Slate hovers on its next frame, which has passed by the next tail.
    UE_LOGI("%s: the %s leg: the row rests in view at (%.0f,%.0f) with the cursor on it", kTag, LegName(g_leg), double(tl.X), double(tl.Y));
    Go(Step::WaitHover);
}

// The tick after the opener moved the cursor onto the row: its label must be the hover yellow and the panel must read its
// description. A Slate hover from a cursor move is processed on the next tick, so the state cannot change after this tail and the
// verdict is decided on it, once. The no_move red arm leaves the cursor where it was, so the panel text is the one that fails.
// Then the cursor goes onto the other row, as the player's next move would.
void HoverTick() {
    Rows r;
    std::wstring panel;
    if (!ReadRows(r)) return;
    bool yellow = false;
    if (!PanelText(panel) || !LabelYellow(r.own, yellow)) {
        Finish(RV::Outcome::Invalid, "the settings description panel or the Online services label could not be read");
        return;
    }
    char text[300];
    if (panel != r.ownText) {
        std::snprintf(text, sizeof(text), "the cursor rests on the Online services row and the settings description panel reads '%s' where the row's description is '%s'",
                      Clip(panel).c_str(), Clip(r.ownText).c_str());
        FinishLeg(RV::Outcome::Fail, text);
        return;
    }
    if (!yellow) {
        FinishLeg(RV::Outcome::Fail, "the cursor rests on the Online services row and its label is not the hover yellow");
        return;
    }
    if (!MoveOntoOther(r.other)) return;
    Go(Step::WaitOther);
}

// The tick after the drill moved the cursor onto the other row (the same one-tail reading as HoverTick): our label must be white
// again and the panel must read that row's description. Then the screen is left: by its Back on the browser leg, by the game's
// Escape on the code window leg, so both routes that tell the opener are driven.
void OtherTick() {
    Rows r;
    std::wstring panel;
    if (!ReadRows(r)) return;
    bool yellow = false;
    if (!PanelText(panel) || !LabelYellow(r.own, yellow)) {
        Finish(RV::Outcome::Invalid, "the label or the panel could not be read after the cursor moved onto the other row");
        return;
    }
    char text[300];
    if (yellow) {
        FinishLeg(RV::Outcome::Fail, "the cursor moved onto another row and the Online services label is still yellow: the row was not unhovered");
        return;
    }
    if (panel != r.otherText) {
        std::snprintf(text, sizeof(text), "the cursor moved onto another row and the description panel reads '%s' where that row's description is '%s'",
                      Clip(panel).c_str(), Clip(r.otherText).c_str());
        FinishLeg(RV::Outcome::Fail, text);
        return;
    }
    g_pointing.reset();
    const bool escape = g_leg == Leg::Code;
    UE_LOGI("%s: the %s leg: the cursor on the row hovered it, the cursor on another row ended that; leaving Settings by %s", kTag,
            LegName(g_leg), escape ? "Escape" : "its Back");
    if (escape ? !GW::PostKeyPress(VK_ESCAPE) : !MS::DevPressBack()) {
        Finish(RV::Outcome::Invalid,
               escape ? "the game window was not found to post Escape to" : "the settings screen's Back could not be run");
        return;
    }
    Go(Step::WaitReturn);
}


// Settings was left by its Back or by Escape: the screen the player came from is open again in the view it decides anew.
void ReturnTick(void* menu, bool browserShown) {
    if (OnSettingsPage(menu)) return;
    if (g_leg == Leg::Browser) {
        if (!browserShown || !ui::server_browser_panels::ServicesOffNoticeShown()) return;
        UE_LOGI("%s: the browser is back with its notice; opening the Join by code window", kTag);
        BIS::Open(BIS::Kind::JoinCode);
        Go(Step::WaitCode);
        return;
    }
    if (!CodeWindowOff()) return;
    Finish(RV::Outcome::Pass, "browser and Join by code window: Open Settings scrolled to Online services and the cursor on it hovered it, the cursor on another row ended that, and Back (browser) and Escape (code window) came home");
}

}  // namespace

void OnFrameTail() {
    if (!Armed() || g_step == Step::Done) return;
    // The menu the main-menu level holds; the screens' pointers live and die with it.
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (g_step != Step::WaitReady && menu != g_menu) {
        Finish(RV::Outcome::Invalid, (std::string("the menu was destroyed while waiting for ") + StepWaits(g_step)).c_str());
        return;
    }
    if (!menu) return;
    const bool browserShown = ui::server_browser_surface::IsOpen();
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    if (::GetTickCount64() - g_stepMs > kBoundMs) {
        char what[200];
        std::snprintf(what, sizeof(what), "timed out waiting for %s (%s leg)", StepWaits(g_step), LegName(g_leg));
        Finish(RV::Outcome::Invalid, what);
        return;
    }
    switch (g_step) {
    case Step::WaitReady:   ReadyTick(menu); return;
    case Step::WaitOff:     WaitOffTick(browserShown); return;
    case Step::WaitCode:    WaitCodeTick(); return;
    case Step::Aim:
    case Step::Down:
    case Step::Up:
    case Step::Released:    ClickTick(menu, g_leg == Leg::Browser ? browserShown : BIS::IsOpen()); return;
    case Step::WaitSettled: SettledTick(); return;
    case Step::WaitHover:   HoverTick(); return;
    case Step::WaitOther:   OtherTick(); return;
    case Step::WaitReturn:  ReturnTick(menu, browserShown); return;
    case Step::Done:        return;
    }
}

}  // namespace coop::dev::settings_opener_drill
