// coop/dev/detector_drill.h -- [dev] the metal detector lane's drill (row detector_drill, on BOTH peers of a session, nobody
// moved). The client switches its own player's detector on through the game's own activateDetector, counts its checks with
// a watch of its own (independent of the lane's), switches it off after twelve and sends a DevDrillMarker behind them: the
// reliable stream is ordered, so the host reads its counts once every check has landed. Arm `pulse` adds one found check at
// the client's own body, which the host must play (its pulse effect spawned, its beep through the near falloff); arm `forged` adds one 50 m away, which the
// host must refuse. Either way every real check must have been applied. The host says `rig: VERDICT detector PASS|FAIL|
// INVALID`: FAIL when a count is short or long, INVALID when the detector never checked or no marker came in the bound.
// Red arms: detector_pulse_off on the client (its lane sends nothing), detector_falloff_off on the host (pulse), detector_bound_off on the host (no bound).
// Armed by an event: the host waits for its puppet body of the client (its beeps and its reach check need it), then sends the
// client a marker, and the client starts its detector on that marker; a body that never appears is INVALID in the bound.
// Not driven: a found item (none is buried in front of the player), so the real checks are empty ones; the found check is
// one the drill makes and sends through the lane's own encoder (detector_sync::EncodeCheck).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::detector_drill {

// Per frame. A latched enum read when the drill is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::detector_drill
