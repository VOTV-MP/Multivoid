// ui/host_tools/host_tools_rows.cpp -- see ui/host_tools/host_tools_rows.h.

#include "ui/host_tools/host_tools_rows.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>

namespace ui::host_tools::row_kit {
namespace {

namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace U  = ue_wrap::umg;
namespace WF = ui::native_window_frame;

constexpr float kRowH = 40.f;
constexpr float kSidePx = 14.f;      // a row's padding left and right
constexpr float kNoteGapPx = 8.f;    // between the title and its note
constexpr float kButtonH = 30.f;
constexpr float kButtonMinW = 96.f;
constexpr float kCheckPx = 24.f;
constexpr float kCheckRingPx = 3.f;
constexpr uint8_t kCollapsed = 1, kSelfHitTestInvisible = 4;

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

}  // namespace

void SetText(void* textBlock, const std::string& utf8) {
    if (textBlock) E::SetWidgetText(textBlock, Wide(utf8).c_str());
}

void SetShown(void* widget, bool shown) {
    if (widget) E::SetWidgetVisibility(widget, shown ? kSelfHitTestInvisible : kCollapsed);
}

void SetAllowed(void* note, bool allowed) {
    SetText(note, allowed ? std::string() : std::string(l10n::T("the host has not allowed this")));
}

void* Text(void* hbox, const std::string& utf8, bool dim) {
    void* const text = NS::AddText(hbox, Wide(utf8).c_str(), WF::kBodyPx, dim ? NS::Dim() : NS::Text(), NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    WF::Face(text);
    NS::SetHSlot(NS::SlotOf(text), 0.f, NS::kLeft, NS::kCenter);
    return text;
}

void Rule(void* column) {
    void* const box = NS::Spawn(L"SizeBox", column);
    void* const image = box ? NS::Spawn(L"Image", box) : nullptr;
    if (!image) return;
    U::SetImageTintRaw(image, NS::RowBg());
    U::SetContent(box, image);
    U::SetSizeBoxHeight(box, 1.f);
    NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop);
}

bool Add(void* column, const std::string& title, const std::string& help, Row& out) {
    out = Row{};
    void* const box = NS::Spawn(L"VerticalBox", column);
    void* const high = box ? NS::Spawn(L"SizeBox", box) : nullptr;
    void* const line = high ? NS::Spawn(L"HorizontalBox", high) : nullptr;
    if (!line) return false;
    U::SetSizeBoxHeight(high, kRowH);
    U::SetContent(high, line);
    NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop);
    NS::AddVFill(box, high, 0.f, NS::kFill, NS::kTop);
    void* const name = Text(line, title, false);
    void* const note = Text(line, std::string(), true);
    if (!name || !note) return false;
    NS::SetSlotPadding(NS::SlotOf(name), P::off::UHorizontalBoxSlot_Padding, kSidePx, 0.f, 0.f, 0.f);
    NS::SetSlotPadding(NS::SlotOf(note), P::off::UHorizontalBoxSlot_Padding, kNoteGapPx, 0.f, 0.f, 0.f);
    if (!help.empty() && !WF::AddHelpMark(line, help)) return false;
    void* const gap = NS::Spawn(L"SizeBox", line);
    void* const controls = gap ? NS::Spawn(L"HorizontalBox", line) : nullptr;
    if (!controls) return false;
    NS::AddHFill(line, gap, 1.f, NS::kFill, NS::kFill);
    NS::AddHFill(line, controls, 0.f, NS::kRight, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(controls), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kSidePx, 0.f);
    Rule(box);
    out.box = box;
    out.title = name;
    out.note = note;
    out.controls = controls;
    return true;
}

void* AddButton(void* hbox, void* buttonDonor, const std::string& label, float gapPx) {
    void* box = nullptr;
    void* const button = NS::BuildSizedButton(hbox, buttonDonor, Wide(label).c_str(), WF::kBodyPx, 0.f, kButtonH, &box);
    if (!button) return nullptr;
    U::SetSizeBoxMinWidth(box, kButtonMinW);
    if (gapPx > 0.f) NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, gapPx, 0.f, 0.f, 0.f);
    // A focused button is pressed by Space or Enter, and these are pressed by the pointer alone.
    *(reinterpret_cast<uint8_t*>(button) + P::off::UButton_IsFocusable) = 0;
    return button;
}

void SetButtonLabel(void* button, const std::string& utf8) { SetText(button ? U::ChildAt(button, 0) : nullptr, utf8); }

bool AddCheck(void* hbox, Check& out) {
    out = Check{};
    void* const box = NS::Spawn(L"SizeBox", hbox);
    void* const button = box ? NS::Spawn(P::name::ButtonClass, box) : nullptr;
    void* const ovl = button ? NS::Spawn(L"Overlay", button) : nullptr;
    if (!ovl) return false;
    U::SetSizeBoxWidth(box, kCheckPx);
    U::SetSizeBoxHeight(box, kCheckPx);
    if (!WF::FillImage(ovl, nullptr, NS::Text())) return false;
    void* const face = WF::FillImage(ovl, nullptr, ue_wrap::FLinearColor{1.f, 1.f, 1.f, 1.f});
    if (!face) return false;
    NS::SetSlotPadding(NS::SlotOf(face), P::off::UOverlaySlot_Padding, kCheckRingPx, kCheckRingPx, kCheckRingPx, kCheckRingPx);
    WF::Passive(ovl);
    if (!U::WrapFlat(button, ovl)) return false;
    U::SetContent(box, button);
    NS::AddHFill(hbox, box, 0.f, NS::kRight, NS::kCenter);
    out.button = button;
    out.face = face;
    return true;
}

void PaintCheck(const Check& check, bool on) {
    if (check.face) U::SetImageTint(check.face, on ? NS::Accent() : NS::Black());
}

}  // namespace ui::host_tools::row_kit
