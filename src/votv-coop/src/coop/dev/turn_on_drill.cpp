// coop/dev/turn_on_drill.cpp -- see coop/dev/turn_on_drill.h.

#include "coop/dev/turn_on_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/posted_click.h"
#include "coop/dev/turn_on_drill_fit.h"
#include "coop/net/end_reason.h"
#include "coop/net/master_slots.h"
#include "coop/net/online_services.h"
#include "coop/session/host_start.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/browser_input_screens.h"
#include "ui/host_session_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/native_screen_footer.h"
#include "ui/native_window_frame.h"
#include "ui/server_browser_actions.h"
#include "ui/server_browser_panels.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::turn_on_drill {
namespace {

namespace CF    = coop::config;
namespace RV    = coop::rig_verdict;
namespace PC    = coop::dev::posted_click;
namespace NS    = ui::native_screen;
namespace U     = ue_wrap::umg;
namespace BIS   = ui::browser_input_screens;
namespace slots = coop::net::master_slots;
namespace OS    = coop::net::online_services;
namespace HSS   = ui::host_session_settings;
namespace WF    = ui::native_window_frame;
namespace FIT   = coop::dev::turn_on_drill_fit;

constexpr const char* kTag = "turn-on";
// Every step is bounded from its own start: a wait that never ends says INVALID and names what it waited for. No time decides a
// PASS or a FAIL.
constexpr uint64_t kBoundMs = 90000;
// How long the browser stands for the runner's picture, taken on the SHOT line. It decides no verdict.
constexpr uint64_t kShotHoldMs = 2500;

bool Armed() {
    static const bool s = CF::ResolveFlag(::coop::config_registry::rows::turn_on_drill);
    return s;
}

enum class Leg { Browser, Code, Host };
enum class Step { WaitReady, WaitOff, WaitOffer, Shot, Aim, Down, Up, Released, WaitTold, Fit, Done };

const char* LegName(Leg l) { return l == Leg::Browser ? "browser" : l == Leg::Code ? "code window" : "host window"; }

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady: return "the Join a game button";
    case Step::WaitOff:   return "the switch to read off";
    case Step::WaitOffer: return "the screen to offer Turn on";
    case Step::Shot:      return "the picture of the browser";
    case Step::Aim:       return "the posted pointer to be on Turn on";
    case Step::Down:      return "the button-down message to be posted";
    case Step::Up:        return "the press to register on Turn on";
    case Step::Released:  return "the click to take its effect";
    case Step::WaitTold:  return "the change of the switch to be told";
    case Step::Fit:       return "the Host window's longest texts to be laid out";
    case Step::Done:      return "nothing";
    }
    return "?";
}

// What the file holds for the row: whether it has a line, and its value without blanks and a trailing comment.
struct FileValue {
    bool        readable = false;
    bool        present = false;
    std::string value;
};

// Game thread only: the whole state belongs to the frame tail.
Step      g_step = Step::WaitReady;
Leg       g_leg = Leg::Browser;
void*     g_menu = nullptr;   // the ui_menu_C the run began on, compared and never dereferenced past a change
uint64_t  g_stepMs = 0;
uint64_t  g_rowsBefore = 0;   // the list's generation before the release: a fetch asked of a new master moves it
FileValue g_found;            // the switch's line in the file before the drill touched it
FileValue g_foundLanguage;    // and ui.language's, which the fit check writes
bool      g_wroteLanguage = false;
bool      g_wrote = false;    // the drill has set the row, so the line must be put back
PC::Aim   g_aim;

std::string Trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

// The first line of the key is the authoritative one, as the reader has it.
FileValue ReadFileValue(const coop::config_registry::Row* row) {
    FileValue out;
    std::vector<std::string> lines;
    const int scan = CF::ListLiveIniLines(lines);
    if (scan == 2) return out;   // unreadable
    out.readable = true;
    const char* const key = row->key;
    for (const std::string& line : lines) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos || _stricmp(Trim(line.substr(0, eq)).c_str(), key) != 0) continue;
        std::string v = line.substr(eq + 1);
        const size_t note = v.find(';');
        if (note != std::string::npos) v.resize(note);
        out.present = true;
        out.value = Trim(v);
        break;
    }
    return out;
}

