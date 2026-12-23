// coop/dev/language_drill.cpp -- see coop/dev/language_drill.h.

#include "coop/dev/language_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/language_probe.h"
#include "coop/dev/posted_click.h"
#include "coop/notice/hint_feed.h"
#include "coop/session/rig_verdict.h"
#include "l10n/l10n.h"
#include "ui/language_notice.h"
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
#include <fstream>
#include <iterator>
#include <optional>
#include <string>

namespace coop::dev::language_drill {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace GL = ue_wrap::game_language;
namespace HF = coop::hint_feed;
namespace LN = ui::language_notice;
namespace LP = coop::dev::language_probe;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace U  = ue_wrap::umg;

// The log tag and the verdict's: a bare "language" would count every line about a language as the drill speaking.
constexpr const char* kTag = "language-drill";
// The menu's boot and each later wait; a bound ends INVALID only.
constexpr uint64_t kReadyBoundMs = 240000, kBoundMs = 60000;
// ui_menu_C::switcher_widgets: the main page, the settings screen and the language menu (ui_settings' button_lang opens it).
constexpr int kMainPage = 0, kSettingsPage = 1, kLanguagePage = 7;

enum class Step { WaitMenu, PressSettings, SettingsShown, PressLanguage, PageShown, FindSlot, SlotInView, PressSlot, Effect, Line, Done };
enum class PStep { Aim, Down, Up };
// What a pick wants of the mod's line about a restart.
enum class Want { Nothing, Line, NoLine };

Step        g_step = Step::WaitMenu;
PStep       g_pstep = PStep::Aim;
uint64_t    g_stepMs = 0;
PC::Aim     g_aim;
std::string g_wantCatalogue;   // the catalogue the read wants in force, "" when it wants none named
std::string g_tag;             // the language to pick, "" for a read alone
Want        g_want = Want::Nothing;
std::string g_before;          // the game's language before the slot's press
uint32_t    g_saidBefore = 0;  // the mod's lines said, the newest hint row and the lines gone to chat, before the press
uint64_t    g_rowBefore = 0, g_chatBefore = 0;
ue_wrap::CachedObjRef g_slot;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The next press starts from a fresh aim: the one before is kept until here, for ClickHandled.
void GoPress(Step s) {
    PC::Forget(g_aim);
    g_pstep = PStep::Aim;
    Go(s);
}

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
    Go(Step::Done);
}

