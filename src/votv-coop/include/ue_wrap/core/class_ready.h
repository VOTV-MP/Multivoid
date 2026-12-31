// ue_wrap/core/class_ready.h -- "call this when the classes I need are loaded, and again when one is gone": the one wait for classes.
//
// The game loads a Blueprint class on demand, so a wrapper that reads a class's offsets or functions may ask before the class
// exists, and used to ask again on a timer of its own, each ask a lookup. A wrapper watches the classes it needs together as ONE
// group instead. Its `ready` function runs when every class named is loaded (at once when they are loaded now), else when the
// object index announces the last of them loaded (object_index::Listener::OnClassLoaded, which says why that is a check and not an
// engine event), and again whenever any of them is listed anew: a Blueprint class dies with its world and loads again with the
// next one, so what `ready` read from the old class (an offset, a function, the class pointer itself) is stale. Its `gone`
// function runs once when a class of a group that was ready, or that `ready` refused, is unlisted (object_index::Listener::
// OnClassUnlisted), before any later `ready`, and drops what `ready` took, a refusing `ready` included: it may have stored state
// on its way to false. A group is the one shape of "resolved?": no wrapper keeps a latch, a stored class pointer or
// a reload rule of its own, and IsReady is one load. Game thread; the functions run on it, inside the index's drain when they were
// deferred, so they read and may not create or destroy objects.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ue_wrap::class_ready {

constexpr int kMaxNames = 8;

struct Group;

// Runs on the game thread with the classes in the order of `names` (each loaded, none read through before it is checked): in
// the call that makes the group (when every class is loaded now) or in the index's drain, so it reads and may not create or
// destroy objects. True: the wrapper resolved from these classes. False: a class is loaded but wrong (a property or function the
// wrapper needs is missing); the group stays refused for this set of listings, said once in the log, and is asked again only
// when one of the classes is listed anew.
using ReadyFn = bool (*)(void* ctx, void* const* classes);
// Runs once when a class of a group that is ready, or that `ready` refused, is unlisted (or replaced by a new listing), before
// any later `ready`. Drops everything `ready` took, whether it returned true or false.
using GoneFn = void (*)(void* ctx);

// Watch the classes `names[0..n)` (short names, compared without case; 1 to kMaxNames of them). One group per (names, ready,
// ctx): a repeat answers the same group and calls nothing. `ready` is called before this returns when every class is loaded
// now, wherever Watch is called from. Null for a null argument, `n` out of range, or the index refusing the class_ready listener
// (the first Watch of the process from inside the index's drain: ask again from a tick). No bound on the number of groups.
// Where two listings of a name stand at once, the group takes the newest loaded one (object_index::ClassByName). Game thread.
Group* Watch(const wchar_t* const* names, int n, ReadyFn ready, GoneFn gone, void* ctx);

// Whether `ready` has run for the group's current listings and returned true, with no class of it unlisted since. One load; null
// answers false. Game thread: what a wrapper pairs with it (offsets, functions, class pointers) is plain state that `gone`
// rewrites on the game thread, so the answer is no licence to read that state from another one.
bool IsReady(const Group* g);

// A read-only view of one group, for the travel arm of coop/dev/class_ready_drill. `cls` and `listing` are what the group holds
// now: null and 0 for a class not listed. Game thread.
struct GroupView {
    int            n;
    bool           ready;
    const wchar_t* names[kMaxNames];
    void*          cls[kMaxNames];
    uint64_t       listing[kMaxNames];
};
// False past the last group, or for a null `out`.
bool GroupAt(size_t i, GroupView* out);

// Red arm of coop/dev/class_ready_drill=unload: while on, `gone` is never called. Off by default. Game thread.
void DebugSetGoneOff(bool on);

// Red arm of coop/dev/class_ready_drill=travel: from now on this one group, the drill's own, hears no class go and keeps the
// listings it has, so it stands ready on a class that ended. Never undone. Game thread.
void DebugSetDeaf(Group* g);

// Boot check of the groups on fake classes, names and listings (no engine): ready once every class is loaded, in the order of the
// names, not again for a listing it holds, gone once for an unlisting and before the next ready (for a refused group too), a
// listing replaced with no unlisting heard, a refused set asked again on a new listing, a repeat Watch, a bad argument, and no bound on the groups. Logs
// "class_ready selftest ALL PASS (<n> checks)" or one FAIL line per check.
bool RunSelftest();

}  // namespace ue_wrap::class_ready
