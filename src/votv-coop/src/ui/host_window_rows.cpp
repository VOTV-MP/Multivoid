// ui/host_window_rows.cpp -- see ui/host_window_rows.h.

#include "ui/host_window_rows.h"

#include "coop/dev/host_window_drill.h"   // the red arm that leaves the controls unbound
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

namespace ui::host_window_rows {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;

using ue_wrap::FLinearColor;

const FLinearColor kRowBg  = NS::RowBg();
const FLinearColor kText   = NS::Text();
const FLinearColor kAccent = NS::Accent();
const FLinearColor kHover  = NS::Hover();
const FLinearColor kAmber  = NS::Amber();
const FLinearColor kDim    = NS::Dim();
const FLinearColor kBad    = NS::Bad();

// A row's SizeBox holds its flat button, and the button the framed overlay built inside it: the whole row area is the
// button's, the frame's images being hit-test-invisible.
bool Seat(const FramedRow& r, void* ovl) { return U::WrapFlat(r.btn, ovl) && U::SetContent(r.box, r.btn); }

}  // namespace

bool BindEvents(void* button, ue_wrap::widget_click::Handler onClicked, ue_wrap::widget_click::Handler onHovered,
                ue_wrap::widget_click::Handler onUnhovered) {
    namespace WC = ue_wrap::widget_click;
    if (coop::dev::host_window_drill::BindOff()) return true;
    return WC::BindClicked(button, onClicked) && (!onHovered || WC::BindDelegate(button, L"OnHovered", onHovered)) &&
           (!onUnhovered || WC::BindDelegate(button, L"OnUnhovered", onUnhovered));
}

void Unbind(void* button) { ue_wrap::widget_click::Unbind(button); }

void SetText(void* block, const std::wstring& t, const FLinearColor& col) {
    if (!block) return;
    E::SetWidgetText(block, t.c_str());
    E::SetTextBlockColorDispatch(block, col);
}

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

FramedRow BuildFramedRow(void* parent, float heightPx, float wA, float wB, float wC,
                         int32_t fontA, int32_t fontSub, uint8_t alignC, float gapPx) {
    FramedRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, heightPx);
    E::SetWidgetVisibility(r.box, 0);   // Visible: the box holds the row's button
    r.btn = NS::Spawn(L"Button", r.box);
    if (!r.btn) return FramedRow{};

    void* ovl = NS::AddFramedBox(r.btn, kRowBg, kBorderPx);
    void* hb  = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    // No half-built row: the caller indexes its row vector by the same integer as its data, so a
    // failed row is returned empty and skipped, never left with a frame and no label.
    if (!ovl || !hb) return FramedRow{};

    if (void* s = U::AddChild(ovl, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 0.f, 10.f, 0.f);
    }

    r.a = NS::AddText(hb, L"", fontA, kText, NS::kJustLeft, wA);
    if (r.a) U::SetClipping(r.a, 1);
    if (wB > 0.f) {
        r.b = NS::AddText(hb, L"", fontSub, kDim, (wC <= 0.f) ? alignC : NS::kJustLeft, wB);
        if (r.b) U::SetClipping(r.b, 1);
    }
    if (wC > 0.f) {
        r.c = NS::AddText(hb, L"", fontSub, kDim, alignC, wC);
        if (r.c) U::SetClipping(r.c, 1);
    }

    if (!Seat(r, ovl)) return FramedRow{};
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp) || !r.a) return FramedRow{};
    r.edge = fp.edge;
    r.face = fp.face;

    if (void* s = U::AddChild(parent, r.box)) {
        if (gapPx > 0.f) U::SetSlotPaddingLive(s, 0.f, 0.f, 0.f, gapPx);
    }
    return r;
}

FramedRow BuildStackedCard(void* parent, float heightPx, float gapPx) {
    FramedRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, heightPx);
    E::SetWidgetVisibility(r.box, 0);
    r.btn = NS::Spawn(L"Button", r.box);
    if (!r.btn) return FramedRow{};

    void* ovl = NS::AddFramedBox(r.btn, kRowBg, kBorderPx);
    void* vb  = ovl ? NS::Spawn(L"VerticalBox", ovl) : nullptr;
    if (!ovl || !vb) return FramedRow{};

    if (void* s = U::AddChild(ovl, vb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 4.f, 10.f, 4.f);
    }

    r.a = NS::AddText(vb, L"", 16, kText, NS::kJustLeft, 0.f);
    r.b = NS::AddText(vb, L"", 13, kDim,  NS::kJustLeft, 0.f);
    if (r.a) U::SetClipping(r.a, 1);
    if (r.b) U::SetClipping(r.b, 1);

    if (!Seat(r, ovl)) return FramedRow{};
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp) || !r.a || !r.b) return FramedRow{};
    r.edge = fp.edge;
    r.face = fp.face;

    if (void* s = U::AddChild(parent, r.box)) {
        if (gapPx > 0.f) U::SetSlotPaddingLive(s, 0.f, 0.f, 0.f, gapPx);
    }
    return r;
}

FramedRow BuildCenteredPill(void* parent, float heightPx, const wchar_t* label, int32_t fontPx) {
    FramedRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, heightPx);
    E::SetWidgetVisibility(r.box, 0);
    r.btn = NS::Spawn(L"Button", r.box);
    if (!r.btn) return FramedRow{};

    void* ovl = NS::AddFramedBox(r.btn, kRowBg, kBorderPx);
    r.a = ovl ? NS::AddText(ovl, label, fontPx, kText, NS::kJustCenter, 0.f) : nullptr;
    if (!ovl || !r.a) return FramedRow{};
    U::SetClipping(r.a, 1);
    if (void* ts = NS::SlotOf(r.a))
        U::SetSlotAlign(ts, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kCenter, NS::kCenter);

    if (!Seat(r, ovl)) return FramedRow{};
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp)) return FramedRow{};
    r.edge = fp.edge;
    r.face = fp.face;
    return r;
}

void PaintRow(const FramedRow& r, bool selected, bool hovered, bool badC, bool accentA) {
    if (!r.box) return;
    NS::ApplySelectableSkin(r.face, r.edge, hovered, selected);
    const bool lit = NS::PointerLit(hovered, selected);
    const FLinearColor main = lit ? kHover : (selected ? kAmber : (accentA ? kAccent : kText));
    const FLinearColor sub  = lit ? kHover : kDim;
    if (r.a) E::SetTextBlockColorDispatch(r.a, main);
    if (r.b) E::SetTextBlockColorDispatch(r.b, sub);
    // The last cell carries the save's version when it is not the running game's, in the game's own
    // out-of-date red; hover does not repaint a warning.
    if (r.c) E::SetTextBlockColorDispatch(r.c, badC ? kBad : sub);
}

}  // namespace ui::host_window_rows
