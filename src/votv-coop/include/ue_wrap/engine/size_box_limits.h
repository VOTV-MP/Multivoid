// ue_wrap/engine/size_box_limits.h -- a USizeBox's lower width and height and upper height bounds beside the exact overrides
// umg_build has: the box is at least this wide or high, or at most this high, and otherwise as big as its content asks. Through the UFunctions
// (the override bits are a bitfield a raw write would silently miss). Engine-wrapper layer, no coop state. Game thread only.

#pragma once

namespace ue_wrap::umg {

// USizeBox::SetMinDesiredWidth / SetMinDesiredHeight / SetMaxDesiredHeight. False when the box is null, the function does not
// resolve (said once) or the dispatch failed.
bool SetSizeBoxMinWidth(void* sizeBox, float width);
bool SetSizeBoxMinHeight(void* sizeBox, float height);
bool SetSizeBoxMaxHeight(void* sizeBox, float height);

}  // namespace ue_wrap::umg
