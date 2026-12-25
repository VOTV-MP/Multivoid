// coop/dev/used_box_probe.h -- [dev] what using a loose order box and a burger does, measured on the host and on one
// client (`[dev] used_box_probe=1` on both; VOTVCOOP_USED_BOX_PROBE). The host spawns boxes, a rug and a burger; each
// player presses the use keys at its boxes; the box's and the burger's own graphs are entered on the host; the client
// reads its own burger advancement. Every reading is a `[USED-BOX]` line and it ends on
// `rig: VERDICT used-box PASS|INVALID`. It changes nothing the mod does: its two script watches only count.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::used_box_probe {

// Register the two watches and open the marker lane, once. A latched flag read when off. Game thread.
void Install();

// Advance this peer's step. Every pump tick in a world; a latched flag read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the steps start over.
void OnDisconnect();

}  // namespace coop::dev::used_box_probe
