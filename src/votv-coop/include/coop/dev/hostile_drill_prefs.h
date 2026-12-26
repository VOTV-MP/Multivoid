// coop/dev/hostile_drill_prefs.h -- the prefs_malformed drill arm, proving the host checks a client's player-choice
// packets exactly on receive (CONTRIBUTING rule 4) and answers a refusal with its own value (rule 1). A joined client
// sends, for the nameplate, the nick colour, the skin and the name, one packet a byte too long, one a byte too short and one
// with a lying field (a flag of 2; a skin name length of 49, a name of 81 bytes), then one well-formed nameplate change. The HOST judges by
// its own counters: each malformed packet refused and answered, the stored values unchanged until the sentinel, and the
// sentinel applied. Defensive testing of OUR OWN mod, per coop/dev/hostile_drill.h; nothing here ships enabled. Its red is
// dev.prefs_check_legacy, which makes the host's checks as tolerant as they were.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::hostile_drill::prefs {

// The sub-arm; None when the active drill arm is not ours.
enum class Arm { None, PrefsMalformed };

// The arm's name, for the verdict markers.
const char* ArmName(Arm a);

// Client (sender), game thread: once this peer's own join is over, send the packets once.
void TickClient(coop::net::Session* s, Arm a);

// Host (judge), game thread: arm on the first world-ready slot, then judge and print the PASS / FAIL /
// INCONCLUSIVE marker.
void TickHostJudge(coop::net::Session* s, Arm a);

// Back to the un-armed state (disconnect / re-arm).
void OnDisconnect();

}  // namespace coop::dev::hostile_drill::prefs
