// coop/dev/join_code_handoff.h -- [dev] the rig hands a host's game code to a joiner, who joins by it.
//
// The game's own door for a code is a player typing it, which a rig cannot do. So the HOST (config join_code_handoff) writes the
// code its server list gave it to a file, and the env CLIENT (config join_code_file) reads that file at its dial and joins
// through the same session door the Join by code window uses. The client's verdict, tag `join-code`, is said on EVERY ending of
// that join (session_manager::AddCodeJoinEndObserver) and on a refusal before it starts (the door's `refused`):
//   PASS     the join completed (`rig: READY joined`).
//   FAIL     the code was refused: the end reason's row id (`MV-J35` for a code the list does not hold; J35 to J38 are the
//            list's four answers), `MV-J34` when the code door refused because Online services are off, `own-game` for the
//            host's own code, or `password-asked` for a host that wants a password.
//   INVALID  nothing was measured: the file is missing or holds no code, the session door refused before it started, the list
//            did not answer, the dial was refused or the link ended before the join completed, or the join was cancelled.
// The red arm (join_code_handoff_red=wrong, on the host) writes a code in the right shape that is not the host's own: the
// join must FAIL with MV-J35. Every row is off by default and a host with the row empty writes nothing. A code is never
// logged: the file is the only place it is written, and its path is a dev row's value.

#pragma once

namespace coop::dev::join_code_handoff {

// Registers both halves, once, at boot: the host half on the announcer's held-code observer (it writes the file) and the client
// half on the code join's end (it says the verdict). Each acts only when its row is set, so a peer with neither is untouched.
void Install();

// The client half, from the env client's dial: true when this peer is a code joiner (join_code_file is set), in which case the
// join was started, or INVALID was said and nothing was dialed; false when the row is empty and the caller dials as before.
// Timeline thread.
bool DialFromFile();

// The pure parts: a code in the right shape that is not `code`, the off-by-default writer, and the verdict each ending means.
// Logs; true when every check passed. Latched.
bool RunSelftest();

}  // namespace coop::dev::join_code_handoff
