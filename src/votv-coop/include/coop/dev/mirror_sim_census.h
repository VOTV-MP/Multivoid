// coop/dev/mirror_sim_census.h -- [dev] counts the prop copies that do not simulate on a guest, and names the ones
// that have no reason to: not static, frozen or asleep by its own flag, not parked, not under a drive, not attached.
// The client counts at its settled world and again 60 s later. The host, before any peer is connected, stands a
// backpack and night glasses by the KPP gate and tells a world-ready guest their keys, so both counts name those two.
// The host's staging spawns them; the client changes nothing.
// Row [dev] mirror_sim_census=1. It rides in another drill's run: add `--config mirror_sim_census=1` to that run's
// `mp.py smoke --host-save <its save>` line. It has no done marker of its own: the run must outlast the guest's
// settled world by 60 s. Its end line is `mirror_sim: DONE PASS|FAIL|INVALID`, never a `rig: VERDICT`. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::mirror_sim_census {

// A single read when the row is off.
void Tick(coop::net::Session& session);

// A census ended before its second count says so and the client starts over; the host's two stay for a rejoin.
void OnDisconnect();

}  // namespace coop::dev::mirror_sim_census
