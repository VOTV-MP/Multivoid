// ue_wrap/engine/widget_values.h -- the one-value widget setters more than one feature needs: a widget's render scale, a
// progress bar's percent and fill colour, and where a viewport widget stands. Engine-wrapper territory: no gameplay, no
// network. Each setter keeps its UFunction once it resolved (one that did not is asked for again after a second, never
// sooner) and calls it through ProcessEvent, so they are cheap enough for a per-tick placement. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace ue_wrap::umg {

// A UFunction of one value parameter on class `cls`, called with `value` written to its first non-return parameter. The
// parameter's name is read from the live function, so a setter whose parameter name was not measured still takes its value.
// Resolves the class and function on every call: for build time, never for a per-tick path (the setters below keep their
// function once found, and ask again after a second when it was not).
// False when the function does not resolve, its parameter is not `size` bytes, or the dispatch is refused.
bool CallOneValue(void* obj, const wchar_t* cls, const wchar_t* fnName, const void* value, int32_t size);

// UWidget::SetRenderScale: the widget is drawn at `scale` times its size on both axes, about its render pivot, and its
// layout is untouched. False when the widget is null, the function does not resolve or the dispatch is refused.
bool SetRenderScale(void* widget, float scale);

// UProgressBar::SetPercent (0..1) and SetFillColorAndOpacity. The colour is linear.
bool SetProgressPercent(void* bar, float percent);
bool SetProgressFillColor(void* bar, const FLinearColor& rgba);

// What a size box's width override holds now (its `WidthOverride` member, read raw) and whether a user widget is on the
// viewport (the UFunction IsInViewport). For a drill that judges what was written. False, `out` untouched, when the widget is
// null, the member or function does not resolve, or the dispatch is refused.
bool SizeBoxWidthOverride(void* sizeBox, float& out);
bool IsInViewport(void* userWidget, bool& out);

// A text block's outline: `sizePx` pixels of `rgba` drawn round every glyph (0 draws none). A raw write into the block's
// font info, so call it before the block is attached, as StyleTextBlock is (UMG bakes the font into Slate at attach).
// The member offsets are asked of reflection and checked against the dump's (the profile); a mismatch refuses every write,
// said once, since a write at a guessed offset would corrupt a neighbouring field. False when it was refused or the block
// is null.
bool SetTextOutline(void* textBlock, int32_t sizePx, const FLinearColor& rgba);

// A text block's typeface: the named face of its font (font_ui has one, "Font"), where a fresh block carries the engine's own
// default face name. A raw write into the block's font info, so call it before the block is attached, as StyleTextBlock is.
// The member's offset is asked of reflection and checked against the dump's (the profile); a mismatch refuses every write,
// said once. A name the font does not hold draws the font's default face. False when refused, the name is empty or the block
// is null.
bool SetTextTypeface(void* textBlock, const wchar_t* faceName);

// A text block wraps its line at `width` Slate units (its WrapTextAt), for a block whose slot is as wide as its text and
// so gives automatic wrapping no width to wrap at; a word longer than that breaks. A raw write, so call it before the block's window is shown. False when
// the block is null or the member does not resolve.
bool SetTextWrapAt(void* textBlock, float width);

// UWidget::ForceLayoutPrepass: the widget's desired size is worked out now, from its built Slate widget (a widget that is in
// no live panel has none: this does nothing and its desired size reads zero). Read the size with umg::WidgetDesiredSize.
bool ForceLayoutPrepass(void* widget);

// UWidget::SetRenderTransformAngle (degrees, clockwise) and SetRenderTransformPivot ((0,0) top-left, (0.5,0.5) the centre
// that every widget starts with, (0.5,1) bottom centre): what a render scale, a translation and an angle turn about. Layout is
// untouched.
bool SetRenderTransformAngle(void* widget, float degrees);
bool SetRenderTransformPivot(void* widget, float x, float y);

// UImage::SetBrush with a copy of the game's brush at `brush` (an FSlateBrush, as emoji_brush hands out), drawn `sizePx` square.
// The copy's unreflected shared handle is zeroed. Refused, said in the log, when the function's parameter or the brush's size
// field is not where this was written against. GAME THREAD.
bool SetBrush(void* image, const void* brush, float sizePx);

// A widget on the viewport (UUserWidget::AddToViewport put it there): where its pivot stands, in viewport pixels from the
// top-left (the DPI scale removed, so the numbers are the projection's), and which point of the widget is the pivot
// ((0,0) top-left, (0.5,1) bottom centre).
bool SetPositionInViewport(void* userWidget, float x, float y);
bool SetAlignmentInViewport(void* userWidget, float x, float y);

}  // namespace ue_wrap::umg
