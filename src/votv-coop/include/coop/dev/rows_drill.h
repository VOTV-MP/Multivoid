// coop/dev/rows_drill.h -- [dev] the drill of four creatures' copies (the rows_drill row, VOTVCOOP_ROWS_DRILL, every
// peer, VOTVCOOP_CAN_DIR on each): the Krampus, the Duende, the goreSlither with its cheese child and the
// antibreather. The host raises each 15 m from the guest, waits until the guest's copy is set up and brings the
// CREATURE onto them (no player is moved), the guest reads its own copy, hit, health, sound and hint, and the host alone
// says `rig: VERDICT rows PASS|FAIL|INVALID`. In every step the guest's copy hits nobody and its graph is seen refused.
// MUTATES the world: creatures stood, moved and destroyed, their fields written as the game writes them.
// Steps: krampus, duende, slither, crouch (the eye the host judges a guest by, crouched and upright, a hit in each,
// and none with the creature behind them), antibreather; `on` is all of them, two players. follower, not part of `on`,
// judges the following Ariral, two players, the rig's --rejoin with --rejoin-marker 'rows: the follower stands for the
// rejoin': one punch, none while the guest lies, the thing a guest holds taken and at rest in one place, the meow over
// a kerfur it makes off with, their food eaten, a player who joins again has the copy, not the host's own slapper. join
// is the third player's arm: the host stands a Duende, a goreSlither, an antibreather with a mushroom and a Krampus, says
// `rows: the join arm stands` (the rig's --rejoin-marker, with --rejoin-role client2), and the peer that joins again
// judges its own copies. Reds: krampus_stab_off, the guest's krampus_owner_off and crouch_bit_off, mirror_brain_red naming
// npc_funguy_C or antibreather_C (npc_arirFollower_C for follower), and follower_red for follower (meow among them).

#pragma once

#include <windows.h>

// One step more, gunthief, not part of `on`, judges the Ariral that steals the gun. The row rows_drill_gunthief names
// the last of its parts to run (own, take, hand, follow, slap, all; all ends with a rejoin and needs --rejoin
// --rejoin-marker 'rows: the gun thief stands for the rejoin') or alone, a host with no guest. Its red is the
// gun_thief_red row.

namespace coop::dev::rows_drill {

// At boot: asks for the presented frames the drill counts its short waits in, when the row is set.
void OnBoot();

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config and
// the peer's slot.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::rows_drill
