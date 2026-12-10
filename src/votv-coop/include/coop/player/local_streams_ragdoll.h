// coop/player/local_streams_ragdoll.h -- the ragdoll physics stream of coop/player/local_streams.h, in its own file.

#pragma once

namespace coop::net { class Session; }

namespace coop::local_streams {

// Clear the ragdoll recover edge and the emit counter; called from OnSessionStart.
void ResetRagdollStream();

// Publish the local ragdoll pelvis physics while the native ragdoll exists, and the stop edge on recover. Called from
// Tick, on the game thread.
void TickRagdollStream(coop::net::Session& session, void* local);

}  // namespace coop::local_streams
