// ue_wrap/engine/engine_widget.h -- runtime UMG: spawning widgets and text blocks, writing their
// text and colour, and putting them in the viewport. Engine-wrapper layer (principle 7): each call
// marshals one UFunction call or one reflected field access, with no gameplay, network or coop
// state. Game thread unless a declaration says otherwise. Implementation:
// src/ue_wrap/engine/engine_widget.cpp.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace ue_wrap::engine {

// Build a screen-space HUD widget (a UUserWidget with one multi-line UTextBlock) and add it to the
// viewport, HitTestInvisible; `outer` should be the GameInstance so it survives level loads.
// alignment = the pivot ({0,0} top-left, {1,0} top-right), position = viewport pixels, justify =
// ETextJustify (0 left, 1 centre, 2 right), fontSize in points; outRoot for a re-attach, outText
// for SetWidgetText. Game thread.
bool SpawnScreenTextWidget(void* outer, int zOrder, FVector2D alignment, FVector2D position,
                           int justify, int fontSize, const FLinearColor& color,
                           void** outRoot, void** outText);

// Set a UTextBlock's text (Conv_StringToText, then SetText). `ownInput` marks a person's own text (a text
// field's value and caret, the pieces of a chat line), which the sink observer never sees. Game thread.
bool SetWidgetText(void* textBlock, const wchar_t* text, bool ownInput = false);

// A hook every non-empty UMG text write passes before it is drawn: the text and the return address of
// the engine-widget entry that carried it. Null by default (a write costs one pointer load); the
// interface-language layer sets it under a dev knob. The observer runs on the game thread.
using TextSinkObserver = void (*)(const wchar_t* text, void* caller);
void SetTextSinkObserver(TextSinkObserver observer);

// Raw write of a UTextBlock's ColorAndOpacity (ColorUseRule forced to UseColor_Specified). Only a
// UWidgetComponent-hosted block re-renders from its properties; a block in a constructed Slate tree
// ignores it (SetTextBlockColorDispatch). Game thread.
bool SetTextBlockColor(void* textBlock, const FLinearColor& color);

// UTextBlock::SetColorAndOpacity, the setter: required in a constructed UMG tree, where UMG bakes
// properties into Slate at attach. `useRule` is the slate colour's ColorUseRule (0 specified, 1 use foreground, 2 use subdued
// foreground). Game thread.
bool SetTextBlockColorDispatch(void* textBlock, const FLinearColor& color, uint8_t useRule = 0);

// UTextLayoutWidget::SetJustification (ETextJustify: 0 left, 1 centre, 2 right), for a block already in a tree, where a
// raw write does not reach the Slate text. False when the block is null or the function does not resolve. Game thread.
bool SetTextBlockJustification(void* textBlock, uint8_t justify);

// UUserWidget::AddToViewport / RemoveFromViewport: re-attach the HUD feed after a level load (the
// object survives; its Slate tree does not). Game thread.
bool AddWidgetToViewport(void* userWidget, int zOrder);

bool RemoveWidgetFromViewport(void* userWidget);

// ---- Runtime UMG button injection ----
// Insert a UButton at `index` (0 is the top) of `refButton`'s UVerticalBox, cloning its FButtonStyle and slot
// layout so spacing and indent match, with the label styled as the native items (font_ui at 16,
// left-justified, white). `outButton` (may be null) gets the UButton* the caller binds its click to
// (widget_click). Game thread.
bool InjectCanvasButton(void* refButton, const wchar_t* label, void** outButton, int index = 0);

// Inject a UTextBlock as a new row above `refText`'s (a UHorizontalBox row inside a UVerticalBox of
// label rows), cloning the row's slot layout and refText's text style, so the coop version line
// reads as one more native label and shows with the menu. `outColor` gets the cloned colour so a
// temporary tint can be restored. Game thread.
bool InjectTextRowAbove(void* refText, const wchar_t* initial,
                        void** outText, FLinearColor* outColor);

// UWidget::SetVisibility (0 Visible, 1 Collapsed, 2 Hidden, 3 HitTestInvisible, 4
// SelfHitTestInvisible). A join hides the game's menu with HitTestInvisible plus
// SetWidgetRenderOpacity(0): still a rendered state, so the menu keeps ticking and the same
// observer can restore it. Game thread.
bool SetWidgetVisibility(void* widget, uint8_t slateVis);

// UWidget::SetRenderOpacity: the visual half of the menu hide. Game thread.
bool SetWidgetRenderOpacity(void* widget, float opacity);

// UWidget::SetToolTipText: the text the engine shows on hover over the widget, a literal (no format meaning). The widget must take
// the pointer (Visible) for the hover to reach it. False when the function did not resolve or the text could not be minted. Game thread.
bool SetWidgetToolTip(void* widget, const wchar_t* text);

// WidgetLayoutLibrary.GetViewportSize: the pixel size of the viewport Slate lays the screens out in, for the current world.
// False, `out` untouched, when the world or the function is unresolved. Game thread.
bool GetViewportSize(FVector2D& out);

}  // namespace ue_wrap::engine
