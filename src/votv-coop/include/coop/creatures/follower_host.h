// coop/creatures/follower_host.h -- the following Ariral robs and spares a guest as it does the host.
//
// Its graph takes what a player beside it holds and punches who holds nothing, and it sees a guest as a puppet, whose
// hand holds nothing of its own. So the host decides its rob pass for a puppet before the graph runs it: a guest whose
// slot holds a thing is asked to let go of it (coop/creatures/let_go_request), the dropped thing is handed to the
// graph's own `pickup`, and only a guest with nothing to give, or one who let a request pass, is punched. Nothing is
// written into a puppet and nothing of the graph runs on one. A slapper that hunts one player
// (coop/creatures/slapper_target) robs and punches that player alone. A thing any such creature carries goes on the
// driven-prop channel while it is carried (coop/creatures/creature_carry), and what its shove moved until it rests
// (coop/creatures/creature_shove). On a guest, a body of the class that no element has claimed takes and punches
// nothing.
//
// Coop layer; game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::follower_host {

// The graph and `pickup` watches, once per process; called every pump tick. Game thread.
void Install(coop::net::Session* session);

// Both roles: every 30 s, one line for each such creature of this world: its place, whether it is hidden here, what it
// wears, and on the host what its last look for a player came to. Game thread.
void Tick();
// The mark of a shove run now in its body is dropped. Game thread.
void OnDisconnect();

// How many players lying down a rob pass met and left alone, this process. For a drill.
uint32_t LyingPasses();
// How many times a rob pass of a creature that is the host's own had a guest within its reach and left them alone, this
// process. For a drill.
uint32_t OwnPasses();
// How many rob passes met another player than the graph's first, this process. For a drill.
uint32_t OtherMeetings();

}  // namespace coop::follower_host
