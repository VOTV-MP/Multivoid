// coop/world/light_string_sync.h -- a hung string of lights is the host's, and every player has it.
//
// A string follows the player who hangs it, on that machine alone, until it is finished; from then on it never changes
// (ue_wrap/actors/light_string). So the lane carries finished strings: a key, the points and whether it has no light.
// The host tells every string that its own player finishes, that a guest's becomes, and that ends, however it ends. A
// guest that finishes one asks the host for it by the key its copy has, and the host makes its own of that key; a guest
// that takes one down asks first, and its copy gives the item only when the host has taken its own away, so two players
// make one item. A string the host does not take is given back to its player the same way. The save holds the host's
// strings; a joiner is sent the whole set at its ready edge, builds what it lacks and drops what the set does not name,
// so a string hung or taken since its save was cut is right there too. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
struct BlobChunkPayload;
}  // namespace coop::net

namespace coop::light_string_sync {

// The most points the host takes in a guest's string, and the most strings standing for it to take another. The game bounds
// neither (it warns at the tenth point); its own strings are held to the wire's bound alone.
inline constexpr size_t kMaxGuestPoints = 128;
inline constexpr size_t kMaxStrings = 256;

void Install(coop::net::Session* session);
void Tick();
void OnStateChunk(const coop::net::BlobChunkPayload& p, int senderSlot);   // LightString, host to guests
void OnAskChunk(const coop::net::BlobChunkPayload& p, int senderSlot);     // LightStringAsk, guest to host
void QueueConnectBroadcastForSlot(int slot);
void OnPeerLeftSlot(int slot);
void OnDisconnect();

}  // namespace coop::light_string_sync