// The [Internationalization] section of the game's GameUserSettings.ini, its lines in one, or that there is none. False
// when the file cannot be read.
bool ReadIni(std::string& out) {
    const std::wstring saves = ue_wrap::save_browser::SaveGamesDir();   // <Saved>/SaveGames/
    if (saves.empty()) return false;
    const std::wstring path = saves + L"../Config/WindowsNoEditor/GameUserSettings.ini";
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

// A button pressed as a player presses it: the pointer on it, the press read, the release. True once the release of a press
// Slate took is posted; a button that cannot be pressed ends the drill here.
bool Press(void* button, const char* what) {
    switch (g_pstep) {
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
        return true;
    }
    return false;
}

// Whether the page a press was to open is the one shown. A click the game has handled without it is said at once.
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

std::string Narrow(const std::wstring& w) {
    std::string out;
    for (const wchar_t c : w) out.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    return out;
}

// The slot of g_tag among the language menu's slots, each of which holds its tag in `culture`.
void FindSlot(void* menu) {
    void* const list = NS::DonorField(NS::DonorField(menu, L"umg_langs"), L"scrBox_list");
    const int32_t n = list ? U::ChildCount(list) : 0;
    if (n <= 0) return;   // the slots are not built yet
    std::string tags;
    void* found = nullptr;
    for (int32_t i = 0; i < n; ++i) {
        void* const slot = U::ChildAt(list, i);
        if (!slot) continue;
        const int32_t off = R::FindPropertyOffset(R::ClassOf(slot), L"culture");
        const std::string tag = Narrow(ue_wrap::field_io::ReadFStringAt(slot, off));
        tags += " " + tag;
        if (tag == g_tag) found = slot;
    }
    UE_LOGI("%s: the language menu holds %d slots:%s", kTag, n, tags.c_str());
    if (!found) {
        Finish(RV::Outcome::Invalid, "the game's language menu holds no slot of '%s'", g_tag.c_str());
        return;
    }
    g_slot.Set(found);
    if (!U::ScrollWidgetIntoView(list, found)) {
        Finish(RV::Outcome::Invalid, "the language list did not take the request to show the slot of '%s'", g_tag.c_str());
        return;
    }
    Go(Step::SlotInView);
}

// Whether the slot's whole rect lies inside the list's.
bool SlotInView(void* menu, void* slot) {
    void* const list = NS::DonorField(NS::DonorField(menu, L"umg_langs"), L"scrBox_list");
    ue_wrap::FVector2D tl{}, sz{}, ltl{}, lsz{};
    if (!list || !U::WidgetScreenRect(slot, tl, sz) || !U::WidgetScreenRect(list, ltl, lsz) || sz.Y < 1.f) return false;
    return tl.Y >= ltl.Y - 1.f && tl.Y + sz.Y <= ltl.Y + lsz.Y + 1.f;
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
    std::string tag = rest.substr(5);
    const size_t colon = tag.find(':');
    if (colon != std::string::npos) {
        const std::string want = tag.substr(colon + 1);
        if (want == "line") g_want = Want::Line;
        else if (want == "noline") g_want = Want::NoLine;
        else return false;
        tag = tag.substr(0, colon);
    }
    g_tag = tag;
    return !g_tag.empty() || read;
}

// The pick has had all its effects: what they were, in the verdict.
void Picked() {
    std::string ini;
    if (!ReadIni(ini)) {
        Finish(RV::Outcome::Invalid, "GameUserSettings.ini could not be read after the pick");
        return;
    }
    const char* const line = g_want == Want::Line ? "in the hint feed" : g_want == Want::NoLine ? "none" : "not judged";
    Finish(RV::Outcome::Pass, "picked %s (language before: %s), line %s; %s; ini %s", g_tag.c_str(), g_before.c_str(), line,
           LP::Values().c_str(), ini.c_str());
}

// The game's own effect of the slot's press: its language reads another one, or the one picked once the click is handled.
void Effect() {
    const std::string now = GL::Current();
    const bool changed = now != g_before;
    if (!changed && !PC::ClickHandled(g_aim)) return;
    if (!changed && now != g_tag) {
        if (const char* lost = PC::LostClick())
            Finish(RV::Outcome::Invalid, "%s", lost);
        else
            Finish(RV::Outcome::Fail, "the click on the slot of '%s' was handled and the game's language stayed '%s'", g_tag.c_str(),
                   now.c_str());
        return;
    }
    const std::string values = LP::Values();
    UE_LOGI("%s: after the pick: %s", kTag, values.c_str());
    // The line is said by the click's own post observer, so once the click has had its effect the count is final.
    const uint32_t said = LN::SaidCount() - g_saidBefore;
    if (g_want == Want::NoLine) {
        if (!LN::Watching()) {
            Finish(RV::Outcome::Invalid, "the language slot's click is not watched, so no line proves nothing");
            return;
        }
        if (said) {
            Finish(RV::Outcome::Fail, "the pick of '%s' said the line about a restart, wanted none", g_tag.c_str());
            return;
        }
    } else if (g_want == Want::Line) {
        if (!said) {
            Finish(RV::Outcome::Fail, "the pick of '%s' said no line about a restart, wanted one", g_tag.c_str());
            return;
        }
        Go(Step::Line);
        return;
    }
    Picked();
}

// The said line has to stand in the game's hint feed: a row raised holding it, not a line of our chat.
void LineRow() {
    if (HF::CountEmitted(LN::Line(), g_rowBefore) > 0) {
        Picked();
        return;
    }
    if (HF::Read().toChat > g_chatBefore)
        Finish(RV::Outcome::Fail, "the line about a restart went to the chat, not the game's hint feed");
}

// The read at the menu, then the pick's presses when there is one.
void Begin(const std::string& arm) {
    const std::string values = LP::Values();
    UE_LOGI("%s: arm '%s' at the main menu: %s", kTag, arm.c_str(), values.c_str());
    if (!Parse(arm)) {
        Finish(RV::Outcome::Invalid, "language_drill is '%s': read[:<catalogue>][+pick:<tag>[:line|:noline]]", arm.c_str());
        return;
    }
    if (!g_wantCatalogue.empty()) {
        const std::string have = *l10n::ActiveLocale() ? l10n::ActiveLocale() : "none";
        if (have != g_wantCatalogue) {
            const std::string picks = have == "none" ? "no catalogue" : "the catalogue " + have;
            Finish(RV::Outcome::Fail, "the game's language '%s' picks %s, wanted %s", GL::Current().c_str(), picks.c_str(),
                   g_wantCatalogue.c_str());
            return;
        }
    }
    if (g_tag.empty()) {
        std::string ini;
        if (!ReadIni(ini))
            Finish(RV::Outcome::Invalid, "GameUserSettings.ini could not be read");
        else
            Finish(RV::Outcome::Pass, "%s; ini %s", values.c_str(), ini.c_str());
        return;
    }
    if (g_want == Want::Line && HF::PlaceNow(HF::Kind::HostNotice) != HF::Place::Popup) {
        Finish(RV::Outcome::Invalid, "the place of host notices is not popup, so no row of the hint feed comes: nothing to judge");
        return;
    }
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return;
    }
    GoPress(Step::PressSettings);
}

