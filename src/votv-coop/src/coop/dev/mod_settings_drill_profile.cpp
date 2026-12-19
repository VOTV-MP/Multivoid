// coop/dev/mod_settings_drill_profile.cpp -- the mod-settings drill's profile arm: at the main menu the drill presses Settings, folds
// and opens the Profile area again with posted clicks on its header (the section must follow the area's own event; FAIL when it does
// not), waits for the skin pictures of the section to be baked and checks each one's file, opens the skin list with a posted click
// and picks another skin, picks a name colour from the combo, presses Apply and judges that the local body wears the pick, the ini
// holds it and the name colour row reads the colour; types a preset's hex into the exact row (the combo selects the preset) and
// applies it, types an invalid colour and judges Apply refused it, presses Reset and judges the skin and colour stayed; then picks
// a skin and types another colour, presses Back and judges that nothing was written.
// Run line (mp.py): `menudrill --config mod_settings_drill=profile --config drill_cursor=1 --verdict-tag mod-settings-profile`;
// its red adds mod_settings_profile_red=1 (the skin row's writer asks the local body for nothing) and must end FAIL "Apply asked the
// local body for no skin". Says `rig: SHOT settings-profile` and `rig: SHOT settings-skin-list`. See coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/session/rig_verdict.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/skin_thumbs.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::profile {
namespace {

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace GW = coop::dev::game_window;
namespace ST = ui::skin_thumbs;
namespace LB = coop::local_body;
namespace calls = ui::mod_settings::calls;

constexpr const char* kVerdictTag = "mod-settings-profile";

// Every wait is bounded from the step's own start and ends INVALID naming what it waited for; the first waits for the main menu, which
// is a boot's worth. The bake is bounded by its progress: it says INVALID when no picture was finished for this long.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;
constexpr uint64_t kBakeStallMs = 30000;
constexpr uint64_t kButtonBoundMs = 3000;
// How long a section or the open list is held still for its picture; decides no verdict.
constexpr uint64_t kShotHoldMs = 3000;

constexpr const wchar_t* kSettingsButton = L"button_Settings";
constexpr const wchar_t* kApplyButton = L"button_apply";
constexpr const wchar_t* kBackButton = L"button_exit";
constexpr const wchar_t* kResetButton = L"button_reset";

// The colour the name colour row is seeded to, so that the combo's first row (Default) is a change.
constexpr const char* kSeedColour = "#FF8900";
// What the exact row is typed: a preset's hex (the combo must select Cyan), a text that is no colour (Apply must refuse it), and a
// preset that is staged and never applied (Back must drop it).
constexpr const wchar_t* kGoodHex = L"#3FE0FF";
constexpr const wchar_t* kBadHex = L"#12345G";
constexpr const wchar_t* kStageHex = L"#FF4A4A";
constexpr const char* kGoodPreset = "3FE0FF";
constexpr const char* kStagePreset = "FF4A4A";

enum class Press {
    Settings, Collapse, Expand, SkinOpen, SkinRow, ColourOpen, ColourRow, Apply, TypeGood, ApplyGood, TypeBad, ApplyBad, Reset, SkinOpenAgain,
    SkinRowAgain, TypeStage, Back
};
enum class Step { WaitReady, WaitBake, Shot, Aim, Down, Up, Effect, Typing, Committed, WaitSkin, Done };

bool IsTyping(Press p) { return p == Press::TypeGood || p == Press::TypeBad || p == Press::TypeStage; }

const wchar_t* TypedFor(Press p) { return p == Press::TypeGood ? kGoodHex : p == Press::TypeBad ? kBadHex : kStageHex; }

const char* PressName(Press p) {
    switch (p) {
    case Press::Settings:      return "the main menu's Settings button";
    case Press::Collapse:
    case Press::Expand:        return "the Profile section's header";
    case Press::SkinOpen:
    case Press::SkinOpenAgain: return "the skin row's button";
    case Press::SkinRow:
    case Press::SkinRowAgain:  return "a row of the skin list";
    case Press::ColourOpen:    return "the name colour combo";
    case Press::ColourRow:     return "the name colour combo's first row";
    case Press::Apply: case Press::ApplyGood: case Press::ApplyBad:      return "the settings screen's Apply button";
    case Press::TypeGood: case Press::TypeBad: case Press::TypeStage:    return "the exact name colour row";
    case Press::Reset:         return "the settings screen's Reset button";
    case Press::Back:          return "the settings screen's Back button";
    }
    return "?";
}

const char* StepWaits(Step s, Press p) {
    switch (s) {
    case Step::WaitReady: return "the main menu, its settings screen and the watches to be up";
    case Step::WaitBake:  return "every usable skin's picture to be baked";
    case Step::Shot:      return "the Profile section to be scrolled into view and held for its picture";
    case Step::Aim:       return "the target to be laid out inside its view and the posted pointer to be on it";
    case Step::Down:      return "the button-down message to be posted";
    case Step::Up:        return "the button to read pressed, and the button-up message to be posted";
    case Step::Typing:    return "the typed characters to reach the exact name colour row";
    case Step::Committed: return "the exact row's change handler to fire after the typed text was committed";
    case Step::WaitSkin:  return "the local body to wear the picked skin and the ini to hold it";
    case Step::Done:      return "nothing";
    case Step::Effect:
        switch (p) {
        case Press::Settings:      return "the settings screen to be shown and given the sections";
        case Press::Collapse:      return "the Profile area to fold under the press on its header";
        case Press::Expand:        return "the Profile area to open again under the press on its header";
        case Press::SkinOpen:
        case Press::SkinOpenAgain: return "the skin list to open under the skin row";
        case Press::SkinRow:
        case Press::SkinRowAgain:  return "the skin row's change handler to fire after the press on the list's row";
        case Press::ColourOpen:    return "the combo's list to open under the press";
        case Press::ColourRow:     return "the name colour row's change handler to fire after the press";
        case Press::Apply: case Press::ApplyGood: case Press::ApplyBad:   return "the settings screen's Apply handler to fire after the press";
        case Press::TypeGood: case Press::TypeBad: case Press::TypeStage: return "the exact name colour row to take the keyboard focus";
        case Press::Reset:         return "the settings screen's Reset handler to fire after the press";
        case Press::Back:          return "the settings screen's Back handler to fire after the press";
        }
    }
    return "?";
}

// Game thread only: OnFrameTail is the pump's.
Step        g_step = Step::WaitReady;
Press       g_press = Press::Settings;
uint64_t    g_stepMs = 0;
uint64_t    g_holdUntil = 0;
uint64_t    g_progressMs = 0;          // the bake's last progress
size_t      g_lastPending = SIZE_MAX;
size_t      g_lastUnknown = SIZE_MAX;
PC::Aim     g_aim;
bool        g_scrolled = false;
bool        g_classChecked = false;
bool        g_foldSeen = false;        // the area was seen to change under a header press: the tick reads it one frame later
bool        g_shotScrolled = false;
bool        g_sawBuilt = false;        // the sections stood in a screen: from then on their going is INVALID
void*       g_target = nullptr;        // the widget of this press, null for a press on the combo's open list
size_t      g_pickRow = 0;             // the list row this skin pick presses
std::string g_pick;                    // the skin it picks
std::string g_applied;                 // the skin Apply was given
std::string g_origColour;              // the name colour row as the config held it
std::string g_colourSet;               // the name colour row after Apply took the typed preset
std::vector<std::string> g_usable;     // the usable skins the bake was judged on
MS::Counts  g_before;
uint32_t    g_skinWritesAtApply = 0;
ue_wrap::CachedObjRef g_menu;
std::vector<MS::SavedValue> g_saved;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The verdict, said at once and once, with the install as the drill found it.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    MS::DevSkipSkinWrite(false);
    if (!g_saved.empty()) {
        MS::Restore(g_saved);
        g_saved.clear();
        // The exact row is written back as the config held it, so an unset colour is not left as an explicit white.
        const CR::Row* row = CR::rows::nick_color.row;
        if (g_origColour == (row->defS ? row->defS : "")) CF::ResetValue(CR::rows::nick_color);
        else CF::SetValue(CR::rows::nick_color, g_origColour.c_str());
    }
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: profile: VERDICT %s %s%s%s", kTag, kVerdictTag, word, what[0] ? " " : "", what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

// The widget a press aims at, null while it is not there to be read (or for the press on the combo's open list, which has none).
void* TargetOf(Press p) {
    switch (p) {
    case Press::Settings:      return NS::DonorField(g_menu.Get(), kSettingsButton);
    case Press::Collapse:
    case Press::Expand:        return MS::ProfileHeader();
    case Press::SkinOpen:
    case Press::SkinOpenAgain: return MS::Control(CR::rows::player_skin.row);
    case Press::SkinRow:
    case Press::SkinRowAgain:  return MS::SkinListButton(g_pickRow);
    case Press::ColourOpen:
    case Press::ColourRow:     return MS::Control(CR::rows::nick_color.row);
    case Press::Apply: case Press::ApplyGood: case Press::ApplyBad:   return NS::DonorField(MS::Screen(), kApplyButton);
    case Press::TypeGood: case Press::TypeBad: case Press::TypeStage: return MS::Control(CR::rows::nick_color.row, 1);
    case Press::Reset:         return NS::DonorField(MS::Screen(), kResetButton);
    case Press::Back:          return NS::DonorField(MS::Screen(), kBackButton);
    }
    return nullptr;
}

bool NeedsScroll(Press p) {
    return p == Press::Collapse || p == Press::Expand || p == Press::SkinOpen || p == Press::SkinOpenAgain || p == Press::ColourOpen ||
           IsTyping(p);
}

void Next(Press p) {
    g_press = p;
    g_foldSeen = false;
    g_scrolled = false;
    g_classChecked = false;
    g_target = nullptr;
    PC::Forget(g_aim);
    // The exact row is emptied by a call (which raises no handler), so what the press leads to typing is the whole value.
    if (IsTyping(p)) calls::SetText(MS::Control(CR::rows::nick_color.row, 1), L"EditableTextBox", L"SetText", L"InText", L"");
    Go(Step::Aim);
}

// The press of a button was given its frames to fire the handler: true when the event counter moved, else INVALID once the bound
// passed (a posted click completes only while Slate reads the button hovered, which the drill cursor gives).
bool Fired(uint32_t now, uint32_t before, const char* button) {
    if (now != before) return true;
    if (::GetTickCount64() - g_stepMs > kButtonBoundMs)
        FinishF(RV::Outcome::Invalid, "%s needs the drill cursor (Slate hover): the press was posted on the button's centre and its "
                                      "handler did not fire", button);
    return false;
}

// The skins the catalog offers and the engine can wear, in the catalog's order.
std::vector<std::string> UsableSkins() {
    std::vector<std::string> out;
    for (const coop::skins::SkinEntry& e : coop::skins::Entries())
        if (coop::skins::UsabilityOf(e.name) == coop::skins::Usable::Yes) out.push_back(e.name);
    return out;
}

// What the engine has said of the catalog's skins, and how many the baker has been asked about (any state but Unknown).
struct Verdicts {
    size_t unknown = 0, yes = 0, no = 0, asked = 0;
};

Verdicts CountVerdicts() {
    Verdicts v;
    for (const coop::skins::SkinEntry& e : coop::skins::Entries()) {
        switch (coop::skins::UsabilityOf(e.name)) {
        case coop::skins::Usable::Unknown: ++v.unknown; break;
        case coop::skins::Usable::Yes:     ++v.yes; break;
        case coop::skins::Usable::No:      ++v.no; break;
        }
        if (ST::StateOf(e.name) != ST::State::Unknown) ++v.asked;
    }
    return v;
}

// The bake's stall, said with what could cause it: whether the section reads as on screen (the only time it asks for verdicts and
// pictures), the verdict counts, and how many names the baker was ever asked about.
void SayBakeCause(const char* what, const Verdicts& v, size_t pending) {
    FinishF(RV::Outcome::Invalid,
            "%s: the section reads %s on screen; verdicts Unknown %zu, Yes %zu, No %zu; "
            "the baker was %s (%zu names asked, %zu pictures pending)",
            what, MS::ProfileShown() ? "as" : "as NOT", v.unknown, v.yes, v.no,
            v.asked ? "asked with a non-empty list" : "NEVER asked", v.asked, pending);
}

// The catalog's verdicts are in, every usable skin's picture is Ready or Failed and nothing is queued. False while it is not.
bool BakeSettled() {
    for (const coop::skins::SkinEntry& e : coop::skins::Entries())
        if (coop::skins::UsabilityOf(e.name) == coop::skins::Usable::Unknown) return false;
    const std::vector<std::string> usable = UsableSkins();
    if (usable.empty()) return false;
    for (const std::string& n : usable) {
        const ST::State st = ST::StateOf(n);
        if (st != ST::State::Ready && st != ST::State::Failed) return false;
    }
    return ST::Pending() == 0;
}

// The bake's end, judged: each usable skin's picture file exists.
void JudgeBake() {
    g_usable = UsableSkins();
    for (const std::string& n : g_usable) {
        std::error_code ec;
        if (ST::StateOf(n) != ST::State::Ready || !std::filesystem::exists(ST::PathOf(n), ec)) {
            FinishF(RV::Outcome::Fail, "the picture of the usable skin %s was not baked: its file is missing", n.c_str());
            return;
        }
    }
    if (g_usable.size() < 2) {
        FinishF(RV::Outcome::Invalid, "the catalog offers %zu usable skin: a pick needs two", g_usable.size());
        return;
    }
    UE_LOGI("%s: profile: the %zu usable skins each have their picture file", kTag, g_usable.size());
    g_shotScrolled = false;
    Go(Step::Shot);
}

// The Profile section scrolled into view, the line the runner captures the window on, and a hold with nothing posted.
void ShotStep() {
    void* first = MS::Control(CR::rows::net_nick.row);
    if (!g_shotScrolled) {
        g_shotScrolled = U::ScrollWidgetIntoView(MS::Scroll(), first);
        if (!g_shotScrolled) Finish(RV::Outcome::Invalid, "the scroll box did not take the request to show the Profile section");
        return;
    }
    if (g_holdUntil == 0) {
        if (!InView(MS::Scroll(), first)) return;
        UE_LOGI("rig: SHOT settings-profile");
        g_holdUntil = ::GetTickCount64() + kShotHoldMs;
        return;
    }
    if (::GetTickCount64() < g_holdUntil) return;
    g_holdUntil = 0;
    Next(Press::SkinOpen);
}

// The list row beside the skin the row shows: the pick. The list opens scrolled to the shown skin's row, so its neighbour (the one
// above, or the one below for the first row) is in view too.
bool ChoosePick() {
    std::string shown;
    if (!MS::WidgetValue(CR::rows::player_skin.row, shown)) {
        Finish(RV::Outcome::Invalid, "the skin row's widget could not be read");
        return false;
    }
    const size_t rows = MS::SkinListRows();
    size_t current = rows;
    for (size_t i = 0; i < rows; ++i)
        if (MS::SkinListName(i) == shown) current = i;
    if (rows < 2) {
        Finish(RV::Outcome::Invalid, "the skin list holds no skin but the one the row shows");
        return false;
    }
    g_pickRow = current >= rows ? 0 : current > 0 ? current - 1 : 1;
    g_pick = MS::SkinListName(g_pickRow);
    return true;
}

// What a pick of the skin list must have left: the skin row's handler fired, its widget holds the pick and so does the stage.
void JudgeSkinPick() {
    const MS::Counts seen = MS::Seen();
    if (seen.lastChanged != CR::rows::player_skin.row) {
        FinishF(RV::Outcome::Invalid, "the %s row's handler fired after the skin list's row was pressed, not the skin row's",
                seen.lastChanged ? seen.lastChanged->key : "?");
        return;
    }
    std::string widget, staged;
    if (!MS::WidgetValue(CR::rows::player_skin.row, widget)) {
        Finish(RV::Outcome::Invalid, "the skin row's widget could not be read after the pick");
        return;
    }
    if (widget != g_pick || !MS::Staged(CR::rows::player_skin.row, staged) || staged != g_pick) {
        FinishF(RV::Outcome::Fail, "after the pick of %s the skin row's widget holds '%s' and the stage holds '%s'", g_pick.c_str(),
                widget.c_str(), MS::Staged(CR::rows::player_skin.row, staged) ? staged.c_str() : "nothing");
        return;
    }
    UE_LOGI("%s: profile: the skin row changed to '%s' and staged it", kTag, g_pick.c_str());
}

// What the pick of a name colour preset must have left: the combo shows Default and its pair, the exact text row, holds "" both
// on the widget and in the stage.
void JudgeColourPick() {
    const MS::Counts seen = MS::Seen();
    if (seen.lastChanged != CR::rows::nick_color.row) {
        FinishF(RV::Outcome::Invalid, "the %s row's handler fired after the combo's row was pressed, not the name colour's",
                seen.lastChanged ? seen.lastChanged->key : "?");
        return;
    }
    std::string combo, text, staged;
    if (!MS::WidgetValue(CR::rows::nick_color.row, combo) || !MS::WidgetValue(CR::rows::nick_color.row, text, 1)) {
        Finish(RV::Outcome::Invalid, "the name colour widgets could not be read after the pick");
        return;
    }
    if (combo != "default" || !text.empty() || !MS::Staged(CR::rows::nick_color.row, staged, 1) || !staged.empty()) {
        FinishF(RV::Outcome::Fail, "after the pick of Default the combo shows '%s', the exact row shows '%s' and stages '%s'",
                combo.c_str(), text.c_str(), MS::Staged(CR::rows::nick_color.row, staged, 1) ? staged.c_str() : "nothing");
        return;
    }
    UE_LOGI("%s: profile: the name colour combo changed to Default; the exact row followed", kTag);
}

// Apply's end: the skin row asked the local body, the name colour row holds the colour, the game's own settings stayed as they were.
// False while the verdict is decided.
bool JudgeApply() {
    if (MS::Seen().skinWrites == g_before.skinWrites) {
        FinishF(RV::Outcome::Fail, "Apply asked the local body for no skin: the skin row showed %s", g_pick.c_str());
        return false;
    }
    const std::string colour = CF::ResolveString(CR::rows::nick_color);
    if (!colour.empty()) {
        FinishF(RV::Outcome::Fail, "after Apply the name colour row holds '%s', wanted the surfaces' own colours ('')", colour.c_str());
        return false;
    }
    std::string where;
    const Snap snap = game::Compare(MS::Screen(), "apply", where);
    if (snap == Snap::Unread) {
        Finish(RV::Outcome::Invalid, "the game's settings could not be read at Apply");
        return false;
    }
    if (snap == Snap::Changed) {
        FinishF(RV::Outcome::Fail, "the game's settings CHANGED at %s by Apply", where.c_str());
        return false;
    }
    g_skinWritesAtApply = MS::Seen().skinWrites;
    g_colourSet = colour;
    return true;
}

// What a typed text must have left once committed: the row's handler fired, the combo shows the preset the text names (the one it
// showed when the text is no colour), the exact row shows the text and stages it.
void JudgeTyped() {
    const MS::Counts seen = MS::Seen();
    if (seen.lastChanged != CR::rows::nick_color.row) {
        FinishF(RV::Outcome::Invalid, "the %s row's handler fired after the exact name colour was typed, not the name colour's",
                seen.lastChanged ? seen.lastChanged->key : "?");
        return;
    }
    std::string combo, text, staged;
    if (!MS::WidgetValue(CR::rows::nick_color.row, combo) || !MS::WidgetValue(CR::rows::nick_color.row, text, 1)) {
        Finish(RV::Outcome::Invalid, "the name colour widgets could not be read after the typing");
        return;
    }
    const std::string typed = calls::Narrow(TypedFor(g_press));
    const char* wantCombo = g_press == Press::TypeStage ? kStagePreset : kGoodPreset;
    const bool has = MS::Staged(CR::rows::nick_color.row, staged, 1);
    if (combo != wantCombo || text != typed || !has || staged != typed) {
        FinishF(RV::Outcome::Fail, "after typing %s the combo shows '%s' (wanted '%s'), the exact row shows '%s' and stages '%s'",
                typed.c_str(), combo.c_str(), wantCombo, text.c_str(), has ? staged.c_str() : "nothing");
        return;
    }
    UE_LOGI("%s: profile: typed %s: the combo shows %s and the exact row staged the text", kTag, typed.c_str(), combo.c_str());
}

// What an Apply of a typed colour must have left: the good one is in the config row and the exact row shows it; the invalid one was
// refused, the row and the exact row hold the colour of the Apply before.
void JudgeColourApply() {
    const std::string colour = CF::ResolveString(CR::rows::nick_color);
    std::string text;
    if (!MS::WidgetValue(CR::rows::nick_color.row, text, 1)) {
        Finish(RV::Outcome::Invalid, "the exact name colour widget could not be read after Apply");
        return;
    }
    const std::string good = calls::Narrow(kGoodHex);
    const bool wrote = g_press == Press::ApplyGood;
    if ((wrote ? colour.empty() || colour == g_colourSet : colour != g_colourSet) || text != good) {
        FinishF(RV::Outcome::Fail, "after Apply of the %s colour the config row holds '%s' (it held '%s') and the exact row shows '%s'",
                wrote ? "typed" : "invalid", colour.c_str(), g_colourSet.c_str(), text.c_str());
        return;
    }
    g_colourSet = colour;
}

// What Reset must have left: the game's Reset asks nothing of the skin and the colour, which are the player's.
void JudgeReset() {
    if (LB::LocalSkinNameCopy() != g_applied || coop::config::ReadPlayerSkin() != g_applied ||
        CF::ResolveString(CR::rows::nick_color) != g_colourSet) {
        FinishF(RV::Outcome::Fail, "Reset changed what the player chose: the local body wears '%s' (Apply set %s), the colour row holds '%s' "
                "(Apply set '%s')", LB::LocalSkinNameCopy().c_str(), g_applied.c_str(), CF::ResolveString(CR::rows::nick_color).c_str(),
                g_colourSet.c_str());
    }
}

// Back's end, decided at the Back event: nothing was asked of the local body, the ini holds the skin and the colour Apply wrote.
void JudgeBack() {
    if (MS::Seen().skinWrites != g_skinWritesAtApply || LB::LocalSkinNameCopy() != g_applied || coop::config::ReadPlayerSkin() != g_applied ||
        CF::ResolveString(CR::rows::nick_color) != g_colourSet) {
        FinishF(RV::Outcome::Fail,
                "Back left a change: the local body wears '%s' and the ini holds '%s', Apply had set %s; the colour row holds '%s', Apply had "
                "set '%s'", LB::LocalSkinNameCopy().c_str(), coop::config::ReadPlayerSkin().c_str(), g_applied.c_str(),
                CF::ResolveString(CR::rows::nick_color).c_str(), g_colourSet.c_str());
        return;
    }
    Finish(RV::Outcome::Pass,
           "the Profile area folded and opened again by its header and the section followed by the area's event; "
           "the skin pictures of every usable skin were baked and kept; the skin list opened under the row with a posted click and a "
           "pick staged; a name colour preset staged its exact row; Apply made the local body wear the skin and the ini hold it, set "
           "the name colour and left the game's settings as they were; a typed preset selected its combo row and Apply wrote it; an "
           "invalid colour was refused at Apply; Reset kept the skin and the colour; Back after another pick and a typed colour "
           "wrote nothing");
}

// The press landed: what it must have led to.
void Effect() {
    const MS::Counts seen = MS::Seen();
    switch (g_press) {
    case Press::Settings: {
        if (!MS::Built() || seen.fill == g_before.fill) return;
        g_sawBuilt = true;
        g_saved = MS::Snapshot();
        g_origColour = CF::ResolveString(CR::rows::nick_color);
        MS::Restore({{CR::rows::nick_color.row, kSeedColour}});
        game::Baseline(MS::Screen());
        if (!MS::ProfileAreaExpanded()) {
            Finish(RV::Outcome::Invalid, "the Profile area was built folded: its header press would open it, not fold it");
            return;
        }
        Next(Press::Collapse);
        return;
    }
    case Press::Collapse:
    case Press::Expand: {
        // A player's press on the header: the area changes its own state, and the section must follow by the area's event alone.
        const bool open = g_press == Press::Expand;
        if (MS::ProfileAreaExpanded() != open) return;
        if (!g_foldSeen) {
            g_foldSeen = true;
            return;
        }
        if (MS::ProfileShown() != open) {
            FinishF(RV::Outcome::Fail, "the Profile area %s but the section still reads as %son screen: its OnExpansionChanged was %s",
                    open ? "opened again" : "folded", open ? "NOT " : "",
                    MS::ProfileExpansionBound() ? "bound and never reached the section" : "not bound (the bind was refused)");
            return;
        }
        if (!open) {
            Next(Press::Expand);
            return;
        }
        // The pictures are baked from here, with the section on screen again: the bake step waits for them and judges them.
        UE_LOGI("%s: profile: the area folded and opened again by its header; the section followed by the event", kTag);
        g_progressMs = ::GetTickCount64();
        Go(Step::WaitBake);
        return;
    }
    case Press::SkinOpen:
    case Press::SkinOpenAgain: {
        if (!MS::SkinListOpen()) return;
        if (g_press == Press::SkinOpen) {
            // The open list is held still for the runner's picture, as a section is for its own.
            if (g_holdUntil == 0) {
                UE_LOGI("rig: SHOT settings-skin-list");
                g_holdUntil = ::GetTickCount64() + kShotHoldMs;
            }
            if (::GetTickCount64() < g_holdUntil) return;
            g_holdUntil = 0;
        }
        if (!ChoosePick()) return;
        UE_LOGI("%s: profile: the skin list is open with %zu rows; pressing row %zu (%s)", kTag, MS::SkinListRows(), g_pickRow,
                g_pick.c_str());
        g_before = MS::Seen();
        Next(g_press == Press::SkinOpen ? Press::SkinRow : Press::SkinRowAgain);
        return;
    }
    case Press::SkinRow:
    case Press::SkinRowAgain:
        if (seen.change == g_before.change) return;
        JudgeSkinPick();
        if (g_step == Step::Done) return;
        if (g_press == Press::SkinRow) {
            g_applied = g_pick;
            combo::Use(CR::rows::nick_color.row);
            Next(Press::ColourOpen);
        } else {
            g_before = MS::Seen();
            Next(Press::TypeStage);
        }
        return;
    case Press::ColourOpen: {
        const char* why = "";
        const Pace pace = combo::WaitOpen(why);
        if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
        else if (pace == Pace::Done) {
            g_before = MS::Seen();
            Next(Press::ColourRow);
        }
        return;
    }
    case Press::ColourRow: {
        if (seen.change == g_before.change) {
            const char* why = "";
            if (combo::WaitPopup(why) == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
            return;
        }
        JudgeColourPick();
        if (g_step == Step::Done) return;
        combo::End();
        g_before = MS::Seen();
        Next(Press::Apply);
        return;
    }
    case Press::Apply:
        if (!Fired(seen.apply, g_before.apply, "Apply") || !JudgeApply()) return;
        Go(Step::WaitSkin);
        return;
    case Press::TypeGood:
    case Press::TypeBad:
    case Press::TypeStage: {
        // The press gave the exact row the keyboard focus: its characters are posted, and the commit follows them.
        bool focus = false;
        if (!calls::GetBool(TargetOf(g_press), L"Widget", L"HasKeyboardFocus", focus)) {
            Finish(RV::Outcome::Invalid, "the exact name colour row's keyboard focus could not be read");
            return;
        }
        if (!focus) return;
        for (const wchar_t* c = TypedFor(g_press); *c; ++c) {
            if (!GW::PostChar(*c)) {
                Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                return;
            }
        }
        Go(Step::Typing);
        return;
    }
    case Press::ApplyGood:
    case Press::ApplyBad:
        if (!Fired(seen.apply, g_before.apply, "Apply")) return;
        JudgeColourApply();
        if (g_step == Step::Done) return;
        g_before = MS::Seen();
        Next(g_press == Press::ApplyGood ? Press::TypeBad : Press::Reset);
        return;
    case Press::Reset:
        if (!Fired(seen.reset, g_before.reset, "Reset")) return;
        JudgeReset();
        if (g_step == Step::Done) return;
        g_before = MS::Seen();
        Next(Press::SkinOpenAgain);
        return;
    case Press::Back:
        if (!Fired(seen.back, g_before.back, "Back")) return;
        JudgeBack();
        return;
    }
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const bool waitsBake = g_step == Step::WaitBake;
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (!waitsBake && ::GetTickCount64() - g_stepMs > bound) {
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d, press %s)", StepWaits(g_step, g_press),
                static_cast<int>(g_step), PressName(g_press));
        return;
    }
    if (g_sawBuilt && !MS::Built()) {
        FinishF(RV::Outcome::Invalid, "the settings screen was destroyed while waiting for %s", StepWaits(g_step, g_press));
        return;
    }

