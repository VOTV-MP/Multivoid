// coop/building/building_snapshot.h -- the host's building pieces, told to a joiner (ReliableKind::BuildingSnapshot).
//
// A joiner's world is a capture of the host's cut at the join, so it holds its own copy of each piece the host
// had then. The host names every piece it holds now (op piece: the element id, the key the piece carries, the key
// it was found with, its class, where it stands) so the joiner can bind its copy to that id, names a piece the joiner's
// capture held that the host has lost since (op gone: the key and where that copy stood), and closes the replay with op
// end. A key is not an identity (two copies can share a baked key), so a location says which copy is meant. The ops of
// one replay reach the joiner in order: the gones ahead of the prop snapshot, the pieces and the end behind it, before
// SnapshotComplete.
// MTA sends a joiner every element in one add packet (reference/mtasa-blue/Server/mods/deathmatch/logic/CMapManager.cpp:195-301);
// here the joiner's world is a save, so the replay names what it holds and says where it ends. Game thread.

#pragma once

#include "ue_wrap/core/types.h"  // FVector

#include <string>

namespace coop::net { struct BuildingSnapshotPayload; }

namespace coop::building_snapshot {

// HOST, the connect replay: every piece with a live row, one `piece` op each (and for a wall, poster, rug or nail its BuildingState
// `state` right behind it), then `end`, to `slot` alone. Sent outside the snapshot scope, so the slot's join gate holds
// them behind the prop snapshot's spawns.
void SendPiecesToSlot(int slot);

// HOST, the connect replay's deletes (inside the snapshot scope): the joiner's copy of the piece named `key` that stood
// at `at` goes. False when the send did not go.
bool SendGone(int slot, const std::wstring& key, const ue_wrap::FVector& at);

// CLIENT: a BuildingSnapshot arrived from the host. The dispatcher has checked its length and op; the sender, the
// ranges and the class are checked here.
void OnMsg(const coop::net::BuildingSnapshotPayload& p, int senderPeerSlot);

}  // namespace coop::building_snapshot
