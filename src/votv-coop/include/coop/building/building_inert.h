// coop/building/building_inert.h -- a client's own building acts are cancelled until the host performs them for it.
// The host decides what a wall, poster or nail is, and every client copy is a record of it (building_apply). On a client during
// a session, the Blueprint bodies that would change or make a piece are cancelled at the script gate, before they run: the
// wall's damage, its fix (which leaves `isFine` true, so a wallfixer spends nothing), the wet wall's drying tick, the unfinished
// wall's brick overlap and its buildWall, the poster's take, change and put, the wallbuilder's press and its addWall (which
// clears the tool's `editing`), the held nail's press, tryGetNail (the nailgun's and the hammer's one nail source, which answers
// `success` false), and the loop of a cheat wallfixer. building_apply's own calls pass. A player's act is answered with one
// hint, "Building is done by the host for now.", at most once per 10 s of world time; the passive bodies (damage, wet tick,
// overlap) cancel in silence. building_nail cancels a nail's own bodies by the same rule, ClientMustCancel.
// Stated limits until P3a (an act on an existing piece) and P3b (a placement), each asked of the host: a client cannot place,
// dismantle, fix, damage, nail or take any building piece; a normal wallfixer still repairs a grime crack (the grime lane's);
// the wallbuilder's pivot and text widget stay shown after a cancelled release, until its right click.
// MTA predicts a change on the client and corrects it by the server's word
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2723); the game's own body would diverge here, so
// it is cancelled. Game thread.

#pragma once

#include <cstdint>

namespace ue_wrap::script_gate { struct Call; }

namespace coop::building_inert {

// A client's act asked of the host (coop/building/building_ask): at each cancel of a player's own act this lane
// first asks the hook, which may send the act to the host. Cancel: cancelled with no hint, the host's answer is coming.
// Run: the act runs here (a poster's take or picker, a nail the hook reads and hands on). None: this lane's own cancel and
// hint. No hook, or a building_state_drill arm, is None everywhere: the lane's own behaviour.
enum class AskAct : uint8_t { BuilderAdd, PosterPut, PosterTake, PosterPicker, NailUse, TryGetNail, WallFix, NailHit };
enum class AskAnswer : uint8_t { None, Cancel, Run };
using AskFn = AskAnswer (*)(AskAct act, const ue_wrap::script_gate::Call& call);
void SetAskHook(AskFn fn);
// The hook's answer for `act`, or None: what building_nail asks for a nail's addDamage.
AskAnswer Ask(AskAct act, const ue_wrap::script_gate::Call& call);

// Per tick: the rows are registered and settled. A latched read once they have.
void TickWatches();

// Whether a body of the game's that would change a piece is a client's own and must not run: on a client during a session,
// and not the apply's own call. The building state drill's reds let it through: inert_off and nail_inert_off also free the
// six tool rows below.
//
// Mid-join (principle 8): the rows hold no state, they test the session at each call. A press made before a join or the
// session meets the cancelled addWall, which clears `editing`; a session's end restores nothing, since nothing was built.
// Two lookups can miss, each said once as a warning: the `success` out slot of tryGetNail (the cancel still runs, but a stale
// true may stay in the caller), and the wallfixer's `cheat` property (that row fails OPEN: a normal fixer must keep
// repairing a grime crack, and a cheat one then writes its health).
bool ClientMustCancel();

// [dev] The rows this lane added for a client's own tools, for the building state drill: how many cancels each answered, and
// how many hints it asked for (before the 10 s display gate).
namespace dev {
enum class Act : uint8_t { BuilderUse, BuilderAdd, PosterPut, NailUse, TryGetNail, FixerFixing, Count };
uint32_t Cancelled(Act a);
uint32_t HintRequested(Act a);
}  // namespace dev

}  // namespace coop::building_inert
