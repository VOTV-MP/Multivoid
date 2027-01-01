// coop/props/mic_repeater_gate.h -- a guest's repeater toy never opens the microphone.
//
// The repeater toy (prop_micRepeater_C) streams the computer's own microphone, so whose microphone is open belongs to
// one machine and is no part of the world that crosses. `startStreaming` activates the stream's capture (`audioStream`),
// and `isStreaming` is what the toy says of it, in its record too. A guest's press of the toy is the toy voice's
// (coop/voice/toy_voice_client): their voice crosses as voice chat, not the game's capture. On an active client session:
//   - `startStreaming` never runs;
//   - after `loadData`, `isStreaming` says what is true here: whether the toy's capture component is active;
//   - the record `getData` writes says false, so no record, box, hand or pocket carries it from here.
// The host keeps its own value against a guest's record (coop/props/prop_record_claims). On the host and in single
// player none of this runs. Mid-join: the `loadData` rule, at the joiner's load. Nothing is kept over a session.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::mic_repeater_gate {

// Register the watches and declare the claim, once. From the load-window installs (subsystems::InstallLoadWatchers): the
// watches stand before a joiner's world loads.
void Install();

// The session's end: its counts said and zeroed.
void OnDisconnect();

// [dev] The drill's hold on this lane (coop/dev/mic_toy_drill).
namespace dev {
// Asked last in the PRE of `startStreaming`, on every machine and role, for every call the rule lets run; true stops the
// body, so the stream's capture never starts. Install sets it, before the watches stand, when the drill's row is on.
using StartGuard = bool (*)(void* toy);
void SetStartGuard(StartGuard guard);
bool GuardLive();        // the guard is set and the `startStreaming` watch is live
bool RuleOff();          // the drill's red: the rule is off; in force only with the guard set
bool RecordRuleOff();    // the drill's arm: a guest's two rules on the record are off; in force only with the guard set
uint32_t RecordsSeen();  // the `getData` calls the watch has been handed, on any role
}  // namespace dev

}  // namespace coop::mic_repeater_gate
