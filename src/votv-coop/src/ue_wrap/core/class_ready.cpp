// ue_wrap/core/class_ready.cpp -- see ue_wrap/core/class_ready.h.
#include "ue_wrap/core/class_ready.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <cstdint>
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
    uint64_t     lastListing = 0;   // the listing (object_index::ClassListingId) `fn` was last called for; 0 = none yet
    void*        lastCls = nullptr; // the class `fn` was last called with; null = none yet
};
// Game thread only. A fixed table: a callback that adds an entry during a notify leaves the walk's entries where they are.
Entry  g_table[kMaxEntries];
size_t g_count = 0;
bool   g_listening = false;
bool   g_fullSaid = false;

enum class Add { Kept, Duplicate, Full };

// The entry for (name, fn, ctx), unless the table holds it; when `loadedNow` is a loaded class, `fn` is called with it, and
// the entry remembers `listing`, that class's listing, so the announce of the same listing calls nothing more.
Add AddEntry(const wchar_t* name, Fn fn, void* ctx, void* loadedNow, uint64_t listing) {
    for (size_t i = 0; i < g_count; ++i)
        if (g_table[i].fn == fn && g_table[i].ctx == ctx && ::_wcsicmp(g_table[i].name.c_str(), name) == 0)
            return Add::Duplicate;
    if (g_count >= kMaxEntries) return Add::Full;
    g_table[g_count++] = Entry{name, fn, ctx, loadedNow ? listing : 0, loadedNow};
    if (loadedNow) fn(ctx, loadedNow);
    return Add::Kept;
}

using NameOf = const wchar_t* (*)(void* cls);
using IdOf   = uint64_t (*)(void* cls);

// Every entry whose name `cls` is listed under, called with it, unless the entry was called for this very listing already
// (its immediate call, or an announce of the same listing). The class's name is read once for all entries. The entries are
// counted first: one added by a callback waits for the next class.
void Notify(void* cls, NameOf nameOf, IdOf idOf) {
    const size_t n = g_count;
    const wchar_t* const listed = nameOf(cls);
    if (!listed) return;
    uint64_t listing = 0;
    bool     haveListing = false;
    for (size_t i = 0; i < n; ++i) {
        if (::_wcsicmp(g_table[i].name.c_str(), listed) != 0) continue;
        if (!haveListing) { listing = idOf(cls); haveListing = true; }
        if (listing != 0 && g_table[i].lastListing == listing) continue;
        g_table[i].lastListing = listing;
        g_table[i].lastCls = cls;
        const Fn fn = g_table[i].fn;
        void* const ctx = g_table[i].ctx;
        fn(ctx, cls);
    }
}

void OnClassLoaded(void*, void* cls) {
    if (g_count) Notify(cls, &OI::ClassListedName, &OI::ClassListingId);
}

const OI::Listener kListener{nullptr, nullptr, nullptr, nullptr, nullptr, &OnClassLoaded};

}  // namespace

bool WhenLoaded(const wchar_t* name, Fn fn, void* ctx) {
    UE_ASSERT_GAME_THREAD("class_ready::WhenLoaded");
    if (!name || !*name || !fn) return false;
    if (g_fullSaid) return false;   // the table filled, and the log said so once: a repeat ask costs nothing
    // The listener goes in before the first entry, so its add-time replay of every loaded class meets an empty table.
    if (!g_listening) g_listening = OI::AddListener(kListener);
    if (!g_listening) return false;
    void* const now = OI::ClassByName(name);
    if (AddEntry(name, fn, ctx, now, now ? OI::ClassListingId(now) : 0) != Add::Full) return true;
    g_fullSaid = true;
    UE_LOGW("class_ready: the table of %zu entries is full -- '%ls' is not waited for", kMaxEntries, name);
    return false;
}

bool EntryAt(size_t i, EntryView* out) {
    if (i >= g_count || !out) return false;
    *out = EntryView{g_table[i].name.c_str(), g_table[i].lastCls, g_table[i].lastListing};
    return true;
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
    static int      calls = 0;
    static void*    lastCls = nullptr;
    static uint64_t fakeListing = 0;
    static char     ctxA, ctxB, loadedCls, laterCls, strangerCls;
    struct Fake {
        static void Hit(void*, void* cls) { ++calls; lastCls = cls; }
        // The names the fake index lists the three classes under, and the listing of whichever is announced.
        static const wchar_t* Name(void* cls) {
            if (cls == &loadedCls) return L"__class_ready_selftest_a";
            if (cls == &laterCls) return L"__class_ready_selftest_b";
            return L"__class_ready_selftest_other";
        }
        static uint64_t Listing(void*) { return fakeListing; }
    };
    const size_t before = g_count;
    const wchar_t* const a = L"__class_ready_selftest_a";
    const wchar_t* const b = L"__class_ready_selftest_b";

    ok(AddEntry(a, &Fake::Hit, &ctxA, &loadedCls, 7) == Add::Kept && calls == 1 && lastCls == &loadedCls,
       "a class loaded now is called at once");
    ok(AddEntry(L"__CLASS_ready_selftest_A", &Fake::Hit, &ctxA, &loadedCls, 7) == Add::Duplicate && calls == 1,
       "a repeat of (name, fn, ctx), the name compared without case, is a no-op that calls nothing");
    ok(AddEntry(a, &Fake::Hit, &ctxB, nullptr, 0) == Add::Kept && calls == 1,
       "another ctx is its own entry, and an unloaded class is not called");
    ok(AddEntry(b, &Fake::Hit, &ctxA, nullptr, 0) == Add::Kept && calls == 1, "a deferred entry waits");

    fakeListing = 5;
    Notify(&strangerCls, &Fake::Name, &Fake::Listing);
    ok(calls == 1, "a class of another name calls nothing");

    // The late listener's replay and a repeat announce meet an entry already called for the listing: the immediate call
    // above was for listing 7, so only the entry still waiting is called.
    fakeListing = 7;
    Notify(&loadedCls, &Fake::Name, &Fake::Listing);
    ok(calls == 2 && lastCls == &loadedCls, "an announce of the listing an entry was called for at once calls only the others");
    Notify(&loadedCls, &Fake::Name, &Fake::Listing);
    ok(calls == 2, "the same listing announced again calls nothing");
    fakeListing = 8;
    Notify(&loadedCls, &Fake::Name, &Fake::Listing);
    ok(calls == 4, "the class loading again, at the same address, is a new listing and calls every entry of its name again");
    fakeListing = 9;
    Notify(&laterCls, &Fake::Name, &Fake::Listing);
    ok(calls == 5 && lastCls == &laterCls, "a class of the deferred entry's name loading calls it, with that class");
    Notify(&laterCls, &Fake::Name, &Fake::Listing);
    ok(calls == 5, "a repeat of that listing's announce calls nothing");

    size_t extra = 0;
    while (g_count < kMaxEntries && extra < kMaxEntries)
        AddEntry(a, &Fake::Hit, reinterpret_cast<void*>(0x1000 + ++extra), nullptr, 0);
    ok(g_count == kMaxEntries && AddEntry(b, &Fake::Hit, &ctxB, nullptr, 0) == Add::Full,
       "the table is bounded and refuses past it");

    for (size_t i = before; i < g_count; ++i) g_table[i] = Entry{};
    g_count = before;
    ok(g_count == before, "the test leaves no entry behind");

    if (failed == 0) UE_LOGI("class_ready selftest ALL PASS (%d checks)", checks);
    else             UE_LOGE("class_ready selftest: %d/%d FAILED", failed, checks);
    return failed == 0;
}

}  // namespace ue_wrap::class_ready
