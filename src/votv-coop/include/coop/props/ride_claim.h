// coop/props/ride_claim.h -- the prop a player rides or holds in a physgun's beam is that player's to sync.
//
// A sled's keys, a swivel seat's turn, a swing seat's push and a physgun's pull are forces and places its own player's machine
// puts on its own copy. Nothing carried them, so the host's copy stayed where it was. While it lasts, that player's machine
// claims the prop (coop/props/prop_syncer: the host judges the claim, then every other copy follows that player's).
// A feeder of prop_syncer::Claim, which wants a call a tick and is handed in by the pump, so this file stands under it: the
// claim is a hold, fed like a grab's. A client's lasts while it is fed and ends once nobody feeds it and the copy has come to
// rest; the host's own is a verb's claim, which stands until it is let go, so the pump hands in the let-go beside the claim.
// A tick costs two reads of the local player.
// A physgun reaches far past a hand, so the host judges that claim by the beam's own length. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
enum class PropSyncReason : uint8_t;
}  // namespace coop::net

namespace coop::ride_claim {

// The physgun's own line trace, from its player's camera.
inline constexpr float kBeamUU = 10000.f;

// prop_syncer::Claim's shape.
using ClaimFn = bool (*)(void* actor, coop::net::PropSyncReason reason);

// The prop `hand`'s beam holds; null when `hand` is not the plain physgun or holds no prop. Game thread.
void* BeamHeld(void* hand);

// What the host hands in for its own claims, which stand until they are let go; a client's end by their own rest.
struct HostRow {
    bool (*claimed)(void* actor);   // a verb of the host's holds the prop's row already
    void (*letGo)(void* actor);     // the release of the host's claim (prop_drive_host::Release)
};

// Every machine, ahead of the other feeders: this player's own seat and own hand, claimed through `claim`. A prop claimed
// so at the last call that this player no longer rides or holds is let go through `host`, unless a verb held its row before
// (a walker's and a running cleaner's claim are made once, and must outlive the ride). A client passes null.
void Tick(ClaimFn claim, const HostRow* host);

// Session end: what was claimed is forgotten with the rows.
void OnDisconnect();

// [dev] The calls of Tick that found this machine's player, for a drill that waits for the next one. Game thread.
uint32_t Passes();

// HOST: slot `slot`'s hand has a physgun.
bool HandHasBeam(uint8_t slot);

}  // namespace coop::ride_claim
