// coop/interactables/atv_crash.h -- a hard crash and an explosion of an ATV throw its passengers off, as the game throws its
// driver.
//
// The game has no passenger seat: ATV_C's own crash and explosion call `punch` on the driver alone, with half the ATV's
// velocity on the bone `head`, and a fitted seat belt skips the crash's call. That call, on the machine that runs the ATV, is
// the crash here, so the belt and the crash's strength stay the game's. The host hands the throw to each passenger it seats
// (AtvThrow), and the passenger's own machine runs the same `punch` on its own player: the ragdoll it starts ends the seat
// through the game's `unsit`. Game thread only.

#pragma once

#include <cstdint>

namespace coop::net { class Session; struct AtvThrowPayload; }

namespace coop::atv_crash {

// The session the throws go through; registers the two watches once. Called at the session's start.
void Install(coop::net::Session* session);

// HOST: a client's word that the ATV it runs threw its driver or exploded, from sender `slot` (1..kMaxPeers-1). Taken only
// from the ATV's driver or its syncer, the velocity finite and clamped. CLIENT: the host's word (slot 0) that this machine's
// player is thrown off the ATV.
void OnThrow(coop::net::Session& session, const coop::net::AtvThrowPayload& p, uint8_t slot);

}  // namespace coop::atv_crash
