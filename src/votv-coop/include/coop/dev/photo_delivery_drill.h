// coop/dev/photo_delivery_drill.h -- [dev] a photograph sold while an order waits is paid at that sale.
//
// `photo_delivery_drill` on or red, on both peers, with Photography Plus on both and a drone that stands idle.
//   HOST   -- puts the drone on the last leg of a flight out with its load, notes a counted photograph aboard as the mod's
//             own check would [dev writes], and queues an order. The drone's own sale then ends the flight. PASS when the
//             mod has marked the task done and the drone has flown out again with the order.
//   CLIENT -- says when the task reads done on its copy too (the host refuses a save whose task was done before).
// red: nothing is held, the drone is off with the order before the mod looks, and the drill must FAIL.
// FAIL is said when the drone has left with the order and the mod still waits. A time bound says only INVALID. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::photo_delivery_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::photo_delivery_drill
