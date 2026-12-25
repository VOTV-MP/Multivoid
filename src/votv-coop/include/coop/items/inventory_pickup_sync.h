// coop/items/inventory_pickup_sync.h -- broadcast the inventory-collect blip so other peers hear a
// remote player pick an item up.
//
// The native cue is collector-only. On a successful collect the game plays inventory_Cue through
// PlaySound2D, which is 2D and reaches only the collecting client, and destroys the prop on the
// next statement; on the wire that collect is a bare PropDestroy, which carries no sound, so
// without this the pickup is silent for everyone else.
//
// Peer-symmetric and host-relayed: every peer reads GameplayStatics::PlaySound2D with a native pre hook
// (the game's play is a Blueprint graph's native call), keeps the collect cue at the collect pitch from
// the local player (the .cpp's predicate), and broadcasts its own position as InventoryPickup, wire 47.
// Receivers play the same cue spatialized there; no peer receives its own send.
//
// Game thread only.

#pragma once

namespace coop::net { class Session; struct InventoryPickupPayload; }

namespace coop::inventory_pickup_sync {

// Idempotent; call from NetPumpTick. Resolves GameplayStatics::PlaySound2D, its
// param offsets and the inventory cue's name and installs the pre hook once, armed
// while the session is connected; a failure no retry mends disables the lane with one line.
void Install(coop::net::Session* session);

// A peer collected an item -- play the blip at their broadcast position.
void OnReliable(const coop::net::InventoryPickupPayload& payload);

// Clear the session pointer and disarm the hook.
void OnDisconnect();

}  // namespace coop::inventory_pickup_sync
