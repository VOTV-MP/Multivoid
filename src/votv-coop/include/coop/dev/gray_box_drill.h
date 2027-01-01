// coop/dev/gray_box_drill.h -- [dev] a guest's walk into the gray cut-outs' box breaks the host's server.
//
// Two peers, the gray_box_drill row on each. The host takes the box's server's upgrades off, arms its own box as the
// event's activator does (isActive, setColls), and slot 1 walks by the director into the box; nobody calls the trigger.
// PASS: once slot 1 stands in the box, the host's box has run once, the trigger's server is broken and its dish reads 0,
// on the host and on slot 1's own copy. FAIL: slot 1 stands there and the host's box has not run, or the dish keeps a
// reading. INVALID: the walk ended outside the box, or the stage never stood; the line says where, and
// how the host's box stands. The host says rig: VERDICT graybox.
// MUTATES the world (the box runs, a server breaks). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::gray_box_drill {

void Tick(coop::net::Session* session);

// The session ended: the drill starts over with the next.
void OnDisconnect();

}  // namespace coop::dev::gray_box_drill
