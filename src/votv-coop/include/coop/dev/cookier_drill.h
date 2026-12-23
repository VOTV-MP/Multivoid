// coop/dev/cookier_drill.h -- [dev] the host's Cookier walks on every machine, a joiner's too, and ends on each with the
// host's (coop/world/cookier_sync). Row cookier_drill, red cookier_walk_off. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::cookier_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::cookier_drill
