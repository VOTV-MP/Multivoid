// ue_wrap/core/class_ready.h -- "call this when the class named X is loaded": the one wait for a class.
//
// The game loads a Blueprint class on demand, so a wrapper that reads a class's offsets or functions may ask before the
// class exists, and used to ask again on a timer of its own, each ask a lookup. WhenLoaded replaces the timer: when the class
// is loaded now the call is made at once, else when the object index announces a class of that name loaded
// (object_index::Listener::OnClassLoaded, which says why that is a check and not an engine event).
//
// An entry stays for the process, so a class that is unlisted and listed again (a Blueprint class dies with its world and
// loads again with the next one) calls the function again: what it read from the old class (an offset, a function, the class
// pointer itself) is stale, and the function resolves it again. A listing is called once: the entry remembers the listing
// (object_index::ClassListingId) it was last called for, so the announce of a listing it was called for at once, or a repeat
// of an announce, calls nothing, while a reload is a new listing even at the same address. Game thread; the function runs on
// it, inside the index's drain when it was deferred, so it reads and may not create or destroy objects.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ue_wrap::class_ready {

using Fn = void (*)(void* ctx, void* cls);

// Call `fn(ctx, cls)` now when the class `name` (short name, compared without case) is loaded, and again each time a class
// of that name finishes loading. One entry per (name, fn, ctx): a repeat is a no-op that answers true and calls nothing. False
// when the entry could not be made: a null argument, the index refusing the listener (a call from inside its drain; ask again
// from a tick), or the table of 64 entries full: said once in the log, and every later ask answers false at once, with no
// lookup and no scan, a repeat of a registered entry included. Bounded: callers register once, not per tick.
bool WhenLoaded(const wchar_t* name, Fn fn, void* ctx);

// A read-only view of one entry, for the travel arm of coop/dev/class_ready_drill (a measure of what an entry holds once the world
// it was called in is gone). `lastCls` and `lastListing` are what the entry's function was last called with: null and 0 while it
// has not been called. `name` stays valid for the process (the table only grows), though a reader copies what it keeps.
struct EntryView {
    const wchar_t* name;
    void*          lastCls;
    uint64_t       lastListing;
};
// False past the last entry, or for a null `out`. Game thread.
bool EntryAt(size_t i, EntryView* out);

// Boot check of the table on fake classes, names and listings (no engine): an immediate call, a deferred one, a repeat, the
// announce of a listing already called for, a class loaded again at the same address, a name that does not match, and the
// bound. Logs "class_ready selftest ALL PASS (<n> checks)" or one FAIL line per check.
bool RunSelftest();

}  // namespace ue_wrap::class_ready
