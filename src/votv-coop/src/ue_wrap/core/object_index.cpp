// ue_wrap/core/object_index.cpp -- per-class lists of live slots over the object array, fed by
// the engine's create and delete notifications.
#include "ue_wrap/core/object_index.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/uobject_listeners.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cwctype>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ue_wrap::object_index {
namespace {

namespace R = reflection;
using Event = uobject_listeners::Event;

// One entry per object slot; `obj` null = not linked. The class's instances form a doubly linked
// list through the slots, so a birth and a death are both O(1).
struct Slot {
    void*   obj  = nullptr;
    void*   cls  = nullptr;
    int32_t next = -1;
    int32_t prev = -1;
};
struct ClassEntry {
    int32_t head  = -1;
    int32_t count = 0;
};

// Game thread only, all of it.
std::vector<Slot>                        g_slots;
std::unordered_map<void*, ClassEntry>    g_classes;
std::vector<Event>                       g_pending;  // drained events not yet applied
size_t                                   g_pendingHead = 0;
bool                                     g_installed = false;
bool                                     g_seeded = false;
bool                                     g_draining = false;  // a drain's callbacks run inside it
// Holds the drain flag for a scope: a drain, and a late listener's replay, run callbacks that may not change the list.
struct DrainFlag {
    DrainFlag() { g_draining = true; }
    ~DrainFlag() { g_draining = false; }
};
// The listeners, called in registration order. Game thread. Unbounded, as Source's entity list keeps its
// listeners (reference/source-sdk-2013/src/game/server/entitylist.h:82, a CUtlVector): a fixed table of four
// refused the fifth consumer at boot, and a refused consumer silently stops seeing births.
std::vector<Listener>                    g_listeners;
size_t                                   g_linked = 0;
bool                                     g_singleSlot = false;   // DebugSetSingleSlot: the probe's red arm
bool                                     g_announceOff = false;  // DebugSetAnnounceOff: the class-ready drill's red arm
// The 60 s summary's counters. `recycled`: births whose slot and pointer a new object of another
// class had taken by the drain; `refused`: entries ForEachInstance skipped, gone or recycled.
uint64_t g_applied = 0, g_births = 0, g_deaths = 0, g_stale = 0, g_relinked = 0, g_seedOverlap = 0;
uint64_t g_recycled = 0, g_refusedGone = 0, g_refusedRecycled = 0;
// DrainAll's cost, for the summary: calls, events applied, the slowest call in microseconds.
uint64_t g_drainAllCalls = 0, g_drainAllEvents = 0;
long long g_drainAllMaxUs = 0;
std::chrono::steady_clock::time_point g_summarySince{};

// The loaded classes by name. A class object is an instance of a meta-class (Class,
// BlueprintGeneratedClass, WidgetBlueprintGeneratedClass and the like), and a meta-class is whatever
// the class of an indexed object's class is, so the metas are learned from the objects themselves,
// never by name. Each class object is listed under its short name, hashed and compared without case
// (as the engine compares names), when it links and dropped when it unlinks: a class loaded with no instance is
// found as surely as one with many, and a class never loaded answers null in one lookup, where
// reflection::FindClass walks the whole array on every miss.
struct NameHash {
    using is_transparent = void;
    size_t operator()(std::wstring_view s) const noexcept {
        size_t h = 1469598103934665603ull;
        for (wchar_t c : s) { h ^= static_cast<size_t>(::towlower(c)); h *= 1099511628211ull; }
        return h;
    }
};
struct NameEq {
    using is_transparent = void;
    bool operator()(std::wstring_view a, std::wstring_view b) const noexcept {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (::towlower(a[i]) != ::towlower(b[i])) return false;
        return true;
    }
};
std::vector<void*>                                                    g_metas;             // few; game thread
std::unordered_map<std::wstring, std::vector<int32_t>, NameHash, NameEq> g_classSlotsByName; // name -> class-object slots
std::unordered_map<int32_t, std::wstring>                             g_classNameBySlot;   // the key each listed slot is under

// Events applied per Drain, so a level load's backlog (a few hundred thousand) spreads over several
// task batches instead of landing whole on one.
constexpr size_t kMaxAppliedPerDrain = 16384;

void EnsureSlot(int32_t index) {
    if (index < static_cast<int32_t>(g_slots.size())) return;
    const int32_t n = R::NumObjects();
    g_slots.resize(static_cast<size_t>(index < n ? n : index + 1));
}

bool IsMeta(void* cls) {
    for (void* m : g_metas)
        if (m == cls) return true;
    return false;
}

// Every class object listed, in the order listed: ClassLogSize / ClassLogAt. Append-only, a few bytes per
// class load of the process.
struct ListedClass {
    int32_t index;
    void*   obj;
};
std::vector<ListedClass> g_classLog;
// A listed slot's position in the log, so unlisting marks the entry gone: a new class put in the same slot at
// the same address is then met through its own entry alone.
std::unordered_map<int32_t, size_t> g_classLogPosBySlot;
// The same position by the class object's address, so ClassListingId answers for a pointer without reading
// through it: the pointer a caller holds may be a class unloaded since.
std::unordered_map<void*, size_t> g_classLogPosByObj;
// Moves whenever a class object is unlisted: ClassUnlistVersion.
uint64_t g_classUnlistVersion = 0;
// The log positions of the listings not yet announced loaded (OnClassLoaded): empty in the steady state, so the drain's
// look at it is one test.
std::vector<size_t> g_loadWaiting;

// List the class object `classObj` in `index` under `key`: the engine-free half of ListClassName.
void ListClassNamed(int32_t index, void* classObj, std::wstring key) {
    if (g_classNameBySlot.count(index)) return;   // listed already
    if (key.empty()) return;
    g_classSlotsByName[key].push_back(index);
    g_classNameBySlot.emplace(index, std::move(key));
    g_classLogPosBySlot[index] = g_classLog.size();
    g_classLogPosByObj[classObj] = g_classLog.size();
    g_loadWaiting.push_back(g_classLog.size());
    g_classLog.push_back(ListedClass{index, classObj});
}

void ListClassName(int32_t index, void* classObj) {
    if (g_classNameBySlot.count(index)) return;   // listed already
    ListClassNamed(index, classObj, R::ToString(R::NameOf(classObj)));
}

void UnlistClassName(int32_t index) {
    const auto k = g_classNameBySlot.find(index);
    if (k == g_classNameBySlot.end()) return;
    ++g_classUnlistVersion;
    const auto pos = g_classLogPosBySlot.find(index);
    if (pos != g_classLogPosBySlot.end()) {
        // The by-address entry goes only while it is still this listing's: a later listing of the same address
        // owns it.
        const auto byObj = g_classLogPosByObj.find(g_classLog[pos->second].obj);
        if (byObj != g_classLogPosByObj.end() && byObj->second == pos->second) g_classLogPosByObj.erase(byObj);
        g_classLog[pos->second].obj = nullptr;
        g_classLogPosBySlot.erase(pos);
    }
    const auto it = g_classSlotsByName.find(k->second);
    if (it != g_classSlotsByName.end()) {
        auto& v = it->second;
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i] == index) { v[i] = v.back(); v.pop_back(); break; }
        if (v.empty()) g_classSlotsByName.erase(it);
    }
    g_classNameBySlot.erase(k);
}

