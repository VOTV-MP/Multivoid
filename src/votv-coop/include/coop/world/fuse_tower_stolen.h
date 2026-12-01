// coop/world/fuse_tower_stolen.h -- the stolen radio tower is the host's. The gamemode's hourly ticker_radiotowerPoof
// spawns radiotowerPoof_C, which hides the radio tower and takes its collision away; a client never rolls it, and
// shows the host's event through the radio tower's row (coop/world/fuse_tower_kind carries the hidden state, which a
// client applies with the event's own calls). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::fuse_tower_stolen {

// Watches the ticker at the script-body gate; a client in an announced world refuses its own. Idempotent.
void Install(coop::net::Session* session);

}  // namespace coop::fuse_tower_stolen
