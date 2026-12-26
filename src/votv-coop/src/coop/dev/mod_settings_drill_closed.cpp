// coop/dev/mod_settings_drill_closed.cpp -- the mod-settings drill's closed arm (mod_settings_drill=closed): at the main menu's
// Settings it picks what closes or hides another row and reads that row as a player meets it: the game-audio voice switch against
// the output device, voice chat and the talk mode against the activation threshold, the nameplate style against its own rows
// and the size, and each of the host's Messages rules against the rows under it, where a closed row keeps what is staged and takes
// no pick. Every step is judged right after the pick, which must have run a state pass, and the first wrong one ends it FAIL. Then
// the two sections are shown for `rig: SHOT settings-closed-voice` and `rig: SHOT settings-closed-messages`; nothing is applied.
// The red (mod_settings_drill_red=messages_rule_off): the Messages rows stay open. Run line (mp.py): `menudrill --config
// mod_settings_drill=closed --verdict-tag mod-settings-closed`.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "coop/player/plate_style.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace coop::dev::mod_settings_drill::detail::closed {
namespace {

namespace NS = ui::native_screen;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace CR = coop::config_registry;
namespace PS = coop::plate_style;
namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;

constexpr uint64_t kBoundMs = 60000, kReadyBoundMs = 240000, kShotHoldMs = 2500;

enum class Step { WaitReady, WaitOpen, ScrollVoice, HoldVoice, ScrollMessages, HoldMessages, Done };

Step        g_step = Step::WaitReady;
uint64_t    g_stepMs = 0;
void*       g_menu = nullptr;    // compared, never dereferenced past a change
MS::Counts  g_before;            // the events seen before the press on Settings
bool        g_scrollAsked = false;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_scrollAsked = false;
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    char what[600];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    MS::DevNoMessageRule(false);
    MS::DevDropStage();   // nothing was applied: the widgets go back to the config
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: closed: VERDICT %s %s", kTag, word, what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

// `row` takes `token` as a player's pick does. False with the verdict said.
bool Stage(const CR::Row* row, const std::string& token) {
    if (MS::DevNameplatePick(row, token)) return true;
    Finish(RV::Outcome::Invalid, "%s is not in the table", row->key);
    return false;
}

// The same for a row another row's state reads: the pick must have run a state pass.
bool Pick(const CR::Row* row, const std::string& token) {
    const uint32_t before = MS::Seen().states;
    if (!Stage(row, token)) return false;
    if (MS::Seen().states != before) return true;
    Finish(RV::Outcome::Fail, "the pick of %s=%s ran no state pass", row->key, token.c_str());
    return false;
}

bool Check(const std::string& wrong, const char* when) {
    if (wrong.empty()) return true;
    Finish(RV::Outcome::Fail, "%s: %s", when, wrong.c_str());
    return false;
}

// The row's own words, read while it stands open. False with the verdict said.
bool Own(const CR::Row* row, std::wstring& out, const char* when) {
    Look look;
    if (!Read(row, look) || !look.stands || !look.answers) {
        Finish(RV::Outcome::Fail, "%s: %s does not stand open", when, row->key);
        return false;
    }
    out = look.words;
    return true;
}

bool Voice() {
    const CR::Row* const through = CR::rows::voice_through_game.row;
    const CR::Row* const speakers = CR::rows::voice_output_device.row;
    const CR::Row* const enabled = CR::rows::voice_enabled.row;
    const CR::Row* const mode = CR::rows::voice_mode.row;
    const CR::Row* const level = CR::rows::voice_threshold_db.row;
    std::wstring own;
    if (!Pick(through, "0") || !Own(speakers, own, "with voices outside the game's sound")) return false;
    if (!Pick(through, "1") || !Check(WrongClosed(speakers, kWhySpeakers, own), "voices through the game's sound")) return false;
    if (!Pick(through, "0") || !Check(WrongOpen(speakers, own), "voices outside the game's sound again")) return false;

    if (!Pick(enabled, "1") || !Pick(mode, "ptt") || !Check(WrongHidden(level), "push to talk")) return false;
    if (!Pick(mode, "activation") || !Own(level, own, "voice activation")) return false;
    return Pick(enabled, "0") && Check(WrongHidden(level), "voice chat off") && Pick(enabled, "1") &&
           Check(WrongOpen(level, own), "voice chat on again");
}

// The Customize row, which is no row of the table: `why` null while its button answers, whose words `own` then takes.
bool Copies(const char* why, std::wstring& own, const char* when) {
    Look look;
    const char* wrong = nullptr;
    if (!ReadSlot(MS::NameplateCopyRow(), MS::NameplateCopyButton(), look) || !look.stands) wrong = "does not stand";
    else if (look.answers != (why == nullptr)) wrong = why ? "answers" : "does not answer";
    else if (!why) own = look.words;
    else if (look.words != coop::text::FromUtf8Lossy(l10n::T(why)) + L"\n\n" + own) wrong = "says other words under the pointer";
    if (!wrong) return true;
    Finish(RV::Outcome::Fail, "%s: the Customize row %s: '%s'", when, wrong, coop::text::ToUtf8Exact(look.words).c_str());
    return false;
}

bool Plates() {
    const CR::Row* const style = CR::rows::ui_plate_preset.row;
    const CR::Row* const size = CR::rows::ui_plate_size.row;
    std::wstring sizeOwn, copyOwn, own[PS::kElementCount];
    if (!Pick(style, PS::PresetToken(PS::PresetId::Custom)) || !Own(size, sizeOwn, "the style Custom")) return false;
    for (int k = 0; k < PS::kElementCount; ++k)
        if (!Own(nameplates::ElementRow(k), own[k], "the style Custom")) return false;

    if (!Pick(style, PS::PresetToken(PS::PresetId::Classic)) || !Check(WrongOpen(size, sizeOwn), "a ready style") ||
        !Copies(nullptr, copyOwn, "a ready style"))
        return false;
    for (int k = 0; k < PS::kElementCount; ++k)
        if (!Check(WrongClosed(nameplates::ElementRow(k), kWhyCopy, own[k]), "a ready style")) return false;

    if (!Pick(style, PS::PresetToken(PS::PresetId::Off)) || !Check(WrongClosed(size, kWhySize, sizeOwn), "the style Off") ||
        !Copies(kWhyNoPlates, copyOwn, "the style Off"))
        return false;
    for (int k = 0; k < PS::kElementCount; ++k)
        if (!Check(WrongClosed(nameplates::ElementRow(k), kWhyNoPlates, own[k]), "the style Off")) return false;

    if (!Pick(style, PS::PresetToken(PS::PresetId::Custom)) || !Check(WrongOpen(size, sizeOwn), "the style Custom again") ||
        !Copies(kWhyCustom, copyOwn, "the style Custom again"))
        return false;
    for (int k = 0; k < PS::kElementCount; ++k)
        if (!Check(WrongOpen(nameplates::ElementRow(k), own[k]), "the style Custom again")) return false;
    return true;
}

// Whether `row` still shows and stages `token`.
bool Keeps(const CR::Row* row, const std::string& token) {
    std::string shown, staged;
    return MS::WidgetValue(row, shown) && shown == token && MS::Staged(row, staged) && staged == token;
}

bool Messages() {
    const CR::Row* const connecting = CR::rows::ui_messages_connecting.row;
    const CR::Row* const joins = CR::rows::ui_messages_joins.row;
    const CR::Row* const skins = CR::rows::ui_messages_skins.row;
    const CR::Row* const work = CR::rows::ui_messages_shared_work.row;
    const CR::Row* const rest = CR::rows::ui_messages_host_rest.row;
    const CR::Row* const ruleJoins = CR::rows::chat_joins.row;
    const CR::Row* const ruleSkins = CR::rows::chat_skin_changes.row;
    const CR::Row* const ruleWork = CR::rows::chat_shared_work.row;
    const CR::Row* const ruleRest = CR::rows::chat_host_rest.row;
    for (const CR::Row* rule : {ruleJoins, ruleSkins, ruleWork, ruleRest})
        if (!Pick(rule, "1")) return false;

    // A value of the player's own is staged on Skin changes, so the closed row has something to keep.
    std::string was;
    if (!MS::WidgetValue(skins, was)) {
        Finish(RV::Outcome::Invalid, "the Skin changes row could not be read");
        return false;
    }
    const std::string picked = was == "chat" ? "popup" : "chat";
    if (!Stage(skins, picked)) return false;
    if (!Keeps(skins, picked)) {
        Finish(RV::Outcome::Invalid, "the pick on Skin changes was not staged");
        return false;
    }
    std::wstring ownConnecting, ownJoins, ownSkins, ownWork, ownRest;
    const char* const on = "with the host's rules on";
    if (!Own(connecting, ownConnecting, on) || !Own(joins, ownJoins, on) || !Own(skins, ownSkins, on) ||
        !Own(work, ownWork, on) || !Own(rest, ownRest, on))
        return false;

    const char* const noSkins = "the skin changes rule off";
    if (!Pick(ruleSkins, "0") || !Check(WrongClosed(skins, kWhyHost, ownSkins), noSkins) ||
        !Check(WrongOpen(joins, ownJoins), noSkins))
        return false;
    if (!Keeps(skins, picked)) {
        Finish(RV::Outcome::Fail, "the closed Skin changes row lost what was staged for it");
        return false;
    }
    if (!Stage(skins, was)) return false;
    if (!Keeps(skins, picked)) {
        Finish(RV::Outcome::Fail, "a pick on the closed Skin changes row was taken");
        return false;
    }
    if (!Pick(ruleSkins, "1") || !Check(WrongOpen(skins, ownSkins), "the skin changes rule on again")) return false;
    if (!Keeps(skins, picked)) {
        Finish(RV::Outcome::Fail, "the opened Skin changes row does not hold what was staged for it");
        return false;
    }

    const char* const noJoins = "the joins rule off";
    if (!Pick(ruleJoins, "0") || !Check(WrongClosed(joins, kWhyHost, ownJoins), noJoins) ||
        !Check(WrongClosed(connecting, kWhyHost, ownConnecting), noJoins) || !Pick(ruleJoins, "1") ||
        !Check(WrongOpen(joins, ownJoins), "the joins rule on again") ||
        !Check(WrongOpen(connecting, ownConnecting), "the joins rule on again"))
        return false;
    return Pick(ruleWork, "0") && Check(WrongClosed(work, kWhyHost, ownWork), "the shared work rule off") && Pick(ruleWork, "1") &&
           Check(WrongOpen(work, ownWork), "the shared work rule on again") && Pick(ruleRest, "0") &&
           Check(WrongClosed(rest, kWhyHost, ownRest), "the host rest rule off") && Pick(ruleRest, "1") &&
           Check(WrongOpen(rest, ownRest), "the host rest rule on again");
}

// The legs, then the screen as the two pictures show it: Speakers closed, the level hidden, one Messages rule off.
void Judge() {
    if (!Voice() || !Plates() || !Messages()) return;
    if (!Pick(CR::rows::voice_through_game.row, "1") || !Pick(CR::rows::voice_mode.row, "ptt") ||
        !Pick(CR::rows::chat_skin_changes.row, "0"))
        return;
    if (!MS::ExpandAreaOf(CR::rows::voice_mode.row) || !MS::ExpandAreaOf(CR::rows::ui_messages_joins.row)) {
        Finish(RV::Outcome::Invalid, "the two sections could not be opened for the pictures");
        return;
    }
    Go(Step::ScrollVoice);
}

void ReadyTick() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
    void* const settings = NS::DonorField(menu, L"umg_settings");
    if (!settings || ue_wrap::field_io::ArrayPropertyNum(settings, L"sliders") <= 0) return;
    const char* dead = "";
    const MS::WatchState w = MS::Watches(&dead);
    if (w == MS::WatchState::Pending) return;
    if (w == MS::WatchState::Dead) {
        Finish(RV::Outcome::Invalid, "the watch on %s is dead", dead);
        return;
    }
    MS::DevNoMessageRule(RedNow() == RedArm::MessagesRuleOff);
    g_menu = menu;
    g_before = MS::Seen();
    if (!MS::PressSettings(menu)) {
        Finish(RV::Outcome::Invalid, "the main menu's Settings could not be pressed");
        return;
    }
    Go(Step::WaitOpen);
}

