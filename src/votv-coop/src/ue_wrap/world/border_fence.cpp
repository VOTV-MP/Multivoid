// ue_wrap/world/border_fence.cpp -- see ue_wrap/world/border_fence.h.

#include "ue_wrap/world/border_fence.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>

namespace ue_wrap::border_fence {
namespace {

struct Span {
    Rect rect;
    int  corners = 0;
};

void Take(void* ctx, void* obj, int32_t) {
    Span& s = *static_cast<Span*>(ctx);
    FVector at{};
    if (!engine::TryGetActorLocation(obj, at)) return;
    if (s.corners++ == 0) {
        s.rect = {at.X, at.X, at.Y, at.Y};
        return;
    }
    s.rect.minX = std::min(s.rect.minX, at.X);
    s.rect.maxX = std::max(s.rect.maxX, at.X);
    s.rect.minY = std::min(s.rect.minY, at.Y);
    s.rect.maxY = std::max(s.rect.maxY, at.Y);
}

}  // namespace

bool Read(Rect& out) {
    void* const cls = object_index::ClassByName(L"borderFence_C");
    if (!cls) return false;
    Span s;
    object_index::ForEachInstance(cls, &Take, &s);
    if (s.rect.maxX <= s.rect.minX || s.rect.maxY <= s.rect.minY) return false;
    out = s.rect;
    return true;
}

}  // namespace ue_wrap::border_fence
