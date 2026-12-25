// coop/props/hand_give.h -- a prop the host made is told to one guest as "for your hand", and the guest's own game
// grips it. The host's side waits for the prop's element id; the guest's side grips when the prop is bound.
// One way: the host does not learn whether the hand took it, where MTA's server gives a pickup itself (CPickup.cpp:379-480),
// because here the hand is the guest's own to know.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::hand_give {

// HOST: `actor`, a prop made by a call of this tick, is for `slot`'s hand. Game thread.
void Give(uint8_t slot, void* actor);

// HOST, per frame, right after the spawn watcher's drain: a prop named by then is told to its guest.
void HostTick(coop::net::Session& session);

// CLIENT: the host's HandGive names a prop by its element id.
void OnGive(uint32_t eid);

// CLIENT, per frame, right before the local streams read the hand: the props given are taken into it. One empty test
// when none waits.
void TakeReady(void* local);

void OnPeerLeft(uint8_t slot);   // HOST: a slot that left is owed nothing
void OnClientWorldReady();       // CLIENT: the gives of the world left behind go
void OnDisconnect();

namespace dev {   // the cover and pile take drills read these
// The element id of the last give this guest received; 0 before the first.
uint32_t LastGiveEid();
// The copy as the last take found it, before it was unparked: held by a drive of the host's flight, and its speed. Read
// only while the pile take drill runs; all zero otherwise.
struct Found {
    bool parked = false;
    float speed = 0.f;   // cm/s
};
Found LastFound();
}  // namespace dev

}  // namespace coop::hand_give
