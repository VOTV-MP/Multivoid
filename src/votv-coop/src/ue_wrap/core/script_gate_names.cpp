// ue_wrap/core/script_gate_names.cpp -- the script gate's name watches: registration by a row's names,
// the resolve that turns those names into keys on the game thread, and the judging of a class-scoped
// watch's class. The tables are script_gate.cpp's, shared through script_gate_detail.h.

#include "ue_wrap/core/script_gate.h"

#include "script_gate_detail.h"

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

// The record of that name watch, by the match a registration and a retirement share, or null. Any thread: the
// list only grows, and a record's literals and callbacks never change once it is published.
NameWatch* FindRecord(const wchar_t* className, const wchar_t* name, int tag, PreFn pre, PostFn post) {
    const int n = g_nameListCount.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) {
        NameWatch& w = g_nameList[i];
        if (w.tag == tag && w.pre == pre && w.post == post && std::wcscmp(w.name, name) == 0 &&
            SameLiteral(w.className, className))
            return &w;
    }
    return nullptr;
}

// Turn a record on or off, counting the edge once: the keyed entry carries the flag the loop reads once the
// name resolved, the record itself before. Under the registration mutex.
void SetEnabled(NameWatch& w, bool on) {
    const int slot = w.slot.load(std::memory_order_relaxed);
    std::atomic<bool>& flag = slot >= 0 ? g_nameTable[slot].enabled : w.enabled;
    if (flag.exchange(on, std::memory_order_release) != on)
        g_nameWatches.fetch_add(on ? 1 : -1, std::memory_order_release);
    w.enabled.store(on, std::memory_order_release);
}

// A name watch, class-scoped when `className` is set. A name's key is its FName, unknown until the
// game thread converts it; until then the watch is a record in the list and holds no keyed slot, and
// the resolve gives it its one entry in the table.
bool WatchNameScoped(const wchar_t* className, const wchar_t* name, int tag, PreFn pre, PostFn post) {
    if (!name || !*name || (className && !*className) || (!pre && !post)) return false;
    if (RefusedUninstalled("WatchName")) return false;
    std::lock_guard<std::mutex> lk(g_regMutex);
    if (NameWatch* w = FindRecord(className, name, tag, pre, post)) {
        // A dead watch stays dead: a re-watch of it takes no slot, and a consumer asking sees it settled.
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
    NameWatch& w = g_nameList[n];
    w.name = name;
    w.className = className;
    w.tag = tag;
    w.pre = pre;
    w.post = post;
    w.enabled.store(true, std::memory_order_relaxed);
    g_nameListCount.store(n + 1, std::memory_order_release);   // published last
    g_nameWatches.fetch_add(1, std::memory_order_release);
    g_namesPending.fetch_add(1, std::memory_order_release);
    if (className)
        UE_LOGI("script_gate: watching '%ls' of class '%ls' tag=%d -- pending the game-thread name resolve",
                name, className, tag);
    else
        UE_LOGI("script_gate: watching '%ls' tag=%d -- pending the game-thread name resolve", name, tag);
    GT::Post([] { ResolvePendingNames(); });
    return true;
}

// The list, not the table: a watch is a record from its registration, and its keyed entry exists only once
// its name resolved. A name that resolved into a FULL table, or whose class has no such body, is Dead
// and reads as not live, which is the truth.
bool ScopedWatchLive(const wchar_t* className, const wchar_t* name, int tag) {
    if (!name) return false;
    const int n = g_nameListCount.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) {
        const NameWatch& w = g_nameList[i];
        if (w.name != name || w.className != className || w.tag != tag) continue;
        if (w.enabled.load(std::memory_order_acquire) && StateOf(w) == NameState::Live) return true;
    }
    return false;
}

