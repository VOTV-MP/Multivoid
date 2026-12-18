// coop/dev/native_text_probe.cpp -- see coop/dev/native_text_probe.h for WHY.

#include "coop/dev/native_text_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/native_text_look.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/object_spawn.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::native_text_probe {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace OS = ue_wrap::object_spawn;
namespace U  = ue_wrap::umg;
namespace FT = ue_wrap::ftext_utils;

// What we type. Two ASCII characters, deliberately not a word the field could
// plausibly contain for any other reason -- if these come back, they came from here.
// Upper case so each character is also its own virtual-key code.
constexpr wchar_t kTyped[] = L"MV";

// The same two UFunctions input_owner watches, here called.
UE_FACT_FN(kRowProbeSetUserFocus, "native_text_probe", L"Widget", L"SetUserFocus", Declared);
UE_FACT_FN(kRowProbeSetInputModeUiOnlyEx, "native_text_probe", L"WidgetBlueprintLibrary",
           L"SetInputMode_UIOnlyEx", Declared);

// How a rung hands the box its focus, and how the keys are posted.
enum class Focus { KeyboardSameTick, Keyboard, User, InputMode, UserSameTick, None };
struct Rung {
    const char* tag;
    const char* name;
    Focus       focus;
    bool        realKeys;   // WM_KEYDOWN + WM_CHAR + WM_KEYUP per key, instead of WM_CHAR alone
};
constexpr Rung kRungs[] = {
    {"R0", "same_tick",  Focus::KeyboardSameTick, false},
    {"R1", "after_paint", Focus::Keyboard,        false},
    {"R2", "user_focus", Focus::User,             false},
    {"R3", "input_mode", Focus::InputMode,        false},
    {"R4", "keydown",    Focus::Keyboard,         true},
    {"R5", "user_same_tick", Focus::UserSameTick, false},   // the shape a click handler would use
    {"R6", "no_focus",   Focus::None,             false},   // the red: keys with no focus call
};
constexpr int kRungCount = static_cast<int>(sizeof(kRungs) / sizeof(kRungs[0]));

// The ladder runs three passes in three orders, so a rung's reading is told apart from the rung
// that ran before it (one pass read R2 TOOK between three EMPTY keyboard-focus rungs).
constexpr int kPasses = 3;
constexpr int kOrder[kPasses][kRungCount] = {
    {0, 1, 2, 3, 4, 5, 6},
    {5, 6, 2, 4, 1, 3, 0},
    {6, 4, 3, 0, 5, 2, 1},
};
constexpr int kStepCount = kPasses * kRungCount;

// A box that never reports a size is not waited on for ever: past this the rung says INVALID.
constexpr int kLayoutBound = 120;
// The settle budget the browser selftest trusts.
constexpr int kSettleTicks = 8;
// The fallback when the geometry cannot be read at all.
constexpr int kBlindLayoutTicks = 3;

enum class Phase { Idle, Build, Layout, Settle, Done };
Phase       g_phase  = Phase::Idle;
int         g_step   = 0;   // index into the passes' orders, 0..kStepCount
void*       g_box    = nullptr;
void*       g_panel  = nullptr;
void*       g_pc     = nullptr;
int         g_waited = 0;
int         g_layoutMode = 0;   // 0 undecided, 1 geometry, 2 blind (geometry unreadable)
const char* g_result[kStepCount] = {};
int Cur() { return kOrder[g_step / kRungCount][g_step % kRungCount]; }
char        g_note[160] = "";   // what the rung's focus step did, for its line

enum class Mode { Off, Ladder, Look };

Mode CurMode() {
    static const Mode m = [] {
        const std::string v =
            coop::config::ResolveEnum(::coop::config_registry::rows::native_text_probe);
        return v == "ladder" ? Mode::Ladder : v == "look" ? Mode::Look : Mode::Off;
    }();
    return m;
}

// `R::FindFunction` is EXACT-OWNER (reflection.h:200) and the focus functions are declared on
// `UWidget`, not on `UEditableTextBox` (UMG.hpp:1785 `SetKeyboardFocus`, :1802
// `HasKeyboardFocus`), so a lookup that does not climb never focuses the field and the
// instrument reports a negative of its own making.
void* FindFnClimbing(void* obj, const wchar_t* fn) {
    for (void* cls = R::ClassOf(obj); cls; cls = R::SuperStructOf(cls))
        if (void* f = R::FindFunction(cls, fn)) return f;
    return nullptr;
}

