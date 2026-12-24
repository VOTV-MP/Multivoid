// coop/dev/drill_peer.h -- [dev] what a drill does with its own peer: whether a client's world has settled, the leave that
// ends a rejoin drill's first life, and what this peer's own log has said since a point. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::dev::drill_peer {

// The client is a player in a settled world: the streams and the load's tail are done, so every container here has bound
// its slot.
bool ClientSettled();

// Posts the leave of this session as its own task, since the flee tears the session down under the caller's tick. `why`
// is a literal.
void LeaveForRejoin(const char* why);

// The byte length of this process's log, flushed.
uint64_t LogSize();

// The first line past byte `from` of this process's log that holds `needle`, into `line`. False when none does.
bool LineSince(uint64_t from, const char* needle, std::string& line);

// Whether a line past byte `from` of this process's log holds `needle`.
bool LoggedSince(uint64_t from, const char* needle);

}  // namespace coop::dev::drill_peer
