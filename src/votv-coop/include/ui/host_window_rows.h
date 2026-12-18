// ui/host_window_rows.h -- the hosting window's framed row kit: a bordered row of up to three
// text cells (the saves, the backups) and a two-line card (the connection modes), with the one
// repaint that skins them. Shared by ui/host_window_native and ui/host_window_details, so the two
// halves of the window draw the same row. Game thread only: every function spawns UObjects or
// calls UFunctions.

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <string>

namespace ui::host_window_rows {

inline constexpr float kBorderPx = 2.f;

// One row: the SizeBox that is its rect, the flat UButton inside it (the source of the row's click, hover and unhover
// events, drawing nothing of its own), the frame's border (`edge`) and fill (`face`) images, and the text cells. A row that
// failed to build is all null and draws nothing.
struct FramedRow {
    void* box  = nullptr;
    void* btn  = nullptr;
    void* edge = nullptr;
    void* face = nullptr;
    void* a    = nullptr;
    void* b    = nullptr;
    void* c    = nullptr;
};

// A framed row of one to three weighted text cells, appended to `parent`; `gapPx` is the space under
// it. The last cell takes `alignC`.
FramedRow BuildFramedRow(void* parent, float heightPx, float wA, float wB, float wC,
                         int32_t fontA, int32_t fontSub, uint8_t alignC, float gapPx);

// A framed card of two stacked lines, a title over a detail.
FramedRow BuildStackedCard(void* parent, float heightPx, float gapPx);

// A framed box with one centred label: a tab, a small command button. `a` is the label; a box that
// failed to build is all null.
FramedRow BuildCenteredPill(void* parent, float heightPx, const wchar_t* label, int32_t fontPx);

// The skin of a row the player picks from a set: selection is the fill, hover lights the frame and
// the text, and a selected row is deaf to the pointer (native_screen's ApplySelectableSkin). The text
// colours are applied by dispatch, since a raw write does not repaint a widget Slate already holds.
// `badC` paints the last cell in the out-of-date red; `accentA` the first cell in the accent.
void PaintRow(const FramedRow& r, bool selected, bool hovered, bool badC = false,
              bool accentA = false);

// A text block's string and colour, both by dispatch.
void SetText(void* block, const std::wstring& t, const ue_wrap::FLinearColor& col);

// Binds `button`'s click, and its hover and unhover when given, to the handlers (ue_wrap/widget_click), so Slate says when the
// control is clicked, entered or left. Nothing is bound, and true is returned, under the host-window drill's red arm
// (host_window_bind_off). False when one bind refused; the caller drops what was bound with Unbind.
bool BindEvents(void* button, ue_wrap::widget_click::Handler onClicked,
                ue_wrap::widget_click::Handler onHovered = nullptr,
                ue_wrap::widget_click::Handler onUnhovered = nullptr);

// Drops every event row of `button`. Touches no engine object, so it is safe on a button that died with its menu.
void Unbind(void* button);

// A UTF-8 line (an l10n lookup, or a formatted one) as the wide string a text block takes.
std::wstring Wide(const char* utf8);

}  // namespace ui::host_window_rows
