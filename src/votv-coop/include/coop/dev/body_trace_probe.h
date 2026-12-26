// coop/dev/body_trace_probe.h -- [dev] whether a player's body stands in a sight line.
//
// Our sight tests (the killer wisp's reach, a follower's, a hit's, the nameplates') trace the {WorldStatic, WorldDynamic}
// object set and take a player's body for no part of it. This asks the engine: the same trace, with no ignore list, from four
// sides at a wisp's height to four points of the body, one log line a point with what each trace met. The control beside it
// adds the Pawn and PhysicsBody sets, where the body must be met, so a trace that never reaches the body cannot read as clear.

#pragma once

namespace coop::dev::body_trace_probe {

// Trace to `body` through its `mesh` and log it as `pose`. `ctx` is the trace's own actor, which the engine skips, so never
// `body`. Game thread.
void Say(const char* pose, void* body, void* mesh, void* ctx);

}  // namespace coop::dev::body_trace_probe
