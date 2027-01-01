// coop/world/locker_contents_sync.h -- what hides in the base's lockers is the host's, the same for every player.
//
// Once an hour of play the gamemode's ticker_lockerhead throws two dice: 8% puts a head in a random locker (its `head`, which
// the locker's next opening spends on a scare), 1% leaves a corpse in one (lockerCorpse_C). Every peer threw its own, so the
// one who opened saw what the other did not, though the locker's door is shared. HOST: its dice stand; what they left is sent
// by the locker's place (EventCue 193 to 197), and to a joiner. CLIENT: its own dice are refused (coop/world/spawn_authority)
// and it takes the host's: the head into the same locker, whose shared door then scares each player there as the game does,
// and the corpse as its own copy. The corpse's loose remains and its stain are the host's and cross on the prop and spill
// lanes, so a copy bears none (coop/world/shared_births). The words are told as the host's own calls run (the dice, a
// locker's opening, a corpse's birth), and a joiner's list is read from the world, with the corpses whose births the host
// saw: one born at the join's edge is not yet in the world's index. Known limit: a guest who opened and closed a locker
// before its head's word arrived keeps the head until it opens it again. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::locker_contents_sync {

// The EventCue ids; the cue registry's ids are append-only. x, y, z: the locker's place.
inline constexpr uint32_t kCueHead = 193;          // a head waits in it
inline constexpr uint32_t kCueHeadGone = 194;      // its head was spent
inline constexpr uint32_t kCueCorpse = 195;        // a corpse was left in it now
inline constexpr uint32_t kCueCorpseStands = 196;  // one lies in it already: a joiner's, which plays no sound of its fall
inline constexpr uint32_t kCueList = 197;          // a joiner's list starts here: all of it follows, so what came before is in it

void Install(coop::net::Session* session);

// HOST: every head and corpse to a joiner at its ready edge.
void SendJoin(int slot);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// CLIENT, at the announce of its world: words are dropped until the new world's list starts (SendJoin).
void OnClientWorldReady();

void OnDisconnect();

// Every locker of the world, its subclasses' too; `fn` must not create or destroy objects. And its `head`. Read by the lane
// and its drill.
void ForEachLocker(void (*fn)(void* ctx, void* locker), void* ctx);
bool HasHead(void* locker);

}  // namespace coop::locker_contents_sync
