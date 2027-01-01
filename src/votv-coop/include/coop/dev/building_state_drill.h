// coop/dev/building_state_drill.h -- [dev] the building state drill: the host's walls, posters and rugs are born, changed
// and removed on every client, and a client cannot change one. Ini building_state_drill / env VOTVCOOP_BUILDING_STATE_DRILL
// on every peer (a host and two clients; one client in the poster and rug arms), VOTVCOOP_CAN_DIR absolute, a fresh host
// world, the rejoining client's second life with VOTVCOOP_BUILDING_STATE_REJOIN=1. Events only; a FAIL ends the drill, a
// bound says INVALID. Each host act is followed by a `mark` op on the wire kind, on the lane of the op before it.
//   h1 a wall and an unfinished wall as addWall builds them; h2 damaged; h3 a poster: each copy is as the mark says.
//   h4 a client's own damage changes nothing; h5 destroyed: gone; h7 a wall from an unfinished one: once; h8 a cheat wallfixer
//   of a client cancels and asks for the hint; h6 the second client rejoins: every piece stands once, as the host's.
// Values: off | green | birth_off (h1) | xform_off (h1) | record_off (h2) | crack_off (h2) | inert_off (h4) | destroy_off
// (h5) | swap_destroy_off (h7) | replay_state_off (h6) | dupe_on_rejoin (h6) | client_build_off (h8) | build_hint_off (h8),
// each skipping one step so its leg FAILs; poster (h3 alone, one client, the level's poster class) and its red poster_case_off
// (names compared letter for letter: no birth written, h3 FAILs). rug (r1..r5: lay, paint, the client's own calls that ask nothing,
// take up, rejoin) and its reds rug_birth_off (r1), rug_inert_off (r3), rug_replay_off (r5); rug_alone, a host with no guest.
// PASS after h6, after h3 in the poster arm, after r5 in the rug arm. Hit and nail arms: below.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::building_state_drill {

// The nail steps run under `nail` (the green) and the nail_ reds, in place of the wall's (building_state_drill_nail_host.cpp,
// _client.cpp): the first client judges n1 a pair nailed (the copy links to its two mirrors, attached as the host's, no tie
// on either), n2 the host carries a box and the pair follows, n3 the client carries it and the pair follows (and a push on
// mirror A leaves B where it is), n4 the broken body, n5 a client's addDamage and d2 change nothing, n6 an end destroyed
// takes the nail with it and leaves one drop, n7 a single nail carried and then paired by a hammer, n8 a box pinned to the
// Landscape and then a box pinned to a wall the host builds (its B end is a building element, bound before the nail)
// hold still; the second client rejoins with 40 loose boxes in the world and a pair nailed in its join window
// and judges n9. nail_birth_off (n1), nail_unconstrain_off (n1), nail_attach_off (n1), nail_state_off (n4), nail_inert_off
// (n5), nail_dcancel_off (n6), nail_destroy_off (n6), nail_pin_break (n8), nail_guard_off and nail_guard_swing_off (n8),
// nail_replay_state_off (n9) each skip one step of the lane; nail_hold_off is the boot selftest's red
// (building_nail_selftest), no rig arm.

// The drill's setting, read once: Off, Green (judge the lane as built), or a red that skips one step of it.
enum class Arm : uint8_t { Off, Green, BirthOff, XformOff, RecordOff, CrackOff, InertOff, DestroyOff, ReplayStateOff,
                           SwapDestroyOff, DupeOnRejoin, ClientBuildOff, BuildHintOff, Poster, PosterCaseOff,
                           Rug, RugBirthOff, RugInertOff, RugReplayOff, RugAlone,
                           HitOff, WallHit, WallHitEnd, WallHitFar, WallHitAir,
                           Nail, NailBirthOff, NailUnconstrainOff, NailAttachOff, NailStateOff, NailInertOff,
                           NailDcancelOff, NailDestroyOff, NailPinBreak, NailHoldOff, NailReplayStateOff,
                           NailHit, NailHitWall, NailHitOff, NailHitSingle, NailHitFar, NailHitAir,
                           NailGuard, NailGuardHost, NailGuardOff, NailGuardSwingOff, NailGuardHoldOff,
                           Count };