// The meta-class of `cls`, the class of an object just linked. A meta first seen here lists the
// class objects linked under it before it was known.
void LearnMetaOf(void* cls) {
    void* meta = R::ClassOf(cls);
    if (!meta || IsMeta(meta)) return;
    g_metas.push_back(meta);
    const auto it = g_classes.find(meta);
    if (it == g_classes.end()) return;
    for (int32_t i = it->second.head; i >= 0; i = g_slots[static_cast<size_t>(i)].next)
        ListClassName(i, g_slots[static_cast<size_t>(i)].obj);
}

// Moves whenever a class gains its first listed instance or loses its last: ClassSetVersion.
uint64_t g_classSetVersion = 0;

void Link(int32_t index, void* obj, void* cls) {
    EnsureSlot(index);
    Slot& s = g_slots[static_cast<size_t>(index)];
    ClassEntry& e = g_classes[cls];
    s.obj = obj;
    s.cls = cls;
    s.prev = -1;
    s.next = e.head;
    if (e.head >= 0) g_slots[static_cast<size_t>(e.head)].prev = index;
    e.head = index;
    if (++e.count == 1) ++g_classSetVersion;
    ++g_linked;
    if (IsMeta(cls)) ListClassName(index, obj);
    LearnMetaOf(cls);
}

// Unlink; true when the class lost its last instance (the entry is erased).
bool Unlink(int32_t index) {
    Slot& s = g_slots[static_cast<size_t>(index)];
    if (IsMeta(s.cls)) UnlistClassName(index);
    auto it = g_classes.find(s.cls);
    if (s.prev >= 0) g_slots[static_cast<size_t>(s.prev)].next = s.next;
    else if (it != g_classes.end()) it->second.head = s.next;
    if (s.next >= 0) g_slots[static_cast<size_t>(s.next)].prev = s.prev;
    s = Slot{};
    --g_linked;
    if (it != g_classes.end() && --it->second.count == 0) {
        g_classes.erase(it);
        ++g_classSetVersion;
        return true;
    }
    return false;
}