bool SetRow(const char* value) {
    g_wrote = true;
    return CF::SetValue(::coop::config_registry::rows::net_online_services, value) == CF::SetResult::Saved;
}

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The lines the drill found are put back first: the rig ends the game on the verdict.
template <class TypedRow>
void PutBack(const TypedRow& row, const FileValue& found) {
    const CF::SetResult r = found.present ? CF::SetValue(row, found.value.c_str()) : CF::ResetValue(row);
    if (r != CF::SetResult::Saved) UE_LOGW("%s: the settings file's own %s line could not be put back", kTag, row.row->key);
}

void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    if (g_wrote) PutBack(::coop::config_registry::rows::net_online_services, g_found);
    if (g_wroteLanguage) PutBack(::coop::config_registry::rows::ui_language, g_foundLanguage);
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

void FinishLeg(RV::Outcome o, const char* what) {
    char text[300];
    std::snprintf(text, sizeof(text), "%s leg: %s", LegName(g_leg), what);
    Finish(o, text);
}

void* PressTarget() {
    if (g_leg == Leg::Browser) return ui::server_browser_actions::TurnOnButton();
    return g_leg == Leg::Code ? BIS::TurnOnButton() : HSS::TurnOnButton();
}

// The browser's footer and the window frame's button row lay their buttons out differently.
std::optional<bool> TurnOnShown() {
    return g_leg == Leg::Host ? WF::ButtonShown(PressTarget()) : NS::FooterButtonShown(PressTarget());
}

bool HostLine(std::wstring& out) { return ui::mod_settings::calls::GetText(HSS::StatusText(), L"TextBlock", L"GetText", out); }

// What the press says of a write held and not saved, as the Host window's line must end with it.
std::wstring HeldNoteWide() {
    return coop::text::FromUtf8Lossy(
        l10n::T("Master server and relay are on until you close the game: the settings file could not be written."));
}

std::wstring ServicesOffWide() {
    const std::string line = HSS::ServicesOffLine();
    return coop::text::FromUtf8Lossy(line.data(), line.size());
}

bool ScreenOpen() {
    if (g_leg == Leg::Browser) return ui::server_browser_surface::IsOpen();
    return g_leg == Leg::Code ? BIS::IsOpen() : HSS::IsOpen();
}

// The code window's code box: 1 is Collapsed (the services-off view), 0 is Visible.
std::optional<uint8_t> CodeBoxVisibility() { return U::WidgetVisibility(BIS::FieldBox(BIS::Kind::JoinCode)); }

void ReadyTick(void* menu) {
    if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return;
    }
    g_found = ReadFileValue(::coop::config_registry::rows::net_online_services.row);
    g_foundLanguage = ReadFileValue(::coop::config_registry::rows::ui_language.row);
    if (!g_found.readable || !g_foundLanguage.readable) {
        Finish(RV::Outcome::Invalid, "multivoid.ini could not be read, so its lines could not be put back");
        return;
    }
    g_menu = menu;
    if (!SetRow("0")) {
        Finish(RV::Outcome::Invalid, "the row could not be set off");
        return;
    }
    Go(Step::WaitOff);
}

// The switch's change is told on a later drain; the screen of the leg is opened once it has been.
void WaitOffTick() {
    if (OS::On()) return;
    if (g_leg == Leg::Browser) {
        UE_LOGI("%s: opening the browser the way the Join a game button does", kTag);
        ui::server_browser_surface::Open();
    } else if (g_leg == Leg::Code) {
        UE_LOGI("%s: opening the Join by code window", kTag);
        BIS::Open(BIS::Kind::JoinCode);
    } else {
        if (BIS::IsOpen()) return;   // the code window's close is taken at a later menu tick
        UE_LOGI("%s: opening the Host this game window the way the host bar does", kTag);
        HSS::Open();
    }
    Go(Step::WaitOffer);
}

