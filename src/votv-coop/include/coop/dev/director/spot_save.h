// coop/dev/director/spot_save.h -- /save <name>: the host keeps the place he stands at under a name, judged by the
// director's own tests (a stand the walker can be put at, a route out on foot), as one line of dev_spots.txt in the
// mod's data folder. It moves nobody. The command is registered only while [dev] spots is on. Dev only.
//
// A line is `name<TAB>x<TAB>y<TAB>z<TAB>yaw<TAB>pitch<TAB>stand=ok|<why><TAB>walk=<metres>|none`: the position is the
// player's actor location (the capsule's centre), the view the camera's. The file is only ever appended to; a name
// saved again adds a line, and the last line of a name is the one that counts.

#pragma once

namespace coop::commands { class Registry; }

namespace coop::director::spot_save {

// Registers /save into `reg`: the host's alone, a guest is refused even where a grant covers the node. False when the
// registry refuses it. The handler runs on the game thread.
bool Register(coop::commands::Registry& reg);

}  // namespace coop::director::spot_save
