// coop/dev/mannequin_kind_drill.h -- [dev] the walker lane lists a subclass of the walker.
//
// An arm of the `mannequin_drill` dev row (`kind`, and its red `kind_exact`), run by the host alone. It spawns the game's
// prop_wAlien_C, a subclass of prop_wMannequin_C with no body of its own, and judges what the lane's lister
// (ue_wrap::ambient_creature::ListWalkers) and its recogniser (IsWalker) say of it, once the object index has announced the
// actor's birth: the drill listens for that event, and reads nothing before it. It ends on
// `rig: VERDICT mannequin-kind PASS|FAIL|INVALID` (coop/session/rig_verdict.h): PASS when the lane lists the actor and
// recognises it, FAIL when it does not, INVALID when the class did not load, did not spawn, or its birth was not announced.
// `kind_exact` is the red: the lane's listing and recogniser are put back to the exact class, so the same run must say FAIL.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::mannequin_kind_drill {

// The arm's frame step: a single bool read once it has said its verdict. `exact` is the red. Game thread.
void Tick(coop::net::Session* session, bool exact);

}  // namespace coop::dev::mannequin_kind_drill
