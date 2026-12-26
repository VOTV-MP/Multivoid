// coop/building/building_inert.h -- a client's own building acts are cancelled until the host performs them for it.
// The host decides what a wall, poster, rug or nail is; a client copy is a record of it (building_apply). On a client during a
// session, the Blueprint bodies that would change or make a piece are cancelled at the script gate, before they run: the wall's
// damage, its fix (`isFine` left true, so a wallfixer spends nothing), the wet wall's drying tick, the unfinished wall's brick
// overlap and buildWall, the poster's take, change and put, the wallbuilder's press and addWall (which clears the tool's
// `editing`), the held nail's press, tryGetNail (the nailgun's and hammer's one nail source, answering `success` false) and a
// cheat wallfixer's loop. building_apply's own calls pass. A player's act is answered with one hint, "Building is done by the
// host for now.", once per 10 s of world time at most; the passive bodies (damage, wet tick, overlap) cancel in silence.
// building_nail cancels a nail's own bodies and building_inert_rug a rug's and a rug roll's, by the same ClientMustCancel.
// Stated limits until P3a (an act on an existing piece) and P3b (a placement), each asked of the host: a client cannot place,
// dismantle, fix, damage, nail or take any building piece; a normal wallfixer still repairs a grime crack (the grime lane's);
// the wallbuilder's pivot and text widget stay shown after a cancelled release, until its right click.
// MTA predicts a change on the client and corrects it by the server's word (reference/mtasa-blue/Client/mods/deathmatch/logic/
// CPacketHandler.cpp:2723); the game's own body would diverge here, so it is cancelled. Game thread.

#pragma once

#include "ue_wrap/core/script_gate.h"

#include <cstdint>

namespace coop::building_inert {

// Registers the rows, once. Idempotent.
void InstallWatches();

// Whether a body of the game's that would change a piece is a client's own and must not run: on a client during a session,
// and not the apply's own call. The building state drill's reds let it through: inert_off and nail_inert_off also free the
// six tool rows below.
//
// Mid-join (principle 8): the rows hold no state, they test the session at each call. A press made before a join or the
// session meets the cancelled addWall, which clears `editing`; a session's end restores nothing, since nothing was built.
// Two lookups can miss, each said once as a warning: the `success` out slot of tryGetNail (the cancel still runs, but a stale
// true may stay in the caller), and the wallfixer's `cheat` property (that row fails OPEN: a normal fixer must keep
// repairing a grime crack, and a cheat one then writes its health).
//
// A client's swing at a wall never reaches the damage row: hit_target_building claims the call at addDamage, by this same rule,
// and asks the host. A swing at a nail is claimed at the nail's own addDamage, where the gate runs every matching PRE: the nail's
// cancel row answers beside the claim's, and the claim's job is the send. The rows still cancel every other route.
bool ClientMustCancel();

// The action of an actionOptionIndex call when it is the take (7) or the picker (4), the two a client may not run on a
// poster or a rug; 0 for any other, or when the call's parameter cannot be read. Game thread.
uint8_t TakeOrPickerAction(const ue_wrap::script_gate::Call& call);

// The one hint for a player's act this side cancelled, at most once per 10 s of world time; `row` names the act on the log
// line. Game thread.
void AskHint(const char* row);

// [dev] The rows this lane added for a client's own tools, for the building state drill: how many cancels each answered, and
// how many hints it asked for (before the 10 s display gate).
namespace dev {
enum class Act : uint8_t { BuilderUse, BuilderAdd, PosterPut, NailUse, TryGetNail, FixerFixing, Count };
uint32_t Cancelled(Act a);
uint32_t HintRequested(Act a);
uint32_t HintsAsked();  // by every row, the rug's among them
}  // namespace dev

}  // namespace coop::building_inert
