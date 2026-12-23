// coop/dev/join_abort_drill.h -- [dev] the proof of the client session-end seam.
// A client presses the join cover's Cancel mid-join (a posted click, coop/dev/posted_click; a posted Escape for the
// inventory arm), the abort routes through harness::session_runtime::EndClientSession, and the drill judges that
// the session's end tore the coop state down:
//   - arm 'download' (window A, before the pawn): no per-player apply blob survives the abort, so an
//     aborted join's inventory cannot bleed into the next join. Run with the host's
//     stall_world_stream_at_pct so the transfer cannot finish under the press. No rejoin leg.
//   - arm 'world' (window B, after this client announced world-ready): the world-ready announce state
//     is cleared after the stop, the player leaves the host's world for the menu, where the browser
//     opens, then the drill rejoins and passes at the second world-ready. Run with the host's
//     hold_snapshot_sec so the announced-world stretch stays open. It also counts every presented frame from the press
//     to the menu world (coop/dev/cover_watch) and fails on one with no cover standing; red: join_abort_red.
//   - arm 'inventory' (window C, the wait for the per-player inventory before the world load): that wait hears the press and
//     ends the join, the player at the main menu with the browser, its 20 s bound never reached. How to run it, its verdict
//     line and the reds: the config rows join_abort and join_abort_red.
#pragma once

// The press rides TickFrameTail (which runs in BOTH the menu-mode join's waits, via PostMenuTick,
// and the play loop, so it covers any window whichever loop is active) -- OnFrameTail. The judge
// and the rejoin dial ride the play loop's no-session branch -- OnNoSession -- which runs only after
// the stop site returned, so after EndClientSession's synchronous teardown, on the seam's bytes. Both
// run on the game thread; OnInventoryWaitEnded and OnInventoryBoundExpired are called from the thread driving
// the join, which is blocked in the wait. The drill's state is its own, outside dev_lanes::EndSession, so a rejoin does
// not reset it. Client only, off unless config join_abort is download|world|inventory.
//
// Only a join made from the browser has a Cancel to press: with the client at the main menu, no net role and
// browser_autoopen on, the drill dials net.peer:net.port itself. A press the cover does not take, or a session that
// ends before it did, is never a PASS.

namespace coop::net {
class Session;
}

namespace coop::dev::join_abort_drill {

// From the harness's boot: the 'world' arm asks for presented frames (coop/dev/presented_frame).
void OnBoot();

// Press Cancel at the arm's moment, and (world arm) note the second join's world-ready as the rejoin
// pass. From harness::pump::TickFrameTail -- the join's waits and the play loop alike; `session` is the
// pump's, null before boot hands it over. Game thread.
void OnFrameTail(coop::net::Session* session);

// The wait for the inventory reached its bound: the inventory arm's failure when its press was made, said
// here, as the bound's branch is taken. From that branch, on the thread driving the join.
void OnInventoryBoundExpired();

// The wait for the inventory left before its bound and without the inventory: `heard` when it read the abort word, which
// the inventory arm's PASS requires; otherwise the join or its session ended by itself, and after a press that is
// INVALID. From that branch, on the thread driving the join.
void OnInventoryWaitEnded(bool heard);

// The inventory arm's red (join_abort_red): the wait for the inventory does not read the abort word. Any
// thread.
bool WaitIgnoresAbort();

// The world arm's red (join_abort_red): the way out to the menu gets no cover. Any thread.
bool SkipsCoverOnWayOut();

// Judge the abort, and (world and inventory arms) where the player ended; the world arm then dials the
// rejoin. From the play loop's no-session branch, after the stop. `leaving`: whether a leave of this world
// for the menu was under way when the play loop posted this pass (harness::join_leave::Active, read on the
// thread that owns it). Game thread.
void OnNoSession(bool leaving);

}  // namespace coop::dev::join_abort_drill
