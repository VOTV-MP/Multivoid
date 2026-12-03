// coop/props/wire_sync.h -- a wire, its circuit and its parts are the host's. Game thread.
// A wire (wire_C, an actor_save keyed actor, not a prop) is drawn with the wire tool between two props, a building
// piece or another wire's end, and its circuit is a pulse a frame: a battery, a button, a sensor or a spark calls the
// wire's `pass`, which calls `wirePass` on the part at its far end and `pass` on the wire it feeds. All of it ran on
// the machine that drew or sparked it. Here:
//   WIRES   -- the host makes every wire: a client's drawing is an ask (WireAsk), the host's own and every asked one go
//              to all as WireBorn with the save key, and a cut is an ask the host does (WireCut). A joiner gets every
//              wire made and cut this session, since its save is the host's last.
//   CIRCUIT -- only the host's runs: a client refuses every wire's `pass` and every part's `wirePass` but this lane's,
//              and its spark and button presses go to the host (WirePulse), which runs them on its copies.
//   PARTS   -- the host sends the parts its circuits turn on and off (WirePower); a client shows a light, pixel, buzzer,
//              laser or beam by running its `wirePass` while it is on, and a jet's or turbine's flame and sound, whose
//              push stays the host's. Physics parts (piston, motor, magnet, gripper) and shots are the host's alone.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WireAskPayload;
struct WireBornPayload;
struct WireCutPayload;
struct WirePulsePayload;
struct WirePowerPayload;
}  // namespace coop::net

namespace coop::wire_sync {

void Install(coop::net::Session* session);
void Tick();

void OnAsk(int senderSlot, const coop::net::WireAskPayload& p);
void OnBorn(const coop::net::WireBornPayload& p);
void OnCut(int senderSlot, const coop::net::WireCutPayload& p);
void OnPulse(int senderSlot, const coop::net::WirePulsePayload& p);
void OnPower(const coop::net::WirePowerPayload& p);

void OnDisconnect();

}  // namespace coop::wire_sync
