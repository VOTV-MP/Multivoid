// coop/dev/walkie_pair_drill.h -- [dev] a walkie-talkie between two players (walkie_pair_drill=on|red on both peers; voice.test_tone=1
// and voice.mode=ptt, no key held).
//
//   HOST   -- takes a walkie-talkie, switched on, and speaks: the test tone. Nothing holds a key, so a frame of it that arrives at
//             all says the walkie-talkie opened the microphone.
//   CLIENT -- judges how it hears the host, by the mode of each frame: from afar, where the client starts, a plain voice
//             with no walkie-talkie, the radio with one, a plain voice with it switched off; walked to the host by the director,
//             with it on, a plain voice. It says PASS.
// red: the client's playback hears every radio whatever its player carries, so the first leg must FAIL. A time bound says only
// INVALID. Not covered: the sound itself, the tower (coop/dev/walkie_drill). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::walkie_pair_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::walkie_pair_drill
