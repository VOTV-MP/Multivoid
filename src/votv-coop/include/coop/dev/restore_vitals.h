// coop/dev/restore_vitals.h -- refill food, sleep and health on both peers' UsaveSlot_C at once.
// coffeePower is deliberately excluded: writing it to 100 triggers a post-coffee screen shake in
// the blueprint.
//
// Run from the Players page (one player or everyone) and the Tools window (the host alone), and HOST-ONLY through dev_gate
// like every dev verb: solo or hosting, Restore() applies locally AND broadcasts a RestoreVitals reliable so the
// other peers refill too. A connected client is refused at the call, and its packet is dropped
// again at the receiver -- refilling your own vitals in someone else's game is a survival cheat.
// The echo is safe, since maxing out twice is idempotent.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::restore_vitals {

// Cache the Session pointer so Restore() can broadcast the RestoreVitals packet.
// Called once from harness boot. Mirrors prop_lifecycle::SetSession.
void SetSession(coop::net::Session* session);

// The Players page's button for everyone: refill the local player's vitals AND broadcast
// a RestoreVitals reliable so the remote peer's vitals refill too. Safe to call
// off the game thread (the local apply is posted to it; the broadcast is
// wire-thread-safe).
void Restore();

// One player's button: refill ONE player's vitals -- the host's own (slot 0) or the client in
// `slot`, whose own game applies the RestoreVitals the host sends it. HOST-only like Restore. Safe off the game thread.
void RestoreFor(int slot);

// Menu action (Player > Vitals): set THIS peer's stamina low (10) to test the tired and exhausted
// state -- no sprint, the low-energy HUD and effects. VOTV has no stamina scalar; the energy
// meter is `sleep` (low sleep sets mainPlayer.isExhausted), so this writes only saveSlot.sleep
// and leaves food and health alone. LOCAL ONLY, no broadcast: the vitals display stream
// (PoseSnapshot sleepFrac) already mirrors the low value to peers' nameplates, so setting the
// tester's own value is the right scope. The host's grant decides (coop/session/local_grants). Safe off the game thread --
// the write is posted to it.
void SetStaminaLow();

// Receiver: max-out food/sleep/health on the local UsaveSlot_C (coffeePower
// intentionally excluded -- see header comment).
// Called from event_feed.cpp on incoming ReliableKind::RestoreVitals, AND
// by Restore() locally. Game thread only.
void ApplyLocally();

// The RestoreVitals reliable arrived: the refill, on the game thread (event_feed posts it). Game thread only.
void OnReceived();

// [dev] The page drill's two ends of the receiver: `DevSkipApply` makes OnReceived leave the vitals alone (the drill's red), and
// the observer is told once at the end of each OnReceived, at the point the refill has or has not been made. Game thread.
void DevSkipApply(bool skip);
using ReceivedFn = void (*)();
void DevSetReceivedObserver(ReceivedFn fn);

}  // namespace coop::dev::restore_vitals