// Live, or dead for good: a dead record keeps its literals, so the consumer is told rather than waiting.
bool ScopedWatchSettled(const wchar_t* className, const wchar_t* name, int tag) {
    if (!name) return false;
    const int n = g_nameListCount.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) {
        const NameWatch& w = g_nameList[i];
        if (w.name != name || w.className != className || w.tag != tag) continue;
        const NameState s = StateOf(w);
        if (s == NameState::Dead) return true;
        if (s == NameState::Live && w.enabled.load(std::memory_order_acquire)) return true;
    }
    return false;
}

}  // namespace

namespace {
// Disable that name watch: its record, and its keyed entry once the name resolved. A pending one is kept
// disabled with its literals, so a later watch of it re-enables it.
bool UnwatchNameScoped(const wchar_t* className, const wchar_t* name, int tag, PreFn pre, PostFn post) {
    if (!name) return false;
    std::lock_guard<std::mutex> lk(g_regMutex);
    NameWatch* w = FindRecord(className, name, tag, pre, post);
    if (!w) return false;
    SetEnabled(*w, false);
    return true;
}
}  // namespace

namespace {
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

bool UnwatchName(const facts::Function& row, int tag, PreFn pre, PostFn post) {
    const wchar_t* cls = nullptr;
    return ScopeOf(row, cls) && UnwatchNameScoped(cls, row.Name(), tag, pre, post);
}

bool NameWatchLive(const facts::Function& row, int tag) {
    const wchar_t* cls = nullptr;
    return ScopeOf(row, cls) && ScopedWatchLive(cls, row.Name(), tag);
}

bool NameWatchSettled(const facts::Function& row, int tag) {
    const wchar_t* cls = nullptr;
    return ScopeOf(row, cls) && ScopedWatchSettled(cls, row.Name(), tag);
}

int PendingNameCount() { return g_namesPending.load(std::memory_order_acquire); }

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

namespace {
// What a class-scoped watch's class says of its name once it is loaded: a body it declares, which the loop runs;
// none, or a native one, which never runs through the loop, so the watch can never fire; or nothing yet, the class
// not loaded or still loading. Game thread (the object index answers there).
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

// The class-scoped watches whose class was not loaded when they resolved, asked when the class set next moves (a
// class gains its first instance or loses its last), so a watch registered before its class loads is judged all
// the same: a class that declares no such body kills it, as the resolve would have. Asking a class dispatches
// nothing, so it runs under the registration mutex. One load and a compare while none waits or the set has not
// moved. Game thread.
void JudgeWaitingClasses() {
    if (g_unjudged.load(std::memory_order_relaxed) == 0) return;
    const std::uint64_t set = ue_wrap::object_index::ClassSetVersion();
    if (set == g_judgedAtClassSet) return;
    g_judgedAtClassSet = set;
    int declared = 0, dead = 0;
    std::lock_guard<std::mutex> lk(g_regMutex);
    const int n = g_nameListCount.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) {
        NameWatch& w = g_nameList[i];
        const int slot = w.slot.load(std::memory_order_relaxed);
        if (slot < 0 || StateOf(w) != NameState::Live) continue;
        Entry& e = g_nameTable[slot];
        if (!e.unjudged.load(std::memory_order_relaxed)) continue;
        const ClassAnswer a = AskClass(w.className, w.name);
        if (a == ClassAnswer::NotLoaded) continue;
        e.unjudged.store(false, std::memory_order_relaxed);
        g_unjudged.fetch_sub(1, std::memory_order_relaxed);
        if (a == ClassAnswer::Declared) {
            ++declared;
            continue;
        }
        w.state.store(static_cast<int>(NameState::Dead), std::memory_order_release);
        SetEnabled(w, false);
        ++dead;
        LogNeverFires(w.className, w.name, a);
    }
    if (declared || dead)
        UE_LOGI("script_gate: %d class-scoped watch(es) judged as their classes loaded: %d declared by their class, "
                "%d dead; %d still wait", declared + dead, declared, dead, g_unjudged.load(std::memory_order_relaxed));
}
}  // namespace

