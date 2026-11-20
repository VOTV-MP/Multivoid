// coop/dev/build_state_probe.h -- [dev] the building-state probe: how a nail, a wall and a poster are born, changed and
// found, measured where the Blueprint dumps stop (env VOTVCOOP_BUILD_STATE_PROBE=1 on BOTH peers, the peers' folder
// VOTVCOOP_CAN_DIR, absolute; run with a fresh host). It judges nothing: its lines are the result, and each peer ends on
// `build-probe: DONE`. The host runs the acts once the client's join is over:
//   keys  -- a prop box spawned near the client; the client asks the game's key registry for the mirror and for a
//            save-loaded prop.
//   nails -- a nail put in by the projectile verb and by the held verb, each logged through its own bodies and the finish
//            of its spawn; then a break by the constraint, by the delegate's body and by the nail's damage; then a
//            record with `broken` set, applied to a live nail.
//   walls -- an unfinished wall and a finished one made the wallbuilder's way, a level wall and a level poster: transform
//            and record; then a record applied to a damaged wall against the game's own setters.
//   nailsB -- over the peers' folder: a pair of boxes nailed while the client holds them as mirrors, the client's copy of
//            that nail built from the host's record, the pair moved, an end destroyed; then a subclass nail, a nail with
//            nothing behind it, one straight down, and the held way with its prop destroyed.
// Off, nothing is registered. Game thread.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::build_state_probe {

// Every pump tick, any role, with or without a session. A latched read when off.
void Tick(coop::net::Session& session);

// The session ended: the steps and the peers' marks start over.
void OnDisconnect();

}  // namespace coop::dev::build_state_probe
