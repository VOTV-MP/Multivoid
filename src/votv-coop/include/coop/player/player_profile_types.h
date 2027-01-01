// coop/player/player_profile_types.h -- the answers of the profile store (coop/player/player_profile_store.h) that its
// parts give too: the sets, what a save still owes and the store's world. Beside the store and not in its header, so that a
// part does not include the store that is built on it. Types, and the one id that is no player's.

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::player_profile_store {

// What asking for a stored profile came to. A file that does not read is NOT the same answer as no file: Absent is the
// first-join test, Unreadable is a returning player whose profile is still on disk. Busy: the set of the loaded save is not
// reachable yet, or this player's file is there and cannot be opened: ask again. HeldBack: this player was held back in this
// world (HoldBack, or a file that did not read and could not be moved aside); nothing of theirs is held or written.
enum class Found { Yes, Absent, Unreadable, Busy, HeldBack };

// Why nothing of a player's is held or written for the rest of this hosted world.
enum class Why : uint8_t { NotSetAside, CannotOpen, Newer, NotKept };

// What the host has to be told of storing: what the guests carry did not go with a save and is tried again, or is stored
// now after that. Quiet: nothing to say.
enum class Storage : uint8_t { Quiet, NotStored, Stored };

// The id a record of the save itself is kept under, beside its players' profiles: 32 zeros, while the host computes a
// player's id from their key (peer_identity::GuidForPublicKey). Put, Get and the cut treat its bytes as a profile's, so it
// keeps step with the world as they do. It is no player's: never amended, no set and no adoption source by itself, left
// behind by an adoption, and nothing is told for it.
inline constexpr const char* kPaidAwardsId = "00000000000000000000000000000000";

// The files of one save's stored inventories that a backup takes: its profile files and its record.
struct SetFiles {
    std::wstring slot;
    std::vector<std::filesystem::path> files;
};

}  // namespace coop::player_profile_store
