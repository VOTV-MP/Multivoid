// coop/player/chair_seat.h -- a player sitting on a chair, a sofa or any prop with a sit box, shown to every other player.
//
// The game's sit is the player's own: the other machines were never told, and drew that body standing in the seat. Here a
// player's own sit and stand are read as they run (mainPlayer_C::sit and unsit). The host files who sits where: a seat is a
// prop's element id and one of its boxes, so a sofa seats one player per cushion. A client asks, and the host judges the seat
// free, the prop in nobody's hand and the player near it; a refused player is stood up and told why. A press on a seat known to
// be another's is refused before the sit. Each other peer hangs the sitter's body on its own copy of the prop
// (coop/player/puppet_seat), at once or when that copy is bound.
//
// The host stands a sitter up when another player takes the prop in hand. A host with nobody connected has its seat filed, not
// judged, and keeps it when its last guest leaves. An ATV's seats are coop/interactables/atv_passenger's. Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net {
class Session;
struct ChairSeatPayload;
}  // namespace coop::net

namespace coop::chair_seat {

void Install(coop::net::Session* session);
void Tick();
void OnAsk(int senderSlot, const coop::net::ChairSeatPayload& p);    // HOST
void OnState(const coop::net::ChairSeatPayload& p);                  // CLIENT
void OnBound(uint32_t eid);                                          // a copy of a prop was bound: its sitters take their seats
void SendJoin(int slot);                                             // HOST: every seat taken, ahead of the joiner's props
void OnPeerLeft(uint8_t slot);
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

struct Seat {
    uint32_t eid = 0;   // the prop's element id, 0 = none
    uint8_t  box = 0;   // which of its boxes (ue_wrap/devices/sit_box)
    bool operator==(const Seat& o) const { return eid == o.eid && box == o.box; }
};
// The seat the host's word gives `slot`, as this peer holds it.
Seat SeatOf(int slot);

namespace dev {
// chair_red's words as bits; a peer's row holds some of them joined by '+'.
enum Red : uint32_t {
    kTell = 1u << 0, kShow = 1u << 1, kBox = 1u << 2, kTaken = 1u << 3, kHand = 1u << 4,
    kReach = 1u << 5, kStand = 1u << 6, kJoin = 1u << 7, kBind = 1u << 8, kPace = 1u << 9,
};
inline constexpr int kRedWords = 10;
// The word of bit `i`, or "".
const char* RedWord(int i);
// This peer's armed reds, read once.
uint32_t ArmedReds();
// CLIENT: asks the host for `seat`, or to be stood from it, with no sit or stand made, as a forged ask would.
bool Ask(const Seat& seat, bool stand = false);
}  // namespace dev

}  // namespace coop::chair_seat
