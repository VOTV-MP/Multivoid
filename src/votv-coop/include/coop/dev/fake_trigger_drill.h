// coop/dev/fake_trigger_drill.h -- a client's fakeGrays trigger breaks the host's server (coop/interactables/serverbox_sync).
// fake_trigger_drill=run on BOTH peers: the host fixes the server of the trigger_fakeLmaos's dish, takes its upgrades off and gives the dish a
// calibration; slot 1 walks to its trigger (director) and runs the trigger's runTrigger, as its volume's entry does. The
// host says `rig: VERDICT faketrigger PASS|FAIL|INVALID`: PASS when the host's server is broken and its dish zeroed; a
// bound or a walk that never arrives says INVALID. Red: fake_trigger_ask_off (slot 1). Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::fake_trigger_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over, its walk ended.
void OnDisconnect();

}  // namespace coop::dev::fake_trigger_drill
