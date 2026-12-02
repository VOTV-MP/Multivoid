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
// its part (--dead-marker). Run with atv_spawn_drill=run|join|park|divergence|menu|nocheat and --done-marker
// "[ATV-SPAWN-DRILL] client DONE" (host DONE for nocheat); the two "count atvs=" lines are compared, host against
// client. The red arms, each on the client: atv_adopt_break=1 (join), atv_set_break=1 (divergence),
// atv_spawn_cancel_off=1 (menu); nocheat's red is told with its arm below.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::atv_spawn_drill {

// The menu arm: the CLIENT takes the ATV from its spawn menu, through the menu's own spawn(name). The host spawns
// nothing: it waits for the client's ask and says it granted it (or refused it, which abandons the drill: the aim was out
// of reach). The client says FAIL at the spawn call if one more ATV stands here than before it, and PASS once the host's
// ATV has been mirrored here (a mirror spawned after the call) with no ATV the host does not hold.
//
// The nocheat arm: the host sets net.allow_player_cheats 0 and the client takes the menu's ATV. No ATV may stand on either
// peer. The client's own refusal (the cheat hint, counted) or the host's own counted refusal of an ask ends it with the
// host's DONE; an ATV on either peer, or an ask the host made into one, is the FAIL at once. Its red turns off the check
// under test: atv_spawn_host_cheat_check_off=1 on the host and atv_spawn_cheat_mirror_off=1 on the client, so the ask goes
// out and is made, and the arm must FAIL.
//
// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// HOST: slot `slot`'s world stream has completed. In the divergence arm the drill's ATV is destroyed here, after the
// world the joiner receives was taken; a no-op in every other arm. Game thread.
void OnSlotStreamComplete(int slot);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::atv_spawn_drill
