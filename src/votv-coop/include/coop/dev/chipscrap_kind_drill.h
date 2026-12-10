// coop/dev/chipscrap_kind_drill.h -- [dev] which chip pile subclasses the scoop lane's place search takes.
//
// An arm of the `chipscrap_drill` dev row (`kind`, and its reds `kind_exact` and `kind_all`), run by the host alone. A
// place-only scoop ask (no element) is given the nearest pile of the pile classes, and a subclass is one of them only when it
// adds no behaviour of its own (coop/props/chip_scrap_sync.cpp, IsPileClass). The host spawns an actorChipPile_leaves_C (a
// subclass that declares nothing but its fields), and asks the lane's own search for the pile at its spot: the answer must be
// that pile. It then does the same with an actorChipPile_erie_C (its own BeginPlay and restore timeline): the answer must NOT
// be that pile. Each spawn is read once the object index has announced its birth: the drill listens for the event, and
// reads nothing before it. It ends on `rig: VERDICT chipscrap-kind PASS|FAIL|INVALID` (coop/session/rig_verdict.h).
// `kind_exact` is the first red (the lane takes the base class alone: the first answer is not the leaves pile) and `kind_all`
// the second (the lane takes every subclass: the second answer is the erie pile); each must say FAIL.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chipscrap_kind_drill {

// The arm's frame step: a single bool read once it has said its verdict. `arm` names the row's value, for the log. Game thread.
void Tick(coop::net::Session* session, const char* arm);

}  // namespace coop::dev::chipscrap_kind_drill
