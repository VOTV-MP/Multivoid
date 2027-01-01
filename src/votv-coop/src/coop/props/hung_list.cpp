// coop/props/hung_list.cpp -- see coop/props/hung_list.h.

#include "coop/props/hung_list.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace coop::hung_list {
namespace {

constexpr float kSamePlaceCm = 1.f;   // a prop farther than this from where it was noted was moved since

struct Hung {
    ue_wrap::CachedObjRef ref;
    ue_wrap::FVector      at{};
    bool                  pinned = false;
};
std::vector<Hung> g_hung;
size_t g_next = 0;   // where the next Visit goes on

void Note(void* actor, bool pinned) {
    UE_ASSERT_GAME_THREAD("hung_list::Note");
    ue_wrap::FVector at{};
    if (!Enabled() || !Follows(actor) || !ue_wrap::engine::TryGetActorLocation(actor, at)) return;
    for (Hung& h : g_hung) {
        if (h.ref.Get() != actor) continue;
        h.at = at;
        h.pinned = h.pinned || pinned;
        return;
    }
    Hung h;
    h.ref.Set(actor);
    h.at = at;
    h.pinned = pinned;
    g_hung.push_back(h);
    UE_LOGI("hung_list: %s at (%.1f, %.1f, %.1f) -- %zu hang", pinned ? "pinned" : "fixed in place", at.X, at.Y, at.Z,
            g_hung.size());
}

}  // namespace

bool Enabled() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::hung_off);
    return !off;
}

bool Follows(void* actor) {
    namespace P = ue_wrap::prop;
    return actor && P::IsDescendantOfProp(actor) && !P::IsStatic(actor) && !P::IsFrozen(actor) && !P::IsSleeping(actor);
}

void NoteFixed(void* actor) { Note(actor, /*pinned=*/false); }
void NotePinned(void* actor) { Note(actor, /*pinned=*/true); }

void Visit(After (*fn)(void* actor, bool moved, bool pinned), size_t most) {
    UE_ASSERT_GAME_THREAD("hung_list::Visit");
    for (size_t left = (std::min)(most, g_hung.size()); left > 0; --left) {
        if (g_next >= g_hung.size()) g_next = 0;
        Hung& h = g_hung[g_next];
        void* const a = h.ref.Get();
        ue_wrap::FVector at{};
        After after = After::Forgotten;
        if (a && !Follows(a)) {
            if (h.pinned) after = After::Stays;   // its flags hold it for now: asked again later
        } else if (a && ue_wrap::engine::TryGetActorLocation(a, at)) {
            const float dx = at.X - h.at.X, dy = at.Y - h.at.Y, dz = at.Z - h.at.Z;
            after = fn(a, dx * dx + dy * dy + dz * dz > kSamePlaceCm * kSamePlaceCm, h.pinned);
        }
        if (after == After::NotedHere) h.at = at;
        if (after != After::Forgotten) ++g_next;
        else g_hung.erase(g_hung.begin() + static_cast<std::ptrdiff_t>(g_next));
    }
}

}  // namespace coop::hung_list
