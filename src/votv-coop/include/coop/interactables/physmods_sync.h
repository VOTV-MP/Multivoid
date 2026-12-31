// coop/interactables/physmods_sync.h -- the PHYSICAL MODULES of the desk and of its radar panel (PhysModsState): the
// host takes the module that is used.
//
// The slots' arrays are the host's. A client's game writes nothing: at the script gate its own plug call and E
// press are cancelled and asked of the host, naming the module's prop for a plug and the slot with its type for an
// unplug. The host checks the ask, fills the slot and ends that very prop in one step, or empties the slot, makes
// the module once and gives it to that hand. The host's own edits run in the game, and at their verbs' exit the
// canonical array goes to every client, which adopts it, re-runs the panels' consumers and plays the slot's sound. The
// wire numbers the desk's twelve slots and then the radar's four (physmods_shared.h).
// The save load's setData is not an edit. A joiner gets the canonical array in the connect replay; a module not
// plugged is a prop like any other. The client's half is physmods_ask.cpp, the host's judge physmods_judge.cpp.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::physmods_sync {

void Install(coop::net::Session* session);

// Per net pump: the host's queued asks, a client's just-emptied slots, and a canonical that arrived before the
// desk resolved.
void Tick();

// PhysModsState from the wire (router: event_dispatch_signal.cpp).
void OnPhysMods(const coop::net::PhysModsStatePayload& p, uint8_t senderSlot);

// HOST: ship the canonical array to a joiner (connect replay).
void QueueConnectBroadcastForSlot(int slot);

// Is `cls` a module class that no panel's slots take? Such a module is still born in a client's hand by its own
// game, so the drop lane's birth row keeps it. Game thread.
bool IsUnpanelledModuleClass(void* cls);

namespace dev {   // the module drill reads these; counted always
// The canonical arrays written into this peer's desk.
uint64_t CanonicalsAdopted();
// The slot sounds this peer was told to play.
uint64_t SoundsAsked();
// HOST: the calls of a panel's plug function that ran here on wire slot `slot`.
uint32_t PlugCalls(int slot);
}  // namespace dev

// CLIENT: the asks and held slots of the world left behind go.
void OnClientWorldReady();

// Full state reset. Wired into the subsystems teardown fanout.
void OnDisconnect();

}  // namespace coop::physmods_sync
