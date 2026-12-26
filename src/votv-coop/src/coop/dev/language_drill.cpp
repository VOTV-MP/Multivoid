// coop/dev/language_drill.cpp -- see coop/dev/language_drill.h. The arms' dispatch, the read and pick arms, and the steps
// shared with the live arm (language_drill_live.cpp): the verdict, the press and the pick in the game's menu.

#include "coop/dev/language_drill.h"

#include "language_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/language_probe.h"
#include "coop/dev/posted_click.h"
#include "l10n/l10n.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/game_language.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

namespace coop::dev::language_drill {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace GL = ue_wrap::game_language;
namespace LP = coop::dev::language_probe;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace U  = ue_wrap::umg;

using detail::kLanguagePage;
using detail::kMainPage;
using detail::kSettingsPage;
using detail::kTag;

// The menu's boot and each later wait; a bound ends INVALID only.
constexpr uint64_t kReadyBoundMs = 240000, kBoundMs = 60000;

enum class Step { WaitMenu, Pick, Effect, Done };
// One click: the aim, the press, the release, then the wait until the game has handled it.
enum class PStep { Aim, Down, Up, Posted };
// One pick: the way to the language menu, the slot brought into view and pressed.
enum class Reach { Start, Settings, SettingsShown, Language, LanguageShown, FindSlot, SlotInView, PressSlot };

Step        g_step = Step::WaitMenu;
PStep       g_pstep = PStep::Aim;
Reach       g_reach = Reach::Start;
uint64_t    g_progressMs = 0;
const char* g_where = nullptr;   // the last leg passed; null until the first
bool        g_hosting = false;
PC::Aim     g_aim;
std::string g_wantCatalogue;     // the catalogue the read wants in force, "" when it wants none named
std::string g_tag;               // the language to pick, "" for a read alone
std::string g_before;            // the game's language before the slot's press
ue_wrap::CachedObjRef g_slot;

std::string Narrow(const std::wstring& w) {
    std::string out;
    for (const wchar_t c : w) out.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    return out;
}

// The slot of `tag` among the language menu's slots, each of which holds its tag in `culture`.
bool FindSlot(void* menu, const std::string& tag) {
    void* const list = NS::DonorField(NS::DonorField(menu, L"umg_langs"), L"scrBox_list");
    const int32_t n = list ? U::ChildCount(list) : 0;
    if (n <= 0) return false;   // the slots are not built yet
    std::string tags;
    void* found = nullptr;
    for (int32_t i = 0; i < n; ++i) {
        void* const slot = U::ChildAt(list, i);
        if (!slot) continue;
        const int32_t off = R::FindPropertyOffset(R::ClassOf(slot), L"culture");
        const std::string have = Narrow(ue_wrap::field_io::ReadFStringAt(slot, off));
        tags += " " + have;
        if (have == tag) found = slot;
    }
    UE_LOGI("%s: the language menu holds %d slots:%s", kTag, n, tags.c_str());
    if (!found) {
        detail::Finish(RV::Outcome::Invalid, "the game's language menu holds no slot of '%s'", tag.c_str());
        return false;
    }
    g_slot.Set(found);
    if (!U::ScrollWidgetIntoView(list, found)) {
        detail::Finish(RV::Outcome::Invalid, "the language list did not take the request to show the slot of '%s'", tag.c_str());
        return false;
    }
    return true;
}

// Whether the slot's whole rect lies inside the list's.
bool SlotInView(void* menu, void* slot) {
    void* const list = NS::DonorField(NS::DonorField(menu, L"umg_langs"), L"scrBox_list");
    ue_wrap::FVector2D tl{}, sz{}, ltl{}, lsz{};
    if (!list || !U::WidgetScreenRect(slot, tl, sz) || !U::WidgetScreenRect(list, ltl, lsz) || sz.Y < 1.f) return false;
    return tl.Y >= ltl.Y - 1.f && tl.Y + sz.Y <= ltl.Y + lsz.Y + 1.f;
}

// The settings file this process writes: the one the engine's GameUserSettingsINI= switch names (the rig gives each
// install its own), else the one every install on the machine shares. Empty when the save folder is not known yet.
std::wstring SettingsFile() {
    constexpr const wchar_t* kSwitch = L"GameUserSettingsINI=";
    if (const wchar_t* at = ::wcsstr(::GetCommandLineW(), kSwitch)) {
        at += ::wcslen(kSwitch);
        const wchar_t stop = *at == L'"' ? L'"' : L' ';
        if (stop == L'"') ++at;
        const wchar_t* end = at;
        while (*end && *end != stop) ++end;
        if (end != at) return std::wstring(at, end);
    }
    const std::wstring saves = ue_wrap::save_browser::SaveGamesDir();   // <Saved>/SaveGames/
    return saves.empty() ? saves : saves + L"../Config/WindowsNoEditor/GameUserSettings.ini";
}

// The [Internationalization] section of that file, its lines in one, or that there is none. False when the file cannot
// be read.
bool ReadIni(std::string& out) {
    const std::wstring path = SettingsFile();
    if (path.empty()) return false;
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) return false;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // The engine writes UTF-16 when a value is not ASCII; the section's own values are tags.
    if (text.size() >= 2 && static_cast<unsigned char>(text[0]) == 0xFF && static_cast<unsigned char>(text[1]) == 0xFE) {
        std::string narrow;
        for (size_t i = 2; i + 1 < text.size(); i += 2)
            narrow.push_back(text[i + 1] == 0 && static_cast<unsigned char>(text[i]) < 0x80 ? text[i] : '?');
        text.swap(narrow);
    }
    out = "[Internationalization]";
    bool inSection = false, found = false;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.front() == '[') {
            inSection = line == "[Internationalization]";
            found = found || inSection;
        } else if (inSection && !line.empty()) {
            out += " " + line;
        }
    }
    if (!found) out = "no [Internationalization] section";
    UE_LOGI("%s: %ls: %s", kTag, path.c_str(), out.c_str());
    return true;
}

