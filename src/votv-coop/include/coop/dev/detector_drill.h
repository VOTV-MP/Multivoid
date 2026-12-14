// coop/dev/detector_drill.h -- [dev] the metal detector lane's drill (row detector_drill, on BOTH peers of a session, nobody
// walked). The host waits for its puppet body of the client to take a pose, spawns a buried item 6 m ahead of it and sends
// the go marker. The client turns its view to the floor 2 m ahead (the director's LookAt), switches its own worn detector on
// through the game's own activateDetector, and counts with a watch of its own the checks whose body ran here. After twelve
// asks it switches the detector off and sends a DevDrillMarker behind them; the host sends one back behind its answers, and
// the client's last marker says what it wrote. The reliable streams are ordered, so each count is whole when it is read.
// pulse: every ask answered by the host's check and written into the client's detector, at least one found, none run on
// the client. forged: one ask aimed 50 m away and one found check of the client's own, both refused and answered empty.
// The host says `rig: VERDICT detector PASS|FAIL|INVALID`: FAIL at the event that proves it (a body that ran on the client
// fails at once), INVALID when the detector never asked, the host's check found nothing, or a marker did not come in the
// bound. Red arms: detector_ask_off on the client and detector_pulse_off on the host (pulse), detector_bound_off on the
// host (forged).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::detector_drill {

// Per frame. A latched enum read when the drill is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::detector_drill
