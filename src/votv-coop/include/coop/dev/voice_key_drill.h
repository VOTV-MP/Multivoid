// coop/dev/voice_key_drill.h -- [dev] DOES A VOICE KEY TYPED INTO A GAME'S TEXT FIELD STAY OUT OF THE MICROPHONE, AND IS
// IT STILL THE VOICE'S EVERYWHERE ELSE? A two-player session, `voice_key_drill=1` (env VOTVCOOP_VOICE_KEY_DRILL): the host
// acts, the client only joins. It posts the talk key G and the mute key M (voice.ptt_key and voice.mute_key, written for
// the run and written back). Run line (mp.py): `smoke --config voice_key_drill=1,voice.test_tone=1`, with voice on and
// voice.mode=ptt. The verdict is `rig: VERDICT voice_keys PASS|FAIL|INVALID`. Each press is decided by voice_keys' count
// moving and by what the capture sends; a time bound says INVALID only.
//   world    G is taken, the microphone transmits, and stops at the release.
//   console  at the server console's focused text box: G grows the text and is refused, M is refused, nothing transmits.
//   desk     the signal desk's atlas, entered as the console is left: no text field, G is taken and transmits.
//   laptop   the search field focused by the user focus, then by the player's widget interaction: a way in which the field
//            takes the letter must be refused; a way in which it takes none is measured and not judged.
//   world    G is taken, and M mutes and unmutes.
// The red run adds `voice_text_gate_off=1`: FAIL at the console.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::voice_key_drill {

// Once per game-thread pump tick. A no-op unless the row is on, and once done.
void Tick(coop::net::Session* session);

// `rig: READY hosting` starts the host's steps. Any thread (an atomic only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::voice_key_drill
