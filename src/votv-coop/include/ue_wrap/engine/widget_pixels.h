// ue_wrap/engine/widget_pixels.h -- where a widget stands on the game viewport, in window pixels, and the viewport's DPI scale.
// Engine-wrapper territory: reads only, no gameplay, no network. The geometry struct crosses between UFunction frames as an
// opaque span whose size the engine's own frames give (as umg_build's WidgetScreenRect does), so no field of it is declared
// here. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::umg {

// The rect a widget occupies in the geometry Slate last arranged it with (UWidget::GetCachedGeometry, which is in absolute
// space), taken to the game viewport's pixels from its top-left corner (SlateBlueprintLibrary::LocalToViewport at the
// geometry's two corners): the numbers a screenshot shows, and the same space as a SetPositionInViewport position. `worldCtx` is
// any live world context object. False, outs untouched, when the widget is null, a function does not resolve, a signature differs
// from what this was written against (said in the log, never a read of a truncated struct), or the widget has no cached widget yet.
bool PixelRect(void* widget, void* worldCtx, FVector2D& outTopLeft, FVector2D& outSize);

// UWidgetLayoutLibrary::GetViewportScale: the DPI scale the viewport applies to every Slate unit. False, `out` untouched, when
// the function does not resolve or the dispatch is refused.
bool ViewportScale(void* worldCtx, float& out);

}  // namespace ue_wrap::umg
