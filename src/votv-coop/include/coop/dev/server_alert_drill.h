// coop/dev/server_alert_drill.h -- [dev] the desk's Server Alert rings on every console (coop/interactables/serverbox_sync).
//
// Three peers, the same row on each (server_alert_drill). Once both clients are world ready the host plugs the Server Alert
// module into a free desk slot by the desk's own plugInModule, turns the console on and breaks the first whole server by the
// server breaker's own path (break_type), which runs the console's Server Alert. The host's alarm must ring and be told; each
// client, at the host's word behind the cue on the one ordered stream, must have rung its own console's alarm. The host says
// rig: VERDICT server-alert. Reds: server_alert_cue_off (the host tells no client) and server_alert_ring_off (a client rings
// nothing). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::server_alert_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::server_alert_drill
