// ui/host_session_choices.cpp -- see ui/host_session_choices.h.
//
// One two-answer selector, built once and driven by the caller through a `Selector` handle, so the
// session-settings screen's two questions share a body instead of each carrying a hand-copied one.
// The hosting window's connection selector is a third question that does NOT use this: it builds
// its cards from ui/host_window_rows, the row kit that also serves the save list.

#include "ui/host_session_choices.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_window_rows.h"   // kBorderPx, the one frame width
#include "ui/native_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <string>

namespace ui::host_session_choices {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace HR = ui::host_window_rows;

using ue_wrap::FLinearColor;

// The row geometry every selector on the screen is built with. The screen's fixed-height
// frame is measured against exactly this height, so changing it moves the frame.
constexpr float kRowH     = 52.f;
// The label/detail split. No question has a reason to differ, so it is one constant here
// rather than a parameter nobody varies.
constexpr float kColA = 0.42f;
constexpr float kColB = 0.58f;

const FLinearColor kRowBg = NS::RowBg();
const FLinearColor kText  = NS::Text();
const FLinearColor kAmber = NS::Amber();
const FLinearColor kHover = NS::Hover();
const FLinearColor kDim   = NS::Dim();

void SetText(void* block, const wchar_t* t, const FLinearColor& col) {
    if (!block) return;
    E::SetWidgetText(block, t);
    E::SetTextBlockColorDispatch(block, col);
}

struct BuiltRow { void* box; void* btn; void* edge; void* face; void* a; void* b; };

// A row is a fixed-height size box holding a flat UButton (the hit target and the source of the row's click and hover
// events) around the framed box, with a two-cell horizontal box in front; `gapPx` is the space under it. Any half-built
// row is returned empty, so a caller never receives a row whose frame exists and whose label does not.
BuiltRow BuildRow(void* parent, float wA, float wB, float gapPx) {
    BuiltRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, kRowH);
    r.btn = NS::Spawn(L"Button", r.box);
    if (!r.btn) return BuiltRow{};

    void* ovl = NS::AddFramedBox(r.btn, kRowBg, HR::kBorderPx);
    if (!ovl) return BuiltRow{};

    if (void* hb = NS::Spawn(L"HorizontalBox", ovl)) {
        r.a = NS::AddText(hb, L"", 17, kText, NS::kJustLeft, wA);
        r.b = NS::AddText(hb, L"", 15, kDim,  NS::kJustLeft, wB);
        if (void* s = U::AddChild(ovl, hb)) {
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                            NS::kFill, NS::kCenter);
            NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 12.f, 0.f, 12.f, 0.f);
        }
    }
    if (!U::WrapFlat(r.btn, ovl) || !U::SetContent(r.box, r.btn)) return BuiltRow{};
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp) || !r.a) return BuiltRow{};
    r.edge = fp.edge;
    r.face = fp.face;

    if (void* s = U::AddChild(parent, r.box)) {
        if (gapPx > 0.f) NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, gapPx);
    }
    return r;
}

}  // namespace

bool Build(void* column, const char* heading, const Answer (&answers)[2], Selector& out) {
    if (!column) return false;
    if (heading)
        NS::AddText(column, coop::text::FromUtf8Lossy(l10n::T(heading)).c_str(), 16, NS::Accent(),
                    NS::kJustLeft, 0.f);
    for (int i = 0; i < 2; ++i) {
        BuiltRow r = BuildRow(column, kColA, kColB, i == 0 ? NS::kListGapPx : 0.f);
        // CHECKED BEFORE THE WIDGETS ARE STORED, so a caller's failure path never has to reason
        // about which half of a selector exists. The reverse order -- store, then check -- is
        // harmless only while nothing below the check can allocate: in the server-list screen the
        // same shape put a bare `return false` past a text-field construction, and the field leaked
        // once per retry for as long as the backoff kept retrying.
        if (!r.btn || !r.a) return false;
        out.bg[i]    = r.btn;
        out.edge[i]  = r.edge;
        out.face[i]  = r.face;
        out.title[i] = r.a;
        SetText(r.a, coop::text::FromUtf8Lossy(l10n::T(answers[i].title)).c_str(),  kText);
        SetText(r.b, coop::text::FromUtf8Lossy(l10n::T(answers[i].detail)).c_str(), kDim);
    }
    return true;
}

void Repaint(Selector& s) {
    // A selector the player cannot move is a disabled button, which takes no click; written on change only.
    if (s.enabled != (s.editable ? 1 : 0)) {
        for (void* b : s.bg) U::SetWidgetEnabled(b, s.editable);
        s.enabled = s.editable ? 1 : 0;
    }
    for (int i = 0; i < 2; ++i) {
        if (!s.bg[i]) continue;
        // TWO INDEPENDENT CHANNELS, the native treatment recorded under State in
        // docs/votv-ui-style.md: selection is the row FILL and hover lights the frame and the text.
        // A selector the player cannot move keeps its fill -- it is still stating what will happen
        // -- and loses the white, so the section reads as information rather than as a control
        // that ignores clicks.
        const bool sel = (s.chosen == i);
        const bool hov = s.editable && (s.hover == i);
        NS::ApplySelectableSkin(s.face[i], s.edge[i], hov, sel);
        const bool lit = NS::PointerLit(hov, sel);
        const FLinearColor& c = !s.editable ? kDim : (sel ? kAmber : (lit ? kHover : kText));
        E::SetTextBlockColorDispatch(s.title[i], c);
    }
}

int RowOf(const Selector& s, void* widget) {
    if (!widget) return -1;
    for (int i = 0; i < 2; ++i)
        if (s.bg[i] == widget) return i;
    return -1;
}

bool Bind(const Selector& s, ue_wrap::widget_click::Handler onClicked, ue_wrap::widget_click::Handler onHovered,
          ue_wrap::widget_click::Handler onUnhovered) {
    namespace WC = ue_wrap::widget_click;
    for (void* b : s.bg)
        if (!WC::BindClicked(b, onClicked) || !WC::BindDelegate(b, L"OnHovered", onHovered) ||
            !WC::BindDelegate(b, L"OnUnhovered", onUnhovered))
            return false;
    return true;
}

void Unbind(const Selector& s) {
    for (void* b : s.bg) ue_wrap::widget_click::Unbind(b);
}

void ClearWidgets(Selector& s) {
    for (int i = 0; i < 2; ++i) {
        s.bg[i]    = nullptr;
        s.edge[i]  = nullptr;
        s.face[i]  = nullptr;
        s.title[i] = nullptr;
    }
    s.hover = -1;
    s.enabled = -1;
}

}  // namespace ui::host_session_choices
