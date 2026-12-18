// ui/host_window_conn.cpp -- see ui/host_window_conn.h.

#include "ui/host_window_conn.h"

#include "l10n/l10n.h"
#include "ui/host_window_rows.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"

namespace ui::host_window_conn {
namespace {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace HR = ui::host_window_rows;

using HR::FramedRow;

constexpr float kConnRowH = 54.f;

// The connection modes, the product wording fixed once; each line says what the choice costs the
// player.
struct ConnMode { const char* title; const char* detail; };
// Each description fits its card, a constraint on the writing: a card is a fixed-width two-line
// box, and a sentence longer than about 50 characters clips mid-word. Two modes, not
// three: LAN ONLY was never a third transport, it called the same StartLanDirect and bound the
// same all-interfaces socket, and what made it look separate was an accept filter doing the
// router's job (deleted) plus never listing, which is the server-list selector in step two (see
// coop/session/host_mode.h). The names say what the player must do and what it costs them.
constexpr ConnMode kConnModes[2] = {
    {L10N_MARK("AUTOMATIC  (recommended)"),
     L10N_MARK("No setup: the server list introduces you.")},
    {L10N_MARK("OPEN PORT  (you forward a port)"),
     L10N_MARK("Friends connect straight to your PC.")},
};
// Sized from the table, never spelled again: as a literal beside a literal-sized table, every
// loop was a separate place to forget when the table shrank, and an over-run loop reads a null
// and silently draws nothing.
constexpr int kConnCount = static_cast<int>(sizeof(kConnModes) / sizeof(kConnModes[0]));

FramedRow g_cards[kConnCount] = {};
int g_mode  = 0;
int g_hover = -1;

void PaintCard(int i) {
    if (i >= 0 && i < kConnCount) HR::PaintRow(g_cards[i], g_mode == i, g_hover == i);
}

// The card whose button is `widget`, or -1.
int CardOf(void* widget) {
    if (!widget) return -1;
    for (int i = 0; i < kConnCount; ++i)
        if (g_cards[i].btn == widget) return i;
    return -1;
}

void OnCardClicked(void* widget, void* /*params*/) {
    const int i = CardOf(widget);
    if (i < 0) return;
    g_mode = i;
    for (int c = 0; c < kConnCount; ++c) PaintCard(c);
}

void OnCardHovered(void* widget, void* /*params*/) {
    const int i = CardOf(widget);
    if (i < 0 || i == g_hover) return;
    const int prev = g_hover;
    g_hover = i;
    PaintCard(prev);
    PaintCard(i);
}

// A card's unhover clears the hover only while it is still that card's: the next card's hover may have come first.
void OnCardUnhovered(void* widget, void* /*params*/) {
    const int i = CardOf(widget);
    if (i < 0 || i != g_hover) return;
    g_hover = -1;
    PaintCard(i);
}

void UnbindCards() {
    for (const FramedRow& c : g_cards) HR::Unbind(c.btn);
}

}  // namespace

bool Build(void* rightCol) {
    void* frame = NS::AddFramedBox(rightCol, NS::Panel(), HR::kBorderPx);
    void* col   = frame ? NS::Spawn(L"VerticalBox", frame) : nullptr;
    if (!frame || !col) return false;
    if (void* s = U::AddChild(frame, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    NS::AddVFill(rightCol, frame, 0.f, NS::kFill, NS::kBottom);
    NS::AddText(col, HR::Wide(l10n::T("HOW FRIENDS REACH YOU")).c_str(), 16, NS::Accent(), NS::kJustLeft, 0.f);
    for (int i = 0; i < kConnCount; ++i) {
        g_cards[i] = HR::BuildStackedCard(col, kConnRowH, i == 0 ? 4.f : 0.f);
        if (!g_cards[i].box) { UnbindCards(); return false; }
        if (!HR::BindEvents(g_cards[i].btn, &OnCardClicked, &OnCardHovered, &OnCardUnhovered)) {
            UnbindCards();
            return false;
        }
        HR::SetText(g_cards[i].a, HR::Wide(l10n::T(kConnModes[i].title)),  NS::Text());
        HR::SetText(g_cards[i].b, HR::Wide(l10n::T(kConnModes[i].detail)), NS::Dim());
    }
    return true;
}

void Forget() {
    UnbindCards();
    for (FramedRow& c : g_cards) c = FramedRow{};
    g_hover = -1;
}

void BecameLive() {
    const int prev = g_hover;
    g_hover = -1;
    PaintCard(prev);
}

int Mode() { return g_mode; }

void Repaint() {
    for (int i = 0; i < kConnCount; ++i) PaintCard(i);
}

void* CardBox(int index) { return index >= 0 && index < kConnCount ? g_cards[index].box : nullptr; }

}  // namespace ui::host_window_conn
