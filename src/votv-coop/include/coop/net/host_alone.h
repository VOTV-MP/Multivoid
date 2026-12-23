// coop/net/host_alone.h -- whether this peer hosts with nobody else in the session: no seated peer and none knocking.
// The seams that leave the game's own rules standing for such a host read this one answer.

#pragma once

namespace coop::net {

class Session;

// True for a host with no seated and no pending peer. A client is never alone, and a peer still in the pending band
// counts: it is on its way in. It says nothing of whether the session runs. Any thread.
bool HostAlone(const Session& session);

}  // namespace coop::net
