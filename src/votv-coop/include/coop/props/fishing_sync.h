// coop/props/fishing_sync.h -- a fishing rod's line, length, bait and catch are seen by every player. A rod (prop_fishingRod_C) in a hand casts a line on its left use (a fishingRodString_C actor flung from its tip, its
// float and hook on a cable), takes its length from the scroll wheel, reels it in on its right use, and on that use
// with no line out loads the bait it is aimed at, or gives the loaded bait back as props. The line's tick, while its
// float and hook are under water, rolls for a catch (a prop born on the hook, kept once the line is reeled in) and for
// the bait being eaten. All of it ran on the holder's machine: no other player saw a line, and a client's catch and
// given-back bait stood on that client alone. Now:
//   HOLDER -- its own cast, length and reel-in run here as the game made them and are told on (FishAsk from a client).
//   HOST   -- does a client's cast, length and reel-in on its mirror of that hand and tells the others; loads or gives
//             back a client's bait on that mirror (the bait prop taken or born here); rolls every line's catches and
//             eaten bait, on its own line and on its mirrors' (FishState, to every player).
//   CLIENT -- every line's tick is refused (no roll here); its right-use load and give-back are asked of the host; it
//             shows each player's line on its mirror of that hand, the bait the host names and the catch on the line.
// A hand item is player state, not a world prop (coop/player/hand_item): a rod is named by its holder's slot. Game thread.

#pragma once

namespace coop::net {
class Session;
struct FishPayload;
}  // namespace coop::net

namespace coop::fishing_sync {

// Keep the session and register the watches on the rod's right use and the line's tick. Idempotent.
void Install(coop::net::Session* session);

// The holder's own rod read and told on; HOST: the mirrors' catches and bait; BOTH: the states that wait for a mirror.
// Per frame.
void Tick();

// The message's fields, checked before the lane sees them (`ask`: a FishAsk, else a FishState).
bool WellFormed(bool ask, const coop::net::FishPayload& p);

// HOST: a client's ask about the rod in its hand.
void OnAsk(int senderSlot, const coop::net::FishPayload& p);

// CLIENT: the host's word about a player's rod.
void OnState(const coop::net::FishPayload& p);

// HOST, at a joiner's world-ready edge: every rod's bait, every line out and every catch on one.
void SendJoinSnapshotForSlot(int slot);

void OnDisconnect();

}  // namespace coop::fishing_sync
