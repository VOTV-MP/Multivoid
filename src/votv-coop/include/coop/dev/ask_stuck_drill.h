// coop/dev/ask_stuck_drill.h -- [dev] which host-side cause makes a guest's asks to take end unanswered
// (`[dev] ask_stuck_drill=ready|reservation|body|contents|gate`, env VOTVCOOP_ASK_STUCK_DRILL; BOTH peers, the same
// value). The host puts six crowbars between the two players; the guest pockets one (the baseline), then, with one cause
// held, asks for four more and says how each ask ended and after how long; the cause is let go and a fifth ask follows.
// The causes: the guest's slot not world-ready, its reservation never committed, no body for it, a box's contents still
// owed to it, and its join gate left open. Every step is logged under the drill's tag; the host's summary gives the
// arm, `asks=` a letter for each of the four and `after=` the fifth's (G granted, Q queue full, R another refusal, N not
// asked by the guest's wait, S not asked at once), and the run ends on `rig: VERDICT ask-stuck PASS|FAIL|INVALID`.
//
// `ask_stuck_drill=again` holds nothing: the guest takes one crowbar, the host leaves to the menu and hosts its save
// again in the same process, the guest joins again in the same process and takes two more. The host says every latch
// of the guest's slot at its first hosting, after the first session's teardown and once the guest is back.
//
// A fresh host world: the drill spawns into it and takes what it spawned.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::ask_stuck_drill {

// At session start: opens the marker door when the drill is armed. Game thread; a latched read when it is off.
void Install();

// Every frame, ahead of the take judge's tick: the host's and the guest's steps. Game thread; a latched read when off.
void Tick(coop::net::Session* session);

// Every frame no session runs: the arm `again` loads the host's save and hosts it again, and dials the guest back.
// Game thread; a latched read otherwise.
void OnNoSession(coop::net::Session& session);

// The session ended: every cause is let go and the drill goes back to its first step, except `again`, which goes on
// to its second session. Game thread.
void OnDisconnect();

}  // namespace coop::dev::ask_stuck_drill
