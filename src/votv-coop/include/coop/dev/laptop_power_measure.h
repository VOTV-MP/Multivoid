// coop/dev/laptop_power_measure.h -- [dev] what the base computer's power chain does, read on both peers
// (laptop_power_measure=1 on BOTH; one host, one client). It measures and judges nothing about the mod.
//
// Each peer logs every entry coop/interactables/laptop_power follows ("laptop-power-measure:"). The host walks the
// steps, each ended by an event, and after each one both computers rest (the client says so for its own):
//   a -- at both peers' world-ready: beginplayTurnOn, powered, isOpened, anim, and whether entry 769 ever ran;
//   b -- the host presses the computer on, then off; a press nested in another entry is logged;
//   c -- the graph's calls a second over an idle stretch on the host;
//   d -- the light breaker thrown and restored during the first delay of a boot, then during the second: the resumes
//        that come on each peer, in order.
// It ends on `rig: VERDICT laptop_power_measure PASS -- <the readings>`, or INVALID naming the step it could not
// measure; a time bound only ever says INVALID. It leaves the breaker on and the computer off.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::laptop_power_measure {

// The lane's observer and the marker door, when the row is set; one bool read when it is not. Game thread.
void Install(coop::net::Session& session);

// Game thread, once per pump tick; a single bool read when off.
void Tick(coop::net::Session* session);

// Back to the start: the steps, the words and the readings belong to one session.
void OnDisconnect();

}  // namespace coop::dev::laptop_power_measure