    switch (g_step) {
    case Step::WaitReady: {
        void* menu = ue_wrap::ui_menu::GamemodeMenu();
        if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
        if (!NS::DonorField(menu, L"umg_settings")) return;
        const char* dead = "";
        const MS::WatchState w = MS::Watches(&dead);
        if (w == MS::WatchState::Pending) return;
        if (w == MS::WatchState::Dead) {
            FinishF(RV::Outcome::Invalid, "the watch on %s is dead", dead);
            return;
        }
        g_menu.Set(menu);
        MS::DevSkipSkinWrite(CF::ResolveFlag(CR::rows::mod_settings_profile_red));
        g_before = MS::Seen();
        Next(Press::Settings);
        return;
    }

    case Step::WaitBake: {
        // Progress is a picture finished or a verdict given: the stall bound runs from the last, so a long catalog is not cut short and
        // a stuck one is. When every verdict is in and none is Yes, nothing left can change the bake: said at once.
        const size_t pending = ST::Pending();
        const Verdicts v = CountVerdicts();
        if (v.unknown == 0 && v.yes == 0) {
            SayBakeCause("no skin of the catalog is usable", v, pending);
            return;
        }
        // A picture that failed is no picture the section will ever show: the verdict is known at the first.
        for (const std::string& n : UsableSkins()) {
            if (ST::StateOf(n) != ST::State::Failed) continue;
            FinishF(RV::Outcome::Fail, "the picture of the usable skin %s failed to bake: %s", n.c_str(), ST::WhyOf(n));
            return;
        }
        if (pending != g_lastPending || v.unknown != g_lastUnknown) {
            g_lastPending = pending;
            g_lastUnknown = v.unknown;
            g_progressMs = ::GetTickCount64();
        }
        if (::GetTickCount64() - g_progressMs > kBakeStallMs) {
            SayBakeCause("the bake stalled", v, pending);
            return;
        }
        if (BakeSettled()) JudgeBake();
        return;
    }

    case Step::Shot:
        ShotStep();
        return;

    case Step::Aim: {
        void* w = TargetOf(g_press);
        if (!w) return;
        if (!g_classChecked) {
            const bool button = g_press != Press::ColourOpen && g_press != Press::ColourRow && !IsTyping(g_press) &&
                                g_press != Press::Collapse && g_press != Press::Expand;
            if (button && R::ClassNameOf(w) != L"Button") {
                FinishF(RV::Outcome::Invalid, "%s is a %ls, not a Button: the screen changed shape", PressName(g_press),
                        R::ClassNameOf(w).c_str());
                return;
            }
            g_classChecked = true;
        }
        if (NeedsScroll(g_press)) {
            const char* why = "";
            const Pace pace = scroll::ToTop(MS::Scroll(), w, g_scrolled, PressName(g_press), why);
            if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
            if (pace != Pace::Done) return;
        }
        PC::Aimed a;
        if (g_press == Press::ColourRow) {
            ue_wrap::FVector2D tl{}, sz{};
            if (!Rect(w, tl, sz)) return;
            float px = 0.f, py = 0.f;
            combo::PressPoint(tl, sz, px, py);
            a = PC::AimAtPoint(g_aim, px, py);
        } else {
            a = PC::AimAtWidget(g_aim, w);
        }
        switch (a) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On: {
            const std::optional<bool> enabled = U::WidgetIsEnabled(w);
            if (enabled && !*enabled) {
                FinishF(RV::Outcome::Invalid, "%s is disabled, so a press cannot fire its handler", PressName(g_press));
                return;
            }
            // A point outside the window's client area is not on the layout a player sees: nothing pressed there is this target.
            RECT client{};
            HWND win = GW::GameWindow();
            if (!win || !::GetClientRect(win, &client) || g_aim.x < client.left || g_aim.x >= client.right || g_aim.y < client.top ||
                g_aim.y >= client.bottom) {
                FinishF(RV::Outcome::Invalid, "the press point (%ld,%ld) of %s is outside the game window's client area", g_aim.x,
                        g_aim.y, PressName(g_press));
                return;
            }
            g_target = g_press == Press::ColourRow ? nullptr : w;
            Go(Step::Down);
            return;
        }
        }
        return;
    }