void ResolvePendingNames() {
    if (!GT::IsGameThread()) return;
    JudgeWaitingClasses();
    if (g_namesPending.load(std::memory_order_acquire) == 0) return;
    // The string-to-name conversion dispatches ProcessEvent, so it runs OUTSIDE the registration
    // mutex: a registration reached from inside that dispatch would otherwise wait on itself.
    // The records are stable, so the walk needs no copy; the mutex is taken only to give a record its entry.
    const int n = g_nameListCount.load(std::memory_order_acquire);
    for (int j = 0; j < n; ++j) {
        NameWatch& w = g_nameList[j];
        if (StateOf(w) != NameState::Pending) continue;
        const R::FName f = ue_wrap::fname_utils::StringToFName(w.name);
        if (f.ComparisonIndex == 0) continue;   // not yet; the next tick retries
        // A class-scoped watch goes live only with its class's name resolved too.
        R::FName c{};
        if (w.className) {
            c = ue_wrap::fname_utils::StringToFName(w.className);
            if (c.ComparisonIndex == 0) continue;
        }
        // A class-scoped watch fires only for a body its class declares (OtherOwner), and the conversion
        // above adds any name it is given, so a misspelt or mis-copied one resolves all the same: its class
        // is asked now if it is loaded, else when the class set moves (JudgeWaitingClasses).
        const ClassAnswer answer = w.className ? AskClass(w.className, w.name) : ClassAnswer::Declared;
        const bool neverFires = answer == ClassAnswer::Undeclared || answer == ClassAnswer::Native;
        const bool unjudged = w.className && answer == ClassAnswer::NotLoaded;
        std::lock_guard<std::mutex> lk(g_regMutex);
        // A conversion above can re-enter this function, which resolves the same record first.
        if (StateOf(w) != NameState::Pending) continue;
        const bool wasEnabled = w.enabled.load(std::memory_order_relaxed);
        g_namesPending.fetch_sub(1, std::memory_order_release);
        if (wasEnabled) g_nameWatches.fetch_sub(1, std::memory_order_release);   // the pending record's count
        const wchar_t* ofClass = w.className ? L" of class " : L"";
        const wchar_t* cls = w.className ? w.className : L"";
        // A dead record keeps its literals and the mark, so a consumer asking whether the watch
        // has settled is told, rather than waiting for one that never comes.
        auto markDead = [&w] {
            w.enabled.store(false, std::memory_order_release);
            w.state.store(static_cast<int>(NameState::Dead), std::memory_order_release);
        };
        if (neverFires) {
            LogNeverFires(cls, w.name, answer);
            markDead();
            continue;
        }
        // One retired while it waited gets its entry too, disabled: a later watch of it re-enables that
        // slot, where a dropped one would have to resolve again.
        int slot = -1;
        if (Register(g_nameTable, g_nameWatches, g_nameKeyed, NameKey(f), w.tag, w.pre, w.post, w.name,
                     w.className, w.className ? NameKey(c) : 0, /*enabled=*/wasEnabled, unjudged, &slot)) {
            w.slot.store(slot, std::memory_order_relaxed);
            w.state.store(static_cast<int>(NameState::Live), std::memory_order_release);
            const wchar_t* checked = !w.className ? L""
                                     : unjudged ? L"; its class is not loaded yet, and is asked when it loads"
                                                : L", declared by its class";
            if (wasEnabled)
                UE_LOGI("script_gate: name '%ls'%ls%ls resolved (cmp=0x%x number=0x%x) -- the watch is live%ls",
                        w.name, ofClass, cls, f.ComparisonIndex, f.Number, checked);
            else
                UE_LOGI("script_gate: name '%ls'%ls%ls resolved after its watch was retired -- kept for a "
                        "re-watch", w.name, ofClass, cls);
        } else {
            UE_LOGE("script_gate: name '%ls'%ls%ls resolved but the table is full -- the watch is dead",
                    w.name, ofClass, cls);
            markDead();
        }
    }
}

}  // namespace ue_wrap::script_gate