// Whether a slot's tenant is the object an event or an entry names: the slot still holds the
// pointer, the object is not unreachable (the purge thread may free it from that bit on), and its
// class is the named class, which tells a new object of another class, put by the allocator in the
// same slot at the same address, from the one named. A successor of the same class passes and is
// what a class's list promises, a live instance of it. RE-UE4SS applies a death inside its
// listener (reference/RE-UE4SS/UE4SS/src/GUI/LiveView.cpp:294), so its lists never hold a
// recycled slot; this index drains a queue a tick or more later, so it checks.
enum class Tenant { Named, Gone, Recycled };

// Pure: `obj` is gone from a slot whose holder is `held` unless the slot holds it and it is not unreachable.
bool GoneFromSlot(void* held, bool unreachable, void* obj) { return held != obj || unreachable; }

bool SlotGone(void* obj, int32_t index) {
    void* const held = R::ObjectAt(index);
    return GoneFromSlot(held, held == obj && (R::SlotFlags(index) & R::slot_flags::Unreachable) != 0, obj);
}

// Pure: a tenant still in its slot is the named one when its class is the named class, else it is another object's.
Tenant LiveTenant(void* liveCls, void* cls) { return liveCls == cls ? Tenant::Named : Tenant::Recycled; }

Tenant TenantOf(int32_t index, void* obj, void* cls) {
    if (SlotGone(obj, index)) return Tenant::Gone;
    return LiveTenant(R::ClassOf(obj), cls);
}

// Every listener's class callback, in registration order: the one fan-out for the seed, a birth and a death.
void NotifyClassAppeared(void* cls, void* firstObj) {
    for (size_t i = 0; i < g_listeners.size(); ++i)
        if (g_listeners[i].OnClassAppeared) g_listeners[i].OnClassAppeared(g_listeners[i].ctx, cls, firstObj);
}
void NotifyClassGone(void* cls) {
    for (size_t i = 0; i < g_listeners.size(); ++i)
        if (g_listeners[i].OnClassGone) g_listeners[i].OnClassGone(g_listeners[i].ctx, cls);
}

bool SameListener(const Listener& a, const Listener& b) {
    return a.ctx == b.ctx && a.OnCreated == b.OnCreated && a.OnDeleted == b.OnDeleted &&
           a.OnClassAppeared == b.OnClassAppeared && a.OnClassGone == b.OnClassGone && a.OnClassLoaded == b.OnClassLoaded;
}

// Every listing that now reads loaded is announced to every listener once and leaves the waiting set; one unlisted since
// leaves it silently. Runs at the end of each drain, after the events are applied, inside the drain flag.
void AnnounceLoaded() {
    if (g_loadWaiting.empty()) return;
    size_t keep = 0;
    for (size_t i = 0; i < g_loadWaiting.size(); ++i) {
        bool loaded = false;
        void* const cls = ClassLogAt(g_loadWaiting[i], &loaded);
        if (!cls) continue;
        if (!loaded) { g_loadWaiting[keep++] = g_loadWaiting[i]; continue; }
        if (g_announceOff) continue;
        for (size_t k = 0; k < g_listeners.size(); ++k)
            if (g_listeners[k].OnClassLoaded) g_listeners[k].OnClassLoaded(g_listeners[k].ctx, cls);
    }
    g_loadWaiting.resize(keep);
}

void ApplyCreated(const Event& ev) {
    // A birth whose object died before this drain is skipped, and so is one whose slot and address
    // a new object of another class has taken since; the successor's own event follows.
    const Tenant t = TenantOf(ev.index, ev.obj, ev.cls);
    if (t == Tenant::Gone) { ++g_stale; return; }
    if (t == Tenant::Recycled) { ++g_recycled; return; }
    EnsureSlot(ev.index);
    Slot& s = g_slots[static_cast<size_t>(ev.index)];
    if (s.obj == ev.obj && s.cls == ev.cls) { ++g_seedOverlap; return; }   // the seed walk linked it
    if (s.obj) {
        // A tenant this queue never saw die, or this pointer listed under a class it no longer has:
        // unlink it before the slot's new owner goes in. The class is read first, since Unlink
        // clears the slot `s` refers to.
        ++g_relinked;
        void* const gone = s.cls;
        void* const goneObj = s.obj;
        for (size_t i = 0; i < g_listeners.size(); ++i)
            if (g_listeners[i].OnDeleted) g_listeners[i].OnDeleted(g_listeners[i].ctx, goneObj, gone, ev.index);
        if (Unlink(ev.index)) NotifyClassGone(gone);
    }
    Link(ev.index, ev.obj, ev.cls);
    ++g_births;
    if (g_classes[ev.cls].count == 1) NotifyClassAppeared(ev.cls, ev.obj);
    for (size_t i = 0; i < g_listeners.size(); ++i)
        if (g_listeners[i].OnCreated) g_listeners[i].OnCreated(g_listeners[i].ctx, ev.obj, ev.cls, ev.index);
}