// The screen has started and filled its rows; our page is shown if the press came before the sections stood.
void OpenTick() {
    if (!MS::Built() || MS::Seen().fill == g_before.fill) return;
    if (MS::PageShown() != MS::Page::Ours) {
        if (!MS::ShowPage(MS::Page::Ours)) Finish(RV::Outcome::Invalid, "our page could not be shown");
        return;
    }
    Judge();
}

// `widget` goes to the top of the view, then the picture is named and held for it.
void ScrollTick(void* widget, const char* name, const char* shot, Step next) {
    const char* why = "";
    switch (scroll::ToTop(MS::Scroll(), widget, g_scrollAsked, name, why)) {
    case Pace::Wait:    return;
    case Pace::Invalid: Finish(RV::Outcome::Invalid, "%s", why); return;
    case Pace::Done:
        UE_LOGI("rig: SHOT %s", shot);
        Go(next);
        return;
    }
}

bool Held() { return ::GetTickCount64() - g_stepMs >= kShotHoldMs; }

}  // namespace

bool ReadSlot(void* widget, void* control, Look& out) {
    const std::optional<uint8_t> vis = widget ? U::WidgetVisibility(widget) : std::nullopt;
    const std::optional<bool> answers = widget ? U::WidgetIsEnabled(control) : std::nullopt;
    const int32_t at = widget ? R::FindPropertyOffset(R::ClassOf(widget), L"description") : -1;
    if (!vis || !answers || at < 0) return false;
    out.stands = *vis != 1 && *vis != 2;   // ESlateVisibility Collapsed, Hidden
    out.answers = *answers;
    out.words = ue_wrap::ftext_utils::FTextToString(static_cast<const uint8_t*>(widget) + at);
    return true;
}