void Tick(const std::string& arm) {
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitMenu ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        Finish(RV::Outcome::Invalid, "timed out in step %d of arm '%s'", static_cast<int>(g_step), arm.c_str());
        return;
    }
    void* const menu = LP::MainMenu();
    if (!menu) return;

    switch (g_step) {
    case Step::WaitMenu: {
        const std::optional<int32_t> page = U::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets"));
        if (!page || *page != kMainPage || !NS::DonorField(menu, L"button_Settings")) return;
        Begin(arm);
        return;
    }
    case Step::PressSettings:
        if (Press(NS::DonorField(menu, L"button_Settings"), "the main menu's Settings button")) Go(Step::SettingsShown);
        return;
    case Step::SettingsShown:
        if (PageShown(menu, kSettingsPage, "the main menu's Settings button")) GoPress(Step::PressLanguage);
        return;
    case Step::PressLanguage:
        if (Press(NS::DonorField(NS::DonorField(menu, L"umg_settings"), L"button_lang"), "the settings screen's language button"))
            Go(Step::PageShown);
        return;
    case Step::PageShown:
        if (PageShown(menu, kLanguagePage, "the settings screen's language button")) Go(Step::FindSlot);
        return;
    case Step::FindSlot:
        FindSlot(menu);
        return;
    case Step::SlotInView: {
        void* const slot = g_slot.Get();
        if (!slot) {
            Finish(RV::Outcome::Invalid, "the slot of '%s' is gone", g_tag.c_str());
            return;
        }
        if (!SlotInView(menu, slot)) return;
        g_before = GL::Current();
        g_saidBefore = LN::SaidCount();
        g_rowBefore = HF::NewestSeq();
        g_chatBefore = HF::Read().toChat;
        GoPress(Step::PressSlot);
        return;
    }
    case Step::PressSlot: {
        void* const slot = g_slot.Get();
        if (!slot) {
            Finish(RV::Outcome::Invalid, "the slot of '%s' is gone", g_tag.c_str());
            return;
        }
        if (Press(NS::DonorField(slot, L"Button_90"), "the language's slot")) Go(Step::Effect);
        return;
    }
    case Step::Effect:
        Effect();
        return;
    case Step::Line:
        LineRow();
        return;
    case Step::Done:
        return;
    }
}

}  // namespace

void OnFrameTail() {
    static const std::string s_arm = CF::ResolveString(CR::rows::language_drill);
    if (s_arm.empty() || g_step == Step::Done) return;
    Tick(s_arm);
}

}  // namespace coop::dev::language_drill