// The screen stands with the switch off: it must show the button (the code window no boxes, the Host window its line).
void WaitOfferTick() {
    if (g_leg == Leg::Browser) {
        if (!ui::server_browser_surface::IsOpen()) return;
        if (slots::Reason(slots::SelectedIndex()) != slots::OffReason::OnlineServicesOff) {
            Finish(RV::Outcome::Invalid, "the browser's chosen list is not the Public one, so it is not off for online services");
            return;
        }
        if (!ui::server_browser_panels::ServicesOffNoticeShown()) return;
    } else if (g_leg == Leg::Code) {
        if (!BIS::IsOpen()) return;
        const std::optional<uint8_t> box = CodeBoxVisibility();
        if (!box) return;
        if (*box != 1) {
            FinishLeg(RV::Outcome::Fail, "the window shows its code box with online services off");
            return;
        }
    } else {
        if (!HSS::IsOpen()) return;
        std::wstring line;
        if (!HostLine(line)) {
            Finish(RV::Outcome::Invalid, "the Host window's status line could not be read");
            return;
        }
        if (line != ServicesOffWide()) {
            FinishLeg(RV::Outcome::Fail, "online services are off and the window's line does not say so");
            return;
        }
    }
    const std::optional<bool> shown = TurnOnShown();
    if (!shown) {
        Finish(RV::Outcome::Invalid, "the Turn on button's visibility could not be read");
        return;
    }
    if (!*shown) {
        FinishLeg(RV::Outcome::Fail, "online services are off and Turn on is not shown");
        return;
    }
    if (g_leg == Leg::Browser) {
        UE_LOGI("rig: SHOT turn-on-browser");
        Go(Step::Shot);
    } else if (g_leg == Leg::Host) {
        UE_LOGI("rig: SHOT turn-on-host");
        Go(Step::Shot);
    } else {
        Go(Step::Aim);
    }
}

// The release has been handled: the write is inside the click, so the file says it now or never.
void ReleasedTick() {
    const FileValue now = ReadFileValue(::coop::config_registry::rows::net_online_services.row);
    if (now.readable && now.present && now.value == "1") {
        PC::Forget(g_aim);
        ui::native_pointer::Release();
        Go(Step::WaitTold);
        return;
    }
    if (!PC::ClickHandled(g_aim)) return;
    if (!now.readable) {
        Finish(RV::Outcome::Invalid, "multivoid.ini could not be read after the press");
        return;
    }
    const char* const lost = PC::LostClick();
    FinishLeg(lost ? RV::Outcome::Invalid : RV::Outcome::Fail, lost ? lost : "the settings file still says off after the press");
}

// The press: aim at the button, press it, and judge the click. The pointer is posted window messages, as a player's is, so the
// screens' own hit tests decide.
void ClickTick(bool open) {
    void* const w = PressTarget();
    switch (g_step) {
    case Step::Aim:
        if (!open || !w) {
            FinishLeg(RV::Outcome::Invalid, "the screen is not showing Turn on");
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
        switch (PC::AwaitPress(g_aim, w, "Turn on")) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Aim); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        g_rowsBefore = coop::session_manager::RowsGeneration();
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Released);
        return;

    case Step::Released:
        ReleasedTick();
        return;

    default:
        return;
    }
}

// The screens take the change in the same task that sets the switch's mirror, so the first tail that reads it on decides.
void ToldTick() {
    if (!OS::On()) return;
    const std::optional<bool> shown = TurnOnShown();
    if (!shown) {
        Finish(RV::Outcome::Invalid, "the Turn on button's visibility could not be read after the press");
        return;
    }
    if (*shown) {
        FinishLeg(RV::Outcome::Fail, "online services are on and Turn on is still shown");
        return;
    }
    if (g_leg == Leg::Browser) {
        if (coop::session_manager::RowsGeneration() == g_rowsBefore) {
            FinishLeg(RV::Outcome::Fail, "online services are on and the browser has not asked the server list");
            return;
        }
        UE_LOGI("%s: the browser leg holds: the file says on, the list was asked, Turn on is gone", kTag);
        g_leg = Leg::Code;
        if (!SetRow("0")) {
            Finish(RV::Outcome::Invalid, "the row could not be set off again");
            return;
        }
        Go(Step::WaitOff);
        return;
    }
    if (g_leg == Leg::Host) {
        std::wstring line;
        if (!HSS::IsOpen() || !HostLine(line)) {
            FinishLeg(RV::Outcome::Fail, "the Host window did not stay open");
            return;
        }
        if (line == ServicesOffWide()) {
            FinishLeg(RV::Outcome::Fail, "online services are on and the window's line still says they are off");
            return;
        }
        if (PressHeld()) {
            const std::wstring note = L"\n" + HeldNoteWide();
            if (line.size() < note.size() || line.compare(line.size() - note.size(), note.size(), note) != 0) {
                FinishLeg(RV::Outcome::Fail, "the window's line lost what the press said about the file it could not write");
                return;
            }
        }
        const coop::net::EndReason refused = coop::host_start::PreArmRefusal(false, true).code;
        if (refused == coop::net::EndReason::OnlineServicesOff) {
            FinishLeg(RV::Outcome::Fail, "online services are on and a NAT traversal host is still refused for them");
            return;
        }
        if (refused != coop::net::EndReason::None) {
            FinishLeg(RV::Outcome::Invalid, "a host is refused for another reason, so the press cannot be judged");
            return;
        }
        UE_LOGI("%s: the host leg holds: the line and the button followed and a host is not refused", kTag);
        g_wroteLanguage = true;
        Go(Step::Fit);
        return;
    }
    const std::optional<uint8_t> box = CodeBoxVisibility();
    if (!BIS::IsOpen() || !box) {
        FinishLeg(RV::Outcome::Fail, "the Join by code window did not stay open");
        return;
    }
    if (*box != 0) {
        FinishLeg(RV::Outcome::Fail, "online services are on and the window still hides its code box");
        return;
    }
    BIS::Close();
    g_leg = Leg::Host;
    if (!SetRow("0")) {
        Finish(RV::Outcome::Invalid, "the row could not be set off again");
        return;
    }
    Go(Step::WaitOff);
}