inline constexpr size_t kArmCount = static_cast<size_t>(Arm::Count);
Arm CurrentArm();

// The hit arms (one client; the wall steps h1..h8 do not run): a client's swing at the host's long wall, through a crowbar in its
// hand. wall_hit swings at the wall's middle and wall_hit_end 40 cm in from a far end of a wall twice as long, where the old
// 300 cm rule of the origin would have refused it; both must reach the host as a served hit, the host's health must fall, and
// the client's copy must say the host's health and crack at the mark. wall_hit_far claims a point past the crowbar's reach and
// wall_hit_air a point in front of the wall: the host must refuse them ("out of reach", "not on target"). hit_off is the red of
// wall_hit: the client's claim is not made, and the client FAILs at its first swing.
bool IsHitArm();

// CLIENT, the swing claim (coop/building/hit_target_building): in wall_hit_far, wall_hit_air, nail_hit_far and nail_hit_air, while
// the drill's own swing runs, `hitLoc` is moved to the point the arm claims; true when it moved. False in every other arm and at
// every other call.
bool ForgeHitPoint(ue_wrap::FVector& hitLoc);

// Whether the arm is one of the nail steps' (Nail, the green, and every nail_ red, and the nail hit arms): the nail steps run
// instead of the wall's.
//
// The nail hit arms (nail_hit, _wall, _off, _single, _far, _air; ONE client, VOTVCOOP_BODY_PUSH_OFF=1;
// building_state_drill_nail_hit_host.cpp) measure what a client's swing at a nail strikes and what the host's judge says of it.
// nail_hit nails a pair of boxes (n1's), nail_hit_wall a box to the face of a wall the host builds (n8's), nail_hit_single a single
// nail on one box with nothing behind its tip (n7's). The host tells the client a stand 80 cm out from the nail's head along its
// axis; the client walks there, checks with its own line trace that it sees the nail, takes a crowbar and swings. The first
// refusal that is no timing one ends the arm INVALID naming the reason, and the struck actor of the first three swings is logged
// on the client, so a run is a measurement. A served swing is judged as n6 judges an end destroyed: the nail's destroy was sent,
// the client's copy is gone, the host's drop is bound and the client made none of its own. nail_hit_off is the red: the claim
// declines the swing and the client FAILs at its first. nail_hit_far and nail_hit_air (the pair's geometry) claim a point past
// the crowbar's reach and a point 30 cm to the side of the nail, and the host must refuse them ("out of reach", "not on target").
bool IsNailArm();

// The nail guard arms (nail_guard, _host, _off, _swing_off, _hold_off; ONE client): the nail steps start at n8, a box nailed to the
// Landscape, and end with it. The client swings a crowbar at the box, claims a push of it and then grabs it, and all three
// must be refused, the swing's election for the pin with the box standing where it did; then the host's player grabs it and
// must keep it. nail_guard: its own copy's nail lets the client's grab go. nail_guard_host: that own check is off, so the
// host's refusal must end the hold. nail_guard_off: no peer reads a nail but the election, so the swing is refused and the
// host grants the claim (FAIL). nail_guard_swing_off: the election alone reads none, and the host elects the swing's
// syncer (FAIL). nail_guard_hold_off: only the holds skip the nail, and the host drives the box for the client (FAIL).
bool IsNailGuardArm();

// The dupe_on_rejoin red, on the rejoined client only: the host's replay pieces are answered as lacking with no lookup, so
// a state spawns a second copy beside the one its world holds.
bool SkipsAdoption();

// Once at harness boot, on every peer; a latched read when off. Starts the peer signal's clock and takes the wire kind's
// mark ops.
void Init();

// Every pump tick, any role, while a session runs. A latched read when off.
void Tick(coop::net::Session& session);

// HOST, save_transfer: slot `slot`'s world was just captured. The capture after the first join's legs is the rejoin's: the
// host builds and damages the join-window wall right after it.
void NoteCaptured(int slot);

}  // namespace coop::dev::building_state_drill
