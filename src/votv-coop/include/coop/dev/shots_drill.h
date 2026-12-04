// coop/dev/shots_drill.h -- [dev] the shot mechanism's drill (ini shots_drill, env VOTVCOOP_SHOTS_DRILL), on THREE peers: the
// host, the client in slot 1 (the shooter) and the client in slot 2 (the watcher), as `mp.py smoke --observer --host-fresh`
// launches them. Set on every peer; a peer reads its role from its slot. not_holder and impact_over forge a report the host
// must refuse (shots_drill_reds.cpp); forged_key and extra_hits forge hits on a creature the host spawns, decided at the
// judge's entry counters; join is the crossbow twice, a new watcher joined between (mp.py --rejoin-role client2).
//   host    holds the gamemode's gun rule, checks the two clients stand within the cue's range, says it is ready in the
//            lobby chat, then judges its own counters: the shot judged with no refusal and its cue sent (the rpg: and its
//            blast accepted and its SPENT sent; the sticky: judged exactly once).
//   shooter  holds its own guard, waits for the host's ready line, takes the arm's gun and fires it level at a spot about
//            15 m ahead (the rpg at the ground 20 m ahead; the pistol three times, a press each).
//   watcher  holds its own guard, says it is ready, then reads what its show made of the cue: a trace row, a muzzle flash on
//            the shooter's mirror; the crossbow and the rpg, a copy of the right class and its end; the sticky, no copy.
// Every verdict is decided at an event; every line carries the tag [SHOTS-DRILL]. A PASS of the host or the watcher (the
// run's last line) says DONE PASS, a failure FAIL and its role, a bound passing ABANDONED INVALID. The host's DONE line also
// says cue=on or cue=off in the lobby chat: the watcher of a host that sent no cue (shots_cue_off) fails on it.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::shots_drill {

// Game thread, once per pump tick; a latched string compare when off.
void Tick(coop::net::Session* s);

// The session ended: the steps and the guards of a rejoin's peers start over.
void OnDisconnect();

}  // namespace coop::dev::shots_drill
