// ue_wrap/core/class_ready.cpp -- see ue_wrap/core/class_ready.h.
#include "ue_wrap/core/class_ready.h"

#include "ue_wrap/core/class_name_key.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwchar>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ue_wrap::class_ready {

// A group of watched classes (class_ready.h): what it names, what it holds of them now, and whether `ready` stands.
struct Group {
    std::wstring      names[kMaxNames];
    int               n = 0;
    ReadyFn           ready = nullptr;
    GoneFn            gone = nullptr;
    void*             ctx = nullptr;
    void*             cls[kMaxNames] = {};        // the class each name is listed under now; null = not listed
    uint64_t          listing[kMaxNames] = {};    // that class's listing (object_index::ClassListingId); 0 = not listed
    bool              refused = false;            // `ready` answered false for the listings in `refusedAt`
    uint64_t          refusedAt[kMaxNames] = {};
    std::atomic<bool> up{false};                  // `ready` answered true for the current listings, and none was unlisted since
};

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

// ---- groups --------------------------------------------------------------------------------------------------------------------

struct Ref {
    Group* g;
    int    i;
};

// The index's three reads a group makes, so the boot check can drive the groups on fake classes.
struct Index {
    void* (*byName)(const wchar_t* name);
    uint64_t (*idOf)(void* cls);
    const wchar_t* (*nameOf)(void* cls);
};
const Index kRealIndex{&OI::ClassByName, &OI::ClassListingId, &OI::ClassListedName};

// Game thread only. A group lives for the process; its address is the handle a wrapper keeps.
std::vector<std::unique_ptr<Group>>                                             g_groups;
// The groups that name a class, by its short name: an announced class meets only those, with no scan of the groups.
std::unordered_map<std::wstring, std::vector<Ref>, ClassNameHash, ClassNameEq> g_byName;
// The groups that hold a listing, by its identity: an unlisting finds them with one lookup.
std::unordered_map<uint64_t, std::vector<Ref>>                                  g_byListing;
bool                                                                            g_goneOff = false;

void Forget(const Group& g, int i) {
    const auto it = g_byListing.find(g.listing[i]);
    if (it == g_byListing.end()) return;
    std::vector<Ref>& v = it->second;
    for (size_t k = 0; k < v.size(); ++k)
        if (v[k].g == &g && v[k].i == i) { v[k] = v.back(); v.pop_back(); break; }
    if (v.empty()) g_byListing.erase(it);
}

// The class at name `i` stops being the group's: its listing was unlisted, or replaced by a new one. A group that was ready
// says gone, once, before it can be ready again.
void Drop(Group& g, int i) {
    if (g.listing[i] == 0) return;
    Forget(g, i);
    g.cls[i] = nullptr;
    g.listing[i] = 0;
    g.refused = false;
    if (g.up.exchange(false, std::memory_order_acq_rel) && g.gone && !g_goneOff) g.gone(g.ctx);
}

std::wstring Label(const Group& g) {
    std::wstring s;
    for (int i = 0; i < g.n; ++i) {
        if (i) s += L"+";
        s += g.names[i];
    }
    return s;
}

// Ready, once, when every class is listed and the set is not one a refusal already judged.
void Evaluate(Group& g) {
    if (g.up.load(std::memory_order_acquire)) return;
    for (int i = 0; i < g.n; ++i)
        if (g.listing[i] == 0) return;
    if (g.refused) {
        bool same = true;
        for (int i = 0; i < g.n; ++i) same = same && g.refusedAt[i] == g.listing[i];
        if (same) return;
    }
    if (g.ready(g.ctx, g.cls)) {
        g.refused = false;
        g.up.store(true, std::memory_order_release);
        return;
    }
    g.refused = true;
    for (int i = 0; i < g.n; ++i) g.refusedAt[i] = g.listing[i];
    UE_LOGW("class_ready: the group %ls is loaded but refused by its wrapper -- asked again when one of its classes is listed anew",
            Label(g).c_str());
}

