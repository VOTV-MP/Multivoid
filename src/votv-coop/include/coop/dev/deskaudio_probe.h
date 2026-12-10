// coop/dev/deskaudio_probe.h -- [dev] whether a desk sound a peer pressed is heard in space, not across the base
// (row deskaudio_probe, env VOTVCOOP_DESKAUDIO_PROBE), for Ghezra/Multivoid issue 29. Set on both peers: the client
// presses a desk button, the host reads the played component at its replay and says `rig: VERDICT deskaudio
// PASS|FAIL|INVALID` (PASS: spatialized at the desk, holding the near falloff, full within 3 m and silent past 20 m).
// Red: deskaudio_att_off.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::deskaudio_probe {

// Per frame. A latched read when the probe is off.
void Tick(coop::net::Session* session);

// The session ended: the next one is judged afresh.
void OnDisconnect();

}  // namespace coop::dev::deskaudio_probe
