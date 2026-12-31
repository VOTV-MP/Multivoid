// coop/dev/notebook_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the notebook drill's two files
// share. notebook_drill.cpp holds the editor arms and the row; notebook_drill_drop.cpp the drop arm. Game thread only.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::notebook_drill::detail {

// HOST: a notebook dropped on the first floor round slot 1's puppet that a route from it reaches. Null on success, the
// reason otherwise.
const char* DropBook(void* player, void** out);

// The drop arm (rows drop and drop_red), once per pump tick on each peer.
void DropArmTick(coop::net::Session& s, bool red);
void DropArmReset();

}  // namespace coop::dev::notebook_drill::detail
