// coop/dev/settings_section_probe_build.cpp -- the settings-section probe's section: four of the game's own settings rows
// inside an expandable area of ours, added to the end of ui_settings_C's scroll box. See coop/dev/settings_section_probe.h.

#include "settings_section_probe_detail.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

namespace coop::dev::settings_section_probe::detail::build {
namespace {

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;

// One row: its variableType (the slot's WidgetSwitcher child: 0 integer slider, 1 checkbox, 4 text box, 5 combo), the
// label, and the field of the slot that holds the control a player presses.
struct Spec {
    Row            row;
    int32_t        type;
    const wchar_t* label;
    const wchar_t* control;
};
constexpr Spec kSpecs[kRows] = {
    {kCheck,  1, L"Multivoid checkbox", L"CheckBox_vres"},
    {kSlider, 0, L"Multivoid slider",   L"slider_v_res"},
    {kCombo,  5, L"Multivoid combo",    L"comboBox_dropbox"},
    {kText,   4, L"Multivoid text",     L"textbox"},
};

// A uicomp_settingsSlot_C made the way the game's own tree makes a widget of a Blueprint class; null when it was not.
void* CreateRow(void* settings) {
    void* cls = R::FindClass(L"uicomp_settingsSlot_C");
    void* wbl = R::FindClassDefaultObject(L"WidgetBlueprintLibrary");
    void* fn = wbl ? R::FindFunction(R::ClassOf(wbl), L"Create") : nullptr;
    if (!cls || !fn) return nullptr;
    ue_wrap::ParamFrame f(fn);
    void* noPlayer = nullptr;
    if (!f.valid() || !f.Set(L"WorldContextObject", settings) || !f.Set(L"WidgetType", cls) ||
        !f.Set(L"OwningPlayer", noPlayer) || !ue_wrap::Call(wbl, f))
        return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

// The fields the game's own begin() and set() would fill from its tree. The row's parent is the real screen, so its hover
// text and its handlers' calls into the screen find an object.
bool Configure(const Spec& s, void* row, void* settings, bool red) {
    const int32_t index = red && s.row == kCheck ? kRedIndex : kFreeIndex;
    bool ok = calls::WriteInt(row, L"variableIndex", index) && calls::WriteInt(row, L"variableType", s.type) &&
              calls::WriteName(row, L"specialCase", kSpecialCase) && calls::WritePtr(row, L"parent", settings) &&
              calls::WriteText(row, L"name", s.label);
    if (s.row == kSlider)
        ok = ok && calls::WriteInt(row, L"min", static_cast<int32_t>(kSliderMin)) &&
             calls::WriteInt(row, L"max", static_cast<int32_t>(kSliderMax));
    return ok;
}

// The row's visible value, set by hand: a programmatic set raises no change event of the row's.
bool SetValue(Row r, void* ctl) {
    switch (r) {
    case kCheck:
        return calls::SetBool(ctl, L"CheckBox", L"SetIsChecked", L"InIsChecked", false);
    case kSlider:
        return calls::SetFloat(ctl, L"Slider", L"SetMinValue", L"InValue", kSliderMin) &&
               calls::SetFloat(ctl, L"Slider", L"SetMaxValue", L"InValue", kSliderMax) &&
               calls::SetFloat(ctl, L"Slider", L"SetValue", L"InValue", kSliderStart);
    case kCombo:
        for (const wchar_t* option : kComboOptions)
            if (!calls::SetString(ctl, L"ComboBoxString", L"AddOption", L"Option", option)) return false;
        return calls::SetString(ctl, L"ComboBoxString", L"SetSelectedOption", L"Option", kComboOptions[0]);
    case kText:
        return calls::SetText(ctl, L"EditableTextBox", L"SetText", L"InText", kTextStart);
    case kRows:
        break;
    }
    return false;
}

}  // namespace

bool Make(void* settings, bool red, const char** why) {
    Section& sec = Sec();
    void* scroll = NS::DonorField(settings, L"scrollboxRoot");
    void* area = scroll ? NS::Spawn(L"ExpandableArea", scroll) : nullptr;
    void* header = area ? NS::Spawn(L"TextBlock", area) : nullptr;
    void* body = area ? NS::Spawn(L"VerticalBox", area) : nullptr;
    if (!scroll || !area || !header || !body) {
        *why = "the scroll box, the expandable area, its header or its body could not be made";
        return false;
    }
    U::StyleTextBlock(header, NS::kBtnFontPx, NS::Text(), NS::kJustLeft);
    E::SetWidgetText(header, L"Multivoid");

    for (const Spec& s : kSpecs) {
        void* row = CreateRow(settings);
        void* ctl = row ? NS::DonorField(row, s.control) : nullptr;
        if (!row || !ctl) {
            *why = "a uicomp_settingsSlot_C row or its control could not be made";
            return false;
        }
        if (!Configure(s, row, settings, red) || !SetValue(s.row, ctl)) {
            *why = "a row's fields or its visible value could not be set";
            return false;
        }
        // beginCalc is the row's own Construct step: the label, the switcher's page, the value box's visibility.
        if (!calls::Void(row, nullptr, L"beginCalc") || !U::AddChild(body, row)) {
            *why = "a row could not be initialised or attached";
            return false;
        }
        sec.row[s.row].Set(row);
        sec.ctl[s.row].Set(ctl);
    }

    // The area builds its Slate from these two fields when it is attached, so they are set first.
    if (!calls::WritePtr(area, L"HeaderContent", header) || !calls::WritePtr(area, L"BodyContent", body) ||
        !U::AddChild(scroll, area)) {
        *why = "the area's header and body could not be set or the area attached";
        return false;
    }
    calls::SetBool(area, L"ExpandableArea", L"SetIsExpanded", L"IsExpanded", true);

    sec.settings.Set(settings);
    sec.scroll.Set(scroll);
    sec.area.Set(area);
    sec.built = true;
    sec.red = red;
    UE_LOGI("%s: BUILT the section in %p: 4 rows, variableIndex %d (check %d), specialCase %ls", kTag, settings,
            kFreeIndex, red ? kRedIndex : kFreeIndex, kSpecialCase);
    return true;
}

}  // namespace coop::dev::settings_section_probe::detail::build