bool Read(const CR::Row* row, Look& out) { return ReadSlot(MS::RowWidget(row), MS::Control(row), out); }

namespace {

// The row's key with what its words read, on one line, for a verdict.
std::string Said(const CR::Row* row, const std::wstring& words) {
    std::string s = std::string(row->key) + " says '" + coop::text::ToUtf8Exact(words) + "' under the pointer";
    std::replace(s.begin(), s.end(), '\n', '|');
    std::replace(s.begin(), s.end(), '\r', '|');
    return s;
}

}  // namespace

std::string WrongClosed(const CR::Row* row, const char* why, const std::wstring& own) {
    Look look;
    if (!Read(row, look)) return std::string(row->key) + " could not be read";
    if (!look.stands) return std::string(row->key) + " is hidden, not closed";
    if (look.answers) return std::string(row->key) + " did not close";
    if (look.words != coop::text::FromUtf8Lossy(l10n::T(why)) + L"\n\n" + own) return Said(row, look.words);
    return {};
}

std::string WrongOpen(const CR::Row* row, const std::wstring& own) {
    Look look;
    if (!Read(row, look)) return std::string(row->key) + " could not be read";
    if (!look.stands) return std::string(row->key) + " is hidden";
    if (!look.answers) return std::string(row->key) + " is closed";
    if (look.words != own) return Said(row, look.words);
    return {};
}

