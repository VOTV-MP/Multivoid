// ue_wrap/engine/text_box_style.h -- a text box's look, copied from another box of the game.
//
// A box that is spawned and not styled draws the engine's default (a white rounded field), foreign to the menus. The
// game's own boxes carry a WidgetStyle (EditableTextBoxStyle) written in the editor; CopyTextBoxStyle writes it into
// a spawned box member by member. A raw copy of the struct is wrong: its brushes hold an unreflected shared pointer and
// its font a shared pointer to a cache, so brushes go through umg::CloneStyle (which zeroes that handle), plain members
// are copied by size, a nested struct is walked, and anything that holds a refcount (text, string, array) is left as the
// box built it and named in the stats. The donor's font object is written as font_fallback's font over it, so the box
// draws the scripts the donor's font cannot. The write must come before the box is attached: UMG bakes WidgetStyle into the
// Slate widget when the box joins a live tree.
//
// Engine-wrapper layer (principle 7): no gameplay, no coop state. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

#include <string>

namespace ue_wrap::text_box_style {

// How deep a style's nested structs are walked, measured to be enough for an FEditableTextBoxStyle and a bound
// against a cyclic reflection.
inline constexpr int kStructDepth = 3;

// What one copy did: the brushes cloned, the plain members and the nested structs written, how many of the plain
// members sat inside the font, and the members left as the box built them (offset and type).
struct CopyStats {
    int         brushes = 0, plain = 0, nested = 0, fontPlain = 0;
    std::string skipped;
};

// Writes `donor`'s WidgetStyle into `dst`: an EditableTextBox or a MultiLineEditableTextBox, each at its own offset.
// False, with a line logged, when a class has no walkable WidgetStyle or the two are not one struct; `stats`
// (optional) is filled for a caller that logs it.
bool CopyTextBoxStyle(void* dst, void* donor, CopyStats* stats = nullptr);

// Writes the donor box's font (as CopyTextBoxStyle writes one) and its foreground colour into `dst`'s TextStyle, by
// which a MultiLineEditableTextBox draws its text. Before the box is attached. False, with a line logged, when a
// member does not resolve or is not the struct the donor's is.
bool CopyTextStyle(void* dst, void* donor);

// Writes `color` as the box's foreground, the idle and the focused one in its WidgetStyle: what the text and the empty box's
// hint are drawn from. Before the box is attached, as CopyTextBoxStyle. False, with a line logged, when the style has
// neither member.
bool SetForeground(void* box, const ue_wrap::FLinearColor& color);

}  // namespace ue_wrap::text_box_style
