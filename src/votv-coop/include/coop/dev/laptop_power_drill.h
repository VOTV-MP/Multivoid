// coop/dev/laptop_power_drill.h -- [dev] the drill of the base computer's power on two players: the host's computer
// decides, every other follows it (coop/interactables/laptop_power), a client's press is a request
// (laptop_power_intent). Set laptop_power_drill on BOTH peers, one host and one client; the arm alone needs no client.
//
// Arms. walk: the client walks to the computer, then each step names who presses, the event, the value BOTH computers
// must settle on and the exact count of chains the host's computer started: the client's press, the host's, both at
// once, a refused press, a held claim, the game's hit, a blackout, a press on a chain a blackout left, a client that
// leaves during the boot and a host with nobody left. join-on (mp.py smoke --rejoin): the first life ends with the
// computer on, and the joiner, whose computer loads off, follows by the shortened chain. join-mid (--rejoin): from the
// joiner's connect the host presses at the end of every chain until the joiner's world is ready; the joiner's first
// level must say a chain, and both computers must end on. Both rejoin arms print "pc-power-drill: REJOIN". alone
// (mp.py menudrill --host-world): a host with no client ever presses twice.
//
// Every step's PASS or FAIL is said at the end of that step with its numbers, and the first FAIL ends the run:
// `rig: VERDICT pc-power PASS|FAIL|INVALID`. A time bound only says INVALID. The reds are laptop_power_red's.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::laptop_power_drill {

// The lane's observer, the marker door and the host's claim driver, when the row is set; one bool read when not.
void Install(coop::net::Session& session);

// Game thread, once per pump tick; a single bool read when off.
void Tick(coop::net::Session* session);

// A client's half starts over. The host's stays through the leaves its own steps ask for.
void OnDisconnect();

}  // namespace coop::dev::laptop_power_drill
