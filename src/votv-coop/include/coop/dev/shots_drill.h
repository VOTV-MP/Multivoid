// coop/dev/shots_drill.h -- [dev] the shot mechanism's drill (ini shots_drill, env VOTVCOOP_SHOTS_DRILL), on THREE peers: the
// host, the client in slot 1 (the shooter) and the client in slot 2 (the watcher), as `mp.py smoke --observer --host-fresh`
// launches them. Set on every peer; a peer reads its role from its slot. not_holder and impact_over forge a report the host
// must refuse (shots_drill_reds.cpp); forged_key and extra_hits forge hits on a creature the host spawns, decided at the
// judge's entry counters; join is the crossbow twice, a new watcher joined between (mp.py --rejoin-role client2); flare is
// the flare gun, whose flare is a prop a player's birth carries to the host and every peer (no shot, no cue).
//   host    holds the gamemode's gun rule, checks the clients stand within the cue's range, says it is ready, then decides at
//           the shooter's done line: every shot judged (the pistol 3, the others 1), none refused, each cued (the rpg: its
//           blast accepted once, its SPENT sent, no rocket of the host's own). An excess is a FAIL at once.
//   shooter takes the arm's gun, fires it level at a spot 15 m ahead (the rpg at the ground 20 m ahead), and says in the
//           lobby chat that its last report is sent: `shots-drill shooter-done <arm> shots=<n> sent=<reports>`.
//   watcher says it is ready, then reads what its show made of the cues, a muzzle flash or a copy of the right class and
//           its end per shot (the sticky: no copy); it decides at the host's DONE line, and at once on a show beyond the shots.
// Every verdict is decided at an event; every line carries the tag [SHOTS-DRILL]: DONE PASS, FAIL and its role, or a bound
// passing ABANDONED INVALID. The host's DONE line says cue=on or cue=off: the watcher fails when no cue was sent.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::shots_drill {

// Game thread, once per pump tick; a latched string compare when off.
void Tick(coop::net::Session* s);

// The session ended: the steps and the guards of a rejoin's peers start over.
void OnDisconnect();

}  // namespace coop::dev::shots_drill
