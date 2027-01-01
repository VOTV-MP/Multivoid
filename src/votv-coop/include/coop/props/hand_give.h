// coop/props/hand_give.h -- a prop the host made is told to one guest as "for your hand", and the guest's own game
// grips it. The host's side waits for the prop's element id; the guest's side grips when the prop is bound.
// One way: the host does not learn whether the hand took it, where MTA's server gives a pickup itself (CPickup.cpp:379-480),
// because here the hand is the guest's own to know.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::hand_give {

// Where the guest puts a given prop. Grip: the game's grip, as a pickup holds a prop. Hand: gripped, then taken into
// the empty hand by the game's Hold Object, or into the inventory by putObjectInventory2 when the hand is full, each
// asked of the host as the guest's own take is; refused, it stays in the grip.
enum class Into : uint8_t { Grip = 0, Hand = 1 };

// HOST: told just before the give goes, with the prop's element id, or with 0 when no give will go.
using BeforeGive = void (*)(uint8_t slot, uint32_t eid, uint32_t ctx);

// HOST: `actor`, a prop made by a call of this tick, is for `slot`'s hand. Game thread.
void Give(uint8_t slot, void* actor, Into into = Into::Grip, BeforeGive before = nullptr, uint32_t ctx = 0);

// HOST, per frame, right after the spawn watcher's drain: a prop named by then is told to its guest.
void HostTick(coop::net::Session& session);

// CLIENT: the host's HandGive names a prop by its element id.
void OnGive(uint32_t eid, Into into);

// CLIENT, per frame, right before the local streams read the hand: the props given are taken into it. One empty test
// when none waits.
void TakeReady(void* local);

void OnPeerLeft(uint8_t slot);   // HOST: a slot that left is owed nothing
void OnClientWorldReady();       // CLIENT: the gives of the world left behind go
void OnDisconnect();

namespace dev {   // the cover, pile take and module drills use these
// The element id of the last give this guest received; 0 before the first.
uint32_t LastGiveEid();
// HOST: the gives whose prop has no element id yet, so none of them is told.
size_t Waiting();
// The copy as the last take found it, before it was unparked: held by a drive of the host's flight, and its speed. Read
// only while the pile take drill runs; all zero otherwise.
struct Found {
    bool parked = false;
    float speed = 0.f;   // cm/s
};
Found LastFound();
// [dev] The module drill: a prop given for the hand is left in the grip, as a refused hold leaves it. Off at the session's end.
void KeepInGrip(bool on);
}  // namespace dev

}  // namespace coop::hand_give