// The arm's text into what it wants. False for a text that is none of the drill's. A read and a pick are joined by '+': the
// rig's --config splits a value at a comma.
bool Parse(const std::string& arm) {
    std::string rest = arm;
    bool read = false;
    if (rest.rfind("read", 0) == 0) {
        const size_t plus = rest.find('+');
        const std::string part = rest.substr(0, plus);
        if (part.size() > 4) {
            if (part[4] != ':' || part.size() == 5) return false;
            g_wantCatalogue = part.substr(5);
        }
        read = true;
        if (plus == std::string::npos) return true;
        rest = rest.substr(plus + 1);
    }
    if (rest.rfind("pick:", 0) != 0) return false;
    g_tag = rest.substr(5);
    return !g_tag.empty() || read;
}

// The pick has had all its effects: what they were, in the verdict.
void Picked() {
    const std::string values = LP::Values();
    UE_LOGI("%s: after the pick: %s", kTag, values.c_str());
    std::string ini;
    if (!ReadIni(ini)) {
        detail::Finish(RV::Outcome::Invalid, "the game's settings file could not be read after the pick");
        return;
    }
    detail::Finish(RV::Outcome::Pass, "picked %s (language before: %s); %s; ini %s", g_tag.c_str(), g_before.c_str(),
                   values.c_str(), ini.c_str());
}

// The read at the menu, then the pick's presses when there is one.
void Begin(const std::string& arm) {
    const std::string values = LP::Values();
    UE_LOGI("%s: arm '%s' at the main menu: %s", kTag, arm.c_str(), values.c_str());
    if (!Parse(arm)) {
        detail::Finish(RV::Outcome::Invalid, "language_drill is '%s': read[:<catalogue>][+pick:<tag>], live or live:pause",
                       arm.c_str());
        return;
    }
    if (!g_wantCatalogue.empty()) {
        const std::string have = *l10n::ActiveLocale() ? l10n::ActiveLocale() : "none";
        if (have != g_wantCatalogue) {
            const std::string picks = have == "none" ? "no catalogue" : "the catalogue " + have;
            detail::Finish(RV::Outcome::Fail, "the game's language '%s' picks %s, wanted %s", GL::Current().c_str(),
                           picks.c_str(), g_wantCatalogue.c_str());
            return;
        }
    }
    if (g_tag.empty()) {
        std::string ini;
        if (!ReadIni(ini))
            detail::Finish(RV::Outcome::Invalid, "the game's settings file could not be read");
        else
            detail::Finish(RV::Outcome::Pass, "%s; ini %s", values.c_str(), ini.c_str());
        return;
    }
    if (!detail::CursorReady()) return;
    g_step = Step::Pick;
    detail::Progress("the read at the menu");
}

// The read and pick arms, which run at the main menu.
void TickReadPick(const std::string& arm) {
    void* const menu = LP::MainMenu();
    if (!menu) return;
    switch (g_step) {
    case Step::WaitMenu: {
        const std::optional<int32_t> page = U::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets"));
        if (!page || *page != kMainPage || !NS::DonorField(menu, L"button_Settings")) return;
        Begin(arm);
        return;
    }
    case Step::Pick:
        if (!detail::Pick(menu, g_tag)) return;
        g_step = Step::Effect;
        detail::Progress("the slot's press");
        return;
    case Step::Effect:
        if (detail::Landed(g_tag)) Picked();
        return;
    case Step::Done:
        return;
    }
}

void Tick(const std::string& arm) {
    if (g_progressMs == 0) g_progressMs = ::GetTickCount64();
    if (::GetTickCount64() - g_progressMs > (g_where ? kBoundMs : kReadyBoundMs)) {
        detail::Finish(RV::Outcome::Invalid, "timed out in arm '%s' after %s", arm.c_str(), g_where ? g_where : "the boot");
        return;
    }
    if (arm == "live") {
        live::Tick(false);
    } else if (arm == "live:pause") {
        if (g_hosting) live::Tick(true);
    } else {
        TickReadPick(arm);
    }
}

}  // namespace