// Call a no-argument UFunction by name on `obj`. False if it does not resolve, which is a
// different failure from a present one that does nothing.
bool CallNoArg(void* obj, const wchar_t* fn) {
    void* f = FindFnClimbing(obj, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    return ue_wrap::Call(obj, frame);
}

bool CallBoolNoArg(void* obj, const wchar_t* fn, bool& out) {
    void* f = FindFnClimbing(obj, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    if (!ue_wrap::Call(obj, frame)) return false;
    out = frame.Get<bool>(L"ReturnValue");
    return true;
}

// SetText / SetHintText both take one FText by value.
bool CallTextFn(void* obj, const wchar_t* fn, const wchar_t* param, const wchar_t* value) {
    void* f = FindFnClimbing(obj, fn);
    if (!f) return false;
    unsigned char text[FT::kFTextSize]{};
    if (!FT::MintFText(value, text)) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.SetRaw(param, text, static_cast<int32_t>(sizeof(text)))) return false;
    return ue_wrap::Call(obj, frame);
}

// UWidget::SetUserFocus(APlayerController*).
bool CallSetUserFocus(void* box, void* pc) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowProbeSetUserFocus);
    if (!fn) return false;
    ue_wrap::ParamFrame frame(fn.Fn());
    if (!frame.Set<void*>(L"PlayerController", pc)) return false;
    return ue_wrap::Call(box, frame);
}

// UWidgetBlueprintLibrary::SetInputMode_UIOnlyEx(PlayerController, WidgetToFocus, MouseLockMode 0),
// the verb the game's own screens use to focus a box that is already on screen.
bool CallSetInputModeUiOnly(void* pc, void* widgetToFocus) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowProbeSetInputModeUiOnlyEx);
    void* cdo = R::FindClassDefaultObject(L"WidgetBlueprintLibrary");
    if (!fn || !cdo) return false;
    ue_wrap::ParamFrame frame(fn.Fn());
    if (!frame.Set<void*>(L"PlayerController", pc) ||
        !frame.Set<void*>(L"InWidgetToFocus", widgetToFocus) ||
        !frame.Set<uint8_t>(L"InMouseLockMode", 0))
        return false;
    return ue_wrap::Call(cdo, frame);
}

// GameplayStatics::GetPlayerController(0): the local controller, which exists at the menu.
void* LocalController(void* panel) {
    void* cdo = R::FindClassDefaultObject(L"GameplayStatics");
    void* cls = cdo ? R::ClassOf(cdo) : nullptr;
    void* fn  = cls ? R::FindFunction(cls, L"GetPlayerController") : nullptr;
    if (!fn) return nullptr;
    void* ctx = E::GetWorldContext();
    if (!ctx) ctx = panel;
    ue_wrap::ParamFrame frame(fn);
    if (!frame.Set<void*>(L"WorldContextObject", ctx) || !frame.Set<int32_t>(L"PlayerIndex", 0))
        return nullptr;
    return ue_wrap::Call(cdo, frame) ? frame.Get<void*>(L"ReturnValue") : nullptr;
}

// Read the field's own `Text` property back -- the ARTIFACT this probe exists to read.
std::wstring ReadFieldText(void* box) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(box), L"Text");
    if (off < 0) return L"<no Text property>";
    return FT::FTextToString(reinterpret_cast<const unsigned char*>(box) + off);
}