void ApplyDeleted(const Event& ev) {
    if (ev.index < 0 || ev.index >= static_cast<int32_t>(g_slots.size())) { ++g_stale; return; }
    Slot& s = g_slots[static_cast<size_t>(ev.index)];
    if (s.obj != ev.obj) { ++g_stale; return; }   // never linked, or already replaced by the seed
    void* cls = s.cls;
    ++g_deaths;
    for (size_t i = 0; i < g_listeners.size(); ++i)
        if (g_listeners[i].OnDeleted) g_listeners[i].OnDeleted(g_listeners[i].ctx, ev.obj, cls, ev.index);
    if (Unlink(ev.index)) NotifyClassGone(cls);
}

// The first instance of `cls` whose memory may be read and which is still of `cls` (TenantOf). The
// destructor nulls the slot before the memory is freed, and only the game thread marks an object
// unreachable, so a clear bit read here holds until the next collection. An entry between its
// FinishDestroy and the drain of its delete event, or whose slot an object of another class took,
// is skipped: the hub classifies the whole class by the object this returns. Null when there is
// none now.
void* ReadableInstance(void* cls, const ClassEntry& e) {
    for (int32_t i = e.head; i >= 0; i = g_slots[static_cast<size_t>(i)].next) {
        void* obj = g_slots[static_cast<size_t>(i)].obj;
        if (TenantOf(i, obj, cls) == Tenant::Named) return obj;
    }
    return nullptr;
}

// The one walk this module ever makes: the array as it stands when the first drain runs. Objects
// whose birth is already queued are linked here and their event then reads as overlap.
void Seed() {
    const auto t0 = std::chrono::steady_clock::now();
    const int32_t n = R::NumObjects();
    g_slots.resize(static_cast<size_t>(n));
    for (int32_t i = 0; i < n; ++i) {
        void* obj = R::ObjectAt(i);
        if (!obj || g_slots[static_cast<size_t>(i)].obj) continue;
        // An unreachable object is on its way out and its memory may be freed by the purge thread
        // at any moment; its delete event, if it ever drains, then reads as stale.
        if (R::SlotFlags(i) & R::slot_flags::Unreachable) continue;
        void* cls = R::ClassOf(obj);
        if (!cls) continue;
        Link(i, obj, cls);
        if (g_classes[cls].count == 1) NotifyClassAppeared(cls, obj);
    }
    g_seeded = true;
    g_summarySince = std::chrono::steady_clock::now();
    UE_LOGI("object_index: seeded %zu objects in %zu classes from %d slots in %lld us; %zu loaded classes "
            "under %zu names by %zu meta-classes",
            g_linked, g_classes.size(), n,
            static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - t0).count()),
            g_classNameBySlot.size(), g_classSlotsByName.size(), g_metas.size());
}

void SummaryIfDue() {
    const auto now = std::chrono::steady_clock::now();
    if (now - g_summarySince < std::chrono::seconds(60)) return;
    g_summarySince = now;
    const auto st = uobject_listeners::GetStats();
    UE_LOGI("object_index: steady summary (60s): objects=%zu classes=%zu applied=%llu births=%llu "
            "deaths=%llu stale=%llu relinked=%llu backlog=%zu queue-high-water=%zu recycled=%llu "
            "refused=%llu gone/%llu recycled drainall=%llu/%llu events, slowest %lld us",
            g_linked, g_classes.size(), static_cast<unsigned long long>(g_applied),
            static_cast<unsigned long long>(g_births), static_cast<unsigned long long>(g_deaths),
            static_cast<unsigned long long>(g_stale), static_cast<unsigned long long>(g_relinked),
            g_pending.size() - g_pendingHead, st.highWater, static_cast<unsigned long long>(g_recycled),
            static_cast<unsigned long long>(g_refusedGone),
            static_cast<unsigned long long>(g_refusedRecycled),
            static_cast<unsigned long long>(g_drainAllCalls), static_cast<unsigned long long>(g_drainAllEvents),
            g_drainAllMaxUs);
    g_applied = g_births = g_deaths = g_stale = g_relinked = 0;
    g_recycled = g_refusedGone = g_refusedRecycled = 0;
    g_drainAllCalls = g_drainAllEvents = 0;
    g_drainAllMaxUs = 0;
}

}  // namespace

namespace {
void DrainBeforeTasks() { Drain(); }
}  // namespace

bool Install() {
    if (g_installed) return true;
    if (!uobject_listeners::Install()) return false;
    g_installed = true;
    // The index's steady driver: the dispatcher drains it before every batch of posted tasks, the boot's
    // included (DrainAll is the other, asked for by a reader that needs it current now). A drain only the
    // play loop made left every boot task an unseeded index, and the boot's save load, which asks it for
    // the game instance, retried for two minutes and gave up.
    game_thread::SetPumpPrologue(&DrainBeforeTasks);
    return true;
}

