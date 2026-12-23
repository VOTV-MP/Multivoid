// ui/mod_settings/mod_settings_combo_width.cpp -- see mod_settings_combo_width.h. A drop-down is only as wide as the word it
// shows, so the engine measures every choice: under the drop-down, in one overlay with it, lies each choice as a hidden line of
// text in the drop-down's face and size, in the room the drop-down keeps around its word. An overlay is as wide as its widest
// child.

#include "mod_settings_combo_width.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"
#include "ui/native_screen.h"

#include <cstddef>

namespace ui::mod_settings::detail::combo_width {
namespace {

namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;

// The game's own, from uicomp_settingsSlot_C's tree: the drop-down's canvas slot is 125 by 32, and its face is font_ui 12.
constexpr float kGameWidth = 125.f;
constexpr float kSlotHeight = 32.f;
constexpr int32_t kChoicePx = 12;
// The room the drop-down keeps beside its word: its padding at the left, and its padding and arrow at the right.
constexpr float kBeforeWordPx = 4.f;
constexpr float kAfterWordPx = 24.f;
constexpr uint8_t kHidden = 2;                // ESlateVisibility: not drawn, still measured
constexpr uint8_t kSelfHitTestInvisible = 4;  // ... takes no pointer itself, so the row under the empty room keeps its hover

}  // namespace

bool Reshape(void* combo, const char** why) {
    *why = "a drop-down's own box could not be made";
    void* const canvas = U::WidgetParent(combo);
    void* const half = canvas ? NS::Spawn(L"HorizontalBox", canvas) : nullptr;
    void* const size = half ? NS::Spawn(L"SizeBox", half) : nullptr;
    void* const over = size ? NS::Spawn(L"Overlay", size) : nullptr;
    void* const words = over ? NS::Spawn(L"Overlay", over) : nullptr;
    if (!words || !U::RemoveChild(canvas, combo)) return false;
    void* const wordsSlot = U::AddChild(over, words);
    void* const comboSlot = U::AddChild(over, combo);
    if (!wordsSlot || !comboSlot || !U::SetContent(size, over) || !U::SetSizeBoxMinWidth(size, kGameWidth)) return false;
    NS::SetSlotPadding(wordsSlot, P::off::UOverlaySlot_Padding, kBeforeWordPx, 0.f, kAfterWordPx, 0.f);
    U::SetSlotAlign(comboSlot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    void* const sizeSlot = U::AddChild(half, size);
    if (!sizeSlot) return false;
    NS::SetHSlot(sizeSlot, 1.f, NS::kRight, NS::kFill);
    void* const slot = U::AddChild(canvas, half);
    const float anchors[4] = {0.5f, 0.f, 1.f, 0.f};  // the right half of the row
    const float place[4] = {0.f, 0.f, 0.f, kSlotHeight};
    if (!slot || !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", place, sizeof(place)))
        return false;
    for (void* w : {half, size, over, words}) E::SetWidgetVisibility(w, kSelfHitTestInvisible);
    return true;
}

void Fit(void* combo, const std::vector<Option>& choices) {
    void* const words = U::ChildAt(U::WidgetParent(combo), 0);
    bool fitted = words && U::ClearChildren(words);
    for (size_t i = 0; fitted && i < choices.size(); ++i) {
        void* const text = NS::Spawn(L"TextBlock", words);
        fitted = text && U::StyleTextBlock(text, kChoicePx, NS::Text(), NS::kJustLeft, U::FontFace::Ui) &&
                 E::SetWidgetText(text, choices[i].label.c_str()) && E::SetWidgetVisibility(text, kHidden) &&
                 U::AddChild(words, text) != nullptr;
    }
    if (!fitted)
        UE_LOGW("mod-settings: a drop-down's choices could not be measured -- it is as wide as the choice it shows");
}

}  // namespace ui::mod_settings::detail::combo_width
