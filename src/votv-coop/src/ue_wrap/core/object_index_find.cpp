// ue_wrap/core/object_index_find.cpp -- InstancesWhere: every instance of the classes a test takes,
// from the index's lists and the births no drain has applied. It applies no event.
#include "ue_wrap/core/object_index.h"

#include "object_index_detail.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/uobject_listeners.h"
#include "ue_wrap/core/walk_census.h"

#include <intrin.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ue_wrap::object_index {
namespace {

namespace R = reflection;
using Event = uobject_listeners::Event;
using Found = std::pair<int32_t, void*>;  // slot, object: what was found, answered in slot order

void AppendListed(void* found, void* obj, int32_t index) {
    static_cast<std::vector<Found>*>(found)->emplace_back(index, obj);
}

// InstancesWhere's answers per class, so that each is asked once. Takes reads `asked` sorted by class.
struct Verdicts {
    bool (*accept)(void* cls, void* anyInstance);
    std::vector<std::pair<void*, bool>> asked;

    bool Takes(void* cls, void* instance) {
        const auto at = std::lower_bound(asked.begin(), asked.end(), std::pair<void*, bool>{cls, false});
        if (at != asked.end() && at->first == cls) return at->second;
        const bool takes = accept(cls, instance);
        asked.insert(at, {cls, takes});
        return takes;
    }
};

// A class the tables list: each comes once, so it is only noted, and `asked` is sorted after the last.
void AskListed(void* ctx, void* cls, void* instance) {
    auto* v = static_cast<Verdicts*>(ctx);
    v->asked.emplace_back(cls, v->accept(cls, instance));
}

bool DyingOrLoading(int32_t index) {
    return (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable)) != 0;
}

}  // namespace

std::vector<void*> InstancesWhere(bool (*accept)(void* cls, void* anyInstance)) {
    UE_ASSERT_GAME_THREAD("object_index::InstancesWhere");
    std::vector<void*> out;
    if (!accept) return out;
    Verdicts verdicts{accept, {}};
    std::vector<Found> found;
    const Event* births = nullptr;
    size_t n = 0;
    if (IsSeeded() && detail::UnappliedEvents(&births, &n)) {
        // Copied first: `accept` may call a finder, which moves more events in behind these.
        std::vector<Event> born;
        for (size_t i = 0; i < n; ++i)
            if (detail::StillBorn(births[i])) born.push_back(births[i]);
        verdicts.asked.reserve(8192);
        ForEachClass(&AskListed, &verdicts);
        std::sort(verdicts.asked.begin(), verdicts.asked.end());
        for (const auto& [cls, takes] : verdicts.asked)
            if (takes) ForEachInstance(cls, &AppendListed, &found);
        for (const Event& ev : born)
            if (!DyingOrLoading(ev.index) && verdicts.Takes(ev.cls, ev.obj)) found.emplace_back(ev.index, ev.obj);
    } else {
        // The index cannot tell (before the seed, or inside a drain): the walk, under the same test.
        const walk_census::ArrayWalk walk(_ReturnAddress());
        const int32_t total = R::NumObjects();
        for (int32_t i = 0; i < total; ++i) {
            void* const obj = R::ObjectAt(i);
            if (!obj || DyingOrLoading(i)) continue;
            void* const cls = R::ClassOf(obj);
            if (cls && verdicts.Takes(cls, obj)) found.emplace_back(i, obj);
        }
    }
    std::erase_if(found, [](const Found& f) {
        return DyingOrLoading(f.first) || R::IsDefaultObject(f.second);
    });
    // Each once: an object the seed listed can have its birth still unapplied.
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    out.reserve(found.size());
    for (const Found& f : found) out.push_back(f.second);
    return out;
}

}  // namespace ue_wrap::object_index