namespace {
// The drain with a budget: Drain's per-batch one, or none for DrainAll. The caller checked the thread.
size_t DrainWith(size_t budget) {
    if (!g_installed || g_draining) return 0;
    DrainFlag draining;
    if (!g_seeded) {
        if (!R::ObjectArrayAddress()) return 0;
        Seed();
    }
    uobject_listeners::Drain(g_pending);
    size_t applied = 0;
    while (g_pendingHead < g_pending.size() && applied < budget) {
        const Event& ev = g_pending[g_pendingHead++];
        if (ev.created) ApplyCreated(ev);
        else            ApplyDeleted(ev);
        ++applied;
    }
    if (g_pendingHead == g_pending.size()) {
        g_pending.clear();
        g_pendingHead = 0;
    } else if (g_pendingHead > (g_pending.size() / 2)) {
        g_pending.erase(g_pending.begin(), g_pending.begin() + static_cast<ptrdiff_t>(g_pendingHead));
        g_pendingHead = 0;
    }
    AnnounceLoaded();
    g_applied += applied;
    SummaryIfDue();
    return applied;
}
}  // namespace

size_t Drain() {
    UE_ASSERT_GAME_THREAD("object_index::Drain");
    return DrainWith(kMaxAppliedPerDrain);
}

size_t DrainAll() {
    if (!game_thread::IsGameThread() || !g_installed || g_draining) return SIZE_MAX;
    const auto t0 = std::chrono::steady_clock::now();
    const size_t applied = DrainWith(SIZE_MAX);
    const long long us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - t0).count();
    ++g_drainAllCalls;
    g_drainAllEvents += applied;
    if (us > g_drainAllMaxUs) g_drainAllMaxUs = us;
    return applied;
}

namespace {
// A listener added after the seed meets every listed class once, as the seed gave it to the listeners of the
// time. Its callback may not change the list, so the replay holds the drain flag like a drain does.
void ReplayClassesTo(const Listener& l) {
    DrainFlag draining;
    ForEachClass([](void* c, void* cls, void* firstObj) {
        const Listener* x = static_cast<const Listener*>(c);
        x->OnClassAppeared(x->ctx, cls, firstObj);
    }, const_cast<Listener*>(&l));
}

// The same for OnClassLoaded: every listing already announced, once. A listing still waiting is left out, since the
// drain that finds it loaded announces it to this listener with the rest.
void ReplayLoadedTo(const Listener& l) {
    DrainFlag draining;
    for (size_t pos = 0; pos < g_classLog.size(); ++pos) {
        bool loaded = false;
        void* const cls = ClassLogAt(pos, &loaded);
        if (cls && loaded && std::find(g_loadWaiting.begin(), g_loadWaiting.end(), pos) == g_loadWaiting.end())
            l.OnClassLoaded(l.ctx, cls);
    }
}
}  // namespace

bool AddListener(const Listener& l) {
    UE_ASSERT_GAME_THREAD("object_index::AddListener");
    if (!l.OnCreated && !l.OnDeleted && !l.OnClassAppeared && !l.OnClassGone && !l.OnClassLoaded) return false;
    if (g_draining) return false;   // the drain walks the list by position
    for (size_t i = 0; i < g_listeners.size(); ++i)
        if (SameListener(g_listeners[i], l)) return true;  // registered already
    if (g_singleSlot && (l.OnClassAppeared || l.OnClassGone)) {
        for (Listener& earlier : g_listeners) {
            earlier.OnClassAppeared = nullptr;
            earlier.OnClassGone = nullptr;
        }
    }
    g_listeners.push_back(l);
    if (l.OnClassAppeared && g_seeded) ReplayClassesTo(l);
    if (l.OnClassLoaded && g_seeded) ReplayLoadedTo(l);
    return true;
}

void DebugSetSingleSlot(bool on) { g_singleSlot = on; }

void DebugSetAnnounceOff(bool on) { g_announceOff = on; }

bool RemoveListener(const Listener& l) {
    UE_ASSERT_GAME_THREAD("object_index::RemoveListener");
    if (g_draining) return false;   // the drain walks the list by position
    for (size_t i = 0; i < g_listeners.size(); ++i)
        if (SameListener(g_listeners[i], l)) {
            g_listeners.erase(g_listeners.begin() + static_cast<ptrdiff_t>(i));
            return true;
        }
    return false;
}

bool IsDeadTenant(void* obj, int32_t index, void* cls) { return TenantOf(index, obj, cls) != Tenant::Named; }

bool IsSeeded() { return g_seeded; }

size_t Backlog() { return g_pending.size() - g_pendingHead; }

