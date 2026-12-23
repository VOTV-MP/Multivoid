// coop/dev/funguy_drill.h -- [dev] a Mushroom Duende lands, wakes, speaks and punches as the host's on every machine
// (coop/creatures/funguy_sync). Row funguy_drill, red funguy_sync_off. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::funguy_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::funguy_drill
