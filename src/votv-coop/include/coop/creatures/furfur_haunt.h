// coop/creatures/furfur_haunt.h -- each Furfur haunts one player, and only that player sees it.
//
// The Furfur (wendussy_C) runs on the host; its graph reads "the player" through player 0's camera (where it may
// stand, whether it is seen, where its totem goes). HOST: each one haunts a chosen player, met at its first `move` or
// `appear`, and its camera reads answer that player's body (coop/creatures/served_player). A wend skull's ten haunt its
// burner: the client whose light the host ran on it, the player whose press started the microwave it burned in, the
// player holding or dragging it, or the client whose release last put it down; the nearest player when none is known.
// The natural one haunts a random player, chosen again each time it hides; the one a toilet bears (03:33) is its own player's. A Furfur haunting a client is hidden on the
// host's screen (its mesh, audio and radar point); its showing and vanishing go to that client alone (FurfurState),
// whose copy shows and fades. CLIENT: no copy's own `move` or `appear` runs, so a joiner's copies stay hidden until
// the host shows one that haunts it. What it leaves (bones, totems) is the host's and crosses to all. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct FurfurStatePayload;
}  // namespace coop::net

namespace coop::furfur_haunt {

void Install(coop::net::Session* session);

// Per frame. HOST: a burning skull's place. CLIENT: a held FurfurState whose copy has now resolved.
void Tick();

// HOST: `furfur` runs its `disappear` (coop/creatures/furfur_sight's watch): the player it haunts is told.
void OnHostDisappear(void* furfur);

// HOST: the host's state of `furfur` to `slot` alone: shown where it stands when it haunts that slot and shows, else
// hidden. The answer to a refused sighting.
void TellState(void* furfur, uint8_t slot);

// CLIENT: whether the host decides `furfur`: its copy, or the one the map places in every game. Only a toilet's is this
// player's own.
bool IsCopy(void* furfur);

// CLIENT: the host's word on a Furfur that haunts this player (the dispatch checked the size and the sender).
void OnState(const coop::net::FurfurStatePayload& p);

// CLIENT: this player's own sighting faded `copy`; the host's word of its vanishing fades it no more.
void NoteFaded(void* copy);

// HOST: the slot `furfur` haunts (0 the host, also for none).
uint8_t HauntedSlot(void* furfur);

// HOST: a peer left: each Furfur that haunted it chooses again.
void OnPeerLeft(uint8_t slot);

// [dev] HOST: `furfur` haunts `slot` from now on, as a skull's would.
void DevHaunt(void* furfur, uint8_t slot);

// [dev] the drill's read. HOST: showings and vanishings sent, skull-born Furfurs met and how many haunt slot 1.
// CLIENT: showings run, fades run, a mirror's own move or appear refused or run.
struct DevCounts {
    uint32_t showsSent = 0;
    uint32_t hidesSent = 0;
    uint32_t skullMet = 0;
    uint32_t skullOnSlot1 = 0;
    uint32_t shown = 0;
    uint32_t faded = 0;
    uint32_t copyOwnRefused = 0;
    uint32_t copyOwnRan = 0;
    uint32_t placedRefused = 0;  // the same of the map's own Furfur
    uint32_t placedRan = 0;
};
const DevCounts& DevRead();

void OnDisconnect();

}  // namespace coop::furfur_haunt
