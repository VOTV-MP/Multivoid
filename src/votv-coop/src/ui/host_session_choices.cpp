#include "ui/host_session_choices.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>

namespace ui::host_session_choices {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;

using ue_wrap::FLinearColor;

constexpr float kRowH     = 52.f;
constexpr float kBorderPx = 2.f;
constexpr float kColA     = 0.42f;
constexpr float kColB     = 0.58f;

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

struct BuiltRow { void* box; void* edge; void* face; void* a; void* b; };

BuiltRow BuildRow(void* parent, float wA, float wB, float gapPx) {
    BuiltRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, kRowH);
    E::SetWidgetVisibility(r.box, 0);

    void* ovl = NS::AddFramedBox(r.box, kRowBg, kBorderPx);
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
    U::SetContent(r.box, ovl);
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

bool Build(void* column, const wchar_t* heading, const Answer (&answers)[2], Selector& out) {
    if (!column) return false;
    if (heading) NS::AddText(column, heading, 16, NS::Accent(), NS::kJustLeft, 0.f);
    for (int i = 0; i < 2; ++i) {
        BuiltRow r = BuildRow(column, kColA, kColB, i == 0 ? NS::kListGapPx : 0.f);
        if (!r.box || !r.a) return false;
        out.bg[i]    = r.box;
        out.edge[i]  = r.edge;
        out.face[i]  = r.face;
        out.title[i] = r.a;
        SetText(r.a, answers[i].title,  kText);
        SetText(r.b, answers[i].detail, kDim);
    }
    return true;
}

void Repaint(const Selector& s) {
    for (int i = 0; i < 2; ++i) {
        if (!s.bg[i]) continue;
        const bool sel = (s.chosen == i);
        const bool hov = s.editable && (s.hover == i);
        NS::ApplySelectableSkin(s.face[i], s.edge[i], hov, sel);
        const bool lit = NS::PointerLit(hov, sel);
        const FLinearColor& c = !s.editable ? kDim : (sel ? kAmber : (lit ? kHover : kText));
        E::SetTextBlockColorDispatch(s.title[i], c);
    }
}

int HoverAt(const Selector& s, long hx, long hy) {
    if (!s.editable) return -1;
    for (int i = 0; i < 2; ++i)
        if (s.bg[i] && NS::WidgetContains(s.bg[i], hx, hy)) return i;
    return -1;
}

bool HandleClick(Selector& s, long hx, long hy, int& outChosen) {
    if (!s.editable) return false;
    for (int i = 0; i < 2; ++i) {
        if (!s.bg[i] || !NS::WidgetContains(s.bg[i], hx, hy)) continue;
        outChosen = i;
        return true;
    }
    return false;
}

void ClearWidgets(Selector& s) {
    for (int i = 0; i < 2; ++i) {
        s.bg[i]    = nullptr;
        s.edge[i]  = nullptr;
        s.face[i]  = nullptr;
        s.title[i] = nullptr;
    }
    s.hover = -1;
}

}  // namespace ui::host_session_choices