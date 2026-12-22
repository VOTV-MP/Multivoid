// ue_wrap/world/game_rules_list.cpp -- see ue_wrap/world/game_rules_list.h.

#include "ue_wrap/world/game_rules_list.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>

namespace ue_wrap::game_rules_list {
namespace {

namespace FT = ue_wrap::ftext_utils;
namespace GT = ue_wrap::game_thread;
namespace R = ue_wrap::reflection;
namespace U = ue_wrap::umg;
namespace GR = ue_wrap::game_rules;

constexpr wchar_t kClassPath[] = L"/Game/umg/interfaces/ui_gameRulesList.ui_gameRulesList_C";

// The row's button hover, a bound event of the row's Blueprint.
UE_FACT_FN(kRowRuleHover, "world_rules_window", L"uicomp_gameRuleSlot_C",
           L"BndEvt__ui_gameRuleSlot_Button_147_K2Node_ComponentBoundEvent_0_OnButtonHoverEvent__DelegateSignature",
           Declared);

// The row's controls a player could change a rule with, and its name, which carries the row's greyed look.
constexpr const wchar_t* kControls[] = {L"checkbox_rule", L"Slider_0", L"combobox_0", L"text_name"};

// UWidget::Visibility is ESlateVisibility: 1 Collapsed, 2 Hidden.
constexpr uint8_t kCollapsed = 1;
constexpr uint8_t kHidden = 2;
constexpr int kMaxParents = 8;   // a row sits a few panels under its category's body

struct ObjArray { void** data; int32_t num; int32_t max; };
struct RawString { const wchar_t* data; int32_t num; int32_t max; };

void*   g_hoverFunction = nullptr;
HoverFn g_hoverFn = nullptr;

// The pointer-typed property `name` of `obj`, or null.
void* ObjectField(void* obj, const wchar_t* name) {
    if (!obj) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    return off < 0 ? nullptr : *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(obj) + off);
}

template <class T>
T ValueField(void* obj, const wchar_t* name, T fallback) {
    if (!obj) return fallback;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    return off < 0 ? fallback : *reinterpret_cast<const T*>(reinterpret_cast<uint8_t*>(obj) + off);
}

std::wstring TextField(void* obj, const wchar_t* name) {
    if (!obj) return {};
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    return off < 0 ? std::wstring() : FT::FTextToString(reinterpret_cast<uint8_t*>(obj) + off);
}

std::wstring StringField(void* obj, const wchar_t* name) {
    const RawString s = ValueField<RawString>(obj, name, RawString{nullptr, 0, 0});
    if (!s.data || s.num <= 1 || s.num > 4096) return {};
    std::wstring out(static_cast<size_t>(s.num - 1), L'\0');
    if (!ue_wrap::SafeReadBytes(s.data, out.data(), out.size() * sizeof(wchar_t))) return {};
    return out;
}

// The bodies of the categories the game keeps from view.
std::vector<void*> HiddenBodies(void* list) {
    std::vector<void*> out;
    void* const scroll = ObjectField(list, L"scrollboxRoot");
    const int32_t count = scroll ? U::ChildCount(scroll) : 0;
    for (int32_t i = 0; i < count; ++i) {
        void* const area = U::ChildAt(scroll, i);
        if (!area || R::ClassNameOf(area) != L"ExpandableArea") continue;
        const uint8_t shown = ValueField<uint8_t>(area, L"Visibility", 0);
        if (shown != kCollapsed && shown != kHidden) continue;
        if (void* body = ObjectField(area, L"BodyContent")) out.push_back(body);
    }
    return out;
}

bool Under(void* widget, const std::vector<void*>& bodies) {
    void* w = widget;
    for (int i = 0; w && i < kMaxParents; ++i) {
        if (std::find(bodies.begin(), bodies.end(), w) != bodies.end()) return true;
        w = U::WidgetParent(w);
    }
    return false;
}

void Collapse(void* list, const wchar_t* name) {
    if (void* b = ObjectField(list, name)) ue_wrap::engine::SetWidgetVisibility(b, kCollapsed);
    else UE_LOGW("game_rules_list: the list holds no %ls -- it stays as it is", name);
}

// The list is a canvas: the scroll box ends 32 units above its bottom, where a bar (Image_0) stands under the two buttons. With
// all three gone the scroll box takes that height too.
void DropButtonBar(void* list) {
    for (const wchar_t* name : {L"button_save", L"button_reset", L"Image_0"}) Collapse(list, name);
    void* const slot = ObjectField(ObjectField(list, L"scrollboxRoot"), L"Slot");
    const float whole[4] = {0.f, 0.f, 0.f, 0.f};   // left, top, right, bottom of a slot anchored to the whole canvas
    if (!slot || !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", whole, sizeof(whole)))
        UE_LOGW("game_rules_list: the scroll box kept its height -- an empty strip stays under the rows");
}

void OnHover(void* self, void*, void*) {
    if (self && g_hoverFn) g_hoverFn(self);
}

}  // namespace

bool LoadClass() {
    static bool said = false;
    if (R::FindClass(kClassName)) return true;
    ue_wrap::asset_load::LoadObjectByPath(kClassPath);
    if (R::FindClass(kClassName)) return true;
    if (!said) UE_LOGE("game_rules_list: %ls could not be loaded", kClassName);
    said = true;
    return false;
}

std::vector<void*> Rows(void* list) {
    std::vector<void*> out;
    const ObjArray slots = ValueField<ObjArray>(list, L"slots", ObjArray{nullptr, 0, 0});
    if (!slots.data || slots.num <= 0 || slots.num > 256) return out;
    for (int32_t i = 0; i < slots.num; ++i)
        if (void* row = slots.data[i]; row && R::IsLive(row)) out.push_back(row);
    return out;
}

bool ReadRunningBytes(std::vector<uint8_t>& out) {
    void* const gi = ue_wrap::world_singleton::GameInstance();
    void* const cls = gi ? R::ClassOf(gi) : nullptr;
    const int32_t off = cls ? R::FindPropertyOffset(cls, L"gameRules") : -1;
    void* const st = cls ? R::PropertyInnerStruct(cls, L"gameRules") : nullptr;
    const int32_t size = st ? R::StructSize(st) : 0;
    if (off < 0 || size <= 0) return false;
    out.resize(static_cast<size_t>(size));
    return ue_wrap::SafeReadBytes(static_cast<uint8_t*>(gi) + off, out.data(), out.size());
}

bool ShowRunningRules(void* list) {
    static bool said = false;
    std::vector<uint8_t> rules;
    void* const fn = list ? R::FindFunction(R::ClassOf(list), L"load") : nullptr;
    bool ok = fn && ReadRunningBytes(rules);
    if (ok) {
        ue_wrap::ParamFrame f(fn);
        ok = f.valid() && f.SetRaw(L"copy", rules.data(), static_cast<int32_t>(rules.size())) && ue_wrap::Call(list, f);
    }
    if (!ok && !said) {
        said = true;
        UE_LOGE("game_rules_list: the list did not take the running rules");
    }
    return ok;
}

void MakeReadOnly(void* list, const std::vector<void*>& rows) {
    DropButtonBar(list);
    for (void* row : rows)
        for (const wchar_t* name : kControls)
            if (void* control = ObjectField(row, name)) U::SetWidgetEnabled(control, false);
}

bool ControlsDisabled(void* row) {
    for (const wchar_t* name : kControls) {
        const auto enabled = U::WidgetIsEnabled(ObjectField(row, name));
        if (!enabled || *enabled) return false;
    }
    return true;
}

bool ReadRows(void* list, std::vector<Row>& out) {
    out.clear();
    const std::vector<void*> widgets = Rows(list);
    if (widgets.empty()) return false;
    const std::vector<void*> hidden = HiddenBodies(list);
    out.reserve(widgets.size());
    for (void* w : widgets) {
        Row row;
        row.widget = w;
        row.index = ValueField<int32_t>(w, L"variableIndex", 0);
        row.name = TextField(w, L"displayName");
        row.hidden = Under(w, hidden);
        // The row's own switch: 0 a checkbox, 1 a slider, 2 a combo box.
        switch (ValueField<int32_t>(w, L"variableType", 0)) {
            case 1:
                row.kind = GR::Kind::Float;
                row.value = TextField(ObjectField(w, L"txt_slider"), L"Text");
                break;
            case 2:
                row.kind = GR::Kind::Enum;
                row.value = StringField(ObjectField(w, L"combobox_0"), L"SelectedOption");
                break;
            default:
                row.kind = GR::Kind::Bool;
                row.checked = ValueField<uint8_t>(ObjectField(w, L"checkbox_rule"), L"CheckedState", 0) == 1;
                break;
        }
        out.push_back(std::move(row));
    }
    return true;
}

std::wstring Description(void* row) { return TextField(row, L"description"); }

bool WatchHover(void* row, HoverFn fn) {
    UnwatchHover();
    if (!row || !fn) return false;
    const ue_wrap::facts::Resolved target = ue_wrap::facts::ResolveOn(kRowRuleHover, R::ClassOf(row));
    if (!target) {
        UE_LOGW("game_rules_list: the rows have no hover event -- a rule's description does not show on hover");
        return false;
    }
    g_hoverFn = fn;
    if (!GT::RegisterPostObserver(target, &OnHover)) {
        UE_LOGW("game_rules_list: the observer table is full -- a rule's description does not show on hover");
        g_hoverFn = nullptr;
        return false;
    }
    g_hoverFunction = target.Fn();
    return true;
}

void UnwatchHover() {
    if (g_hoverFunction) GT::UnregisterObservers(g_hoverFunction, &OnHover);
    g_hoverFunction = nullptr;
    g_hoverFn = nullptr;
}

}  // namespace ue_wrap::game_rules_list
