// coop/dev/mod_settings_escape_probe.cpp -- the binds drill's Escape probe: where the posted Escape stops on the Binds screen. The
// game's Escape handler (ui_menu_C::OnKeyDown) calls widgetEnter->resume() to leave a screen, and the Binds screen's own OnKeyDown
// takes every key as a bind, so one line per call of each says which of them the key reached. Every one is a Blueprint body, so
// the script gate watches it on every route, an ubergraph entry and a call by name included; a watch the gate cannot take is
// said on its own line, never skipped. The watches only read. See coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace coop::dev::mod_settings_drill::detail::escape {
namespace {

namespace sg = ue_wrap::script_gate;
namespace R  = ue_wrap::reflection;
namespace NS = ui::native_screen;
namespace calls = ui::mod_settings::calls;

UE_FACT_FN(kRowMenuKey, "mod_settings_escape_probe", L"ui_menu_C", L"OnKeyDown", Declared);
UE_FACT_FN(kRowMenuResume, "mod_settings_escape_probe", L"ui_menu_C", L"resume", Declared);
UE_FACT_FN(kRowSettingsResume, "mod_settings_escape_probe", L"ui_settings_C", L"resume", Declared);
UE_FACT_FN(kRowBindsKey, "mod_settings_escape_probe", L"ui_keybinds_C", L"OnKeyDown", Declared);
UE_FACT_FN(kRowBindsResume, "mod_settings_escape_probe", L"ui_keybinds_C", L"resume", Declared);

constexpr int kTagMenuKey        = 0x4D455031;   // 'MEP1'
constexpr int kTagMenuResume     = 0x4D455032;   // 'MEP2'
constexpr int kTagSettingsResume = 0x4D455033;   // 'MEP3'
constexpr int kTagBindsKey       = 0x4D455034;   // 'MEP4'
constexpr int kTagBindsResume    = 0x4D455035;   // 'MEP5'

constexpr const char* kHold = "the Escape probe";

bool g_hold = false;    // the gate is held for the probe
bool g_said = false;    // the live or dead line of each watch was logged
bool g_on = false;      // the Escape was posted: each call is logged

// The pre of ui_menu_C::OnKeyDown, kept for its post's one line.
struct MenuKey {
    bool                    set = false;
    std::string             key;
    void*                   enter = nullptr;
    std::wstring            enterClass;
    std::optional<int32_t>  before;
};
MenuKey g_menuKey;

// The name of the key an OnKeyDown frame carries, read the way the game reads it: UKismetInputLibrary::GetKey on a copy of the
// frame's FKeyEvent. "key not read" when any step is missing.
std::string KeyOf(const sg::Call& c) {
    static R::ParamOffset event{L"InKeyEvent"};
    constexpr const char* kUnread = "key not read";
    const int32_t at = c.locals ? event.Of(c.function) : -1;
    const int32_t size = R::FindParamSize(c.function, L"InKeyEvent");
    void* const cls = R::FindClass(L"KismetInputLibrary");
    void* const fn = cls ? R::FindFunction(cls, L"GetKey") : nullptr;
    void* const cdo = cls ? R::FindClassDefaultObject(L"KismetInputLibrary") : nullptr;
    if (at < 0 || size <= 0 || !fn || !cdo || R::FindParamSize(fn, L"Input") != size) return kUnread;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !f.SetRaw(L"Input", c.locals + at, size) || !ue_wrap::Call(cdo, f)) return kUnread;
    R::FName name{};
    if (!f.GetRaw(L"ReturnValue", &name, sizeof(name))) return kUnread;
    const std::string key = calls::Narrow(R::ToString(name));
    return key.empty() ? kUnread : key;
}

std::string Spell(const std::optional<int32_t>& v) { return v ? std::to_string(*v) : std::string("unread"); }

// What called the body: the calling Blueprint function, or ProcessEvent when a native caller dispatched it.
std::string Via(const sg::Call& c) {
    return c.callerFunction ? calls::Narrow(R::ToString(R::NameOf(c.callerFunction))) : std::string("ProcessEvent");
}

sg::Verdict OnMenuKeyPre(const sg::Call& c) {
    if (!g_on) return sg::Verdict::Run;
    if (g_menuKey.set) UE_LOGW("%s: escape-probe: ui_menu_C::OnKeyDown on %p ran no post before this call", kTag, c.object);
    void* const enter = c.object ? NS::DonorField(c.object, L"widgetEnter") : nullptr;
    g_menuKey = {true, KeyOf(c), enter, enter ? R::ClassNameOf(enter) : std::wstring(), ActiveIndex(c.object)};
    return sg::Verdict::Run;
}

