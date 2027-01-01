// coop/items/walkie_behind.h -- a walkie-talkie does not follow its player into a nightmare. The game puts down what the hand
// holds as a dream begins and leaves the inventory alone; this takes the walkie-talkies out of the inventory for the length of the
// dream and puts each back in its place, whole, with the charge and the switch it had. Nothing else a player carries is touched:
// what else may be in a dream is the game's to say.
//
// Meanwhile they are in memory only, and no save is written without them: the game saves nothing in a dream, and a client's
// profile, which its host keeps, counts them in (AddTo). So whoever leaves in the middle of a dream finds them the next time.
// Game thread.

#pragma once

namespace ue_wrap::inventory { struct PlayerInventory; }

namespace coop::walkie_behind {

// The walkie-talkie's poll (coop/items/walkie_item): in a dream it takes out what is there, after one it gives back.
void Tick(bool dreaming);

// What the player owns, with the walkie-talkies left behind in their places.
void AddTo(ue_wrap::inventory::PlayerInventory& inv);

// The session ended: they are given back at once, dream or not.
void OnDisconnect();

}  // namespace coop::walkie_behind
