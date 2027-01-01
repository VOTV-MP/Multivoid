// coop/dev/ask_stuck_drill.h -- [dev] which host-side cause makes a guest's asks to take end unanswered
// (`[dev] ask_stuck_drill=<arm>`, env VOTVCOOP_ASK_STUCK_DRILL; BOTH peers, the same value). The host puts six crowbars
// in front of the guest; the guest pockets one (the baseline), then, with one cause held, asks for four more and says
// how each ask ended and after how long; the cause is let go and a fifth ask follows. The causes: `ready`,
// `reservation`, `body`, `contents`, `gate`; `switches` holds `body`'s, presses two desk lamps and takes once both asks
// are given up. The host's summary gives `asks=`, a letter for each take under the cause, and `after=`, the last one's
// (G granted, Q queue full, R another refusal, N given up by the guest's wait, S not asked at once), and the run ends on
// `rig: VERDICT ask-stuck PASS|FAIL|INVALID`: no Q, every ask given up taken back by the host and
// after=G passes. A fresh host world: the drill spawns into it.
//
// `again` holds nothing: the guest takes one crowbar, the host leaves to the menu and hosts its save again, and the
// guest joins again and takes two more. `swap` changes the places: the guest's process hosts a New Game, and the first
// host's process joins, takes two crowbars and holds a filled box. `turns` then changes them back for a third session
// of two takes and ends with the host alone. Takes are G, or U, D, K for a copy with no id (the row's text).

#pragma once

// `pause_signals`, `pause_mails` and `pause_host` hold a lane's incoming rows on one peer while the other makes
// hundreds of them: once 256 wait, the guest's takes must still be answered, and once let go the rows that stand must be
// the ones made and not deleted or refused (ask_stuck_drill_pause.cpp). `pause_rejoin` is `pause_host` with the guest
// joining the host again while the rows wait, which must reach it once each. `again` also saves three signals in the
// host's loaded slot and says what the signal lane sent as new after the load. `seed` takes no crowbar: it judges what
// a guest that joins again is told of the host's signal, mail and meadow lists (ask_stuck_drill_seed.cpp).

namespace coop::net { class Session; }

namespace coop::dev::ask_stuck_drill {

// At session start: opens the marker door when the drill is armed. Game thread; a latched read when it is off.
void Install();

// Every frame, ahead of the take judge's tick: the host's and the guest's steps. Game thread; a latched read when off.
void Tick(coop::net::Session* session);

// Every frame no session runs: an arm of many sessions loads the next world and hosts it, or dials the host; so does
// the guest of `pause_rejoin` and of `seed`. Game thread; a latched read otherwise.
void OnNoSession(coop::net::Session& session);

// The session ended, or a host's last guest left: every cause is let go and the drill goes back to its first step,
// except an arm of many sessions, which goes on, and `pause_host`, `pause_rejoin` and `seed` when the guest leaves on
// the host's word: the host keeps its steps and hold, and the guest of the last two its steps. Game thread.
void OnDisconnect();

}  // namespace coop::dev::ask_stuck_drill
