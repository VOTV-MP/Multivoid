// coop/dev/screen_visit_drill.h -- [dev] the main desk's TARDIS and toilet Duende stand on every machine, and the TARDIS
// leaves everywhere when a client enters it (coop/world/screen_visit_sync). Row screen_visit_drill, red screen_visit_off.
// Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::screen_visit_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::screen_visit_drill
