// coop/dev/bury_drill_throw.h -- the throw_measure arm of the bury drill (coop/dev/bury_drill). It judges nothing: the lane's shovel throw
// (coop/world/bury/bury_throw_client, bury_throw_host) is built on facts about the game's swing that nobody has measured, and this arm
// measures them. The CLIENT digs on a host mound exactly as the dig_reveal arm does (coop/dev/bury_drill_dig hands over once the host's
// hole is born, so the client's shovel holds dirt), then turns its camera to the sky, where the dig's own trace finds nothing to dig, and
// swings again. It logs, with the time of each: the notifies of the swing in their order ("dig" and "dirt" among them), the throw's NewVel
// and its magnitude, the host's answer (a refusal ends the arm INVALID, with its reason), and whether the host's ball and a second hole
// were born; the HOST logs the ball's place at its birth and at every poll, and says where it came to rest (or was ended) relative to the
// thrower, as a mark the client reads. The arm ends on the client's line 'throw_measure: measured:' or INVALID. Game thread.

#pragma once

#include <cstdint>

namespace coop::dev::bury_drill_throw {

// CLIENT, every tick the dig arm hands over (the shovel holds dirt): the sky-aimed swing and the wait for the host's mark.
void TickClient(void* me, uint64_t nowMs);

// CLIENT: a hole of the host's was born here (any), told by the dig arm's hook; one born after the throw's swing is a second hole.
void OnHoleBorn();

// HOST, every drill poll: the ball's birth and rest. True once the mark of its end is left.
bool TickHost(uint64_t nowMs);

// The session ended: both halves start over.
void OnDisconnect();

}  // namespace coop::dev::bury_drill_throw
