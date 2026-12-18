// ue_wrap/core/script_gate_names.cpp -- the script gate's name watches: registration by a row's names, which mints
// them in place, and the judging of a class-scoped watch's class. The tables are script_gate.cpp's, shared through
// script_gate_detail.h.

#include "ue_wrap/core/script_gate.h"

#include "script_gate_detail.h"

#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cwchar>

namespace ue_wrap::script_gate {
using namespace detail;

namespace GT = ue_wrap::game_thread;
namespace P  = ue_wrap::profile;

namespace {

inline bool SameLiteral(const wchar_t* a, const wchar_t* b) {
    return a == b || (a && b && std::wcscmp(a, b) == 0);
}

inline NameState StateOf(const NameWatch& w) {
    return static_cast<NameState>(w.state.load(std::memory_order_acquire));
}

// The records by (name, class, tag): a bucket holds the list index + 1 of its newest record, 0 for none, and a
// record's `next` runs to the older ones. A bucket's head is stored after the record is whole (release), so a
// reader on any thread walks a chain with acquire and needs no lock; a registration or a repeat of one is a hash
// and a short walk, never a scan of the list. Written under g_regMutex only.
constexpr int kBuckets = 8192;   // above the list's cap (kMaxKeyed): a chain averages under one record
std::atomic<int> g_bucket[kBuckets];

std::uint32_t HashOf(const wchar_t* className, const wchar_t* name, int tag) {
    std::uint32_t h = 2166136261u;
    auto mix = [&h](std::uint32_t v) { h = (h ^ v) * 16777619u; };
    for (const wchar_t* p = name; *p; ++p) mix(static_cast<std::uint32_t>(*p));
    mix(0xFFFFu);
    if (className)
        for (const wchar_t* p = className; *p; ++p) mix(static_cast<std::uint32_t>(*p));
    mix(static_cast<std::uint32_t>(tag));
    return h;
}

// The record of that name watch, by the match a registration and a retirement share, or null. Any thread: the
// list only grows, and a record's literals and callbacks never change once it is published.
NameWatch* FindRecord(std::uint32_t hash, const wchar_t* className, const wchar_t* name, int tag, PreFn pre,
                      PostFn post) {
    for (int i = g_bucket[hash & (kBuckets - 1)].load(std::memory_order_acquire) - 1; i >= 0;
         i = g_nameList[i].next) {
        NameWatch& w = g_nameList[i];
        if (w.hash == hash && w.tag == tag && w.pre == pre && w.post == post && std::wcscmp(w.name, name) == 0 &&
            SameLiteral(w.className, className))
            return &w;
    }
    return nullptr;
}

// Turn a record on or off, counting the edge once: the keyed entry carries the flag the loop reads, the record
// itself mirrors it. Under the registration mutex.
void SetEnabled(NameWatch& w, bool on) {
    const int slot = w.slot.load(std::memory_order_relaxed);
    std::atomic<bool>& flag = slot >= 0 ? g_nameTable[slot].enabled : w.enabled;
    if (flag.exchange(on, std::memory_order_release) != on)
        g_nameWatches.fetch_add(on ? 1 : -1, std::memory_order_release);
    w.enabled.store(on, std::memory_order_release);
}

std::atomic<JudgeObserver> g_judgeObserver{nullptr};   // [dev] set only by a drill

// What a class-scoped watch's class says of its name once it is loaded: a body it declares, which the loop runs;
// none, or a native one, which never runs through the loop, so the watch can never fire; or nothing yet, the class
// not loaded. Game thread (the object index answers there).
enum class ClassAnswer : uint8_t { NotLoaded, Declared, Undeclared, Native };

ClassAnswer AskClass(const wchar_t* className, const wchar_t* name) {
    void* cls = ue_wrap::object_index::ClassByName(className);
    if (!cls) return ClassAnswer::NotLoaded;
    void* fn = R::FindFunction(cls, name);
    if (!fn) return ClassAnswer::Undeclared;
    return (Read<std::uint32_t>(fn, P::off::UFunction_FunctionFlags) & P::off::FUNC_Native) ? ClassAnswer::Native
                                                                                          : ClassAnswer::Declared;
}

void LogNeverFires(const wchar_t* className, const wchar_t* name, ClassAnswer a) {
    if (a == ClassAnswer::Native)
        UE_LOGE("script_gate: class '%ls' declares '%ls' native, and a native body never runs through the script "
                "loop -- the watch can never fire", className, name);
    else
        UE_LOGE("script_gate: class '%ls' declares no function '%ls' -- the watch can never fire", className, name);
}

// The typo judgement, once per class-scoped watch: the name converts whatever it spells, so a misspelt or
// mis-copied one is live at its registration all the same, and its class is asked when it is loaded. A class that
// declares no such body, or declares it native, marks the watch dead. Game thread, a posted task, never inside
// the object index's drain. Asking a class dispatches nothing.
void Judge(NameWatch* w) {
    if (w->judged.load(std::memory_order_relaxed)) return;
    const ClassAnswer a = AskClass(w->className, w->name);
    if (a == ClassAnswer::NotLoaded) return;   // unlisted again: the group's next ready asks anew
    w->judged.store(true, std::memory_order_relaxed);
    const bool dead = a != ClassAnswer::Declared;
    if (dead) {
        std::lock_guard<std::mutex> lk(g_regMutex);
        w->state.store(static_cast<int>(NameState::Dead), std::memory_order_release);
        SetEnabled(*w, false);
        LogNeverFires(w->className, w->name, a);
    }
    if (const JudgeObserver o = g_judgeObserver.load(std::memory_order_acquire)) o(w->className, w->name, w->tag, dead);
}

// A one-name class_ready group's ready: it runs inside the index's drain, where an object may be read and not
// created or destroyed, so it posts the judge.
bool ClassReady(void* ctx, void* const* /*classes*/) {
    NameWatch* w = static_cast<NameWatch*>(ctx);
    if (!w->judged.load(std::memory_order_relaxed)) GT::Post([w] { Judge(w); });
    return true;
}

// Posted by the registration: class_ready::Watch is game-thread only, and a registration may run on any thread.
void StartJudging(NameWatch* w) {
    const wchar_t* names[1] = {w->className};
    if (!ue_wrap::class_ready::Watch(names, 1, &ClassReady, nullptr, w))
        UE_LOGE("script_gate: class '%ls' could not be watched, so '%ls' is never judged against it", w->className,
                w->name);
}

// A name watch, class-scoped when `className` is set. Its names are minted here, under the registration mutex
// (the engine's name pool takes its own lock inside the constructor, and nothing takes ours under it): the record is
// live with its keyed entry when they minted, dead and published as such when they did not.
bool WatchNameScoped(const wchar_t* className, const wchar_t* name, int tag, PreFn pre, PostFn post) {
    if (!name || !*name || (className && !*className) || (!pre && !post)) return false;
    if (RefusedUninstalled("WatchName")) return false;
    const std::uint32_t hash = HashOf(className, name, tag);
    NameWatch* judge = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_regMutex);
        if (NameWatch* w = FindRecord(hash, className, name, tag, pre, post)) {
            // A dead watch stays dead: a re-watch of it takes no slot, and a consumer asking sees it dead.
            if (StateOf(*w) == NameState::Dead) return false;
            SetEnabled(*w, true);
            return true;
        }
        const int n = g_nameListCount.load(std::memory_order_relaxed);
        if (n >= kMaxKeyed) {
            static std::atomic<bool> s_saidFull{false};
            if (!s_saidFull.exchange(true, std::memory_order_relaxed))
                UE_LOGE("script_gate: name watch table full (%d keyed slots) -- cannot watch %ls", kMaxKeyed, name);
            return false;
        }
        const R::FName f = ue_wrap::fname_utils::StringToFName(name);
        const R::FName c = className ? ue_wrap::fname_utils::StringToFName(className) : R::FName{};
        NameWatch& w = g_nameList[n];
        w.name = name;
        w.className = className;
        w.tag = tag;
        w.pre = pre;
        w.post = post;
        w.hash = hash;
        int slot = -1;
        const bool minted = f.ComparisonIndex != 0 && (!className || c.ComparisonIndex != 0);
        // The list holds at most kMaxKeyed records and a record has one entry, so the table has a free slot on the
        // chain and Register cannot refuse; a refusal reads dead, loudly.
        const bool live = minted && Register(g_nameTable, g_nameWatches, g_nameKeyed, NameKey(f), tag, pre, post,
                                             name, className, className ? NameKey(c) : 0, /*enabled=*/true, &slot);
        w.slot.store(slot, std::memory_order_relaxed);
        w.enabled.store(live, std::memory_order_relaxed);
        w.state.store(static_cast<int>(live ? NameState::Live : NameState::Dead), std::memory_order_release);
        const int b = static_cast<int>(hash & (kBuckets - 1));
        w.next = g_bucket[b].load(std::memory_order_relaxed) - 1;
        g_bucket[b].store(n + 1, std::memory_order_release);   // published last
        g_nameListCount.store(n + 1, std::memory_order_release);
        if (className)
            UE_LOGI("script_gate: watching '%ls' of class '%ls' tag=%d -- %s", name, className, tag,
                    live ? "live" : "dead");
        else
            UE_LOGI("script_gate: watching '%ls' tag=%d -- %s", name, tag, live ? "live" : "dead");
        if (!live) {
            UE_LOGE("script_gate: the names of '%ls' did not mint (cmp=0x%x), so the watch is dead", name,
                    f.ComparisonIndex);
            return false;
        }
        if (className) judge = &w;
    }
    if (judge) GT::Post([judge] { StartJudging(judge); });
    return true;
}

