// coop/dev/join_code_handoff.h -- [dev] the rig hands a host's game code to a joiner, who joins by it.
//
// The game's own door for a code is a player typing it, which a rig cannot do. So the HOST (config join_code_handoff) writes the
// code its server list gave it to a file, and the env CLIENT (config join_code_file) reads that file at its dial and joins
// through the same session door the Join by code window uses. The client's verdict, tag `join-code`:
//   PASS     the join completed (`rig: READY joined`) on the code route.
//   FAIL     the server list refused the code; the reason is the end reason's row id (MV-J35 for a code it does not hold).
//   INVALID  the file is missing or holds no code, or the session door refused before it started.
// The red arm (join_code_handoff_red=wrong, on the host) writes a code in the right shape that is not the host's own: the
// join must FAIL with MV-J35. Every row is off by default and a host with the row empty writes nothing. A code is never
// logged: the file is the only place it is written, and its path is a dev row's value.

#pragma once

#include <string>

namespace coop::dev::join_code_handoff {

// The host half: the master answered a create or re-create with `code` (empty when it sent none, which writes nothing). Called
// by the announcer on its own thread after the answer is stored.
void OnHostCode(const std::string& code);

// The client half, from the env client's dial: true when this peer is a code joiner (join_code_file is set), in which case the
// join was started, or INVALID was said and nothing was dialed; false when the row is empty and the caller dials as before.
// Game thread.
bool DialFromFile();

// Every readiness milestone the rig is told (coop/session/rig_ready.h); `joined` on a code-route join says PASS. Any thread.
void OnMilestone(const char* milestone);

// The session door's worker, when the server list refused the code: says FAIL with the end reason's row id. Any thread.
void OnRefused(const char* reasonId);

// The pure parts: a code in the right shape that is not `code`, and the off-by-default writer. Logs; true when every check
// passed. Latched.
bool RunSelftest();

}  // namespace coop::dev::join_code_handoff
