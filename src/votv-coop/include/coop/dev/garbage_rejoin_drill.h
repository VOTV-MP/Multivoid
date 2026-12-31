// coop/dev/garbage_rejoin_drill.h -- drill: a client that stays running joins twice, and its garbage containers' body is
// still cancelled in the second world (ini garbage_rejoin_drill=1 / env VOTVCOOP_GARBAGE_REJOIN_DRILL, off by default;
// BOTH peers; run with mp.py --rehost, which has the client keep its process across the host's restart).
//
// The HOST puts a garbage container beside the client's puppet in each of its processes. The CLIENT watches the body run:
// a garbage container's ReceiveTick seen by a post watch of the script gate ran, a cancelled one is never seen there. In
// the first world it notes the container's class and says `garbage-rejoin: LIFE1 DONE` once a body has been cancelled,
// which is the rig's rehost marker. In the second world the class must have come back at another address (else INVALID:
// nothing was measured); then the first body that runs is the FAIL, and twenty cancels with none that ran is the PASS.
// The red garbage_match_pointer compares by the class pointer latched at install.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::garbage_rejoin_drill {

// A single latched bool read when off. Game thread.
void Tick(const coop::net::Session* session);
// The session's end: the host's container and the client's counts belong to one session; what the first life saw stays.
void OnDisconnect();

}  // namespace coop::dev::garbage_rejoin_drill
