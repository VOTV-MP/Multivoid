// coop/world/rod_strike.h -- a guest's lightning rod strikes the world everyone is in.
//
// prop_lightningRod_C's left use runs a line from the player's camera and bears a lightningStrike_C where it lands. On a
// guest that strike is a show only (coop/world/weather_lightning), so the guest names the camera it ran the line from
// (RodStrikeAsk) and the host runs the same line: its damage and blast are the host's, and LightningStrike shows it to
// every player but the one whose rod it was, who has seen its own. Where a prop or a body stands elsewhere on the host
// the two strikes differ, and the guest is not shown the real one. The origin and the aim are held to the guest's puppet
// as a hosted shot's are. The host serves four strikes at once, then two a second; the game sets no pace. A refusal is
// logged and not answered.
// A joiner needs nothing, a strike is over in half a second.

#pragma once

#include <cstdint>

namespace coop::net { class Session; struct RodStrikeAskPayload; }
namespace ue_wrap { struct FVector; }
namespace ue_wrap::trace { struct Hit; }

namespace coop::rod_strike {

// Store the session and register the rod's and the strike's watches, once. Safe to call every load tick. Game thread.
void Install(coop::net::Session* session);

// Host: serves each sender's queue at the lane's pace. Game thread.
void Tick();

// Host: a guest used its rod along `p`'s line. The dispatcher has checked the role, the slot and the length. Game thread.
void OnAsk(int senderSlot, const coop::net::RodStrikeAskPayload& p);

void OnDisconnect();

// The rod's own line for `slot`'s puppet: 10 km from `origin` along the unit `dir` over the static and dynamic world,
// skipping the puppet and the item in its hand. False when it did not run or the slot has no puppet body. Game thread.
bool TraceLine(uint8_t slot, const ue_wrap::FVector& origin, const ue_wrap::FVector& dir, ue_wrap::trace::Hit& out);

namespace dev {
struct Counts {
    uint32_t asked = 0, made = 0, refused = 0;
};
Counts Read();
}  // namespace dev

}  // namespace coop::rod_strike
