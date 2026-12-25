// ue_wrap/core/object_index_find.cpp -- the index's answers to a search: reflection's finders by class
// name and InstancesWhere, from the index's lists and the births no drain has applied. No event is applied.
#include "ue_wrap/core/object_index.h"

#include "object_index_detail.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/uobject_listeners.h"
#include "ue_wrap/core/walk_census.h"

#include <intrin.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace ue_wrap::object_index {
namespace {

namespace R = reflection;
using Event = uobject_listeners::Event;
using Found = std::pair<int32_t, void*>;  // slot, object: what was found, answered in slot order

// The unapplied births that are class objects, oldest first: a name no listed class answers is looked for among
// these, not among every unapplied birth (a level load leaves tens of thousands). Game thread.
struct ClassBirth {
    uint64_t number;  // the event's place in the order heard (detail::FirstUnappliedNumber)
    Event    ev;
};
std::vector<ClassBirth> g_classBirths;
uint64_t g_lookedAt = 0;  // the events numbered below this have been looked at

// Looks once at each unapplied event not looked at yet and keeps the births of class objects. `first` is the
// number of events[0].
void KeepNewClassBirths(const Event* events, size_t count, uint64_t first) {
    // Every class's class derives from the class of classes: a birth is asked that by pointers, with no name read.
    void* const classOfClasses = detail::ClassOfClasses();
    for (size_t i = g_lookedAt > first ? static_cast<size_t>(g_lookedAt - first) : 0; i < count; ++i)
        if (detail::StillBorn(events[i]) && R::IsDescendantOfAny(events[i].cls, &classOfClasses, 1))
            g_classBirths.push_back(ClassBirth{first + i, events[i]});
    g_lookedAt = first + count;
}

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

namespace detail {

void* ListedClassByName(const wchar_t* name, void** loading) {
    if (!name || !*name) return nullptr;
    const auto it = g_classSlotsByName.find(std::wstring_view(name));
    if (it == g_classSlotsByName.end()) return nullptr;
    void* best = nullptr;
    size_t bestPos = 0;
    for (const NamedSlot& listed : it->second) {
        void* const obj = ListedTenant(listed.index);
        if (!obj) continue;
        // The tenant test compares the meta-class, which every Blueprint class shares: a class unloaded, its slot and
        // address taken by another before the death drains, passes it. The other's name does not.
        const R::FName& now = R::NameOf(obj);
        if (now.ComparisonIndex != listed.name.ComparisonIndex || now.Number != listed.name.Number) continue;
        // A class still being loaded is not found yet, as reflection::FindClass answers.
        if (R::SlotFlags(listed.index) & R::slot_flags::NotYetReadable) {
            if (loading) *loading = obj;
            continue;
        }
        if (it->second.size() == 1) return obj;
        const auto pos = g_classLogPosByObj.find(obj);
        const size_t at = pos == g_classLogPosByObj.end() ? 0 : static_cast<size_t>(pos->second);
        if (!best || at > bestPos) {
            best = obj;
            bestPos = at;
        }
    }
    return best;
}

bool StillBorn(const Event& ev) { return ev.created && !IsDeadTenant(ev.obj, ev.index, ev.cls); }

void DropClassBirthsBelow(uint64_t number) {
    size_t n = 0;
    while (n < g_classBirths.size() && g_classBirths[n].number < number) ++n;
    g_classBirths.erase(g_classBirths.begin(), g_classBirths.begin() + static_cast<ptrdiff_t>(n));
}

// The answers to reflection's finders (reflection::ClassIndex): the tables, plus the births the engine
// announced and no drain has applied, so that "not there" is true at the instant it is asked. Nothing
// here applies an event: a finder is called from listeners' callbacks and from inside ForEach* walks,
// where a drain would change the lists under the walker.
static bool Usable() { return game_thread::IsGameThread() && g_seeded; }

static void* ClassByNameNow(const wchar_t* name, bool loadingToo, bool* sure) {
    *sure = true;
    void* loading = nullptr;
    if (void* const cls = ListedClassByName(name, &loading)) return cls;
    const Event* births = nullptr;
    size_t n = 0;
    if (!UnappliedEvents(&births, &n)) {
        *sure = false;
        return nullptr;
    }
    KeepNewClassBirths(births, n, FirstUnappliedNumber());
    // Newest first, so of two unapplied classes of one name the later born answers, as the tables do.
    for (size_t i = g_classBirths.size(); i-- > 0;) {
        const Event& ev = g_classBirths[i].ev;
        if (!StillBorn(ev) || !R::NameEquals(R::NameOf(ev.obj), name)) continue;
        if (!(R::SlotFlags(ev.index) & R::slot_flags::NotYetReadable)) return ev.obj;
        if (!loading) loading = ev.obj;
    }
    return loadingToo ? loading : nullptr;
}

static bool EachOfNow(void* cls, InstanceFn visit, void* ctx) {
    const Event* births = nullptr;
    size_t n = 0;
    if (!UnappliedEvents(&births, &n)) return false;
    ForEachInstance(cls, visit, ctx);
    for (size_t i = 0; i < n; ++i)
        if (births[i].cls == cls && StillBorn(births[i])) visit(ctx, births[i].obj, births[i].index);
    return true;
}

const R::ClassIndex kClassIndex{&Usable, &ClassByNameNow, &EachOfNow};

}  // namespace detail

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
