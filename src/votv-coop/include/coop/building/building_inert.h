// coop/building/building_inert.h -- a client's own building acts are cancelled until the host performs them for it.
// The host decides what a wall, poster, rug or nail is; a client copy is a record of it (building_apply). On a client during a
// session, the Blueprint bodies that would change or make a piece are cancelled at the script gate, before they run: the wall's
// damage, the wet wall's drying tick, the unfinished wall's brick overlap and buildWall, a cheat wallfixer's loop, and a laid
// candle's `dest`, which makes a candle where its support ends (the apply's own destroy of a support included).
// building_apply's own calls pass. A player's act is answered with one hint, "Building is done by the host for now.", once per
// 10 s of world time at most; the passive bodies (damage, wet tick, overlap) cancel in silence.
// By the same ClientMustCancel a client's other acts are cancelled and asked of the host: coop/building/build_place a wall or a
// nail placed, wall_act a wall fixed or taken down, roll_act a rug, a poster and their rolls; building_nail cancels the bodies
// of a nail that stands.
// Stated limit: a cheat wallfixer changes no wall on a client; a normal one's repair of a grime crack is the grime lane's.
// MTA predicts a change on the client and corrects it by the server's word (reference/mtasa-blue/Client/mods/deathmatch/logic/
// CPacketHandler.cpp:2723); the game's own body would diverge here, so it is cancelled. Game thread.

#pragma once

#include <cstdint>

namespace coop::building_inert {

// Registers the rows, once. Idempotent.
void InstallWatches();

// Whether a body of the game's that would change a piece is a client's own and must not run: on a client during a session,
// and not the apply's own call. The building state drill's reds let it through: inert_off and nail_inert_off also free the
// tool row below.
//
// Mid-join (principle 8): the rows hold no state, they test the session at each call. The wallfixer's `cheat` property may not
// resolve, said once as a warning: that row fails OPEN, since a normal fixer must keep repairing a grime crack.
//
// A client's swing at a wall never reaches the damage row: hit_target_building claims the call at addDamage, by this same rule,
// and asks the host. A swing at a nail is claimed at the nail's own addDamage, where the gate runs every matching PRE: the nail's
// cancel row answers beside the claim's, and the claim's job is the send. The rows still cancel every other route.
bool ClientMustCancel();

// [dev] The cheat wallfixer's row, for the building state drill: how many cancels it answered, and how many hints it asked for
// (before the 10 s display gate).
namespace dev {
uint32_t Cancelled();
uint32_t HintRequested();
}  // namespace dev

}  // namespace coop::building_inert