// The record's liveness by its names and tag, whatever its callbacks: a retired or dead watch reads not live,
// which is the truth.
bool ScopedWatchLive(const wchar_t* className, const wchar_t* name, int tag) {
    if (!name) return false;
    const std::uint32_t hash = HashOf(className, name, tag);
    for (int i = g_bucket[hash & (kBuckets - 1)].load(std::memory_order_acquire) - 1; i >= 0;
         i = g_nameList[i].next) {
        const NameWatch& w = g_nameList[i];
        if (w.hash != hash || w.tag != tag || std::wcscmp(w.name, name) != 0 || !SameLiteral(w.className, className))
            continue;
        if (w.enabled.load(std::memory_order_acquire) && StateOf(w) == NameState::Live) return true;
    }
    return false;
}

// Disable that name watch: its record and its keyed entry. A retired record stays with its literals, so a
// later watch of it re-enables it.
bool UnwatchNameScoped(const wchar_t* className, const wchar_t* name, int tag, PreFn pre, PostFn post) {
    if (!name) return false;
    const std::uint32_t hash = HashOf(className, name, tag);
    std::lock_guard<std::mutex> lk(g_regMutex);
    NameWatch* w = FindRecord(hash, className, name, tag, pre, post);
    if (!w) return false;
    SetEnabled(*w, false);
    return true;
}