void OnMenuKeyPost(const sg::Call& c) {
    if (!g_on || !g_menuKey.set) return;
    UE_LOGI("%s: escape-probe: ui_menu_C::OnKeyDown on %p via %s: key=%s widgetEnter=%p (%ls) ActiveWidgetIndex before=%s after=%s",
            kTag, c.object, Via(c).c_str(), g_menuKey.key.c_str(), g_menuKey.enter, g_menuKey.enterClass.c_str(),
            Spell(g_menuKey.before).c_str(), Spell(ActiveIndex(c.object)).c_str());
    g_menuKey = MenuKey();
}

sg::Verdict OnBindsKeyPre(const sg::Call& c) {
    if (!g_on) return sg::Verdict::Run;
    UE_LOGI("%s: escape-probe: ui_keybinds_C::OnKeyDown on %p via %s: key=%s", kTag, c.object, Via(c).c_str(), KeyOf(c).c_str());
    return sg::Verdict::Run;
}

// A resume of a screen: its instance, and what called it.
sg::Verdict SayResume(const sg::Call& c, const char* what) {
    if (g_on) UE_LOGI("%s: escape-probe: %s::resume on %p via %s", kTag, what, c.object, Via(c).c_str());
    return sg::Verdict::Run;
}
sg::Verdict OnMenuResumePre(const sg::Call& c) { return SayResume(c, "ui_menu_C"); }
sg::Verdict OnSettingsResumePre(const sg::Call& c) { return SayResume(c, "ui_settings_C"); }
sg::Verdict OnBindsResumePre(const sg::Call& c) { return SayResume(c, "ui_keybinds_C"); }

// One watch: its row, tag and callbacks, and whether the gate took it.
struct G {
    const ue_wrap::facts::Function& row;
    int                             tag;
    sg::PreFn                       pre;
    sg::PostFn                      post;
    const char*                     label;
    bool                            registered = false;
    bool                            asked      = false;   // a refusal is final: asked once
};

G g_g[] = {
    {kRowMenuKey,        kTagMenuKey,        &OnMenuKeyPre,        &OnMenuKeyPost, "ui_menu_C.OnKeyDown"},
    {kRowMenuResume,     kTagMenuResume,     &OnMenuResumePre,     nullptr,        "ui_menu_C.resume"},
    {kRowSettingsResume, kTagSettingsResume, &OnSettingsResumePre, nullptr,        "ui_settings_C.resume"},
    {kRowBindsKey,       kTagBindsKey,       &OnBindsKeyPre,       nullptr,        "ui_keybinds_C.OnKeyDown"},
    {kRowBindsResume,    kTagBindsResume,    &OnBindsResumePre,    nullptr,        "ui_keybinds_C.resume"},
};

}  // namespace

std::optional<int32_t> ActiveIndex(void* menu) {
    void* const switcher = menu ? NS::DonorField(menu, L"switcher_widgets") : nullptr;
    void* const cls = R::FindClass(L"WidgetSwitcher");
    void* const fn = cls ? R::FindFunction(cls, L"GetActiveWidgetIndex") : nullptr;
    if (!switcher || !fn) return std::nullopt;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(switcher, f)) return std::nullopt;
    return f.Get<int32_t>(L"ReturnValue");
}

Pace Arm() {
    if (!g_hold) {
        g_hold = true;
        sg::Acquire(kHold);
    }
    // WatchName settles at the call; only a gate not installed yet is worth asking again.
    if (!sg::IsInstalled()) return Pace::Wait;
    for (G& g : g_g)
        if (!g.asked) {
            g.asked      = true;
            g.registered = sg::WatchName(g.row, g.tag, g.pre, g.post);
        }
    if (!g_said) {
        g_said = true;
        for (const G& g : g_g) {
            const char* state = !g.registered                        ? "NOT watchable: the gate refused the watch"
                                : sg::NameWatchLive(g.row, g.tag)    ? "watched, live"
                                                                     : "NOT watchable: the watch settled dead";
            UE_LOGI("%s: escape-probe: %s: %s", kTag, g.label, state);
        }
    }
    return Pace::Done;
}

void Begin() {
    g_on = true;
    UE_LOGI("%s: escape-probe: logging every call of the five watches from the posted Escape", kTag);
}

void End() {
    if (!g_hold) return;
    g_on = false;
    if (g_menuKey.set) UE_LOGW("%s: escape-probe: the last ui_menu_C::OnKeyDown (key=%s) ran no post", kTag, g_menuKey.key.c_str());
    g_menuKey = MenuKey();
    for (G& g : g_g) {
        if (g.registered) sg::UnwatchName(g.row, g.tag, g.pre, g.post);
        g.registered = false;
    }
    g_said = false;
    g_hold = false;
    sg::Release(kHold);
}

}  // namespace coop::dev::mod_settings_drill::detail::escape