namespace detail {

void Finish(RV::Outcome o, const char* fmt, ...) {
    char what[380];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    ui::native_pointer::Release();
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s %s", kTag, word, what);
    RV::Say(kTag, o, "%s", what);
    g_step = Step::Done;
}

void Progress(const char* where) {
    g_where = where;
    g_progressMs = ::GetTickCount64();
}

bool CursorReady() {
    coop::dev::drill_cursor::EnsureInstalled();
    if (coop::dev::drill_cursor::Installed()) return true;
    Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
    return false;
}

bool Press(void* button, const char* what) {
    switch (g_pstep) {
    case PStep::Posted:
        if (!PC::ClickHandled(g_aim)) return false;   // the click before is still on its way
        PC::Forget(g_aim);
        g_pstep = PStep::Aim;
        return false;
    case PStep::Aim:
        switch (PC::AimAtWidget(g_aim, button)) {
        case PC::Aimed::Wait:     return false;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return false;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, "%s: %s", what, PC::kCoveredText); return false;
        case PC::Aimed::On:       g_pstep = PStep::Down; return false;
        }
        return false;
    case PStep::Down:
        switch (PC::PostDown(g_aim, button)) {
        case PC::Pressed::Sent:     g_pstep = PStep::Up; return false;
        case PC::Pressed::Moved:    g_pstep = PStep::Aim; return false;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return false;
        }
        return false;
    case PStep::Up:
        switch (PC::AwaitPress(g_aim, button, what)) {
        case PC::Landing::Wait:   return false;
        case PC::Landing::Lost:   g_pstep = PStep::Aim; return false;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, "%s: %s", what, PC::kNeverPressedText); return false;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return false;
        }
        g_pstep = PStep::Posted;
        return true;
    }
    return false;
}

bool Handled() { return PC::ClickHandled(g_aim); }

bool PageShown(void* menu, int want, const char* what) {
    const std::optional<int32_t> page = U::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets"));
    if (page && *page == want) return true;
    if (!PC::ClickHandled(g_aim)) return false;
    if (const char* lost = PC::LostClick())
        Finish(RV::Outcome::Invalid, "%s", lost);
    else
        Finish(RV::Outcome::Fail, "the click on %s did not open page %d (the menu reads %d)", what, want, page ? *page : -1);
    return false;
}

bool Pick(void* menu, const std::string& tag) {
    switch (g_reach) {
    case Reach::Start: {
        const std::optional<int32_t> page = U::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets"));
        if (!page) return false;
        g_reach = *page == kLanguagePage ? Reach::FindSlot : *page == kSettingsPage ? Reach::Language : Reach::Settings;
        return false;
    }
    case Reach::Settings:
        if (Press(NS::DonorField(menu, L"button_Settings"), "the menu's Settings button")) g_reach = Reach::SettingsShown;
        return false;
    case Reach::SettingsShown:
        if (PageShown(menu, kSettingsPage, "the menu's Settings button")) g_reach = Reach::Language;
        return false;
    case Reach::Language:
        if (Press(NS::DonorField(NS::DonorField(menu, L"umg_settings"), L"button_lang"), "the settings screen's language button"))
            g_reach = Reach::LanguageShown;
        return false;
    case Reach::LanguageShown:
        if (PageShown(menu, kLanguagePage, "the settings screen's language button")) g_reach = Reach::FindSlot;
        return false;
    case Reach::FindSlot:
        if (FindSlot(menu, tag)) g_reach = Reach::SlotInView;
        return false;
    case Reach::SlotInView:
    case Reach::PressSlot: {
        void* const slot = g_slot.Get();
        if (!slot) {
            Finish(RV::Outcome::Invalid, "the slot of '%s' is gone", tag.c_str());
            return false;
        }
        if (g_reach == Reach::SlotInView) {
            if (!SlotInView(menu, slot)) return false;
            g_before = GL::Current();
            g_reach = Reach::PressSlot;
            return false;
        }
        if (!Press(NS::DonorField(slot, L"Button_90"), "the language's slot")) return false;
        g_reach = Reach::Start;
        return true;
    }
    }
    return false;
}

bool Landed(const std::string& tag) {
    const std::string now = GL::Current();
    if (now == g_before && !PC::ClickHandled(g_aim)) return false;
    if (now == tag) return true;
    if (const char* lost = PC::LostClick())
        Finish(RV::Outcome::Invalid, "%s", lost);
    else
        Finish(RV::Outcome::Fail, "the click on the slot of '%s' left the game's language '%s'", tag.c_str(), now.c_str());
    return false;
}

}  // namespace detail

void OnFrameTail() {
    static const std::string s_arm = CF::ResolveString(CR::rows::language_drill);
    if (s_arm.empty() || g_step == Step::Done) return;
    Tick(s_arm);
}

void OnMilestone(const char* milestone) {
    if (std::strcmp(milestone, "hosting") == 0) g_hosting = true;
}

}  // namespace coop::dev::language_drill