// The class a name-form row scopes its watch to: none for an AnyClass row, its class for a Declared one.
bool ScopeOf(const facts::Function& row, const wchar_t*& cls) {
    if (row.GetMode() == facts::Mode::AnyClass && !row.Class()) {
        cls = nullptr;
        return true;
    }
    if (row.GetMode() == facts::Mode::Declared && row.Class()) {
        cls = row.Class();
        return true;
    }
    UE_LOGE("script-gate: row %s cannot be a name watch (an AnyClass row with no class, or a Declared one with "
            "its class)", row.Ident());
    return false;
}

}  // namespace

bool WatchName(const facts::Function& row, int tag, PreFn pre, PostFn post) {
    const wchar_t* cls = nullptr;
    const bool ok = ScopeOf(row, cls) && WatchNameScoped(cls, row.Name(), tag, pre, post);
    row.NoteUse(facts::kUseScriptGate, ok);
    return ok;
}

void DevSetJudgeObserver(JudgeObserver observer) { g_judgeObserver.store(observer, std::memory_order_release); }

bool UnwatchName(const facts::Function& row, int tag, PreFn pre, PostFn post) {
    const wchar_t* cls = nullptr;
    return ScopeOf(row, cls) && UnwatchNameScoped(cls, row.Name(), tag, pre, post);
}

bool NameWatchLive(const facts::Function& row, int tag) {
    const wchar_t* cls = nullptr;
    return ScopeOf(row, cls) && ScopedWatchLive(cls, row.Name(), tag);
}

void DebugForEachWatch(WatchVisitor visit, void* ctx) {
    if (!visit) return;
    for (const Entry& e : g_fnTable)
        if (e.key.load(std::memory_order_acquire) && e.enabled.load(std::memory_order_relaxed))
            visit(ctx, reinterpret_cast<void*>(e.key.load(std::memory_order_relaxed)), nullptr, nullptr, e.tag);
    const int n = g_nameListCount.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) {
        const NameWatch& w = g_nameList[i];
        if (w.enabled.load(std::memory_order_relaxed)) visit(ctx, nullptr, w.className, w.name, w.tag);
    }
}

}  // namespace ue_wrap::script_gate
