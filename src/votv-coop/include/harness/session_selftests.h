// harness/session_selftests.h -- the un-gated selftests of the modules no LAN drill stages, in one call.
//
// StartCoopSession runs them before it wires a session: each is pure arithmetic or a codec on pinned bytes, microseconds,
// impossible to switch off, and once-guarded in its own module, so a Stop/Start on one process runs each once.

#pragma once

namespace harness::session_selftests {

// Runs every module's selftest, in the order the session start has always run them. TimelineThread.
void RunAll();

}  // namespace harness::session_selftests