// The group hears `cls`, listed as `listing`, under its name `i`: a listing it holds is a repeat; another one replaces it.
void Take(Group& g, int i, void* cls, uint64_t listing) {
    if (!cls || listing == 0 || g.listing[i] == listing) return;
    if (g.listing[i] != 0) Drop(g, i);   // listed anew with no unlisting heard first: the old one is gone before the new is taken
    g.cls[i] = cls;
    g.listing[i] = listing;
    g_byListing[listing].push_back(Ref{&g, i});
    Evaluate(g);
}

// The announce of a loaded class to the groups that name it. The refs are counted first and read by position: a group a ready
// function makes is added to the same list and waits for the next class.
void GroupsHearLoaded(const Index& ix, void* cls) {
    if (g_groups.empty()) return;
    const wchar_t* const listed = ix.nameOf(cls);
    if (!listed) return;
    const auto it = g_byName.find(std::wstring_view(listed));
    if (it == g_byName.end()) return;
    const uint64_t listing = ix.idOf(cls);
    std::vector<Ref>& refs = it->second;
    const size_t n = refs.size();
    for (size_t k = 0; k < n; ++k) {
        const Ref r = refs[k];
        Take(*r.g, r.i, cls, listing);
    }
}

// The announce of an unlisting to the groups that hold that listing. A copy of the refs: dropping edits the table.
void GroupsHearUnlisted(uint64_t listingId) {
    const auto it = g_byListing.find(listingId);
    if (it == g_byListing.end()) return;
    const std::vector<Ref> refs = it->second;
    for (const Ref& r : refs) Drop(*r.g, r.i);
}

bool SameGroup(const Group& g, const wchar_t* const* names, int n, ReadyFn ready, void* ctx) {
    if (g.n != n || g.ready != ready || g.ctx != ctx) return false;
    for (int i = 0; i < n; ++i)
        if (!ClassNameEq{}(g.names[i], names[i])) return false;
    return true;
}

Group* WatchOn(const Index& ix, const wchar_t* const* names, int n, ReadyFn ready, GoneFn gone, void* ctx) {
    if (!names || n < 1 || n > kMaxNames || !ready) return nullptr;
    for (int i = 0; i < n; ++i)
        if (!names[i] || !*names[i]) return nullptr;
    for (const std::unique_ptr<Group>& g : g_groups)
        if (SameGroup(*g, names, n, ready, ctx)) return g.get();
    g_groups.push_back(std::make_unique<Group>());
    Group& g = *g_groups.back();
    g.n = n;
    g.ready = ready;
    g.gone = gone;
    g.ctx = ctx;
    for (int i = 0; i < n; ++i) {
        g.names[i] = names[i];
        g_byName[g.names[i]].push_back(Ref{&g, i});
    }
    for (int i = 0; i < n; ++i) {
        void* const now = ix.byName(names[i]);
        if (now) Take(g, i, now, ix.idOf(now));
    }
    return &g;
}

void OnClassLoaded(void*, void* cls) {
    if (g_count) Notify(cls, &OI::ClassListedName, &OI::ClassListingId);
    GroupsHearLoaded(kRealIndex, cls);
}

void OnClassUnlisted(void*, void*, uint64_t listingId) { GroupsHearUnlisted(listingId); }

const OI::Listener kListener{nullptr, nullptr, nullptr, nullptr, nullptr, &OnClassLoaded, &OnClassUnlisted};

}  // namespace

Group* Watch(const wchar_t* const* names, int n, ReadyFn ready, GoneFn gone, void* ctx) {
    UE_ASSERT_GAME_THREAD("class_ready::Watch");
    // The listener goes in before the first group, so its add-time replay of every loaded class meets no group.
    if (!g_listening) g_listening = OI::AddListener(kListener);
    if (!g_listening) return nullptr;
    return WatchOn(kRealIndex, names, n, ready, gone, ctx);
}

bool IsReady(const Group* g) { return g && g->up.load(std::memory_order_acquire); }

bool GroupAt(size_t i, GroupView* out) {
    if (i >= g_groups.size() || !out) return false;
    const Group& g = *g_groups[i];
    *out = GroupView{};
    out->n = g.n;
    out->ready = g.up.load(std::memory_order_acquire);
    for (int k = 0; k < g.n; ++k) {
        out->names[k] = g.names[k].c_str();
        out->cls[k] = g.cls[k];
        out->listing[k] = g.listing[k];
    }
    return true;
}

