// coop/dev/toy_voice_drill.h -- [dev] the drill of the repeater toy's voice (coop/voice/toy_voice_table), on three peers.
//
// H, A and B record, play and stream on toys H sets down, and every peer counts what its own voice channels were handed, at
// what level, at which place and at what engine gain. H judges and says `rig: VERDICT toy-voice PASS|FAIL|INVALID`; a part
// that cannot measure says INVALID, a time bound only ever does.
//
// NOTHING OPENS THE MICROPHONE: every peer says before the first press that the stream's start guard is set
// (coop/props/mic_repeater_gate), that the capture runs on the drill's source and that its output is blanked; the drill
// cancels actions 5 and 13 on every toy while its row is on, and presses them only where the host's rule says the press is
// ours. NOTHING SOUNDS: the output is blanked before the first frame.

#pragma once

#include <cstdint>

// Steps: 1 the ends of a press, two recordings on one toy, the second played; 2 a stream ends while speaking, then a play; A
// far away; 3 the host's mute and the player's own; 4 "Mute for me"; 5 a stream on a second toy, B leaves and comes back;
// 6 a toy destroyed in a play and pocketed while holding, A leaves; 7 the host alone.
//
// Run: mp.py smoke --clients 2 --host-fresh --duration 900 --stall-limit 100 --rejoin --rejoin-role client2
//   --rejoin-marker "[TOY-VOICE-DRILL] B leaves for the rejoin" --rejoin-when "[TOY-VOICE-DRILL] host: B left"
//   --done-marker "rig: VERDICT toy-voice PASS" --config toy_voice_drill=1 --config noise_drill_wav=<48 kHz speech, 4 s or more>
//   --config voice.enabled=1 --config voice.mode=ptt --config voice.test_tone=1 --config voice.echo_cancellation=0
//   --config voice.through_game=1
// Red, one life: add toy_voice_mute_off=1 and toy_voice_person_off=1 on every peer and leave every --rejoin option out:
// steps 1, 3 and 4, and the verdict is FAIL.

namespace coop::net {
class Session;
struct ToyVoiceStatePayload;
}

namespace coop::dev::toy_voice_drill {

bool IsEnabled();  // [dev] toy_voice_drill

// The stream's start guard (coop/props/mic_repeater_gate): answers stop, always. Game thread.
bool StopStart(void* toy);

// At boot, before any world loads: the guard, the gate's watches, the capture's source. Nothing with the row off. Game thread.
void Arm();

// Game thread; one bool read when off.
void Tick(coop::net::Session* session);

// A state of a toy, after this peer's copy took it: a guest's from coop/dispatch, the host's own from voice_chat. One bool read when off.
void OnState(const coop::net::ToyVoiceStatePayload& state);

}  // namespace coop::dev::toy_voice_drill
