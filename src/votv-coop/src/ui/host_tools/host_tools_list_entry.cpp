// ui/host_tools/host_tools_list_entry.cpp -- see ui/host_tools/host_tools_list_entry.h.

#include "ui/host_tools/host_tools_list_entry.h"

#include "ui/native_screen.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

#include <cctype>
#include <cstdint>

namespace ui::host_tools::list_entry {
namespace {

namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace U  = ue_wrap::umg;
namespace WF = ui::native_window_frame;

constexpr float kNameLeftPx = 22.f, kHeadLeftPx = 10.f, kSideRightPx = 10.f;
constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3;

// One inert line of the rows' face, at the left or the right end of the overlay.
void* AddLine(void* ovl, const ue_wrap::FLinearColor& colour, uint8_t align, float left, float right) {
    void* const text = NS::AddText(ovl, L"", WF::kBodyPx, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    WF::Face(text);
    WF::Inert(text);
    U::SetSlotAlign(NS::SlotOf(text), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, align, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(text), P::off::UOverlaySlot_Padding, left, 0.f, right, 0.f);
    return text;
}

}  // namespace

bool Build(void* btn, bool headers, bool side, Widgets& out) {
    out = Widgets{};
    void* const ovl = NS::Spawn(L"Overlay", btn);
    if (!ovl) return false;
    out.face = WF::FillImage(ovl, nullptr, ue_wrap::FLinearColor{1.f, 1.f, 1.f, 1.f});
    out.name = AddLine(ovl, NS::Text(), NS::kLeft, kNameLeftPx, 0.f);
    if (headers) out.head = AddLine(ovl, NS::Accent(), NS::kLeft, kHeadLeftPx, 0.f);
    if (side) out.side = AddLine(ovl, NS::Dim(), NS::kRight, 0.f, kSideRightPx);
    void* const ruleBox = NS::Spawn(L"SizeBox", ovl);
    void* const rule = ruleBox ? NS::Spawn(L"Image", ruleBox) : nullptr;
    if (!out.face || !out.name || (headers && !out.head) || (side && !out.side) || !rule) return false;
    U::SetImageTintRaw(rule, NS::RowBg());
    U::SetContent(ruleBox, rule);
    U::SetSizeBoxHeight(ruleBox, 1.f);
    U::AddChild(ovl, ruleBox);
    U::SetSlotAlign(NS::SlotOf(ruleBox), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kBottom);
    WF::Passive(ovl);
    return U::WrapFlat(btn, ovl);
}

void ShowHeader(const Widgets& widgets, bool header) {
    E::SetWidgetVisibility(widgets.name, header ? kCollapsed : kHitTestInvisible);
    if (widgets.head) E::SetWidgetVisibility(widgets.head, header ? kHitTestInvisible : kCollapsed);
}

void Paint(const Widgets& widgets, Look look) {
    const bool filled = look == Look::Picked || look == Look::Header || look == Look::HeaderHovered;
    U::SetImageTint(widgets.face, filled ? NS::RowBg() : ue_wrap::FLinearColor{0.f, 0.f, 0.f, 0.f});
    const bool lit = look == Look::Hovered || look == Look::Picked;
    E::SetTextBlockColorDispatch(widgets.name, lit ? NS::Hover() : NS::Text());
    if (widgets.head)
        E::SetTextBlockColorDispatch(widgets.head, look == Look::HeaderHovered ? NS::Hover() : NS::Accent());
}

bool ContainsNoCase(const char* hay, const std::string& part) {
    if (part.empty()) return true;
    for (const char* h = hay; *h; ++h) {
        size_t k = 0;
        while (k < part.size() && h[k] &&
               std::tolower(static_cast<unsigned char>(h[k])) == std::tolower(static_cast<unsigned char>(part[k])))
            ++k;
        if (k == part.size()) return true;
    }
    return false;
}

}  // namespace ui::host_tools::list_entry
