// coop/dev/wisp_drill.h -- [dev] the coloured wisps' drill (the wisp_drill row, VOTVCOOP_WISP_DRILL, BOTH peers,
// VOTVCOOP_CAN_DIR on both): a list of steps run in the order given, parted by commas, or by `+` where the list goes
// through the rig's --config, which splits on commas. The host drives, the guest runs the host's commands, and the
// host alone says `rig: VERDICT wisps PASS|FAIL|INVALID`. MUTATES the world: the clock, wisps spawned.
//   red blu b p g o   a wisp of that colour 60 m from both: the guest's copy glows as the host's does, then the host
//                     sets the wisp onto the guest's puppet, judged by what that colour does.
//   w bl              the guest's game plays the wisp's scene and leaves for the menu, and the host's wisp goes with
//                     him. With a step after it the guest rejoins (the rig's --rejoin, at the marker below), untouched.
//   hostbl            the black wisp onto the host: the session ends with its reason; the engine's quit is refused. Last.
//   alone             no guest (the only step): the purple wisp onto the host turns his clock back and hits him.
// The rejoin marker: `wisps: the guest is at the menu, ready to rejoin`. Reds (wisp_red): no_fade (a copy is never
// landed), no_order (the touch word is not sent), no_spend (the host keeps a wisp whose guest left), no_fire (the
// burning wisp's ignite is not delivered).

#pragma once

#include <windows.h>

namespace coop::net { class Session; }

namespace coop::dev::wisp_drill {

// The watches and the quit hook, when the row is set. Before level_visit's Install: the hook installed first is the
// innermost, so the session's own stop has run when this one refuses the quit. Game thread.
void Install(coop::net::Session* session);

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::wisp_drill
