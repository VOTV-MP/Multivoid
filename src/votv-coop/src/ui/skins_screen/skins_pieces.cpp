// ui/skins_screen/skins_pieces.cpp -- the pieces the Skins screen's two tabs are built of: a band of the window, a
// pane's framed column, its lines of text, the figure's picture and the box that says Worn. See
// ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <optional>

namespace ui::skins_screen::detail {
namespace {

namespace NS = ui::native_screen;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;

}  // namespace

void* BuildBand(void* column, float height, void** outBox) {
    void* const box = NS::Spawn(L"SizeBox", column);
    void* const row = box ? NS::Spawn(L"HorizontalBox", box) : nullptr;
    if (!row) return nullptr;
    U::SetSizeBoxHeight(box, height);
    U::SetContent(box, row);
    if (void* const slot = NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
    if (outBox) *outBox = box;
    return row;
}

void* BuildPaneColumn(void* holder) {
    void* const frame = NS::AddFramedBox(holder, NS::Panel(), 2.f);
    void* const column = frame ? NS::Spawn(L"VerticalBox", frame) : nullptr;
    if (!column) return nullptr;
    if (void* const slot = U::AddChild(frame, column)) {
        constexpr float kIn = NS::kNativeRingPx + kPanePadPx;
        U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(slot, P::off::UOverlaySlot_Padding, kIn, kIn, kIn, kIn);
    }
    U::SetContent(holder, frame);
    return column;
}

void* Line(void* column, int size, const ue_wrap::FLinearColor& colour, float top) {
    void* const text = NS::AddText(column, L"", size, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    U::SetAutoWrapText(text, true);
    NS::SetSlotPadding(NS::SlotOf(text), P::off::UVerticalBoxSlot_Padding, 0.f, top, 0.f, 0.f);
    return text;
}

void Say(void* line, const char* utf8) {
    const bool any = utf8 && *utf8;
    if (any) E::SetWidgetText(line, Wide(utf8).c_str());
    E::SetWidgetVisibility(line, any ? 3 : 1);
}

std::wstring Said(void* line) {
    std::wstring out;
    if (line && ue_wrap::umg::WidgetVisibility(line) != std::optional<uint8_t>(1))
        ui::mod_settings::calls::GetText(line, L"TextBlock", L"GetText", out);
    return out;
}

void* BuildFigure(void* column, void** picture) {
    void* const box = NS::Spawn(L"SizeBox", column);
    void* const layers = box ? NS::Spawn(L"Overlay", box) : nullptr;
    void* const face = layers ? NS::Spawn(L"Image", layers) : nullptr;
    *picture = face ? NS::Spawn(L"Image", layers) : nullptr;
    if (!*picture) return nullptr;
    U::SetImageTintRaw(face, NS::RowBg());
    for (void* const image : {face, *picture}) {
        E::SetWidgetVisibility(image, 3);
        if (void* const slot = U::AddChild(layers, image))
            U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    }
    U::SetSizeBoxWidth(box, kFigureW);
    U::SetSizeBoxHeight(box, kFigureH);
    U::SetContent(box, layers);
    NS::AddVFill(column, box, 0.f, NS::kCenter, NS::kTop);
    return box;
}

void* BuildWornBox(void* column) {
    void* const box = NS::Spawn(L"SizeBox", column);
    void* const frame = box ? NS::AddFramedBox(box, NS::RowBg(), 2.f) : nullptr;
    void* const word = frame ? NS::Spawn(L"TextBlock", frame) : nullptr;
    if (!word) return nullptr;
    U::StyleTextBlock(word, NS::kPickListBtnPx, NS::Good(), NS::kJustCenter);
    E::SetWidgetText(word, Wide(l10n::T("Worn")).c_str());
    E::SetWidgetVisibility(word, 3);
    if (void* const slot = U::AddChild(frame, word))
        U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
    U::SetSizeBoxHeight(box, kWearH);
    U::SetContent(box, frame);
    if (void* const slot = NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 0.f);
    return box;
}

}  // namespace ui::skins_screen::detail
