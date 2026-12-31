// coop/props/bucket_own_water.h -- water a client's own copy of a bucket has, up or down, that the host does not know of yet.
//
// The copy's own tick changes its `height` where this player carries it: it fills in standing water and it cuts the water to
// what the tipped rim holds. The host's row, written into the copy at its next tick (coop/props/bucket_pin), took the change
// back. So the change is asked of the host (BucketLevelAsk), one ask open per bucket, and the copy keeps its own water until
// the answer, the host's row with kBucketAnswer. The host side's one fact kept here too is the balance of pour blobs per sender,
// which coop/props/bucket_level_judge adds to and coop/props/bucket_pour takes from. This file includes nothing from coop/props.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bucket_own_water {

// Cache the session. Idempotent.
void Install(coop::net::Session* session);

// CLIENT: the copy of element `eid` holds `ownLevel` while the host's last row says `hostLevel`. `mine` says this player
// moves the copy and its own tick has just run; without it only a rise is taken as the copy's own water. Sends the ask when
// one is due. True while the host's row must not be written over the copy's water.
bool Note(uint32_t eid, float ownLevel, float hostLevel, bool mine);

// CLIENT: whether the copy of `eid` holds water the host has not answered for, so a row not flagged as the answer is not
// written.
bool Holds(uint32_t eid);

// CLIENT: the host's answer to the ask of `eid`, at `level`. True when the row is written into the copy: the host's level
// stands (granted, or refused), and not when the copy has moved on since the ask, which goes again.
bool Answered(uint32_t eid, float level);

// Element `eid` ended, or the level changed: what was asked and owed goes.
void Ended(uint32_t eid);
void Forget();

// CLIENT: when the copy of `eid` last lost water on its own (GetTickCount64), 0 for never.
uint64_t FellAt(uint32_t eid);

// HOST: a fall of bucket `eid` granted to slot `slot` owes it `blobs` pour blobs. They pay off first what was taken ahead of
// it; what is left over lapses 2 s after the last fall.
void AddBlobCredit(int slot, uint32_t eid, int blobs);
// HOST: one blob of slot `slot` from that bucket: taken from what its falls owe it, or ahead of them while fewer than `mayOwe`
// are. A blob taken ahead stays owed until a fall pays it, or the element, the slot's stay or the session ends.
bool SpendBlobCredit(int slot, uint32_t eid, int mayOwe);
// HOST: a slot left: its balances go, so the next to take the slot neither owes nor is owed.
void OnSlotLeft(int slot);

// CLIENT: `blobs` pour blobs of the copy of `eid` went to the host.
void NoteBlobsSent(uint32_t eid, int blobs);

// The drill's readings: asks sent, answers that closed one, whether nothing is open or waiting for `eid`, and the blobs the
// host took ahead of any credit.
uint64_t Asks();
uint64_t Answers();
bool Settled(uint32_t eid);
uint64_t Ahead();

namespace dev {
// CLIENT: the drill's slow link. An ask for a fall of `eid` waits until `blobs` pour blobs have gone since the last answer,
// then goes as it would have. Cleared with the rest (Forget).
void HoldFallAsks(uint32_t eid, int blobs);
}  // namespace dev

// Session end: the counts are said and everything dropped.
void OnDisconnect();

}  // namespace coop::bucket_own_water
