// ue_wrap/core/class_ready.h -- "call this when the class named X is loaded": the one wait for a class.
//
// The game loads a Blueprint class on demand, so a wrapper that reads a class's offsets or functions may ask before the
// class exists, and used to ask again on a timer of its own, each ask a lookup. WhenLoaded replaces the timer: when the class
// is loaded now the call is made at once, else when the object index announces a class of that name loaded
// (object_index::Listener::OnClassLoaded, which says why that is a check and not an engine event).
//
// An entry stays for the process, so a class that is unlisted and listed again (a Blueprint class dies with its world and
// loads again with the next one) calls the function again: what it read from the old class (an offset, a function, the class
// pointer itself) is stale, and the function resolves it again. Game thread; the function runs on it, inside the index's
// drain when it was deferred, so it reads and may not create or destroy objects.
#pragma once

namespace ue_wrap::class_ready {

using Fn = void (*)(void* ctx, void* cls);

// Call `fn(ctx, cls)` now when the class `name` (short name, compared without case) is loaded, and again each time a class
// of that name finishes loading. One entry per (name, fn, ctx): a repeat is a no-op that answers true and calls nothing. False
// when the entry could not be made: a null argument, the index refusing the listener (a call from inside its drain; ask again
// from a tick), or the table of 64 entries full (said once in the log). Bounded: callers register once, not per tick.
bool WhenLoaded(const wchar_t* name, Fn fn, void* ctx);

// Boot check of the table on fake classes and names (no engine): an immediate call, a deferred one, a repeat, a class loaded
// again, a name that does not match, and the bound. Logs "class_ready selftest ALL PASS (<n> checks)" or one FAIL line per check.
bool RunSelftest();

}  // namespace ue_wrap::class_ready