size_t ForEachInstance(void* cls, InstanceFn fn, void* ctx) {
    auto it = g_classes.find(cls);
    if (it == g_classes.end()) return 0;
    size_t n = 0;
    for (int32_t i = it->second.head; i >= 0;) {
        const Slot& s = g_slots[static_cast<size_t>(i)];
        const int32_t next = s.next;   // read before the callback, which may not unlink but may look
        const Tenant t = TenantOf(i, s.obj, cls);
        if (t == Tenant::Named) {
            fn(ctx, s.obj, i);
            ++n;
        } else if (t == Tenant::Gone) {
            ++g_refusedGone;
        } else {
            ++g_refusedRecycled;
        }
        i = next;
    }
    return n;
}

size_t ForEachClass(ClassFn fn, void* ctx) {
    size_t n = 0;
    for (const auto& kv : g_classes) {
        void* inst = ReadableInstance(kv.first, kv.second);
        if (!inst) continue;
        fn(ctx, kv.first, inst);
        ++n;
    }
    return n;
}

size_t ForEachInstanceOfKind(void* base, InstanceFn fn, void* ctx) {
    if (!base || !fn) return 0;
    std::vector<void*> classes;
    for (const auto& kv : g_classes)
        if (ReadableInstance(kv.first, kv.second) && R::IsDescendantOfAny(kv.first, &base, 1, 16))
            classes.push_back(kv.first);
    size_t n = 0;
    for (void* cls : classes) n += ForEachInstance(cls, fn, ctx);
    return n;
}

uint64_t ClassSetVersion() { return g_classSetVersion; }

size_t ClassLogSize() { return g_classLog.size(); }

void* ClassLogAt(size_t position, bool* loaded) {
    UE_ASSERT_GAME_THREAD("object_index::ClassLogAt");
    if (position >= g_classLog.size()) return nullptr;
    const ListedClass& e = g_classLog[position];
    if (!e.obj || e.index >= static_cast<int32_t>(g_slots.size())) return nullptr;  // unlisted since
    const Slot& s = g_slots[static_cast<size_t>(e.index)];
    if (s.obj != e.obj || TenantOf(e.index, s.obj, s.cls) != Tenant::Named) return nullptr;
    if (loaded) *loaded = !(R::SlotFlags(e.index) & R::slot_flags::NotYetReadable);
    return e.obj;
}

uint64_t ClassUnlistVersion() { return g_classUnlistVersion; }

uint64_t ClassListingId(void* cls) {
    UE_ASSERT_GAME_THREAD("object_index::ClassListingId");
    const auto it = g_classLogPosByObj.find(cls);
    return it == g_classLogPosByObj.end() ? 0 : static_cast<uint64_t>(it->second) + 1;
}

void* ClassByName(const wchar_t* name) {
    UE_ASSERT_GAME_THREAD("object_index::ClassByName");
    if (!name || !*name) return nullptr;
    const auto it = g_classSlotsByName.find(std::wstring_view(name));
    if (it == g_classSlotsByName.end()) return nullptr;
    for (int32_t i : it->second) {
        const Slot& s = g_slots[static_cast<size_t>(i)];
        if (TenantOf(i, s.obj, s.cls) != Tenant::Named) continue;
        // A class still being loaded is not found yet, as reflection::FindClass answers.
        if (R::SlotFlags(i) & R::slot_flags::NotYetReadable) continue;
        return s.obj;
    }
    return nullptr;
}

bool ClassHasName(void* cls, const wchar_t* name) {
    UE_ASSERT_GAME_THREAD("object_index::ClassHasName");
    const auto pos = g_classLogPosByObj.find(cls);
    if (pos == g_classLogPosByObj.end() || !name) return false;
    const auto listed = g_classNameBySlot.find(g_classLog[pos->second].index);
    return listed != g_classNameBySlot.end() && NameEq{}(listed->second, name);
}

Parity DebugCompareWithWalk() {
    UE_ASSERT_GAME_THREAD("object_index::DebugCompareWithWalk");
    Parity p{};
    p.objects = g_linked;
    p.classes = g_classes.size();
    std::vector<int32_t> missing;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = R::ObjectAt(i);
        if (!obj || (R::SlotFlags(i) & R::slot_flags::Unreachable)) continue;
        if (i >= static_cast<int32_t>(g_slots.size()) || g_slots[static_cast<size_t>(i)].obj != obj)
            missing.push_back(i);
    }
    for (size_t i = 0; i < g_slots.size(); ++i) {
        const Slot& s = g_slots[i];
        if (!s.obj) continue;
        const int32_t idx = static_cast<int32_t>(i);
        if (R::ObjectAt(idx) != s.obj) { ++p.indexedNotLive; continue; }
        if (TenantOf(idx, s.obj, s.cls) == Tenant::Recycled) ++p.misclassed;
    }
    // A birth in flight during the walk above has its event queued by now: apply, then re-judge.
    Drain();
    for (int32_t i : missing) {
        void* obj = R::ObjectAt(i);
        if (!obj || (R::SlotFlags(i) & R::slot_flags::Unreachable)) continue;
        if (i >= static_cast<int32_t>(g_slots.size()) || g_slots[static_cast<size_t>(i)].obj != obj)
            ++p.liveNotIndexed;
    }
    return p;
}

