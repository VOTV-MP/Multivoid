// ui/native_screen_footer.cpp -- see ui/native_screen_footer.h.

#include "ui/native_screen_footer.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

namespace ui::native_screen {
namespace {

namespace P = ue_wrap::profile;
namespace U = ue_wrap::umg;

// A button of the footer, at least `minW` wide, so short words give equal buttons and a long one widens its own. Null,
// logged, when it did not build.
void* Button(void* footer, void* donorBtn, const wchar_t* label, int32_t px, float minW, void** outBox) {
    void* btn = BuildSizedButton(footer, donorBtn, label, px, 0.f, kFooterBtnH, outBox);
    if (!btn) UE_LOGE("native_screen_footer: could not build a footer button -- the footer would ship with a hole");
    else if (!U::SetSizeBoxMinWidth(*outBox, minW))
        UE_LOGW("native_screen_footer: a footer button's least width did not set -- it is only as wide as its label");
    return btn;
}

}  // namespace

void* BuildFooterBack(void* footer, void* donorBtn, const wchar_t* label) {
    void* box = nullptr;
    void* btn = Button(footer, donorBtn, label, kFooterBtnPx, kFooterSideW, &box);
    if (btn) SetSlotPadding(SlotOf(box), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kFooterGapPx, 0.f);
    return btn;
}

void* BuildFooterSecondary(void* footer, void* donorBtn, const wchar_t* label) {
    return BuildFooterBack(footer, donorBtn, label);
}

void* BuildFooterStatus(void* footer) {
    // A box of its own that takes the rest of the row and centres its lines, so they never share space with a button; text
    // in it wraps at its edge, and what still overflows is clipped there.
    void* col = Spawn(L"VerticalBox", footer);
    if (!col) {
        UE_LOGE("native_screen_footer: could not build the footer's status slot");
        return nullptr;
    }
    if (void* slot = AddHFill(footer, col, 1.f, kFill, kCenter))
        SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kFooterGapPx, 0.f);
    U::SetClipping(col, 1);   // EWidgetClipping::ClipToBounds
    return col;
}

void* BuildFooterPrimary(void* footer, void* donorBtn, const wchar_t* label) {
    void* box = nullptr;
    void* btn = Button(footer, donorBtn, label, kFooterPrimaryPx, kFooterPrimaryW, &box);
    if (btn) SetHSlot(SlotOf(box), 0.f, kRight, kCenter);
    return btn;
}

bool SetFooterButtonEnabled(void* button, bool enabled) {
    if (!U::SetWidgetEnabled(button, enabled)) return false;
    // A button's one child is its label (BuildButton): its colour follows the state, so no second look is ever drawn for it.
    if (void* label = U::ChildAt(button, 0))
        ue_wrap::engine::SetTextBlockColorDispatch(label, enabled ? BtnLabel() : Dim());
    return true;
}

bool SetFooterButtonShown(void* button, bool shown) {
    // BuildSizedButton's tree: the button sits in a HorizontalBox inside the SizeBox that carries the width and the gap.
    void* const box = U::WidgetParent(U::WidgetParent(button));
    // ESlateVisibility::SelfHitTestInvisible is the layout boxes' own, Collapsed leaves the row.
    return box && ue_wrap::engine::SetWidgetVisibility(box, shown ? 4 : 1);
}

std::optional<bool> FooterButtonShown(void* button) {
    void* const box = U::WidgetParent(U::WidgetParent(button));
    const auto v = box ? U::WidgetVisibility(box) : std::nullopt;
    if (!v) return std::nullopt;
    return *v != 1 && *v != 2;   // neither Collapsed nor Hidden
}

}  // namespace ui::native_screen
