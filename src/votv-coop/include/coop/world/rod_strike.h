// coop/world/rod_strike.h -- a guest's lightning rod strikes the world everyone is in.
//
// prop_lightningRod_C's left use traces from the player's view and bears a lightningStrike_C where it lands. On a guest that
// strike is a show only (coop/world/weather_lightning), so its place is sent to the host (RodStrikeAsk), which checks the
// sender and bears the real one: its damage and blast are the host's, and LightningStrike shows it to every player but the
// one whose rod it was, who has seen its own. The game bounds a rod by nothing but its trace of 10 km, so neither does the
// host: it asks that the sender holds a rod and is alive, that the place is of this map, and that the strikes keep a pace.
// A refusal is logged and not answered: the guest is left with the bolt it saw. A joiner needs nothing, a strike is over
// in half a second.

#pragma once

#include <cstdint>

namespace coop::net { class Session; struct RodStrikeAskPayload; }

namespace coop::rod_strike {

// Store the session and register the rod's and the strike's watches, once. Safe to call every load tick. Game thread.
void Install(coop::net::Session* session);

// Host: serves each sender's queue at the lane's pace. Game thread.
void Tick();

// Host: a guest's rod struck at `p`. The dispatcher has checked the role, the slot and the length. Game thread.
void OnAsk(int senderSlot, const coop::net::RodStrikeAskPayload& p);

void OnDisconnect();

namespace dev {
struct Counts {
    uint32_t asked = 0, made = 0, refused = 0;
};
Counts Read();
}  // namespace dev

}  // namespace coop::rod_strike
