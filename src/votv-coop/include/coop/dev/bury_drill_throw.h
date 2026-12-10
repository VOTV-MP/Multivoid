// coop/dev/bury_drill_throw.h -- the throw_measure arm of the bury drill (coop/dev/bury_drill). It judges nothing: the lane's shovel throw
// (coop/world/bury/bury_throw_client, bury_throw_host) is built on facts about the game's swing that nobody has measured, and this arm
// measures them. The CLIENT digs on a host mound exactly as the dig_reveal arm does (coop/dev/bury_drill_dig), and that dig swing is the
// throw: the game's swing digs and then calls throwShovelItem on the dirt the dig loaded. So the arm hooks before the swing, and logs, with
// the time of each: the notifies of the swing in their order ("dig" and "dirt" among them), the throw's NewVel and its magnitude, the host's
// answer (a refusal ends the arm INVALID, with its reason), and how many holes of the host's were born after the swing (the dig's own is
// one). The HOST logs the ball's place at its birth and at every poll, and says how its ball ended, as a mark the client reads: the end of
// play the engine reported (destroyed, or streamed out), whether a dirthole_C ended within two pump ticks of it and which, and whether a
// chip pile new since the grant stands within 100 cm of the ball's last place. The arm ends on the client's line 'throw_measure:
// measured:' or INVALID. The swing_pile arm runs the same swing and judges the swing's chip pile: the host leaves the ball's last place and
// whether a pile stands near it and the route its ball's id came by (the roll lane's NoteBorn: "birth", "census", or none); a route other than
// the birth is a FAIL at that mark, since the steady re-seed can name a ball in flight and its pile then converts all the same. Otherwise the
// client keeps each chip pile it applies, and the first within 100 cm of that place decides: a PropConvert is PASS (the ball's identity named
// the pile), a PropSpawn FAIL (the census did). Each arm that reads the end (throw_measure, swing_pile, shovel_fill) says the landing in the
// thrower's frame (forward, right, up at the throw). Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::dev::bury_drill_throw {

// CLIENT, the dig arm's Swing step, before the swing: sets the lane's throw and answer hooks and the notify watch, and, once the watch is
// live, starts the measure and answers true; the swing follows in the same call. False until then.
bool Arm();

// CLIENT, every tick the dig arm waits on its swing: the measure's verdicts of INVALID and the line 'measured:'.
void TickClient();

// CLIENT: a hole of the host's was born here (any), told by the dig arm's hook; one born after the swing is counted.
void OnHoleBorn();

// CLIENT, the swing_pile arm: judges the swing's pile (set once, before the swing). The receive path tells each chip pile it applies: by a
// PropConvert (the clump's land on its id), or a PropSpawn (a pile of the host's the client had no id for). A no-op while no swing is measured.
void SetJudgePile();
enum class PileRoute : uint8_t { Convert, Spawn };
void NotePileApplied(PileRoute route, uint32_t eid, void* actor);

// The shovel_fill arm (coop/dev/bury_drill_use) reads the same measure. CLIENT, after Arm(): whether the throw was taken, its request id
// (0: not asked), and whether the host refused it (with the reason); whether the host left its born mark (it granted the throw and its ball
// stands); and the host's end mark, with whether the target hole ended with the ball (`targetEnded`). HOST: names the hole the dirt is aimed
// into, so the end line says whether it ended with the ball.
bool ThrowSeen();
uint32_t ThrowRequestId();

// What the swing's dig notify left on the client's shovel, read when the notify's body had run: the dig took ground and loaded dirt, or took
// none (the game then plays the miss section of the montage, which ends the swing's first montage with no 'dirt' notify and no throw). Pending
// until that body has run; Unread when the shovel's component did not read.
enum class Dig : uint8_t { Pending, Dirt, NoDirt, Unread };

// The INVALID text of a dig that left no dirt to throw (it took no ground, or the shovel's dirt did not read), null while the dig is pending or took
// dirt. The arms that swing to throw (this one and shovel_fill) say it at once, never after their bound.
const char* DigInvalidWhy();

// The swing's montage said 'end' and the game never called throwShovelItem on a loaded shovel: nothing is coming.
bool SwingEndedUnthrown();
bool ThrowRefused(uint8_t& reason);
bool BallBorn();
bool EndMark(bool& targetEnded, std::string& text);
void SetTargetHole(void* hole);

// HOST, every drill poll: the ball's birth, its place and its end. True once the mark of its end is left.
bool TickHost(uint64_t nowMs);

// HOST, every net-pump tick with the arm on: the count of ticks the ends are placed in, and the ball's place while it stands.
void PumpHost();

// The session ended: both halves start over.
void OnDisconnect();

}  // namespace coop::dev::bury_drill_throw
