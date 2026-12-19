// ui/native_screen_footer.cpp -- see ui/native_screen_footer.h.

#include "ui/native_screen_footer.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"

namespace ui::native_screen {
namespace {

namespace P = ue_wrap::profile;

// A sized button of the footer with the gap after it. Null, logged, when it did not build.
void* Button(void* footer, void* donorBtn, const wchar_t* label, int32_t px, float w, void** outBox) {
    void* btn = BuildSizedButton(footer, donorBtn, label, px, w, kFooterBtnH, outBox);
    if (!btn) UE_LOGE("native_screen_footer: could not build a footer button -- the footer would ship with a hole");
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

void* BuildFooterPrimary(void* footer, void* donorBtn, const wchar_t* label) {
    // The spacer takes the rest of the row, so the button sits at the right edge.
    void* spacer = Spawn(L"SizeBox", footer);
    if (!spacer) return nullptr;
    AddHFill(footer, spacer, 1.f, kFill, kFill);
    void* box = nullptr;
    void* btn = Button(footer, donorBtn, label, kFooterPrimaryPx, kFooterPrimaryW, &box);
    if (btn) SetHSlot(SlotOf(box), 0.f, kRight, kCenter);
    return btn;
}

}  // namespace ui::native_screen
