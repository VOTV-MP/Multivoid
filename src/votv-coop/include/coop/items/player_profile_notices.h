// coop/items/player_profile_notices.h -- what is said about a player's profile. A client is told of its own: the bags the
// host's conversion left empty, a bag the join could not fill, and that what it carries is not being saved. Each is a
// notice kept in the chat history, said once the world has settled. The host is told of a guest's that did not read, of a
// set of stored inventories taken from another save, and of a save that could not store them.
// coop/items/player_inventory_sync drives it, coop/player/profile_world_saves the last two. Game thread.

#pragma once

#include <string>

namespace coop::player_profile_notices {

// The host's push: `n` bags came back empty (0 owes nothing).
void OweBagsEmptied(unsigned n);

// The join's apply left a container's contents out of this world, so this session's profile is not sent.
void OweBagUnfilled();

// The profile was refused as it stands: owed once until a send is taken.
void OweSaveStopped();

// A send was taken: the next refusal says its line again.
void SaveTaken();

// The host's line for a guest whose stored profile did not read: `told` is what player_profile_store::Quarantine returned.
void SayUnread(int slot, const char* told);

// The host's line when the loaded save had no stored inventories of its own and took those of the save `from`.
void SayAdopted(const std::wstring& from);

// The host's lines when what the guests carry did not go with a save and is tried again, and when it is stored after that.
void SayNotStored();
void SayStored();

// Says what is owed, once the world is settled.
void Tick();

// The session is over, or the last client left: nothing is owed.
void Reset();

}  // namespace coop::player_profile_notices