    case Step::Down:
        switch (PC::PostDown(g_aim, g_target)) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Aim); return;   // the target moved since the aim settled: aim again
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);   // the up is posted once a button reads pressed: a press Slate did not take is aimed and posted again
        return;

    case Step::Up:
        // A target that is no UButton (the combo, a point of its list) has no press state: AwaitPress lets it through.
        switch (PC::AwaitPress(g_aim, g_target, PressName(g_press))) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Aim); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Effect);
        return;

    case Step::Effect:
        Effect();
        return;

    case Step::WaitSkin:
        // Apply's skin request is posted to the game thread: the local body takes it on a later tick, and the ini is written with it.
        if (LB::LocalSkinNameCopy() != g_applied || coop::config::ReadPlayerSkin() != g_applied) return;
        UE_LOGI("%s: profile: Apply ok -- the local body wears '%s', the ini holds it, the name colour row holds the colour", kTag,
                g_applied.c_str());
        g_before = MS::Seen();
        Next(Press::TypeGood);
        return;

    case Step::Typing: {
        std::string text;
        if (!MS::WidgetValue(CR::rows::nick_color.row, text, 1) || text != calls::Narrow(TypedFor(g_press))) return;
        g_before = MS::Seen();
        if (!GW::PostKeyPress(VK_RETURN)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Committed);
        return;
    }

    case Step::Committed:
        if (MS::Seen().change == g_before.change) return;
        JudgeTyped();
        if (g_step == Step::Done) return;
        g_before = MS::Seen();
        Next(g_press == Press::TypeGood ? Press::ApplyGood : g_press == Press::TypeBad ? Press::ApplyBad : Press::Back);
        return;

    case Step::Done:
        return;
    }
}

}  // namespace

void OnFrameTail() { Tick(); }

}  // namespace coop::dev::mod_settings_drill::detail::profile
