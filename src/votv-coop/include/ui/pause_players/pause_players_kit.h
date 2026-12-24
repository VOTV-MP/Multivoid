// ui/pause_players/pause_players_kit.h -- the widget shapes more than one part of the Players page builds: a framed row and a
// label-and-value row of a right panel, and one half of a row of two action buttons. Game thread only.

#pragma once

#include "ui/native_screen.h"
#include "ui/pause_players/pause_players_sizes.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"

namespace ui::pause_players::kit {

// A framed row of the column `col`, its content a horizontal box with 8 px beside and 4 above and below. Returns that box,
// null when a widget did not spawn; `outBox` takes the frame, what a caller collapses.
inline void* FramedRow(void* col, const ue_wrap::FLinearColor& fill, void** outBox) {
    namespace NS = ui::native_screen;
    namespace U = ue_wrap::umg;
    namespace P = ue_wrap::profile;
    void* const frame = NS::AddFramedBox(col, fill, sizes::kRingPx);
    void* const hb = frame ? NS::Spawn(L"HorizontalBox", frame) : nullptr;
    if (!hb) return nullptr;
    if (void* s = U::AddChild(frame, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 8.f, 4.f, 8.f, 4.f);
    }
    if (void* s = U::AddChild(col, frame)) NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 2.f);
    *outBox = frame;
    return hb;
}

// A framed row whose left text is `label` and whose right text is the value, the label `labelWeight` wide to the value's 1.
// Returns the value's text block, and the label's in `outLabel` for a label that changes.
inline void* ValueRow(void* col, const wchar_t* label, void** outBox, float labelWeight = 1.f, void** outLabel = nullptr) {
    namespace NS = ui::native_screen;
    void* const hb = FramedRow(col, NS::RowBg(), outBox);
    if (!hb) return nullptr;
    void* const labelText = NS::AddText(hb, label, 12, NS::Text(), NS::kJustLeft, labelWeight);
    if (outLabel) *outLabel = labelText;
    return NS::AddText(hb, L"", 12, NS::Value(), NS::kJustLeft, 1.f);
}

// One of the two halves of the row `row`: a cell that takes half its width and holds a button in a box of its own (`outBox`),
// so collapsing the box leaves the cell empty. `second` is the right half. Returns the button.
inline void* HalfButton(void* row, void* donorBtn, const wchar_t* label, bool second, void** outBox) {
    namespace NS = ui::native_screen;
    namespace P = ue_wrap::profile;
    void* const cell = NS::Spawn(L"HorizontalBox", row);
    if (!cell) return nullptr;
    void* const slot = NS::AddHFill(row, cell, 1.f, NS::kFill, NS::kCenter);
    if (slot && second) NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, sizes::kActionGapPx, 0.f, 0.f, 0.f);
    void* box = nullptr;
    void* const btn = NS::BuildSizedButton(cell, donorBtn, label, NS::kFooterBtnPx, 0.f, sizes::kActionH, &box);
    if (!btn || !box) return nullptr;
    NS::SetHSlot(NS::SlotOf(box), 1.f, NS::kFill, NS::kCenter);
    *outBox = box;
    return btn;
}

}  // namespace ui::pause_players::kit
