// coop/dev/walkie_pair_drill.h -- [dev] a walkie-talkie between two players (walkie_pair_drill=on|red|red_range on both peers;
// voice.test_tone=1 and voice.mode=ptt, no key held).
//
//   HOST   -- takes a walkie-talkie, switched on, and speaks: the test tone. It closes world.backrooms,
//             and leaves it so. Nothing holds a key, so a frame of it that arrives at all says the walkie-talkie opened the
//             microphone.
//   CLIENT -- judges how it hears the host, by the mode of each frame: from afar, where the client starts, a plain voice
//             with no walkie-talkie, the radio with one, a plain voice with it switched off; then put halfway to the fence and past it,
//             the radio with half and with all of its signal lost; put beside the host, a plain voice. It says PASS.
// red: the client's playback hears every radio whatever its player carries, so the first leg must FAIL. red_range: distance costs
// nothing, so the halfway leg must FAIL. A time bound says only INVALID. Not covered: the sound itself (its numbers are the
// radio_signal selftest's), the tower (coop/dev/walkie_drill). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::walkie_pair_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::walkie_pair_drill
