// coop/world/light_string_sync.h -- a hung string of lights is the host's, and every player has it.
//
// A string follows the player who hangs it, on that machine alone, until it is finished; from then on it never changes
// (ue_wrap/actors/light_string). So the lane carries finished strings: a key, the points and whether it has no light. The
// host tells every string that its own player finishes, that a guest's becomes, and that ends, however it ends. A guest
// asks: to hang one it finished, by the key its copy has, and to take one down. The host judges the ask and makes or ends
// its own. A guest's item moves only against its own ask the host has not answered: a granted take gives one lit string, a
// refused hanging gives back the class it was hung from. The save holds the host's strings; a joiner is sent the whole set
// at its ready edge, builds what it lacks and drops what the set does not name. With no guest the strings are the game's
// own. Parts: light_string_{sync,state,wire,judge,host,client}.cpp. Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"
#include "coop/world/light_string_rules.h"  // Counters, Refusal, the red arms

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {
class Session;
struct BlobChunkPayload;
}  // namespace coop::net

namespace coop::light_string_sync {

Counters ReadCounters();

void Install(coop::net::Session* session);
void Tick();
void OnStateChunk(const coop::net::BlobChunkPayload& p, int senderSlot);   // LightString, host to guests
void OnAskChunk(const coop::net::BlobChunkPayload& p, int senderSlot);     // LightStringAsk, guest to host
void QueueConnectBroadcastForSlot(int slot);
void OnPeerLeftSlot(int slot);
// LastPeerLeft keeps which player hung each standing string; SessionEnd drops everything.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// [dev] What coop/dev/light_string_drill reaches into the lane. Game thread.
namespace dev {

bool Drained();                               // nothing of this peer's waits to be sent or applied
void ResetBudgets(int slot);                  // HOST: that slot's budgets full again
void PresetShare(int slot, size_t strings);   // HOST: strings counted to that slot's player beyond those it hung
size_t ShareOf(int slot);                     // HOST: the standing strings counted to that slot's player
void SetWireBound(size_t points);             // HOST: a lower bound on the points of a string it reads, 0 for the wire's
void SayGrantTwice(bool on);                  // HOST: a granted take's gone is said twice
void HoldWords(bool on);                      // GUEST: the host's words wait unapplied
void HoldAsks(bool on);                       // GUEST: its asks wait unsent, then leave in one tick
size_t AsksWaiting();                         // GUEST: its asks not yet sent
bool SendLay(const std::wstring& key, bool noLight, const std::vector<ue_wrap::FVector>& points);   // GUEST
bool SendTake(const std::wstring& key);                                                             // GUEST

}  // namespace dev

}  // namespace coop::light_string_sync
