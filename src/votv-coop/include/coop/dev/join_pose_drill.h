// coop/dev/join_pose_drill.h -- [dev] a player who joins while the host streams births (a flesh rain) is seen within seconds
// (coop/session/world_load_episode). Row join_pose_drill, red join_settle_mirrors. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::join_pose_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::join_pose_drill
