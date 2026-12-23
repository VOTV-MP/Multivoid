// ue_wrap/world/hint_rows.h -- the rows of the game's hint feed (ui_hint_C, children of gamemode.hints.verT_hinTs): the
// panel, a row's parts and numbers, and the layout a row needs before the game reads it.
//
// A row's `begin` waits two latent frames (Delay(0) twice), reads the desired size of RetainerBox_80 ONCE, sets `pos` =
// 2048 - (width + 64) from it and springs towards `pos` from off screen. A widget has a desired size only after a layout
// pass, and the game counts on one falling between the two delays. When it does not, the width reads 0 and the row stands
// past the right edge for its whole life, showing its icon and first letters. LayOut runs that pass at once.
//
// Engine-wrapper layer (principle 7): no coop state. Game thread.

#pragma once

#include <string>

namespace ue_wrap::hint_rows {

// The row's own arithmetic (ui_hint.begin): pos = kRowRight - (width + kRowPad).
inline constexpr float kRowRight = 2048.f;
inline constexpr float kRowPad = 64.f;

// The hint panel of the running world, or null when the world has no gamemode. Looked up once per world.
void* Panel();

// Whether a child of the panel is a row of the feed (a ui_hint_C); the panel holds a Spacer too.
bool IsRow(void* widget);

// The panel's last child when it is a ui_hint_C, the newest row (lib_C::addHint appends); else null.
void* LastRow();

struct Parts {
    void* retainer = nullptr;   // RetainerBox_80, whose desired width `begin` reads
    void* text = nullptr;       // Tex_infoTex
    void* canvas = nullptr;     // canv, whose slot the row's Tick moves
};
Parts PartsOf(void* row);

// The row's `pos`, 0 until `begin` has read the width. False when the row has no such property.
bool Pos(void* row, float& out);

// What the row's text block holds.
std::wstring Text(void* row);

// Lays the row out now, at the scale of the window it stands in, so that RetainerBox_80 answers the width it will have on
// screen: a pass over the whole panel, with the row's retainer opened for it. False when the retainer's width is still 0.
bool LayOut(void* row);

// A red arm's switch, set by the boot wiring: while off, the rows are left to the game's own timing.
void SetLayOutOff(bool off);
bool LayOutOff();

}  // namespace ue_wrap::hint_rows
