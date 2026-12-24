// coop/dev/cheat_drill.h -- drill: the host's and the players' cheat tools, end to end on two peers (ini cheat_drill=
// off|on|creature / env VOTVCOOP_CHEAT_DRILL; BOTH peers, one run, with drill_cursor on), sequenced on lobby-chat lines
// (coop/dev/drill_chat). Each peer opens the Tools window and presses the tabs it is offered, then: A the host spawns
// crowbars through Items and the client gains them; B points through World mirror; C an event through Events is replayed; D with the setting off the client's three requests are
// answered Off; E with it on the client's points, crowbars, spawn at the host and event run and a story event and an
// unlisted prop are refused; G..L the hostile arms (cheat_drill_arms): raw requests no panel makes, each refused with its
// reason, a ten-prop request draining the bucket, eight removals against 50000, two requests in flight, a withheld right,
// Unstuck onto the NavMesh; M a key bound to an event (cheat_drill_keybind: the game's own key refused, a free key fires the
// event once on the game thread, the posted key is not taken behind a dialog of ours, a client's press reaches the host);
// F the host resets the setting and the next request is Off. A FAIL is decided by an event and said to the peer at once; a
// time bound only says INVALID. Reds, [dev] rows on the HOST (the last four on both peers): cheat_node_check_off (arm K
// must FAIL), cheat_open_check_off (E's story event must FAIL), cheat_count_cost_off (H must FAIL),
// event_bind_conflict_check_off, event_bind_direct_fire and event_bind_open_check_off (M must FAIL), and on the host
// event_bind_window_off and event_bind_modal_check_off (M too). Lines tagged [CHEAT-DRILL]; the host's line is the verdict.
// `creature` runs none of these and the creature arm alone (cheat_drill_creature), with its own reds: cheat_creature_ask_off
// (the guest), cheat_creature_limit_off, cheat_point_check_off and cheat_open_check_off (the host).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::cheat_drill {

// Every pump tick in a world; a latched read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the drill starts over, a window it opened is closed, its observer let go.
void OnDisconnect();

}  // namespace coop::dev::cheat_drill
