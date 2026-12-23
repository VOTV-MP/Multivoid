// coop/dev/screen_visit_drill.h -- [dev] the main desk's TARDIS and toilet Duende stand on every machine, and the TARDIS
// leaves everywhere when a guest walks into it (coop/world/screen_visit_sync). The host mints both itself; the bot director
// walks slot 1 in. Row screen_visit_drill; reds screen_visit_off and screen_visit_sphere_off. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::screen_visit_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::screen_visit_drill
