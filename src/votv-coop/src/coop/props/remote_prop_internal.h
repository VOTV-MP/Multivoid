// coop/props/remote_prop_internal.h -- IMPLEMENTATION-PRIVATE shared seam between the
// remote_prop TUs (remote_prop_destroy.cpp / remote_prop_convert.cpp / remote_prop.cpp).
//
// NOT a public header (it lives under src/, not include/): it declares the symbol those TUs
// share across the cuts that split them, and that is NOT part of the public remote_prop.h
// surface. Each is defined in the TU owning the cached state it needs, and called from
// another.
//
// Game-thread only (same contract as the rest of remote_prop).

#pragma once

#include <cstdint>

namespace coop::remote_prop {

// Echo-suppressed local destroy of `actor`: ClearAnyDriveFor, then (if K2_DestroyActor
// resolved) MarkIncomingDestroy and K2_DestroyActor. Defined in remote_prop_destroy.cpp, which
// owns the cached destroy UFunction; called by remote_prop_convert.cpp's OnConvert to retire
// the OLD rendering after a re-skin rebind, without that TU touching the destroy-fn global.
// No-op on a dead or null actor.
void DestroyEchoSuppressed(void* actor);

// Clear the watch WatchWireDestroys set: the session's end (ForceRelease, in remote_prop.cpp,
// calls it; the watch is the destroy TU's state).
void ResetWireDestroys();

// Tells SetElementListener's lane that `eid`'s copy bound here. Defined in remote_prop_destroy.cpp, which holds the pair;
// called by remote_prop.cpp's bind.
void NoteElementBound(uint32_t eid, void* actor);

// Says the summed line of the destroy TU's refusal log once its window is over. Called by Tick, in remote_prop.cpp.
void FlushDestroyRefusals();

}  // namespace coop::remote_prop