void DebugSetGoneOff(bool on) { g_goneOff = on; }

namespace {

// The boot check's way back: every group from `first` on, and the table entries naming them.
void DiscardGroupsFrom(size_t first) {
    const auto removed = [&](const Ref& r) {
        for (size_t k = first; k < g_groups.size(); ++k)
            if (g_groups[k].get() == r.g) return true;
        return false;
    };
    for (auto it = g_byName.begin(); it != g_byName.end();) {
        it->second.erase(std::remove_if(it->second.begin(), it->second.end(), removed), it->second.end());
        it = it->second.empty() ? g_byName.erase(it) : std::next(it);
    }
    for (auto it = g_byListing.begin(); it != g_byListing.end();) {
        it->second.erase(std::remove_if(it->second.begin(), it->second.end(), removed), it->second.end());
        it = it->second.empty() ? g_byListing.erase(it) : std::next(it);
    }
    g_groups.erase(g_groups.begin() + static_cast<ptrdiff_t>(first), g_groups.end());
}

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

    // Groups, on four fake classes the fake index lists when this check says so. `Hear` is the announce of a class loaded and
    // `Unlist` the announce of its listing ending: the two calls the index's listener makes.
    {
        static char     fc[4];
        static uint64_t fid[4] = {};
        static const wchar_t* const fname[4] = {L"__cr_selftest_ga", L"__cr_selftest_gb", L"__cr_selftest_gc", L"__cr_selftest_gd"};
        struct Probe {
            int   ready = 0, gone = 0;
            bool  accept = true;
            void* c0 = nullptr;
            void* c1 = nullptr;
        };
        static Probe probe1, probe2, probe3, many[80];
        static char  seq[32];
        static int   seqN = 0;
        struct FX {
            static void* ByName(const wchar_t* name) {
                for (int k = 0; k < 4; ++k)
                    if (fid[k] && ::_wcsicmp(name, fname[k]) == 0) return &fc[k];
                return nullptr;
            }
            static uint64_t IdOf(void* cls) {
                for (int k = 0; k < 4; ++k)
                    if (cls == &fc[k]) return fid[k];
                return 0;
            }
            static const wchar_t* NameOf(void* cls) {
                for (int k = 0; k < 4; ++k)
                    if (cls == &fc[k]) return fname[k];
                return nullptr;
            }
            static bool Ready(void* ctx, void* const* classes) {
                Probe* const p = static_cast<Probe*>(ctx);
                ++p->ready;
                p->c0 = classes[0];
                p->c1 = classes[1];
                if (ctx == &probe1 && seqN < 31) seq[seqN++] = 'R';
                return p->accept;
            }
            static void Gone(void* ctx) {
                ++static_cast<Probe*>(ctx)->gone;
                if (ctx == &probe1 && seqN < 31) seq[seqN++] = 'G';
            }
        };
        const Index ix{&FX::ByName, &FX::IdOf, &FX::NameOf};
        const auto hear = [&](int k) { GroupsHearLoaded(ix, &fc[k]); };
        const auto unlist = [&](int k) {
            const uint64_t id = fid[k];
            fid[k] = 0;
            GroupsHearUnlisted(id);
        };
        const wchar_t* const ab[2] = {fname[0], fname[1]};
        const wchar_t* const abUpper[2] = {L"__CR_SELFTEST_GA", L"__cr_selftest_GB"};
        const wchar_t* const justC[1] = {fname[2]};
        const wchar_t* const justD[1] = {fname[3]};
        const size_t groupsBefore = g_groups.size();

        fid[0] = 101;   // a is loaded; b is not
        Group* const g1 = WatchOn(ix, ab, 2, &FX::Ready, &FX::Gone, &probe1);
        ok(g1 && probe1.ready == 0 && !IsReady(g1), "a group with a class not loaded waits and is not ready");
        fid[1] = 102;
        hear(1);
        ok(probe1.ready == 1 && probe1.c0 == &fc[0] && probe1.c1 == &fc[1] && IsReady(g1),
           "ready runs once every class is loaded, with the classes in the order of the names");
        hear(1);
        ok(probe1.ready == 1, "the announce of a listing the group holds calls nothing");
        unlist(1);
        ok(probe1.gone == 1 && !IsReady(g1) && seqN == 2 && seq[0] == 'R' && seq[1] == 'G',
           "a ready group's class unlisted says gone once");
        GroupsHearUnlisted(102);
        GroupsHearUnlisted(0);
        ok(probe1.gone == 1, "an unlisting of a listing the group no longer holds says nothing");
        fid[1] = 103;
        hear(1);
        ok(probe1.ready == 2 && probe1.c1 == &fc[1] && IsReady(g1) && seqN == 3 && seq[2] == 'R',
           "a class listed anew makes the group ready again, after its gone");
        fid[0] = 104;
        hear(0);
        ok(probe1.gone == 2 && probe1.ready == 3 && seqN == 5 && seq[3] == 'G' && seq[4] == 'R',
           "a listing replaced with no unlisting heard says gone, then ready, in that order");
        GroupsHearUnlisted(101);
        ok(probe1.gone == 2 && IsReady(g1), "the unlisting of a replaced listing, heard late, says nothing");

        GroupView view{};
        ok(GroupAt(groupsBefore, &view) && view.n == 2 && view.ready && view.cls[0] == &fc[0] && view.cls[1] == &fc[1] &&
               view.listing[0] == 104 && view.listing[1] == 103 && !GroupAt(g_groups.size(), &view) && !GroupAt(0, nullptr),
           "a group's view holds its classes and listings, and ends past the last");

        probe2.accept = false;
        fid[2] = 201;
        Group* const g2 = WatchOn(ix, justC, 1, &FX::Ready, &FX::Gone, &probe2);
        ok(g2 && probe2.ready == 1 && !IsReady(g2), "a class loaded now makes ready run at once, and a refusal leaves the group not ready");
        hear(2);
        ok(probe2.ready == 1, "a refused set is not asked again for its own listing");
        unlist(2);
        ok(probe2.gone == 0, "a group that never was ready says no gone");
        fid[2] = 202;
        probe2.accept = true;
        hear(2);
        ok(probe2.ready == 2 && IsReady(g2), "a refused group is asked again when a class is listed anew");

        ok(WatchOn(ix, abUpper, 2, &FX::Ready, &FX::Gone, &probe1) == g1 && probe1.ready == 3,
           "a repeat Watch of (names without case, ready, ctx) answers the same group and calls nothing");
        Group* const g3 = WatchOn(ix, ab, 2, &FX::Ready, &FX::Gone, &probe3);
        ok(g3 && g3 != g1 && probe3.ready == 1 && IsReady(g3), "another ctx is its own group, and ready runs at once for classes loaded now");

        ok(!WatchOn(ix, nullptr, 1, &FX::Ready, &FX::Gone, &probe1) && !WatchOn(ix, ab, 0, &FX::Ready, &FX::Gone, &probe1) &&
               !WatchOn(ix, ab, kMaxNames + 1, &FX::Ready, &FX::Gone, &probe1) && !WatchOn(ix, ab, 2, nullptr, &FX::Gone, &probe1),
           "a null argument or a count out of range makes no group");
        bool every = true;
        for (Probe& p : many) every = (WatchOn(ix, justD, 1, &FX::Ready, &FX::Gone, &p) != nullptr) && every;
        ok(every && g_groups.size() >= groupsBefore + 80, "the groups are not bounded: eighty more for a class not loaded");
        fid[3] = 301;
        hear(3);
        bool all = true;
        for (const Probe& p : many) all = all && p.ready == 1;
        ok(all, "one announce reaches every group that names the class, once each");

        DiscardGroupsFrom(groupsBefore);
        ok(g_groups.size() == groupsBefore && g_byName.find(std::wstring_view(fname[0])) == g_byName.end() &&
               g_byListing.find(104) == g_byListing.end() && g_byListing.find(301) == g_byListing.end(),
           "the group check leaves no group and no table entry behind");
    }

    if (failed == 0) UE_LOGI("class_ready selftest ALL PASS (%d checks)", checks);
    else             UE_LOGE("class_ready selftest: %d/%d FAILED", failed, checks);
    return failed == 0;
}

}  // namespace ue_wrap::class_ready