void DebugUnlinkSlot(int32_t index) {
    UE_ASSERT_GAME_THREAD("object_index::DebugUnlinkSlot");
    if (index < 0 || index >= static_cast<int32_t>(g_slots.size())) return;
    const Slot& s = g_slots[static_cast<size_t>(index)];
    if (!s.obj) return;
    void* const gone = s.cls;
    if (Unlink(index)) NotifyClassGone(gone);
}

void DebugApplyCreate(void* obj, void* cls, int32_t index) {
    UE_ASSERT_GAME_THREAD("object_index::DebugApplyCreate");
    ApplyCreated(Event{obj, cls, index, true});
}

bool DebugSlotListing(int32_t index, void** obj, void** cls) {
    UE_ASSERT_GAME_THREAD("object_index::DebugSlotListing");
    if (index < 0 || index >= static_cast<int32_t>(g_slots.size())) return false;
    const Slot& s = g_slots[static_cast<size_t>(index)];
    if (!s.obj) return false;
    *obj = s.obj;
    *cls = s.cls;
    return true;
}

void DebugListUnchecked(void* obj, void* cls, int32_t index) {
    UE_ASSERT_GAME_THREAD("object_index::DebugListUnchecked");
    DebugUnlinkSlot(index);
    Link(index, obj, cls);
}