std::string WrongHidden(const CR::Row* row) {
    Look look;
    if (!Read(row, look)) return std::string(row->key) + " could not be read";
    return look.stands ? std::string(row->key) + " is shown" : std::string();
}

void OnFrameTail() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        Finish(RV::Outcome::Invalid, "timed out at step %d", static_cast<int>(g_step));
        return;
    }
    if (g_step != Step::WaitReady && ue_wrap::ui_menu::GamemodeMenu() != g_menu) {
        Finish(RV::Outcome::Invalid, "the menu was destroyed under the drill");
        return;
    }
    if (const char* failure = MS::BuildFailure()) {
        Finish(RV::Outcome::Fail, "the sections or their page were not built: %s", failure);
        return;
    }
    switch (g_step) {
    case Step::WaitReady: ReadyTick(); return;
    case Step::WaitOpen:  OpenTick(); return;
    case Step::ScrollVoice:
        ScrollTick(MS::RowWidget(CR::rows::voice_mode.row), "Talk mode", "settings-closed-voice", Step::HoldVoice);
        return;
    case Step::HoldVoice:
        if (Held()) Go(Step::ScrollMessages);
        return;
    case Step::ScrollMessages: {
        const int s = MS::SectionOf(CR::rows::ui_messages_joins.row);
        ScrollTick(s < 0 ? nullptr : MS::SectionHeader(static_cast<size_t>(s)), "Messages header", "settings-closed-messages",
                   Step::HoldMessages);
        return;
    }
    case Step::HoldMessages:
        if (Held())
            Finish(RV::Outcome::Pass, "every row another choice closes or hides did so and said why, a closed row kept what "
                                      "was staged and took no pick, and each opened again with its own words");
        return;
    case Step::Done: return;
    }
}

}  // namespace coop::dev::mod_settings_drill::detail::closed
