// coop/dev/mic_toy_drill.h -- [dev] the drill of the repeater toy's stream (coop/props/mic_repeater_gate), on two peers.
//
// NO TOY'S STREAM EVER STARTS. With the drill's row on, the lane's guard stands from boot on every machine and role and
// stops the body of every `startStreaming` the rule lets run; the guard counts the call as one that reached the capture.
// The toy's recorder is another component, which the drill never presses.
// The drill writes, calls, presses and judges nothing while the guard is unset or the watch is not live. From before its
// first write to the end of the process the host holds the game's save switch off: no toy of the drill's is ever saved.
//
// Parts, each said as it is known: refuse (the guest calls `startStreaming` outside a press: 0 reach the capture),
// press (its stream button: 0, a guest's press is the toy voice's), own-record (the record it captures of a toy set streaming says false), record (that toy
// taken and dropped reads false on the host), join (the host's own streaming toy loads into the rejoined guest's world
// not streaming and unstarted). One verdict, rig: VERDICT mic-toy; a failed part ends the run at once. The red
// (mic_toy_rule_off) needs every part but press to FAIL, runs them all, and then says FAIL (INVALID names one that did
// not). The host's claim by itself (mic_toy_own_record_off, no rejoin): the guest's rules on the record are off, so its
// record and its dropped toy must say they stream (INVALID if not), and the run ends on record.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::mic_toy_drill {

bool IsEnabled();  // [dev] mic_toy_drill

// The lane's guard: counts the call for its toy and answers stop, always. Game thread.
bool StopStart(void* toy);

// At boot, before any world loads: the lane's guard and watches, the script gate held for the process, the drill's own
// watches. Nothing with the row off. Game thread.
void Arm();

// Game thread; one bool read when off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::mic_toy_drill
