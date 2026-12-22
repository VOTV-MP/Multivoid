// coop/dev/atv_spawn_drill.h -- [dev] a client holds one actor per ATV the host holds, and none the host does not.
//   HOST   -- spawns an ATV_C in front of its own player and prints how many ATVs it holds: run, once slot 1's world
//             is ready; join, while slot 1 is seated and still loading, so the save the host takes carries the ATV
//             and the client adopts it; park, as run; divergence, as join, but the host destroys the ATV as the
//             world stream ends, so the client's save holds an ATV the host's world does not and the host's complete
//             set removes it.
//   CLIENT -- once its world is ready, judges the live ATVs by key: two actors for a key is a failure at once; a key
//             the host never announced is a ghost; the arm's own evidence (a mirror spawned, a copy adopted, the
//             park having held a spawn, a destroy applied) must hold on five reads in a row after the host's set was
//             applied. In park mode atv_park_first_spawn=1 parks the first arrival that would spawn a mirror.
// "[ATV-SPAWN-DRILL] FAIL" is the lane failing (--fail-marker), "[ATV-SPAWN-DRILL] ABANDONED" the drill unable to do
// its part (--dead-marker). Run with atv_spawn_drill=run|join|park|divergence|menu|nocheat|witch and --done-marker
// "[ATV-SPAWN-DRILL] client DONE" (host DONE for nocheat); the two "count atvs=" lines are compared, host against
// client. The red arms, each on the client: atv_adopt_break=1 (join), atv_set_break=1 (divergence),
// atv_spawn_cancel_off=1 (menu); nocheat's and witch's reds are told with their arms below.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::atv_spawn_drill {

// The menu arm: the CLIENT takes the ATV from its spawn menu through the menu's own spawn(name); the host spawns nothing
// and says it granted the ask (a refusal abandons the drill: the aim was out of reach). The client says FAIL at the spawn
// call if one more ATV stands here than before it, and PASS once the host's ATV was mirrored here and no other stands.
//
// The nocheat arm: the host sets net.allow_player_cheats no, and no ATV may stand on either peer: the client's own refusal
// or the host's counted refusal ends it with the host's DONE; an ATV, or an ask made into one, is the FAIL at once. Its
// red: atv_spawn_host_cheat_check_off=1 on the host and atv_spawn_cheat_mirror_off=1 on the client.
//
// The witch arm: the menu arm with the broom's row (witch_broom_0), in a world started in Sandbox (new_game_mode=sandbox)
// with both peers holding isHalloween for the run (the broom ends itself otherwise). The host decides at its grant, the client at the mirror's spawn: a
// car1_witch_C and no other ATV is the PASS; an ATV_C is the FAIL "the host made an ATV for a broom". Its red:
// atv_spawn_kind_off=1 on the host. A bound (240 s host, 90 s client) says ABANDONED, never a verdict.
//
// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// HOST: slot `slot`'s world stream has completed. In the divergence arm the drill's ATV is destroyed here, after the
// world the joiner receives was taken; a no-op in every other arm. Game thread.
void OnSlotStreamComplete(int slot);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::atv_spawn_drill
