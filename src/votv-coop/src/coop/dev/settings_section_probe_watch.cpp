// coop/dev/settings_section_probe_watch.cpp -- the settings-section probe's script-gate post watches, the byte comparison of
// the game's settingsCopy, and the row read-back. See coop/dev/settings_section_probe.h.

#include "settings_section_probe_detail.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace coop::dev::settings_section_probe::detail {

Section& Sec() {
    static Section s;
    return s;
}

Events& Ev() {
    static Events e;
    return e;
}

namespace watch {
namespace {

namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;

// Every callback below runs on the game thread (the VM loop runs the Blueprint handlers there), so Events, Section and the
// baseline are touched with no lock.

// Held while the watches stand: the gate runs only while something holds it, and this probe runs outside a session.
std::unique_ptr<SG::Hold> g_hold;

UE_FACT_FN(kRowStart, "settings_section_probe", L"ui_settings_C", L"start", Declared);
UE_FACT_FN(kRowApply, "settings_section_probe", L"ui_settings_C",
           L"BndEvt__button_apply_K2Node_ComponentBoundEvent_2_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kRowCheck, "settings_section_probe", L"uicomp_settingsSlot_C",
           L"BndEvt__CheckBox_vres_K2Node_ComponentBoundEvent_1_OnCheckBoxComponentStateChanged__DelegateSignature", Declared);
UE_FACT_FN(kRowSlider, "settings_section_probe", L"uicomp_settingsSlot_C",
           L"BndEvt__slider_v_res_K2Node_ComponentBoundEvent_0_OnFloatValueChangedEvent__DelegateSignature", Declared);
UE_FACT_FN(kRowCombo, "settings_section_probe", L"uicomp_settingsSlot_C",
           L"BndEvt__ui_settingsSlot_comboBox_dropbox_K2Node_ComponentBoundEvent_8_OnSelectionChangedEvent__DelegateSignature",
           Declared);
UE_FACT_FN(kRowText, "settings_section_probe", L"uicomp_settingsSlot_C",
           L"BndEvt__ui_settingsSlot_textbox_K2Node_ComponentBoundEvent_13_OnEditableTextBoxCommittedEvent__DelegateSignature",
           Declared);

// The baseline: settingsCopy's bytes right after the rows were added (or the screen re-copied them at its start).
std::vector<uint8_t> g_base;

struct Layout {
    int32_t off = -1;
    int32_t size = 0;
    void*   type = nullptr;
};

// Where settingsCopy sits in the screen and how big it is, from reflection.
bool SettingsLayout(void* settings, Layout& out) {
    void* cls = R::ClassOf(settings);
    out.off = R::FindPropertyOffset(cls, L"settingsCopy");
    out.type = R::PropertyInnerStruct(cls, L"settingsCopy");
    out.size = out.type ? R::StructSize(out.type) : 0;
    return out.off >= 0 && out.size > 0;
}

bool Read(std::vector<uint8_t>& out) {
    void* settings = Sec().settings.Get();
    Layout l;
    if (!settings || !SettingsLayout(settings, l)) return false;
    const uint8_t* p = static_cast<const uint8_t*>(settings) + l.off;
    out.assign(p, p + l.size);
    return true;
}

// The member of settingsCopy that holds byte `at`, as its reflected name.
std::string MemberAt(void* settings, int32_t at) {
    Layout l;
    if (!settings || !SettingsLayout(settings, l)) return "?";
    for (const auto& f : R::EnumerateStructFields(l.type))
        if (at >= f.offset && at < f.offset + f.size) return calls::Narrow(f.name);
    return "?";
}

// The comparison against the baseline, said on the log. `at` names the moment.
Snap Compare(const char* at, std::string& where) {
    where.clear();
    std::vector<uint8_t> now;
    if (g_base.empty() || !Read(now)) {
        UE_LOGW("%s: GAME SETTINGS UNREADABLE, read at %s", kTag, at);
        return Snap::Unread;
    }
    if (now.size() == g_base.size() && std::memcmp(now.data(), g_base.data(), now.size()) == 0) {
        UE_LOGI("%s: GAME SETTINGS UNCHANGED (%zu bytes, read at %s)", kTag, now.size(), at);
        return Snap::Unchanged;
    }
    size_t d = 0;
    while (d < now.size() && d < g_base.size() && now[d] == g_base[d]) ++d;
    char buf[200];
    std::snprintf(buf, sizeof(buf), "offset %zu (member %s)", d, MemberAt(Sec().settings.Get(), static_cast<int32_t>(d)).c_str());
    where = buf;
    UE_LOGW("%s: GAME SETTINGS CHANGED at %s, read at %s", kTag, where.c_str(), at);
    return Snap::Changed;
}

// Whether `screen` is the one the gamemode's menu shows (its umg_settings): the main menu's in the menu level, the pause
// menu's in a world.
bool IsShown(void* screen) {
    void* menu = ue_wrap::ui_menu::GamemodeMenu();
    return menu && screen && ui::native_screen::DonorField(menu, L"umg_settings") == screen;
}

void OnStartPost(const SG::Call& c) {
    Events& ev = Ev();
    Section& s = Sec();
    ++ev.startSeq;
    if (!c.object) return;
    if (s.built && s.settings.Is(c.object)) {
        Baseline();   // start() copied the saved settings in again; our rows were not touched by it
        return;
    }
    // Another screen started while ours stands: it takes the section over only when ours is gone or it is the shown one.
    if (s.built && s.settings.Get() && !IsShown(c.object)) return;
    s = Section();
    s.settings.Set(c.object);
    g_base.clear();
    ev.pendingBuild = true;
}

void OnRowPost(const SG::Call& c) {
    Events& ev = Ev();
    const Section& s = Sec();
    int which = -1;
    for (int i = 0; i < kRows; ++i)
        if (s.row[i].Is(c.object)) which = i;
    if (which < 0) {
        ++ev.foreign;
        return;
    }
    // A call of ours is no change, except the one the drill makes on purpose around a set (acceptOurs).
    if (c.fromOurCode && !ev.acceptOurs) {
        ++ev.ours;
        return;
    }
    const std::string value = ReadBack(static_cast<Row>(which));
    UE_LOGI("%s: CHANGE %s %s%s", kTag, kRowName[which], value.c_str(), c.fromOurCode ? " (set, not clicked)" : "");
    ev.lastSet = c.fromOurCode;
    ev.lastRow = which;
    ev.lastValue = value;
    ev.lastSnap = Compare("a change", ev.lastWhere);
    ++ev.changeSeq;
}

void OnApplyPost(const SG::Call& c) {
    Events& ev = Ev();
    if (!Sec().settings.Is(c.object)) {
        ++ev.foreign;
        return;
    }
    UE_LOGI("%s: APPLY", kTag);
    std::string where;
    ev.applySnap = Compare("apply", where);
    ++ev.applySeq;
}

// One watch: registered with the gate, then asked each tick until it settles live or dead.
struct W {
    const ue_wrap::facts::Function& row;
    const char*                     label;
    int                             tag;
    SG::PostFn                      post;
    bool                            registered = false;
    bool                            settled = false;
    bool                            live = false;
};

W g_w[] = {
    {kRowStart,  "ui_settings_C.start",              0x53535001, &OnStartPost},
    {kRowApply,  "ui_settings_C.button_apply",       0x53535002, &OnApplyPost},
    {kRowCheck,  "uicomp_settingsSlot_C.checkbox",   0x53535003, &OnRowPost},
    {kRowSlider, "uicomp_settingsSlot_C.int slider", 0x53535004, &OnRowPost},
    {kRowCombo,  "uicomp_settingsSlot_C.combo",      0x53535005, &OnRowPost},
    {kRowText,   "uicomp_settingsSlot_C.text box",   0x53535006, &OnRowPost},
};

// The shape of kerfur_seat_probe's InstallWatch: a refused registration is asked again while the gate is not armed.
void InstallOne(W& w) {
    if (w.settled) return;
    if (!w.registered) w.registered = SG::WatchName(w.row, w.tag, nullptr, w.post);
    if (!w.registered) {
        if (SG::IsInstalled()) {
            w.settled = true;
            UE_LOGE("%s: watch '%s' NOT live: the gate refused the registration", kTag, w.label);
        }
        return;
    }
    SG::ResolvePendingNames();
    if (SG::NameWatchLive(w.row, w.tag)) {
        w.settled = true;
        w.live = true;
        UE_LOGI("%s: watch '%s' live", kTag, w.label);
    } else if (SG::NameWatchSettled(w.row, w.tag)) {
        w.settled = true;
        UE_LOGE("%s: watch '%s' NOT live: its name resolved dead", kTag, w.label);
    }
}

}  // namespace

void Install() {
    if (!g_hold) g_hold = std::make_unique<SG::Hold>("settings-section-probe");
    for (W& w : g_w) InstallOne(w);
}

State Poll(const char** deadWhich) {
    bool pending = false;
    for (const W& w : g_w) {
        if (!w.settled) pending = true;
        else if (!w.live) {
            *deadWhich = w.label;
            return State::Dead;
        }
    }
    return pending ? State::Pending : State::Live;
}

bool Baseline() {
    if (!Read(g_base)) {
        g_base.clear();
        UE_LOGW("%s: the baseline of the game's settings could not be read", kTag);
        return false;
    }
    UE_LOGI("%s: baseline of the game's settings taken (%zu bytes)", kTag, g_base.size());
    return true;
}

std::string ReadBack(Row r) {
    void* ctl = Sec().ctl[r].Get();
    if (!ctl) return "?";
    char buf[48];
    switch (r) {
    case kCheck: {
        bool v = false;
        return calls::GetBool(ctl, L"CheckBox", L"IsChecked", v) ? (v ? "true" : "false") : "?";
    }
    case kSlider: {
        float v = 0.f;
        if (!calls::GetFloat(ctl, L"Slider", L"GetValue", v)) return "?";
        std::snprintf(buf, sizeof(buf), "%g", static_cast<double>(v));
        return buf;
    }
    case kCombo: {
        std::wstring v;
        return calls::GetString(ctl, L"ComboBoxString", L"GetSelectedOption", v) ? calls::Narrow(v) : "?";
    }
    case kText: {
        std::wstring v;
        return calls::GetText(ctl, L"EditableTextBox", L"GetText", v) ? calls::Narrow(v) : "?";
    }
    case kRows:
        break;
    }
    return "?";
}

void Close() {
    const Events& ev = Ev();
    UE_LOGI("%s: handler calls of rows that are not ours: %llu (not logged one by one); of ours inside a call of ours: %llu",
            kTag, static_cast<unsigned long long>(ev.foreign), static_cast<unsigned long long>(ev.ours));
    // The verdict is the end of the probe: the watches and the gate hold go back, as pause_menu_probe's Release does.
    for (W& w : g_w) {
        if (w.registered) SG::UnwatchName(w.row, w.tag, nullptr, w.post);
        w.registered = false;
        w.settled = false;
        w.live = false;
    }
    g_hold.reset();
}

}  // namespace watch
}  // namespace coop::dev::settings_section_probe::detail