// The last check, once the Host window stands with online services on: its status box holds its longest texts.
void FitTick() {
    std::string why;
    switch (FIT::Tick(why)) {
    case FIT::Step::Wait:    return;
    case FIT::Step::Fail:    Finish(RV::Outcome::Fail, why.c_str()); return;
    case FIT::Step::Invalid: Finish(RV::Outcome::Invalid, why.c_str()); return;
    case FIT::Step::Held:
        Finish(RV::Outcome::Pass, "Turn on wrote the file in all three places: the browser asked the list, the code window's boxes "
                                  "came up in place, the Host window's line and button followed; its status box holds its longest "
                                  "texts in English and in Russian");
        return;
    }
}

}  // namespace

bool FixedStatusBox() {
    static const bool s = CF::ResolveEnum(::coop::config_registry::rows::turn_on_red) == "fixed_status";
    return Armed() && s;
}

bool PressWritesNothing() {
    static const bool s = CF::ResolveEnum(::coop::config_registry::rows::turn_on_red) == "no_write";
    return Armed() && s;
}

bool PressHeld() {
    static const bool s = CF::ResolveFlag(::coop::config_registry::rows::turn_on_drill_held);
    return Armed() && s;
}

bool NoteLost() {
    static const bool s = CF::ResolveEnum(::coop::config_registry::rows::turn_on_red) == "note_lost";
    return Armed() && s;
}

void OnFrameTail() {
    if (!Armed() || g_step == Step::Done) return;
    // The menu the main-menu level holds; the screens' pointers live and die with it.
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (g_step != Step::WaitReady && menu != g_menu) {
        char what[160];
        std::snprintf(what, sizeof(what), "the menu was destroyed while waiting for %s", StepWaits(g_step));
        Finish(RV::Outcome::Invalid, what);
        return;
    }
    if (!menu) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    if (::GetTickCount64() - g_stepMs > kBoundMs) {
        char what[200];
        std::snprintf(what, sizeof(what), "timed out waiting for %s (%s leg)", StepWaits(g_step), LegName(g_leg));
        Finish(RV::Outcome::Invalid, what);
        return;
    }
    switch (g_step) {
    case Step::WaitReady: ReadyTick(menu); return;
    case Step::WaitOff:   WaitOffTick(); return;
    case Step::WaitOffer: WaitOfferTick(); return;
    case Step::Shot:
        if (::GetTickCount64() - g_stepMs >= kShotHoldMs) Go(Step::Aim);
        return;
    case Step::Aim:
    case Step::Down:
    case Step::Up:
    case Step::Released:
        ClickTick(ScreenOpen());
        return;
    case Step::WaitTold:  ToldTick(); return;
    case Step::Fit:       FitTick(); return;
    case Step::Done:      return;
    }
}

}  // namespace coop::dev::turn_on_drill
