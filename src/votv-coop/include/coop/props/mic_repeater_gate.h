// coop/props/mic_repeater_gate.h -- a guest's microphone opens only by their own press.
//
// The repeater toy (prop_micRepeater_C) streams the computer's own microphone, so whose microphone is open belongs to
// one machine and is no part of the world that crosses. `startStreaming` activates the stream's capture (`audioStream`),
// and `isStreaming` is what the toy says of it, in its record too. On an active client session:
//   - `startStreaming` runs only inside a press of this machine's player on that toy (actionOptionIndex, action 13);
//   - after `loadData`, `isStreaming` says what is true here: whether the toy's capture component is active;
//   - the record `getData` writes says false, so no record, box, hand or pocket carries it from here.
// The host keeps its own value against a guest's record (coop/props/prop_record_claims). On the host and in single
// player none of this runs. Mid-join: the `loadData` rule, at the joiner's load. Nothing is kept over a session.
// Game thread.

#pragma once

namespace coop::mic_repeater_gate {

// Register the watches and declare the claim, once. From the load-window installs (subsystems::InstallLoadWatchers): the
// watches stand before a joiner's world loads.
void Install();

// The session's end: its counts said and zeroed.
void OnDisconnect();

}  // namespace coop::mic_repeater_gate
