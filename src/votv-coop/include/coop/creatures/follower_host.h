// coop/creatures/follower_host.h -- the following Ariral robs and spares a guest as it does the host.
//
// Its graph takes what a player beside it holds and punches who holds nothing, and it sees a guest as a puppet, whose
// hand holds nothing of its own. So the host decides its rob pass for a puppet before the graph runs it: a guest whose
// slot holds a thing is asked to let go of it (coop/player/player_hit's ForceDrop), the dropped thing is handed to the
// graph's own `pickup`, and only a guest with nothing to give, or one who let a request pass, is punched. Nothing is
// written into a puppet and nothing of the graph runs on one. A thing any such creature carries goes on the driven-prop
// channel while it is carried. On a guest, a body of the class that no element has claimed takes and punches nothing.
//
// Coop layer; game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::follower_host {

// The graph and `pickup` watches and the subscriptions, once per process; called every pump tick. Game thread.
void Install(coop::net::Session* session);

// Host: the requests answered or past their time, the carried things claimed, the shoved props coasted. Costs one size
// check each when nothing waits. Game thread.
void Tick();

// The slot's request, and the hold it let pass, are its own no longer. Game thread.
void OnPeerLeft(int slot);

// The requests end. At the session's end the carried records go too; a host whose last guest left keeps them, and its
// creature its thing. Game thread.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// How many rob passes met a guest who lay down and were skipped for it, this process. For a drill.
uint32_t LyingPasses();
// How many rob passes of a creature that is the host's own met a guest and were skipped for it, this process. For a drill.
uint32_t OwnPasses();

}  // namespace coop::follower_host
