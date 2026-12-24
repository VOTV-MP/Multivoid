// coop/dev/cheat_drill.h -- drill: the host's and the players' cheat tools, end to end on two peers (ini cheat_drill=
// off|on|creature / env VOTVCOOP_CHEAT_DRILL; BOTH peers, one run, drill_cursor on), sequenced on lobby-chat lines.
// `on`: each peer presses the Tools window's tabs it is offered, then A the host spawns crowbars through Items and the
// client gains them; B points mirror; C an event is replayed; D with the setting off the client's requests are answered
// Off; E with it on they run and a story event and an unlisted prop are refused; G..L the hostile arms (cheat_drill_arms:
// raw requests, the bucket drained, eight removals, two in flight, a withheld right, Unstuck onto the NavMesh); M a key
// bound to an event (cheat_drill_keybind); F the setting reset. `creature` runs the creature arm alone
// (cheat_drill_creature). A FAIL is decided by an event and said to the peer at once; a time bound only says INVALID.
// Reds, [dev] rows on the HOST (the last four on both peers): cheat_node_check_off (arm K must FAIL),
// cheat_open_check_off (E's story event, and the creature arm's wisp), cheat_count_cost_off (H), event_bind_conflict_
// check_off, event_bind_direct_fire and event_bind_open_check_off (M), and on the host event_bind_window_off and
// event_bind_modal_check_off (M). The creature arm's: cheat_creature_ask_off (the guest), cheat_creature_limit_off and
// cheat_point_check_off (the host). Lines tagged [CHEAT-DRILL]; the host's line is the verdict.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::cheat_drill {

// Every pump tick in a world; a latched read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the drill starts over, a window it opened is closed, its observer let go.
void OnDisconnect();

}  // namespace coop::dev::cheat_drill
