// coop/dev/building_join_drill.h -- [dev] the building join drill: the host's existing walls and posters are bound on a
// joiner by their keys, and a piece the host loses after the joiner's world was cut is deleted by name. Ini
// building_join_drill / env VOTVCOOP_BUILDING_JOIN_DRILL on BOTH peers, VOTVCOOP_CAN_DIR absolute, a fresh host world,
// mp.py --rejoin with the rejoined client's VOTVCOOP_BUILDING_JOIN_REJOIN=1. A New Game holds one level wall and five
// posters. Events only; a FAIL ends the drill, a bound says INVALID. The client judges at the end op of the host's replay
// once nothing is still being looked up, never at its ready announce, which comes before the host's replay.
//   j1 first join: the wall and the five posters are each bound to a host row.
//   j2 rejoin: the host destroys one level poster right after the capture (a call after CaptureJoinPieces) and leaves its
//      key as a signal; the rejoined client held it when ready (INVALID if not) and must no longer hold it.
//   j2b the same capture window: the host destroys a nail it put between two props before the capture, and leaves its
//      key. The rejoined client must no longer hold the nail, and no nailDrop may have been spawned on it by the destroy.
//   j3 the wall and the four other posters stand, bound.
// Values: off | green | enrol_off (no rows: j1) | adopt_off (nothing bound: j1) | gone_off (nothing named gone: j2) |
// nail_drop_off (the nail destroyed without its drop suppressed: j2b). The host ends `rig: VERDICT building-join PASS` once
// the client has posted both halves. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::building_join_drill {

// The drill's setting (ini building_join_drill / env VOTVCOOP_BUILDING_JOIN_DRILL), read once: Off, Green (judge the join
// as built), or a red that skips one step of it. The building lane's own code reads it where it skips that step.
enum class Arm : uint8_t { Off, Green, EnrolOff, AdoptOff, GoneOff, NailDropOff };
Arm CurrentArm();

// Once at harness boot; a latched read when off. Starts the peer signal's clock there: the host leaves its staging signal
// when the rejoiner's world is cut, long before that process has a pawn, and the helper takes only a later signal.
void Init();

// Every pump tick, any role, with or without a session. A latched read when off.
void Tick(coop::net::Session& session);

// HOST, save_transfer: slot `slot`'s world was just captured. The run's second capture (the rejoin's) is followed by the
// staged loss of the poster and of the nail.
void NoteCaptured(int slot);

// CLIENT, the world-ready announce, ahead of the host's replay: the rejoined client reads the staging signals and checks
// it holds the poster and the nail.
void NoteWorldReady();

// CLIENT, building_adopt: the host's replay ended and nothing is still being looked up; `unresolved` is how many lookups the
// lane gave up on at the end of the load tail (the key index could not answer: a bound, not a verdict). Judges, and goes on
// judging each tick while the key index has no answer for a staged piece.
void NoteSettled(int unresolved);

}  // namespace coop::dev::building_join_drill