// Post the typed characters to the game window. `realKeys` sends the keyboard's own sequence
// (down, char, up) per key; otherwise the characters alone. False when there is no window.
bool PostKeys(bool realKeys) {
    HWND hwnd = ::GetActiveWindow();
    if (!hwnd) return false;
    for (const wchar_t* p = kTyped; *p; ++p) {
        if (!realKeys) {
            ::PostMessageW(hwnd, WM_CHAR, static_cast<WPARAM>(*p), 1);
            continue;
        }
        const UINT vk   = static_cast<UINT>(*p);
        const LPARAM sc = static_cast<LPARAM>(::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
        ::PostMessageW(hwnd, WM_KEYDOWN, vk, 1 | sc);
        ::PostMessageW(hwnd, WM_CHAR, static_cast<WPARAM>(*p), 1 | sc);
        ::PostMessageW(hwnd, WM_KEYUP, vk, 1 | sc | (1 << 30) | (static_cast<LPARAM>(1) << 31));
    }
    return true;
}

void Cleanup() {
    if (g_box && g_panel) U::RemoveChild(g_panel, g_box);
    g_box = nullptr;
    g_panel = nullptr;
}

void Finish() {
    Cleanup();
    char line[480];
    int n = std::snprintf(line, sizeof(line), "ladder:");
    for (int i = 0; i < kStepCount && n > 0 && n < static_cast<int>(sizeof(line)); ++i)
        n += std::snprintf(line + n, sizeof(line) - n, "%s %s=%s",
                           (i % kRungCount == 0) ? (i ? " | pass" : " pass") : "",
                           kRungs[kOrder[i / kRungCount][i % kRungCount]].tag,
                           g_result[i] ? g_result[i] : "NOT_RUN");
    UE_LOGW("[native_text_probe] VERDICT %s%s", line,
            (g_result[0] && std::string(g_result[0]) == "TOOK")
                ? " -- HARNESS DIFFERS from b662ed67c5: the old same-tick recipe typed this time"
                : "");
    // The rig's line: a measurement passes when every rung produced a reading; which rung TOOK
    // is the finding, read from the ladder line above.
    bool complete = true;
    for (int i = 0; i < kStepCount; ++i)
        if (!g_result[i] || (std::string(g_result[i]) != "TOOK" && std::string(g_result[i]) != "EMPTY"))
            complete = false;
    UE_LOGW("rig: VERDICT native_text_probe %s -- %s", complete ? "PASS" : "INVALID", line);
    g_phase = Phase::Done;
}

// The main menu is UIOnly and the mode is not readable through reflection, so a rung that
// changed it puts the menu's own mode back: UIOnly with no widget to focus.
const char* RestoreInputMode(const Rung& r) {
    if (r.focus != Focus::InputMode) return "";
    return (g_pc && CallSetInputModeUiOnly(g_pc, nullptr)) ? " | restored UIOnly(null)" : " | RESTORE FAILED";
}

void Advance() {
    ++g_step;
    g_phase = (g_step >= kStepCount) ? Phase::Done : Phase::Build;
    if (g_phase == Phase::Done) Finish();
}

// A rung that could not be set up says so and the ladder moves on: an INVALID rung is the
// instrument's, not the widget's.
void RungInvalid(const char* why) {
    UE_LOGE("[native_text_probe] RUNG %s %s: INVALID -- %s%s", kRungs[Cur()].tag,
            kRungs[Cur()].name, why, RestoreInputMode(kRungs[Cur()]));
    g_result[g_step] = "INVALID";
    Cleanup();
    Advance();
}

// The panel the rung's box sits in is gone or replaced: the box belongs to a screen that has been rebuilt, so
// nothing is written to it; only the input mode, which is the player controller's, is put back.
void RungAbandoned(const char* why) {
    UE_LOGE("[native_text_probe] RUNG %s %s: INVALID -- %s%s", kRungs[Cur()].tag,
            kRungs[Cur()].name, why, RestoreInputMode(kRungs[Cur()]));
    g_result[g_step] = "INVALID";
    g_box = nullptr;
    g_panel = nullptr;
    Advance();
}

// The rung's focus step, then its keys. False means the rung went INVALID (already reported).
bool FocusAndType(const Rung& r) {
    g_note[0] = '\0';
    switch (r.focus) {
        case Focus::KeyboardSameTick:
        case Focus::Keyboard: {
            const bool ok = CallNoArg(g_box, L"SetKeyboardFocus");
            std::snprintf(g_note, sizeof(g_note), "SetKeyboardFocus=%d", ok ? 1 : 0);
            break;
        }
        case Focus::None:
            std::snprintf(g_note, sizeof(g_note), "no focus call");
            break;
        case Focus::UserSameTick:
        case Focus::User: {
            if (!g_pc) { RungInvalid("no local PlayerController to focus for"); return false; }
            const bool ok = CallSetUserFocus(g_box, g_pc);
            std::snprintf(g_note, sizeof(g_note), "SetUserFocus=%d", ok ? 1 : 0);
            break;
        }
        case Focus::InputMode: {
            if (!g_pc) { RungInvalid("no local PlayerController for the input mode"); return false; }
            const bool ok = CallSetInputModeUiOnly(g_pc, g_box);
            std::snprintf(g_note, sizeof(g_note), "SetInputMode_UIOnlyEx(box)=%d", ok ? 1 : 0);
            break;
        }
    }
    {
        const size_t n = std::strlen(g_note);
        std::snprintf(g_note + n, sizeof(g_note) - n, " fg=%d",
                      ::GetForegroundWindow() == ::GetActiveWindow() ? 1 : 0);
    }
    if (!PostKeys(r.realKeys)) {
        RungInvalid("no active window to post to, so nothing was typed");
        return false;
    }
    return true;
}

// The rung's verdict line: the box's Text after the keys, with the advisory focus reads beside it.
void ReadRung(const Rung& r) {
    const std::wstring got = ReadFieldText(g_box);
    const bool took = got.find(kTyped) != std::wstring::npos;

    bool kb = false, desc = false, any = false;
    const bool kbOk   = CallBoolNoArg(g_box, L"HasKeyboardFocus", kb);
    const bool descOk = CallBoolNoArg(g_box, L"HasFocusedDescendants", desc);
    const bool anyOk  = CallBoolNoArg(g_box, L"HasAnyUserFocus", any);

    const char* restored = RestoreInputMode(r);

    char took_s[96];
    if (took) std::snprintf(took_s, sizeof(took_s), "TOOK %zu chars", got.size());
    else      std::snprintf(took_s, sizeof(took_s), "EMPTY");
    UE_LOGW("[native_text_probe] RUNG %s %s: %s | %s | layout=%s | advisory "
            "HasKeyboardFocus=%s%d HasFocusedDescendants=%s%d HasAnyUserFocus=%s%d%s",
            r.tag, r.name, took_s, g_note,
            g_layoutMode == 1 ? "geometry" : g_layoutMode == 2 ? "3-ticks(geometry unreadable)"
                                                               : "none(same tick)",
            kbOk ? "" : "UNREADABLE ", kb ? 1 : 0, descOk ? "" : "UNREADABLE ", desc ? 1 : 0,
            anyOk ? "" : "UNREADABLE ", any ? 1 : 0, restored);
    g_result[g_step] = took ? "TOOK" : "EMPTY";
}

}  // namespace