bool RunSelftest() {
    int checks = 0, failed = 0;
    auto ok = [&](bool cond, const char* what) {
        ++checks;
        if (!cond) {
            ++failed;
            UE_LOGE("object_index selftest FAIL: %s", what);
        }
    };

    // Two fake class objects, never read through, in slots far past the object array and under one fake name.
    static char fakeA, fakeB;
    void* const a = &fakeA;
    void* const b = &fakeB;
    constexpr int32_t kSlotA = 0x7FFF0001, kSlotA2 = 0x7FFF0002, kSlotB = 0x7FFF0003;
    const std::wstring name = L"__object_index_selftest_class";
    const size_t logBefore = g_classLog.size();
    const size_t waitingBefore = g_loadWaiting.size();

    ok(ClassListingId(a) == 0 && ClassListingId(b) == 0 && ClassListingId(nullptr) == 0, "unlisted answers 0");
    ok(!ClassHasName(a, name.c_str()), "an unlisted class has no name");
    ListClassNamed(kSlotA, a, name);
    const uint64_t first = ClassListingId(a);
    ok(first != 0, "a listed class answers a non-zero id");
    ok(ClassHasName(a, L"__OBJECT_index_selftest_CLASS") && !ClassHasName(a, L"__other") && !ClassHasName(b, name.c_str()),
       "a listed class has its own name, compared without case, and another address has none");
    ok(g_loadWaiting.size() == waitingBefore + 1 && g_loadWaiting.back() == logBefore, "a listing waits to be announced loaded");
    ok(ClassListingId(b) == 0, "another address still answers 0");

    const uint64_t unlistedAt = ClassUnlistVersion();
    UnlistClassName(kSlotA);
    ok(ClassListingId(a) == 0, "an unlisted class answers 0");
    ok(ClassUnlistVersion() == unlistedAt + 1, "an unlisting moves the unlist number once");

    ListClassNamed(kSlotA, a, name);
    const uint64_t second = ClassListingId(a);
    ok(second != 0 && second != first, "listed again at the same address answers a new non-zero id");

    ListClassNamed(kSlotB, b, name);
    const uint64_t other = ClassListingId(b);
    ok(other != 0 && other != second, "a second class answers an id of its own");
    UnlistClassName(kSlotB);
    ok(ClassListingId(b) == 0 && ClassListingId(a) == second, "another class unlisting leaves the first's id");

    // An address listed under a second slot before the first slot's unlisting (a lost death event): the first
    // slot's unlisting leaves the newer listing's by-address entry alone.
    ListClassNamed(kSlotA2, a, name);
    const uint64_t newer = ClassListingId(a);
    ok(newer != 0 && newer != second, "the same address listed under a second slot answers its newer id");
    UnlistClassName(kSlotA);
    ok(ClassListingId(a) == newer, "unlisting the older slot leaves the newer listing's id");
    UnlistClassName(kSlotA2);
    ok(ClassListingId(a) == 0, "unlisting the newer slot leaves the address unlisted");

    // A delete event's object is the dead tenant unless the slot still holds it, reachable, and it is of the named class.
    static char fakeOther;
    ok(!GoneFromSlot(a, false, a), "a slot that still holds the object, reachable, is a successor's: not dead");
    ok(GoneFromSlot(a, true, a), "a slot that holds the object unreachable is dying: dead");
    ok(GoneFromSlot(&fakeOther, false, a) && GoneFromSlot(nullptr, false, a), "a slot another object or none holds: dead");
    ok(LiveTenant(a, a) == Tenant::Named, "a live tenant of the named class is the named one: a successor of the same class is alive");
    ok(LiveTenant(b, a) == Tenant::Recycled, "another class in the same slot at the same address is not the named tenant: dead");
    ok(IsDeadTenant(&fakeOther, kSlotA, a), "a slot the array does not hold is dead, through the real read");

    // The listener list, with fake listeners and no engine: class callbacks reach every listener in registration order,
    // a duplicate add is a no-op, a remove takes its own listener alone, and a drain refuses a change. A birth and the
    // add-time replay need the object array, so the fan-out is driven through the two notify functions every path calls,
    // and the replay is left to the rig (a listener added before the seed hears nothing at its add).
    {
        static int appearedA = 0, appearedB = 0, goneA = 0, goneB = 0, orderN = 0;
        static char order[8] = {};
        struct Fake {
            static void AppearedA(void*, void*, void*) { ++appearedA; if (orderN < 8) order[orderN++] = 'A'; }
            static void AppearedB(void*, void*, void*) { ++appearedB; if (orderN < 8) order[orderN++] = 'B'; }
            static void GoneA(void*, void*) { ++goneA; }
            static void GoneB(void*, void*) { ++goneB; }
            static void Created(void*, void*, void*, int32_t) {}
        };
        static char ctxA, ctxB;
        const Listener la{&ctxA, nullptr, nullptr, &Fake::AppearedA, &Fake::GoneA};
        const Listener lb{&ctxB, nullptr, nullptr, &Fake::AppearedB, &Fake::GoneB};
        const Listener la2{&ctxA, nullptr, nullptr, &Fake::AppearedB, &Fake::GoneA};  // la's ctx and old three, other class callback
        const Listener plain{&ctxA, &Fake::Created, nullptr};
        const size_t listenersBefore = g_listeners.size();

        ok(!AddListener(Listener{&ctxA, nullptr, nullptr}), "a listener with no callback is refused");
        ok(AddListener(la) && AddListener(la), "a listener with class callbacks is added, and a repeat add answers true");
        ok(g_listeners.size() == listenersBefore + 1, "a repeat add of the same fields adds no entry");
        ok(AddListener(lb) && AddListener(plain) && AddListener(la2), "a second listener, a birth-only listener and a differing one are added");
        ok(g_listeners.size() == listenersBefore + 4, "a listener differing in a class callback only is its own entry");
        ok(RemoveListener(la2) && !RemoveListener(la2), "a listener is removed once, by all its fields");
        ok(g_seeded || (appearedA == 0 && appearedB == 0), "an add with no seed behind it replays nothing");

        NotifyClassAppeared(a, b);
        ok(appearedA == 1 && appearedB == 1, "both listeners hear a class appearance");
        ok(orderN == 2 && order[0] == 'A' && order[1] == 'B', "they hear it in registration order");
        NotifyClassGone(a);
        ok(goneA == 1 && goneB == 1, "both listeners hear a class's departure");

        g_draining = true;
        ok(!AddListener(la2) && !RemoveListener(lb), "inside a drain an add and a remove are refused");
        g_draining = false;

        ok(RemoveListener(la), "the first listener is removed");
        NotifyClassAppeared(a, b);
        NotifyClassGone(a);
        ok(appearedA == 1 && goneA == 1 && appearedB == 2 && goneB == 2,
           "after one is removed the other still hears both calls");
        ok(RemoveListener(lb) && RemoveListener(plain) && g_listeners.size() == listenersBefore,
           "the test leaves no listener behind");
    }

    // Nothing of the fakes stays: the log is append-only for every other reader, and nothing has read the
    // entries added here, so they are cut off again. The unlist number stays moved, as after any unlisting.
    g_classLog.resize(logBefore);
    g_loadWaiting.resize(waitingBefore);
    ok(g_classSlotsByName.find(std::wstring_view(name)) == g_classSlotsByName.end() &&
           g_classNameBySlot.count(kSlotA) == 0 && g_classNameBySlot.count(kSlotA2) == 0 &&
           g_classNameBySlot.count(kSlotB) == 0 && g_classLogPosBySlot.count(kSlotA) == 0 &&
           g_classLogPosBySlot.count(kSlotA2) == 0 && g_classLogPosBySlot.count(kSlotB) == 0 &&
           g_classLogPosByObj.count(a) == 0 && g_classLogPosByObj.count(b) == 0 &&
           g_classLog.size() == logBefore,
       "the test leaves no fake entry behind");

    if (failed == 0) UE_LOGI("object_index selftest ALL PASS (%d checks)", checks);
    else             UE_LOGE("object_index selftest: %d/%d FAILED", failed, checks);
    return failed == 0;
}

}  // namespace ue_wrap::object_index
