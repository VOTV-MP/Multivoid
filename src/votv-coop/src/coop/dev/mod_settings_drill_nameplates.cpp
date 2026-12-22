// coop/dev/mod_settings_drill_nameplates.cpp -- the mod-settings drill's nameplates arm: at the main menu the drill opens Settings by the
// menu's own handler, seeds the Custom rows to values no style holds, and judges the Nameplates section. Under each style but Custom
// the eleven Custom rows are closed, show that style's own values and stage nothing when their widget changes; Custom opens them on the
// stored values; Copy to Custom stages the shown style's rows and the style `custom`; Back drops it and the config keeps the seed;
// the screen opened again keeps a preview that follows a pick; a second Copy then Apply stores Terminal's rows and `custom`, and the
// game's Reset puts the style at `minimal` and keeps those rows; the preview plate's health element follows every pick. Whatever the
// verdict, the style row and the eleven rows end at their defaults. Pressed with posted clicks, like the other arms: the Style combo's list (its first
// row, Minimal), the Copy to Custom button and the screen's Back, Apply and Reset buttons. The other style picks and the change of a
// closed row's widget set the widget's token and run the change handler (ui::mod_settings::DevNameplatePick): the list's rows below
// the first are not aimable, and a closed row is disabled, so no click can reach it. The red is a step inside the run: the gate's seam
// goes on, a closed row's change is made, the arm's own check must see it staged, and the seam goes off with the stage dropped.
// Run line (mp.py): `menudrill --config mod_settings_drill=nameplates --config drill_cursor=1 --verdict-tag mod-settings-nameplates`.
// Says `rig: SHOT settings-nameplates-hud` (HUD stats picked, rows closed) and `settings-nameplates-custom` (Custom picked, rows open,
// the health a number placed with the stats),
// each with the preview plate scrolled to the foot of the view.

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/posted_click.h"
#include "coop/player/plate_style.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::nameplates {
namespace {

namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace PS = coop::plate_style;
namespace PC = coop::dev::posted_click;
namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;

constexpr const char* kCopyWords = "Copy";   // the msgid the section gives its button
constexpr const char* kVerdictTag = "mod-settings-nameplates";
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;
constexpr uint64_t kShotHoldMs = 3000;
constexpr const wchar_t* kBackButton = L"button_exit";
constexpr const wchar_t* kApplyButton = L"button_apply";
constexpr const wchar_t* kResetButton = L"button_reset";

// What the Custom rows are seeded to. Minimal differs from the seed in all eleven rows; under another style some rows tie (Terminal's
// own font, name colour, ping, health and backdrop equal the seed's), so only the others tell a stored value from a style's there.
constexpr const char* kSeed[PS::kElementCount] = {"terminal", "white", "1", "sticks", "above", "greenred", "1", "1", "0", "0", "box"};

const CR::Row* ElementRow(int k) {
    switch (static_cast<PS::Element>(k)) {
    case PS::Element::NameFont:      return CR::rows::ui_plate_name_font.row;
    case PS::Element::NameColour:    return CR::rows::ui_plate_name_colour.row;
    case PS::Element::Ping:          return CR::rows::ui_plate_ping.row;
    case PS::Element::Health:        return CR::rows::ui_plate_health.row;
    case PS::Element::HealthPlace:   return CR::rows::ui_plate_health_place.row;
    case PS::Element::HealthColours: return CR::rows::ui_plate_health_colours.row;
    case PS::Element::Hunger:        return CR::rows::ui_plate_hunger.row;
    case PS::Element::Sleep:         return CR::rows::ui_plate_sleep.row;
    case PS::Element::Voice:         return CR::rows::ui_plate_voice.row;
    case PS::Element::Bubble:        return CR::rows::ui_plate_bubble.row;
    case PS::Element::Backdrop:      return CR::rows::ui_plate_backdrop.row;
    }
    return nullptr;
}

// The styles picked through the change handler, then Custom. Minimal comes from the combo's list; the seed is Terminal.
constexpr PS::PresetId kStyles[] = {PS::PresetId::Hud, PS::PresetId::Classic, PS::PresetId::Terminal};
constexpr int kStyleCount = static_cast<int>(sizeof(kStyles) / sizeof(kStyles[0]));

// A press: aimed (Settle), the button down, the button up, then the wait for what it does.
enum class Step {
    WaitReady, WaitBuilt, JudgeSeed, Settle, Down, Up, AfterUp, WaitOpen, WaitList, JudgeMinimal, Pick, Judge, RedGate, CustomPick, CustomJudge,
    Shot, CopyBase, CopyPress, CopyJudge, BackJudge, Reopen, WaitReopen, ReopenFollow, ApplyJudge, ResetJudge, Done
};
// What the press under way presses, and where the drill goes once it took effect.
enum class Press { Style, Copy, Back, Apply, Reset };

Step                        g_step = Step::WaitReady;
uint64_t                    g_stepMs = 0;
uint64_t                    g_holdUntil = 0;
int                         g_style = 0;       // the style under way in the picks
bool                        g_scrolled = false;
Press                       g_press = Press::Style;
Step                        g_after = Step::Done;   // where a press that took effect goes
PC::Aim                     g_aim;
MS::Counts                  g_before;
ue_wrap::CachedObjRef       g_menu;
std::vector<MS::SavedValue> g_saved;
std::vector<MS::SavedValue> g_seeded;          // every row's value once the Custom rows were seeded
bool                        g_second = false;  // the second pass of Copy to Custom, which Apply and Reset follow
const char*                 g_shotName = "";   // the picture under way (`rig: SHOT <name>`), and where the drill goes after it
Step                        g_shotNext = Step::Done;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The picture of the preview plate with the rows above it, named for the runner; `next` is where the drill goes after it.
void BeginShot(const char* name, Step next) {
    g_shotName = name;
    g_shotNext = next;
    g_scrolled = false;
    Go(Step::Shot);
}

// The rows the arm wrote go back to their defaults, so the install's ini is left as it was found.
void ResetRows() {
    CF::ResetValue(CR::rows::ui_plate_preset);
    CF::ResetValue(CR::rows::ui_plate_name_font);
    CF::ResetValue(CR::rows::ui_plate_name_colour);
    CF::ResetValue(CR::rows::ui_plate_ping);
    CF::ResetValue(CR::rows::ui_plate_health);
    CF::ResetValue(CR::rows::ui_plate_health_place);
    CF::ResetValue(CR::rows::ui_plate_health_colours);
    CF::ResetValue(CR::rows::ui_plate_hunger);
    CF::ResetValue(CR::rows::ui_plate_sleep);
    CF::ResetValue(CR::rows::ui_plate_voice);
    CF::ResetValue(CR::rows::ui_plate_bubble);
    CF::ResetValue(CR::rows::ui_plate_backdrop);
}

void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    MS::DevNameplateGateOff(false);
    if (!g_saved.empty()) {
        MS::Restore(g_saved);
        g_saved.clear();
        ResetRows();   // after the restore, so the ini holds no line the arm wrote, whatever the verdict
    }
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: nameplates: VERDICT %s %s%s%s", kTag, kVerdictTag, word, what[0] ? " " : "", what);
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

// The preview's health element a style's table names: 0 none, 1 a number (or one shown only when hurt), 2 sticks, 3 a bar.
int HealthKind(const PS::PlateSpec& spec) {
    switch (spec.health) {
    case PS::Health::Off:    return 0;
    case PS::Health::Number:
    case PS::Health::Hurt:   return 1;
    case PS::Health::Sticks: return 2;
    case PS::Health::Bar:    return 3;
    }
    return -1;
}

// What a row's widget holds, or an empty text when it cannot be read.
std::string WidgetOf(const CR::Row* row) {
    std::string t;
    return MS::WidgetValue(row, t) ? t : std::string("<unread>");
}

bool OpenOf(const CR::Row* row) {
    const std::optional<bool> e = U::WidgetIsEnabled(MS::Control(row));
    return e.has_value() && *e;
}

// The eleven rows hold `spec`'s values and are closed (open = false) or open: the first that does not is said in `why`.
bool JudgeRows(const PS::PlateSpec& spec, bool open, const char* what, char* why, size_t len, bool allowStaged = false) {
    for (int k = 0; k < PS::kElementCount; ++k) {
        const CR::Row* row = ElementRow(k);
        const char* want = PS::ElementToken(spec, static_cast<PS::Element>(k));
        const std::string got = WidgetOf(row);
        if (got != want) {
            std::snprintf(why, len, "%s: the row %s shows '%s', not '%s'", what, row->key, got.c_str(), want);
            return false;
        }
        if (OpenOf(row) != open) {
            std::snprintf(why, len, "%s: the row %s is %s", what, row->key, open ? "closed" : "open");
            return false;
        }
        std::string staged;
        if (!allowStaged && MS::Staged(row, staged)) {
            std::snprintf(why, len, "%s: a row was staged by the gate's own fill: %s holds '%s'", what, row->key, staged.c_str());
            return false;
        }
    }
    return true;
}

// The spec the seeded Custom rows make.
PS::PlateSpec SeededSpec() {
    const char* tokens[PS::kElementCount];
    for (int k = 0; k < PS::kElementCount; ++k) tokens[k] = kSeed[k];
    return PS::FromTokens(PS::PresetId::Custom, tokens);
}

bool PreviewIs(int want, const char* what, char* why, size_t len) {
    const int got = MS::NameplatePreviewHealth();
    if (got == want) return true;
    std::snprintf(why, len, "%s: the preview's health element is kind %d, not %d", what, got, want);
    return false;
}

// What the config holds of `row` in a snapshot, or "<none>".
std::string StoredOf(const std::vector<MS::SavedValue>& now, const CR::Row* row) {
    for (const MS::SavedValue& s : now)
        if (s.row == row) return s.token;
    return "<none>";
}

// The config holds the style `preset` and the eleven rows of `spec`, and nothing is staged: the first that does not is said in `why`.
bool StoredIs(const char* preset, const PS::PlateSpec& spec, const char* what, char* why, size_t len) {
    const std::vector<MS::SavedValue> now = MS::Snapshot();
    const std::string style = StoredOf(now, CR::rows::ui_plate_preset.row);
    if (style != preset) {
        std::snprintf(why, len, "%s: the stored style is '%s', not '%s'", what, style.c_str(), preset);
        return false;
    }
    for (int k = 0; k < PS::kElementCount; ++k) {
        const std::string got = StoredOf(now, ElementRow(k));
        const char* want = PS::ElementToken(spec, static_cast<PS::Element>(k));
        if (got != want) {
            std::snprintf(why, len, "%s: the stored row %s holds '%s', not '%s'", what, ElementRow(k)->key, got.c_str(), want);
            return false;
        }
    }
    std::string staged;
    for (const MS::SavedValue& s : now)
        if (MS::Staged(s.row, staged)) {
            std::snprintf(why, len, "%s: %s is still staged as '%s'", what, s.row->key, staged.c_str());
            return false;
        }
    return true;
}

// A change of the closed health row's widget, as its change handler would run for: whether the stage took it (in `staged`). The
// widget goes back to the style's value, so the picture after it shows the row as a player sees it.
bool ClosedHealthPickStages(const PS::PlateSpec& spec, std::string& staged) {
    const CR::Row* health = ElementRow(static_cast<int>(PS::Element::Health));
    MS::DevNameplatePick(health, std::string(PS::ElementToken(spec, PS::Element::Health)) == "bar" ? "off" : "bar");
    const bool took = MS::Staged(health, staged);
    MS::DevNameplatePick(health, PS::ElementToken(spec, PS::Element::Health));
    return took;
}

// The seed: the Custom rows to values no style holds, and the style Terminal, so the combo's first row (Minimal) is a change.
void Seed() {
    std::vector<MS::SavedValue> rows;
    rows.push_back({CR::rows::ui_plate_preset.row, PS::PresetToken(PS::PresetId::Terminal)});
    for (int k = 0; k < PS::kElementCount; ++k) rows.push_back({ElementRow(k), kSeed[k]});
    MS::Restore(rows);
    g_seeded = MS::Snapshot();
}

void* Target() {
    switch (g_press) {
    case Press::Style: return MS::Control(CR::rows::ui_plate_preset.row);
    case Press::Copy:  return MS::NameplateCopyButton();
    case Press::Back:  return NS::DonorField(MS::Screen(), kBackButton);
    case Press::Apply: return NS::DonorField(MS::Screen(), kApplyButton);
    case Press::Reset: return NS::DonorField(MS::Screen(), kResetButton);
    }
    return nullptr;
}

const char* PressName() {
    switch (g_press) {
    case Press::Style: return "the Style combo";
    case Press::Copy:  return "the Copy to Custom button";
    case Press::Back:  return "the screen's Back button";
    case Press::Apply: return "the screen's Apply button";
    case Press::Reset: return "the screen's Reset button";
    }
    return "?";
}

// A press begins: the aim is dropped, the counts are taken, and `after` is where the drill goes once it took effect.
void BeginPress(Press p, Step after) {
    g_press = p;
    g_after = after;
    g_scrolled = false;
    PC::Forget(g_aim);
    g_before = MS::Seen();
    if (p == Press::Style) combo::Use(CR::rows::ui_plate_preset.row);
    Go(Step::Settle);
}

// The press under way has taken effect: its own event ran.
bool Took() {
    switch (g_press) {
    case Press::Style: return MS::Seen().change != g_before.change;
    case Press::Copy: {
        std::string staged;
        return MS::Staged(CR::rows::ui_plate_preset.row, staged) && staged == "custom";
    }
    case Press::Back:  return MS::Seen().back != g_before.back;
    case Press::Apply: return MS::Seen().apply != g_before.apply;
    case Press::Reset: return MS::Seen().reset != g_before.reset;
    }
    return false;
}

// One tick of a press's aim, down, up. The combo's list is a second press, on the list's first row.
void TickPress() {
    switch (g_step) {
    case Step::Settle: {
        void* w = Target();
        if (!w) {
            FinishF(RV::Outcome::Invalid, "%s is not there", PressName());
            return;
        }
        const bool popup = g_press == Press::Style && combo::PopupOpen();
        if ((g_press == Press::Style || g_press == Press::Copy) && !popup) {   // the screen's buttons are not in the scroll box
            const char* why = "";
            const Pace pace = scroll::ToTop(MS::Scroll(), w, g_scrolled, PressName(), why);
            if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
            if (pace != Pace::Done) return;
        }
        ue_wrap::FVector2D tl{}, sz{};
        if (!Rect(w, tl, sz)) return;
        PC::Aimed a;
        if (popup) {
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
        case PC::Aimed::On:       Go(Step::Down); return;
        }
        return;
    }
    case Step::Down: {
        void* const w = g_press == Press::Style && combo::PopupOpen() ? nullptr : Target();
        switch (PC::PostDown(g_aim, w)) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Settle); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);
        return;
    }
    case Step::Up: {
        void* const w = g_press == Press::Style && combo::PopupOpen() ? nullptr : Target();
        switch (PC::AwaitPress(g_aim, w, PressName())) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Settle); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::AfterUp);
        return;
    }
    default:
        return;
    }
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (g_step != Step::Shot && ::GetTickCount64() - g_stepMs > bound) {
        FinishF(RV::Outcome::Invalid, "timed out in step %d", static_cast<int>(g_step));
        return;
    }
    if (g_step > Step::WaitBuilt && !MS::Built()) {
        Finish(RV::Outcome::Invalid, "the settings screen was destroyed while the drill ran");
        return;
    }
    char why[320] = {};
    switch (g_step) {
    case Step::WaitReady: {
        void* menu = ue_wrap::ui_menu::GamemodeMenu();
        if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
        void* settings = NS::DonorField(menu, L"umg_settings");
        if (!settings) return;
        const char* dead = "";
        const MS::WatchState w = MS::Watches(&dead);
        if (w == MS::WatchState::Pending) return;
        if (w == MS::WatchState::Dead) {
            FinishF(RV::Outcome::Invalid, "the watch on %s is dead", dead);
            return;
        }
        if (ue_wrap::field_io::ArrayPropertyNum(settings, L"sliders") <= 0) return;
        g_menu.Set(menu);
        if (!ui::mod_settings::PressSettings(menu)) {
            Finish(RV::Outcome::Invalid, "the main menu's Settings button event was refused");
            return;
        }
        Go(Step::WaitBuilt);
        return;
    }
    case Step::WaitBuilt:
        if (const char* failure = MS::BuildFailure()) {
            Finish(RV::Outcome::Invalid, failure);
            return;
        }
        if (!MS::Built() || MS::Seen().fill == 0) return;
        g_saved = MS::Snapshot();
        Seed();
        Go(Step::JudgeSeed);
        return;

    // The seed alone: the screen filled with the style Terminal in the config shows its eleven rows closed on Terminal's values.
    case Step::JudgeSeed: {
        const PS::PlateSpec& spec = PS::Preset(PS::PresetId::Terminal);
        if (!JudgeRows(spec, false, "seeded terminal", why, sizeof(why)) || !PreviewIs(HealthKind(spec), "seeded terminal", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        BeginPress(Press::Style, Step::JudgeMinimal);
        return;
    }

    // The Style combo: its press opens the list, and the press on the list's first row picks Minimal.
    case Step::Settle:
    case Step::Down:
    case Step::Up:
        TickPress();
        return;
    case Step::AfterUp:
        Go(g_press == Press::Style ? (combo::PopupOpen() ? Step::WaitList : Step::WaitOpen) : g_after);
        return;
    case Step::WaitOpen: {
        const char* pw = "";
        const Pace pace = combo::WaitOpen(pw);
        if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, pw);
        else if (pace == Pace::Done) Go(Step::Settle);
        return;
    }
    case Step::WaitList: {
        if (Took()) {
            combo::End();
            Go(g_after);
            return;
        }
        const char* pw = "";
        if (combo::WaitPopup(pw) == Pace::Invalid) Finish(RV::Outcome::Invalid, pw);
        return;
    }
    case Step::JudgeMinimal: {
        const PS::PlateSpec& spec = PS::Preset(PS::PresetId::Minimal);
        std::string staged;
        if (!MS::Staged(CR::rows::ui_plate_preset.row, staged) || staged != "minimal") {
            Finish(RV::Outcome::Fail, "minimal: the press on the list's first row did not stage the style minimal");
            return;
        }
        if (!JudgeRows(spec, false, "minimal", why, sizeof(why)) || !PreviewIs(HealthKind(spec), "minimal", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        UE_LOGI("%s: nameplates: minimal picked from the list: eleven rows closed on its values, preview health kind %d", kTag,
                HealthKind(spec));
        Go(Step::Pick);
        return;
    }

    // Each other style but Custom: picked, its eleven rows must be closed on its own values; a change of a closed row's widget must
    // stage nothing.
    case Step::Pick:
        if (!MS::DevNameplatePick(CR::rows::ui_plate_preset.row, PS::PresetToken(kStyles[g_style]))) {
            Finish(RV::Outcome::Invalid, "the style row is not in the table");
            return;
        }
        Go(Step::Judge);
        return;
    case Step::Judge: {
        const PS::PlateSpec& spec = PS::Preset(kStyles[g_style]);
        const char* name = PS::PresetToken(kStyles[g_style]);
        if (!JudgeRows(spec, false, name, why, sizeof(why)) || !PreviewIs(HealthKind(spec), name, why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        // The event: the closed health row's widget changes (what its change handler would run for).
        std::string staged;
        if (ClosedHealthPickStages(spec, staged)) {
            FinishF(RV::Outcome::Fail, "%s: a closed row staged a change: its health row holds '%s'", name, staged.c_str());
            return;
        }
        UE_LOGI("%s: nameplates: %s: eleven rows closed on the style's values, nothing staged, preview health kind %d", kTag, name,
                HealthKind(spec));
        const Step next = ++g_style < kStyleCount ? Step::Pick : Step::RedGate;
        if (g_style == 1) BeginShot("settings-nameplates-hud", next);   // the first style picked, HUD stats: its closed rows in the frame
        else Go(next);
        return;
    }
    // The red, inside the same run: with the gate's seam on a closed row's change must stage, and the check above must see it. Then
    // the seam goes off and the stage is dropped, so the rows are as they were.
    case Step::RedGate: {
        const PS::PlateSpec& spec = PS::Preset(kStyles[kStyleCount - 1]);
        MS::DevNameplateGateOff(true);
        std::string staged;
        const bool seen = ClosedHealthPickStages(spec, staged);
        MS::DevNameplateGateOff(false);
        MS::DevDropStage();
        if (!seen) {
            Finish(RV::Outcome::Fail, "the check cannot see a closed row staged: with the gate's seam on, a change of a closed row "
                                      "staged nothing");
            return;
        }
        if (!JudgeRows(spec, false, "after the red", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        UE_LOGI("%s: nameplates: red: with the gate off a closed row staged '%s' and the check saw it; the gate is on again and the "
                "stage dropped", kTag, staged.c_str());
        Go(Step::CustomPick);
        return;
    }
    case Step::CustomPick:
        MS::DevNameplatePick(CR::rows::ui_plate_preset.row, PS::PresetToken(PS::PresetId::Custom));
        Go(Step::CustomJudge);
        return;
    case Step::CustomJudge: {
        const PS::PlateSpec spec = SeededSpec();
        if (!JudgeRows(spec, true, "custom", why, sizeof(why)) || !PreviewIs(HealthKind(spec), "custom", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        UE_LOGI("%s: nameplates: custom: eleven rows open on the stored values, preview health kind %d", kTag, HealthKind(spec));
        // The picture shows the new element: the number form of the health, placed with the stats (a stage the copy leg overwrites).
        MS::DevNameplatePick(ElementRow(static_cast<int>(PS::Element::Health)), "number");
        MS::DevNameplatePick(ElementRow(static_cast<int>(PS::Element::HealthPlace)), "stats");
        BeginShot("settings-nameplates-custom", Step::CopyBase);   // Custom picked: the rows open
        return;
    }
    case Step::Shot: {
        // The picture is of the preview plate with the rows above it: the preview is put at the foot of the view, so it is whole
        // and as much of the section as the view holds stands over it.
        void* w = MS::NameplatePreviewBox();
        if (!w) {
            Finish(RV::Outcome::Invalid, "the preview's box is not there");
            return;
        }
        const char* scrollWhy = "";
        const Pace pace = scroll::ToView(MS::Scroll(), w, g_scrolled, "preview of the Nameplates section", scrollWhy,
                                         U::ScrollWhere::BottomOrRight);
        if (pace == Pace::Invalid) {
            Finish(RV::Outcome::Invalid, scrollWhy);
            return;
        }
        if (pace != Pace::Done) return;
        // The picture is held still for the runner; the hold decides no verdict.
        if (g_holdUntil == 0) {
            ue_wrap::FVector2D tl{}, sz{}, stl{}, ssz{};
            void* const style = MS::Control(CR::rows::ui_plate_preset.row);
            const bool styleIn = style && Rect(style, tl, sz) && Rect(MS::Scroll(), stl, ssz) && tl.Y >= stl.Y - 1.f &&
                                 tl.Y + sz.Y <= stl.Y + ssz.Y + 1.f;
            UE_LOGI("%s: nameplates shot: the preview stands at the foot of the view, the Style row is %s it", kTag,
                    styleIn ? "inside" : "above");
            UE_LOGI("rig: SHOT %s", g_shotName);
            g_holdUntil = ::GetTickCount64() + kShotHoldMs;
        }
        if (::GetTickCount64() < g_holdUntil) return;
        g_holdUntil = 0;
        Go(g_shotNext);
        return;
    }
    // Copy to Custom from Terminal: the style is picked first (closed, Terminal's values), then the button is pressed.
    case Step::CopyBase: {
        std::wstring words;
        void* const button = MS::NameplateCopyButton();
        void* const text = button ? U::ChildAt(button, 0) : nullptr;
        if (!text || !MS::calls::GetText(text, L"TextBlock", L"GetText", words)) {
            Finish(RV::Outcome::Invalid, "the Copy to Custom button's words could not be read");
            return;
        }
        if (words != coop::text::FromUtf8Lossy(l10n::T(kCopyWords))) {
            FinishF(RV::Outcome::Fail, "the Copy to Custom button reads '%s'", coop::text::ToUtf8(words).c_str());
            return;
        }
        MS::DevNameplatePick(CR::rows::ui_plate_preset.row, PS::PresetToken(PS::PresetId::Terminal));
        BeginPress(Press::Copy, Step::CopyPress);
        return;
    }
    case Step::CopyPress:
        // The press's own effect is the stage: wait for it.
        if (!Took()) {
            if (::GetTickCount64() - g_stepMs > kBoundMs / 4)
                Finish(RV::Outcome::Invalid, "Copy to Custom needs the drill cursor (Slate hover): the press was posted on the "
                                             "button's centre and its handler did not fire");
            return;
        }
        Go(Step::CopyJudge);
        return;
    case Step::CopyJudge: {
        const PS::PlateSpec& terminal = PS::Preset(PS::PresetId::Terminal);
        if (!JudgeRows(terminal, true, "copy", why, sizeof(why), true) || !PreviewIs(HealthKind(terminal), "copy", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        std::string staged;
        // Every row Terminal's value differs from the seed in is staged with that value; a row it equals has nothing to stage.
        for (int k = 0; k < PS::kElementCount; ++k) {
            const char* want = PS::ElementToken(terminal, static_cast<PS::Element>(k));
            const bool differs = std::string(want) != kSeed[k];
            const bool has = MS::Staged(ElementRow(k), staged);
            if (differs != has || (has && staged != want)) {
                FinishF(RV::Outcome::Fail, "copy: the row %s should %s staged as '%s' and %s", ElementRow(k)->key,
                        differs ? "be" : "not be", want, has ? staged.c_str() : "holds nothing staged");
                return;
            }
        }
        UE_LOGI("%s: nameplates: copy from terminal staged its values and custom, rows open", kTag);
        if (g_second) BeginPress(Press::Apply, Step::ApplyJudge);
        else BeginPress(Press::Back, Step::BackJudge);
        return;
    }
    // Back: the stage is dropped, nothing was written, and the next open shows the stored rows.
    case Step::BackJudge: {
        if (!Took()) {
            if (::GetTickCount64() - g_stepMs > kBoundMs / 4)
                Finish(RV::Outcome::Invalid, "Back needs the drill cursor (Slate hover): the press was posted on the button's "
                                             "centre and its handler did not fire");
            return;
        }
        const std::vector<MS::SavedValue> now = MS::Snapshot();
        std::string staged;
        for (const MS::SavedValue& s : now) {
            if (MS::Staged(s.row, staged)) {
                FinishF(RV::Outcome::Fail, "back: %s is still staged as '%s'", s.row->key, staged.c_str());
                return;
            }
        }
        for (size_t i = 0; i < now.size() && i < g_seeded.size(); ++i)
            if (now[i].token != g_seeded[i].token) {
                FinishF(RV::Outcome::Fail, "back: %s holds '%s' after Back, the drill left '%s'", now[i].row->key, now[i].token.c_str(),
                        g_seeded[i].token.c_str());
                return;
            }
        Go(Step::Reopen);
        return;
    }
    // The Settings button again: the screen starts again and fills its rows from the stored config, and the preview stands on the
    // stored style and follows a pick. The main menu keeps its one screen across Back and the button; a new screen is the pause
    // menu's own, or the main menu after a world, and neither exists in a solo menu run.
    case Step::Reopen:
        g_before = MS::Seen();
        if (!MS::PressSettings(g_menu.Get())) {
            Finish(RV::Outcome::Invalid, "the main menu's Settings button event was refused");
            return;
        }
        Go(Step::WaitReopen);
        return;
    case Step::WaitReopen: {
        if (MS::Seen().fill == g_before.fill) return;
        const PS::PlateSpec& stored = PS::Preset(PS::PresetId::Terminal);
        if (!JudgeRows(stored, false, "reopened", why, sizeof(why)) || !PreviewIs(HealthKind(stored), "reopened", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        MS::DevNameplatePick(CR::rows::ui_plate_preset.row, PS::PresetToken(PS::PresetId::Hud));
        Go(Step::ReopenFollow);
        return;
    }
    case Step::ReopenFollow: {
        if (!PreviewIs(HealthKind(PS::Preset(PS::PresetId::Hud)), "reopened, then Hud picked", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        UE_LOGI("%s: nameplates: reopened: the preview stands on the stored style and follows a pick", kTag);
        g_second = true;
        Go(Step::CopyBase);
        return;
    }
    // Apply: the config holds Terminal's rows and the style custom, and nothing is staged.
    case Step::ApplyJudge: {
        if (!Took()) {
            if (::GetTickCount64() - g_stepMs > kBoundMs / 4)
                Finish(RV::Outcome::Invalid, "Apply needs the drill cursor (Slate hover): the press was posted on the button's "
                                             "centre and its handler did not fire");
            return;
        }
        if (!StoredIs("custom", PS::Preset(PS::PresetId::Terminal), "apply", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        UE_LOGI("%s: nameplates: Apply stored Terminal's rows and the style custom", kTag);
        BeginPress(Press::Reset, Step::ResetJudge);
        return;
    }
    // The game's Reset: the style is back at minimal and the Custom rows keep what Apply stored.
    case Step::ResetJudge: {
        if (!Took()) {
            if (::GetTickCount64() - g_stepMs > kBoundMs / 4)
                Finish(RV::Outcome::Invalid, "Reset needs the drill cursor (Slate hover): the press was posted on the button's "
                                             "centre and its handler did not fire");
            return;
        }
        if (!StoredIs("minimal", PS::Preset(PS::PresetId::Terminal), "reset", why, sizeof(why))) {
            Finish(RV::Outcome::Fail, why);
            return;
        }
        Finish(RV::Outcome::Pass,
               "the style list picks a closed style, closed rows show each style and stage nothing, Custom opens the stored rows, "
               "Copy to Custom stages the style, Back drops it, the screen opened again keeps a following preview, Apply stores the "
               "copy and Reset puts the style back at minimal and keeps the Custom rows");
        return;
    }
    case Step::Done:
        return;
    }
}

}  // namespace

void OnFrameTail() { Tick(); }

}  // namespace coop::dev::mod_settings_drill::detail::nameplates
