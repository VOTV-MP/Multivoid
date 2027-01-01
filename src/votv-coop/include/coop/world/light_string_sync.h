// coop/world/light_string_sync.h -- a hung string of lights is the host's, and every player has it.
//
// A string follows the player who hangs it, on that machine alone, until it is finished; from then on it never changes
// (ue_wrap/actors/light_string). So the lane carries finished strings: a key, the points and whether it has no light. The
// host tells every string that its own player finishes, that a guest's becomes, and that ends, however it ends. A guest
// asks: to hang one it finished, by the key its copy has, and to take one down. The host judges the ask and makes or ends
// its own. A guest's item moves only against its own ask the host has not answered: a granted take gives one lit string, a
// refused hanging gives back the class it was hung from. The save holds the host's strings; a joiner is sent the whole set
// at its ready edge, builds what it lacks and drops what the set does not name. With no guest the strings are the game's
// own. Parts: light_string_{sync,wire,judge,host,client}.cpp. Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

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

// The most points the host takes in a guest's string. A guest's lay is taken while its player has fewer than kMaxShare
// strings standing and fewer than kMaxStrings stand in all. The game bounds none of these (it warns at the tenth point);
// the host's own strings are held to the wire's bound alone.
inline constexpr size_t kMaxGuestPoints = 128;
inline constexpr size_t kMaxShare = 32;
inline constexpr size_t kMaxStrings = 256;

// Why the host did not take a guest's ask.
enum class Refusal : uint8_t {
    Budget, TooMany, Step, NotHeld, Reach, NoIdentity, Share, Full, KeyTaken, KeyUnread, NotMade, NotEnded, Malformed, kCount
};
const char* RefusalName(Refusal why);

// This session's counts: the host's of the asks and of its answers, and `given`, the items this guest got back.
struct Counters {
    uint32_t laid = 0;             // guests' strings the host made
    uint32_t taken = 0;            // strings the host took down for a guest
    uint32_t given = 0;            // items this guest got from the host's word
    uint32_t kept = 0;             // strings a joiner was told to keep its save's copy of
    uint32_t ended = 0;            // strings whose end the host heard
    uint32_t answersSent = 0;
    uint32_t answersDropped = 0;   // past a slot's outbox
    uint32_t owed = 0;             // answers waiting to be sent
    uint32_t refused[static_cast<size_t>(Refusal::kCount)] = {};
};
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

// The row light_string_red's arms: each takes one rule of the lane away so that the drill can be seen to fail.
enum class Red : uint8_t { Off, Silent, Held, Reach, Step, Share, Key, Pending, Budget, Keep, Drain };
bool RedIs(Red red);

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
