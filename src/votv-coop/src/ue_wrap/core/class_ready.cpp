// ue_wrap/core/class_ready.cpp -- see ue_wrap/core/class_ready.h.
#include "ue_wrap/core/class_ready.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <cwchar>
#include <string>

namespace ue_wrap::class_ready {
namespace {

namespace OI = object_index;

constexpr size_t kMaxEntries = 64;

struct Entry {
    std::wstring name;
    Fn           fn  = nullptr;
    void*        ctx = nullptr;
};
// Game thread only. A fixed table: a callback that adds an entry during a notify leaves the walk's entries where they are.
Entry  g_table[kMaxEntries];
size_t g_count = 0;
bool   g_listening = false;
bool   g_fullSaid = false;

enum class Add { Kept, Duplicate, Full };

// The entry for (name, fn, ctx), unless the table holds it; when `loadedNow` is a loaded class, `fn` is called with it.
Add AddEntry(const wchar_t* name, Fn fn, void* ctx, void* loadedNow) {
    for (size_t i = 0; i < g_count; ++i)
        if (g_table[i].fn == fn && g_table[i].ctx == ctx && ::_wcsicmp(g_table[i].name.c_str(), name) == 0)
            return Add::Duplicate;
    if (g_count >= kMaxEntries) return Add::Full;
    g_table[g_count++] = Entry{name, fn, ctx};
    if (loadedNow) fn(ctx, loadedNow);
    return Add::Kept;
}

using NameTest = bool (*)(void* cls, const wchar_t* name);

// Every entry whose name `cls` carries, called with it. The entries are counted first: one added by a callback waits for
// the next class.
void Notify(void* cls, NameTest hasName) {
    const size_t n = g_count;
    for (size_t i = 0; i < n; ++i) {
        if (!hasName(cls, g_table[i].name.c_str())) continue;
        const Fn fn = g_table[i].fn;
        void* const ctx = g_table[i].ctx;
        fn(ctx, cls);
    }
}

void OnClassLoaded(void*, void* cls) {
    if (g_count) Notify(cls, &OI::ClassHasName);
}

const OI::Listener kListener{nullptr, nullptr, nullptr, nullptr, nullptr, &OnClassLoaded};

}  // namespace

bool WhenLoaded(const wchar_t* name, Fn fn, void* ctx) {
    UE_ASSERT_GAME_THREAD("class_ready::WhenLoaded");
    if (!name || !*name || !fn) return false;
    // The listener goes in before the first entry, so its add-time replay of every loaded class meets an empty table.
    if (!g_listening) g_listening = OI::AddListener(kListener);
    if (!g_listening) return false;
    if (AddEntry(name, fn, ctx, OI::ClassByName(name)) != Add::Full) return true;
    if (!g_fullSaid) {
        g_fullSaid = true;
        UE_LOGW("class_ready: the table of %zu entries is full -- '%ls' is not waited for", kMaxEntries, name);
    }
    return false;
}

bool RunSelftest() {
    int checks = 0, failed = 0;
    auto ok = [&](bool cond, const char* what) {
        ++checks;
        if (!cond) {
            ++failed;
            UE_LOGE("class_ready selftest FAIL: %s", what);
        }
    };
    static int   calls = 0;
    static void* lastCls = nullptr;
    static char  ctxA, ctxB, loadedCls, laterCls, strangerCls;
    struct Fake {
        static void Hit(void*, void* cls) { ++calls; lastCls = cls; }
        // Only `laterCls` carries a name, and it is the selftest's second.
        static bool Is(void* cls, const wchar_t* name) {
            return cls == &laterCls && ::wcscmp(name, L"__class_ready_selftest_b") == 0;
        }
    };
    const size_t before = g_count;
    const wchar_t* const a = L"__class_ready_selftest_a";
    const wchar_t* const b = L"__class_ready_selftest_b";

    ok(AddEntry(a, &Fake::Hit, &ctxA, &loadedCls) == Add::Kept && calls == 1 && lastCls == &loadedCls,
       "a class loaded now is called at once");
    ok(AddEntry(L"__CLASS_ready_selftest_A", &Fake::Hit, &ctxA, &loadedCls) == Add::Duplicate && calls == 1,
       "a repeat of (name, fn, ctx), the name compared without case, is a no-op that calls nothing");
    ok(AddEntry(a, &Fake::Hit, &ctxB, nullptr) == Add::Kept && calls == 1,
       "another ctx is its own entry, and an unloaded class is not called");
    ok(AddEntry(b, &Fake::Hit, &ctxA, nullptr) == Add::Kept && calls == 1, "a deferred entry waits");
    Notify(&strangerCls, &Fake::Is);
    ok(calls == 1, "a class of another name calls nothing");
    Notify(&laterCls, &Fake::Is);
    ok(calls == 2 && lastCls == &laterCls, "a class of the entry's name loading calls it, with that class");
    Notify(&laterCls, &Fake::Is);
    ok(calls == 3, "the same name loading again calls it again");

    size_t extra = 0;
    while (g_count < kMaxEntries && extra < kMaxEntries)
        AddEntry(a, &Fake::Hit, reinterpret_cast<void*>(0x1000 + ++extra), nullptr);
    ok(g_count == kMaxEntries && AddEntry(b, &Fake::Hit, &ctxB, nullptr) == Add::Full,
       "the table is bounded and refuses past it");

    for (size_t i = before; i < g_count; ++i) g_table[i] = Entry{};
    g_count = before;
    ok(g_count == before, "the test leaves no entry behind");

    if (failed == 0) UE_LOGI("class_ready selftest ALL PASS (%d checks)", checks);
    else             UE_LOGE("class_ready selftest: %d/%d FAILED", failed, checks);
    return failed == 0;
}

}  // namespace ue_wrap::class_ready