void Tick(void* panel) {
    const Mode mode = CurMode();
    if (mode == Mode::Look) {
        native_text_look::Tick(panel);
        return;
    }
    if (mode != Mode::Ladder || g_phase == Phase::Done) return;

    if (g_box && g_panel && panel != g_panel) {
        RungAbandoned(panel ? "the screen was rebuilt" : "the screen was closed");
        return;
    }

    switch (g_phase) {
        case Phase::Idle:
            if (!panel) return;   // screen not built yet -- wait, do not fail
            if (!R::FindClass(L"EditableTextBox")) {
                UE_LOGE("[native_text_probe] VERDICT ladder: INVALID -- class `EditableTextBox` "
                        "does not resolve, so no rung can run.");
                UE_LOGW("rig: VERDICT native_text_probe INVALID -- EditableTextBox does not resolve");
                g_phase = Phase::Done;
                return;
            }
            g_pc = LocalController(panel);
            UE_LOGW("[native_text_probe] ladder starts, local PlayerController %s",
                    g_pc ? "resolved" : "NOT resolved (R2, R3 and R5 will be INVALID)");
            g_phase = Phase::Build;
            return;

        case Phase::Build: {
            if (!panel) return;
            const Rung& r = kRungs[Cur()];
            void* cls = R::FindClass(L"EditableTextBox");
            g_box = cls ? OS::SpawnObject(cls, panel) : nullptr;
            if (!g_box || !U::AddChild(panel, g_box)) {
                RungInvalid(g_box ? "the box would not attach to the panel"
                                  : "the box would not spawn");
                return;
            }
            g_panel = panel;
            E::SetWidgetVisibility(g_box, 0);   // ESlateVisibility::Visible -- hit-testable
            CallTextFn(g_box, L"SetHintText", L"InText", L"Enter an address [IP:Port]");
            CallTextFn(g_box, L"SetText", L"InText", L"");
            g_layoutMode = 0;
            g_waited = 0;
            if (r.focus == Focus::KeyboardSameTick || r.focus == Focus::UserSameTick ||
                r.focus == Focus::None) {
                // The control: the original recipe, focus in the very tick of the AddChild.
                if (!FocusAndType(r)) return;
                g_phase = Phase::Settle;
            } else {
                g_phase = Phase::Layout;
            }
            return;
        }

        case Phase::Layout: {
            const Rung& r = kRungs[Cur()];
            bool laidOut = false;
            if (g_layoutMode == 0) {
                // Decide once per rung whether the geometry can be read at all: a failed read logs,
                // so it is not retried every tick.
                ue_wrap::FVector2D sz{};
                g_layoutMode = U::WidgetLocalSize(g_box, sz) ? 1 : 2;
                if (g_layoutMode == 1) laidOut = sz.X > 0.f && sz.Y > 0.f;
            } else if (g_layoutMode == 1) {
                ue_wrap::FVector2D sz{};
                laidOut = U::WidgetLocalSize(g_box, sz) && sz.X > 0.f && sz.Y > 0.f;
            }
            ++g_waited;
            if (g_layoutMode == 2) laidOut = g_waited >= kBlindLayoutTicks;
            if (!laidOut) {
                if (g_waited >= kLayoutBound)
                    RungInvalid("the box never reported a non-zero size (is the browser shown?)");
                return;
            }
            if (!FocusAndType(r)) return;
            g_phase = Phase::Settle;
            g_waited = 0;
            return;
        }

        case Phase::Settle:
            if (++g_waited < kSettleTicks) return;
            ReadRung(kRungs[Cur()]);
            Cleanup();
            Advance();
            return;

        case Phase::Done:
            return;
    }
}

}  // namespace coop::dev::native_text_probe
