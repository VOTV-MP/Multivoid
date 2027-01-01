// ue_wrap/world/border_fence.h -- the fence around the map (borderFence_C): four actors placed in the level, one at each corner of a
// square. Principle 7: no network or gameplay logic. Game thread.

#pragma once

namespace ue_wrap::border_fence {

struct Rect {
    float minX = 0, maxX = 0, minY = 0, maxY = 0;
};

// The square the fence's corners span in the world now loaded. False while it has no fence, or its corners span no area.
bool Read(Rect& out);

}  // namespace ue_wrap::border_fence
