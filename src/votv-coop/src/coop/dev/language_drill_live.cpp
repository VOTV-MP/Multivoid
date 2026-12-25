// coop/dev/language_drill_live.cpp -- the live arm of coop/dev/language_drill: the words the mod's standing surfaces show,
// read off their widgets after each pick in the game's own language menu and compared with the catalogue in use.

#include "language_drill_detail.h"

#include "mod_settings_drill_detail.h"   // the player's Escape event, which opens the pause menu

#include "coop/build_trust/build_trust.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/game_build/game_build.h"
#include "coop/language/language_choice.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_screen.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/server_browser_actions.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_table.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/game_language.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "coop/dev/language_probe.h"

namespace coop::dev::language_drill::live {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace D  = detail;
namespace GT = ue_wrap::game_thread;
namespace MM = coop::multiplayer_menu;
namespace MS = ui::mod_settings;
namespace NS = ui::native_screen;
namespace PP = ui::pause_players::dev;
namespace PS = coop::dev::mod_settings_drill::detail::pause;
namespace RV = coop::rig_verdict;
namespace U  = ue_wrap::umg;

// The picks of the main menu arm, in order; the last is made with a drop-down of ours moved and not applied.
struct Leg {
    const char* tag;         // the game's slot
    const char* catalogue;   // l10n::ActiveLocale() after it, "" for English
};
constexpr Leg kLegs[] = {{"ru", "ru"}, {"en", ""}, {"zh", "zh_CN"}, {"ru", "ru"}};
constexpr int kStagedLeg = 3;

// The words the arms compare: msgids marked where they are built, only looked up here.
constexpr const char* kJoin = "Join a game";
constexpr const char* kRefresh = "Refresh";
constexpr const char* kColumnCtx = "server_browser";
constexpr const char* kColumn = "Server";
constexpr const char* kLanguageRow = "Mod language";
constexpr const char* kPlayers = "Players";
constexpr const char* kOnePlayer = "%d player";
constexpr const char* kBack = "Back";
constexpr const char* kUnsigned = "(unsigned build)";
constexpr const char* kUntested = "(untested game version)";

// A picture's frame is held still this long, for the runner's capture of the line that asks for it.
constexpr uint64_t kShotHoldMs = 2500;

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

std::string Narrow(const std::wstring& w) { return coop::text::ToUtf8(w); }

// One widget's words against the catalogue in use. False ends the drill: a missing widget as INVALID, other words as FAIL.
bool Reads(void* textBlock, const std::wstring& want, const char* surface) {
    std::wstring have;
    if (!textBlock || !MS::calls::GetText(textBlock, L"TextBlock", L"GetText", have)) {
        D::Finish(RV::Outcome::Invalid, "%s could not be read", surface);
        return false;
    }
    if (have == want) return true;
    D::Finish(RV::Outcome::Fail, "%s reads '%s', the catalogue in use says '%s'", surface, Narrow(have).c_str(),
              Narrow(want).c_str());
    return false;
}

void* ButtonWord(void* button) { return button ? U::ChildAt(button, 0) : nullptr; }

bool ReadsJoin() { return Reads(ButtonWord(MM::JoinButton()), Wide(l10n::T(kJoin)), "the Join a game button"); }

// The version line carries the mark this build wears, in every wording of the update check, so the catalogue's own word
// for the mark is in the line whatever else it says.
bool ReadsVersion() {
    const char* const mark = !coop::build_trust::ClaimIsSigned() ? kUnsigned
                             : coop::game_build::Running().kind != coop::game_build::Kind::Target ? kUntested
                                                                                                  : nullptr;
    std::wstring have;
    void* const label = MM::VersionLabel();
    if (!mark || !label || !MS::calls::GetText(label, L"TextBlock", L"GetText", have)) {
        D::Finish(RV::Outcome::Invalid, mark ? "the version line could not be read"
                  : "the version line of a release build on its own game carries no word to judge");
        return false;
    }
    const std::wstring want = Wide(l10n::T(mark));
    if (have.find(want) != std::wstring::npos) return true;
    D::Finish(RV::Outcome::Fail, "the version line reads '%s', without the '%s' of the catalogue in use", Narrow(have).c_str(),
              Narrow(want).c_str());
    return false;
}

// The version line and the server browser, which the menu's tick writes and builds.
bool ReadsMenu() {
    return ReadsJoin() && ReadsVersion() &&
           Reads(ButtonWord(ui::server_browser_actions::RefreshButton()), Wide(l10n::T(kRefresh)),
                 "the server browser's Refresh") &&
           Reads(ui::server_browser_table::ServerLabel(), Wide(l10n::Tc(kColumnCtx, kColumn)),
                 "the server browser's Server column");
}

bool ReadsSettings() {
    for (size_t s = 0; s < MS::SectionCount(); ++s) {
        const std::string title = MS::SectionTitle(s);
        if (!Reads(MS::SectionHeader(s), Wide(title.c_str()), "a section header of Settings")) return false;
    }
    void* const row = MS::RowWidget(CR::rows::ui_language.row);
    return Reads(row ? NS::DonorField(row, L"textv") : nullptr, Wide(l10n::T(kLanguageRow)), "the Mod language row");
}

bool MenuBuilt() {
    return MM::JoinButton() && MM::VersionLabel() && ui::server_browser_actions::RefreshButton() &&
           ui::server_browser_table::ServerLabel();
}

// True while the frame is held for the capture named `name`; says its line the first time it is asked.
const char* g_shot = nullptr;
uint64_t    g_shotUntil = 0;
bool Shooting(const char* name) {
    if (g_shot != name) {
        g_shot = name;
        g_shotUntil = ::GetTickCount64() + kShotHoldMs;
        UE_LOGI("rig: SHOT %s", name);
        return true;
    }
    return ::GetTickCount64() < g_shotUntil;
}

// True on a drain after the one that asked: every task posted before the asking has run, the mod's choice among them.
bool g_drainAsked = false, g_drained = false;
bool Drained() {
    if (!g_drainAsked) {
        g_drainAsked = true;
        g_drained = false;
        GT::Post([] { g_drained = true; });
        return false;
    }
    if (!g_drained) return false;
    g_drainAsked = false;
    return true;
}

// The catalogue the pick was to bring is the one in use.
bool Follows(const char* tag, const char* catalogue) {
    const std::string have = l10n::ActiveLocale();
    if (have == catalogue) return true;
    D::Finish(RV::Outcome::Fail, "the game runs in '%s' and the mod's catalogue is '%s', wanted '%s'", tag, have.c_str(), catalogue);
    return false;
}

// The starting point of either arm: the mod in English, and the slot's click watched.
bool Startable() {
    if (!coop::language_choice::Watching()) return false;
    if (*l10n::ActiveLocale()) {
        D::Finish(RV::Outcome::Invalid, "the run starts in the catalogue %s: the live arm starts in English (take "
                  "[Internationalization] out of the shared GameUserSettings.ini first)", l10n::ActiveLocale());
        return false;
    }
    return true;
}

// ---- the main menu arm ---------------------------------------------------------------------------------------------

enum class Step {
    Ready, OpenSettings, SettingsUp, ShotSettingsStart,
    Stage, Pick, Landed, Follow, ReadNow, Rebuilt,
    ToSettings, ShotSettings, ToMain, ShotMenu,
    LeaveLanguage, Apply, Applied
};
Step        g_step = Step::Ready;
int         g_leg = 0;
int         g_builds = 0;      // the server browser's builds before the pick
uint32_t    g_passes = 0;      // the menu's ticks at the read after the change
constexpr uint32_t kRebuildPasses = 3;
std::string g_original, g_moved;   // the moved row's value before, and what it was moved to

void Go(Step s, const char* where) {
    g_step = s;
    D::Progress(where);
}

std::optional<int32_t> Page(void* menu) { return U::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets")); }

// The page wanted, pressed back to with the buttons a player presses: the language menu's Back leads to Settings, its Back to
// the first page. True once it shows.
bool BackTo(void* menu, int want) {
    const std::optional<int32_t> page = Page(menu);
    if (!page) return false;
    if (*page == want) return true;
    const wchar_t* const screen = *page == D::kLanguagePage ? L"umg_langs" : *page == D::kSettingsPage ? L"umg_settings" : nullptr;
    if (!screen) {
        D::Finish(RV::Outcome::Invalid, "the menu shows page %d, from which the drill knows no way back", *page);
        return false;
    }
    D::Press(NS::DonorField(NS::DonorField(menu, screen), L"button_exit"), "a screen's Back button");
    return false;
}

void ScrollToModRow() {
    MS::ShowPage(MS::Page::Ours);   // the row stands on our page
    void* const row = MS::RowWidget(CR::rows::ui_language.row);
    if (row && MS::Scroll()) U::ScrollWidgetIntoView(MS::Scroll(), row);
}

// The moved row still shows what it was moved to, and the config does not hold it.
bool StillStaged() {
    std::string token;
    if (!MS::WidgetValue(CR::rows::ui_messages_connecting.row, token) || token != g_moved) {
        D::Finish(RV::Outcome::Fail, "the row moved before the pick shows '%s' after it, not '%s'", token.c_str(), g_moved.c_str());
        return false;
    }
    if (CF::ResolveEnum(CR::rows::ui_messages_connecting) != g_original) {
        D::Finish(RV::Outcome::Fail, "the row moved before the pick was written by the pick, with no Apply");
        return false;
    }
    return true;
}

void TickMenu(void* menu) {
    switch (g_step) {
    case Step::Ready:
        if (!MenuBuilt() || Page(menu) != D::kMainPage || !Startable() || !D::CursorReady()) return;
        if (!ReadsMenu()) return;
        if (Shooting("live-menu-en")) return;
        Go(Step::OpenSettings, "the first read of the menu");
        return;
    case Step::OpenSettings:
        if (D::Press(NS::DonorField(menu, L"button_Settings"), "the main menu's Settings button"))
            Go(Step::SettingsUp, "the Settings press");
        return;
    case Step::SettingsUp:
        if (!D::PageShown(menu, D::kSettingsPage, "the main menu's Settings button") || !MS::Screen()) return;
        if (!ReadsSettings()) return;
        ScrollToModRow();
        Go(Step::ShotSettingsStart, "the first read of Settings");
        return;
    case Step::ShotSettingsStart:
        if (!Shooting("live-settings-en")) Go(Step::Stage, "the first picture of Settings");
        return;
    case Step::Stage:
        if (g_leg == kStagedLeg) {
            if (!BackTo(menu, D::kSettingsPage)) return;
            g_original = CF::ResolveEnum(CR::rows::ui_messages_connecting);
            g_moved = g_original == "off" ? "popup" : "off";
            if (!MS::DevNameplatePick(CR::rows::ui_messages_connecting.row, g_moved)) {
                D::Finish(RV::Outcome::Invalid, "the row to move is not in the table");
                return;
            }
        }
        g_builds = ui::server_browser_native::BuildCount();
        Go(Step::Pick, "a pick's start");
        return;
    case Step::Pick:
        if (D::Pick(menu, kLegs[g_leg].tag)) Go(Step::Landed, "the slot's press");
        return;
    case Step::Landed:
        if (D::Landed(kLegs[g_leg].tag)) Go(Step::Follow, "the game's language change");
        return;
    case Step::Follow:
        if (Drained()) Go(Step::ReadNow, "the drain after the change");
        return;
    case Step::ReadNow:
        // The button is relabelled on the change itself, so it is judged before anything the menu's tick makes anew.
        if (!Follows(kLegs[g_leg].tag, kLegs[g_leg].catalogue) || !ReadsJoin()) return;
        g_passes = MM::MenuPasses();
        Go(Step::Rebuilt, "the read of the Join button");
        return;
    case Step::Rebuilt:
        // The menu's next tick builds the browser again. One that has had its ticks and was not built is read as it stands.
        if (ui::server_browser_native::BuildCount() == g_builds && MM::MenuPasses() < g_passes + kRebuildPasses) return;
        if (!MenuBuilt()) return;
        if (!ReadsMenu() || !ReadsSettings()) return;
        UE_LOGI("%s: after the pick of '%s': the menu and Settings read the catalogue's words", D::kTag, kLegs[g_leg].tag);
        if (g_leg == 0) {
            Go(Step::ToSettings, "the read after the first pick");
            return;
        }
        if (g_leg == kStagedLeg) {
            if (!StillStaged()) return;
            Go(Step::LeaveLanguage, "the read after the last pick");
            return;
        }
        ++g_leg;
        Go(Step::Stage, "a pick's read");
        return;
    case Step::ToSettings:
        if (!BackTo(menu, D::kSettingsPage)) return;
        ScrollToModRow();
        Go(Step::ShotSettings, "the way back to Settings");
        return;
    case Step::ShotSettings:
        if (!Shooting("live-settings-ru")) Go(Step::ToMain, "the picture of Settings");
        return;
    case Step::ToMain:
        if (BackTo(menu, D::kMainPage)) Go(Step::ShotMenu, "the way back to the menu");
        return;
    case Step::ShotMenu:
        if (Shooting("live-menu-ru")) return;
        ++g_leg;
        Go(Step::Stage, "the picture of the menu");
        return;
    case Step::LeaveLanguage:
        if (BackTo(menu, D::kSettingsPage)) Go(Step::Apply, "the way back to Settings");
        return;
    case Step::Apply:
        if (D::Press(NS::DonorField(NS::DonorField(menu, L"umg_settings"), L"button_apply"), "the settings screen's Apply button"))
            Go(Step::Applied, "the Apply press");
        return;
    case Step::Applied: {
        const bool written = CF::ResolveEnum(CR::rows::ui_messages_connecting) == g_moved;
        if (!written && !(D::Handled() && Drained())) return;
        if (!written) {
            D::Finish(RV::Outcome::Fail, "Apply did not write the row moved before the pick");
            return;
        }
        CF::SetValue(CR::rows::ui_messages_connecting, g_original.c_str());
        D::Finish(RV::Outcome::Pass, "the menu, Settings and the server browser read ru, English, zh_CN and ru again; the "
                  "drop-down moved before the last pick stood through it and Apply wrote it");
        return;
    }
    }
}

// ---- the pause menu arm --------------------------------------------------------------------------------------------

enum class PStep { Ready, Escape, Button, OpenPage, PageUp, Back, Pick, Landed, Follow, ReadNow, LeaveLanguage, LeaveSettings,
                   Reopen, PageAgain, Shot };
PStep g_pstep = PStep::Ready;

void Go(PStep s, const char* where) {
    g_pstep = s;
    D::Progress(where);
}

bool ReadsButton() { return Reads(ButtonWord(PP::PlayersButton()), Wide(l10n::T(kPlayers)), "the pause menu's Players button"); }

bool ReadsCount() {
    char want[64];
    l10n::Fmt(want, sizeof(want), l10n::T(kOnePlayer), 1);
    const std::wstring have = PP::CountLine();
    if (have == Wide(want)) return true;
    D::Finish(RV::Outcome::Fail, "the Players page's count reads '%s', the catalogue in use says '%s'", Narrow(have).c_str(), want);
    return false;
}

void* PageBack() {
    PP::Parts parts;
    PP::PartsNow(parts);
    return parts.back;
}

// Back's word is written where the page is built and the count line at each open: a page kept from the old language reads
// the first wrong.
bool ReadsPage() { return Reads(ButtonWord(PageBack()), Wide(l10n::T(kBack)), "the Players page's Back button") && ReadsCount(); }

void TickPause() {
    if (g_pstep == PStep::Ready) {
        if (!PP::WatchesLive() || !Startable() || !D::CursorReady() || !PS::SendEscape()) return;
        Go(PStep::Escape, "the hosted world");
        return;
    }
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    if (!menu || !ui::pause_menu_state::IsPauseMenuOpen()) return;
    switch (g_pstep) {
    case PStep::Ready:
        return;
    case PStep::Escape:
        if (PP::PlayersButton()) Go(PStep::Button, "the pause menu");
        return;
    case PStep::Button:
        if (ReadsButton()) Go(PStep::OpenPage, "the read of the Players button");
        return;
    case PStep::OpenPage:
        if (D::Press(PP::PlayersButton(), "the Players button")) Go(PStep::PageUp, "the Players press");
        return;
    case PStep::PageUp:
        if (!PP::PageShownNow() || !ReadsPage()) return;
        Go(PStep::Back, "the read of the Players page");
        return;
    case PStep::Back:
        if (PP::PageShownNow()) {
            D::Press(PageBack(), "the Players page's Back button");
            return;
        }
        Go(PStep::Pick, "the way back from the Players page");
        return;
    case PStep::Pick:
        if (D::Pick(menu, "ru")) Go(PStep::Landed, "the slot's press");
        return;
    case PStep::Landed:
        if (D::Landed("ru")) Go(PStep::Follow, "the game's language change");
        return;
    case PStep::Follow:
        if (Drained()) Go(PStep::ReadNow, "the drain after the change");
        return;
    case PStep::ReadNow:
        if (!Follows("ru", "ru") || !ReadsButton()) return;
        Go(PStep::LeaveLanguage, "the read of the Players button");
        return;
    case PStep::LeaveLanguage:
        if (BackTo(menu, D::kSettingsPage)) Go(PStep::LeaveSettings, "the way back to Settings");
        return;
    case PStep::LeaveSettings:
        if (BackTo(menu, D::kMainPage)) Go(PStep::Reopen, "the way back to the pause menu");
        return;
    case PStep::Reopen:
        if (D::Press(PP::PlayersButton(), "the Players button")) Go(PStep::PageAgain, "the Players press");
        return;
    case PStep::PageAgain:
        if (!PP::PageShownNow() || !ReadsPage()) return;
        Go(PStep::Shot, "the read of the page built again");
        return;
    case PStep::Shot:
        if (Shooting("live-pause-ru")) return;
        D::Finish(RV::Outcome::Pass, "the pause menu's Players button and its page read ru after a pick in the pause menu");
        return;
    }
}

}  // namespace

void Tick(bool pause) {
    if (pause) {
        TickPause();
        return;
    }
    if (void* const menu = coop::dev::language_probe::MainMenu()) TickMenu(menu);
}

}  // namespace coop::dev::language_drill::live
