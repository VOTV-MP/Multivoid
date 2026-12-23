// ui/native_screen_rows.cpp -- see ui/native_screen_rows.h.

#include "ui/native_screen_rows.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

namespace ui::native_screen_rows {
namespace {

namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;

// A SizeBox of one fixed height holding `content`, in `column` (a VerticalBox), full width. Null when it did not spawn.
void* FixedHeight(void* column, void* content, float heightPx) {
    void* const box = NS::Spawn(L"SizeBox", column);
    if (!box || !content) return nullptr;
    U::SetSizeBoxHeight(box, heightPx);
    U::SetContent(box, content);
    NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop);
    return box;
}

// The flat frame's width when the game's border brush is not there (the kit's fallback, as the other windows' sections).
constexpr float kFlatBorderPx = 2.f;

// The value button's box: the light grey of the game's combo (the scrollbar thumb's #D4D4D4, the palette's one light grey)
// with the answer centred in dark text.
constexpr int32_t kComboTextPx = 14;

constexpr const wchar_t* kCheckedPath   = L"/Game/textures/ui/ui_checkbox_check.ui_checkbox_check";
constexpr const wchar_t* kUncheckedPath = L"/Game/textures/ui/ui_checkbox_uncheck.ui_checkbox_uncheck";

}  // namespace

// #7C7C7C, the game's divider (docs/votv-ui-style.md, Settings).
void* AddDivider(void* column) {
    void* const line = NS::Spawn(L"Image", column);
    if (!line) return nullptr;
    U::SetImageTintRaw(line, NS::Srgb(0x7C, 0x7C, 0x7C));
    return FixedHeight(column, line, kDividerPx);
}

void* BuildSection(void* parent, const wchar_t* title) {
    void* const box = NS::AddFramedBox(parent, NS::Panel(), kFlatBorderPx);
    void* const col = box ? NS::Spawn(L"VerticalBox", box) : nullptr;
    if (!box || !col) return nullptr;
    if (void* s = U::AddChild(box, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    if (title) NS::AddText(col, title, 18, NS::Accent(), NS::kJustLeft, 0.f);
    NS::AddVFill(parent, box, 0.f, NS::kFill, NS::kTop);
    return col;
}

bool BuildRow(void* section, const wchar_t* label, Row& out) {
    void* const hbox = NS::Spawn(L"HorizontalBox", section);
    if (!hbox || !FixedHeight(section, hbox, kRowPx)) return false;
    // The label takes the slack, so the control sits at the right edge.
    out.label = NS::AddText(hbox, label, 16, NS::Accent(), NS::kJustLeft, 1.f);
    out.controls = hbox;
    AddDivider(section);
    return out.label != nullptr;
}

void* BuildValueButton(const Row& row, const wchar_t* text, float width) {
    if (!row.controls) return nullptr;
    void* const box = NS::Spawn(L"SizeBox", row.controls);
    void* const btn = box ? NS::Spawn(P::name::ButtonClass, box) : nullptr;
    void* const face = btn ? NS::AddFramedBox(btn, NS::Srgb(0xD4, 0xD4, 0xD4), kFlatBorderPx) : nullptr;
    void* const line = face ? NS::Spawn(L"HorizontalBox", face) : nullptr;
    // No arrow: a click flips to the next answer, and an arrow would promise a list. The menu font has no U+25BE either (rig hsB5).
    void* const answer = line ? NS::AddText(line, text, kComboTextPx, NS::Black(), NS::kJustCenter, 1.f) : nullptr;
    if (!answer) return nullptr;
    if (void* s = U::AddChild(face, line)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 6.f, 0.f, 6.f, 0.f);
    }
    if (!U::WrapFlat(btn, face)) return nullptr;
    U::SetSizeBoxWidth(box, width);
    U::SetSizeBoxHeight(box, kComboH);
    U::SetContent(box, btn);
    NS::AddHFill(row.controls, box, 0.f, NS::kRight, NS::kCenter);
    return btn;
}

void* ValueTextBlock(void* valueButton) {
    // The button's one child is the framed box, whose content is the line holding the answer.
    NS::FramedParts parts;
    if (!NS::FramedBoxParts(U::ChildAt(valueButton, 0), parts) || !parts.content) return nullptr;
    return U::ChildAt(parts.content, 0);
}

void SetValueText(void* valueButton, const wchar_t* text) {
    if (void* const answer = ValueTextBlock(valueButton)) ue_wrap::engine::SetWidgetText(answer, text);
}

void* BuildCheckButton(const Row& row, void** outImage) {
    if (outImage) *outImage = nullptr;
    void* const box = row.controls ? NS::Spawn(L"SizeBox", row.controls) : nullptr;
    void* const btn = box ? NS::Spawn(L"Button", box) : nullptr;
    void* const image = btn ? NS::Spawn(L"Image", btn) : nullptr;
    if (!image || !U::WrapFlat(btn, image)) return nullptr;
    U::SetSizeBoxWidth(box, kCheckPx);
    U::SetSizeBoxHeight(box, kCheckPx);
    U::SetContent(box, btn);
    NS::AddHFill(row.controls, box, 0.f, NS::kRight, NS::kCenter);
    if (outImage) *outImage = image;
    return btn;
}

bool CheckShowsOn(void* image) {
    void* const shown = image ? U::ImageBrushTexture(image) : nullptr;
    return shown && shown == ue_wrap::asset_load::LoadObjectByPath(kCheckedPath);
}

void SetCheck(void* image, bool on) {
    static ue_wrap::CachedObjRef sOn, sOff;
    static bool sOnFailed = false, sOffFailed = false;   // a path that did not load is said once and not asked again per call
    if (!image) return;
    auto load = [](ue_wrap::CachedObjRef& held, bool& failed, const wchar_t* path) {
        if (held.Alive() || failed) return;
        held.Set(ue_wrap::asset_load::LoadObjectByPath(path));
        if (!held.Alive()) {
            failed = true;
            UE_LOGW("native_screen_rows: the check picture %ls did not load -- the check is drawn as a tinted square", path);
        }
    };
    load(sOn, sOnFailed, kCheckedPath);
    load(sOff, sOffFailed, kUncheckedPath);
    if (void* const tex = (on ? sOn : sOff).Get()) {
        U::SetImageTexture(image, tex);
        U::SetImageTint(image, NS::Plain());
    } else {
        // Without the game's pictures the box is a flat amber square when ticked, a dark one when not: still readable.
        U::SetImageTint(image, on ? NS::Value() : NS::Black());
    }
}

}  // namespace ui::native_screen_rows
