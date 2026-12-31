// coop/voice/walkie.h -- what the radio needs in the world while the server rule voice.radio_walkie is on: a walkie-talkie
// switched on, in the hand or the inventory, with a charge in its battery (coop/items/walkie_item), and a radio tower that stands and is not broken. With both,
// this player is on the air: all the microphone sends goes over the radio until the walkie-talkie is switched off. The talk mode
// (voice.mode) opens the microphone as ever: a held key in push-to-talk, the level in activation.
// Without either, the radio key carries as a normal voice, and another's radio is heard only as the voice it also is, near by.
// Each player's own game judges its own walkie-talkie; the tower is the host's, whose relay takes the mark off every frame while
// it is down (coop/net/radio_relay), and every peer's copy of it (coop/world/fuse_tower_ops) keeps its own radio quiet the
// same way. The further a player is from the tower, the more static and the less voice, down to none at the map's fence
// (Field; coop/voice/radio_signal), at either end: the listener's game works it out from the places of both. A world with no tower in it is no broken one. Read four times a second. Game thread.

#pragma once

#include "coop/voice/radio_signal.h"

namespace coop::voice::walkie {

// The rule as the row says it (voice_chat's subscriber).
void SetRule(bool needed);

// Every pump tick of a session: reads the inventory and the tower, tells the player what changed for them, and says why the
// radio key does nothing when it is pressed. `speaking`: this player's microphone sends now, which on the air costs the battery
// more. True when Works or TowerWorks answers anew.
bool Tick(bool speaking);

// The tower lets a radio through: it works, or the rule is off.
bool TowerWorks();
// This player's radio works, both ways: TowerWorks, and a walkie-talkie switched on.
bool Works();
// The rule is on and this player's radio works: its walkie-talkie is on the air.
bool OnAir();
// This player has a walkie-talkie that is switched on and charged, whatever the rule and the tower say.
bool SwitchedOn();
// The rule is on and can be met.
bool Needed();
// The tower, the fence and the working signal modules (coop/items/signal_module) as this world has them, while the rule is on; not
// known without the tower or the fence. [dev] `walkie_pair_drill=red_range`
// never knows it.
RadioField Field();

// A session ended: the next one starts from its first read.
void OnDisconnect();

}  // namespace coop::voice::walkie
