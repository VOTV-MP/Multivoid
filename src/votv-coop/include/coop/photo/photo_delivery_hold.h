// coop/photo/photo_delivery_hold.h -- HOST: the drone waits at its far end until Photography Plus has seen a delivery.
//
// The mod notes at take-off that a photograph it counts is aboard, and pays for it when its own loop, four times a second,
// finds the drone idle (flyingType -1). The drone's sale leaves it idle and in the same call asks checkOrders, so with an
// order waiting it is off again before the loop runs, and the photograph is paid only after some later flight that finds
// the queue empty. The mod's other sign of a sale, the title of the game's letter, is compared with the English text and
// fails in every translated game. Several players shop while the drone flies, so a session meets this often.
//
// While the mod waits and the drone is idle, checkOrders is refused, and asked again once the mod is done or after
// kHoldMost. A drone somebody called meanwhile takes its orders at the end of that flight, as the game's own rule is.

#pragma once

namespace coop::net { class Session; }

namespace coop::photo_delivery_hold {

// Store the session and register the watch. Idempotent.
void Install(coop::net::Session* session);

// Each game tick: a held drone's release.
void Tick();

// A held drone is released at once.
void OnDisconnect();

// [dev] How many times a drone was held this process, and the drill's red: hold nothing.
unsigned DevHeld();
void DevSetOff(bool off);

}  // namespace coop::photo_delivery_hold
