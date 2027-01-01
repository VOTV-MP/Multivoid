// coop/creatures/furfur_haunt.h -- each Furfur haunts one player, and stands on every screen.
//
// The Furfur (wendussy_C) runs on the host; its graph reads "the player" through player 0's camera (where it may stand,
// where its cover line ends, where its totem goes). The HOST haunts a chosen player with each one, met at its first
// `move`, `appear` or `disappear`, and its camera reads answer that player's body (coop/creatures/served_player). A
// wend skull's ten haunt its burner: the client whose light the host ran on it, the player whose press started the
// microwave it burned in, the player holding or dragging it, or the client whose release last put it down; the nearest
// living player when none is known. The natural one haunts a random living player who is awake, chosen again each time
// it hides, and at a `move` when its player sleeps. A guest's toilet bears its own with the sitter haunted
// (coop/creatures/furfur_toilet); the nightmare after a guest's is coop/creatures/furfur_dream's.
//
// A showing that haunts a guest is ended by that guest's sight alone (coop/creatures/furfur_gaze). The host sends every
// world-ready client each showing and vanishing (FurfurState), and a joiner the ones that show; each copy is shown or
// faded there (coop/creatures/furfur_copy). A showing keeps its player until its `disappear`, and one whose player has
// left, died or has no body here ends by the graph itself. A host with no guest haunts itself: nothing is served or
// sent, and the Furfur is the single-player one. A CLIENT runs no copy's own `move` or `appear`. Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::furfur_haunt {

void Install(coop::net::Session* session);

// HOST, per frame: a burning skull's place, and each showing that cannot go on is sent to its end.
void Tick();

// HOST: a Furfur a toilet bears for guest `slot` (coop/creatures/furfur_toilet), not yet finished spawning: it haunts
// that guest from its birth, its camera reads already answering the guest's body.
void HauntToilet(void* furfur, uint8_t slot);

// HOST: a joiner's world is ready: each Furfur that shows is told to it.
void QueueConnectBroadcastForSlot(int slot);

// HOST: a peer left: each Furfur that haunted it chooses again at its next `move`.
void OnPeerLeft(uint8_t slot);

// SessionEnd drops everything; on LastPeerLeft the Furfurs' records stay and a showing ends as any other.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// For the drill (coop/dev/furfur_drill), HOST. `furfur` haunts `slot` from here, no longer chosen anew until its player
// is gone.
void DevHaunt(void* furfur, uint8_t slot);

struct DevView {
    uint8_t slot = 0;
    bool shown = false;
    uint32_t appears = 0;   // its `appear` calls
    uint32_t vanishes = 0;  // its `disappear` calls
    bool lastSeen = false;  // what the last vanishing's state said
};
bool DevRead(void* furfur, DevView& out);

// For the drill: the wend skulls' Furfurs met and alive, and those of them that haunt `slot`.
void DevSkulls(uint8_t slot, int& met, int& onSlot);

}  // namespace coop::furfur_haunt
