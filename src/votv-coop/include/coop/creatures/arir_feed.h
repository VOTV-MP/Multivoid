// coop/creatures/arir_feed.h -- the hunting Ariral's grab at a client's hand is the host's.
//
// npc_arirFollower_C (the arirFollower event's, and the lantern prank's arirSlapper_C) mugs the first mainPlayer_C within
// 1 m of it every half second: a held item is forceDrop'd out of that hand into its `pickup` (a food), and an empty hand is
// punched, which sets its `slapped` and runs it off to a far point where it ends itself. On the host a client's puppet holds
// nothing (its hand is a display mirror, coop/player/hand_item), so the follower punched a client holding food.
// HOST: at the follower's mug (the resume of its graph's half-second Delay, watched), a puppet whose owner holds a food,
// within 2 m of it, holds that mirror in its holding_actor for the call, so the follower
// takes its take branch as in single player: its forceDrop of the puppet spends the owner's food (coop/player/hand_spend)
// into the puppet's droppedItem, which its pickup eats, and the owner is told to empty its hand (EventCue kCueArirAte).
// Should it punch such a puppet anyway, the punch is the feed instead (HostFeed); any other punch reaches its owner
// (coop/creatures/creature_hit). CLIENT: a follower copy's pickup, forceDrop and punch on this machine's player are
// refused (the last in coop/player/player_damage). A puppet's own forceDrop is refused on every machine: its body is the
// machine's own save slot's hand. Late join: nothing to send; the follower's copy comes with the npc lane.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::arir_feed {

// HOST to the fed client: the follower ate the food this player held, at x, y, z. Empty the hand.
inline constexpr uint32_t kCueArirAte = 143;

void Install(coop::net::Session* session);
// Registers the three watches, retried each tick until each latches. Game thread.
void Tick();
// Puts back a hand still lent. The watches stay latched.
void OnDisconnect();

// Whether `actor` is an npc_arirFollower_C or a class under it. Game thread.
bool IsFollower(void* actor);

// HOST: `follower` punched slot `slot`'s puppet (its empty-hand branch). True when that client's hand held a food: the
// food went to the follower's own pickup here and the client was told to empty its hand, so the punch is not
// delivered. Game thread (a script-gate watch).
bool HostFeed(void* follower, uint8_t slot);

// CLIENT: a follower copy's hit on this machine's player, which the host's follower makes instead. True when refused.
bool RefuseCopyHit(void* caller, void* victim);

// CLIENT: an EventCue; true when it was this lane's. Game thread.
bool OnCue(const coop::net::EventCuePayload& p);

// DEV-DRILL ONLY: what the lane has done in this process, read by coop/dev/arir_drill. Game thread.
struct Counters {
    uint32_t takes = 0;         // HOST: a follower's forceDrop of a lent puppet spent its owner's food (the take branch)
    uint32_t punchFeeds = 0;    // HOST: a follower's punch on a puppet holding food became the feed
    uint32_t copyDropsRun = 0;  // CLIENT: a follower copy's forceDrop of this player ran (the copy red alone)
    uint32_t copyHitsRun = 0;   // CLIENT: a follower copy's hit on this player ran (the copy red alone)
    uint32_t copyRefused = 0;   // CLIENT: a follower copy's pickup, forceDrop or hit on this player refused
    uint32_t ate = 0;           // CLIENT: the host's word that its follower ate this player's food, applied
};
const Counters& GetCounters();

}  // namespace coop::arir_feed
